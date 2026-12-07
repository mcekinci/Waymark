#pragma once
// What Windows itself knows about an adapter: the drivers already on this PC, the installed one, why a driver did not
// load, and an installation on one device only. Everything here is read-only except installOne, which runs only after
// the technician has confirmed.
#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <devguid.h>
#include <devpropdef.h>
#include <winevt.h>
#include <winternl.h>
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#pragma comment(lib,"wevtapi.lib")
namespace net_windows {
namespace fs=std::filesystem;
inline constexpr wchar_t pathTooLong[]=L"This driver's folder path is too long to install. Move it to a shorter folder and try again.";
inline fs::path plainPath(const fs::path& path){
 const auto& text=path.native();
 if(_wcsnicmp(text.c_str(),L"\\\\?\\UNC\\",8)==0)return L"\\\\"+text.substr(8);
 if(text.compare(0,4,L"\\\\?\\")==0&&text.size()>6&&text[5]==L':')return text.substr(4);
 return path;
}
inline fs::path ioPath(const fs::path& path){
 auto normal=path.lexically_normal().make_preferred();
 const auto& text=normal.native();
 if(!normal.is_absolute()||
    text.compare(0,4,L"\\\\?\\")==0||text.compare(0,4,L"\\\\.\\")==0)return normal;
 if(text.compare(0,2,L"\\\\")==0)return L"\\\\?\\UNC\\"+text.substr(2);
 return L"\\\\?\\"+text;
}
inline bool setupPath(const fs::path& path){return path.native().size()<MAX_PATH;}
inline std::wstring environment(const wchar_t* name){
 const DWORD size=GetEnvironmentVariableW(name,nullptr,0);
 if(!size)return {};
 std::wstring value(size,L'\0');
 const DWORD used=GetEnvironmentVariableW(name,value.data(),size);
 if(!used||used>=size)return {};
 value.resize(used);return value;
}
inline std::wstring directoryPath(UINT (WINAPI* get)(LPWSTR,UINT)){
 const UINT size=get(nullptr,0);
 if(!size)return {};
 std::wstring value(size,L'\0');
 const UINT used=get(value.data(),size);
 if(!used||used>=size)return {};
 value.resize(used);return value;
}
// The second slot of "%Desc%=section,first,second" holds IDs too, and the first may be empty.
inline std::vector<std::wstring> models(const SP_DRVINFO_DETAIL_DATA_W* detail,DWORD bytes){
 std::vector<std::wstring> out;const size_t room=(bytes-FIELD_OFFSET(SP_DRVINFO_DETAIL_DATA_W,HardwareID))/sizeof(wchar_t);
 const wchar_t* text=detail->HardwareID;
 const auto add=[&](size_t from,size_t end){
  while(from<end&&text[from]){size_t to=from;while(to<end&&text[to])++to;if(to==end)return;out.emplace_back(text+from,to-from);from=to+1;}};
 size_t first=0;while(first<room&&text[first])++first;
 if(first&&first<room)out.emplace_back(text,first);
 const size_t from=detail->CompatIDsOffset,length=detail->CompatIDsLength;
 if(length&&from<room&&length<=room-from)add(from,from+length);
 return out;}
inline std::wstring lower(std::wstring s){for(auto& c:s)c=wchar_t(std::towlower(c));return s;}
inline std::wstring leaf(const std::wstring& path){const auto at=path.find_last_of(L"\\/");return at==std::wstring::npos?path:path.substr(at+1);}
inline bool driverClass(const GUID& g){return IsEqualGUID(g,GUID_DEVCLASS_NET)||IsEqualGUID(g,GUID_DEVCLASS_BLUETOOTH);}
inline bool netInf(const wchar_t* inf){GUID cls{};wchar_t name[MAX_CLASS_NAME_LEN]{};return wcslen(inf)<MAX_PATH&&SetupDiGetINFClassW(inf,&cls,name,MAX_CLASS_NAME_LEN,nullptr)&&driverClass(cls);}
inline bool signedNetInf(const wchar_t* inf,SP_INF_SIGNER_INFO_W& signer){
 signer.cbSize=sizeof(signer);return netInf(inf)&&SetupVerifyInfFileW(inf,nullptr,&signer);}
// An unclassified device stays listed unless its PCI class, or its bus, says that it is not a network or radio device.
inline bool relevant(const GUID& g,const std::vector<std::wstring>& ids){
 if(driverClass(g))return true;
 static const GUID none{};if(!IsEqualGUID(g,none)&&!IsEqualGUID(g,GUID_DEVCLASS_UNKNOWN))return false;
 for(auto& id:ids){const auto s=lower(id);if(s.find(L"&cc_02")!=std::wstring::npos||s.find(L"&cc_0d")!=std::wstring::npos)return true;}
 for(auto& id:ids){const auto s=lower(id);if(s.find(L"&cc_")!=std::wstring::npos||s.rfind(L"acpi\\",0)==0)return false;}
 return true;}
inline std::wstring versionText(DWORDLONG v){
 return std::to_wstring(WORD(v>>48))+L"."+std::to_wstring(WORD(v>>32))+L"."+std::to_wstring(WORD(v>>16))+L"."+std::to_wstring(WORD(v));}
inline std::wstring dateText(const FILETIME& f){
 SYSTEMTIME t{};if((!f.dwHighDateTime&&!f.dwLowDateTime)||!FileTimeToSystemTime(&f,&t))return L"";
 wchar_t text[24];swprintf_s(text,L"%04u-%02u-%02u",t.wYear,t.wMonth,t.wDay);return text;}
inline std::wstring windowsFolder(){return directoryPath(GetSystemWindowsDirectoryW);}

struct Installed {
 std::wstring inf,version,provider,date,file; // file: the driver program, when the device has a service
 bool infReadable=false;
 bool missing=false;                          // that file is not on the disk
};
// DEVPKEY_Device_Driver*, spelled out: devpkey.h needs initguid.h before every header.
inline DEVPROPKEY driverKey(ULONG id){return DEVPROPKEY{{0xa8b865dd,0x2e3d,0x4094,{0xad,0x97,0xe5,0x93,0xa7,0xc,0x75,0xd6}},id};}
inline std::wstring serviceFile(const std::wstring& service){
 HKEY key{};if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,(L"SYSTEM\\CurrentControlSet\\Services\\"+service).c_str(),0,KEY_READ,&key))return L"";
 wchar_t value[1024]{};DWORD bytes=sizeof(value)-sizeof(wchar_t),type=0;
 const LONG error=RegQueryValueExW(key,L"ImagePath",nullptr,&type,reinterpret_cast<BYTE*>(value),&bytes);RegCloseKey(key);
 const std::wstring windows=windowsFolder();
 if(error||!value[0])return windows+L"\\System32\\drivers\\"+service+L".sys";
 std::wstring path=value;const auto low=lower(path);
 if(low.rfind(L"\\??\\",0)==0)return path.substr(4);
 if(low.rfind(L"\\systemroot\\",0)==0)return windows+path.substr(11);
 if(low.rfind(L"%systemroot%\\",0)==0)return windows+path.substr(12);
 if(low.rfind(L"system32\\",0)==0)return windows+L"\\"+path;
 return path;}
inline Installed installed(HDEVINFO h,SP_DEVINFO_DATA& d){
 Installed out;
 const auto text=[&](ULONG id){
  const auto key=driverKey(id);DEVPROPTYPE type=0;wchar_t b[512]{};
  return SetupDiGetDevicePropertyW(h,&d,&key,&type,reinterpret_cast<BYTE*>(b),sizeof(b)-sizeof(wchar_t),nullptr,0)&&type==DEVPROP_TYPE_STRING?std::wstring(b):std::wstring();};
 {
  const auto key=driverKey(5);
  DEVPROPTYPE type=0;
  wchar_t value[512]{};
  if(SetupDiGetDevicePropertyW(h,&d,&key,&type,reinterpret_cast<BYTE*>(value),sizeof(value)-sizeof(wchar_t),nullptr,0)){
   out.infReadable=type==DEVPROP_TYPE_STRING;
   if(out.infReadable)out.inf=value;
  }else out.infReadable=GetLastError()==ERROR_NOT_FOUND;
 }
 out.version=text(3);out.provider=text(9);
 {const auto key=driverKey(2);DEVPROPTYPE type=0;FILETIME f{};
  if(SetupDiGetDevicePropertyW(h,&d,&key,&type,reinterpret_cast<BYTE*>(&f),sizeof(f),nullptr,0))out.date=dateText(f);}
 wchar_t service[256]{};
 if(SetupDiGetDeviceRegistryPropertyW(h,&d,SPDRP_SERVICE,nullptr,reinterpret_cast<BYTE*>(service),sizeof(service)-sizeof(wchar_t),nullptr)&&service[0]){
  out.file=serviceFile(service);
  const DWORD attributes=GetFileAttributesW(ioPath(out.file).c_str());
  out.missing=attributes==INVALID_FILE_ATTRIBUTES&&(GetLastError()==ERROR_FILE_NOT_FOUND||GetLastError()==ERROR_PATH_NOT_FOUND);}
 return out;}

struct Offer {
 std::wstring inf,signer,version,provider,date;
 bool builtIn=false; // false: a driver package that was added to this PC earlier
};
inline bool builtIn(const std::wstring& inf){const auto name=lower(leaf(inf));return name.rfind(L"oem",0)!=0||name.size()<8||!iswdigit(name[3]);}
// Same INF again only repairs something when its file is gone or Windows asks for a reinstall.
inline bool worthOffering(const std::wstring& inf,const Installed& now,ULONG problem){
 return now.inf.empty()||lower(leaf(inf))!=lower(now.inf)||now.missing||problem==CM_PROB_REINSTALL;}
inline bool singleInf(HDEVINFO h,SP_DEVINFO_DATA* d,const std::wstring& inf){
 SP_DEVINSTALL_PARAMS_W p{};p.cbSize=sizeof(p);if(!SetupDiGetDeviceInstallParamsW(h,d,&p))return false;
 p.FlagsEx|=DI_FLAGSEX_ALLOWEXCLUDEDDRVS;
 if(inf.empty()){p.Flags&=~DI_ENUMSINGLEINF;p.DriverPath[0]=0;}
 else{if(inf.size()>=std::size(p.DriverPath)){SetLastError(ERROR_FILENAME_EXCED_RANGE);return false;}p.Flags|=DI_ENUMSINGLEINF;std::copy_n(inf.c_str(),inf.size()+1,p.DriverPath);}
 return SetupDiSetDeviceInstallParamsW(h,d,&p)!=FALSE;}
inline bool names(const std::vector<std::wstring>& hardware,const std::vector<std::wstring>& listed){
 for(auto& a:hardware)for(auto& b:listed)if(!_wcsicmp(a.c_str(),b.c_str()))return true;
 return false;}
// Every candidate of a built driver list, with the IDs its INF line names.
template<class See> inline bool eachDriver(HDEVINFO h,SP_DEVINFO_DATA* d,DWORD type,See see){
 bool any=false;
 for(DWORD i=0;;++i){
  SP_DRVINFO_DATA_W info{};info.cbSize=sizeof(info);if(!SetupDiEnumDriverInfoW(h,d,type,i,&info))break;
  any=true;
  DWORD need=0;SetupDiGetDriverInfoDetailW(h,d,&info,nullptr,0,&need);
  if(need<sizeof(SP_DRVINFO_DETAIL_DATA_W)||need>4*1024*1024)continue;
  std::vector<BYTE> b(need);auto detail=reinterpret_cast<SP_DRVINFO_DETAIL_DATA_W*>(b.data());detail->cbSize=sizeof(*detail);
  if(SetupDiGetDriverInfoDetailW(h,d,&info,detail,need,nullptr))see(info,*detail,net_windows::models(detail,need));}
 return any;}
// The drivers Windows already has for this device: its built-in ones and the packages added to this PC.
inline std::vector<Offer> onThisPc(HDEVINFO h,SP_DEVINFO_DATA& d,const std::vector<std::wstring>& hardware,const Installed& now,ULONG problem){
 std::vector<Offer> out;if(!singleInf(h,&d,L""))return out;
 if(SetupDiBuildDriverInfoList(h,&d,SPDIT_COMPATDRIVER)){
  eachDriver(h,&d,SPDIT_COMPATDRIVER,[&](const SP_DRVINFO_DATA_W& info,const SP_DRVINFO_DETAIL_DATA_W& detail,const std::vector<std::wstring>& listed){
   if(!names(hardware,listed)||!worthOffering(detail.InfFileName,now,problem))return;
   for(auto& seen:out)if(!_wcsicmp(seen.inf.c_str(),detail.InfFileName))return;
   SP_INF_SIGNER_INFO_W signer{};
   if(!signedNetInf(detail.InfFileName,signer))return;
   out.push_back({detail.InfFileName,signer.DigitalSigner,versionText(info.DriverVersion),info.ProviderName,dateText(info.DriverDate),builtIn(detail.InfFileName)});});}
 SetupDiDestroyDriverInfoList(h,&d,SPDIT_COMPATDRIVER);return out;}

// 1 on, 0 off, -1 not known.
inline int memoryIntegrity(){
 using Query=NTSTATUS(NTAPI*)(ULONG,PVOID,ULONG,PULONG);
 auto query=reinterpret_cast<Query>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQuerySystemInformation")));
 struct {ULONG length,options;} ci{8,0};
 if(!query||query(103,&ci,sizeof(ci),nullptr)<0)return -1; // SystemCodeIntegrityInformation
 return (ci.options&0x400)?1:0;}                            // CODEINTEGRITY_OPTION_HVCI_KMCI_ENABLED
struct Block {unsigned id=0;std::wstring when;};
// The newest warning or error in Windows' code integrity log that names this driver file.
inline Block blocked(const std::wstring& file){
 Block found;if(file.empty())return found;
 EVT_HANDLE query=EvtQuery(nullptr,L"Microsoft-Windows-CodeIntegrity/Operational",L"*[System[(Level=1 or Level=2 or Level=3)]]",EvtQueryChannelPath|EvtQueryReverseDirection);
 if(!query)return found;
 const auto wanted=L"\\"+lower(leaf(file));std::vector<wchar_t> xml(32768);EVT_HANDLE event{};DWORD got=0;
 for(int i=0;i<500&&!found.id&&EvtNext(query,1,&event,1000,0,&got);++i){
  DWORD used=0,count=0;
  if(EvtRender(nullptr,event,EvtRenderEventXml,DWORD(xml.size()*sizeof(wchar_t)),xml.data(),&used,&count)){
   const std::wstring raw=xml.data(),text=lower(raw);
   // The whole file name: "\vendor.sys" must not match "\vendor.sys.old" or "\vendor.sysx".
   bool named=false;for(auto at=text.find(wanted);at!=std::wstring::npos&&!named;at=text.find(wanted,at+1)){const auto end=at+wanted.size();named=end>=text.size()||!(iswalnum(text[end])||text[end]==L'.'||text[end]==L'_'||text[end]==L'-');}
   if(named){
    const auto id=raw.find(L"<EventID"),value=id==std::wstring::npos?id:raw.find(L'>',id);
    if(value!=std::wstring::npos)found.id=unsigned(wcstoul(raw.c_str()+value+1,nullptr,10));
    const auto time=raw.find(L"SystemTime=");if(time!=std::wstring::npos&&time+22<=raw.size())found.when=raw.substr(time+12,10);}}
  EvtClose(event);}
 EvtClose(query);return found;}
inline std::wstring meaning(ULONG problem){
 switch(problem){
 case 1:return L"No driver is set up for this device.";
 case 10:return L"The driver loaded but the device could not start.";
 case 18:return L"Windows asks for this driver to be reinstalled.";
 case 19:return L"The device's settings in the registry are damaged.";
 case 22:return L"The device is disabled.";
 case 28:return L"No driver is installed.";
 case 31:return L"Windows could not load the drivers this device needs.";
 case 32:return L"The driver's service is disabled.";
 case 37:return L"The driver failed while starting.";
 case 39:return L"A driver is installed, but Windows could not load it.";
 case 43:return L"The device reported a failure. This can be the hardware.";
 case 48:return L"Windows blocked this driver because it is known to cause problems.";
 case 52:return L"Windows could not verify the driver's signature.";}
 return L"";}
inline std::wstring installedLine(const Installed& now){
 if(now.inf.empty())return L"";
 return L"Installed driver: "+now.inf+(now.version.empty()?L"":L"  "+now.version)+(now.provider.empty()?L"":L"  "+now.provider)+(now.date.empty()?L"":L"  "+now.date)+(builtIn(now.inf)?L"  (built into Windows)":L"  (added to this PC)");}
// The cause as far as Windows shows it; meaning() is the problem itself.
inline std::wstring explain(ULONG problem,const Installed& now,int integrity,const Block& block){
 std::wstring said;
 const auto line=[&](const std::wstring& t){said+=(said.empty()?L"":L"\r\n")+t;};
 if(now.missing)line(L"Its file is missing: "+now.file);
 if(problem!=39&&problem!=48&&problem!=52)return said;
 if(block.id)line(L"Windows' code integrity log names "+leaf(now.file)+L" (event "+std::to_wstring(block.id)+(block.when.empty()?L"":L", last on "+block.when)+L").");
 if(integrity==1)line(block.id?L"Memory Integrity is on and may be what blocks it. Use a different driver or adapter. Waymark never turns Memory Integrity off."
                              :L"Memory Integrity is on. It can stop old drivers loading, but no log entry names this driver, so the cause is not confirmed.");
 else if(integrity==0)line(L"Memory Integrity is off.");
 if(!block.id&&!now.missing&&integrity!=1)line(L"Windows records no reason, so the cause is not confirmed.");
 return said;}

struct Outcome {DWORD error=0;bool reboot=false;std::wstring step,installed;bool undoSaved=false;}; // installed: the INF Windows now reports for the adapter (oemNN.inf)
// The selected device only. A package from a folder is first copied to Windows' driver store, which changes no device.
inline bool remember(const std::wstring& instance,const std::wstring& installedInf,const std::wstring& prior);
inline std::wstring previous(const std::wstring& instance,const std::wstring& installedInf);
inline bool infName(const std::wstring& name);
inline bool prepareUndo(const std::wstring& instance,const std::wstring& installedInf,const std::wstring& prior);
struct AdapterLock {
 HANDLE handle=nullptr;
 bool acquired=false;
 explicit AdapterLock(const std::wstring& instance){
  auto name=lower(instance);
  for(auto& c:name)if(c==L'\\')c=L'/';
  handle=CreateMutexW(nullptr,FALSE,(L"Global\\WaymarkNetworkBind-"+name).c_str());
  if(handle){
   const DWORD wait=WaitForSingleObject(handle,0);
   acquired=wait==WAIT_OBJECT_0||wait==WAIT_ABANDONED;
  }
 }
 ~AdapterLock(){if(handle){if(acquired)ReleaseMutex(handle);CloseHandle(handle);}}
 AdapterLock(const AdapterLock&)=delete;
 AdapterLock& operator=(const AdapterLock&)=delete;
};
struct Upgrade {
 std::wstring previousVersion,previousDate,version,date;
 bool (*trusted)(const fs::path&,const SP_INF_SIGNER_INFO_W&)=nullptr;
};
// Both validation calls run with the adapter lock held. The second checks for changes
// during the rollback record write, immediately before Windows binds the selected driver.
template<class Current,class Bind,class Observe>
inline Outcome bindReviewed(const std::wstring& instance,const std::wstring& staged,
                            const std::wstring& expected,bool restoring,Current current,Bind bind,Observe observe){
 const bool changes=!restoring&&!expected.empty()&&lower(staged)!=lower(expected);
 constexpr auto changed=L"The adapter or its driver changed after the confirmation";
 if(!current())return {ERROR_REQUEST_ABORTED,false,changed};
 if(changes&&!prepareUndo(instance,staged,expected))
  return {ERROR_WRITE_FAULT,false,L"Saving the previous driver for Roll back"};
 if(!current())return {ERROR_REQUEST_ABORTED,false,changed};
 BOOL reboot=FALSE;
 const DWORD error=bind(reboot);
 const auto observed=observe();
 if(error){
  if(changes&&observed.infReadable&&lower(observed.inf)==lower(expected))
   remember(instance,expected,previous(instance,expected));
  return {error,false,L"Installing the driver on this adapter",observed.inf};
 }
 Outcome out{ERROR_SUCCESS,reboot!=FALSE,L"",observed.inf};
 if(restoring){
  if(observed.infReadable&&lower(observed.inf)==lower(staged))remember(instance,L"",L"");
 }else if(expected.empty()){
  remember(instance,L"",L"");
 }else{
  out.undoSaved=!previous(instance,observed.inf.empty()?staged:observed.inf).empty();
  if(changes&&observed.infReadable&&lower(observed.inf)==lower(staged))remember(instance,staged,expected);
 }
 return out;
}

// expected: the INF that was installed when the technician confirmed.
inline Outcome installOne(const std::wstring& instance,const std::wstring& inf,const std::wstring& expected,bool restoring,const Upgrade* upgrade=nullptr){
 Outcome out;const auto fail=[&](const wchar_t* step,DWORD error){out.step=step;out.error=error?error:ERROR_GEN_FAILURE;return out;};
 if(instance.empty())return fail(L"Opening the adapter",ERROR_INVALID_DATA);
 AdapterLock lock(instance);
 if(!lock.acquired)return fail(L"Locking this adapter for installation",ERROR_BUSY);
 if(!setupPath(inf))return fail(pathTooLong,ERROR_FILENAME_EXCED_RANGE);
 HDEVINFO h=SetupDiCreateDeviceInfoList(nullptr,nullptr);if(h==INVALID_HANDLE_VALUE)return fail(L"Opening the device list",GetLastError());
 struct Close {HDEVINFO h;~Close(){SetupDiDestroyDeviceInfoList(h);}} close{h};
 SP_DEVINFO_DATA d{};d.cbSize=sizeof(d);
 if(!SetupDiOpenDeviceInfoW(h,instance.c_str(),nullptr,0,&d))return fail(L"Opening the adapter",GetLastError());
 ULONG status=0,problem=0;
 if(CM_Get_DevNode_Status(&status,&problem,d.DevInst,0)!=CR_SUCCESS)return fail(L"Reading the adapter",ERROR_DEV_NOT_EXIST);
 const auto existing=installed(h,d);
 if(!existing.infReadable||lower(existing.inf)!=lower(expected))return fail(L"The adapter's driver changed after the confirmation",ERROR_REQUEST_ABORTED);
 if(upgrade){
  const auto old=fs::path(windowsFolder())/L"INF"/expected;
  SP_INF_SIGNER_INFO_W signer{},previousSigner{};
  if(problem||existing.version!=upgrade->previousVersion||existing.date!=upgrade->previousDate||
     !upgrade->trusted||!infName(expected)||!signedNetInf(old.c_str(),previousSigner)||
     !signedNetInf(inf.c_str(),signer)||!upgrade->trusted(inf,signer))
   return fail(L"The approved update or its rollback driver is no longer available",ERROR_REQUEST_ABORTED);
 }else if(!restoring&&(!problem||problem==CM_PROB_DISABLED||problem==CM_PROB_NEED_RESTART))
  return fail(L"The adapter no longer needs a repair",ERROR_REQUEST_ABORTED);
 std::vector<BYTE> raw(65536);DWORD type=0,bytes=0;std::vector<std::wstring> hardware;
 if(SetupDiGetDeviceRegistryPropertyW(h,&d,SPDRP_HARDWAREID,&type,raw.data(),DWORD(raw.size()-4),&bytes)&&type==REG_MULTI_SZ)
  for(auto p=reinterpret_cast<const wchar_t*>(raw.data());*p;p+=wcslen(p)+1)hardware.emplace_back(p);

 const auto stillReviewed=[&]{
  HDEVINFO current=SetupDiCreateDeviceInfoList(nullptr,nullptr);
  if(current==INVALID_HANDLE_VALUE)return false;
  Close currentList{current};
  SP_DEVINFO_DATA device{};device.cbSize=sizeof(device);
  if(!SetupDiOpenDeviceInfoW(current,instance.c_str(),nullptr,0,&device)||
     device.DevInst!=d.DevInst||!IsEqualGUID(device.ClassGuid,d.ClassGuid))return false;
  ULONG currentStatus=0,currentProblem=0;
  if(CM_Get_DevNode_Status(&currentStatus,&currentProblem,device.DevInst,0)!=CR_SUCCESS)return false;
  const auto now=installed(current,device);
  if(!now.infReadable||lower(now.inf)!=lower(expected))return false;
  DWORD property=0;
  std::vector<BYTE> ids(raw.size());
  std::vector<std::wstring> currentHardware;
  if(SetupDiGetDeviceRegistryPropertyW(current,&device,SPDRP_HARDWAREID,&property,ids.data(),DWORD(ids.size()-4),nullptr)&&property==REG_MULTI_SZ)
   for(auto p=reinterpret_cast<const wchar_t*>(ids.data());*p;p+=wcslen(p)+1)currentHardware.emplace_back(p);
  if(currentHardware!=hardware)return false;
  if(restoring)return lower(previous(instance,expected))==lower(leaf(inf));
  if(upgrade)return !currentProblem&&now.version==upgrade->previousVersion&&now.date==upgrade->previousDate;
  return currentProblem&&currentProblem!=CM_PROB_DISABLED&&currentProblem!=CM_PROB_NEED_RESTART&&worthOffering(inf,now,currentProblem);
 };

 std::wstring stored=inf;const auto slash=inf.find_last_of(L"\\/");const auto folder=slash==std::wstring::npos?L"":inf.substr(0,slash);
 if(lower(folder)!=lower(windowsFolder()+L"\\INF")){
  std::wstring destination(MAX_PATH,L'\0');
  DWORD needed=0;
  if(!SetupCopyOEMInfW(inf.c_str(),folder.c_str(),SPOST_PATH,0,destination.data(),DWORD(destination.size()),&needed,nullptr)){
   const DWORD error=GetLastError();
   if(error!=ERROR_INSUFFICIENT_BUFFER||needed<=destination.size())return fail(L"Adding the package to Windows' driver store",error);
   destination.resize(needed);
   if(!SetupCopyOEMInfW(inf.c_str(),folder.c_str(),SPOST_PATH,0,destination.data(),needed,nullptr,nullptr))
    return fail(L"Reading the driver store path",GetLastError());
  }
  stored=destination.c_str();}
 if(!singleInf(h,&d,stored)||!SetupDiBuildDriverInfoList(h,&d,SPDIT_COMPATDRIVER))return fail(L"Reading the driver",GetLastError());
 SP_DRVINFO_DATA_W chosen{};DWORD bestRank=0xffffffff;bool any=false;
 eachDriver(h,&d,SPDIT_COMPATDRIVER,[&](const SP_DRVINFO_DATA_W& info,const SP_DRVINFO_DETAIL_DATA_W&,const std::vector<std::wstring>& listed){
  if(!restoring&&!names(hardware,listed))return; // the previous driver may have matched by class
  if(upgrade&&(versionText(info.DriverVersion)!=upgrade->version||dateText(info.DriverDate)!=upgrade->date))return;
  SP_DRVINSTALL_PARAMS p{};p.cbSize=sizeof(p);auto copy=info;
  const DWORD rank=SetupDiGetDriverInstallParamsW(h,&d,&copy,&p)?p.Rank:0xfffffffe;
  if(!any||rank<bestRank){chosen=info;bestRank=rank;any=true;}});
 if(!any){fail(L"The driver no longer fits this adapter",ERROR_NO_MORE_ITEMS);}
 else if(!SetupDiSetSelectedDriverW(h,&d,&chosen))fail(L"Selecting the driver",GetLastError());
 else{
  HMODULE library=LoadLibraryExW(L"newdev.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
  using Install=BOOL(WINAPI*)(HWND,HDEVINFO,PSP_DEVINFO_DATA,PSP_DRVINFO_DATA_W,DWORD,PBOOL);
  auto install=library?reinterpret_cast<Install>(reinterpret_cast<void*>(GetProcAddress(library,"DiInstallDevice"))):nullptr;
  if(!install)fail(L"Windows' driver installer is unavailable",ERROR_PROC_NOT_FOUND);
  else out=bindReviewed(instance,leaf(stored),expected,restoring,stillReviewed,
   [&](BOOL& reboot){
    if(install(nullptr,h,&d,&chosen,0,&reboot))return DWORD(ERROR_SUCCESS);
    const DWORD error=GetLastError();
    return error?error:DWORD(ERROR_GEN_FAILURE);
   },[&]{return installed(h,d);});
  if(library)FreeLibrary(library);}
 SetupDiDestroyDriverInfoList(h,&d,SPDIT_COMPATDRIVER);return out;}

// One level of undo per adapter. It survives the restart that a driver change can need.
inline std::wstring undoFile(bool create=false){
 const auto local=environment(L"LOCALAPPDATA");if(local.empty())return L"";
 const auto folder=fs::path(local)/L"Waymark";if(create)CreateDirectoryW(ioPath(folder).c_str(),nullptr);
 const auto file=folder/L"NetworkRescue-previous.ini";
 return setupPath(file)?file.wstring():ioPath(file).wstring();}
inline bool infName(const std::wstring& name){
 return name.size()>4&&name.size()<MAX_PATH&&name.find_first_of(L"\\/:*?\"<>|;")==std::wstring::npos&&
  !_wcsicmp(name.c_str()+name.size()-4,L".inf");}
inline std::wstring previous(const std::wstring& instance,const std::wstring& installedInf){
 const auto file=undoFile();if(file.empty()||instance.empty()||!infName(installedInf))return L"";
 wchar_t value[4*MAX_PATH+4]{};
 const DWORD count=GetPrivateProfileStringW(L"Previous",instance.c_str(),L"",value,DWORD(std::size(value)),file.c_str());
 if(count>=std::size(value)-1)return L"";
 std::wstring_view remaining(value,count);
 while(!remaining.empty()){
  const auto end=remaining.find(L';');
  const auto record=remaining.substr(0,end);
  const auto split=record.find(L'|');
  if(split!=record.npos&&lower(std::wstring(record.substr(0,split)))==lower(installedInf)){
   const std::wstring prior(record.substr(split+1));
   return infName(prior)&&lower(prior)!=lower(installedInf)?prior:L"";
  }
  if(end==remaining.npos)break;
  remaining.remove_prefix(end+1);
 }
 return L"";
}
inline bool remember(const std::wstring& instance,const std::wstring& installedInf,const std::wstring& prior){
 const auto file=undoFile(true);if(file.empty()||instance.empty())return false;
 if(prior.empty())return WritePrivateProfileStringW(L"Previous",instance.c_str(),nullptr,file.c_str())!=FALSE;
 if(!infName(installedInf)||!infName(prior)||lower(installedInf)==lower(prior))return false;
 const auto record=installedInf+L"|"+prior;
 return WritePrivateProfileStringW(L"Previous",instance.c_str(),record.c_str(),file.c_str())!=FALSE;
}
inline bool prepareUndo(const std::wstring& instance,const std::wstring& installedInf,const std::wstring& prior){
 const auto file=undoFile(true);
 if(file.empty()||!infName(installedInf)||!infName(prior)||lower(installedInf)==lower(prior))return false;
 const auto old=previous(instance,prior);
 auto record=installedInf+L"|"+prior;
 if(!old.empty())record+=L";"+prior+L"|"+old;
 return WritePrivateProfileStringW(L"Previous",instance.c_str(),record.c_str(),file.c_str())!=FALSE;
}
}
