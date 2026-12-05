#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include "process_extras.hpp"
#include <bcrypt.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <wintrust.h>
#include <softpub.h>
#include <mscat.h>
#include <wincrypt.h>
#include <psapi.h>
#include <winevt.h>
#include <algorithm>
#include <winternl.h>
#include <cstring>
#include "../../../src/runtime_home.hpp"
#include "../../../src/bench_log.hpp"
#include <memory>
#pragma comment(lib,"pdh.lib")
#pragma comment(lib,"iphlpapi.lib")
#pragma comment(lib,"wintrust.lib")
#pragma comment(lib,"crypt32.lib")
#pragma comment(lib,"ws2_32.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"wevtapi.lib")
#pragma comment(lib,"advapi32.lib")
namespace processes_ui::extras {
bool parseInstance(const std::wstring& instance,DWORD& pid,std::wstring& engine){
 if(instance.compare(0,4,L"pid_")!=0)return false;std::size_t i=4;unsigned long long value=0;bool digits=false;
 while(i<instance.size()&&instance[i]>=L'0'&&instance[i]<=L'9'){value=value*10+static_cast<unsigned>(instance[i]-L'0');if(value>0xFFFFFFFFull)return false;digits=true;++i;}
 if(!digits)return false;pid=static_cast<DWORD>(value);const auto at=instance.find(L"_engtype_");engine=at==std::wstring::npos?std::wstring():instance.substr(at+9);return true;
}
void addEngine(Gpu& gpu,const std::wstring& engine,double percent){
 if(percent<0.0)return;if(engine==L"3D")gpu.engine3d+=percent;else if(engine.compare(0,5,L"Video")==0)gpu.video+=percent;else if(engine==L"Copy")gpu.copy+=percent;else gpu.other+=percent;
}
bool readCrashes(std::map<std::wstring,Crashes>& out){
 out.clear();
 const std::wstring query=L"*[System[Provider[@Name='Application Error' or @Name='Application Hang'] and (EventID=1000 or EventID=1002) and TimeCreated[timediff(@SystemTime) <= "+std::to_wstring(static_cast<unsigned long long>(verdicts::CrashDays)*86400000ull)+L"]]]";
 const EVT_HANDLE results=EvtQuery(nullptr,L"Application",query.c_str(),EvtQueryChannelPath|EvtQueryReverseDirection);if(!results)return false;
 // Event, program, faulting module. Both events name their data; the render context refuses positional Data[n] (error 15001).
 LPCWSTR paths[]={L"Event/System/EventID",L"Event/EventData/Data[@Name='AppName']",L"Event/EventData/Data[@Name='ModuleName']"};
 const EVT_HANDLE values=EvtCreateRenderContext(3,paths,EvtRenderContextValues);if(!values){EvtClose(results);return false;}
 // Modules are counted case-insensitively (the log writes ntdll.dll and NTDLL.DLL); the first spelling seen is shown.
 std::map<std::wstring,std::map<std::wstring,std::pair<int,std::wstring>>> modules;std::vector<BYTE> buffer(4096);int seen=0;EVT_HANDLE events[64];DWORD got=0;
 while(seen<2000&&EvtNext(results,64,events,1000,0,&got)){
  for(DWORD i=0;i<got;++i){
   DWORD used=0,count=0;bool ok=EvtRender(values,events[i],EvtRenderEventValues,static_cast<DWORD>(buffer.size()),buffer.data(),&used,&count)!=FALSE;
   if(!ok&&GetLastError()==ERROR_INSUFFICIENT_BUFFER){buffer.resize(used);ok=EvtRender(values,events[i],EvtRenderEventValues,static_cast<DWORD>(buffer.size()),buffer.data(),&used,&count)!=FALSE;}
   const auto* v=reinterpret_cast<const EVT_VARIANT*>(buffer.data());
   if(ok&&count>=3&&v[0].Type==EvtVarTypeUInt16&&v[1].Type==EvtVarTypeString&&v[1].StringVal&&*v[1].StringVal){
    const auto program=verdicts::lower(v[1].StringVal);
    if(v[0].UInt16Val==1000){++out[program].crashes;if(v[2].Type==EvtVarTypeString&&v[2].StringVal&&*v[2].StringVal){auto& m=modules[program][verdicts::lower(v[2].StringVal)];++m.first;if(m.second.empty())m.second=v[2].StringVal;}}
    else if(v[0].UInt16Val==1002)++out[program].hangs;
   }
   EvtClose(events[i]);++seen;
  }
 }
 // EvtNext ends with ERROR_NO_MORE_ITEMS when the log was read to the end; a timeout or failure leaves the counts short.
 if(seen<2000&&GetLastError()!=ERROR_NO_MORE_ITEMS){EvtClose(values);EvtClose(results);out.clear();return false;}
 for(const auto& [program,list]:modules){int best=0;for(const auto& [key,n]:list)if(n.first>best){best=n.first;out[program].module=n.second;}}
 EvtClose(values);EvtClose(results);return true;
}
struct Reader::State {PDH_HQUERY query=nullptr;PDH_HCOUNTER engine=nullptr,pagesIn=nullptr,idle=nullptr,transfer=nullptr;bool ok=false,primed=false;
 ULONGLONG crashesAt=0;bool crashesRead=false;std::map<std::wstring,Crashes> crashes;};
Reader::Reader():state_(new State){
 if(PdhOpenQueryW(nullptr,0,&state_->query)!=ERROR_SUCCESS){state_->query=nullptr;return;}
 state_->ok=PdhAddEnglishCounterW(state_->query,L"\\GPU Engine(*)\\Utilization Percentage",0,&state_->engine)==ERROR_SUCCESS;
 // Pressure counters are optional one by one: a counter Windows does not offer stays unread.
 if(PdhAddEnglishCounterW(state_->query,L"\\Memory\\Pages Input/sec",0,&state_->pagesIn)!=ERROR_SUCCESS)state_->pagesIn=nullptr;
 if(PdhAddEnglishCounterW(state_->query,L"\\PhysicalDisk(_Total)\\% Idle Time",0,&state_->idle)!=ERROR_SUCCESS)state_->idle=nullptr;
 if(PdhAddEnglishCounterW(state_->query,L"\\PhysicalDisk(_Total)\\Avg. Disk sec/Transfer",0,&state_->transfer)!=ERROR_SUCCESS)state_->transfer=nullptr;
}
Reader::~Reader(){if(state_->query)PdhCloseQuery(state_->query);delete state_;}
template<class Visit> static bool each(PDH_HCOUNTER counter,Visit visit){
 DWORD bytes=0,count=0;auto status=PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE|PDH_FMT_NOCAP100,&bytes,&count,nullptr);if(status!=static_cast<PDH_STATUS>(PDH_MORE_DATA))return status==ERROR_SUCCESS;
 std::vector<BYTE> buffer(bytes);auto items=reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());status=PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE|PDH_FMT_NOCAP100,&bytes,&count,items);if(status!=ERROR_SUCCESS)return false;
 for(DWORD i=0;i<count;++i)if(items[i].szName&&(items[i].FmtValue.CStatus==PDH_CSTATUS_VALID_DATA||items[i].FmtValue.CStatus==PDH_CSTATUS_NEW_DATA))visit(std::wstring(items[i].szName),items[i].FmtValue.doubleValue);return true;
}
static void connections(Reading& out){
 const auto table=[](ULONG family,auto read,auto visit)->bool{DWORD size=0;if(read(nullptr,&size,FALSE,family)!=ERROR_INSUFFICIENT_BUFFER)return false;for(int tries=0;tries<3;++tries){std::vector<BYTE> buffer(size+1024);size=static_cast<DWORD>(buffer.size());const auto status=read(buffer.data(),&size,FALSE,family);if(status==NO_ERROR){visit(buffer.data());return true;}if(status!=ERROR_INSUFFICIENT_BUFFER)return false;}return false;};
 const auto tcp=[](PVOID b,PDWORD s,BOOL o,ULONG f){return GetExtendedTcpTable(b,s,o,f,TCP_TABLE_OWNER_PID_ALL,0);};const auto udp=[](PVOID b,PDWORD s,BOOL o,ULONG f){return GetExtendedUdpTable(b,s,o,f,UDP_TABLE_OWNER_PID,0);};
 const auto add=[&](DWORD pid,DWORD state,unsigned short port,bool listening){auto& n=out.net[pid];if(state==MIB_TCP_STATE_ESTAB)++n.established;if(listening){++n.listening;if(std::find(n.ports.begin(),n.ports.end(),port)==n.ports.end()&&n.ports.size()<32)n.ports.push_back(port);}};
 bool any=table(AF_INET,tcp,[&](BYTE* b){auto t=reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(b);for(DWORD i=0;i<t->dwNumEntries;++i){const auto& r=t->table[i];add(r.dwOwningPid,r.dwState,ntohs(static_cast<u_short>(r.dwLocalPort)),r.dwState==MIB_TCP_STATE_LISTEN);}});
 any=table(AF_INET6,tcp,[&](BYTE* b){auto t=reinterpret_cast<MIB_TCP6TABLE_OWNER_PID*>(b);for(DWORD i=0;i<t->dwNumEntries;++i){const auto& r=t->table[i];add(r.dwOwningPid,r.dwState,ntohs(static_cast<u_short>(r.dwLocalPort)),r.dwState==MIB_TCP_STATE_LISTEN);}})||any;
 any=table(AF_INET,udp,[&](BYTE* b){auto t=reinterpret_cast<MIB_UDPTABLE_OWNER_PID*>(b);for(DWORD i=0;i<t->dwNumEntries;++i)add(t->table[i].dwOwningPid,0,ntohs(static_cast<u_short>(t->table[i].dwLocalPort)),true);})||any;
 any=table(AF_INET6,udp,[&](BYTE* b){auto t=reinterpret_cast<MIB_UDP6TABLE_OWNER_PID*>(b);for(DWORD i=0;i<t->dwNumEntries;++i)add(t->table[i].dwOwningPid,0,ntohs(static_cast<u_short>(t->table[i].dwLocalPort)),true);})||any;
 out.netRead=any;
}
NetworkCounters readAdapters(){
 // Count each active physical interface once. Virtual switches can expose the same bytes a second time.
 MIB_IF_TABLE2* raw=nullptr;
 if(GetIfTable2(&raw)!=NO_ERROR||!raw)return {};
 std::unique_ptr<MIB_IF_TABLE2,decltype(&FreeMibTable)> adapters(raw,FreeMibTable);
 NetworkCounters out;out.source=NetworkSource::PhysicalAdapters;out.at=GetTickCount64();
 for(ULONG i=0;i<adapters->NumEntries;++i){const auto& a=adapters->Table[i];
  if(a.InterfaceAndOperStatusFlags.HardwareInterface&&a.OperStatus==IfOperStatusUp&&a.Type!=IF_TYPE_SOFTWARE_LOOPBACK)
   out.adapters.emplace(a.InterfaceLuid.Value,Octets{a.InOctets,a.OutOctets});
 }
 return out;
}
static double single(PDH_HCOUNTER counter){PDH_FMT_COUNTERVALUE value{};if(!counter||PdhGetFormattedCounterValue(counter,PDH_FMT_DOUBLE|PDH_FMT_NOCAP100,nullptr,&value)!=ERROR_SUCCESS||(value.CStatus!=PDH_CSTATUS_VALID_DATA&&value.CStatus!=PDH_CSTATUS_NEW_DATA))return -1.0;return value.doubleValue;}
// Handles, GDI and USER objects and private bytes of every process this account can query (no administrator rights needed
// for its own processes; protected ones stay unread).
static void readThreadStates(Reading& out){
 using Query=NTSTATUS(NTAPI*)(SYSTEM_INFORMATION_CLASS,PVOID,ULONG,PULONG);
 const auto address=GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQuerySystemInformation");
 Query query=nullptr;std::memcpy(&query,&address,sizeof(query));
 if(!query)return;
 ULONG size=128*1024;
 for(int attempt=0;attempt<4&&size<=16*1024*1024;++attempt){
  std::vector<BYTE> data(size);ULONG needed=0;
  if(query(SystemProcessInformation,data.data(),size,&needed)<0){if(needed<=size)return;size=needed;continue;}
  const auto end=std::min<std::size_t>(size,needed?needed:size);
  for(std::size_t offset=0;offset+sizeof(SYSTEM_PROCESS_INFORMATION)<=end;){
   const auto* p=reinterpret_cast<const SYSTEM_PROCESS_INFORMATION*>(data.data()+offset);
   const auto available=p->NextEntryOffset?p->NextEntryOffset:end-offset;
   if(available<sizeof(*p)||available>end-offset)break;
   const auto pid=static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(p->UniqueProcessId));
   if(pid==4){auto& count=out.counts[4];if(count.handles<0.0)count.handles=p->HandleCount;}
   else if(pid&&p->NumberOfThreads&&p->NumberOfThreads<=(available-sizeof(*p))/sizeof(SYSTEM_THREAD_INFORMATION)){
    const auto* threads=reinterpret_cast<const SYSTEM_THREAD_INFORMATION*>(p+1);
    constexpr ULONG waiting=5,suspended=5,wrSuspended=12;
    if(std::all_of(threads,threads+p->NumberOfThreads,[=](const auto& t){
     return t.ThreadState==waiting&&(t.WaitReason==suspended||t.WaitReason==wrSuspended);
    }))out.suspended.insert(pid);
   }
   if(!p->NextEntryOffset)break;
   offset+=p->NextEntryOffset;
  }
  return;
 }
}
void readCounts(Reading& out){
 std::vector<DWORD> pids(4096);DWORD bytes=0;if(!K32EnumProcesses(pids.data(),static_cast<DWORD>(pids.size()*sizeof(DWORD)),&bytes))return;pids.resize(bytes/sizeof(DWORD));
 for(const DWORD pid:pids){if(!pid)continue;HANDLE h=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!h)continue;Counts c;DWORD n=0;
  if(GetProcessHandleCount(h,&n))c.handles=n;
  SetLastError(ERROR_SUCCESS);const DWORD gdi=GetGuiResources(h,GR_GDIOBJECTS);if(gdi||GetLastError()==ERROR_SUCCESS)c.gdi=gdi;
  SetLastError(ERROR_SUCCESS);const DWORD user=GetGuiResources(h,GR_USEROBJECTS);if(user||GetLastError()==ERROR_SUCCESS)c.user=user;
  PROCESS_MEMORY_COUNTERS_EX m{};m.cb=sizeof(m);if(GetProcessMemoryInfo(h,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m),sizeof(m)))c.privateMB=static_cast<double>(m.PrivateUsage)/1048576.0;
  CloseHandle(h);out.counts[pid]=c;}
 readThreadStates(out);
}
// Visible top-level windows by process; Windows marks a window not responding after about 5 s without an answer.
void readWindows(Reading& out){
 out.windowsRead=EnumWindows([](HWND w,LPARAM p)->BOOL{if(!IsWindowVisible(w)||GetWindow(w,GW_OWNER))return TRUE;DWORD pid=0;GetWindowThreadProcessId(w,&pid);if(!pid)return TRUE;
  auto& map=*reinterpret_cast<std::map<DWORD,bool>*>(p);auto& hung=map[pid];hung=hung||IsHungAppWindow(w);return TRUE;},reinterpret_cast<LPARAM>(&out.windows))!=FALSE;
}
void readServices(Reading& out){
 SC_HANDLE manager=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_ENUMERATE_SERVICE);if(!manager)return;
 DWORD needed=0,returned=0,resume=0;std::vector<BYTE> buffer;
 for(int attempt=0;attempt<3;++attempt){
  if(EnumServicesStatusExW(manager,SC_ENUM_PROCESS_INFO,SERVICE_WIN32,SERVICE_ACTIVE,buffer.empty()?nullptr:buffer.data(),static_cast<DWORD>(buffer.size()),&needed,&returned,&resume,nullptr)){
   const auto* s=reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buffer.data());
   for(DWORD i=0;i<returned;++i){const DWORD pid=s[i].ServiceStatusProcess.dwProcessId;if(!pid||!s[i].lpServiceName)continue;auto& names=out.services[pid];if(!names.empty())names+=L", ";names+=s[i].lpServiceName;}
   out.servicesRead=true;break;}
  if(GetLastError()!=ERROR_MORE_DATA||needed>16u*1024u*1024u)break;
  buffer.assign(static_cast<std::size_t>(needed)+4096u,0);resume=0;out.services.clear();}
 CloseServiceHandle(manager);
}
Reading Reader::read(){
 Reading out;connections(out);readCounts(out);readWindows(out);readServices(out);
 // The crash history changes slowly: read it at the first call and then every 10 minutes.
 if(!state_->crashesAt||GetTickCount64()-state_->crashesAt>=10*verdicts::Minute){state_->crashesRead=readCrashes(state_->crashes);state_->crashesAt=GetTickCount64();}
 out.crashesRead=state_->crashesRead;out.crashes=state_->crashes;
 if(state_->query&&PdhCollectQueryData(state_->query)==ERROR_SUCCESS){
  const bool fresh=!state_->primed;state_->primed=true; // rates need two collections
  if(!fresh){const double idle=single(state_->idle),transfer=single(state_->transfer);
   out.pressure={single(state_->pagesIn),idle<0.0?-1.0:(std::max)(0.0,100.0-(std::min)(idle,100.0)),transfer<0.0?-1.0:transfer*1000.0};}
  if(!fresh&&state_->ok){const bool engines=each(state_->engine,[&](const std::wstring& name,double value){DWORD pid=0;std::wstring engine;if(parseInstance(name,pid,engine))addEngine(out.gpu[pid],engine,value);});out.gpuRead=engines;}
 }
 return out;
}
namespace {
struct Verify {WINTRUST_DATA data{};GUID action=WINTRUST_ACTION_GENERIC_VERIFY_V2;LONG status=TRUST_E_NOSIGNATURE;std::wstring publisher;
 void run(){data.cbStruct=sizeof(data);data.dwUIChoice=WTD_UI_NONE;data.fdwRevocationChecks=WTD_REVOKE_NONE;data.dwProvFlags=WTD_CACHE_ONLY_URL_RETRIEVAL|WTD_REVOCATION_CHECK_NONE;data.dwStateAction=WTD_STATEACTION_VERIFY;
  status=WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE),&action,&data);
  if(status==ERROR_SUCCESS)if(auto provider=WTHelperProvDataFromStateData(data.hWVTStateData))if(auto signer=WTHelperGetProvSignerFromChain(provider,0,FALSE,0))if(signer->csCertChain&&signer->pasCertChain&&signer->pasCertChain[0].pCert){wchar_t name[256]{};const auto cert=signer->pasCertChain[0].pCert;
   char organisation[]=szOID_ORGANIZATION_NAME;
   if(CertGetNameStringW(cert,CERT_NAME_ATTR_TYPE,0,organisation,name,256)>1||
      CertGetNameStringW(cert,CERT_NAME_SIMPLE_DISPLAY_TYPE,0,nullptr,name,256)>1)publisher=name;}
  data.dwStateAction=WTD_STATEACTION_CLOSE;WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE),&action,&data);}
};
// A catalog that lists the file's hash (Windows' own files are mostly signed this way). SHA-256 first, SHA-1 for older catalogs.
bool catalog(const std::wstring& path,HANDLE file,verdicts::Trust& out){
 using Acquire2=BOOL(WINAPI*)(HCATADMIN*,const GUID*,PCWSTR,PCCERT_STRONG_SIGN_PARA,DWORD);using Hash2=BOOL(WINAPI*)(HCATADMIN,HANDLE,DWORD*,BYTE*,DWORD);
 const auto module=GetModuleHandleW(L"wintrust.dll");const auto acquire2=module?reinterpret_cast<Acquire2>(reinterpret_cast<void*>(GetProcAddress(module,"CryptCATAdminAcquireContext2"))):nullptr;const auto hash2=module?reinterpret_cast<Hash2>(reinterpret_cast<void*>(GetProcAddress(module,"CryptCATAdminCalcHashFromFileHandle2"))):nullptr;
 for(int pass=0;pass<2;++pass){
  HCATADMIN admin=nullptr;const bool strong=pass==0;if(strong&&!(acquire2&&hash2))continue;
  if(!(strong?acquire2(&admin,nullptr,BCRYPT_SHA256_ALGORITHM,nullptr,0):CryptCATAdminAcquireContext(&admin,nullptr,0)))continue;
  DWORD size=0;std::vector<BYTE> hash;SetFilePointer(file,0,nullptr,FILE_BEGIN);
  if(strong?hash2(admin,file,&size,nullptr,0)||GetLastError()==ERROR_INSUFFICIENT_BUFFER:CryptCATAdminCalcHashFromFileHandle(file,&size,nullptr,0)||GetLastError()==ERROR_INSUFFICIENT_BUFFER){hash.resize(size);SetFilePointer(file,0,nullptr,FILE_BEGIN);if(!(strong?hash2(admin,file,&size,hash.data(),0):CryptCATAdminCalcHashFromFileHandle(file,&size,hash.data(),0)))hash.clear();}
  bool found=false;
  if(!hash.empty())if(HCATINFO info=CryptCATAdminEnumCatalogFromHash(admin,hash.data(),size,0,nullptr)){
   CATALOG_INFO details{};details.cbStruct=sizeof(details);
   if(CryptCATCatalogInfoFromContext(info,&details,0)){std::wstring tag;wchar_t hex[3];for(BYTE b:hash){swprintf_s(hex,L"%02X",b);tag+=hex;}
    WINTRUST_CATALOG_INFO member{};member.cbStruct=sizeof(member);member.pcwszCatalogFilePath=details.wszCatalogFile;member.pcwszMemberFilePath=path.c_str();member.hMemberFile=file;member.pcwszMemberTag=tag.c_str();member.pbCalculatedFileHash=hash.data();member.cbCalculatedFileHash=size;member.hCatAdmin=admin;
    Verify verify;verify.data.dwUnionChoice=WTD_CHOICE_CATALOG;verify.data.pCatalog=&member;verify.run();found=true;
    out.state=verify.status==ERROR_SUCCESS?verdicts::Signed::Signed:verdicts::Signed::Invalid;out.publisher=verify.publisher;}
   CryptCATAdminReleaseCatalogContext(admin,info,0);}
  CryptCATAdminReleaseContext(admin,0);if(found)return true;}
 return false;
}
}
std::wstring runtimeDigest(const std::wstring& path){
 HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
  FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
 if(file==INVALID_HANDLE_VALUE)return {};
 HCRYPTPROV provider=0;HCRYPTHASH hash=0;
 bool ok=bench_log::plainHandle(file,path)&&CryptAcquireContextW(&provider,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT)
  &&CryptCreateHash(provider,CALG_SHA_256,0,0,&hash);
 BYTE block[65536];DWORD read=0;
 while(ok){
  if(!ReadFile(file,block,sizeof(block),&read,nullptr)){ok=false;break;}
  if(!read)break;
  ok=CryptHashData(hash,block,read,0)!=FALSE;
 }
 BYTE digest[32]{};DWORD size=sizeof(digest);
 if(ok)ok=CryptGetHashParam(hash,HP_HASHVAL,digest,&size,0)&&size==sizeof(digest);
 if(hash)CryptDestroyHash(hash);if(provider)CryptReleaseContext(provider,0);CloseHandle(file);
 std::wstring hex;
 if(ok)for(const auto b:digest){hex+=L"0123456789abcdef"[b>>4];hex+=L"0123456789abcdef"[b&15];}
 return hex;
}
bool matchesRuntimeFile(const std::wstring& root,const std::wstring& path,const std::wstring& relative,const std::wstring& digest){
 return !root.empty()&&digest.size()==64&&_wcsicmp((root+L"\\"+relative).c_str(),path.c_str())==0&&runtimeDigest(path)==digest;
}
static std::wstring runningRuntime(){
 wchar_t local[32768]{},image[32768]{};
 const DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,_countof(local));
 const DWORD m=GetModuleFileNameW(nullptr,image,_countof(image));
 if(!n||n>=_countof(local)||!m||m>=_countof(image))return {};
 const auto prefix=std::wstring(local)+L"\\Waymark\\Runtime-";
 const std::wstring path(image,m);
 if(path.size()<=prefix.size()||_wcsnicmp(path.c_str(),prefix.c_str(),prefix.size())!=0)return {};
 const auto end=path.find(L'\\',prefix.size());
 if(end==std::wstring::npos||end==prefix.size())return {};
 const auto root=path.substr(0,end);
 return bench_log::plainFolder(root)?root:std::wstring();
}
verdicts::Trust trust(const std::wstring& path){
 verdicts::Trust out;if(path.empty())return out;
 static const auto root=runningRuntime();
 if(!root.empty()&&path.size()>root.size()&&path[root.size()]==L'\\'&&_wcsnicmp(root.c_str(),path.c_str(),root.size())==0){
  const auto relative=path.substr(root.size()+1);
  const auto manifest=runtime_home::readStamp(root);
  const auto record=std::find_if(manifest.begin(),manifest.end(),[&](const auto& entry){return _wcsicmp(entry.first.c_str(),relative.c_str())==0;});
  if(record!=manifest.end()&&matchesRuntimeFile(root,path,record->first,record->second.digest))
   return {verdicts::Signed::Waymark,L"Waymark runtime"};
 }
 HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);if(file==INVALID_HANDLE_VALUE)return out;
 WINTRUST_FILE_INFO info{};info.cbStruct=sizeof(info);info.pcwszFilePath=path.c_str();info.hFile=file;
 Verify embedded;embedded.data.dwUnionChoice=WTD_CHOICE_FILE;embedded.data.pFile=&info;embedded.run();
 if(embedded.status==ERROR_SUCCESS){out.state=verdicts::Signed::Signed;out.publisher=embedded.publisher;}
 else if(embedded.status==TRUST_E_NOSIGNATURE||embedded.status==TRUST_E_SUBJECT_FORM_UNKNOWN||embedded.status==TRUST_E_PROVIDER_UNKNOWN){if(!catalog(path,file,out))out.state=verdicts::Signed::Unsigned;}
 else out.state=verdicts::Signed::Invalid;
 CloseHandle(file);return out;
}
}
