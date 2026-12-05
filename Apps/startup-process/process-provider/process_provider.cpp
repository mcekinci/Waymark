#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 1
#endif
#include "process_provider.hpp"
#include <tlhelp32.h>
#include <psapi.h>
#include <winternl.h>
#include <limits>
#include <set>
#include <cstring>
#pragma comment(lib,"psapi.lib")
namespace process_provider {
namespace {
constexpr std::size_t maxRows=100000,maxPath=32768,maxPayload=64*1024*1024;
DWORD errorCode(){const auto error=GetLastError();return error?error:ERROR_GEN_FAILURE;}
template<class T> void failed(Value<T>& value,DWORD error){value.value.reset();value.error=error?error:ERROR_GEN_FAILURE;value.state=value.error==ERROR_ACCESS_DENIED?Knowledge::Denied:value.error==ERROR_NOT_SUPPORTED||value.error==ERROR_CALL_NOT_IMPLEMENTED||value.error==ERROR_PROC_NOT_FOUND?Knowledge::Unsupported:Knowledge::Failed;}
template<class T> void known(Value<T>& value,T data){value.value=std::move(data);value.error=0;value.state=Knowledge::Known;}
struct Handle {
 HANDLE value=nullptr;
 ~Handle(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
 DWORD close(){if(!value||value==INVALID_HANDLE_VALUE)return 0;const auto h=value;value=nullptr;return CloseHandle(h)?0:errorCode();}
};
std::uint64_t number(const FILETIME& time){return (std::uint64_t(time.dwHighDateTime)<<32)|time.dwLowDateTime;}
void reject(Entry& row,unsigned fields,DWORD error){failed(row.identity,error);failed(row.times,error);if(fields&Image)failed(row.image,error);if(fields&MemoryUsage)failed(row.memory,error);if(fields&IoCounters)failed(row.io,error);if(fields&Handles)failed(row.handles,error);if(fields&Session)failed(row.session,error);}
void imagePath(HANDLE handle,Value<std::wstring>& value){
 for(const DWORD capacity:{512UL,static_cast<DWORD>(maxPath)}){
  std::wstring text(capacity,L'\0');DWORD size=capacity;
  if(!QueryFullProcessImageNameW(handle,0,text.data(),&size)){const auto error=errorCode();if(error==ERROR_INSUFFICIENT_BUFFER&&capacity<maxPath)continue;failed(value,error);return;}
  if(!size||size>=capacity||text[size]!=L'\0'||text.find(L'\0')!=size){failed(value,ERROR_INVALID_DATA);return;}
  known(value,std::wstring(text.data(),size));return;
 }
}
// Query the image name only. A PID-based result never grants action eligibility.
void fallbackImage(Entry& row){
 if(row.pid<=4||row.image.value||row.image.error!=ERROR_ACCESS_DENIED)return;
 struct ProcessIdInformation {HANDLE process;UNICODE_STRING image;};
 constexpr ULONG SystemProcessIdInformation=88;
 using Query=NTSTATUS(NTAPI*)(ULONG,PVOID,ULONG,PULONG);
 static const Query query=[]{
  const auto address=GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQuerySystemInformation");
  Query fn=nullptr;std::memcpy(&fn,&address,sizeof(fn));return fn;
 }();
 if(!query)return;
 std::wstring buffer(32767,L'\0');
 ProcessIdInformation result{reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(row.pid)),
  {0,static_cast<USHORT>(buffer.size()*sizeof(wchar_t)),buffer.data()}};
 if(query(SystemProcessIdInformation,&result,sizeof(result),nullptr)<0||result.image.Buffer!=buffer.data()||
    !result.image.Length||result.image.Length%sizeof(wchar_t)||result.image.Length>buffer.size()*sizeof(wchar_t))return;
 buffer.resize(result.image.Length/sizeof(wchar_t));
 const auto slash=buffer.find_last_of(L"\\/");
 if(_wcsicmp(buffer.c_str()+(slash==std::wstring::npos?0:slash+1),row.snapshotName.c_str())!=0)return;
 if(buffer.rfind(L"\\??\\",0)==0)buffer.erase(0,4);
 if(buffer.rfind(L"\\Device\\",0)==0){
  const DWORD drives=GetLogicalDrives();
  for(unsigned i=0;i<26;++i)if(drives&(1u<<i)){
   const wchar_t drive[]={static_cast<wchar_t>(L'A'+i),L':',L'\0'};
   wchar_t device[512]{};
   if(!QueryDosDeviceW(drive,device,_countof(device)))continue;
   const auto len=wcslen(device);
   if(len<buffer.size()&&buffer[len]==L'\\'&&_wcsnicmp(buffer.c_str(),device,len)==0){buffer.replace(0,len,drive);break;}
  }
 }
 known(row.image,std::move(buffer));
}
DWORD inspect(Entry& row,unsigned fields){
 Handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,row.pid)};
 if(!process.value){reject(row,fields,errorCode());if(fields&Image)fallbackImage(row);return 0;}
 FILETIME created{},unusedExit{},kernel{},user{};
 if(!GetProcessTimes(process.value,&created,&unusedExit,&kernel,&user)){const auto error=errorCode();failed(row.identity,error);failed(row.times,error);}
 else if(!number(created)){failed(row.identity,ERROR_INVALID_DATA);failed(row.times,ERROR_INVALID_DATA);}
 else {known(row.identity,Identity{row.pid,number(created)});const auto tick=GetTickCount64();if(tick>std::numeric_limits<std::uint64_t>::max()/10000)failed(row.times,ERROR_ARITHMETIC_OVERFLOW);else known(row.times,Times{number(kernel),number(user),tick*10000});}
 if(fields&Image)imagePath(process.value,row.image);
 if((fields&ActionSafety)&&row.identity.value&&row.image.value)
  row.safety=actionSafety(process.value,row.pid,*row.image.value);
 if(fields&Image)fallbackImage(row);
 if(fields&MemoryUsage){PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof(memory);if(!GetProcessMemoryInfo(process.value,reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&memory),sizeof(memory)))failed(row.memory,errorCode());else if(memory.cb!=sizeof(memory))failed(row.memory,ERROR_INVALID_DATA);else known(row.memory,Memory{memory.WorkingSetSize,memory.PeakWorkingSetSize,memory.PrivateUsage,memory.PageFaultCount,memory.QuotaPagedPoolUsage,memory.QuotaNonPagedPoolUsage,memory.QuotaPeakPagedPoolUsage,memory.QuotaPeakNonPagedPoolUsage});}
 if(fields&IoCounters){IO_COUNTERS io{};if(!GetProcessIoCounters(process.value,&io))failed(row.io,errorCode());else known(row.io,Io{io.ReadOperationCount,io.WriteOperationCount,io.OtherOperationCount,io.ReadTransferCount,io.WriteTransferCount,io.OtherTransferCount});}
 if(fields&Handles){DWORD count=0;if(!GetProcessHandleCount(process.value,&count))failed(row.handles,errorCode());else known(row.handles,static_cast<std::uint64_t>(count));}
 if(fields&Session){DWORD id=0;if(!ProcessIdToSessionId(row.pid,&id))failed(row.session,errorCode());else known(row.session,id);}
 return process.close();
}
bool complete(const Entry& row,unsigned fields){return row.identity.value&&row.times.value&&(!(fields&Image)||row.image.value)&&(!(fields&MemoryUsage)||row.memory.value)&&(!(fields&IoCounters)||row.io.value)&&(!(fields&Handles)||row.handles.value)&&(!(fields&Session)||row.session.value);}
}
Value<std::wstring> readImagePath(HANDLE handle){
 Value<std::wstring> value;
 imagePath(handle,value);
 return value;
}

process_core::Safety actionSafety(HANDLE handle,DWORD pid,const std::wstring& path){
 process_core::Safety safety;
 safety.self=pid==GetCurrentProcessId();
 if(safety.self){safety.assessment=Knowledge::Known;return safety;}
 static const auto ownedRoot=[]{
  auto image=readImagePath(GetCurrentProcess());
  if(!image.value)return std::wstring{};
  auto module=std::move(*image.value);
  const auto slash=module.find_last_of(L'\\');
  if(slash==module.npos)return std::wstring{};
  module.resize(slash+1);
  auto folded=module;
  for(auto& character:folded)if(character>=L'A'&&character<=L'Z')character+=L'a'-L'A';
  const auto apps=folded.rfind(L"\\apps\\legacy\\");
  if(apps!=module.npos)module.resize(apps+1);
  return module;
 }();
 if(!pid||ownedRoot.empty()||path.empty())return safety;
 safety.owned=path.size()>=ownedRoot.size()&&CompareStringOrdinal(path.data(),static_cast<int>(ownedRoot.size()),
     ownedRoot.data(),static_cast<int>(ownedRoot.size()),TRUE)==CSTR_EQUAL;
 if(safety.owned){safety.assessment=Knowledge::Known;return safety;}
 using Critical=BOOL(WINAPI*)(HANDLE,PBOOL);
 static const auto critical=[]{
  const auto kernel=GetModuleHandleW(L"kernel32.dll");
  const auto address=kernel?GetProcAddress(kernel,"IsProcessCritical"):nullptr;
  Critical query=nullptr;
  static_assert(sizeof(query)==sizeof(address));
  std::memcpy(&query,&address,sizeof(query));
  return query;
 }();
 if(!critical){safety.assessment=Knowledge::Unsupported;return safety;}
 BOOL isCritical=FALSE;
 PROCESS_PROTECTION_LEVEL_INFORMATION protection{};
 if(!critical(handle,&isCritical)||!GetProcessInformation(handle,ProcessProtectionLevelInfo,&protection,sizeof(protection))){
  safety.assessment=GetLastError()==ERROR_ACCESS_DENIED?Knowledge::Denied:Knowledge::Failed;
  return safety;
 }
 safety.assessment=Knowledge::Known;
 safety.critical=isCritical!=FALSE;
 safety.protectedTarget=protection.ProtectionLevel!=PROTECTION_LEVEL_NONE;
 return safety;
}

Frame capture(unsigned fields,const Cancel& cancel){
 Frame frame;Handle snapshot;bool started=false,partial=false,canceled=false;std::size_t charged=0;
 if((fields&~(All|ActionSafety))||((fields&ActionSafety)&&!(fields&Image))){frame.error=ERROR_INVALID_PARAMETER;return frame;}
 try{
  if(cancel&&cancel()){frame.state=State::Canceled;frame.error=ERROR_CANCELLED;return frame;}
  snapshot.value=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
  if(snapshot.value==INVALID_HANDLE_VALUE){frame.error=errorCode();frame.state=frame.error==ERROR_ACCESS_DENIED?State::Denied:State::Failed;return frame;}
  std::set<DWORD> observed;PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
  BOOL more=Process32FirstW(snapshot.value,&entry);
  if(!more){frame.error=errorCode();frame.enumerationComplete=frame.error==ERROR_NO_MORE_FILES;if(frame.enumerationComplete)frame.error=0;}
  else started=true;
  while(more){
   if(cancel&&cancel()){canceled=true;frame.error=ERROR_CANCELLED;break;}
   if(frame.rows.size()==maxRows){partial=true;frame.error=ERROR_MORE_DATA;break;}
   if(entry.dwSize!=sizeof(entry)||!observed.insert(entry.th32ProcessID).second){partial=true;frame.error=ERROR_INVALID_DATA;break;}
   std::size_t length=0;while(length<MAX_PATH&&entry.szExeFile[length])++length;
   if(length==MAX_PATH){partial=true;frame.error=ERROR_INVALID_DATA;break;}
   Entry row;row.pid=entry.th32ProcessID;row.parentPidUnverified=entry.th32ParentProcessID;row.threadsObserved=entry.cntThreads;row.snapshotName.assign(entry.szExeFile,length);
   const auto cleanup=inspect(row,fields);const auto cost=sizeof(Entry)+sizeof(wchar_t)*(row.snapshotName.size()+(row.image.value?row.image.value->size():0));
   if(cost>maxPayload-charged){partial=true;frame.error=cleanup?cleanup:ERROR_MORE_DATA;break;}charged+=cost;
   partial=partial||!complete(row,fields);frame.rows.push_back(std::move(row));
   if(cleanup){frame.error=cleanup;partial=true;break;}
   entry={};entry.dwSize=sizeof(entry);more=Process32NextW(snapshot.value,&entry);
   if(!more){frame.error=errorCode();frame.enumerationComplete=frame.error==ERROR_NO_MORE_FILES;if(frame.enumerationComplete)frame.error=0;else partial=true;}
  }
 }catch(const std::bad_alloc&){frame.error=ERROR_NOT_ENOUGH_MEMORY;partial=started;}
 catch(...){frame.error=ERROR_UNHANDLED_EXCEPTION;partial=started;}
 const auto cleanup=snapshot.close();if(cleanup){frame.error=cleanup;frame.enumerationComplete=false;partial=started;}
 frame.identitiesComplete=frame.enumerationComplete;
 for(const auto& row:frame.rows)if(!row.identity.value)frame.identitiesComplete=false;
 frame.state=canceled?State::Canceled:partial?State::Partial:frame.error?(frame.error==ERROR_ACCESS_DENIED?State::Denied:State::Failed):frame.rows.empty()?State::Empty:State::Known;
 return frame;
}
}
