#pragma once
// Window-free core of WayFix: the repair catalog (built only from the approved checklist), the plain-text review,
// the runner and the undo journal. Every registry, service, process, file and attribute call goes through FIX_SYS_*; with
// WINDOWS_FIXES_INERT they land in fixes::fake (in memory), so tests never touch the real system. Display presets
// (fixes::display, 2961-2964) are not catalog steps: they go through display::request, with an automatic revert.
#include <windows.h>
#include <shlobj.h>
#include <userenv.h>
#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "bench_log.hpp"
#include "path_rules.hpp"
#include "recovery_journal.hpp"
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"userenv.lib") // GetUserProfileDirectoryW
#pragma comment(lib,"ole32.lib")   // CoTaskMemFree
#pragma comment(lib,"uuid.lib")    // FOLDERID_ProgramData
namespace fixes {
constexpr size_t maxBackup=16u<<20;
struct FileChange {
 std::string before,installed;
 BY_HANDLE_FILE_INFORMATION beforeVersion{},version{};
 std::weak_ptr<FileChange> earlier;
 FILE_BASIC_INFO metadata{};
 bool existed=false;
};
enum class StepKind{RegistrySet,RegistryDelete,ServiceStartType,Command,FileAttributes,FileOp,ServiceControl};
// ServiceControl: target = service name, value = stop | start. Waits up to 30 s (ruling R5) for the wanted state; a service already there is left alone.
// FileOp copy: target = source file, extra = destination file (an existing destination is backed up first). data bit 1 = a missing source is skipped with a note; bit 2 = the destination takes the first free name (name, name-2, ...).
// FileOp rename takes the first free new name: extra, extra-2, extra-3 ... (never overwrites; the journal records the name used).
// target: key path, service name, command line, or path. value: registry value name (empty = (Default); for RegistryDelete
// empty = the whole key), attribute text, or the FileOp verb: rename | write | deleteContents | delete.
// data: DWORD value, start type, or the attribute bits FileAttributes clears. extra: REG_SZ text for RegistrySet (empty = use
// data), the new leaf name for rename, the content for write, the '|'-separated file names for delete (target then lists '|'-separated folders).
// FileAttributes always clears `data` bits on the files under target (recursive, skipping reparse points, desktop.ini and Thumbs.db); subfolders lose only Hidden.
struct Step{StepKind kind;std::wstring target,value;DWORD data=0;std::wstring extra;unsigned char option=0;DWORD regType=0;}; // option: 0 always runs; n>0 runs only when option n is chosen (bit n-1 of the chosen mask)
// regType: REG_MULTI_SZ makes a RegistrySet write the '|'-separated names in extra as a multi-string (empty extra = an empty list); 0 = REG_SZ / DWORD as above.
// group: Repairs, Display or FFS. restartNeeded: the change finishes only after Windows restarts. A Fix with no steps cannot run (see runnable).
struct Fix{unsigned id;const wchar_t*name;const wchar_t*summary;std::vector<Step> steps;const wchar_t*group=L"Repairs";bool restartNeeded=false;};
struct Outcome{unsigned id;bool ok;size_t stepsRun;DWORD error;std::wstring failedStep;std::vector<std::wstring> notes;std::wstring detail;}; // notes: steps skipped on purpose, e.g. "skipped (protected): BFE"; detail: why a command step failed (exit code and its last output)
// A command: the exit code (or the launch error when it never started) and the end of what it printed.
struct RunResult{DWORD code=0;bool started=true;std::wstring output;};
using pathrules::safeDir; // delete-target rule, shared with WayClean (path_rules.hpp)
namespace sys{inline std::wstring windowsDir();inline std::wstring profileDir();inline std::wstring roamingDir();inline std::wstring programDataDir();inline std::wstring desktopDir();}
namespace fake{inline std::wstring windowsDir();inline std::wstring profileDir();inline std::wstring roamingDir();inline std::wstring programDataDir();inline std::wstring desktopDir();}
// The Windows folder and the user / ProgramData anchors always come from system calls (never %SystemRoot%, %windir%, %USERPROFILE%, %APPDATA% or %ProgramData%, which
// the user can set under HKCU\Environment and an elevated run inherits); tests get the fake's fixed folders. "" = not trusted.
#ifdef WINDOWS_FIXES_INERT
#define FIX_SYS_ANCHOR(f) ::fixes::fake::f()
#else
#define FIX_SYS_ANCHOR(f) ::fixes::sys::f()
#endif
inline std::wstring windowsDir(){return FIX_SYS_ANCHOR(windowsDir);}
// A 32-bit build on 64-bit Windows would see System32 redirected to SysWOW64; the Sysnative alias reaches the real folder.
// Every System32 path token in the text is mapped (a plain path, a quoted executable, or an argument in a command line); System32x and the like are left alone.
// A match must also start at a boundary (the start, a space or a quote), so "D:\xC:\Windows\System32" is not touched.
inline std::wstring nativePath(const std::wstring&path,bool wow64,const std::wstring&windir=windowsDir()){if(!wow64)return path;const auto sys32=windir+L"\\System32";std::wstring out;size_t at=0;
 for(;;){const auto hit=std::search(path.begin()+std::ptrdiff_t(at),path.end(),sys32.begin(),sys32.end(),[](wchar_t a,wchar_t b){return towlower(a)==towlower(b);});const size_t i=size_t(hit-path.begin());out.append(path,at,i-at);if(hit==path.end())return out;
  const size_t end=i+sys32.size();const bool right=end==path.size()||wcschr(L"\\\" ",path[end]),left=i==0||wcschr(L" \"",path[i-1]);if(right&&left)out+=windir+L"\\Sysnative";else out.append(path,i,sys32.size());at=end;}}
inline bool isWow64(){static const bool w=[]{BOOL b=FALSE;IsWow64Process(GetCurrentProcess(),&b);return b!=FALSE;}();return w;}
struct Val{DWORD type=REG_DWORD;std::string bytes;};
struct Item{std::wstring path;DWORD attrs;};
inline Val dwordVal(DWORD d){Val v;v.type=REG_DWORD;v.bytes.assign(reinterpret_cast<const char*>(&d),sizeof(d));return v;}
inline Val szVal(const std::wstring&s){Val v;v.type=REG_SZ;v.bytes.assign(reinterpret_cast<const char*>(s.c_str()),(s.size()+1)*sizeof(wchar_t));return v;}
inline Val multiSzVal(const std::vector<std::wstring>&names){std::wstring w;for(auto&n:names)w+=n+L'\0';w+=L'\0';if(names.empty())w+=L'\0';Val v;v.type=REG_MULTI_SZ;v.bytes.assign(reinterpret_cast<const char*>(w.data()),w.size()*sizeof(wchar_t));return v;}
inline std::vector<std::wstring> multiSzNames(const Val&v){std::vector<std::wstring> out;if(v.type!=REG_MULTI_SZ)return out;std::wstring w(reinterpret_cast<const wchar_t*>(v.bytes.data()),v.bytes.size()/sizeof(wchar_t));
 for(size_t at=0;at<w.size()&&w[at];){const auto end=w.find(L'\0',at);out.push_back(w.substr(at,end==std::wstring::npos?end:end-at));if(end==std::wstring::npos)break;at=end+1;}return out;}
inline std::wstring valText(const Val&v){if(v.type==REG_MULTI_SZ){std::wstring t;for(auto&n:multiSzNames(v))t+=(t.empty()?L"":L", ")+n;return t.empty()?L"(empty list)":t;}
 if(v.type==REG_DWORD&&v.bytes.size()==4){DWORD d=0;memcpy(&d,v.bytes.data(),4);return std::to_wstring(d);}
 if(v.type==REG_SZ&&v.bytes.size()>=sizeof(wchar_t))return std::wstring(reinterpret_cast<const wchar_t*>(v.bytes.data()),v.bytes.size()/sizeof(wchar_t)-1);return L"(other data)";}

// ---- real system access ----
namespace sys {
struct Key{HKEY h=nullptr;~Key(){if(h)RegCloseKey(h);}};
inline DWORD open(const std::wstring&path,REGSAM access,bool create,Key&k){const auto cut=path.find(L'\\');const auto root=path.substr(0,cut);const auto sub=cut==std::wstring::npos?L"":path.substr(cut+1);HKEY r=root==L"HKLM"?HKEY_LOCAL_MACHINE:root==L"HKCU"?HKEY_CURRENT_USER:root==L"HKCR"?HKEY_CLASSES_ROOT:nullptr;if(!r)return ERROR_INVALID_PARAMETER;
 access|=KEY_WOW64_64KEY;return DWORD(create?RegCreateKeyExW(r,sub.c_str(),0,nullptr,0,access,nullptr,&k.h,nullptr):RegOpenKeyExW(r,sub.c_str(),0,access,&k.h));}
inline DWORD regGet(const std::wstring&path,const std::wstring&name,Val&v){Key k;DWORD e=open(path,KEY_QUERY_VALUE,false,k);if(e)return e;DWORD type=0,n=0;e=DWORD(RegQueryValueExW(k.h,name.c_str(),nullptr,&type,nullptr,&n));if(e)return e;
 v.type=type;v.bytes.assign(n,'\0');e=DWORD(RegQueryValueExW(k.h,name.c_str(),nullptr,&type,reinterpret_cast<BYTE*>(v.bytes.data()),&n));v.type=type;v.bytes.resize(n);return e;}
inline DWORD regSet(const std::wstring&path,const std::wstring&name,const Val&v){Key k;DWORD e=open(path,KEY_SET_VALUE,true,k);if(e)return e;return DWORD(RegSetValueExW(k.h,name.c_str(),0,v.type,reinterpret_cast<const BYTE*>(v.bytes.data()),DWORD(v.bytes.size())));}
inline DWORD regDelValue(const std::wstring&path,const std::wstring&name){Key k;DWORD e=open(path,KEY_SET_VALUE,false,k);return e?e:DWORD(RegDeleteValueW(k.h,name.c_str()));}
// shortcut: deletes the key with any subkeys but only its own values are journaled; fine for UserChoice (no subkeys), revisit for deeper keys.
inline DWORD regDelKey(const std::wstring&path){const auto cut=path.rfind(L'\\');if(cut==std::wstring::npos)return ERROR_INVALID_PARAMETER;Key k;DWORD e=open(path.substr(0,cut),KEY_ENUMERATE_SUB_KEYS|KEY_QUERY_VALUE|KEY_SET_VALUE|DELETE,false,k);return e?e:DWORD(RegDeleteTreeW(k.h,path.substr(cut+1).c_str()));}
inline DWORD regNames(const std::wstring&path,std::vector<std::wstring>&names){Key k;DWORD e=open(path,KEY_QUERY_VALUE,false,k);if(e)return e;wchar_t b[16384];for(DWORD i=0;;++i){DWORD n=16384;e=DWORD(RegEnumValueW(k.h,i,b,&n,nullptr,nullptr,nullptr,nullptr));if(e==ERROR_NO_MORE_ITEMS)return 0;if(e)return e;names.emplace_back(b,n);}}
inline DWORD regSubkeys(const std::wstring&path,std::vector<std::wstring>&names){Key k;DWORD e=open(path,KEY_ENUMERATE_SUB_KEYS,false,k);if(e)return e;wchar_t b[256];for(DWORD i=0;;++i){DWORD n=256;e=DWORD(RegEnumKeyExW(k.h,i,b,&n,nullptr,nullptr,nullptr,nullptr));if(e==ERROR_NO_MORE_ITEMS)return 0;if(e)return e;names.emplace_back(b,n);}}
struct Handle{SC_HANDLE h=nullptr;~Handle(){if(h)CloseServiceHandle(h);}};
inline DWORD svcOpen(const std::wstring&name,DWORD access,Handle&m,Handle&s){m.h=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);if(!m.h)return GetLastError();s.h=OpenServiceW(m.h,name.c_str(),access);return s.h?0:GetLastError();}
inline DWORD svcGet(const std::wstring&name,DWORD&start){Handle m,s;DWORD e=svcOpen(name,SERVICE_QUERY_CONFIG,m,s);if(e)return e;DWORD n=0;QueryServiceConfigW(s.h,nullptr,0,&n);if(!n)return GetLastError();std::vector<char> b(n);
 if(!QueryServiceConfigW(s.h,reinterpret_cast<QUERY_SERVICE_CONFIGW*>(b.data()),n,&n))return GetLastError();start=reinterpret_cast<QUERY_SERVICE_CONFIGW*>(b.data())->dwStartType;return 0;}
inline DWORD svcSet(const std::wstring&name,DWORD start){Handle m,s;DWORD e=svcOpen(name,SERVICE_CHANGE_CONFIG,m,s);if(e)return e;return ChangeServiceConfigW(s.h,SERVICE_NO_CHANGE,start,SERVICE_NO_CHANGE,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr)?0:GetLastError();}
inline DWORD svcQuery(SC_HANDLE s,DWORD&state){SERVICE_STATUS_PROCESS p{};DWORD n=0;if(!QueryServiceStatusEx(s,SC_STATUS_PROCESS_INFO,reinterpret_cast<BYTE*>(&p),sizeof(p),&n))return GetLastError();state=p.dwCurrentState;return 0;}
inline DWORD svcState(const std::wstring&name,DWORD&state){Handle m,s;DWORD e=svcOpen(name,SERVICE_QUERY_STATUS,m,s);return e?e:svcQuery(s.h,state);}
// The service control logic with the system calls passed in (tests script them). query(state) reads the state, send() asks for the stop / start, now() is a millisecond clock, nap() waits a moment.
// A service already STOP_PENDING / START_PENDING is waited on first (the request would fail with ERROR_SERVICE_CANNOT_ACCEPT_CTRL); then the request is sent and the state polled, all inside one timeoutMs.
template<class Query,class Send,class Now,class Nap> inline DWORD driveService(bool start,DWORD timeoutMs,Query query,Send send,Now now,Nap nap){const DWORD want=start?SERVICE_RUNNING:SERVICE_STOPPED;const ULONGLONG t0=now();DWORD cur=0;bool sent=false;
 for(;;){const DWORD e=query(cur);if(e)return e;if(cur==want)return 0;
  if(sent&&start&&cur==SERVICE_STOPPED)return ERROR_SERVICE_NEVER_STARTED; // the start request was accepted but the service is stopped again
  if(!sent&&cur!=SERVICE_START_PENDING&&cur!=SERVICE_STOP_PENDING){const DWORD r=send();if(r)return r;sent=true;continue;}
  if(now()-t0>=timeoutMs)return ERROR_SERVICE_REQUEST_TIMEOUT;nap();}}
// Asks the service to stop or start, then polls until it reaches STOPPED / RUNNING or timeoutMs passes (ERROR_SERVICE_REQUEST_TIMEOUT).
inline DWORD svcControl(const std::wstring&name,bool start,DWORD timeoutMs){Handle m,s;DWORD e=svcOpen(name,SERVICE_QUERY_STATUS|SERVICE_START|SERVICE_STOP,m,s);if(e)return e;
 return driveService(start,timeoutMs,[&](DWORD&c){return svcQuery(s.h,c);},[&]()->DWORD{
  if(start)return StartServiceW(s.h,0,nullptr)||GetLastError()==ERROR_SERVICE_ALREADY_RUNNING?0:GetLastError();
  SERVICE_STATUS st{};return ControlService(s.h,SERVICE_CONTROL_STOP,&st)||GetLastError()==ERROR_SERVICE_NOT_ACTIVE?0:GetLastError();},GetTickCount64,[]{Sleep(250);});}
// Names of the running services that depend on `name` (stopping it would fail with ERROR_DEPENDENT_SERVICES_RUNNING). A failed query reports none.
inline DWORD svcDependents(const std::wstring&name,std::vector<std::wstring>&out){Handle m,s;DWORD e=svcOpen(name,SERVICE_ENUMERATE_DEPENDENTS,m,s);if(e)return e;DWORD bytes=0,count=0;
 if(EnumDependentServicesW(s.h,SERVICE_ACTIVE,nullptr,0,&bytes,&count)||GetLastError()!=ERROR_MORE_DATA)return 0;std::vector<char> b(bytes);
 if(!EnumDependentServicesW(s.h,SERVICE_ACTIVE,reinterpret_cast<ENUM_SERVICE_STATUSW*>(b.data()),bytes,&bytes,&count))return GetLastError();
 for(DWORD i=0;i<count;++i)out.push_back(reinterpret_cast<ENUM_SERVICE_STATUSW*>(b.data())[i].lpServiceName);return 0;}
inline std::wstring windowsDir(){wchar_t b[MAX_PATH]{};const UINT n=GetSystemWindowsDirectoryW(b,MAX_PATH);return n&&n<MAX_PATH?std::wstring(b):std::wstring(L"C:\\Windows");}
// Same anchors as WayClean: the profile from the process token, AppData\Roaming under it, ProgramData from the known folder only when it sits directly under the Windows drive root.
inline std::wstring profileDir(){std::wstring out;HANDLE tok=nullptr;if(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&tok)){wchar_t b[MAX_PATH*2];DWORD n=DWORD(sizeof(b)/sizeof(b[0]));if(GetUserProfileDirectoryW(tok,b,&n))out=b;CloseHandle(tok);}return out;}
inline std::wstring roamingDir(){const auto p=profileDir();return p.empty()?p:p+L"\\AppData\\Roaming";}
inline std::wstring programDataDir(){std::wstring out;PWSTR pd=nullptr;if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData,0,nullptr,&pd))&&pd)out=pd;CoTaskMemFree(pd);
 const auto win=windowsDir();const auto cut=out.rfind(L'\\');return cut==2&&out.size()>3&&!win.empty()&&towlower(out[0])==towlower(win[0])?out:std::wstring();}
// The Desktop known folder (it may be redirected, for example into OneDrive), trusted only as a folder inside this account's profile.
inline std::wstring insideProfile(const std::wstring&path,const std::wstring&profile){return !profile.empty()&&path.size()>profile.size()+1&&_wcsnicmp(path.c_str(),profile.c_str(),profile.size())==0&&path[profile.size()]==L'\\'?path:std::wstring();}
inline std::wstring desktopDir(){std::wstring out;PWSTR d=nullptr;if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop,0,nullptr,&d))&&d)out=d;CoTaskMemFree(d);return insideProfile(out,profileDir());}
// Runs a command with its output captured through a pipe that is read until the command closes it, so a chatty command cannot block on a full pipe.
// Only the last 2,000 characters are kept (decoded with the console code page).
inline RunResult run(const std::wstring&cmd){RunResult r;SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};HANDLE rd=nullptr,wr=nullptr;
 if(!CreatePipe(&rd,&wr,&sa,0)){r.started=false;r.code=GetLastError();return r;}SetHandleInformation(rd,HANDLE_FLAG_INHERIT,0);
 HANDLE nul=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr);
 STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;si.hStdInput=nul==INVALID_HANDLE_VALUE?nullptr:nul;si.hStdOutput=wr;si.hStdError=wr;
 std::wstring c=cmd;PROCESS_INFORMATION pi{};const BOOL ok=CreateProcessW(nullptr,c.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi);const DWORD launch=ok?0:GetLastError();
 CloseHandle(wr);if(nul!=INVALID_HANDLE_VALUE)CloseHandle(nul);
 if(!ok){CloseHandle(rd);r.started=false;r.code=launch;return r;}
 constexpr size_t keep=8192;std::string bytes;char buf[4096];DWORD got=0;
 while(ReadFile(rd,buf,sizeof(buf),&got,nullptr)&&got){bytes.append(buf,got);if(bytes.size()>2*keep)bytes.erase(0,bytes.size()-keep);}
 CloseHandle(rd);WaitForSingleObject(pi.hProcess,INFINITE);GetExitCodeProcess(pi.hProcess,&r.code);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
 if(!bytes.empty()){const int n=MultiByteToWideChar(CP_OEMCP,0,bytes.data(),int(bytes.size()),nullptr,0);r.output.assign(size_t(n),L'\0');MultiByteToWideChar(CP_OEMCP,0,bytes.data(),int(bytes.size()),r.output.data(),n);
  if(r.output.size()>2000)r.output.erase(0,r.output.size()-2000);}
 return r;}
// Tells Explorer that file associations changed, so icons and Open actions follow the repair (and its Undo) at once.
inline void assocChanged(){SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);}
inline DWORD attrList(const std::wstring&dir,std::vector<Item>&out){WIN32_FIND_DATAW d{};HANDLE f=FindFirstFileW((dir+L"\\*").c_str(),&d);if(f==INVALID_HANDLE_VALUE){const DWORD e=GetLastError();return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND?0:e;}DWORD result=0;
 do{const std::wstring n=d.cFileName;if(n==L"."||n==L"..")continue;const auto p=dir+L"\\"+n;out.push_back({p,d.dwFileAttributes});if((d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&!(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))result=attrList(p,out)?result?result:ERROR_ACCESS_DENIED:result;}while(FindNextFileW(f,&d));FindClose(f);return result;}
inline HANDLE attrOpen(const std::wstring&path){return CreateFileW(path.c_str(),FILE_WRITE_ATTRIBUTES|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);}
inline DWORD attrFinal(HANDLE h,std::wstring&path){path.assign(512,L'\0');DWORD n=GetFinalPathNameByHandleW(h,path.data(),DWORD(path.size()),VOLUME_NAME_DOS|FILE_NAME_NORMALIZED);if(n>=path.size()){path.resize(size_t(n)+1);n=GetFinalPathNameByHandleW(h,path.data(),DWORD(path.size()),VOLUME_NAME_DOS|FILE_NAME_NORMALIZED);}if(!n)return GetLastError();if(n>=path.size())return ERROR_INSUFFICIENT_BUFFER;path.resize(n);return 0;}
inline DWORD attrWrite(HANDLE h,DWORD attrs){FILE_BASIC_INFO info{};if(!GetFileInformationByHandleEx(h,FileBasicInfo,&info,sizeof(info)))return GetLastError();if(info.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)return ERROR_REPARSE_POINT_ENCOUNTERED;
 info={};info.FileAttributes=attrs;return SetFileInformationByHandle(h,FileBasicInfo,&info,sizeof(info))?0:GetLastError();}
inline void attrClose(HANDLE h){CloseHandle(h);}
inline bool fileExists(const std::wstring&p){return GetFileAttributesW(p.c_str())!=INVALID_FILE_ATTRIBUTES;}
inline DWORD fileMove(const std::wstring&from,const std::wstring&to){return MoveFileExW(from.c_str(),to.c_str(),MOVEFILE_WRITE_THROUGH)?0:GetLastError();}
inline DWORD fileDelete(const std::wstring&p){return DeleteFileW(p.c_str())?0:GetLastError();}
inline DWORD readBytes(HANDLE handle,std::string& out,size_t cap){
 LARGE_INTEGER size{};
 if(!GetFileSizeEx(handle,&size))return GetLastError();
 if(size.QuadPart<0||ULONGLONG(size.QuadPart)>cap)return ERROR_FILE_TOO_LARGE;
 out.resize(size_t(size.QuadPart));DWORD got=0;
 if(!out.empty()&&!ReadFile(handle,out.data(),DWORD(out.size()),&got,nullptr))return GetLastError();
 return got==out.size()?0:ERROR_READ_FAULT;
}
inline DWORD fileRead(const std::wstring& path,std::string& out,size_t cap){
 offline_windows::FileHandle input{CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
  FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 BY_HANDLE_FILE_INFORMATION info{};
 if(input.handle==INVALID_HANDLE_VALUE)return GetLastError();
 if(!offline_windows::fileVersion(input.handle,info))return ERROR_INVALID_DATA;
 return readBytes(input.handle,out,cap);
}
struct FileParent {
 offline_windows::FileHandle directory{INVALID_HANDLE_VALUE};
 std::wstring leaf,absolute;
 explicit FileParent(const std::wstring& path){
  const auto slash=path.rfind(L'\\');
  if(slash==path.npos||slash+1==path.size())return;
  const auto parent=path.substr(0,slash==2?3:slash);
  leaf=path.substr(slash+1);
  directory.handle=CreateFileW(parent.c_str(),FILE_READ_ATTRIBUTES|FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE,
   nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
  BY_HANDLE_FILE_INFORMATION info{};wchar_t finalPath[32768]{};
  if(directory.handle==INVALID_HANDLE_VALUE||!GetFileInformationByHandle(directory.handle,&info)||
     !(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))return;
  const DWORD got=GetFinalPathNameByHandleW(directory.handle,finalPath,_countof(finalPath),FILE_NAME_NORMALIZED|VOLUME_NAME_GUID);
  if(!got||got>=_countof(finalPath))return;
  absolute.assign(finalPath,got);
  if(absolute.back()!=L'\\')absolute+=L'\\';
 }
 HANDLE open()const{
  return CreateFileW((absolute+leaf).c_str(),GENERIC_READ|DELETE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
   FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
 }
};
inline bool sameFile(const BY_HANDLE_FILE_INFORMATION& first,const BY_HANDLE_FILE_INFORMATION& second){
 return first.dwVolumeSerialNumber==second.dwVolumeSerialNumber&&first.nFileIndexHigh==second.nFileIndexHigh&&
  first.nFileIndexLow==second.nFileIndexLow;
}
inline DWORD publishFile(const FileParent& parent,HANDLE original,const std::string& data,const FILE_BASIC_INFO* metadata,
                         BY_HANDLE_FILE_INFORMATION* installed){
 DWORD volumeFlags=0,securitySize=0;
 if(!GetVolumeInformationByHandleW(parent.directory.handle,nullptr,0,nullptr,nullptr,&volumeFlags,nullptr,0))return GetLastError();
 std::vector<BYTE> security;
 if(original!=INVALID_HANDLE_VALUE&&(volumeFlags&FILE_PERSISTENT_ACLS)){
  GetKernelObjectSecurity(original,DACL_SECURITY_INFORMATION,nullptr,0,&securitySize);
  if(!securitySize)return GetLastError();
  security.resize(securitySize);
  if(!GetKernelObjectSecurity(original,DACL_SECURITY_INFORMATION,security.data(),securitySize,&securitySize))return GetLastError();
 }
 SECURITY_ATTRIBUTES access{sizeof(access),security.data(),FALSE};
 const auto path=parent.absolute+parent.leaf;
 const auto temporary=journal::uniqueSibling(path,L".waymark-stage-");
 if(temporary.empty())return ERROR_GEN_FAILURE;
 offline_windows::FileHandle staged{CreateFileW(temporary.c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,0,
  security.empty()?nullptr:&access,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
 if(staged.handle==INVALID_HANDLE_VALUE)return GetLastError();
 DWORD written=0,error=0;
 if(!WriteFile(staged.handle,data.data(),DWORD(data.size()),&written,nullptr))error=GetLastError();
 else if(written!=data.size())error=ERROR_WRITE_FAULT;
 if(!error&&metadata){
  FILE_BASIC_INFO attributes=*metadata;
  attributes.FileAttributes&=FILE_ATTRIBUTE_READONLY|FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_ARCHIVE|FILE_ATTRIBUTE_NOT_CONTENT_INDEXED;
  if(!SetFileInformationByHandle(staged.handle,FileBasicInfo,&attributes,sizeof(attributes)))error=GetLastError();
 }
 if(!error&&!FlushFileBuffers(staged.handle))error=GetLastError();
 if(!error&&installed&&!offline_windows::fileVersion(staged.handle,*installed))error=ERROR_INVALID_DATA;
 std::wstring saved;
 if(!error&&original!=INVALID_HANDLE_VALUE){
  BY_HANDLE_FILE_INFORMATION expected{},observed{};
  if(!offline_windows::fileVersion(original,expected)||!offline_windows::fileVersion(path,observed)||
     !sameFile(expected,observed))error=ERROR_REVISION_MISMATCH;
  else if(expected.dwFileAttributes&FILE_ATTRIBUTE_READONLY)error=ERROR_ACCESS_DENIED;
  else{
   // Move the checked object by handle. A unique sibling retains the original if publication or rollback is interrupted.
   saved=journal::uniqueSibling(path,L".waymark-saved-");
   if(saved.empty())error=ERROR_GEN_FAILURE;
   else if(!journal::renameFile(original,saved))error=GetLastError();
  }
 }
 if(!error){
  if(journal::renameFile(staged.handle,path)){
   if(!saved.empty())journal::deleteFile(original);
   return 0;
  }
  error=GetLastError();
  // Restore the original only if the name is still free. A competing file leaves the original in its saved sibling.
  if(!saved.empty())journal::renameFile(original,path);
 }
 journal::deleteFile(staged.handle);
 return error?error:ERROR_WRITE_FAULT;
}
inline DWORD installFile(const std::wstring& path,const std::string& bytes,FileChange& change,bool createOnly){
 const FileParent parent(path);
 if(parent.absolute.empty())return ERROR_PATH_NOT_FOUND;
 offline_windows::FileHandle current{parent.open()};
 change.existed=current.handle!=INVALID_HANDLE_VALUE;
 if(change.existed){
  if(createOnly)return ERROR_FILE_EXISTS;
  if(!offline_windows::fileVersion(current.handle,change.beforeVersion)||
     !GetFileInformationByHandleEx(current.handle,FileBasicInfo,&change.metadata,sizeof(change.metadata)))return ERROR_INVALID_DATA;
  if(const auto error=readBytes(current.handle,change.before,maxBackup))return error;
 }else if(!journal::missing(GetLastError()))return GetLastError();
 change.installed=bytes;
 FILE_BASIC_INFO metadata=change.metadata;
 metadata.LastWriteTime={};metadata.ChangeTime={};
 return publishFile(parent,current.handle,bytes,change.existed?&metadata:nullptr,&change.version);
}
inline DWORD undoFile(const std::wstring& path,const FileChange& change,BY_HANDLE_FILE_INFORMATION* restored=nullptr){
 const FileParent parent(path);
 if(parent.absolute.empty())return ERROR_REVISION_MISMATCH;
 offline_windows::FileHandle current{parent.open()};
 BY_HANDLE_FILE_INFORMATION info{};std::string bytes;
 if(!offline_windows::fileVersion(current.handle,info)||!sameFile(info,change.version)||
    readBytes(current.handle,bytes,maxBackup)||bytes!=change.installed)return ERROR_REVISION_MISMATCH;
 if(change.existed)return publishFile(parent,current.handle,change.before,&change.metadata,restored);
 return journal::deleteFile(current.handle)?0:GetLastError();
}
// The folder an attribute walk starts in must be a plain folder: not a reparse point, and its real path must equal its long path (no junction, symlink, subst or mapped drive on the way).
// A folder that does not exist is fine (nothing to walk). Same rule as WayClean's partState.
inline bool rootOk(const std::wstring&dir){HANDLE h=CreateFileW(dir.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);if(h==INVALID_HANDLE_VALUE){const DWORD e=GetLastError();return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND;}
 BY_HANDLE_FILE_INFORMATION bi{};const bool info=GetFileInformationByHandle(h,&bi)!=FALSE;std::wstring fin(512,L'\0');DWORD n=GetFinalPathNameByHandleW(h,fin.data(),DWORD(fin.size()),VOLUME_NAME_DOS|FILE_NAME_NORMALIZED);if(n>=fin.size()){fin.resize(n+1);n=GetFinalPathNameByHandleW(h,fin.data(),DWORD(fin.size()),VOLUME_NAME_DOS|FILE_NAME_NORMALIZED);}CloseHandle(h);
 if(!info||(bi.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||!n||n>=fin.size())return false;fin.resize(n);if(fin.compare(0,8,L"\\\\?\\UNC\\")==0)fin=L"\\"+fin.substr(7);else if(fin.compare(0,4,L"\\\\?\\")==0)fin=fin.substr(4);
 std::wstring lg(512,L'\0');DWORD m=GetLongPathNameW(dir.c_str(),lg.data(),DWORD(lg.size()));if(m>=lg.size()){lg.resize(m+1);m=GetLongPathNameW(dir.c_str(),lg.data(),DWORD(lg.size()));}if(!m||m>=lg.size())return false;lg.resize(m);
 while(fin.size()>3&&fin.back()==L'\\')fin.pop_back();while(lg.size()>3&&lg.back()==L'\\')lg.pop_back();return _wcsicmp(fin.c_str(),lg.c_str())==0;}
// device: a display device name such as \\.\DISPLAY1. index: a mode number, or ENUM_CURRENT_SETTINGS. flags 0 = this session only; CDS_UPDATEREGISTRY also saves it.
inline bool displayEnum(const std::wstring&device,DWORD index,DEVMODEW&dm){dm=DEVMODEW{};dm.dmSize=sizeof(dm);return EnumDisplaySettingsExW(device.c_str(),index,&dm,0)!=FALSE;}
inline LONG displayChange(const std::wstring&device,DEVMODEW&dm,DWORD flags){return ChangeDisplaySettingsExW(device.c_str(),&dm,nullptr,flags,nullptr);}
// Deletes everything inside dir (not dir itself). Reparse points are removed as links, never followed.
// The folder itself must not be a junction or link either: its target would be emptied instead.
inline DWORD fileClear(const std::wstring&dir){if(!safeDir(dir))return ERROR_INVALID_PARAMETER;{const DWORD a=GetFileAttributesW(dir.c_str());if(a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_REPARSE_POINT))return ERROR_INVALID_PARAMETER;}WIN32_FIND_DATAW d{};HANDLE f=FindFirstFileW((dir+L"\\*").c_str(),&d);if(f==INVALID_HANDLE_VALUE){const DWORD e=GetLastError();return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND?0:e;}DWORD result=0;
 do{const std::wstring n=d.cFileName;if(n==L"."||n==L"..")continue;const auto p=dir+L"\\"+n;const bool isDir=(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0,link=(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)!=0;DWORD e=0;
  if(isDir&&!link){e=fileClear(p);if(!e&&!RemoveDirectoryW(p.c_str()))e=GetLastError();}else{SetFileAttributesW(p.c_str(),FILE_ATTRIBUTE_NORMAL);if(!(isDir?RemoveDirectoryW(p.c_str()):DeleteFileW(p.c_str())))e=GetLastError();}
  if(e&&!result)result=e;}while(FindNextFileW(f,&d));FindClose(f);return result;}
}
// ---- in-memory fake ----
namespace fake {
inline std::map<std::wstring,std::map<std::wstring,Val>>&keys(){static std::map<std::wstring,std::map<std::wstring,Val>> m;return m;}
inline std::map<std::wstring,DWORD>&services(){static std::map<std::wstring,DWORD> m;return m;}
inline std::map<std::wstring,DWORD>&attrs(){static std::map<std::wstring,DWORD> m;return m;}      // file path -> attributes
inline std::map<std::wstring,std::string>&files(){static std::map<std::wstring,std::string> m;return m;}
inline std::vector<std::wstring>&commands(){static std::vector<std::wstring> v;return v;}
inline int&failAt(){static int n=0;return n;}   // the Nth changing call (1-based) fails with access denied; 0 = never
inline int&calls(){static int n=0;return n;}
inline std::map<std::wstring,DWORD>&serviceStates(){static std::map<std::wstring,DWORD> m;return m;} // service name -> SERVICE_RUNNING / SERVICE_STOPPED; absent = not installed
inline std::set<std::wstring>&hangingServices(){static std::set<std::wstring> s;return s;}   // stop/start never completes: control returns ERROR_SERVICE_REQUEST_TIMEOUT at once
inline std::wstring windowsDir(){return L"C:\\Windows";}   // fixed, whatever %SystemRoot% says
inline std::set<std::wstring>&redirectedRoots(){static std::set<std::wstring> s;return s;} // folders that are links / redirected: the attribute walk refuses them
inline bool&anchorsTrusted(){static bool t=true;return t;} // false: the profile / ProgramData anchors are not trusted (they come back empty)
inline std::wstring&profileText(){static std::wstring p=L"C:\\Profiles\\Test";return p;}
inline std::wstring profileDir(){return anchorsTrusted()?profileText():std::wstring();}
inline std::wstring roamingDir(){return anchorsTrusted()?profileText()+L"\\AppData\\Roaming":std::wstring();}
inline std::wstring programDataDir(){return anchorsTrusted()?std::wstring(L"C:\\ProgramData"):std::wstring();}
inline std::wstring&desktopText(){static std::wstring d;return d;} // empty: the Desktop under the profile; set to a redirected Desktop, or "" with anchorsTrusted() false
inline std::wstring desktopDir(){return ::fixes::sys::insideProfile(desktopText().empty()?profileText()+L"\\Desktop":desktopText(),profileDir());}
inline std::wstring&runOutput(){static std::wstring s;return s;} // what a failing command printed
inline int&assocNotices(){static int n=0;return n;}            // Explorer association refreshes sent
inline void assocChanged(){++assocNotices();}
inline std::map<std::wstring,std::vector<std::wstring>>&dependents(){static std::map<std::wstring,std::vector<std::wstring>> m;return m;} // service -> services that depend on it (counted when they are running)
inline std::set<std::wstring>&protectedServices(){static std::set<std::wstring> s;return s;} // services whose start type Windows refuses to change
inline std::map<std::wstring,std::vector<DEVMODEW>>&displayModes(){static std::map<std::wstring,std::vector<DEVMODEW>> m;return m;} // device -> modes it lists
inline std::map<std::wstring,DEVMODEW>&displayCurrent(){static std::map<std::wstring,DEVMODEW> m;return m;}
inline int&displayApplies(){static int n=0;return n;}   // every ChangeDisplaySettingsEx call
inline int&displayPersists(){static int n=0;return n;}  // calls that also saved the mode (CDS_UPDATEREGISTRY)
inline DWORD&attrError(){static DWORD e=0;return e;}   // what attrList reports after listing (a folder it could not read)
inline HANDLE&attrGate(){static HANDLE h=nullptr;return h;}   // when set, attrList blocks on it (a test holds a folder walk open)
inline HANDLE&regGate(){static HANDLE h=nullptr;return h;}   // when set, regSubkeys blocks on it (a test holds the 9006 scan open)
inline std::map<std::wstring,std::wstring>&attributeRedirects(){static std::map<std::wstring,std::wstring> m;return m;} // parent swaps observed only when an item is opened after enumeration
inline std::map<std::wstring,DWORD>& fileIdentities(){static std::map<std::wstring,DWORD> values;return values;}
inline void reset(){fileIdentities().clear();desktopText().clear();runOutput().clear();assocNotices()=0;attributeRedirects().clear();attrGate()=nullptr;regGate()=nullptr;attrError()=0;keys().clear();services().clear();serviceStates().clear();dependents().clear();redirectedRoots().clear();anchorsTrusted()=true;profileText()=L"C:\\Profiles\\Test";hangingServices().clear();attrs().clear();files().clear();commands().clear();protectedServices().clear();displayModes().clear();displayCurrent().clear();displayApplies()=0;displayPersists()=0;failAt()=0;calls()=0;}
inline Val dword(DWORD d){return dwordVal(d);}
inline bool fail(){++calls();return failAt()&&calls()==failAt();}
inline bool under(const std::wstring&p,const std::wstring&dir){return p.size()>dir.size()&&p.compare(0,dir.size(),dir)==0&&p[dir.size()]==L'\\';}
inline DWORD regGet(const std::wstring&path,const std::wstring&name,Val&v){auto k=keys().find(path);if(k==keys().end())return ERROR_FILE_NOT_FOUND;auto i=k->second.find(name);if(i==k->second.end())return ERROR_FILE_NOT_FOUND;v=i->second;return 0;}
inline DWORD regSet(const std::wstring&path,const std::wstring&name,const Val&v){if(fail())return ERROR_ACCESS_DENIED;keys()[path][name]=v;return 0;}
inline DWORD regDelValue(const std::wstring&path,const std::wstring&name){if(fail())return ERROR_ACCESS_DENIED;auto k=keys().find(path);return k!=keys().end()&&k->second.erase(name)?0:ERROR_FILE_NOT_FOUND;}
inline DWORD regDelKey(const std::wstring&path){if(fail())return ERROR_ACCESS_DENIED;return keys().erase(path)?0:ERROR_FILE_NOT_FOUND;}
inline DWORD regNames(const std::wstring&path,std::vector<std::wstring>&names){auto k=keys().find(path);if(k==keys().end())return ERROR_FILE_NOT_FOUND;for(auto&p:k->second)names.push_back(p.first);return 0;}
inline DWORD regSubkeys(const std::wstring&path,std::vector<std::wstring>&names){if(HANDLE g=regGate())WaitForSingleObject(g,10000);const auto pre=path+L"\\";std::set<std::wstring> seen;bool any=keys().count(path)!=0;
 for(auto&k:keys())if(k.first.compare(0,pre.size(),pre)==0){any=true;seen.insert(k.first.substr(pre.size(),k.first.find(L'\\',pre.size())-pre.size()));}
 if(!any)return ERROR_FILE_NOT_FOUND;names.insert(names.end(),seen.begin(),seen.end());return 0;}
inline DWORD svcState(const std::wstring&name,DWORD&state){auto i=serviceStates().find(name);if(i==serviceStates().end())return ERROR_SERVICE_DOES_NOT_EXIST;state=i->second;return 0;}
inline DWORD svcControl(const std::wstring&name,bool start,DWORD){auto i=serviceStates().find(name);if(i==serviceStates().end())return ERROR_SERVICE_DOES_NOT_EXIST;if(hangingServices().count(name))return ERROR_SERVICE_REQUEST_TIMEOUT;if(fail())return ERROR_ACCESS_DENIED;i->second=start?SERVICE_RUNNING:SERVICE_STOPPED;return 0;}
inline DWORD svcDependents(const std::wstring&name,std::vector<std::wstring>&out){auto d=dependents().find(name);if(d==dependents().end())return 0;for(auto&n:d->second){auto s=serviceStates().find(n);if(s!=serviceStates().end()&&s->second==SERVICE_RUNNING)out.push_back(n);}return 0;}
inline DWORD svcGet(const std::wstring&name,DWORD&start){auto i=services().find(name);if(i==services().end())return ERROR_SERVICE_DOES_NOT_EXIST;start=i->second;return 0;}
inline DWORD svcSet(const std::wstring&name,DWORD start){if(protectedServices().count(name))return ERROR_ACCESS_DENIED;if(fail())return ERROR_ACCESS_DENIED;auto i=services().find(name);if(i==services().end())return ERROR_SERVICE_DOES_NOT_EXIST;i->second=start;return 0;}
inline RunResult run(const std::wstring&cmd){RunResult r;if(fail()){r.code=ERROR_ACCESS_DENIED;r.output=runOutput();return r;}commands().push_back(cmd);return r;}
inline DWORD attrList(const std::wstring&dir,std::vector<Item>&out){if(HANDLE g=attrGate())WaitForSingleObject(g,10000);for(auto&p:attrs())if(under(p.first,dir))out.push_back({p.first,p.second});return attrError();}
inline HANDLE attrOpen(const std::wstring&path){std::wstring resolved=path;for(auto&r:attributeRedirects())if(under(path,r.first))resolved=r.second+path.substr(r.first.size());if(!attrs().count(resolved)){SetLastError(ERROR_FILE_NOT_FOUND);return INVALID_HANDLE_VALUE;}return new std::wstring(resolved);}
inline DWORD attrFinal(HANDLE h,std::wstring&path){path=*static_cast<std::wstring*>(h);return 0;}
inline DWORD attrWrite(HANDLE h,DWORD a){if(fail())return ERROR_ACCESS_DENIED;auto&v=attrs()[*static_cast<std::wstring*>(h)];if(v&FILE_ATTRIBUTE_REPARSE_POINT)return ERROR_REPARSE_POINT_ENCOUNTERED;v=a;return 0;}
inline void attrClose(HANDLE h){delete static_cast<std::wstring*>(h);}
inline bool fileExists(const std::wstring&p){if(files().count(p))return true;for(auto&f:files())if(under(f.first,p))return true;return false;}
inline DWORD fileMove(const std::wstring&from,const std::wstring&to){if(fail())return ERROR_ACCESS_DENIED;std::map<std::wstring,std::string> moved;for(auto it=files().begin();it!=files().end();){if(it->first==from||under(it->first,from)){moved[to+it->first.substr(from.size())]=it->second;it=files().erase(it);}else ++it;}files().insert(moved.begin(),moved.end());return moved.empty()?ERROR_FILE_NOT_FOUND:0;}
inline DWORD installFile(const std::wstring& path,const std::string& bytes,FileChange& change,bool createOnly){
 const auto found=files().find(path);
 if(found!=files().end()){
  if(createOnly)return ERROR_FILE_EXISTS;
  if(found->second.size()>maxBackup)return ERROR_FILE_TOO_LARGE;
  change.existed=true;change.before=found->second;change.beforeVersion.nFileIndexLow=fileIdentities()[path];
 }
 if(fail())return ERROR_ACCESS_DENIED;
 change.installed=bytes;change.version.nFileIndexLow=++fileIdentities()[path];files()[path]=bytes;
 return 0;
}
inline DWORD undoFile(const std::wstring& path,const FileChange& change,BY_HANDLE_FILE_INFORMATION* restored=nullptr){
 const auto found=files().find(path);
 if(found==files().end()||found->second!=change.installed||fileIdentities()[path]!=change.version.nFileIndexLow)return ERROR_REVISION_MISMATCH;
 if(fail())return ERROR_ACCESS_DENIED;
 const auto identity=++fileIdentities()[path];
 if(change.existed)found->second=change.before;
 else files().erase(found);
 if(restored)restored->nFileIndexLow=identity;
 return 0;
}
inline DWORD fileDelete(const std::wstring&p){if(fail())return ERROR_ACCESS_DENIED;return files().erase(p)?0:ERROR_FILE_NOT_FOUND;}
inline bool displayEnum(const std::wstring&device,DWORD index,DEVMODEW&dm){if(index==ENUM_CURRENT_SETTINGS){auto c=displayCurrent().find(device);if(c==displayCurrent().end())return false;dm=c->second;return true;}
 auto m=displayModes().find(device);if(m==displayModes().end()||index>=m->second.size())return false;dm=m->second[index];return true;}
inline LONG displayChange(const std::wstring&device,DEVMODEW&dm,DWORD flags){auto m=displayModes().find(device);if(m==displayModes().end())return DISP_CHANGE_BADPARAM;++displayApplies();
 bool listed=false;for(auto&l:m->second)listed=listed||(l.dmPelsWidth==dm.dmPelsWidth&&l.dmPelsHeight==dm.dmPelsHeight&&l.dmBitsPerPel==dm.dmBitsPerPel&&l.dmDisplayFrequency==dm.dmDisplayFrequency);
 if(!listed)return DISP_CHANGE_BADMODE;if(flags&CDS_UPDATEREGISTRY)++displayPersists();displayCurrent()[device]=dm;return DISP_CHANGE_SUCCESSFUL;}
inline DWORD fileRead(const std::wstring&p,std::string&out,size_t cap){auto i=files().find(p);if(i==files().end())return ERROR_FILE_NOT_FOUND;if(i->second.size()>cap)return ERROR_FILE_TOO_LARGE;out=i->second;return 0;}
inline bool rootOk(const std::wstring&dir){return redirectedRoots().count(dir)==0;}
inline DWORD fileClear(const std::wstring&dir){if(!safeDir(dir))return ERROR_INVALID_PARAMETER;if(fail())return ERROR_ACCESS_DENIED;for(auto it=files().begin();it!=files().end();)it=under(it->first,dir)?files().erase(it):std::next(it);return 0;}
}
}
#ifdef WINDOWS_FIXES_INERT
#define FIX_SYS_NS ::fixes::fake
#else
#define FIX_SYS_NS ::fixes::sys
#endif
#define FIX_SYS_REG_GET FIX_SYS_NS::regGet
#define FIX_SYS_REG_SET FIX_SYS_NS::regSet
#define FIX_SYS_REG_DEL_VALUE FIX_SYS_NS::regDelValue
#define FIX_SYS_REG_DEL_KEY FIX_SYS_NS::regDelKey
#define FIX_SYS_REG_NAMES FIX_SYS_NS::regNames
#define FIX_SYS_REG_SUBKEYS FIX_SYS_NS::regSubkeys
#define FIX_SYS_SVC_STATE FIX_SYS_NS::svcState
#define FIX_SYS_SVC_CONTROL FIX_SYS_NS::svcControl
#define FIX_SYS_SVC_DEPENDENTS FIX_SYS_NS::svcDependents
#define FIX_SYS_SVC_GET FIX_SYS_NS::svcGet
#define FIX_SYS_SVC_SET FIX_SYS_NS::svcSet
#define FIX_SYS_RUN FIX_SYS_NS::run
#define FIX_SYS_ASSOC_CHANGED FIX_SYS_NS::assocChanged
#define FIX_SYS_ATTR_LIST FIX_SYS_NS::attrList
#define FIX_SYS_ATTR_OPEN FIX_SYS_NS::attrOpen
#define FIX_SYS_ATTR_FINAL FIX_SYS_NS::attrFinal
#define FIX_SYS_ATTR_WRITE FIX_SYS_NS::attrWrite
#define FIX_SYS_ATTR_CLOSE FIX_SYS_NS::attrClose
#define FIX_SYS_FILE_EXISTS FIX_SYS_NS::fileExists
#define FIX_SYS_FILE_MOVE FIX_SYS_NS::fileMove
#define FIX_SYS_FILE_DELETE FIX_SYS_NS::fileDelete
#define FIX_SYS_FILE_CLEAR FIX_SYS_NS::fileClear
#define FIX_SYS_FILE_READ FIX_SYS_NS::fileRead
#define FIX_SYS_ROOT_OK FIX_SYS_NS::rootOk
#define FIX_SYS_DISPLAY_ENUM FIX_SYS_NS::displayEnum
#define FIX_SYS_DISPLAY_CHANGE FIX_SYS_NS::displayChange
namespace fixes {
// Where each run's bench-log row (the 7 shared columns) goes; tests replace it, the default appends to the last bench log folder.
inline void (*logLine)(std::initializer_list<std::wstring>)=bench_log::appendToLast;
// The Windows account the fixes apply to (shown first in the review); tests replace it.
inline std::wstring realAccount(){wchar_t b[257]{};DWORD n=257;return GetUserNameW(b,&n)?std::wstring(b):std::wstring(L"(unknown)");}
inline std::wstring (*accountName)()=realAccount;

// ---- catalog (data, built only from the approved checklist, sections 3.1-3.4) ----
struct ServiceRow{const wchar_t*name;DWORD start;bool networking;}; // start: 2 Automatic, 3 Manual
inline const ServiceRow serviceTable[]={ // Windows 10/11 defaults (assumed; compare with a clean image before shipping). Networking rows are also 3393.
 {L"BFE",2,true},{L"mpssvc",2,true},{L"Dhcp",2,true},{L"Dnscache",2,true},{L"nsi",2,true},{L"NlaSvc",2,true},{L"netprofm",3,true},{L"Netman",3,true},{L"iphlpsvc",2,true},{L"LanmanWorkstation",2,true},{L"LanmanServer",2,true},{L"lmhosts",3,true},{L"Wcmsvc",2,true},{L"RasMan",3,true},
 {L"EventLog",2,false},{L"Winmgmt",2,false},{L"Schedule",2,false},{L"ProfSvc",2,false},{L"Themes",2,false},{L"AudioSrv",2,false},{L"AudioEndpointBuilder",2,false},{L"CryptSvc",2,false},{L"Spooler",2,false},{L"UserManager",2,false},{L"msiserver",3,false},{L"wuauserv",3,false},{L"TrustedInstaller",3,false},{L"BITS",2,false}};
inline Fix servicesFix(unsigned id,const wchar_t*name,const wchar_t*summary,bool networkingOnly){Fix f{id,name,summary,{}};for(auto&r:serviceTable)if(r.networking||!networkingOnly)f.steps.push_back({StepKind::ServiceStartType,r.name,L"",r.start});return f;}
inline std::vector<Fix> buildCatalog(){std::vector<Fix> c;
 // Only the machine registration is repaired: a per-user choice (UserChoice, HKCU Classes) is Windows-protected and Undo could not put it back, so it is reported instead (userOverrides).
 {Fix f{3289,L"File Association Fix",L"Repairs file associations for com, exe, bat, pif, scr and reg files.",{}};const wchar_t*ext[]={L"com",L"exe",L"bat",L"pif",L"scr",L"reg"};
  for(auto e:ext)f.steps.push_back({StepKind::RegistrySet,std::wstring(L"HKLM\\SOFTWARE\\Classes\\.")+e,L"",0,std::wstring(e)+L"file"});
  const wchar_t*cmd[]={L"\"%1\" %*",L"\"%1\" %*",L"\"%1\" %*",L"\"%1\" %*",L"\"%1\" /S",L"regedit.exe \"%1\""};
  for(size_t i=0;i<6;++i)f.steps.push_back({StepKind::RegistrySet,std::wstring(L"HKLM\\SOFTWARE\\Classes\\")+ext[i]+L"file\\shell\\open\\command",L"",0,cmd[i]});
  c.push_back(std::move(f));}
 {Fix f{3287,L"Reset File Attributes",L"Clears Hidden and System on files in your user folders and Start Menu (off unless you choose it).",{}};
  const wchar_t*dirs[]={L"%DESKTOP%",L"%USERPROFILE%\\Documents",L"%USERPROFILE%\\Downloads",L"%USERPROFILE%\\Pictures",L"%USERPROFILE%\\Music",L"%USERPROFILE%\\Videos",L"%APPDATA%\\Microsoft\\Windows\\Start Menu",L"%ProgramData%\\Microsoft\\Windows\\Start Menu"};
  for(auto d:dirs)f.steps.push_back({StepKind::FileAttributes,d,L"clear Hidden and System; keep ReadOnly",FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM,L"",1});
  f.steps.push_back({StepKind::FileOp,L"%SystemRoot%|%SystemRoot%\\System32",L"delete",0,L"cmd.com|netstat.com|ping.com|regedt32.com|regedit.com|taskkill.com|tasklist.com|tracert.com",2});
  c.push_back(std::move(f));}
 c.push_back(servicesFix(3391,L"Restore default services",L"Sets Windows services back to their default start type.",false));
 c.push_back(servicesFix(3393,L"Restore network services",L"Sets the networking services back to their default start type.",true));
 c.push_back({2961,L"640 x 480",L"Display preset.",{},L"Display"});c.push_back({2962,L"800 x 600",L"Display preset.",{},L"Display"});c.push_back({2963,L"1024 x 768",L"Display preset.",{},L"Display"});c.push_back({2964,L"1280 x 1024",L"Display preset.",{},L"Display"});
 // FFS fixes: id = 9000 + the FFS number. FFS 4 is 3391. Combination rows are built from the other rows' steps.
 const std::wstring sys=L"%SystemRoot%\\System32";const wchar_t*ffs=L"FFS";
 auto stop=[](const wchar_t*s){return Step{StepKind::ServiceControl,s,L"stop"};};auto start=[](const wchar_t*s){return Step{StepKind::ServiceControl,s,L"start"};};
 auto join=[](unsigned id,const wchar_t*name,const wchar_t*summary,std::initializer_list<const Fix*> parts){Fix f{id,name,summary,{},L"FFS"};for(auto*p:parts){f.steps.insert(f.steps.end(),p->steps.begin(),p->steps.end());f.restartNeeded=f.restartNeeded||p->restartNeeded;}return f;};
 const Fix crypt{9001,L"Cryptographic Services/SSL Fix",L"Renames the catroot2 folder so Windows rebuilds it.",{stop(L"cryptsvc"),{StepKind::FileOp,sys+L"\\catroot2",L"rename",0,L"catroot2.old"},start(L"cryptsvc")},ffs};
 const Fix upd{9002,L"Windows Update Fix",L"Renames the SoftwareDistribution folder so Windows Update rebuilds it.",{stop(L"wuauserv"),stop(L"bits"),{StepKind::FileOp,L"%SystemRoot%\\SoftwareDistribution",L"rename",0,L"SoftwareDistribution.old"},start(L"bits"),start(L"wuauserv")},ffs};
 const Fix hosts{9008,L"Hosts File Reset",L"Backs up the hosts file, then writes the Windows default.",{{StepKind::FileOp,sys+L"\\drivers\\etc\\hosts",L"copy",3,sys+L"\\drivers\\etc\\hosts.waymark-backup"},{StepKind::FileOp,sys+L"\\drivers\\etc\\hosts",L"write",0,
  L"# Copyright (c) 1993-2009 Microsoft Corp.\r\n#\r\n# This is a sample HOSTS file used by Microsoft TCP/IP for Windows.\r\n#\r\n# localhost name resolution is handled within DNS itself.\r\n#\t127.0.0.1       localhost\r\n#\t::1             localhost\r\n"}},ffs};
 const Fix tcp{9014,L"Reset TCP/IP only",L"Restart Windows to finish.",{{StepKind::Command,L"\"%SystemRoot%\\System32\\ipconfig.exe\" /release"},{StepKind::Command,L"\"%SystemRoot%\\System32\\netsh.exe\" int ip reset"},{StepKind::Command,L"\"%SystemRoot%\\System32\\ipconfig.exe\" /renew"}},ffs,true};
 const Fix wsock{9015,L"Reset Winsock only",L"Restart Windows to finish.",{{StepKind::Command,L"\"%SystemRoot%\\System32\\netsh.exe\" winsock reset"}},ffs,true};
 c.push_back(crypt);c.push_back(upd);c.push_back(join(9003,L"Cryptographic Services/SSL/Windows Update Combination Fix",L"Runs the Cryptographic Services/SSL Fix, then the Windows Update Fix.",{&crypt,&upd}));
 c.push_back({9006,L"Invalid Upper/Lower Filter Driver Fix",L"Removes filter driver names that have no matching service (found when you open Review).",{},ffs});
 c.push_back(hosts);
 c.push_back({9012,L"Print Spooler Cleanup",L"Clears the print queue files while the Spooler is stopped.",{stop(L"Spooler"),{StepKind::FileOp,sys+L"\\spool\\PRINTERS",L"deleteContents"},start(L"Spooler")},ffs});
 c.push_back(tcp);c.push_back(wsock);
 c.push_back(join(9016,L"Reset network settings",L"Resets Winsock, the hosts file and TCP/IP together. Restart Windows to finish.",{&wsock,&hosts,&tcp}));
 // Replaces the bundled OFGB tool (0.9.2): the same per-user switches, set here with Review and Undo, on Windows 10 and 11.
 {const std::wstring cdm=L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager",adv=L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
  Fix ads{9019,L"Turn off ads and suggestions",L"Turns off suggestions in Start, Settings, File Explorer and the lock screen, tips, the welcome screens and the advertising ID for this user.",{},L"FFS"};
  for(auto v:{L"SubscribedContent-338388Enabled",L"SubscribedContent-338389Enabled",L"SubscribedContent-310093Enabled",L"SubscribedContent-338393Enabled",L"SubscribedContent-353694Enabled",L"SubscribedContent-353696Enabled",L"SystemPaneSuggestionsEnabled",L"SoftLandingEnabled",L"RotatingLockScreenOverlayEnabled"})ads.steps.push_back({StepKind::RegistrySet,cdm,v,0});
  ads.steps.push_back({StepKind::RegistrySet,adv,L"ShowSyncProviderNotifications",0});ads.steps.push_back({StepKind::RegistrySet,adv,L"Start_IrisRecommendations",0});
  ads.steps.push_back({StepKind::RegistrySet,L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\AdvertisingInfo",L"Enabled",0});
  ads.steps.push_back({StepKind::RegistrySet,L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Privacy",L"TailoredExperiencesWithDiagnosticDataEnabled",0});
  ads.steps.push_back({StepKind::RegistrySet,L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\UserProfileEngagement",L"ScoobeSystemSettingEnabled",0});
  c.push_back(std::move(ads));}
 c.push_back({9017,L"Windows Installer (MSI) Fix",L"Re-registers Windows Installer and sets it to Manual.",{stop(L"msiserver"),{StepKind::Command,L"\"%SystemRoot%\\System32\\msiexec.exe\" /unreg"},{StepKind::Command,L"\"%SystemRoot%\\System32\\msiexec.exe\" /regserver"},{StepKind::ServiceStartType,L"msiserver",L"",SERVICE_DEMAND_START}},ffs});
 return c;}
inline const std::vector<Fix>& catalog(){static const std::vector<Fix> c=buildCatalog();return c;}

// ---- 9006: dynamic filter-driver scan ----
// Reads the registry at call time. Each affected UpperFilters/LowerFilters value gets one RegistrySet that rewrites the list without the names that have
// no Services key (case ignored; autocheck is a built-in name and is kept), so the old value is journaled. A failed scan reports nothing rather than guessing.
inline std::vector<Step> filterSteps(){std::vector<Step> out;const std::wstring cls=L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Class",svcs=L"HKLM\\SYSTEM\\CurrentControlSet\\Services";
 auto lower=[](std::wstring s){for(auto&c:s)c=wchar_t(towlower(c));return s;};std::vector<std::wstring> classes,services;
 if(FIX_SYS_REG_SUBKEYS(cls,classes)||FIX_SYS_REG_SUBKEYS(svcs,services))return out;std::set<std::wstring> known;for(auto&s:services)known.insert(lower(s));
 for(auto&k:classes)for(auto name:{L"UpperFilters",L"LowerFilters"}){Val v;if(FIX_SYS_REG_GET(cls+L"\\"+k,name,v)||v.type!=REG_MULTI_SZ)continue;
  std::wstring kept;bool bad=false;for(auto&n:multiSzNames(v)){if(known.count(lower(n))||lower(n)==L"autocheck")kept+=(kept.empty()?L"":L"|")+n;else bad=true;}
  if(bad)out.push_back({StepKind::RegistrySet,cls+L"\\"+k,name,0,kept,0,REG_MULTI_SZ});}
 return out;}
// A copy of the row for an id (empty if unknown); 9006 comes back with its steps from a fresh scan.
inline std::optional<Fix> findFix(unsigned id){for(auto&f:catalog())if(f.id==id){Fix r=f;if(id==9006)r.steps=filterSteps();return r;}return std::nullopt;}
inline bool runnable(const Fix&f){return !f.steps.empty();}

// ---- helpers ----
// %SystemRoot%, %windir%, %USERPROFILE%, %APPDATA%, %ProgramData% and %DESKTOP% (the Desktop known folder, only inside the profile) come from the system anchors above, never from environment text. An anchor that is not trusted becomes
// an unset variable name, which stays literal and names no folder. The catalog uses no other variable.
inline std::wstring expand(const std::wstring&s){if(s.find(L'%')==std::wstring::npos)return s;
 const std::wstring none=L"\\\\?\\Waymark-untrusted-folder:";auto pick=[&](std::wstring v){return v.empty()?none:v;}; // not a drive or UNC path: safeDir refuses it and no API opens it
 const struct{const wchar_t*var;std::wstring value;}table[]={{L"%SystemRoot%",pick(windowsDir())},{L"%windir%",pick(windowsDir())},{L"%USERPROFILE%",pick(FIX_SYS_ANCHOR(profileDir))},{L"%APPDATA%",pick(FIX_SYS_ANCHOR(roamingDir))},{L"%ProgramData%",pick(FIX_SYS_ANCHOR(programDataDir))},{L"%DESKTOP%",pick(FIX_SYS_ANCHOR(desktopDir))}};
 std::wstring out; // one left-to-right pass: a replaced value is never scanned again, and no other variable is ever expanded from the environment
 for(size_t i=0;i<s.size();){if(s[i]==L'%'){const size_t j=s.find(L'%',i+1);bool hit=false;if(j!=std::wstring::npos)for(auto&row:table)if(wcslen(row.var)==j-i+1&&_wcsnicmp(s.c_str()+i,row.var,j-i+1)==0){out+=row.value;i=j+1;hit=true;break;}if(hit)continue;}out+=s[i++];}
 return out;}
inline std::vector<std::wstring> split(const std::wstring&s){std::vector<std::wstring> out;size_t at=0;for(;;){const auto cut=s.find(L'|',at);out.push_back(s.substr(at,cut==std::wstring::npos?cut:cut-at));if(cut==std::wstring::npos)return out;at=cut+1;}}
inline bool permanent(const Step&s){return s.kind==StepKind::Command||(s.kind==StepKind::FileOp&&(s.value==L"deleteContents"||s.value==L"delete"));}
// options: the chosen optional steps (default all); a step whose option is not chosen never runs, so it cannot make the fix permanent.
inline bool undoable(const Fix&f,unsigned options=~0u){for(auto&s:f.steps)if((s.option==0||(options&(1u<<(s.option-1)))!=0)&&permanent(s))return false;return true;}
inline std::wstring startName(DWORD d){switch(d){case 0:return L"Boot";case 1:return L"System";case 2:return L"Automatic";case 3:return L"Manual";case 4:return L"Disabled";}return std::to_wstring(d);}
inline Val stepVal(const Step&s){return s.regType==REG_MULTI_SZ?multiSzVal(s.extra.empty()?std::vector<std::wstring>{}:split(s.extra)):s.extra.empty()?dwordVal(s.data):szVal(s.extra);}
// The first leaf under dir (ends with '\') that is free: leaf, then leaf-2, leaf-3 ... Nothing is ever overwritten.
inline std::wstring freeName(const std::wstring&dir,const std::wstring&leaf){std::wstring n=leaf;for(int i=2;FIX_SYS_FILE_EXISTS(dir+n);++i)n=leaf+L"-"+std::to_wstring(i);return n;}
inline std::wstring renameTo(const Step&s){const auto t=nativePath(expand(s.target),isWow64());return t.substr(0,t.rfind(L'\\')+1)+freeName(t.substr(0,t.rfind(L'\\')+1),s.extra);} // native path the rename will use
// FileOp copy destination (expanded, not mapped); data bit 2 = take the first free name.
inline std::wstring copyTo(const Step&s){const auto e=expand(s.extra);if(!(s.data&2))return e;const auto dir=e.substr(0,e.rfind(L'\\')+1);return dir+freeName(nativePath(dir,isWow64()),e.substr(dir.size()));}
inline std::wstring describe(const Step&s){
 switch(s.kind){
 case StepKind::RegistrySet:return L"Set "+s.target+L"\\"+(s.value.empty()?L"(Default)":s.value)+L" = "+(s.regType==REG_MULTI_SZ?valText(stepVal(s)):s.extra.empty()?std::to_wstring(s.data):s.extra);
 case StepKind::RegistryDelete:return L"Delete "+s.target+(s.value.empty()?L"":L"\\"+s.value);
 case StepKind::ServiceStartType:{DWORD cur=0;const DWORD e=FIX_SYS_SVC_GET(s.target,cur);return L"Service "+s.target+L": start type "+(e?L"not installed":startName(cur))+L" -> "+startName(s.data);}
 case StepKind::ServiceControl:return (s.value==L"start"?L"Start service ":L"Stop service ")+s.target;
 case StepKind::Command:return L"Run: "+expand(s.target);
 case StepKind::FileAttributes:return L"Attributes of "+expand(s.target)+L": "+s.value; // paths are shown expanded, as they will run
 case StepKind::FileOp:
  if(s.value==L"rename"){const auto to=renameTo(s);return L"Rename "+expand(s.target)+L" to "+to.substr(to.rfind(L'\\')+1);}
  if(s.value==L"write")return L"Write file "+expand(s.target);
  if(s.value==L"copy"){if((s.data&1)&&!FIX_SYS_FILE_EXISTS(nativePath(expand(s.target),isWow64())))return L"Skip the copy of "+expand(s.target)+L" (the file is missing)";return L"Copy "+expand(s.target)+L" to "+copyTo(s);}
  if(s.value==L"deleteContents")return L"Delete everything inside "+expand(s.target);
  return L"Delete files "+s.extra+L" if present in "+expand(s.target);}
 return L"";}
// Compare the opened item's normalized DOS path, never the enumerated pathname used to open it.
inline bool attributeInside(std::wstring path,std::wstring root){auto plain=[](std::wstring p){if(p.compare(0,8,L"\\\\?\\UNC\\")==0)p=L"\\\\"+p.substr(8);else if(p.compare(0,4,L"\\\\?\\")==0)p.erase(0,4);while(p.size()>3&&p.back()==L'\\')p.pop_back();return p;};path=plain(path);root=plain(root);
 return !root.empty()&&path.size()>root.size()+1&&_wcsnicmp(path.c_str(),root.c_str(),root.size())==0&&path[root.size()]==L'\\';}
inline DWORD setAttributes(const std::wstring&path,DWORD attrs,const std::wstring&root){HANDLE h=FIX_SYS_ATTR_OPEN(path);if(h==INVALID_HANDLE_VALUE)return GetLastError();std::wstring final;DWORD e=FIX_SYS_ATTR_FINAL(h,final);
 if(!e&&!attributeInside(final,root))e=ERROR_REPARSE_POINT_ENCOUNTERED;
 if(!e)e=FIX_SYS_ATTR_WRITE(h,attrs);FIX_SYS_ATTR_CLOSE(h);return e;}
// ---- FileAttributes ---- (`err` receives a folder-read error from the walk, if any)
// Subfolders lose Hidden only: System plus desktop.ini marks a customised folder, so System stays.
inline DWORD clearBits(const Step&s,DWORD attrs){return (attrs&FILE_ATTRIBUTE_DIRECTORY)?s.data&FILE_ATTRIBUTE_HIDDEN:s.data;}
// A folder that is not a safe absolute path (an untrusted anchor, a ".." segment) or whose root is redirected is not walked: err = ERROR_INVALID_PARAMETER / ERROR_REPARSE_POINT_ENCOUNTERED and nothing is returned.
inline std::vector<Item> affected(const Step&s,DWORD*err=nullptr){std::vector<Item> all,hit;const auto root=nativePath(expand(s.target),isWow64());
 if(!safeDir(root)){if(err)*err=ERROR_INVALID_PARAMETER;return hit;}if(!FIX_SYS_ROOT_OK(root)){if(err)*err=ERROR_REPARSE_POINT_ENCOUNTERED;return hit;}
 const DWORD e=FIX_SYS_ATTR_LIST(root,all);if(err)*err=e;
 for(auto&i:all){const auto leaf=i.path.substr(i.path.rfind(L'\\')+1);
  if((i.attrs&FILE_ATTRIBUTE_REPARSE_POINT)||!(i.attrs&clearBits(s,i.attrs))||_wcsicmp(leaf.c_str(),L"desktop.ini")==0||_wcsicmp(leaf.c_str(),L"Thumbs.db")==0)continue;hit.push_back(i);}
 return hit;}
inline size_t affectedCount(const Step&s){return affected(s).size();}
// What a person sees before agreeing: the Windows account, then one block per fix with every step (a FileAttributes step also
// lists the files it would change, at most 200 names in the whole review), then whether Undo all can reverse it.
inline bool runs(const Step&s,unsigned options){return s.option==0||(options&(1u<<(s.option-1)))!=0;}
inline std::wstring review(const std::vector<const Fix*>&chosen,unsigned options=0){std::wstring out;size_t listed=0;constexpr size_t cap=200;
 if(!chosen.empty())out=L"Applies to Windows account: "+accountName()+L"\r\n\r\n";
 for(auto f:chosen){out+=std::wstring(f->name)+L"\r\n";const Step*stuck=nullptr;
  if(f->id==9006&&f->steps.empty()){out+=L"  All driver classes have valid upper and lower filters.\r\n\r\n";continue;}
  for(auto&s:f->steps){if(!runs(s,options))continue;out+=L"  "+describe(s);
   if(s.kind==StepKind::RegistrySet){Val v;out+=FIX_SYS_REG_GET(s.target,s.value,v)==0?L" (now: "+valText(v)+L")":L" (not set now)";}
   DWORD readErr=0;std::vector<Item> hit;if(s.kind==StepKind::FileAttributes){hit=affected(s,&readErr);out+=L" ("+std::to_wstring(hit.size())+(hit.size()==1?L" item)":L" items)");}
   if(permanent(s))out+=L" (cannot be undone)";
   out+=L"\r\n";if(!stuck&&permanent(s))stuck=&s;
   if(s.kind==StepKind::ServiceControl&&s.value==L"stop"){DWORD st=0;std::vector<std::wstring> deps;if(FIX_SYS_SVC_STATE(s.target,st)==0&&st==SERVICE_RUNNING&&FIX_SYS_SVC_DEPENDENTS(s.target,deps)==0&&!deps.empty()){std::wstring n;for(auto&d:deps)n+=(n.empty()?L"":L", ")+d;
    out+=L"    Warning: running services depend on "+s.target+L" ("+n+L"), so this step will fail until they are stopped.\r\n";}}
   if(s.kind==StepKind::FileAttributes){const size_t shown=(std::min)(hit.size(),cap-listed);for(size_t i=0;i<shown;++i)out+=L"    "+hit[i].path+L"\r\n";listed+=shown;
    if(hit.size()>shown)out+=L"    ... and "+std::to_wstring(hit.size()-shown)+L" more\r\n";if(readErr==ERROR_REPARSE_POINT_ENCOUNTERED)out+=L"    Skipped: this folder is a link or redirected, so it is not changed.\r\n";else if(readErr==ERROR_INVALID_PARAMETER)out+=L"    Skipped: this is not a safe folder path, so it is not changed.\r\n";else if(readErr)out+=L"    Some folders could not be read.\r\n";}}
  out+=stuck?L"  Can be undone: no - "+describe(*stuck)+(stuck->kind==StepKind::Command?L" rewrites Windows settings in place":L" deletes files permanently")+L"\r\n\r\n":L"  Can be undone: yes\r\n\r\n";}
 return out;}

// ---- Check this PC (read-only; nothing is changed) ----
// Problem: something this fix repairs is broken now, so the fix is suggested. Warning: worth a look, not suggested.
// Unknown: the fix is a reset with no state to read (TCP/IP, Winsock, catroot2, spooler queue), so it only runs if needed.
// Conservative on purpose: a service counts only when it is Disabled where Windows expects it to start; a different
// Automatic/Manual choice is often a technician's own and is not flagged.
enum class Health{Unknown,Healthy,Warning,Problem};
struct Check{Health health=Health::Unknown;std::wstring why;};
inline bool stringValue(DWORD t){return t==REG_SZ||t==REG_EXPAND_SZ;}
// File types whose opening this account overrides on its own (an Explorer UserChoice, or HKCU Classes naming another type). File Association Fix
// leaves these alone and says so: they are Windows-protected, may be the technician's or user's own choice, and Undo could not restore them.
inline std::vector<std::wstring> userOverrides(){std::vector<std::wstring> out;
 for(const wchar_t*e:{L"com",L"exe",L"bat",L"pif",L"scr",L"reg"}){const std::wstring ext=e;std::vector<std::wstring> names;Val v;
  const bool choice=FIX_SYS_REG_NAMES(L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\."+ext+L"\\UserChoice",names)==0;
  const bool classes=FIX_SYS_REG_GET(L"HKCU\\Software\\Classes\\."+ext,L"",v)==0&&!(stringValue(v.type)&&_wcsicmp(valText(v).c_str(),(ext+L"file").c_str())==0);
  if(choice||classes)out.push_back(L"."+ext);}
 return out;}
inline std::wstring overrideText(const std::vector<std::wstring>&exts){std::wstring list;for(auto&e:exts)list+=(list.empty()?L"":L", ")+e;
 return L"This Windows account has its own setting for how "+list+L" files open, which overrides the repair. Change it in Settings > Apps > Default apps if it is wrong.";}
inline Check checkFix(const Fix&f){Check c;
 if(f.id==9019)return c;
 if(f.id==9006){const auto bad=filterSteps();c.health=bad.empty()?Health::Healthy:Health::Problem;if(!bad.empty())c.why=std::to_wstring(bad.size())+(bad.size()==1?L" driver class lists":L" driver classes list")+L" a filter driver that is not installed.";return c;}
 if(f.id==9008){std::string text;if(FIX_SYS_FILE_READ(nativePath(expand(L"%SystemRoot%\\System32\\drivers\\etc\\hosts"),isWow64()),text,1u<<20)){return c;}
  size_t custom=0,at=0;while(at<=text.size()){size_t end=text.find('\n',at);if(end==std::string::npos)end=text.size();std::string line=text.substr(at,end-at);at=end+1;
   const size_t b=line.find_first_not_of(" \t\r");if(b==std::string::npos||line[b]=='#')continue;line=line.substr(b);if(line.find("localhost")!=std::string::npos&&(line.rfind("127.0.0.1",0)==0||line.rfind("::1",0)==0))continue;++custom;}
  c.health=custom?Health::Warning:Health::Healthy;if(custom)c.why=L"The hosts file has "+std::to_wstring(custom)+(custom==1?L" custom entry":L" custom entries")+L"; ad blockers add these, and so does malware.";return c;}
 bool judged=false;
 for(auto&s:f.steps){
  if(s.kind==StepKind::ServiceStartType){DWORD cur=0;if(FIX_SYS_SVC_GET(s.target,cur))continue;judged=true;if(cur==SERVICE_DISABLED&&s.data!=SERVICE_DISABLED){c.health=Health::Problem;c.why=s.target+L" is disabled; Windows expects it to start "+(s.data==SERVICE_AUTO_START?L"automatically.":L"when needed.");return c;}}
  else if(s.kind==StepKind::RegistrySet&&s.regType!=REG_MULTI_SZ){Val v;if(FIX_SYS_REG_GET(s.target,s.value,v))continue;judged=true;const Val want=stepVal(s); // a value missing on this Windows build is not judged
   const bool same=(v.bytes==want.bytes||(stringValue(v.type)&&stringValue(want.type)&&_wcsicmp(valText(v).c_str(),valText(want).c_str())==0));
   if(!same){c.health=Health::Problem;c.why=s.target+(s.value.empty()?L"":L"\\"+s.value)+L" is "+L"\""+valText(v)+L"\", not the Windows default.";return c;}}}
 if(f.id==3289){const auto own=userOverrides();if(!own.empty()){c.health=Health::Warning;c.why=overrideText(own);return c;}}
 if(judged)c.health=Health::Healthy;return c;}

// ---- runner ----
inline bool notFound(DWORD e){return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND;}
inline journal::Entry entry(const std::wstring&what,int kind,std::function<size_t()> revert=nullptr){journal::Entry e;e.what=what;e.note=L"WayFix";e.kind=kind;e.revert=std::move(revert);return e;}
inline size_t putValue(const std::wstring&key,const std::wstring&name,bool had,const Val&old){const DWORD e=had?FIX_SYS_REG_SET(key,name,old):FIX_SYS_REG_DEL_VALUE(key,name);return e&&!notFound(e)?1:0;}
// Runs one step. Reversible steps journal the previous state only after the change landed; a failed step leaves no entry.
// A key under Classes is a file association: Explorer is told after it changes and after its Undo.
inline bool association(const std::wstring&key){return key.find(L"\\Classes\\")!=std::wstring::npos;}
// Remember the last journaled installation so Undo can hand its restored file identity to the earlier change.
inline std::mutex& fileHistoryMutex(){static std::mutex mutex;return mutex;}
inline std::map<std::wstring,std::weak_ptr<FileChange>>& fileHistory(){
 static std::map<std::wstring,std::weak_ptr<FileChange>> history;
 return history;
}
inline DWORD runStep(const Step&s,std::vector<journal::Entry>&session,std::vector<std::wstring>&notes,std::wstring*detail=nullptr){const std::wstring what=describe(s);const std::wstring t=nativePath(expand(s.target),isWow64());
 switch(s.kind){
 case StepKind::RegistrySet:{const Val nv=stepVal(s);Val old;const DWORD g=FIX_SYS_REG_GET(s.target,s.value,old);if(g&&!notFound(g))return g;const bool had=g==0;
  if(had&&old.type==nv.type&&old.bytes==nv.bytes)return 0; // already as wanted
  const DWORD e=FIX_SYS_REG_SET(s.target,s.value,nv);if(e)return e;const auto key=s.target,name=s.value;const bool assoc=association(key);if(assoc)FIX_SYS_ASSOC_CHANGED();
  session.push_back(entry(what,journal::Registry,[=]{
   Val live;
   if(FIX_SYS_REG_GET(key,name,live)||live.type!=nv.type||live.bytes!=nv.bytes)return size_t(1);
   const size_t failed=putValue(key,name,had,old);
   if(!failed&&assoc)FIX_SYS_ASSOC_CHANGED();
   return failed;
  }));return 0;}
 case StepKind::RegistryDelete:{const auto key=s.target;auto saved=std::make_shared<std::vector<std::pair<std::wstring,Val>>>();
  std::vector<std::wstring> names;DWORD e=FIX_SYS_REG_NAMES(key,names);if(e)return notFound(e)?0:e;
  if(!s.value.empty()){names.assign(1,s.value);}
  for(auto&n:names){Val v;e=FIX_SYS_REG_GET(key,n,v);if(e)return notFound(e)&&!s.value.empty()?0:e;saved->push_back({n,v});}
  e=s.value.empty()?FIX_SYS_REG_DEL_KEY(key):FIX_SYS_REG_DEL_VALUE(key,s.value);if(e)return notFound(e)?0:e;
  session.push_back(entry(what,journal::Registry,[=]{size_t failed=0;for(auto&p:*saved)failed+=putValue(key,p.first,true,p.second);return failed;}));return 0;}
 case StepKind::ServiceStartType:{DWORD cur=0;DWORD e=FIX_SYS_SVC_GET(s.target,cur);if(e==ERROR_SERVICE_DOES_NOT_EXIST)return 0; // missing service: skipped
  if(e)return e;if(cur==s.data)return 0;e=FIX_SYS_SVC_SET(s.target,s.data);if(e==ERROR_ACCESS_DENIED){notes.push_back(L"skipped (protected): "+s.target);return 0;}if(e)return e;const auto name=s.target;session.push_back(entry(what,journal::Registry,[=]{return FIX_SYS_SVC_SET(name,cur)?size_t(1):size_t(0);}));return 0;}
 case StepKind::ServiceControl:{const bool start=s.value==L"start";if(!start&&s.value!=L"stop")return ERROR_INVALID_PARAMETER;DWORD cur=0;DWORD e=FIX_SYS_SVC_STATE(s.target,cur);
  if(e==ERROR_SERVICE_DOES_NOT_EXIST){notes.push_back(L"skipped (missing): "+s.target);return 0;}if(e)return e;if(cur==DWORD(start?SERVICE_RUNNING:SERVICE_STOPPED))return 0; // already there: nothing changed, nothing recorded
  e=FIX_SYS_SVC_CONTROL(s.target,start,30000);if(e)return e;const auto name=s.target;
  session.push_back(entry(what,journal::Registry,[=]{return FIX_SYS_SVC_CONTROL(name,!start,30000)?size_t(1):size_t(0);}));return 0;}
 case StepKind::Command:{const RunResult r=FIX_SYS_RUN(nativePath(expand(s.target),isWow64())); // may have changed things even when it failed
  if(!r.started)return detail?(*detail=L"could not start, Windows error "+std::to_wstring(r.code),r.code):r.code;
  session.push_back(entry(what,journal::Permanent));
  if(r.code&&detail){std::wstring out=r.output;while(!out.empty()&&iswspace(out.back()))out.pop_back();const auto cut=out.find_last_of(L"\r\n");if(cut!=std::wstring::npos)out.erase(0,cut+1);
   *detail=L"exit code "+std::to_wstring(r.code)+(out.empty()?L"":L": "+out);}
  return r.code;}
 case StepKind::FileAttributes:{auto saved=std::make_shared<std::vector<Item>>();
  {DWORD ae=0;const auto items=affected(s,&ae);if(ae==ERROR_REPARSE_POINT_ENCOUNTERED||ae==ERROR_INVALID_PARAMETER){notes.push_back(L"skipped ("+std::wstring(ae==ERROR_INVALID_PARAMETER?L"unsafe path":L"folder is redirected")+L"): "+expand(s.target));return 0;} // checked again at run time
  for(auto&i:items){DWORD na=i.attrs&~clearBits(s,i.attrs);if(!na)na=FILE_ATTRIBUTE_NORMAL;const DWORD e=setAttributes(i.path,na,t);if(e)return e;
   if(saved->empty())session.push_back(entry(what,journal::Files,[=]{size_t failed=0;for(size_t j=saved->size();j-->0;)failed+=setAttributes((*saved)[j].path,(*saved)[j].attrs,t)?1:0;return failed;}));saved->push_back(i);}}
  return 0;}
 case StepKind::FileOp:{
  if(s.value==L"rename"){if(!FIX_SYS_FILE_EXISTS(t))return 0;const auto to=renameTo(s);
   const DWORD e=FIX_SYS_FILE_MOVE(t,to);if(e)return e;
   // Windows usually rebuilds the folder (SoftwareDistribution, catroot2) once its service restarts: undo moves the rebuilt one aside, then puts the original back.
   session.push_back(entry(what,journal::Files,[=]{if(!FIX_SYS_FILE_EXISTS(t))return FIX_SYS_FILE_MOVE(to,t)?size_t(1):size_t(0);const auto dir=t.substr(0,t.rfind(L'\\')+1);const auto aside=dir+freeName(dir,t.substr(dir.size())+L".rebuilt");
    if(FIX_SYS_FILE_MOVE(t,aside))return size_t(1);if(FIX_SYS_FILE_MOVE(to,t)){FIX_SYS_FILE_MOVE(aside,t);return size_t(1);}return size_t(0);}));return 0;}
  if(s.value==L"write"||s.value==L"copy"){
   auto destination=t;std::string bytes;
   if(s.value==L"copy"){
    destination=nativePath(copyTo(s),isWow64());
    const auto error=FIX_SYS_FILE_READ(t,bytes,maxBackup);
    if(error){
     if(!(s.data&1)||!notFound(error))return error;
     notes.push_back(L"skipped (missing): "+t.substr(t.rfind(L'\\')+1));return 0;
    }
   }else{
    const int count=WideCharToMultiByte(CP_UTF8,0,s.extra.data(),int(s.extra.size()),nullptr,0,nullptr,nullptr);
    if(!count&&!s.extra.empty())return GetLastError();
    bytes.resize(size_t(count));
    if(count&&!WideCharToMultiByte(CP_UTF8,0,s.extra.data(),int(s.extra.size()),bytes.data(),count,nullptr,nullptr))return GetLastError();
   }
   auto change=std::make_shared<FileChange>();
   std::lock_guard<std::mutex> guard(fileHistoryMutex());
   auto& latest=fileHistory()[destination];
   const DWORD error=FIX_SYS_NS::installFile(destination,bytes,*change,s.value==L"copy"&&(s.data&2));
   if(error)return error;
   if(auto prior=latest.lock();prior&&change->existed&&sys::sameFile(prior->version,change->beforeVersion)&&
      prior->installed==change->before)change->earlier=prior;
   latest=change;
   session.push_back(entry(what,journal::Files,[destination,change]{
    std::lock_guard<std::mutex> guard(fileHistoryMutex());
    BY_HANDLE_FILE_INFORMATION restored{};
    if(FIX_SYS_NS::undoFile(destination,*change,&restored))return size_t(1);
    auto earlier=change->earlier.lock();
    if(earlier)earlier->version=restored;
    auto& latest=fileHistory()[destination];
    if(latest.lock()==change)latest=earlier;
    return size_t(0);
   }));
   return 0;
  }
  if(s.value==L"deleteContents"){if(!safeDir(t))return ERROR_INVALID_PARAMETER;const DWORD e=FIX_SYS_FILE_CLEAR(t);session.push_back(entry(what,journal::Permanent));return e;}
  if(s.value==L"delete"){DWORD result=0;bool any=false;std::vector<std::wstring> dirs;const auto names=split(s.extra);
   for(auto&dir:split(s.target)){dirs.push_back(nativePath(expand(dir),isWow64()));if(!safeDir(dirs.back()))return ERROR_INVALID_PARAMETER;} // every folder and name is checked before anything is deleted
   for(auto&name:names)if(name.empty()||name.find_first_of(L"\\/*?")!=std::wstring::npos)return ERROR_INVALID_PARAMETER;
   for(auto&d:dirs)for(auto&name:names){const auto p=d+L"\\"+name;if(!FIX_SYS_FILE_EXISTS(p))continue;any=true;const DWORD e=FIX_SYS_FILE_DELETE(p);if(e&&!result)result=e;}
   if(any)session.push_back(entry(what,journal::Permanent));return result;}
  return ERROR_INVALID_PARAMETER;}}
 return ERROR_INVALID_PARAMETER;}
// Runs the steps in order and stops at the first failure; steps that already ran stay in `session` for Undo all.
// After a failure only the steps that bring the PC back are still run (service starts, ipconfig /renew), so a
// failed middle step does not leave Windows Update stopped or the network address released.
inline bool restoresAfterFailure(const Step&s){return (s.kind==StepKind::ServiceControl&&s.value==L"start")||(s.kind==StepKind::Command&&s.target.find(L"/renew")!=std::wstring::npos);}
inline Outcome run(const Fix&f,std::vector<journal::Entry>&session,unsigned chosenOptions=0){Outcome o{f.id,true,0,0,L"",{}};
 // Only what this run took down is brought back: a service it stopped, an address it released. A service that was
 // already stopped before the fix (or disabled on purpose) is not started by a failure.
 std::vector<std::wstring> stopped;bool released=false;
 const auto tookDown=[&](const Step&s){return s.kind==StepKind::ServiceControl?std::any_of(stopped.begin(),stopped.end(),[&](const std::wstring&n){return _wcsicmp(n.c_str(),s.target.c_str())==0;}):released;};
 for(auto&s:f.steps){if(!runs(s,chosenOptions))continue;if(!o.ok){if(!restoresAfterFailure(s)||!tookDown(s))continue;std::vector<std::wstring> ignored;const DWORD e=runStep(s,session,ignored);o.notes.push_back(std::wstring(e?L"after the failure, could not run: ":L"after the failure, still ran: ")+describe(s));continue;}
  const DWORD e=runStep(s,session,o.notes,&o.detail);if(e){o.ok=false;o.error=e;o.failedStep=describe(s);continue;}++o.stepsRun;o.detail.clear();
  if(s.kind==StepKind::ServiceControl&&s.value==L"stop")stopped.push_back(s.target);else if(s.kind==StepKind::Command&&s.target.find(L"/release")!=std::wstring::npos)released=true;}
 if(f.id==3289){const auto own=userOverrides();if(!own.empty())o.notes.push_back(overrideText(own));}
 logLine({bench_log::now(),L"WayFix",f.name,L"",L"",L"",o.ok?std::wstring(L"done"):L"failed: "+o.failedStep});return o;}

// ---- display presets (2961-2964) with automatic revert ----
namespace display {
struct Mode{DWORD width,height;};
inline Mode preset(unsigned id){switch(id){case 2961:return {640,480};case 2962:return {800,600};case 2963:return {1024,768};case 2964:return {1280,1024};}return {0,0};}
inline bool supported(Mode m,const std::vector<DEVMODEW>&modes){for(auto&d:modes)if(d.dmPelsWidth==m.width&&d.dmPelsHeight==m.height)return true;return false;}
inline std::vector<DEVMODEW> listModes(const std::wstring&device){std::vector<DEVMODEW> v;DEVMODEW d{};for(DWORD i=0;FIX_SYS_DISPLAY_ENUM(device,i,d);++i)v.push_back(d);return v;}
// Bits and frequency come from the current mode when the new size offers them, otherwise the highest the size offers.
inline bool pick(Mode m,const std::vector<DEVMODEW>&modes,const DEVMODEW&cur,DEVMODEW&out){bool found=false,same=false;
 for(auto&d:modes){if(d.dmPelsWidth!=m.width||d.dmPelsHeight!=m.height)continue;
  const bool match=d.dmBitsPerPel==cur.dmBitsPerPel&&d.dmDisplayFrequency==cur.dmDisplayFrequency;
  const bool higher=d.dmBitsPerPel>out.dmBitsPerPel||(d.dmBitsPerPel==out.dmBitsPerPel&&d.dmDisplayFrequency>out.dmDisplayFrequency);
  if(!found||match||(!same&&higher)){out=d;found=true;same=match;}
  if(same)break;}
 return found;}
// Changes this session only (flags 0), so a crash or power loss returns to the old mode; commit() saves it. `previous` is the mode to put back.
inline bool apply(const std::wstring&device,Mode m,DEVMODEW&previous){DEVMODEW cur{};if(!FIX_SYS_DISPLAY_ENUM(device,ENUM_CURRENT_SETTINGS,cur))return false;previous=cur;
 const auto modes=listModes(device);DEVMODEW next{};if(!supported(m,modes)||!pick(m,modes,cur,next))return false;
 next.dmFields|=DM_PELSWIDTH|DM_PELSHEIGHT|DM_BITSPERPEL|DM_DISPLAYFREQUENCY;return FIX_SYS_DISPLAY_CHANGE(device,next,0)==DISP_CHANGE_SUCCESSFUL;}
inline bool restore(const std::wstring&device,const DEVMODEW&previous){DEVMODEW d=previous;return FIX_SYS_DISPLAY_CHANGE(device,d,0)==DISP_CHANGE_SUCCESSFUL;}
class Revert{public:
 static constexpr ULONGLONG timeoutMs=15000; // assumed: the original's length was not recorded
 void start(const std::wstring&device,const DEVMODEW&previous,ULONGLONG now){device_=device;previous_=previous;start_=now;active_=true;}
 bool due(ULONGLONG now) const{return active_&&now-start_>=timeoutMs;}
 void keep(){active_=false;}
 bool active() const{return active_;}
 ULONGLONG started() const{return start_;}
 const DEVMODEW& previous() const{return previous_;}
 const std::wstring& device() const{return device_;}
private:std::wstring device_;DEVMODEW previous_{};ULONGLONG start_=0;bool active_=false;};
// Refuses a size the display does not list (nothing is changed), and while another countdown is running (its previous mode must stay the original).
inline bool request(const std::wstring&device,Mode m,Revert&r,ULONGLONG now){if(r.active())return false;DEVMODEW previous{};if(!apply(device,m,previous))return false;r.start(device,previous,now);return true;}
// Keep: saves the current mode (CDS_UPDATEREGISTRY) and ends the countdown. If saving fails the countdown keeps running.
inline bool commit(Revert&r){if(!r.active())return false;DEVMODEW cur{};if(!FIX_SYS_DISPLAY_ENUM(r.device(),ENUM_CURRENT_SETTINGS,cur))return false;
 if(FIX_SYS_DISPLAY_CHANGE(r.device(),cur,CDS_UPDATEREGISTRY)!=DISP_CHANGE_SUCCESSFUL)return false;r.keep();return true;}
}
}
