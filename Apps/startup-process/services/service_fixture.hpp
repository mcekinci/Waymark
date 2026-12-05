#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winsvc.h>
#include <string>
#include <vector>
#include <set>
#include <cstring>
namespace service_fixture {
struct Service {std::wstring key=L"svc",name=L"Fixture service",image=L"C:\\fixture.exe",account=L"LocalService",group=L"group",description=L"Fixture description",dll=L"%SystemRoot%\\fixture.dll";std::vector<std::wstring> dependencies{L"dep",L"+load group"};DWORD type=SERVICE_WIN32_OWN_PROCESS,start=SERVICE_DEMAND_START,delayed=0,protection=0,openError=0,configError=0,statusError=0,protectError=0;bool badPointer=false,badDependencies=false;};
inline std::vector<Service> rows;inline DWORD error=0,managerError=0,closeError=0,regError=0,configBytes=2048,dllType=REG_EXPAND_SZ;inline unsigned opens=0,closes=0,enums=0,configs=0,statuses=0,dllReads=0;inline bool rights=true,noProgress=false,throwConfig=false,oddDll=false;inline std::size_t pageSize=1000;inline std::set<std::uintptr_t> handles;
inline std::vector<char> writes;
inline DWORD failWrite=0,writeOpenError=0;
inline bool writePrepared=false,changeAfterWrite=false;
inline void reset(){rows={Service{}};error=managerError=closeError=regError=0;configBytes=2048;dllType=REG_EXPAND_SZ;opens=closes=enums=configs=statuses=dllReads=0;rights=true;noProgress=throwConfig=oddDll=false;pageSize=1000;handles.clear();writes.clear();failWrite=writeOpenError=0;writePrepared=changeAfterWrite=false;}
inline DWORD WINAPI last(){return error;}
inline SC_HANDLE WINAPI openManager(LPCWSTR machine,LPCWSTR database,DWORD access){rights=rights&&!machine&&!database&&(access==SC_MANAGER_CONNECT||access==(SC_MANAGER_CONNECT|SC_MANAGER_ENUMERATE_SERVICE));++opens;if(managerError){error=managerError;return nullptr;}handles.insert(1);return reinterpret_cast<SC_HANDLE>(1);}
inline SC_HANDLE WINAPI openService(SC_HANDLE manager,LPCWSTR name,DWORD access){
 const DWORD query=SERVICE_QUERY_CONFIG|SERVICE_QUERY_STATUS;
 const bool write=access==(query|SERVICE_CHANGE_CONFIG);
 rights=rights&&manager==reinterpret_cast<SC_HANDLE>(1)&&(access==query||(write&&writePrepared));
 ++opens;
 if(write&&writeOpenError){error=writeOpenError;return nullptr;}
 for(std::size_t i=0;i<rows.size();++i)if(rows[i].key==name){
  if(rows[i].openError){error=rows[i].openError;return nullptr;}
  handles.insert(i+10);return reinterpret_cast<SC_HANDLE>(i+10);
 }
 error=ERROR_SERVICE_DOES_NOT_EXIST;return nullptr;
}
inline BOOL WINAPI closeService(SC_HANDLE h){++closes;handles.erase(reinterpret_cast<std::uintptr_t>(h));if(closeError){error=closeError;return FALSE;}return TRUE;}
inline Service& row(SC_HANDLE h){return rows.at(reinterpret_cast<std::uintptr_t>(h)-10);}
inline BOOL WINAPI changeStart(SC_HANDLE handle,DWORD type,DWORD start,DWORD errorControl,
 LPCWSTR image,LPCWSTR group,LPDWORD tag,LPCWSTR dependencies,LPCWSTR account,LPCWSTR password,LPCWSTR name){
 rights=rights&&writePrepared&&type==SERVICE_NO_CHANGE&&errorControl==SERVICE_NO_CHANGE&&
   !image&&!group&&!tag&&!dependencies&&!account&&!password&&!name;
 writes.push_back('S');
 if(writes.size()==failWrite){error=ERROR_ACCESS_DENIED;return FALSE;}
 row(handle).start=start;
 if(changeAfterWrite)row(handle).account=L"Changed externally";
 return TRUE;
}
inline BOOL WINAPI changeDelayed(SC_HANDLE handle,DWORD type,LPVOID data){
 rights=rights&&writePrepared&&type==SERVICE_CONFIG_DELAYED_AUTO_START_INFO&&data;
 writes.push_back('D');
 if(writes.size()==failWrite){error=ERROR_ACCESS_DENIED;return FALSE;}
 row(handle).delayed=static_cast<SERVICE_DELAYED_AUTO_START_INFO*>(data)->fDelayedAutostart?1:0;
 return TRUE;
}
inline wchar_t* put(BYTE* bytes,std::size_t& offset,const std::wstring& text){auto value=reinterpret_cast<wchar_t*>(bytes+offset);std::memcpy(value,text.c_str(),(text.size()+1)*sizeof(wchar_t));offset+=(text.size()+1)*sizeof(wchar_t);return value;}
inline BOOL WINAPI enumerate(SC_HANDLE,SC_ENUM_TYPE level,DWORD type,DWORD state,LPBYTE bytes,DWORD size,LPDWORD needed,LPDWORD returned,LPDWORD resume,LPCWSTR group){++enums;rights=rights&&level==SC_ENUM_PROCESS_INFO&&type==SERVICE_WIN32&&state==SERVICE_STATE_ALL&&!group;*returned=0;if(noProgress){*needed=400000;error=ERROR_MORE_DATA;return FALSE;}const auto first=static_cast<std::size_t>(*resume),count=std::min(pageSize,rows.size()-first);std::size_t required=count*sizeof(ENUM_SERVICE_STATUS_PROCESSW);for(std::size_t i=first;i<first+count;++i)required+=(rows[i].key.size()+rows[i].name.size()+2)*sizeof(wchar_t);*needed=static_cast<DWORD>(required);if(size<required){error=ERROR_MORE_DATA;return FALSE;}auto array=reinterpret_cast<ENUM_SERVICE_STATUS_PROCESSW*>(bytes);std::size_t offset=count*sizeof(*array);for(std::size_t i=0;i<count;++i){array[i]={};array[i].lpServiceName=put(bytes,offset,rows[first+i].key);array[i].lpDisplayName=put(bytes,offset,rows[first+i].name);array[i].ServiceStatusProcess.dwServiceType=rows[first+i].type;array[i].ServiceStatusProcess.dwCurrentState=SERVICE_RUNNING;}*returned=static_cast<DWORD>(count);*resume=static_cast<DWORD>(first+count);if(first+count<rows.size()){error=ERROR_MORE_DATA;return FALSE;}return TRUE;}
inline BOOL WINAPI config(SC_HANDLE handle,LPQUERY_SERVICE_CONFIGW output,DWORD size,LPDWORD needed){++configs;if(throwConfig)throw 17;auto& s=row(handle);if(s.configError){error=s.configError;return FALSE;}*needed=configBytes;if(size<*needed){error=ERROR_INSUFFICIENT_BUFFER;return FALSE;}std::memset(output,0,size);output->dwServiceType=s.type;output->dwStartType=s.start;output->dwErrorControl=SERVICE_ERROR_NORMAL;output->dwTagId=3;auto bytes=reinterpret_cast<BYTE*>(output);std::size_t offset=sizeof(*output);output->lpBinaryPathName=put(bytes,offset,s.image);output->lpServiceStartName=put(bytes,offset,s.account);output->lpDisplayName=put(bytes,offset,s.name);output->lpLoadOrderGroup=put(bytes,offset,s.group);std::wstring dependencies;for(const auto& dependency:s.dependencies){dependencies+=dependency;dependencies+=wchar_t(0);}dependencies+=wchar_t(0);output->lpDependencies=put(bytes,offset,dependencies);if(s.badPointer)output->lpBinaryPathName=reinterpret_cast<wchar_t*>(bytes+size+2);if(s.badDependencies)output->lpDependencies=reinterpret_cast<wchar_t*>(bytes+size-2),*output->lpDependencies=L'x';return TRUE;}
inline BOOL WINAPI config2(SC_HANDLE handle,DWORD level,LPBYTE bytes,DWORD size,LPDWORD needed){auto& s=row(handle);if(level==SERVICE_CONFIG_LAUNCH_PROTECTED&&s.protectError){error=s.protectError;return FALSE;}*needed=level==SERVICE_CONFIG_DESCRIPTION?1024:sizeof(DWORD);if(size<*needed){error=ERROR_INSUFFICIENT_BUFFER;return FALSE;}std::memset(bytes,0,size);if(level==SERVICE_CONFIG_DESCRIPTION){auto d=reinterpret_cast<SERVICE_DESCRIPTIONW*>(bytes);std::size_t offset=sizeof(*d);d->lpDescription=put(bytes,offset,s.description);}else *reinterpret_cast<DWORD*>(bytes)=level==SERVICE_CONFIG_DELAYED_AUTO_START_INFO?s.delayed:s.protection;return TRUE;}
inline BOOL WINAPI status(SC_HANDLE handle,SC_STATUS_TYPE level,LPBYTE bytes,DWORD size,LPDWORD needed){++statuses;rights=rights&&level==SC_STATUS_PROCESS_INFO;auto& s=row(handle);if(s.statusError){error=s.statusError;return FALSE;}*needed=sizeof(SERVICE_STATUS_PROCESS);if(size<*needed){error=ERROR_INSUFFICIENT_BUFFER;return FALSE;}auto value=reinterpret_cast<SERVICE_STATUS_PROCESS*>(bytes);*value={};value->dwServiceType=s.type;value->dwCurrentState=SERVICE_RUNNING;value->dwControlsAccepted=SERVICE_ACCEPT_STOP|SERVICE_ACCEPT_PAUSE_CONTINUE;value->dwProcessId=123;return TRUE;}
inline LSTATUS WINAPI openKey(HKEY root,LPCWSTR path,DWORD options,REGSAM access,PHKEY output){rights=rights&&root==HKEY_LOCAL_MACHINE&&!options&&access==KEY_QUERY_VALUE;if(regError)return static_cast<LSTATUS>(regError);for(std::size_t i=0;i<rows.size();++i)if(std::wstring(path)==L"SYSTEM\\CurrentControlSet\\Services\\"+rows[i].key+L"\\Parameters"){*output=reinterpret_cast<HKEY>(i+100);handles.insert(i+100);return ERROR_SUCCESS;}return ERROR_FILE_NOT_FOUND;}
inline LSTATUS WINAPI queryValue(HKEY key,LPCWSTR name,LPDWORD,LPDWORD type,LPBYTE bytes,LPDWORD size){++dllReads;rights=rights&&std::wstring(name)==L"ServiceDll";const auto& s=rows.at(reinterpret_cast<std::uintptr_t>(key)-100);const auto required=static_cast<DWORD>((s.dll.size()+1)*sizeof(wchar_t)-(oddDll?1:0));*type=dllType;if(!bytes){*size=required;return ERROR_SUCCESS;}if(*size<required){*size=required;return ERROR_MORE_DATA;}std::memcpy(bytes,s.dll.c_str(),required);*size=required;return ERROR_SUCCESS;}
inline LSTATUS WINAPI closeKey(HKEY key){++closes;handles.erase(reinterpret_cast<std::uintptr_t>(key));return static_cast<LSTATUS>(closeError);}
}
#define GetLastError service_fixture::last
#define OpenSCManagerW service_fixture::openManager
#define OpenServiceW service_fixture::openService
#define ChangeServiceConfigW service_fixture::changeStart
#define ChangeServiceConfig2W service_fixture::changeDelayed
#define CloseServiceHandle service_fixture::closeService
#define EnumServicesStatusExW service_fixture::enumerate
#define QueryServiceConfigW service_fixture::config
#define QueryServiceConfig2W service_fixture::config2
#define QueryServiceStatusEx service_fixture::status
#define RegOpenKeyExW service_fixture::openKey
#define RegQueryValueExW service_fixture::queryValue
#define RegCloseKey service_fixture::closeKey
