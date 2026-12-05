#pragma once
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <ws2tcpip.h>
#include <wtsapi32.h>
#include <lm.h>
#include <winhttp.h>
#include <tlhelp32.h>
#include <cassert>
#include <cstring>
#include <cwchar>
#include <map>
#include <set>
#include <string>
#include <vector>
namespace desktop_fixture {
struct State {
 std::map<std::string,unsigned> calls;std::string fail;unsigned failAt=1;DWORD error=ERROR_ACCESS_DENIED,lastError=ERROR_ACCESS_DENIED;int wsaError=WSAEINVAL;bool pe=false;
 std::map<std::uintptr_t,std::wstring> keys;std::uintptr_t nextKey=10;std::set<void*> wts,net,global;unsigned processHandles=0;
 std::wstring computer=L"FIXTURE-PC",product=L"Windows 10 Pro",edition=L"Professional",cpu=L"Fixture CPU",user=L"tech",domain=L"LAB",joinName=L"WORKGROUP",proxy=L"http=user:secret" L"@proxy.example:8080",pac=L"https://user:secret" L"@pac.example/a?credential=SECRET",bypass=L"localhost";
 DWORD registryType=REG_SZ,registryDataType=REG_SZ;int registrySizeDelta=0,sessionSizeDelta=0;bool sessionNull=false;bool malformedRegistry=false,allocatedFailure=false;LONG ntStatus=0;DWORD major=10,minor=0,build=22621;BYTE productType=VER_NT_WORKSTATION;std::wstring servicePack;WORD spMajor=0,spMinor=0;int bootMode=0;DWORD processCount=3,processAt=0;bool noProcesses=false;std::uint64_t memory=16ull<<30;
 NETSETUP_JOIN_STATUS joinStatus=NetSetupWorkgroupName;bool autoDetect=true;unsigned networkMode=0;ULONG networkRequired=0;bool ipv6=false;
 std::vector<BYTE> firmware;int firmwareSizeDelta=0;bool deviceMissingTerm=false;UINT driveType=DRIVE_NO_ROOT_DIR;std::wstring device=L"\\Device\\HarddiskVolume1";std::wstring windows=L"C:\\Windows",volumeRoot=L"C:\\";std::uint64_t freeBytes=20ull<<30,totalBytes=100ull<<30;
};
inline State state;
inline bool hit(const std::string& name){const auto n=++state.calls[name];if(state.fail==name&&n==state.failAt){state.lastError=state.error;return true;}return false;}
inline std::vector<BYTE> firmware(){std::vector<BYTE> table{1,8,0,0,1,2,0,3};for(auto s:{std::string("Maker"),std::string("Model"),std::string("Serial")}){table.insert(table.end(),s.begin(),s.end());table.push_back(0);}table.push_back(0);table.insert(table.end(),{127,4,0,0,0,0});std::vector<BYTE> raw{0,3,0,0,0,0,0,0};const auto n=static_cast<DWORD>(table.size());for(unsigned i=0;i<4;++i)raw[4+i]=static_cast<BYTE>(n>>(i*8));raw.insert(raw.end(),table.begin(),table.end());return raw;}
inline void reset(){assert(state.keys.empty()&&state.wts.empty()&&state.net.empty()&&state.global.empty()&&!state.processHandles);state=State{};state.firmware=firmware();}
inline wchar_t* allocate(const std::wstring& text,std::set<void*>& allocations){auto p=new wchar_t[text.size()+1];std::memcpy(p,text.c_str(),(text.size()+1)*sizeof(wchar_t));allocations.insert(p);return p;}
inline std::string narrow(const wchar_t* value){std::string s;while(*value)s+=static_cast<char>(*value++);return s;}
inline DWORD WINAPI lastError(){return state.lastError;}
inline int WSAAPI wsaError(){hit("wsaError");return state.wsaError;}
inline LSTATUS WINAPI open(HKEY root,LPCWSTR path,DWORD reserved,REGSAM access,PHKEY out){assert(root==HKEY_LOCAL_MACHINE&&!reserved&&access==(KEY_QUERY_VALUE|KEY_WOW64_64KEY));const std::wstring p=path;const bool mini=p==L"SYSTEM\\CurrentControlSet\\Control\\MiniNT";assert(mini||p==L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion"||p==L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0");if(hit(mini?"open.context":p.find(L"CentralProcessor")!=p.npos?"open.cpu":"open.os"))return state.error;if(mini&&!state.pe)return ERROR_FILE_NOT_FOUND;const auto id=++state.nextKey;state.keys[id]=p;*out=reinterpret_cast<HKEY>(id);return 0;}
inline LSTATUS WINAPI query(HKEY key,LPCWSTR name,LPDWORD reserved,LPDWORD type,LPBYTE data,LPDWORD size){assert(!reserved&&state.keys.count(reinterpret_cast<std::uintptr_t>(key)));const std::wstring n=name;std::wstring value;if(n==L"ProductName")value=state.product;else if(n==L"EditionID")value=state.edition;else{assert(n==L"ProcessorNameString");value=state.cpu;}if(hit("query."+narrow(name)))return state.error;*type=data?state.registryDataType:state.registryType;const DWORD need=static_cast<DWORD>((value.size()+1)*sizeof(wchar_t));if(!data){*size=need;return 0;}if(*size<need){*size=need;return ERROR_MORE_DATA;}std::memcpy(data,value.c_str(),need);*size=static_cast<DWORD>(static_cast<int>(need)+state.registrySizeDelta);if(state.malformedRegistry&&need>=2)reinterpret_cast<wchar_t*>(data)[value.size()]=L'X';return 0;}
inline LSTATUS WINAPI closeKey(HKEY key){assert(state.keys.erase(reinterpret_cast<std::uintptr_t>(key))==1);return hit("close.key")?state.error:0;}
inline LONG WINAPI version(OSVERSIONINFOEXW* out){assert(out&&out->dwOSVersionInfoSize==sizeof(*out));hit("version");if(state.ntStatus<0)return state.ntStatus;out->dwMajorVersion=state.major;out->dwMinorVersion=state.minor;out->dwBuildNumber=state.build;out->wProductType=state.productType;out->wServicePackMajor=state.spMajor;out->wServicePackMinor=state.spMinor;assert(state.servicePack.size()<128);std::memcpy(out->szCSDVersion,state.servicePack.c_str(),(state.servicePack.size()+1)*sizeof(wchar_t));return 0;}
inline HMODULE WINAPI module(LPCWSTR name){assert(std::wstring(name)==L"ntdll.dll");if(hit("module"))return nullptr;return reinterpret_cast<HMODULE>(1);}
inline FARPROC WINAPI address(HMODULE m,LPCSTR name){assert(m==reinterpret_cast<HMODULE>(1)&&std::string(name)=="RtlGetVersion");if(hit("proc"))return nullptr;return reinterpret_cast<FARPROC>(version);}
inline void WINAPI nativeSystem(LPSYSTEM_INFO out){hit("architecture");out->wProcessorArchitecture=PROCESSOR_ARCHITECTURE_AMD64;}
inline int WINAPI metrics(int which){assert(which==SM_CLEANBOOT);hit("boot");return state.bootMode;}
inline HANDLE WINAPI processes(DWORD flags,DWORD pid){assert(flags==TH32CS_SNAPPROCESS&&!pid);if(hit("process.open"))return INVALID_HANDLE_VALUE;++state.processHandles;state.processAt=0;return reinterpret_cast<HANDLE>(2);}
inline BOOL WINAPI first(HANDLE h,LPPROCESSENTRY32W row){assert(h==reinterpret_cast<HANDLE>(2)&&state.processHandles&&row->dwSize==sizeof(*row));if(hit("process.first"))return FALSE;if(state.noProcesses||!state.processCount){state.lastError=ERROR_NO_MORE_FILES;return FALSE;}state.processAt=1;row->th32ProcessID=1;return TRUE;}
inline BOOL WINAPI next(HANDLE h,LPPROCESSENTRY32W row){assert(h==reinterpret_cast<HANDLE>(2)&&state.processHandles&&row->dwSize==sizeof(*row));if(hit("process.next"))return FALSE;if(state.processAt>=state.processCount){state.lastError=ERROR_NO_MORE_FILES;return FALSE;}row->th32ProcessID=++state.processAt;return TRUE;}
inline BOOL WINAPI closeHandle(HANDLE h){assert(h==reinterpret_cast<HANDLE>(2)&&state.processHandles);--state.processHandles;return hit("process.close")?FALSE:TRUE;}
inline BOOL WINAPI computer(LPWSTR out,LPDWORD size){if(hit("computer"))return FALSE;if(*size<=state.computer.size()){*size=static_cast<DWORD>(state.computer.size()+1);state.lastError=ERROR_BUFFER_OVERFLOW;return FALSE;}std::memcpy(out,state.computer.c_str(),(state.computer.size()+1)*sizeof(wchar_t));*size=static_cast<DWORD>(state.computer.size());return TRUE;}
inline DWORD WINAPI pid(){hit("pid");return 42;}
inline BOOL WINAPI processSession(DWORD process,DWORD* session){assert(process==42);if(hit("session.id"))return FALSE;*session=7;return TRUE;}
inline BOOL WINAPI session(HANDLE server,DWORD id,WTS_INFO_CLASS which,LPWSTR* out,DWORD* bytes){assert(server==WTS_CURRENT_SERVER_HANDLE&&id==7&&(which==WTSUserName||which==WTSDomainName));const bool failed=hit(which==WTSUserName?"session.user":"session.domain");if(failed&&!state.allocatedFailure)return FALSE;const auto& value=which==WTSUserName?state.user:state.domain;if(state.sessionNull){*bytes=2;*out=nullptr;return TRUE;}*out=allocate(value,state.wts);*bytes=static_cast<DWORD>((value.size()+1)*sizeof(wchar_t)+state.sessionSizeDelta);return failed?FALSE:TRUE;}
inline void WINAPI freeSession(PVOID p){assert(state.wts.erase(p)==1);delete[] static_cast<wchar_t*>(p);hit("session.free");}
inline BOOL WINAPI memory(LPMEMORYSTATUSEX out){assert(out->dwLength==sizeof(*out));if(hit("memory"))return FALSE;out->ullTotalPhys=state.memory;return TRUE;}
inline NET_API_STATUS NET_API_FUNCTION join(LPCWSTR server,LPWSTR* out,PNETSETUP_JOIN_STATUS status){assert(!server);const bool failed=hit("join");if(failed&&!state.allocatedFailure)return state.error;*status=state.joinStatus;*out=allocate(state.joinName,state.net);return failed?state.error:0;}
inline NET_API_STATUS NET_API_FUNCTION freeNet(LPVOID p){assert(state.net.erase(p)==1);delete[] static_cast<wchar_t*>(p);return hit("join.free")?state.error:0;}
inline BOOL WINAPI proxy(WINHTTP_CURRENT_USER_IE_PROXY_CONFIG* out){const bool failed=hit("proxy");if(failed&&!state.allocatedFailure)return FALSE;out->fAutoDetect=state.autoDetect;out->lpszProxy=allocate(state.proxy,state.global);out->lpszAutoConfigUrl=allocate(state.pac,state.global);out->lpszProxyBypass=allocate(state.bypass,state.global);return failed?FALSE:TRUE;}
inline HGLOBAL WINAPI freeGlobal(HGLOBAL p){assert(state.global.erase(p)==1);delete[] static_cast<wchar_t*>(p);return hit("proxy.free")?p:nullptr;}
inline UINT WINAPI windows(LPWSTR out,UINT capacity){if(hit("windows"))return 0;if(state.windows.size()>=capacity)return static_cast<UINT>(state.windows.size()+1);std::memcpy(out,state.windows.c_str(),(state.windows.size()+1)*sizeof(wchar_t));return static_cast<UINT>(state.windows.size());}
inline BOOL WINAPI volumePath(LPCWSTR file,LPWSTR out,DWORD capacity){assert(std::wstring(file)==state.windows);if(hit("volume.path"))return FALSE;assert(state.volumeRoot.size()<capacity);std::memcpy(out,state.volumeRoot.c_str(),(state.volumeRoot.size()+1)*sizeof(wchar_t));return TRUE;}
inline BOOL WINAPI space(LPCWSTR root,PULARGE_INTEGER free,PULARGE_INTEGER total,PULARGE_INTEGER extra){assert(!extra&&(std::wstring(root)==state.volumeRoot||std::wstring(root)==L"X:\\"));if(hit("volume.space"))return FALSE;free->QuadPart=state.freeBytes;total->QuadPart=state.totalBytes;return TRUE;}
inline UINT WINAPI firmwareTable(DWORD provider,DWORD table,PVOID out,DWORD capacity){assert(provider==0x52534d42&&!table);if(hit("firmware"))return 0;const auto need=static_cast<UINT>(state.firmware.size());if(!out)return need;if(capacity<need)return need;std::memcpy(out,state.firmware.data(),need);return static_cast<UINT>(static_cast<int>(need)+state.firmwareSizeDelta);}
inline UINT WINAPI drive(LPCWSTR root){assert(std::wstring(root)==L"X:\\");hit("drive.type");return state.driveType;}
inline DWORD WINAPI device(LPCWSTR name,LPWSTR out,DWORD capacity){assert(std::wstring(name)==L"X:");if(hit("drive.device"))return 0;assert(state.device.size()+2<capacity);std::memcpy(out,state.device.c_str(),(state.device.size()+1)*sizeof(wchar_t));out[state.device.size()+1]=state.deviceMissingTerm?L'X':0;return static_cast<DWORD>(state.device.size()+2);}
inline std::size_t aligned(std::size_t n,std::size_t alignment){return (n+alignment-1)&~(alignment-1);}
inline ULONG WINAPI adapters(ULONG family,ULONG flags,PVOID reserved,PIP_ADAPTER_ADDRESSES out,PULONG size){assert(family==AF_UNSPEC&&flags==(GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_SKIP_DNS_SERVER)&&!reserved);if(hit("network"))return state.error;if(state.networkRequired>*size){*size=state.networkRequired;return ERROR_BUFFER_OVERFLOW;}if(state.networkMode==8){*size+=1024;return ERROR_BUFFER_OVERFLOW;}std::memset(out,0,*size);auto data=reinterpret_cast<BYTE*>(out);out->Length=sizeof(*out);out->IfIndex=1;out->OperStatus=IfOperStatusUp;std::size_t at=aligned(sizeof(*out),alignof(IP_ADAPTER_UNICAST_ADDRESS));auto ip=reinterpret_cast<IP_ADAPTER_UNICAST_ADDRESS*>(data+at);at=aligned(at+sizeof(*ip),alignof(SOCKADDR_IN6));auto sa=reinterpret_cast<SOCKADDR_IN6*>(data+at);at=aligned(at+sizeof(*sa),alignof(wchar_t));auto name=reinterpret_cast<wchar_t*>(data+at);constexpr wchar_t text[]=L"Fixture adapter";std::memcpy(name,text,sizeof(text));out->FriendlyName=name;out->FirstUnicastAddress=ip;ip->Length=sizeof(*ip);ip->Address.lpSockaddr=reinterpret_cast<SOCKADDR*>(sa);ip->Address.iSockaddrLength=state.ipv6?sizeof(SOCKADDR_IN6):sizeof(SOCKADDR_IN);sa->sin6_family=state.ipv6?AF_INET6:AF_INET;sa->sin6_scope_id=state.ipv6?7:0;if(state.ipv6){sa->sin6_addr.u.Byte[15]=1;}else{auto v4=reinterpret_cast<SOCKADDR_IN*>(sa);auto raw=reinterpret_cast<BYTE*>(&v4->sin_addr);raw[0]=192;raw[1]=0;raw[2]=2;raw[3]=10;}
 switch(state.networkMode){case 1:out->Next=out;break;case 2:ip->Next=ip;break;case 3:ip->Address.lpSockaddr=reinterpret_cast<SOCKADDR*>(reinterpret_cast<std::uintptr_t>(data)+*size+8);break;case 4:out->FriendlyName=reinterpret_cast<PWCHAR>(reinterpret_cast<std::uintptr_t>(data)+*size+8);break;case 5:out->Length=static_cast<ULONG>(offsetof(IP_ADAPTER_ADDRESSES,OperStatus)+sizeof(out->OperStatus));break;case 6:sa->sin6_family=AF_UNIX;break;case 7:out->FirstUnicastAddress=nullptr;break;case 9:ip->Address.iSockaddrLength=-1;break;case 10:ip->Address.lpSockaddr=reinterpret_cast<SOCKADDR*>(reinterpret_cast<BYTE*>(sa)+1);break;case 11:out->Length=8;break;case 12:ip->Length=*size+1;break;case 13:for(unsigned i=0;i<4097;++i)name[i]=L'X';name[4097]=0;break;case 14:out->Length=0xffffffff;break;case 15:{const auto extra=aligned(at+sizeof(text),alignof(IP_ADAPTER_UNICAST_ADDRESS));auto second=reinterpret_cast<IP_ADAPTER_UNICAST_ADDRESS*>(data+extra);second->Length=sizeof(*second);auto unknown=reinterpret_cast<SOCKADDR*>(data+aligned(extra+sizeof(*second),alignof(SOCKADDR)));unknown->sa_family=AF_UNIX;second->Address.lpSockaddr=unknown;second->Address.iSockaddrLength=sizeof(SOCKADDR);ip->Next=second;break;}case 16:ip->Next=reinterpret_cast<IP_ADAPTER_UNICAST_ADDRESS*>(reinterpret_cast<std::uintptr_t>(data)+*size+8);break;case 17:out->Next=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(reinterpret_cast<std::uintptr_t>(data)+*size+8);break;default:break;}return 0;}
inline PCWSTR WSAAPI numeric(INT family,const VOID* address,PWSTR out,std::size_t count){assert(address&&count==128&&(family==AF_INET||family==AF_INET6));if(hit("network.format"))return nullptr;const auto raw=static_cast<const BYTE*>(address);if(family==AF_INET)assert(raw[0]==192&&raw[1]==0&&raw[2]==2&&raw[3]==10);else assert(raw[15]==1);const auto text=family==AF_INET?L"192.0.2.10":L"::1";std::memcpy(out,text,(wcslen(text)+1)*sizeof(wchar_t));return out;}
inline void clean(){assert(state.keys.empty()&&state.wts.empty()&&state.net.empty()&&state.global.empty()&&!state.processHandles);}
}
#define GetLastError desktop_fixture::lastError
#define WSAGetLastError desktop_fixture::wsaError
#define RegOpenKeyExW desktop_fixture::open
#define RegQueryValueExW desktop_fixture::query
#define RegCloseKey desktop_fixture::closeKey
#define GetModuleHandleW desktop_fixture::module
#define GetProcAddress desktop_fixture::address
#define GetNativeSystemInfo desktop_fixture::nativeSystem
#define GetSystemMetrics desktop_fixture::metrics
#define CreateToolhelp32Snapshot desktop_fixture::processes
#define Process32FirstW desktop_fixture::first
#define Process32NextW desktop_fixture::next
#define CloseHandle desktop_fixture::closeHandle
#define GetComputerNameW desktop_fixture::computer
#define GetCurrentProcessId desktop_fixture::pid
#define ProcessIdToSessionId desktop_fixture::processSession
#define WTSQuerySessionInformationW desktop_fixture::session
#define WTSFreeMemory desktop_fixture::freeSession
#define GlobalMemoryStatusEx desktop_fixture::memory
#define NetGetJoinInformation desktop_fixture::join
#define NetApiBufferFree desktop_fixture::freeNet
#define WinHttpGetIEProxyConfigForCurrentUser desktop_fixture::proxy
#define GlobalFree desktop_fixture::freeGlobal
#define GetSystemWindowsDirectoryW desktop_fixture::windows
#define GetVolumePathNameW desktop_fixture::volumePath
#define GetDiskFreeSpaceExW desktop_fixture::space
#define GetSystemFirmwareTable desktop_fixture::firmwareTable
#define GetDriveTypeW desktop_fixture::drive
#define QueryDosDeviceW desktop_fixture::device
#define GetAdaptersAddresses desktop_fixture::adapters
#define InetNtopW desktop_fixture::numeric



