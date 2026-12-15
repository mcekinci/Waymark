#pragma once
// Window-free core of WayFix: the repair catalog (built only from the approved checklist), the plain-text review,
// the runner and the undo journal. Every registry, service, process, file and attribute call goes through FIX_SYS_*; with
// WINDOWS_FIXES_INERT they land in fixes::fake (in memory), so tests never touch the real system. Display presets
// (fixes::display, 2961-2964) are not catalog steps: they go through display::request, with an automatic revert.
#include <windows.h>
#include "crash_dump_readiness.hpp"
#include <shlobj.h>
#include <userenv.h>
#include <lm.h>
#include <wtsapi32.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <algorithm>
#include <atomic>
#include <cwchar>
#include <cwctype>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "bench_log.hpp"
#include "job_findings.hpp"
#include "path_rules.hpp"
#include "recovery_journal.hpp"
#include "system_file_repair.hpp"
#include "wayfix_undo.hpp"
#pragma comment(lib,"shell32.lib")
#include <sddl.h>
#pragma comment(lib,"userenv.lib") // GetUserProfileDirectoryW
#pragma comment(lib,"netapi32.lib") // NetGetJoinInformation
#pragma comment(lib,"wtsapi32.lib") // the account signed in at the console
#pragma comment(lib,"setupapi.lib") // Ghost Device Cleanup: devices Windows remembers
#pragma comment(lib,"cfgmgr32.lib")
#pragma comment(lib,"ole32.lib")   // CoTaskMemFree
#pragma comment(lib,"uuid.lib")    // FOLDERID_ProgramData
namespace fixes {
constexpr size_t maxBackup=16u<<20;
constexpr unsigned kSystemFileRepair=9020,kSafeModeFix=9022,kCheckDiskFix=9023,kHijackFix=9026,kFilterFix=9006,kProfileFix=wayfix_undo::profileFixId,kGroupPolicyFix=9041,kGhostFix=9042,kCrashDumpFix=crash_dump::fixId;
// System File Repair, set by the window before Apply: which Windows (the running one unless Waymark PE picked another),
// whether DISM takes its files from Windows media, progress (phase 0 DISM, 1 SFC; permille) and the window's Stop.
namespace repair{inline sfr::Target target;inline bool useMedia=false;inline std::function<void(int,int)> progress;inline std::function<bool()> stop;}
using FileChange=wayfix_undo::FileChange; // also the Undo record of a file change
enum class StepKind{RegistrySet,RegistryDelete,ServiceStartType,Command,FileAttributes,FileOp,ServiceControl,SystemFileRepair,SaveCopy,ProfileGuard,StoreRegister};
// SaveCopy: before a change that cannot be undone, runs target with %SAVED% = value (a file name) in the Undo run's folder; extra says how to put it back. A failed save stops the fix.
// Command: value "nothing to undo" marks a command that leaves nothing to put back (a cache flush); extra, when set, says why a command cannot be undone.
// SystemFileRepair: DISM RestoreHealth, then SFC, on fixes::repair::target (see systemFileRepair). Cannot be undone.
// ServiceControl: target = service name, value = stop | start. Waits up to 30 s (ruling R5) for the wanted state; a service already there is left alone.
// FileOp copy: target = source file, extra = destination file (an existing destination is backed up first). data bit 1 = a missing source is skipped with a note; bit 2 = the destination takes the first free name (name, name-2, ...).
// FileOp rename takes the first free new name: extra, extra-2, extra-3 ... (never overwrites; the journal records the name used).
// target: key path, service name, command line, or path. value: registry value name (empty = (Default); for RegistryDelete
// empty = the whole key), attribute text, or the FileOp verb: rename | write | deleteContents | delete.
// data: DWORD value, start type, or the attribute bits FileAttributes clears. extra: REG_SZ text for RegistrySet (empty = use
// data), the new leaf name for rename, the content for write, the '|'-separated file names for delete (target then lists '|'-separated folders).
// FileAttributes always clears `data` bits on the files under target (recursive, skipping reparse points, desktop.ini and Thumbs.db); subfolders lose only Hidden.
struct Step{StepKind kind;std::wstring target,value;DWORD data=0;std::wstring extra;unsigned char option=0;DWORD regType=0;std::optional<std::string> multiBytes,expectedMultiBytes;std::optional<crash_dump::Snapshot> dumpBefore;}; // option: 0 always runs; n>0 runs only when option n is chosen (bit n-1 of the chosen mask)
// regType: REG_MULTI_SZ makes a RegistrySet write the '|'-separated names in extra as a multi-string (empty extra = an empty list); 0 = REG_SZ / DWORD as above.
// group: Repairs, Display or FFS. restartNeeded: the change finishes only after Windows restarts. A Fix with no steps cannot run (see runnable).
// policy: it removes policies; on a domain PC an administrator may have set them, so Check this PC only warns (never "Problem",
// so Fix recommended leaves it) and Apply says Group Policy can put them back. hideInPe: not listed in Waymark PE, where it
// would change the PE itself (offline hives are not used yet).
struct Fix{unsigned id;const wchar_t*name;const wchar_t*summary;std::vector<Step> steps;const wchar_t*group=L"Repairs";bool restartNeeded=false;bool policy=false;bool hideInPe=false;std::wstring scanNotice;};
struct Outcome{unsigned id;bool ok;size_t stepsRun;DWORD error;std::wstring failedStep;std::vector<std::wstring> notes;std::wstring detail;bool incomplete=false;}; // notes: steps skipped on purpose, e.g. "skipped (protected): BFE"; detail: why a command step failed (exit code and its last output)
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
struct Ghost{std::wstring id,name,cls;}; // a device Windows remembers that is not connected: instance ID, name, class
struct Item{std::wstring path;DWORD attrs;};
inline Val dwordVal(DWORD d){Val v;v.type=REG_DWORD;v.bytes.assign(reinterpret_cast<const char*>(&d),sizeof(d));return v;}
inline Val szVal(const std::wstring&s){Val v;v.type=REG_SZ;v.bytes.assign(reinterpret_cast<const char*>(s.c_str()),(s.size()+1)*sizeof(wchar_t));return v;}
inline Val multiSzVal(const std::vector<std::wstring>&names){std::wstring w;for(auto&n:names)w+=n+L'\0';w+=L'\0';if(names.empty())w+=L'\0';Val v;v.type=REG_MULTI_SZ;v.bytes.assign(reinterpret_cast<const char*>(w.data()),w.size()*sizeof(wchar_t));return v;}
inline std::vector<std::wstring> multiSzNames(const Val&v){std::vector<std::wstring> out;if(v.type!=REG_MULTI_SZ)return out;std::wstring w(reinterpret_cast<const wchar_t*>(v.bytes.data()),v.bytes.size()/sizeof(wchar_t));
 for(size_t at=0;at<w.size()&&w[at];){const auto end=w.find(L'\0',at);out.push_back(w.substr(at,end==std::wstring::npos?end:end-at));if(end==std::wstring::npos)break;at=end+1;}return out;}
inline bool validMultiSz(const Val& v){
 if(v.type!=REG_MULTI_SZ||v.bytes.size()<2*sizeof(wchar_t)||v.bytes.size()%sizeof(wchar_t))return false;
 return multiSzVal(multiSzNames(v)).bytes==v.bytes;
}
inline std::wstring valText(const Val&v,bool paging=false){if(v.type==REG_MULTI_SZ){std::wstring t;for(auto&n:multiSzNames(v))t+=(t.empty()?L"":L", ")+(paging?crash_dump::pagingText(n):n);return t.empty()?L"(empty list)":t;}
 if(v.type==REG_DWORD&&v.bytes.size()==4){DWORD d=0;memcpy(&d,v.bytes.data(),4);return std::to_wstring(d);}
 if((v.type==REG_SZ||v.type==REG_EXPAND_SZ)&&v.bytes.size()>=sizeof(wchar_t))return std::wstring(reinterpret_cast<const wchar_t*>(v.bytes.data()),v.bytes.size()/sizeof(wchar_t)-1);return L"(other data)";}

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
// Waymark PE: an installed Windows' SYSTEM and SOFTWARE hives, loaded under HKLM while WayFix runs (backup and restore privileges).
inline void privilege(const wchar_t*name){HANDLE t=nullptr;if(!OpenProcessToken(GetCurrentProcess(),TOKEN_ADJUST_PRIVILEGES|TOKEN_QUERY,&t))return;TOKEN_PRIVILEGES p{};p.PrivilegeCount=1;p.Privileges[0].Attributes=SE_PRIVILEGE_ENABLED;
 if(LookupPrivilegeValueW(nullptr,name,&p.Privileges[0].Luid))AdjustTokenPrivileges(t,FALSE,&p,0,nullptr,nullptr);CloseHandle(t);}
inline std::wstring hiveIdentity(const std::wstring& file){
 offline_windows::FileHandle handle{CreateFileW(file.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
  nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 BY_HANDLE_FILE_INFORMATION info{};
 if(!offline_windows::fileVersion(handle.handle,info)||(!info.nFileIndexHigh&&!info.nFileIndexLow))return {};
 wchar_t path[MAX_PATH]{};
 const DWORD length=GetFinalPathNameByHandleW(handle.handle,path,MAX_PATH,VOLUME_NAME_GUID|FILE_NAME_OPENED);
 if(!length||length>=MAX_PATH)return {};
 const wchar_t* end=wcschr(path,L'}');
 if(!end)return {};
 return std::wstring(path,size_t(end-path+1))+L":"+std::to_wstring(info.dwVolumeSerialNumber)+L":"+std::to_wstring(info.nFileIndexHigh)+L":"+std::to_wstring(info.nFileIndexLow);
}
inline DWORD loadHive(const std::wstring&name,const std::wstring&file){privilege(L"SeBackupPrivilege");privilege(L"SeRestorePrivilege");
 return DWORD(RegLoadKeyW(HKEY_LOCAL_MACHINE,name.c_str(),file.c_str()));}
inline DWORD unloadHive(const std::wstring&name){return DWORD(RegUnLoadKeyW(HKEY_LOCAL_MACHINE,name.c_str()));}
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
inline DWORD svcControl(const std::wstring&name,bool start,DWORD timeoutMs,DWORD* previous=nullptr,DWORD expected=0){
 Handle m,s;DWORD e=svcOpen(name,SERVICE_QUERY_STATUS|SERVICE_START|SERVICE_STOP,m,s);if(e)return e;
 DWORD current=0;
 return driveService(start,timeoutMs,[&](DWORD&state){
  const auto error=svcQuery(s.h,state);current=state;
  return !error&&expected&&state!=expected?DWORD(ERROR_REVISION_MISMATCH):error;
 },[&]()->DWORD{
  if(current!=SERVICE_STOPPED&&current!=SERVICE_RUNNING)return ERROR_SERVICE_CANNOT_ACCEPT_CTRL;
  SERVICE_STATUS status{};
  const BOOL sent=start?StartServiceW(s.h,0,nullptr):ControlService(s.h,SERVICE_CONTROL_STOP,&status);
  if(sent){if(previous)*previous=current;expected=0;return 0;}
  const auto error=GetLastError();
  if(!expected&&error==DWORD(start?ERROR_SERVICE_ALREADY_RUNNING:ERROR_SERVICE_NOT_ACTIVE))return 0;
  return error;
 },GetTickCount64,[]{Sleep(250);});
}
// Names of the running services that depend on `name` (stopping it would fail with ERROR_DEPENDENT_SERVICES_RUNNING). A failed query reports none.
inline DWORD svcDependents(const std::wstring&name,std::vector<std::wstring>&out){Handle m,s;DWORD e=svcOpen(name,SERVICE_ENUMERATE_DEPENDENTS,m,s);if(e)return e;DWORD bytes=0,count=0;
 if(EnumDependentServicesW(s.h,SERVICE_ACTIVE,nullptr,0,&bytes,&count)||GetLastError()!=ERROR_MORE_DATA)return 0;std::vector<char> b(bytes);
 if(!EnumDependentServicesW(s.h,SERVICE_ACTIVE,reinterpret_cast<ENUM_SERVICE_STATUSW*>(b.data()),bytes,&bytes,&count))return GetLastError();
 for(DWORD i=0;i<count;++i)out.push_back(reinterpret_cast<ENUM_SERVICE_STATUSW*>(b.data())[i].lpServiceName);return 0;}
inline std::wstring windowsDir(){wchar_t b[MAX_PATH]{};const UINT n=GetSystemWindowsDirectoryW(b,MAX_PATH);return n&&n<MAX_PATH?std::wstring(b):std::wstring(L"C:\\Windows");}
// Same anchors as WayClean: the profile from the process token, AppData\Roaming under it, ProgramData from the known folder only when it sits directly under the Windows drive root.
inline std::wstring profileDir(){std::wstring out;HANDLE tok=nullptr;if(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&tok)){wchar_t b[MAX_PATH*2];DWORD n=DWORD(sizeof(b)/sizeof(b[0]));if(GetUserProfileDirectoryW(tok,b,&n))out=b;CloseHandle(tok);}return out;}
// Only the process account can be verified by GetProfileType.
inline std::wstring temporaryProfileSid(){
 DWORD type=0;
 if(!GetProfileType(&type)||!(type&PT_TEMPORARY))return {};
 HANDLE token=nullptr;
 if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return {};
 DWORD bytes=0;
 GetTokenInformation(token,TokenUser,nullptr,0,&bytes);
 std::vector<BYTE> buffer(bytes);
 const bool read=bytes&&GetTokenInformation(token,TokenUser,buffer.data(),bytes,&bytes);
 CloseHandle(token);
 PWSTR sid=nullptr;
 if(!read||!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid,&sid))return {};
 std::wstring result(sid);LocalFree(sid);return result;
}
inline std::wstring roamingDir(){const auto p=profileDir();return p.empty()?p:p+L"\\AppData\\Roaming";}
inline std::wstring programDataDir(){std::wstring out;PWSTR pd=nullptr;if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData,0,nullptr,&pd))&&pd)out=pd;CoTaskMemFree(pd);
 const auto win=windowsDir();const auto cut=out.rfind(L'\\');return cut==2&&out.size()>3&&!win.empty()&&towlower(out[0])==towlower(win[0])?out:std::wstring();}
// The Desktop known folder (it may be redirected, for example into OneDrive), trusted only as a folder inside this account's profile.
inline std::wstring insideProfile(const std::wstring&path,const std::wstring&profile){return !profile.empty()&&path.size()>profile.size()+1&&_wcsnicmp(path.c_str(),profile.c_str(),profile.size())==0&&path[profile.size()]==L'\\'?path:std::wstring();}
inline std::wstring desktopDir(){std::wstring out;PWSTR d=nullptr;if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop,0,nullptr,&d))&&d)out=d;CoTaskMemFree(d);return insideProfile(out,profileDir());}
// Runs a command with its output captured through a pipe that is read until the command closes it, so a chatty command cannot block on a full pipe.
// Only the last 2,000 characters are kept (SFC's UTF-16 or the console code page). onText, when set, sees the newest output as it arrives.
inline RunResult stream(const std::wstring&cmd,const std::function<void(const std::wstring&)>&onText,DWORD timeoutMs=INFINITE){RunResult r;SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};HANDLE rd=nullptr,wr=nullptr;
 if(!CreatePipe(&rd,&wr,&sa,0)){r.started=false;r.code=GetLastError();return r;}SetHandleInformation(rd,HANDLE_FLAG_INHERIT,0);
 HANDLE nul=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr);
 STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;si.hStdInput=nul==INVALID_HANDLE_VALUE?nullptr:nul;si.hStdOutput=wr;si.hStdError=wr;
 std::wstring c=cmd;PROCESS_INFORMATION pi{};const BOOL ok=CreateProcessW(nullptr,c.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi);const DWORD launch=ok?0:GetLastError();
 CloseHandle(wr);if(nul!=INVALID_HANDLE_VALUE)CloseHandle(nul);
 if(!ok){CloseHandle(rd);r.started=false;r.code=launch;return r;}
 constexpr size_t keep=8192;std::string bytes;char buf[4096];DWORD got=0;
 const auto deadline=GetTickCount64()+timeoutMs;bool timedOut=false;
 for(;;){
  DWORD available=sizeof(buf);
  if(timeoutMs!=INFINITE){
   if(GetTickCount64()>=deadline){timedOut=true;break;}
   if(!PeekNamedPipe(rd,nullptr,0,nullptr,&available,nullptr))break;
   if(!available){if(WaitForSingleObject(pi.hProcess,20)==WAIT_OBJECT_0)break;continue;}
  }
  if(!ReadFile(rd,buf,(std::min)(available,DWORD(sizeof(buf))),&got,nullptr)||!got)break;
  bytes.append(buf,got);if(bytes.size()>2*keep)bytes.erase(0,(bytes.size()-keep)&~size_t(1)); // an even cut keeps UTF-16 aligned
  if(onText){const size_t from=bytes.size()>1024?(bytes.size()-1024)&~size_t(1):0;onText(sfr::decode(bytes.substr(from)));}}
 CloseHandle(rd);
 if(!timedOut){
  const auto now=GetTickCount64();
  const DWORD wait=timeoutMs==INFINITE?INFINITE:now>=deadline?0:DWORD(deadline-now);
  const auto status=WaitForSingleObject(pi.hProcess,wait);
  timedOut=status==WAIT_TIMEOUT;
  if(status==WAIT_OBJECT_0)GetExitCodeProcess(pi.hProcess,&r.code);
  else if(!timedOut)r.code=GetLastError();
 }
 if(timedOut){TerminateProcess(pi.hProcess,ERROR_TIMEOUT);r.code=ERROR_TIMEOUT;}
 CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
 r.output=sfr::decode(bytes);if(r.output.size()>2000)r.output.erase(0,r.output.size()-2000);
 return r;}
inline RunResult run(const std::wstring&cmd){return stream(cmd,{});}
inline RunResult readCommand(const std::wstring&cmd){return stream(cmd,{},15000);}
// The account signed in at the screen, and the one WayFix runs as (they differ when an administrator elevated for a standard user).
inline std::wstring consoleUser(){const DWORD id=WTSGetActiveConsoleSessionId();LPWSTR name=nullptr;DWORD n=0;std::wstring out;
 if(id!=0xFFFFFFFF&&WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,id,WTSUserName,&name,&n)&&name)out=name;if(name)WTSFreeMemory(name);return out;}
inline std::wstring ownUser(){wchar_t b[257]{};DWORD n=257;return GetUserNameW(b,&n)?std::wstring(b):std::wstring();}
inline std::vector<Ghost> ghosts(){std::vector<Ghost> out;HDEVINFO set=SetupDiGetClassDevsW(nullptr,nullptr,nullptr,DIGCF_ALLCLASSES);if(set==INVALID_HANDLE_VALUE)return out;
 SP_DEVINFO_DATA d{};d.cbSize=sizeof(d);
 for(DWORD i=0;SetupDiEnumDeviceInfo(set,i,&d);++i){ULONG status=0,problem=0;if(CM_Get_DevNode_Status(&status,&problem,d.DevInst,0)!=CR_NO_SUCH_DEVINST)continue; // connected now
  wchar_t id[MAX_DEVICE_ID_LEN]{};if(CM_Get_Device_IDW(d.DevInst,id,MAX_DEVICE_ID_LEN,0)!=CR_SUCCESS)continue;
  const auto prop=[&](DWORD p){wchar_t b[512]{};return SetupDiGetDeviceRegistryPropertyW(set,&d,p,nullptr,reinterpret_cast<BYTE*>(b),sizeof(b)-sizeof(wchar_t),nullptr)?std::wstring(b):std::wstring();};
  auto name=prop(SPDRP_FRIENDLYNAME);if(name.empty())name=prop(SPDRP_DEVICEDESC);out.push_back({id,name.empty()?std::wstring(id):name,prop(SPDRP_CLASS)});}
 SetupDiDestroyDeviceInfoList(set);return out;}
inline bool domainJoined(){LPWSTR name=nullptr;NETSETUP_JOIN_STATUS status=NetSetupUnknownStatus;const bool joined=NetGetJoinInformation(nullptr,&name,&status)==NERR_Success&&status==NetSetupDomainName;if(name)NetApiBufferFree(name);return joined;}
// Bytes of a log from `offset` on (at most the last `cap`); a log shorter than offset was rotated, so it is read from the start.
// CBS.log is still open for writing by Windows, hence the shared access.
inline DWORD fileFrom(const std::wstring&path,unsigned long long offset,std::string&out,size_t cap){out.clear();
 HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
 if(h==INVALID_HANDLE_VALUE)return GetLastError();LARGE_INTEGER size{};if(!GetFileSizeEx(h,&size)){const DWORD e=GetLastError();CloseHandle(h);return e;}
 unsigned long long from=offset>(unsigned long long)size.QuadPart?0:offset;if((unsigned long long)size.QuadPart-from>cap)from=size.QuadPart-cap;
 LARGE_INTEGER at{};at.QuadPart=LONGLONG(from);out.resize(size_t(size.QuadPart-from));DWORD got=0;
 const BOOL ok=SetFilePointerEx(h,at,nullptr,FILE_BEGIN)&&(out.empty()||ReadFile(h,out.data(),DWORD(out.size()),&got,nullptr));const DWORD e=ok?0:GetLastError();CloseHandle(h);out.resize(got);return e;}
inline unsigned long long fileSize(const std::wstring&path){WIN32_FILE_ATTRIBUTE_DATA d{};return GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&d)?(ULARGE_INTEGER{{d.nFileSizeLow,d.nFileSizeHigh}}).QuadPart:0;}
// Drives that are there (no "insert a disk" prompts), skipping network drives.
inline std::vector<std::wstring> driveRoots(){std::vector<std::wstring> out;const DWORD mask=GetLogicalDrives();
 for(int i=2;i<26;++i)if(mask&(1u<<i)){const std::wstring root={wchar_t(L'A'+i),L':',L'\\'};const UINT t=GetDriveTypeW(root.c_str());if(t==DRIVE_FIXED||t==DRIVE_REMOVABLE||t==DRIVE_CDROM)out.push_back(root);}
 return out;}
// Windows media: a mounted ISO or a USB stick with sources\install.wim or install.esd at its root.
inline std::vector<std::wstring> mediaFiles(){const UINT old=SetErrorMode(SEM_FAILCRITICALERRORS);std::vector<std::wstring> out;
 for(auto&r:driveRoots())for(auto n:{L"sources\\install.wim",L"sources\\install.esd"})if(GetFileAttributesW((r+n).c_str())!=INVALID_FILE_ATTRIBUTES)out.push_back(r+n);
 SetErrorMode(old);return out;}
// Installed Windows on other drives (Waymark PE runs from X:), each a Windows folder with its SOFTWARE hive.
inline std::vector<std::wstring> windowsInstalls(){const UINT old=SetErrorMode(SEM_FAILCRITICALERRORS);std::vector<std::wstring> out;const auto own=windowsDir().substr(0,3);
 for(auto&r:driveRoots())if(_wcsicmp(r.c_str(),own.c_str())!=0&&GetFileAttributesW((r+L"Windows\\System32\\config\\SOFTWARE").c_str())!=INVALID_FILE_ATTRIBUTES)out.push_back(r+L"Windows");
 SetErrorMode(old);return out;}
// Tells Explorer that file associations changed, so icons and Open actions follow the repair (and its Undo) at once.
inline void assocChanged(){SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);}
inline DWORD attrList(const std::wstring&dir,std::vector<Item>&out){WIN32_FIND_DATAW d{};HANDLE f=FindFirstFileW((dir+L"\\*").c_str(),&d);if(f==INVALID_HANDLE_VALUE){const DWORD e=GetLastError();return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND?0:e;}DWORD result=0;
 do{const std::wstring n=d.cFileName;if(n==L"."||n==L"..")continue;const auto p=dir+L"\\"+n;out.push_back({p,d.dwFileAttributes});if((d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&!(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))result=attrList(p,out)?result?result:ERROR_ACCESS_DENIED:result;}while(FindNextFileW(f,&d));FindClose(f);return result;}
inline HANDLE attrOpen(const std::wstring&path){return CreateFileW(path.c_str(),FILE_WRITE_ATTRIBUTES|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);}
inline DWORD attrFinal(HANDLE h,std::wstring&path){path.assign(512,L'\0');DWORD n=GetFinalPathNameByHandleW(h,path.data(),DWORD(path.size()),VOLUME_NAME_DOS|FILE_NAME_NORMALIZED);if(n>=path.size()){path.resize(size_t(n)+1);n=GetFinalPathNameByHandleW(h,path.data(),DWORD(path.size()),VOLUME_NAME_DOS|FILE_NAME_NORMALIZED);}if(!n)return GetLastError();if(n>=path.size())return ERROR_INSUFFICIENT_BUFFER;path.resize(n);return 0;}
inline DWORD attrWrite(HANDLE h,DWORD attrs){FILE_BASIC_INFO info{};if(!GetFileInformationByHandleEx(h,FileBasicInfo,&info,sizeof(info)))return GetLastError();if(info.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)return ERROR_REPARSE_POINT_ENCOUNTERED;
 info={};info.FileAttributes=attrs;return SetFileInformationByHandle(h,FileBasicInfo,&info,sizeof(info))?0:GetLastError();}
inline void attrClose(HANDLE h){CloseHandle(h);}
inline DWORD attrInfo(HANDLE h,BY_HANDLE_FILE_INFORMATION& info){
 if(!GetFileInformationByHandle(h,&info))return GetLastError();
 if((info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||(!info.nFileIndexHigh&&!info.nFileIndexLow))return ERROR_INVALID_DATA;
 return 0;
}
inline bool fileExists(const std::wstring&p){return GetFileAttributesW(p.c_str())!=INVALID_FILE_ATTRIBUTES;}
inline DWORD fileDelete(const std::wstring&p){return DeleteFileW(p.c_str())?0:GetLastError();}
// Files (not folders) directly in dir whose names match pattern; a missing folder is no error.
inline DWORD fileMatches(const std::wstring&dir,const std::wstring&pattern,std::vector<std::wstring>&out){WIN32_FIND_DATAW d{};
 HANDLE h=FindFirstFileExW((dir+L"\\"+pattern).c_str(),FindExInfoBasic,&d,FindExSearchNameMatch,nullptr,0);if(h==INVALID_HANDLE_VALUE){const DWORD e=GetLastError();return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND?0:e;}
 do{if(!(d.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))out.push_back(dir+L"\\"+d.cFileName);}while(FindNextFileW(h,&d));FindClose(h);return 0;}
inline DWORD deleteAtRestart(const std::wstring&p){return MoveFileExW(p.c_str(),nullptr,MOVEFILE_DELAY_UNTIL_REBOOT)?0:GetLastError();}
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
 if(!info||!(bi.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(bi.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||!n||n>=fin.size())return false;fin.resize(n);if(fin.compare(0,8,L"\\\\?\\UNC\\")==0)fin=L"\\"+fin.substr(7);else if(fin.compare(0,4,L"\\\\?\\")==0)fin=fin.substr(4);
 std::wstring lg(512,L'\0');DWORD m=GetLongPathNameW(dir.c_str(),lg.data(),DWORD(lg.size()));if(m>=lg.size()){lg.resize(m+1);m=GetLongPathNameW(dir.c_str(),lg.data(),DWORD(lg.size()));}if(!m||m>=lg.size())return false;lg.resize(m);
 if(isWow64()){
  const auto alias=windowsDir()+L"\\Sysnative";
  if(_wcsnicmp(lg.c_str(),alias.c_str(),alias.size())==0&&(lg.size()==alias.size()||lg[alias.size()]==L'\\'))
   lg.replace(0,alias.size(),windowsDir()+L"\\System32");
 }
 while(fin.size()>3&&fin.back()==L'\\')fin.pop_back();while(lg.size()>3&&lg.back()==L'\\')lg.pop_back();return _wcsicmp(fin.c_str(),lg.c_str())==0;}
inline DWORD directoryVersion(const std::wstring& path,BY_HANDLE_FILE_INFORMATION& info){
 if(!safeDir(path)||!rootOk(path))return ERROR_REPARSE_POINT_ENCOUNTERED;
 offline_windows::FileHandle directory{CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,
  FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 if(directory.handle==INVALID_HANDLE_VALUE)return GetLastError();
 const auto error=attrInfo(directory.handle,info);
 return error?error:info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY?0:ERROR_DIRECTORY;
}
inline DWORD moveDirectory(const std::wstring& from,const std::wstring& to,const BY_HANDLE_FILE_INFORMATION& expected){
 const auto slash=from.rfind(L'\\');
 if(slash==from.npos||to.rfind(L'\\')!=slash||from.compare(0,slash,to,0,slash)||!safeDir(to)||
    !rootOk(from.substr(0,slash)))return ERROR_INVALID_PARAMETER;
 const FileParent parent(from);
 if(parent.absolute.empty())return ERROR_PATH_NOT_FOUND;
 offline_windows::FileHandle directory{CreateFileW((parent.absolute+parent.leaf).c_str(),DELETE|FILE_READ_ATTRIBUTES,
  FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 BY_HANDLE_FILE_INFORMATION current{};
 if(directory.handle==INVALID_HANDLE_VALUE)return GetLastError();
 const auto error=attrInfo(directory.handle,current);
 if(error)return error;
 if(!(current.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||!sameFile(current,expected))return ERROR_REVISION_MISMATCH;
 return journal::renameFile(directory.handle,parent.absolute+to.substr(slash+1))?0:GetLastError();
}
inline bool plainProfile(const std::wstring& path){
 const DWORD attributes=GetFileAttributesW(path.c_str());
 return attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY)&&rootOk(path);
}
// device: a display device name such as \\.\DISPLAY1. index: a mode number, or ENUM_CURRENT_SETTINGS. flags 0 = this session only; CDS_UPDATEREGISTRY also saves it.
inline bool displayEnum(const std::wstring&device,DWORD index,DEVMODEW&dm){dm=DEVMODEW{};dm.dmSize=sizeof(dm);return EnumDisplaySettingsExW(device.c_str(),index,&dm,0)!=FALSE;}
inline LONG displayChange(const std::wstring&device,DEVMODEW&dm,DWORD flags){return ChangeDisplaySettingsExW(device.c_str(),&dm,nullptr,flags,nullptr);}
// Deletes everything inside dir (not dir itself). Reparse points are removed as links, never followed.
// The folder itself must not be a junction or link either: its target would be emptied instead.
inline DWORD fileClearEntries(const std::wstring& dir);
inline DWORD clearPinnedFolder(const std::wstring& dir){
 offline_windows::FileHandle pin{CreateFileW(dir.c_str(),FILE_READ_ATTRIBUTES,
  FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 if(pin.handle==INVALID_HANDLE_VALUE){const auto error=GetLastError();return error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND?0:error;}
 BY_HANDLE_FILE_INFORMATION info{};
 if(!GetFileInformationByHandle(pin.handle,&info))return GetLastError();
 if(!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))return ERROR_REPARSE_POINT_ENCOUNTERED;
 return fileClearEntries(dir);
}
inline DWORD clearChild(const std::wstring& path){
 offline_windows::FileHandle child{CreateFileW(path.c_str(),DELETE|FILE_READ_ATTRIBUTES|FILE_WRITE_ATTRIBUTES,
  FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 if(child.handle==INVALID_HANDLE_VALUE){const auto error=GetLastError();return journal::missing(error)?0:error;}
 BY_HANDLE_FILE_INFORMATION info{};
 if(!GetFileInformationByHandle(child.handle,&info))return GetLastError();
 const auto attrs=info.dwFileAttributes;
 if(!(attrs&FILE_ATTRIBUTE_REPARSE_POINT)){
  if(attrs&FILE_ATTRIBUTE_DIRECTORY){
   if(const auto error=fileClearEntries(path))return error;
  }
  if(attrs&FILE_ATTRIBUTE_READONLY){
   const auto next=attrs&~FILE_ATTRIBUTE_READONLY;
   if(const auto error=attrWrite(child.handle,next?next:FILE_ATTRIBUTE_NORMAL))return error;
  }
 }
 return journal::deleteFile(child.handle)?0:GetLastError();
}
inline DWORD fileClearEntries(const std::wstring& dir){
 WIN32_FIND_DATAW data{};
 HANDLE list=FindFirstFileW((dir+L"\\*").c_str(),&data);
 if(list==INVALID_HANDLE_VALUE){const auto error=GetLastError();return journal::missing(error)?0:error;}
 DWORD result=0;
 do{
  const std::wstring name=data.cFileName;
  if(name==L"."||name==L"..")continue;
  const auto error=clearChild(dir+L"\\"+name);
  if(!result&&error)result=error;
 }while(FindNextFileW(list,&data));
 const auto end=GetLastError();FindClose(list);
 return result?result:end==ERROR_NO_MORE_FILES?0:end;
}
inline DWORD fileClear(const std::wstring& dir){
 if(!safeDir(dir)||dir.size()<=3||dir[1]!=L':'||dir[2]!=L'\\')return ERROR_INVALID_PARAMETER;
 if(!rootOk(dir))return ERROR_REPARSE_POINT_ENCOUNTERED;
 std::vector<std::unique_ptr<offline_windows::FileHandle>> parents;
 for(size_t end=dir.find(L'\\',3);end!=dir.npos;end=dir.find(L'\\',end+1)){
  const auto parent=dir.substr(0,end);
  auto pin=std::make_unique<offline_windows::FileHandle>();
  pin->handle=CreateFileW(parent.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
   nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
  if(pin->handle==INVALID_HANDLE_VALUE){const auto error=GetLastError();return error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND?0:error;}
  if(!rootOk(parent))return ERROR_REPARSE_POINT_ENCOUNTERED;
  parents.push_back(std::move(pin));
 }
 if(!rootOk(dir))return ERROR_REPARSE_POINT_ENCOUNTERED;
 return clearPinnedFolder(dir);
}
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
inline std::wstring& temporarySid(){static std::wstring sid;return sid;}
inline std::wstring temporaryProfileSid(){return temporarySid();}
inline std::wstring profileDir(){return anchorsTrusted()?profileText():std::wstring();}
inline std::wstring roamingDir(){return anchorsTrusted()?profileText()+L"\\AppData\\Roaming":std::wstring();}
inline std::wstring programDataDir(){return anchorsTrusted()?std::wstring(L"C:\\ProgramData"):std::wstring();}
inline std::wstring&desktopText(){static std::wstring d;return d;} // empty: the Desktop under the profile; set to a redirected Desktop, or "" with anchorsTrusted() false
inline std::wstring desktopDir(){return ::fixes::sys::insideProfile(desktopText().empty()?profileText()+L"\\Desktop":desktopText(),profileDir());}
inline std::wstring&runOutput(){static std::wstring s;return s;} // what a failing command printed
struct Scripted{std::vector<std::wstring> chunks;DWORD code=0;std::function<void()> during;}; // during: runs after each piece (a test acts mid-command)
inline std::vector<std::pair<std::wstring,Scripted>>&outputs(){static std::vector<std::pair<std::wstring,Scripted>> v;return v;} // first key contained in a command wins
inline std::vector<std::wstring>&installs(){static std::vector<std::wstring> v;return v;} // installed Windows folders Waymark PE sees
inline bool&domain(){static bool d=false;return d;} // the PC is in a domain
inline std::vector<std::wstring>&hives(){static std::vector<std::wstring> v;return v;} // loaded hives as "name=file"
inline std::vector<Ghost>&ghostList(){static std::vector<Ghost> v;return v;} // disconnected devices Windows remembers
inline std::vector<std::wstring>&restartDeletes(){static std::vector<std::wstring> v;return v;} // files marked to be deleted at the next start
inline std::wstring&screenUser(){static std::wstring u;return u;} // empty: the same account as WayFix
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
inline std::function<void()>& beforeUnload(){static std::function<void()> callback;return callback;}
inline void reset(){beforeUnload()={};outputs().clear();temporarySid().clear();installs().clear();domain()=false;hives().clear();ghostList().clear();restartDeletes().clear();screenUser().clear();fileIdentities().clear();desktopText().clear();runOutput().clear();assocNotices()=0;attributeRedirects().clear();attrGate()=nullptr;regGate()=nullptr;attrError()=0;keys().clear();services().clear();serviceStates().clear();dependents().clear();redirectedRoots().clear();anchorsTrusted()=true;profileText()=L"C:\\Profiles\\Test";hangingServices().clear();attrs().clear();files().clear();commands().clear();protectedServices().clear();displayModes().clear();displayCurrent().clear();displayApplies()=0;displayPersists()=0;failAt()=0;calls()=0;}
inline Val dword(DWORD d){return dwordVal(d);}
inline bool fail(){++calls();return failAt()&&calls()==failAt();}
inline bool under(const std::wstring&p,const std::wstring&dir){return p.size()>dir.size()&&p.compare(0,dir.size(),dir)==0&&p[dir.size()]==L'\\';}
inline DWORD regGet(const std::wstring&path,const std::wstring&name,Val&v){auto k=keys().find(path);if(k==keys().end())return ERROR_FILE_NOT_FOUND;auto i=k->second.find(name);if(i==k->second.end())return ERROR_FILE_NOT_FOUND;v=i->second;return 0;}
inline DWORD regSet(const std::wstring&path,const std::wstring&name,const Val&v){if(fail())return ERROR_ACCESS_DENIED;keys()[path][name]=v;return 0;}
inline DWORD regDelValue(const std::wstring&path,const std::wstring&name){if(fail())return ERROR_ACCESS_DENIED;auto k=keys().find(path);return k!=keys().end()&&k->second.erase(name)?0:ERROR_FILE_NOT_FOUND;}
inline DWORD regDelKey(const std::wstring&path){if(fail())return ERROR_ACCESS_DENIED;return keys().erase(path)?0:ERROR_FILE_NOT_FOUND;}
inline std::wstring hiveIdentity(const std::wstring&file){const auto id=fileIdentities().find(file);return file+(id==fileIdentities().end()?L"":L":"+std::to_wstring(id->second));}
inline DWORD loadHive(const std::wstring&name,const std::wstring&file){
 if(fail())return ERROR_ACCESS_DENIED;
 hives().push_back(name+L"="+file);
 for(auto it=keys().lower_bound(file+L"\\");it!=keys().end()&&under(it->first,file);++it)
  keys()[L"HKLM\\"+name+it->first.substr(file.size())]=it->second;
 return 0;}
inline DWORD unloadHive(const std::wstring&name){if(beforeUnload())beforeUnload()();if(fail())return ERROR_BUSY;auto&v=hives();for(auto it=v.begin();it!=v.end();++it)if(it->rfind(name+L"=",0)==0){v.erase(it);return 0;}return ERROR_INVALID_PARAMETER;}
inline DWORD regNames(const std::wstring&path,std::vector<std::wstring>&names){auto k=keys().find(path);if(k==keys().end())return ERROR_FILE_NOT_FOUND;for(auto&p:k->second)names.push_back(p.first);return 0;}
inline DWORD regSubkeys(const std::wstring&path,std::vector<std::wstring>&names){if(HANDLE g=regGate())WaitForSingleObject(g,10000);const auto pre=path+L"\\";std::set<std::wstring> seen;bool any=keys().count(path)!=0;
 for(auto&k:keys())if(k.first.compare(0,pre.size(),pre)==0){any=true;seen.insert(k.first.substr(pre.size(),k.first.find(L'\\',pre.size())-pre.size()));}
 if(!any)return ERROR_FILE_NOT_FOUND;names.insert(names.end(),seen.begin(),seen.end());return 0;}
inline DWORD svcState(const std::wstring&name,DWORD&state){auto i=serviceStates().find(name);if(i==serviceStates().end())return ERROR_SERVICE_DOES_NOT_EXIST;state=i->second;return 0;}
inline DWORD svcControl(const std::wstring&name,bool start,DWORD,DWORD* previous=nullptr,DWORD expected=0){
 auto i=serviceStates().find(name);if(i==serviceStates().end())return ERROR_SERVICE_DOES_NOT_EXIST;
 if(expected&&i->second!=expected)return ERROR_REVISION_MISMATCH;
 if(hangingServices().count(name))return ERROR_SERVICE_REQUEST_TIMEOUT;
 const DWORD want=start?SERVICE_RUNNING:SERVICE_STOPPED;
 if(i->second==want)return 0;
 if(fail())return ERROR_ACCESS_DENIED;
 if(previous)*previous=i->second;
 i->second=want;return 0;}
inline DWORD svcDependents(const std::wstring&name,std::vector<std::wstring>&out){auto d=dependents().find(name);if(d==dependents().end())return 0;for(auto&n:d->second){auto s=serviceStates().find(n);if(s!=serviceStates().end()&&s->second==SERVICE_RUNNING)out.push_back(n);}return 0;}
inline DWORD svcGet(const std::wstring&name,DWORD&start){auto i=services().find(name);if(i==services().end())return ERROR_SERVICE_DOES_NOT_EXIST;start=i->second;return 0;}
inline DWORD svcSet(const std::wstring&name,DWORD start){if(protectedServices().count(name))return ERROR_ACCESS_DENIED;if(fail())return ERROR_ACCESS_DENIED;auto i=services().find(name);if(i==services().end())return ERROR_SERVICE_DOES_NOT_EXIST;i->second=start;return 0;}
inline RunResult run(const std::wstring&cmd){RunResult r;if(fail()){r.code=ERROR_ACCESS_DENIED;r.output=runOutput();return r;}commands().push_back(cmd);
 for(auto&o:outputs())if(cmd.find(o.first)!=std::wstring::npos){r.code=o.second.code;for(auto&c:o.second.chunks)r.output+=c;break;}return r;}
inline RunResult readCommand(const std::wstring& cmd){
 for(auto& entry:outputs())if(cmd.find(entry.first)!=cmd.npos){if(entry.second.during)entry.second.during();break;}
 return run(cmd);
}
// A scripted command: every command containing the key prints these pieces in turn, then exits with code.
inline RunResult stream(const std::wstring&cmd,const std::function<void(const std::wstring&)>&onText){
 for(auto&o:outputs())if(cmd.find(o.first)!=std::wstring::npos&&onText)for(auto&c:o.second.chunks){onText(c);if(o.second.during)o.second.during();}
 return run(cmd);}
inline DWORD fileFrom(const std::wstring&p,unsigned long long offset,std::string&out,size_t){auto i=files().find(p);if(i==files().end())return ERROR_FILE_NOT_FOUND;out=offset>i->second.size()?i->second:i->second.substr(size_t(offset));return 0;}
inline unsigned long long fileSize(const std::wstring&p){auto i=files().find(p);return i==files().end()?0:i->second.size();}
inline std::vector<std::wstring> mediaFiles(){std::vector<std::wstring> out;for(auto&f:files())if(f.first.size()>3&&f.first.compare(1,std::wstring::npos,L":\\sources\\install.wim")==0)out.push_back(f.first);return out;}
inline std::vector<std::wstring> windowsInstalls(){return installs();}
inline bool domainJoined(){return domain();}
inline std::wstring consoleUser(){return screenUser();}
inline std::wstring ownUser(){return L"Technician";}
inline std::vector<Ghost> ghosts(){return ghostList();}
inline DWORD attrList(const std::wstring&dir,std::vector<Item>&out){if(HANDLE g=attrGate())WaitForSingleObject(g,10000);for(auto&p:attrs())if(under(p.first,dir))out.push_back({p.first,p.second});return attrError();}
inline HANDLE attrOpen(const std::wstring&path){std::wstring resolved=path;for(auto&r:attributeRedirects())if(under(path,r.first))resolved=r.second+path.substr(r.first.size());if(!attrs().count(resolved)){SetLastError(ERROR_FILE_NOT_FOUND);return INVALID_HANDLE_VALUE;}return new std::wstring(resolved);}
inline DWORD attrFinal(HANDLE h,std::wstring&path){path=*static_cast<std::wstring*>(h);return 0;}
inline DWORD attrWrite(HANDLE h,DWORD a){if(fail())return ERROR_ACCESS_DENIED;auto&v=attrs()[*static_cast<std::wstring*>(h)];if(v&FILE_ATTRIBUTE_REPARSE_POINT)return ERROR_REPARSE_POINT_ENCOUNTERED;v=a;return 0;}
inline void attrClose(HANDLE h){delete static_cast<std::wstring*>(h);}
inline DWORD fixtureIdentity(const std::wstring& path,BY_HANDLE_FILE_INFORMATION& info){
 static DWORD next=1000;
 auto& id=fileIdentities()[path];if(!id)id=++next;
 info.nFileIndexLow=id;return 0;
}
inline DWORD attrInfo(HANDLE h,BY_HANDLE_FILE_INFORMATION& info){
 const auto& path=*static_cast<std::wstring*>(h);
 info.dwFileAttributes=attrs().at(path);return fixtureIdentity(path,info);
}
inline bool fileExists(const std::wstring&p){if(files().count(p))return true;for(auto&f:files())if(under(f.first,p))return true;return false;}
inline bool plainProfile(const std::wstring& path){return fileExists(path)&&redirectedRoots().count(path)==0;}
inline DWORD fileMove(const std::wstring&from,const std::wstring&to){if(fail())return ERROR_ACCESS_DENIED;std::map<std::wstring,std::string> moved;for(auto it=files().begin();it!=files().end();){if(it->first==from||under(it->first,from)){moved[to+it->first.substr(from.size())]=it->second;it=files().erase(it);}else ++it;}files().insert(moved.begin(),moved.end());return moved.empty()?ERROR_FILE_NOT_FOUND:0;}
inline DWORD directoryVersion(const std::wstring& path,BY_HANDLE_FILE_INFORMATION& info){
 if(!fileExists(path))return ERROR_FILE_NOT_FOUND;
 if(redirectedRoots().count(path))return ERROR_REPARSE_POINT_ENCOUNTERED;
 return fixtureIdentity(path,info);
}
inline DWORD moveDirectory(const std::wstring& from,const std::wstring& to,const BY_HANDLE_FILE_INFORMATION& expected){
 BY_HANDLE_FILE_INFORMATION live{};
 if(directoryVersion(from,live)||!sys::sameFile(live,expected))return ERROR_REVISION_MISMATCH;
 if(fileExists(to))return ERROR_ALREADY_EXISTS;
 const auto error=fileMove(from,to);
 if(!error){fileIdentities()[to]=live.nFileIndexLow;fileIdentities().erase(from);}
 return error;
}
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
inline bool wild(const std::wstring&name,const std::wstring&pat){const auto star=pat.find(L'*');if(star==std::wstring::npos)return _wcsicmp(name.c_str(),pat.c_str())==0;const auto pre=pat.substr(0,star),post=pat.substr(star+1);
 return name.size()>=pre.size()+post.size()&&_wcsnicmp(name.c_str(),pre.c_str(),pre.size())==0&&_wcsicmp(name.c_str()+name.size()-post.size(),post.c_str())==0;}
inline DWORD fileMatches(const std::wstring&dir,const std::wstring&pattern,std::vector<std::wstring>&out){if(fail())return ERROR_ACCESS_DENIED;
 for(auto&f:files())if(under(f.first,dir)&&f.first.find(L'\\',dir.size()+1)==std::wstring::npos&&wild(f.first.substr(dir.size()+1),pattern))out.push_back(f.first);return 0;}
inline DWORD deleteAtRestart(const std::wstring&p){if(fail())return ERROR_ACCESS_DENIED;restartDeletes().push_back(p);return 0;}
inline bool displayEnum(const std::wstring&device,DWORD index,DEVMODEW&dm){if(index==ENUM_CURRENT_SETTINGS){auto c=displayCurrent().find(device);if(c==displayCurrent().end())return false;dm=c->second;return true;}
 auto m=displayModes().find(device);if(m==displayModes().end()||index>=m->second.size())return false;dm=m->second[index];return true;}
inline LONG displayChange(const std::wstring&device,DEVMODEW&dm,DWORD flags){auto m=displayModes().find(device);if(m==displayModes().end())return DISP_CHANGE_BADPARAM;++displayApplies();
 bool listed=false;for(auto&l:m->second)listed=listed||(l.dmPelsWidth==dm.dmPelsWidth&&l.dmPelsHeight==dm.dmPelsHeight&&l.dmBitsPerPel==dm.dmBitsPerPel&&l.dmDisplayFrequency==dm.dmDisplayFrequency);
 if(!listed)return DISP_CHANGE_BADMODE;if(flags&CDS_UPDATEREGISTRY)++displayPersists();displayCurrent()[device]=dm;return DISP_CHANGE_SUCCESSFUL;}
inline DWORD fileRead(const std::wstring&p,std::string&out,size_t cap){auto i=files().find(p);if(i==files().end())return ERROR_FILE_NOT_FOUND;if(i->second.size()>cap)return ERROR_FILE_TOO_LARGE;out=i->second;return 0;}
inline bool rootOk(const std::wstring&dir){return redirectedRoots().count(dir)==0;}
inline DWORD fileClear(const std::wstring&dir){if(!safeDir(dir))return ERROR_INVALID_PARAMETER;for(const auto& root:redirectedRoots())if(root==dir||under(dir,root))return ERROR_REPARSE_POINT_ENCOUNTERED;if(fail())return ERROR_ACCESS_DENIED;for(auto it=files().begin();it!=files().end();)it=under(it->first,dir)?files().erase(it):std::next(it);return 0;}
}
}
#ifdef WINDOWS_FIXES_INERT
#define FIX_SYS_NS ::fixes::fake
#else
#define FIX_SYS_NS ::fixes::sys
#endif
// Waymark PE: with an installed Windows open, every registry call of WayFix goes to that Windows' hives (offline::map).
// HKLM\SYSTEM control sets and HKLM\SOFTWARE are mapped; other keys are refused.
namespace fixes {
namespace offline{
struct State{std::atomic<bool> on{false},suspended{false};std::wstring windows,controlSet,software,identity,systemMount,softwareMount;};inline State&state(){static State s;return s;}
inline bool starts(const std::wstring&p,const wchar_t*pre){const size_t n=wcslen(pre);return p.size()>=n&&_wcsnicmp(p.c_str(),pre,n)==0&&(p.size()==n||p[n]==L'\\');}
inline std::wstring installationIdentity(const std::wstring&windows){
 const auto cfg=windows+L"\\System32\\config\\";
 const auto system=FIX_SYS_NS::hiveIdentity(cfg+L"SYSTEM"),software=FIX_SYS_NS::hiveIdentity(cfg+L"SOFTWARE");
 return system.empty()||software.empty()?std::wstring():system+L"|"+software;
}
inline std::wstring currentIdentity(){return state().on?state().identity:L"pe-self";}
inline constexpr wchar_t currentSetKey[]=L"HKLM\\SYSTEM\\CurrentControlSet",systemKey[]=L"HKLM\\SYSTEM\\";
inline bool matches(const wayfix_undo::Run&r){
 static const bool pe=job_findings::detail::winPE();
 if(state().suspended)return false;
 if(r.pe!=(pe||state().on)||(r.pe&&r.hiveIdentity!=currentIdentity()))return false;
 // The old alias does not say which offline set was changed. Keep those runs available for their logs.
 return !state().on||std::none_of(r.changes.begin(),r.changes.end(),[](const auto& c){
  return (c->kind==wayfix_undo::Kind::Registry||c->kind==wayfix_undo::Kind::RegistryDeleted)&&starts(c->target,currentSetKey);
 });
}
inline std::wstring registryTarget(const std::wstring&p){
 const auto&s=state();
 if(!s.on||!starts(p,currentSetKey))return p;
 return s.controlSet.empty()?std::wstring():systemKey+s.controlSet+p.substr(wcslen(currentSetKey));
}
inline bool controlSetExists(const std::wstring& root){
 std::vector<std::wstring> subkeys;
 return FIX_SYS_NS::regSubkeys(root,subkeys)==ERROR_SUCCESS;
}
// Empty: refused. Unchanged when no installed Windows is open.
inline std::wstring map(const std::wstring&p){
 const auto&s=state();if(!s.on)return s.suspended?std::wstring{}:p;
 constexpr wchar_t sw[]=L"HKLM\\SOFTWARE",prefix[]=L"HKLM\\SYSTEM\\ControlSet";
 if(starts(p,sw))return s.software+p.substr(wcslen(sw));
 const auto key=registryTarget(p);
 const size_t digits=wcslen(prefix),end=digits+3;
 if(key.size()<end||_wcsnicmp(key.c_str(),prefix,digits)||(key.size()!=end&&key[end]!=L'\\')||
    !std::all_of(key.begin()+digits,key.begin()+end,[](wchar_t ch){return ch>=L'0'&&ch<=L'9';}))return {};
 const auto root=L"HKLM\\"+s.systemMount+L"\\"+key.substr(wcslen(systemKey),end-wcslen(systemKey));
 return controlSetExists(root)?root+key.substr(end):std::wstring{};
}
inline DWORD close(){
 auto&s=state();s.on=false;
 const auto unload=[](std::wstring& name){
  if(name.empty())return DWORD(ERROR_SUCCESS);
  const DWORD error=FIX_SYS_NS::unloadHive(name);
  if(!error)name.clear();
  return error;
 };
 const DWORD software=unload(s.softwareMount),system=unload(s.systemMount);
 return software?software:system;
}
inline DWORD open(const std::wstring&windows){
 if(const DWORD error=close())return error;
 const auto identity=installationIdentity(windows),id=job_findings::detail::newId();
 if(identity.empty()||id.empty())return ERROR_GEN_FAILURE;
 const auto cfg=windows+L"\\System32\\config\\",prefix=L"WaymarkOffline_"+id;
 const auto system=prefix+L"_System",software=prefix+L"_Software";
 auto&s=state();
 if(const DWORD e=FIX_SYS_NS::loadHive(system,cfg+L"SYSTEM"))return e;
 s.systemMount=system;
 if(const DWORD e=FIX_SYS_NS::loadHive(software,cfg+L"SOFTWARE")){const DWORD cleanup=close();return cleanup?cleanup:e;}
 s.softwareMount=software;
 Val v;DWORD set=0;if(!FIX_SYS_NS::regGet(L"HKLM\\"+system+L"\\Select",L"Current",v)&&v.type==REG_DWORD&&v.bytes.size()==4)memcpy(&set,v.bytes.data(),4);
 wchar_t cs[14]{};if(set>0&&set<=999)swprintf_s(cs,L"ControlSet%03lu",static_cast<unsigned long>(set));
 s.windows=windows;
 s.controlSet=cs[0]&&controlSetExists(L"HKLM\\"+system+L"\\"+cs)?cs:L"";
 s.software=L"HKLM\\"+software;s.identity=identity;s.on=true;s.suspended=false;return 0;
}
}
namespace routed{
inline DWORD regGet(const std::wstring&p,const std::wstring&n,Val&v){const auto m=offline::map(p);return m.empty()?DWORD(ERROR_INVALID_PARAMETER):FIX_SYS_NS::regGet(m,n,v);}
inline DWORD regSet(const std::wstring&p,const std::wstring&n,const Val&v){const auto m=offline::map(p);return m.empty()?DWORD(ERROR_INVALID_PARAMETER):FIX_SYS_NS::regSet(m,n,v);}
inline DWORD regDelValue(const std::wstring&p,const std::wstring&n){const auto m=offline::map(p);return m.empty()?DWORD(ERROR_INVALID_PARAMETER):FIX_SYS_NS::regDelValue(m,n);}
inline DWORD regDelKey(const std::wstring&p){const auto m=offline::map(p);return m.empty()?DWORD(ERROR_INVALID_PARAMETER):FIX_SYS_NS::regDelKey(m);}
inline DWORD regNames(const std::wstring&p,std::vector<std::wstring>&o){const auto m=offline::map(p);return m.empty()?DWORD(ERROR_INVALID_PARAMETER):FIX_SYS_NS::regNames(m,o);}
inline DWORD regSubkeys(const std::wstring&p,std::vector<std::wstring>&o){const auto m=offline::map(p);return m.empty()?DWORD(ERROR_INVALID_PARAMETER):FIX_SYS_NS::regSubkeys(m,o);}
}
}
#define FIX_SYS_REG_GET ::fixes::routed::regGet
#define FIX_SYS_REG_SET ::fixes::routed::regSet
#define FIX_SYS_REG_DEL_VALUE ::fixes::routed::regDelValue
#define FIX_SYS_REG_DEL_KEY ::fixes::routed::regDelKey
#define FIX_SYS_REG_NAMES ::fixes::routed::regNames
#define FIX_SYS_REG_SUBKEYS ::fixes::routed::regSubkeys
#define FIX_SYS_SVC_STATE FIX_SYS_NS::svcState
#define FIX_SYS_SVC_CONTROL FIX_SYS_NS::svcControl
#define FIX_SYS_SVC_DEPENDENTS FIX_SYS_NS::svcDependents
#define FIX_SYS_SVC_GET FIX_SYS_NS::svcGet
#define FIX_SYS_SVC_SET FIX_SYS_NS::svcSet
#define FIX_SYS_RUN FIX_SYS_NS::run
#define FIX_SYS_STREAM FIX_SYS_NS::stream
#define FIX_SYS_FILE_FROM FIX_SYS_NS::fileFrom
#define FIX_SYS_FILE_SIZE FIX_SYS_NS::fileSize
#define FIX_SYS_MEDIA FIX_SYS_NS::mediaFiles
#define FIX_SYS_INSTALLS FIX_SYS_NS::windowsInstalls
#define FIX_SYS_DOMAIN FIX_SYS_NS::domainJoined
#define FIX_SYS_CONSOLE_USER FIX_SYS_NS::consoleUser
#define FIX_SYS_OWN_USER FIX_SYS_NS::ownUser
#define FIX_SYS_GHOSTS FIX_SYS_NS::ghosts
#define FIX_SYS_ASSOC_CHANGED FIX_SYS_NS::assocChanged
#define FIX_SYS_ATTR_LIST FIX_SYS_NS::attrList
#define FIX_SYS_ATTR_OPEN FIX_SYS_NS::attrOpen
#define FIX_SYS_ATTR_FINAL FIX_SYS_NS::attrFinal
#define FIX_SYS_ATTR_WRITE FIX_SYS_NS::attrWrite
#define FIX_SYS_ATTR_CLOSE FIX_SYS_NS::attrClose
#define FIX_SYS_FILE_EXISTS FIX_SYS_NS::fileExists
#define FIX_SYS_FILE_DELETE FIX_SYS_NS::fileDelete
#define FIX_SYS_FILE_MATCHES FIX_SYS_NS::fileMatches
#define FIX_SYS_FILE_DELETE_AT_RESTART FIX_SYS_NS::deleteAtRestart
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
 // 0.9.9 Phase B: the guided repair of Windows' own files. In the Windows Update group; restart only if files were repaired.
 c.push_back({kSystemFileRepair,L"System File Repair",L"Windows files are damaged or missing: DISM repairs the component store, then SFC checks and repairs system files. Takes 15 to 60 minutes.",{{StepKind::SystemFileRepair,L""}},ffs});
 // 0.9.9 Phase C1: startup and leftovers. 9022, 9023 and 9026 get their steps from a scan (see scan()).
 {const std::wstring sm=L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager";
  c.push_back({9021,L"Fast Startup Off",L"Turns off Fast Startup, so Shut down really shuts Windows down and starts drivers fresh.",{{StepKind::RegistrySet,sm+L"\\Power",L"HiberbootEnabled",0}},ffs,false,false,true});
  c.push_back({kSafeModeFix,L"Stuck in Safe Mode Fix",L"Removes the Safe Mode setting from the boot entry of this Windows (found when you open Review).",{},ffs,true,false,true});
  static const std::wstring checkDisk=L"Asks Windows to check and repair drive "+windowsDir().substr(0,2)+L" the next time it starts, before it is in use. The check can take an hour or more.";
  c.push_back({kCheckDiskFix,L"Check Disk on Next Start",checkDisk.c_str(),{},ffs,true,false,true});}
 {const std::wstring pol=L"\\Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",cmd=L"\\Software\\Policies\\Microsoft\\Windows\\System";Fix unblock{9024,L"Task Manager / Registry Editor / CMD Unblock",L"Removes the policies that block Task Manager, Registry Editor and the Command Prompt, for this account and the whole PC.",{},ffs,false,true,true};
  for(auto root:{L"HKCU",L"HKLM"}){for(auto v:{L"DisableTaskMgr",L"DisableRegistryTools"})unblock.steps.push_back({StepKind::RegistryDelete,root+pol,v});unblock.steps.push_back({StepKind::RegistryDelete,root+cmd,L"DisableCMD"});}
  c.push_back(std::move(unblock));}
 {const std::wstring def=L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows Defender";Fix leftovers{9025,L"Defender Policy Leftovers",L"Removes policies that turn Microsoft Defender off. Old antivirus programs and tweak tools often leave them behind.",{},ffs,false,true,true};
  for(auto v:{L"DisableAntiSpyware",L"DisableAntiVirus",L"DisableRoutinelyTakingAction"})leftovers.steps.push_back({StepKind::RegistryDelete,def,v});
  for(auto v:{L"DisableRealtimeMonitoring",L"DisableBehaviorMonitoring",L"DisableOnAccessProtection",L"DisableScanOnRealtimeEnable",L"DisableIOAVProtection"})leftovers.steps.push_back({StepKind::RegistryDelete,def+L"\\Real-Time Protection",v});
  c.push_back(std::move(leftovers));}
 c.push_back({kHijackFix,L"Image Hijack Removal",L"Removes Debugger entries that make Windows open another program in place of the one started (found when you open Review). Debugging tools and Process Explorer use this on purpose.",{},ffs,false,false,true});
 {const std::wstring wl=L"\\Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
  c.push_back({9027,L"Winlogon Shell/Userinit Restore",L"Puts back the Windows defaults for the program that starts the desktop (Shell) and the sign-in program (Userinit), and removes a Shell set for this account only.",
   {{StepKind::RegistrySet,L"HKLM"+wl,L"Shell",0,L"explorer.exe"},{StepKind::RegistrySet,L"HKLM"+wl,L"Userinit",0,windowsDir()+L"\\system32\\userinit.exe,"},{StepKind::RegistryDelete,L"HKCU"+wl,L"Shell"}},ffs,true,false,true});}
 // 0.9.9 Phase C2: network. Proxy and NCSI changes have Undo; the firewall rules are exported before the reset.
 {const std::wstring is=L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",wh=L"\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\Connections";
  c.push_back({9028,L"Proxy Reset",L"Turns off the proxy server and setup script for this account and for Windows services (WinHTTP). Close and reopen browsers afterwards.",
   {{StepKind::RegistrySet,is,L"ProxyEnable",0},{StepKind::RegistryDelete,is,L"ProxyServer"},{StepKind::RegistryDelete,is,L"AutoConfigURL"},
    {StepKind::RegistryDelete,is+L"\\Connections",L"DefaultConnectionSettings"},{StepKind::RegistryDelete,is+L"\\Connections",L"SavedLegacySettings"},
    {StepKind::RegistryDelete,L"HKLM\\SOFTWARE"+wh,L"WinHttpSettings"},{StepKind::RegistryDelete,L"HKLM\\SOFTWARE\\WOW6432Node"+wh,L"WinHttpSettings"}},ffs,false,true,true});}
 {const std::wstring ncsi=L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\NlaSvc\\Parameters\\Internet";
  c.push_back({9029,L"DNS Cache and NCSI Fix",L"Clears the DNS cache and puts back the Windows defaults for the test that decides whether the network icon says No internet.",
   {{StepKind::Command,L"\"%SystemRoot%\\System32\\ipconfig.exe\" /flushdns",L"nothing to undo"},{StepKind::RegistrySet,ncsi,L"EnableActiveProbing",1},
    {StepKind::RegistrySet,ncsi,L"ActiveWebProbeHost",0,L"www.msftconnecttest.com"},{StepKind::RegistrySet,ncsi,L"ActiveWebProbePath",0,L"connecttest.txt"},
    {StepKind::RegistrySet,ncsi,L"ActiveWebProbeContent",0,L"Microsoft Connect Test"},{StepKind::RegistrySet,ncsi,L"ActiveDnsProbeHost",0,L"dns.msftncsi.com"},
    {StepKind::RegistrySet,ncsi,L"ActiveDnsProbeContent",0,L"131.107.255.255"},
    {StepKind::RegistryDelete,L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\NetworkConnectivityStatusIndicator",L"NoActiveProbe"}},ffs,false,true,true});}
 {const std::wstring netsh=L"\"%SystemRoot%\\System32\\netsh.exe\"";
  c.push_back({9030,L"Windows Firewall Reset",L"Saves the current firewall rules to a file, then puts Windows Firewall back to its defaults: rules added by programs or by hand are removed.",
   {{StepKind::SaveCopy,netsh+L" advfirewall export \"%SAVED%\"",L"firewall-before-reset.wfw",0,L"netsh advfirewall import \"%SAVED%\""},
    {StepKind::Command,netsh+L" advfirewall reset",L"",0,L" removes every rule programs or people added (the saved file can be imported)"}},ffs,false,true,true});}
 c.push_back({9031,L"BITS Queue Reset",L"Clears the queue of background downloads (BITS) while the service is stopped. Windows Update and the Store start their downloads again.",
  {stop(L"bits"),{StepKind::FileOp,L"%ProgramData%\\Microsoft\\Network\\Downloader",L"deleteContents"},start(L"bits")},ffs,false,false,true});
 c.push_back({9032,L"Delivery Optimization Cache Clear",L"Deletes the update files Delivery Optimization keeps to share with other PCs. Windows downloads them again when it needs them.",
  {{StepKind::Command,L"\"%SystemRoot%\\System32\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoProfile -NonInteractive -Command Delete-DeliveryOptimizationCache -Force",L"",0,L" deletes the cached update files"}},ffs,false,false,true});
 // 0.9.9 Phase C3: Windows and apps. 9038 gets its steps from a scan; the window does not offer 9041 on a domain PC.
 {const std::wstring ps=L"\"%SystemRoot%\\System32\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoProfile -NonInteractive -Command ",w32=L"\"%SystemRoot%\\System32\\w32tm.exe\"",local=L"%USERPROFILE%\\AppData\\Local";
  c.push_back({9033,L"WMI Repository Repair",L"Checks the WMI repository, where Windows tools and programs read system information, and rebuilds it only if it is damaged.",
   {{StepKind::Command,L"\"%SystemRoot%\\System32\\wbem\\winmgmt.exe\" /salvagerepository",L"",0,L" rebuilds a damaged repository in place"}},ffs,false,false,true});
  c.push_back({9034,L"Microsoft Store Cache Reset",L"Clears the Microsoft Store's cache for this account (wsreset). The Store opens when it is done.",
   {{StepKind::Command,L"\"%SystemRoot%\\System32\\wsreset.exe\"",L"",0,L" clears the Store's cache"}},ffs,false,false,true});
  c.push_back({9035,L"Store App Re-register",L"Registers this account's built-in and Store apps again, which repairs Start, Settings and apps that close at once.",
   {{StepKind::StoreRegister,ps+LR"ps("& {
    $attempted=0; $registered=0; $failed=0; $names=@();
    try { $packages=Get-AppxPackage -ErrorAction Stop } catch { exit 2 };
    foreach ($package in $packages) {
     $attempted++;
     try {
      if (!$package.InstallLocation) { throw 'Missing install location' };
      Add-AppxPackage -DisableDevelopmentMode -Register (Join-Path $package.InstallLocation 'AppXManifest.xml') -ErrorAction Stop;
      $registered++;
     } catch {
      $failed++;
      if ($names.Count -lt 5 -and $package.Name) { $names += $package.Name.Substring(0,[Math]::Min(80,$package.Name.Length)) };
     }
    };
    Write-Output ('WayFix Store: {0} attempted, {1} registered, {2} failed. {3}' -f $attempted,$registered,$failed,($names -join ', '));
    if ($failed) { exit 1 }
   }")ps",L"",0,L" registers the apps again in place"}},ffs,false,false,true});
  c.push_back({9036,L"Windows Search Index Rebuild",L"Deletes the search index while Windows Search is stopped. Windows builds it again, which can take hours.",
   {stop(L"WSearch"),{StepKind::FileOp,L"%ProgramData%\\Microsoft\\Search\\Data\\Applications\\Windows",L"deleteContents"},start(L"WSearch")},ffs,false,false,true});
  c.push_back({9037,L"Icon and Thumbnail Cache Rebuild",L"Deletes this account's icon and thumbnail caches when Windows restarts, before File Explorer opens them. Windows builds them again.",
   {{StepKind::FileOp,local+L"\\Microsoft\\Windows\\Explorer",L"deleteAtRestart",0,L"iconcache_*.db|thumbcache_*.db"},{StepKind::FileOp,local,L"deleteAtRestart",0,L"IconCache.db"}},ffs,true,false,true});
  c.push_back({kProfileFix,L"Temporary Profile Fix",L"Points an account Windows signs in with a temporary profile back at its own profile. The ProfileList key is saved first (found when you open Review).",{},ffs,true,false,true});
  c.push_back({9039,L"Time Sync Fix",L"Registers the Windows Time service again with its defaults, starts it and asks it to sync the clock.",
   {stop(L"w32time"),{StepKind::Command,w32+L" /unregister"},{StepKind::Command,w32+L" /register"},start(L"w32time"),{StepKind::Command,w32+L" /resync /nowait",L"nothing to undo"}},ffs,false,false,true});
  c.push_back({kCrashDumpFix,L"Crash Dump Setup",L"Enables small memory dumps so WayBSOD can check the stop code and drivers.",{},ffs,true,false,true});
  c.push_back({9040,L"Page File Reset",L"Lets Windows manage the paging file size again. Restart Windows to finish.",
   {{StepKind::RegistrySet,L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management",L"PagingFiles",0,L"?:\\pagefile.sys",0,REG_MULTI_SZ}},ffs,true,false,true});
  c.push_back({kGroupPolicyFix,L"Group Policy Cache Reset",L"Renames the local Group Policy folders and applies the empty policy, removing settings tweak tools left behind. Undo renames them back; a restart then applies the old policy again.",
   {{StepKind::FileOp,sys+L"\\GroupPolicy",L"rename",0,L"GroupPolicy.old"},{StepKind::FileOp,sys+L"\\GroupPolicyUsers",L"rename",0,L"GroupPolicyUsers.old"},{StepKind::Command,L"\"%SystemRoot%\\System32\\gpupdate.exe\" /force",L"nothing to undo"}},ffs,false,false,true});}
 // 0.9.9 Phase C4: devices. 9042 removes only the disconnected devices ticked when Review opens.
 c.push_back({kGhostFix,L"Ghost Device Cleanup",L"Removes devices Windows remembers but that are no longer connected: only the ones you tick when Review opens. Windows adds a device again when it is connected.",{},ffs,false,false,true});
 c.push_back({9043,L"Bluetooth Service Reset",L"Sets the Bluetooth services back to start when needed and restarts the Bluetooth Support Service.",
  {{StepKind::ServiceStartType,L"bthserv",L"",SERVICE_DEMAND_START},{StepKind::ServiceStartType,L"BTAGService",L"",SERVICE_DEMAND_START},stop(L"bthserv"),start(L"bthserv")},ffs,false,false,true});
 c.push_back({9044,L"Audio Services Restart",L"Sets the Windows audio services back to start automatically and restarts them.",
  {{StepKind::ServiceStartType,L"AudioEndpointBuilder",L"",SERVICE_AUTO_START},{StepKind::ServiceStartType,L"Audiosrv",L"",SERVICE_AUTO_START},stop(L"Audiosrv"),stop(L"AudioEndpointBuilder"),start(L"AudioEndpointBuilder"),start(L"Audiosrv")},ffs,false,false,true});
 {const std::wstring cs=L"\\Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\",pol=L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\AppPrivacy";
  Fix privacy{9045,L"Camera and Microphone Privacy Reset",L"Allows the camera and microphone again for this PC and this account, and removes policies that block apps from using them. Each app's own switch stays as it is.",{},ffs,false,true,true};
  for(auto dev:{L"webcam",L"microphone"}){privacy.steps.push_back({StepKind::RegistrySet,L"HKLM"+cs+dev,L"Value",0,L"Allow"});privacy.steps.push_back({StepKind::RegistrySet,L"HKCU"+cs+dev,L"Value",0,L"Allow"});
   privacy.steps.push_back({StepKind::RegistrySet,L"HKCU"+cs+dev+L"\\NonPackaged",L"Value",0,L"Allow"});}
  for(auto v:{L"LetAppsAccessCamera",L"LetAppsAccessMicrophone"})privacy.steps.push_back({StepKind::RegistryDelete,pol,v});
  c.push_back(std::move(privacy));}
 c.push_back({9017,L"Windows Installer (MSI) Fix",L"Re-registers Windows Installer and sets it to Manual.",{stop(L"msiserver"),{StepKind::Command,L"\"%SystemRoot%\\System32\\msiexec.exe\" /unreg"},{StepKind::Command,L"\"%SystemRoot%\\System32\\msiexec.exe\" /regserver"},{StepKind::ServiceStartType,L"msiserver",L"",SERVICE_DEMAND_START}},ffs});
 return c;}
inline const std::vector<Fix>& catalog(){static const std::vector<Fix> c=buildCatalog();return c;}

// ---- 9006: dynamic filter-driver scan ----
// Reads the registry at call time. Each affected UpperFilters/LowerFilters value gets one RegistrySet that rewrites the list without the names that have
// no Services key (case ignored; autocheck is a built-in name and is kept), so the old value is journaled. A failed scan reports nothing rather than guessing.
inline bool notFound(DWORD e){return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND;}
struct FilterScan{DWORD error=0;std::vector<Step> steps;};
inline Step checkedMultiSz(const std::wstring& key,const std::wstring& name,const std::vector<std::wstring>& names,const Val* old){
 Step step{StepKind::RegistrySet,key,name,0,L"",0,REG_MULTI_SZ};
 step.multiBytes=multiSzVal(names).bytes;
 if(old)step.expectedMultiBytes=old->bytes;
 return step;
}
inline FilterScan scanFilters(){
 FilterScan result;
 const std::wstring cls=L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Class",svcs=L"HKLM\\SYSTEM\\CurrentControlSet\\Services";
 auto lower=[](std::wstring s){for(auto&c:s)c=wchar_t(towlower(c));return s;};
 std::vector<std::wstring> classes,services;
 DWORD error=FIX_SYS_REG_SUBKEYS(cls,classes);
 if(!error)error=FIX_SYS_REG_SUBKEYS(svcs,services);
 if(error)return {error,{}};
 std::set<std::wstring> known;
 for(auto&s:services)known.insert(lower(s));
 for(auto&k:classes)for(auto name:{L"UpperFilters",L"LowerFilters"}){
  const auto key=cls+L"\\"+k;Val v;error=FIX_SYS_REG_GET(key,name,v);
  if(notFound(error))continue;
  if(error||!validMultiSz(v))return {error?error:DWORD(ERROR_INVALID_DATA),{}};
  const auto names=multiSzNames(v);std::vector<std::wstring> kept;
  for(auto&n:names)if(known.count(lower(n))||lower(n)==L"autocheck")kept.push_back(n);
  if(kept.size()!=names.size())result.steps.push_back(checkedMultiSz(key,name,kept,&v));
 }
 return result;
}
inline std::vector<Step> filterSteps(){return scanFilters().steps;}
inline std::wstring couldNotCheck(DWORD error){return L"Could not check (Windows error "+std::to_wstring(error)+L").";}
// A copy of the row for an id (empty if unknown); 9006 comes back with its steps from a fresh scan.
inline std::optional<Fix> findFix(unsigned id){for(auto&f:catalog())if(f.id==id){Fix r=f;if(id==9006){auto result=scanFilters();r.steps=std::move(result.steps);if(result.error)r.scanNotice=couldNotCheck(result.error);}return r;}return std::nullopt;}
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
inline bool permanent(const Step&s){return s.kind==StepKind::StoreRegister||(s.kind==StepKind::Command&&s.value!=L"nothing to undo")||s.kind==StepKind::SystemFileRepair||(s.kind==StepKind::FileOp&&(s.value==L"deleteContents"||s.value==L"delete"||s.value==L"deleteAtRestart"));}
// options: the chosen optional steps (default all); a step whose option is not chosen never runs, so it cannot make the fix permanent.
// Scanned fixes whose scan yields commands (bcdedit, reg.exe) cannot be undone, though their steps are empty until Review.
inline bool undoable(const Fix&f,unsigned options=~0u){if(f.id==kSafeModeFix||f.id==kProfileFix||f.id==kGhostFix)return false;for(auto&s:f.steps)if((s.option==0||(options&(1u<<(s.option-1)))!=0)&&permanent(s))return false;return true;}
inline std::wstring startName(DWORD d){switch(d){case 0:return L"Boot";case 1:return L"System";case 2:return L"Automatic";case 3:return L"Manual";case 4:return L"Disabled";}return std::to_wstring(d);}
inline Val stepVal(const Step&s){if(s.regType==REG_EXPAND_SZ)return {REG_EXPAND_SZ,szVal(s.extra).bytes};if(s.multiBytes)return {REG_MULTI_SZ,*s.multiBytes};return s.regType==REG_MULTI_SZ?multiSzVal(s.extra.empty()?std::vector<std::wstring>{}:split(s.extra)):s.extra.empty()?dwordVal(s.data):szVal(s.extra);}
// The first leaf under dir (ends with '\') that is free: leaf, then leaf-2, leaf-3 ... Nothing is ever overwritten.
inline std::wstring freeName(const std::wstring&dir,const std::wstring&leaf){std::wstring n=leaf;for(int i=2;FIX_SYS_FILE_EXISTS(dir+n);++i)n=leaf+L"-"+std::to_wstring(i);return n;}
inline std::wstring renameTo(const Step&s){const auto t=nativePath(expand(s.target),isWow64());return t.substr(0,t.rfind(L'\\')+1)+freeName(t.substr(0,t.rfind(L'\\')+1),s.extra);} // native path the rename will use
// FileOp copy destination (expanded, not mapped); data bit 2 = take the first free name.
inline std::wstring copyTo(const Step&s){const auto e=expand(s.extra);if(!(s.data&2))return e;const auto dir=e.substr(0,e.rfind(L'\\')+1);return dir+freeName(nativePath(dir,isWow64()),e.substr(dir.size()));}
inline std::wstring describe(const Step&s){
 switch(s.kind){
 case StepKind::RegistrySet:return L"Set "+s.target+L"\\"+(s.value.empty()?L"(Default)":s.value)+L" = "+(s.regType==REG_MULTI_SZ?valText(stepVal(s),s.value==L"PagingFiles"):s.extra.empty()?std::to_wstring(s.data):s.extra);
 case StepKind::RegistryDelete:return L"Delete "+s.target+(s.value.empty()?L"":L"\\"+s.value);
 case StepKind::ServiceStartType:{DWORD cur=0;const DWORD e=FIX_SYS_SVC_GET(s.target,cur);return L"Service "+s.target+L": start type "+(e?L"not installed":startName(cur))+L" -> "+startName(s.data);}
 case StepKind::ServiceControl:return (s.value==L"start"?L"Start service ":L"Stop service ")+s.target;
 case StepKind::ProfileGuard:return L"Verify that Windows is using a temporary profile for this account";
 case StepKind::StoreRegister:return L"Register the Windows Store apps for this account";
 case StepKind::Command:return L"Run: "+expand(s.target);
 case StepKind::SaveCopy:return L"Save a copy first ("+s.value+L", kept with this run's Undo)";
 case StepKind::SystemFileRepair:return L"Repair Windows files (DISM RestoreHealth, then SFC /scannow)"; // the same text always: the review is built on another thread than repair::target is set on
 case StepKind::FileAttributes:return L"Attributes of "+expand(s.target)+L": "+s.value; // paths are shown expanded, as they will run
 case StepKind::FileOp:
  if(s.value==L"rename"){const auto to=renameTo(s);return L"Rename "+expand(s.target)+L" to "+to.substr(to.rfind(L'\\')+1);}
  if(s.value==L"write")return L"Write file "+expand(s.target);
  if(s.value==L"copy"){if((s.data&1)&&!FIX_SYS_FILE_EXISTS(nativePath(expand(s.target),isWow64())))return L"Skip the copy of "+expand(s.target)+L" (the file is missing)";return L"Copy "+expand(s.target)+L" to "+copyTo(s);}
  if(s.value==L"deleteContents")return L"Delete everything inside "+expand(s.target);
  if(s.value==L"deleteAtRestart")return L"Delete "+s.extra+L" in "+expand(s.target)+L" when Windows restarts";
  return L"Delete files "+s.extra+L" if present in "+expand(s.target);}
 return L"";}
// Compare the opened item's normalized DOS path, never the enumerated pathname used to open it.
inline bool attributeInside(std::wstring path,std::wstring root){auto plain=[](std::wstring p){if(p.compare(0,8,L"\\\\?\\UNC\\")==0)p=L"\\\\"+p.substr(8);else if(p.compare(0,4,L"\\\\?\\")==0)p.erase(0,4);while(p.size()>3&&p.back()==L'\\')p.pop_back();return p;};path=plain(path);root=plain(root);
 return !root.empty()&&path.size()>root.size()+1&&_wcsnicmp(path.c_str(),root.c_str(),root.size())==0&&path[root.size()]==L'\\';}
// Check the identity and affected bits on the same handle used for the write.
inline DWORD checkAttributeHandle(HANDLE h,const std::wstring& root){
 std::wstring final;
 const auto error=FIX_SYS_ATTR_FINAL(h,final);
 return error?error:attributeInside(final,root)?0:ERROR_REPARSE_POINT_ENCOUNTERED;
}
#ifdef WINDOWS_FIXES_INERT
inline DWORD setAttributes(const std::wstring& path,DWORD attrs,const std::wstring& root){
 const HANDLE h=FIX_SYS_ATTR_OPEN(path);if(h==INVALID_HANDLE_VALUE)return GetLastError();
 DWORD error=checkAttributeHandle(h,root);
 if(!error)error=FIX_SYS_ATTR_WRITE(h,attrs);
 FIX_SYS_ATTR_CLOSE(h);return error;
}
#endif
inline DWORD attributeState(const std::wstring& path,const std::wstring& root,wayfix_undo::Attribute& item,
                           DWORD clear=0,bool update=false,bool undo=false,bool verify=false){
 const HANDLE h=FIX_SYS_ATTR_OPEN(path);
 if(h==INVALID_HANDLE_VALUE)return GetLastError();
 BY_HANDLE_FILE_INFORMATION info{};
 DWORD error=checkAttributeHandle(h,root);
 if(!error)error=FIX_SYS_NS::attrInfo(h,info);
 if(!error){
  const DWORD current=info.dwFileAttributes;
  if(verify||update){
   const DWORD expected=undo||!update?item.after:item.before;
   if(!sys::sameFile(info,item.version)||(current&item.mask)!=(expected&item.mask))error=ERROR_REVISION_MISMATCH;
   else if(update){
    DWORD next=(current&~(item.mask|FILE_ATTRIBUTE_NORMAL))|((undo?item.before:item.after)&item.mask);
    if(!next)next=FILE_ATTRIBUTE_NORMAL;
    error=FIX_SYS_ATTR_WRITE(h,next);
   }
  }else item={path,current,current&~clear,current&clear,info};
 }
 FIX_SYS_ATTR_CLOSE(h);return error;
}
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
 if(!chosen.empty()&&(chosen.size()!=1||chosen.front()->id!=kCrashDumpFix))out=L"Applies to Windows account: "+accountName()+L"\r\n\r\n";
 for(auto f:chosen){out+=std::wstring(f->name)+L"\r\n";const Step*stuck=nullptr;
  if(f->id==kCrashDumpFix&&f->steps.empty()){out+=L"  "+f->scanNotice+L"\r\n  No changes.\r\n\r\n";continue;}
  if(!f->scanNotice.empty())out+=L"  "+f->scanNotice+L"\r\n";
  if(f->id==kCrashDumpFix){
   for(const auto& step:f->steps)out+=L"  "+step.value+L" = "+valText(stepVal(step))+(step.regType==REG_EXPAND_SZ?L" (REG_EXPAND_SZ)\r\n":L" (REG_DWORD)\r\n");
   out+=L"\r\n";continue;
  }
  if(f->id==9006&&f->steps.empty()){if(f->scanNotice.empty())out+=L"  All driver classes have valid upper and lower filters.\r\n";out+=L"\r\n";continue;}
  if(f->id==kProfileFix&&f->steps.empty()){if(f->scanNotice.empty())out+=L"  No active temporary profile could be verified.\r\n";out+=L"\r\n";continue;}
  if(f->id==kGhostFix&&f->steps.empty()){out+=L"  No disconnected device was ticked, so nothing is removed.\r\n\r\n";continue;}
  for(auto&s:f->steps){if(!runs(s,options))continue;out+=L"  "+describe(s);
   if(s.kind==StepKind::RegistrySet){Val v;out+=FIX_SYS_REG_GET(s.target,s.value,v)==0?L" (now: "+valText(v,s.value==L"PagingFiles")+L")":L" (not set now)";}
   DWORD readErr=0;std::vector<Item> hit;if(s.kind==StepKind::FileAttributes){hit=affected(s,&readErr);out+=L" ("+std::to_wstring(hit.size())+(hit.size()==1?L" item)":L" items)");}
   if(permanent(s))out+=L" (cannot be undone)";
   out+=L"\r\n";if(!stuck&&permanent(s))stuck=&s;
   if(s.kind==StepKind::ServiceControl&&s.value==L"stop"){DWORD st=0;std::vector<std::wstring> deps;if(FIX_SYS_SVC_STATE(s.target,st)==0&&st==SERVICE_RUNNING&&FIX_SYS_SVC_DEPENDENTS(s.target,deps)==0&&!deps.empty()){std::wstring n;for(auto&d:deps)n+=(n.empty()?L"":L", ")+d;
    out+=L"    Warning: running services depend on "+s.target+L" ("+n+L"), so this step will fail until they are stopped.\r\n";}}
   if(s.kind==StepKind::FileAttributes){const size_t shown=(std::min)(hit.size(),cap-listed);for(size_t i=0;i<shown;++i)out+=L"    "+hit[i].path+L"\r\n";listed+=shown;
    if(hit.size()>shown)out+=L"    ... and "+std::to_wstring(hit.size()-shown)+L" more\r\n";if(readErr==ERROR_REPARSE_POINT_ENCOUNTERED)out+=L"    Skipped: this folder is a link or redirected, so it is not changed.\r\n";else if(readErr==ERROR_INVALID_PARAMETER)out+=L"    Skipped: this is not a safe folder path, so it is not changed.\r\n";else if(readErr)out+=L"    Some folders could not be read.\r\n";}}
  out+=stuck?L"  Can be undone: no - "+describe(*stuck)+(stuck->kind==StepKind::Command&&!stuck->extra.empty()?stuck->extra.c_str():stuck->kind==StepKind::Command?L" rewrites Windows settings in place":L" deletes files permanently")+L"\r\n\r\n":L"  Can be undone: yes\r\n\r\n";}
 return out;}

// ---- Check this PC (read-only; nothing is changed) ----
// Problem: something this fix repairs is broken now, so the fix is suggested. Warning: worth a look, not suggested.
// Unknown: the fix is a reset with no state to read (TCP/IP, Winsock, catroot2, spooler queue), so it only runs if needed.
// Conservative on purpose: a service counts only when it is Disabled where Windows expects it to start; a different
// Automatic/Manual choice is often a technician's own and is not flagged.
enum class Health{Unknown,Healthy,Warning,Problem};
struct Check{Health health=Health::Unknown;std::wstring why;};
inline bool stringValue(DWORD t){return t==REG_SZ||t==REG_EXPAND_SZ;}
// Safe Mode elements of this Windows' boot entry ("safeboot", "safebootalternateshell"); false when bcdedit cannot be read.
// bcdedit's element names are not translated.
inline std::wstring bcdedit(){return L"\"%SystemRoot%\\System32\\bcdedit.exe\"";}
inline bool safeBoot(std::vector<std::wstring>&found){const RunResult r=FIX_SYS_NS::readCommand(nativePath(expand(bcdedit()),isWow64())+L" /enum {current}");if(!r.started||r.code)return false;
 size_t at=0;const auto&t=r.output;while(at<t.size()){size_t end=t.find(L'\n',at);if(end==std::wstring::npos)end=t.size();std::wstring line=t.substr(at,end-at);at=end+1;
  const size_t sp=line.find_first_of(L" \t");const auto name=line.substr(0,sp);if(name==L"safeboot"||name==L"safebootalternateshell")found.push_back(name);}
 return true;}
// Debugger values under Image File Execution Options (both registry views): Windows starts that program instead.
inline std::vector<std::pair<std::wstring,std::wstring>> hijacks(){std::vector<std::pair<std::wstring,std::wstring>> out; // key, program it starts instead
 for(auto root:{L"HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options",L"HKLM\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options"}){
  std::vector<std::wstring> names;if(FIX_SYS_REG_SUBKEYS(root,names))continue;
  for(auto&n:names){Val v;const auto key=std::wstring(root)+L"\\"+n;if(FIX_SYS_REG_GET(key,L"Debugger",v)||!stringValue(v.type)||valText(v).empty())continue;out.push_back({key,valText(v)});}}
 return out;}
// The steps of a fix that are found by a scan when Review opens (Run uses exactly what Review showed).
inline std::wstring profileList(){return L"HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList";}
inline bool bakKey(const std::wstring&n){return n.size()>4&&_wcsicmp(n.c_str()+n.size()-4,L".bak")==0;} // Windows renamed the account's key when its profile failed to load
inline std::wstring profilePath(const std::wstring& key){
 Val v;
 if(FIX_SYS_REG_GET(key,L"ProfileImagePath",v)||!stringValue(v.type)||v.bytes.size()%sizeof(wchar_t)||v.bytes.size()<sizeof(wchar_t))return {};
 std::wstring path(v.bytes.size()/sizeof(wchar_t),L'\0');memcpy(path.data(),v.bytes.data(),v.bytes.size());
 if(path.back()!=L'\0'||path.find(L'\0')!=path.size()-1)return {};
 path.pop_back();
 constexpr wchar_t root[]=L"%SystemDrive%";
 if(v.type==REG_EXPAND_SZ&&_wcsnicmp(path.c_str(),root,wcslen(root))==0)path.replace(0,wcslen(root),windowsDir().substr(0,2));
 return safeDir(path)&&path[1]==L':'&&path.find(L'%')==path.npos?path:std::wstring{};
}
inline std::optional<Step> verifiedProfile(const std::wstring& backup,const std::wstring& sid){
 if(sid.empty()||!bakKey(backup)||_wcsicmp(backup.substr(0,backup.size()-4).c_str(),sid.c_str()))return {};
 const auto pl=profileList()+L"\\";
 const auto active=profilePath(pl+sid),original=profilePath(pl+backup);
 if(active.empty()||original.empty()||!report_privacy::samePath(active,FIX_SYS_ANCHOR(profileDir))||
    report_privacy::samePath(active,original)||!FIX_SYS_NS::plainProfile(active)||!FIX_SYS_NS::plainProfile(original))return {};
 return Step{StepKind::ProfileGuard,backup,active,0,original};
}
inline std::wstring profileNotice(const std::vector<std::wstring>& names,size_t verified){
 const auto backups=std::count_if(names.begin(),names.end(),bakKey);
 return size_t(backups)>verified?L"Some profile backups could not be verified as active temporary profiles. Those accounts will be left alone.":L"";
}
// Ghost Device Cleanup: instance IDs the technician ticked when Review opened (set on the window's thread before the review starts).
inline std::vector<std::wstring>&ghostPicks(){static std::vector<std::wstring> v;return v;}
inline const std::wstring crashKey=std::wstring(offline::currentSetKey)+crash_dump::key;
inline const std::wstring pagingKey=std::wstring(offline::currentSetKey)+crash_dump::memory;
inline bool dumpTarget(){
 const auto& s=offline::state();
 if(s.suspended)return false;
 if(!s.on)return !job_findings::detail::winPE();
 if(s.controlSet.empty()||s.identity.empty()||s.identity!=offline::installationIdentity(s.windows))return false;
 const auto root=L"HKLM\\"+s.systemMount;
 Val current;
 return !FIX_SYS_NS::regGet(root+L"\\Select",L"Current",current)&&current.type==REG_DWORD&&
  current.bytes==dwordVal(wcstoul(s.controlSet.c_str()+10,nullptr,10)).bytes&&offline::controlSetExists(root+L"\\"+s.controlSet);
}
inline crash_dump::Snapshot dumpSnapshot(){
 crash_dump::Snapshot data;
 if(!dumpTarget())return data;
 const auto& state=offline::state();
 data.offline=state.on;
 data.windows=data.offline?state.windows:windowsDir();
 data.identity=data.offline?state.identity+L"|"+state.systemMount+L"|"+state.controlSet:L"live";
 for(size_t i=0;i<crash_dump::Count;++i){
  Val v;auto& item=data.values[i];
  item.error=FIX_SYS_REG_GET(i==crash_dump::Paging?pagingKey:crashKey,crash_dump::names[i],v);
  if(!item.error){item.type=v.type;item.bytes=std::move(v.bytes);}
 }
 return data;
}
#ifdef WINDOWS_FIXES_INERT
inline crash_dump::Capacity fakeCapacity;
#endif
inline crash_dump::Assessment dumpAssessment(const crash_dump::Snapshot& data,bool justApplied=false){
#ifdef WINDOWS_FIXES_INERT
 return crash_dump::assess(data,[](const auto&,const auto&){return fakeCapacity;},justApplied);
#else
 return crash_dump::assess(data,crash_dump::liveCapacity,justApplied);
#endif
}
inline std::vector<Step> dumpPlan(std::wstring* notice){
 auto data=dumpSnapshot();
 const auto a=dumpAssessment(data);
 if(notice){
  *notice=L"Windows installation: "+data.windows+L"\r\n  "+a.details();
  if(a.repair)*notice+=std::wstring(L"\r\n  New setting: Small memory dump. Paging and other recovery settings stay unchanged.\r\n  ")+
   (data.offline?L"Undo is available until Waymark PE restarts.":L"Saved Undo is available for up to 30 days.");
 }
 if(!a.repair)return {};
 std::vector<Step> steps;
 // Set the destination first. A failed directory write must leave collection off.
 if(a.addDirectory){
  Step dir{StepKind::RegistrySet,crashKey,L"MinidumpDir",0,crash_dump::standard,0,REG_EXPAND_SZ};
  dir.dumpBefore=data;
  steps.push_back(dir);
  data.values[crash_dump::Mini]={0,REG_EXPAND_SZ,stepVal(dir).bytes};
 }
 Step enable{StepKind::RegistrySet,crashKey,L"CrashDumpEnabled",3};
 enable.dumpBefore=std::move(data);
 steps.push_back(std::move(enable));
 return steps;
}
inline bool scanned(unsigned id){return id==kCrashDumpFix||id==kFilterFix||id==kSafeModeFix||id==kCheckDiskFix||id==kHijackFix||id==kProfileFix||id==kGhostFix;}
// Shown in the window and counted on Home: not in Waymark PE when hidden there, and Group Policy Cache Reset not on a domain PC.
// Works on an installed Windows from Waymark PE: only registry changes under the two mapped roots, the scans that read only those, and System File Repair.
inline bool offlineCapable(const Fix&f){if(f.id==kCrashDumpFix)return dumpTarget();if(f.id==kFilterFix||f.id==kHijackFix||f.id==kSystemFileRepair)return true;
 return !f.steps.empty()&&std::all_of(f.steps.begin(),f.steps.end(),[](const Step&s){return (s.kind==StepKind::RegistrySet||s.kind==StepKind::RegistryDelete)&&(offline::starts(s.target,L"HKLM\\SYSTEM\\CurrentControlSet")||offline::starts(s.target,L"HKLM\\SOFTWARE"));});}
inline bool offered(const Fix&f,bool pe=job_findings::detail::winPE()){if(f.steps.empty()&&!scanned(f.id))return false;if(pe&&offline::state().on)return offlineCapable(f);
 return !(f.hideInPe&&pe)&&!(f.id==kGroupPolicyFix&&FIX_SYS_DOMAIN());}
inline std::vector<Step> scan(unsigned id,std::wstring* notice=nullptr,const std::vector<std::wstring>* selectedGhosts=nullptr){std::vector<Step> out;
 if(id==kCrashDumpFix)return dumpPlan(notice);
 if(id==kFilterFix){auto result=scanFilters();if(notice&&result.error)*notice=couldNotCheck(result.error);return std::move(result.steps);}
 if(id==kSafeModeFix){
  std::vector<std::wstring> found;
  if(safeBoot(found))for(auto&n:found)out.push_back({StepKind::Command,bcdedit()+L" /deletevalue {current} "+n});
  else if(notice)*notice=L"Could not check the Windows boot entry.";
  return out;}
 if(id==kHijackFix){for(auto&h:hijacks())out.push_back({StepKind::RegistryDelete,h.first,L"Debugger"});return out;}
 if(id==kGhostFix){const auto now=FIX_SYS_GHOSTS(); // a ticked device that is connected again (or gone) is skipped
  for(auto&p:selectedGhosts?*selectedGhosts:ghostPicks())for(auto&g:now)if(_wcsicmp(g.id.c_str(),p.c_str())==0){out.push_back({StepKind::Command,L"\"%SystemRoot%\\System32\\pnputil.exe\" /remove-device \""+g.id+L"\"",L"",0,L" removes the device's entry (Windows adds it again when the device is connected)"});break;}
  return out;}
 if(id==kProfileFix){const auto pl=profileList();std::vector<std::wstring> names;const DWORD error=FIX_SYS_REG_SUBKEYS(pl,names);if(error){if(notice)*notice=couldNotCheck(error);return out;}
  const std::wstring reg=L"\"%SystemRoot%\\System32\\reg.exe\"",why=L" (the saved ProfileList can be imported with reg import)";const auto key=[&](const std::wstring&n){return L" \""+pl+L"\\"+n+L"\"";};
  size_t verified=0;const auto sid=FIX_SYS_NS::temporaryProfileSid();
  for(auto&n:names){auto guard=verifiedProfile(n,sid);if(!guard)continue;++verified;
   if(out.empty())out.push_back({StepKind::SaveCopy,reg+L" export \""+pl+L"\" \"%SAVED%\" /y",L"ProfileList.reg",0,L"reg import \"%SAVED%\""});
   out.push_back(std::move(*guard));
   // copy over the temporary key first and remove .bak last: a failed step stops the fix with the account's key still there
   out.push_back({StepKind::Command,reg+L" copy"+key(n)+key(sid)+L" /s /f",L"",0,why});
   for(auto v:{L"State",L"RefCount"})out.push_back({StepKind::Command,reg+L" add"+key(sid)+L" /v "+v+L" /t REG_DWORD /d 0 /f",L"",0,why});
   out.push_back({StepKind::Command,reg+L" delete"+key(n)+L" /f",L"",0,why});}
  if(notice){*notice=profileNotice(names,verified);}
  return out;}
 if(id==kCheckDiskFix){ // BootExecute keeps its other entries (antivirus boot scans): the check goes in front of "autocheck autochk *"
  const std::wstring key=L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager",want=L"autocheck autochk /p \\??\\"+windowsDir().substr(0,2);
  Val v;const DWORD e=FIX_SYS_REG_GET(key,L"BootExecute",v);if((e&&!notFound(e))||(!e&&!validMultiSz(v))){if(notice)*notice=couldNotCheck(e?e:DWORD(ERROR_INVALID_DATA));return out;}
  auto list=e?std::vector<std::wstring>{L"autocheck autochk *"}:multiSzNames(v);
  for(auto&n:list)if(_wcsicmp(n.c_str(),want.c_str())==0)return out; // already asked for
  auto star=std::find_if(list.begin(),list.end(),[](const std::wstring&n){return _wcsicmp(n.c_str(),L"autocheck autochk *")==0;});list.insert(star,want);
  out.push_back(checkedMultiSz(key,L"BootExecute",list,e?nullptr:&v));}
 return out;}
// File types whose opening this account overrides on its own (an Explorer UserChoice, or HKCU Classes naming another type). File Association Fix
// leaves these alone and says so: they are Windows-protected, may be the technician's or user's own choice, and Undo could not restore them.
inline std::vector<std::wstring> userOverrides(){std::vector<std::wstring> out;
 for(const wchar_t*e:{L"com",L"exe",L"bat",L"pif",L"scr",L"reg"}){const std::wstring ext=e;std::vector<std::wstring> names;Val v;
  const bool choice=FIX_SYS_REG_NAMES(L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\."+ext+L"\\UserChoice",names)==0;
  const bool classes=FIX_SYS_REG_GET(L"HKCU\\Software\\Classes\\."+ext,L"",v)==0&&!(stringValue(v.type)&&_wcsicmp(valText(v).c_str(),(ext+L"file").c_str())==0);
  if(choice||classes)out.push_back(L"."+ext);}
 return out;}
inline bool matchesReview(const Fix& f){
 if(!scanned(f.id))return true;
 const auto now=scan(f.id);
 return now.size()==f.steps.size()&&std::equal(now.begin(),now.end(),f.steps.begin(),[](const Step& a,const Step& b){
  return a.kind==b.kind&&a.target==b.target&&a.value==b.value&&a.data==b.data&&a.extra==b.extra&&
   a.option==b.option&&a.regType==b.regType&&a.multiBytes==b.multiBytes&&a.expectedMultiBytes==b.expectedMultiBytes&&a.dumpBefore==b.dumpBefore;
 });
}
inline std::wstring overrideText(const std::vector<std::wstring>&exts){std::wstring list;for(auto&e:exts)list+=(list.empty()?L"":L", ")+e;
 return L"This Windows account has its own setting for how "+list+L" files open, which overrides the repair. Change it in Settings > Apps > Default apps if it is wrong.";}
inline Check checkFixAs(const Fix&f);
// When an administrator elevated WayFix for a standard user, HKCU is the administrator's: the user's own settings are
// neither read nor changed. Empty when WayFix runs as the account at the screen.
inline std::wstring otherAccount(){const auto screen=FIX_SYS_CONSOLE_USER(),own=FIX_SYS_OWN_USER();
 return !screen.empty()&&!own.empty()&&_wcsicmp(screen.c_str(),own.c_str())!=0?L"Changes for this account apply to "+own+L", the account WayFix runs as, not to "+screen+L". To fix "+screen+L"'s own settings, run WayFix while signed in as "+screen+L".":std::wstring();}
// The fix changes the settings or files of the account WayFix runs as (HKCU, the profile folders, or the Store apps).
inline bool perAccount(const Fix&f){return f.id==9034||f.id==9035||std::any_of(f.steps.begin(),f.steps.end(),[](const Step&s){
 for(auto p:{L"HKCU\\",L"%USERPROFILE%",L"%APPDATA%",L"%DESKTOP%"})if(s.target.rfind(p,0)==0)return true;return false;});}
// On a domain PC a policy is often the administrators' own: a policy fix only warns there.
inline Check checkFix(const Fix&f){Check c=checkFixAs(f);
 if(f.policy&&c.health==Health::Problem&&FIX_SYS_DOMAIN()){c.health=Health::Warning;c.why=L"This PC is in a domain, so its administrators may have set this on purpose: "+c.why;}
 if(c.health!=Health::Problem&&perAccount(f)){const auto other=otherAccount();if(!other.empty()){c.health=Health::Warning;c.why=other+(c.why.empty()?L"":L" "+c.why);}} // never a false "OK"
 return c;}
inline Check checkFixAs(const Fix&f){Check c;
 if(f.id==9019||f.id==kCheckDiskFix)return c;
 if(f.id==9021){Val v;if(FIX_SYS_REG_GET(f.steps[0].target,f.steps[0].value,v))return c;const bool on=valText(v)!=L"0";c.health=on?Health::Warning:Health::Healthy;
  if(on)c.why=L"Fast Startup is on. Shut down then keeps drivers and some problems; turn it off when a restart fixes a problem but shutting down does not.";return c;}
 if(f.id==kSafeModeFix){std::vector<std::wstring> found;if(!safeBoot(found))return c;c.health=found.empty()?Health::Healthy:Health::Problem;if(!found.empty())c.why=L"Windows is set to start in Safe Mode every time.";return c;}
 if(f.id==kHijackFix){const auto h=hijacks();c.health=h.empty()?Health::Healthy:Health::Warning;
  for(size_t i=0;i<h.size()&&i<5;++i)c.why+=(i?L", ":L"")+h[i].first.substr(h[i].first.rfind(L'\\')+1)+L" opens "+h[i].second;
  if(!h.empty())c.why=L"Windows starts another program instead: "+c.why+(h.size()>5?L" and "+std::to_wstring(h.size()-5)+L" more":L"")+L". Debugging tools set this on purpose; malware does too.";return c;}
 if(f.id==9028){std::wstring found;Val v;const auto&is=f.steps[0].target; // a proxy is often set on purpose (work, school): worth a look, never suggested
  if(!FIX_SYS_REG_GET(is,L"ProxyEnable",v)&&valText(v)!=L"0"){Val s;found=L"this account uses the proxy server "+(FIX_SYS_REG_GET(is,L"ProxyServer",s)?std::wstring(L"(none named)"):valText(s));}
  if(!FIX_SYS_REG_GET(is,L"AutoConfigURL",v)&&!valText(v).empty())found+=(found.empty()?L"":L"; ")+std::wstring(L"this account uses the setup script ")+valText(v);
  for(size_t i=5;i<7;++i){Val w;if(FIX_SYS_REG_GET(f.steps[i].target,L"WinHttpSettings",w)||w.bytes.size()<16||!(w.bytes[8]&2))continue; // size, version, flags (2: proxy), name length, name
   DWORD n=0;memcpy(&n,w.bytes.data()+12,4);const std::string name=w.bytes.substr(16,n);found+=(found.empty()?L"":L"; ")+std::wstring(L"Windows services use the proxy server ")+std::wstring(name.begin(),name.end());break;}
  c.health=found.empty()?Health::Healthy:Health::Warning;if(!found.empty())c.why=L"A proxy is set: "+found+L". Work and school networks often need one on purpose.";return c;}
 if(f.id==9030){const std::wstring fp=L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\SharedAccess\\Parameters\\FirewallPolicy\\";std::wstring off; // rules cannot be judged: on stays "Not checked"
  for(auto p:{std::pair{L"DomainProfile",L"domain"},std::pair{L"StandardProfile",L"private"},std::pair{L"PublicProfile",L"public"}}){Val v;if(!FIX_SYS_REG_GET(fp+p.first,L"EnableFirewall",v)&&valText(v)==L"0")off+=(off.empty()?L"":L", ")+std::wstring(p.second);}
  if(!off.empty()){c.health=Health::Warning;c.why=L"Windows Firewall is off for "+off+L" networks. When another security program runs its own firewall, this is on purpose.";}return c;}
 if(f.id==kGhostFix){const auto n=FIX_SYS_GHOSTS().size();if(n)c.why=L"Windows remembers "+std::to_wstring(n)+(n==1?L" device that is not connected.":L" devices that are not connected.");return c;}
 if(f.id==9033){const RunResult r=FIX_SYS_NS::readCommand(nativePath(expand(L"\"%SystemRoot%\\System32\\wbem\\winmgmt.exe\" /verifyrepository"),isWow64()));if(!r.started||r.code==ERROR_TIMEOUT)return {Health::Unknown,L"Could not check the WMI repository."};
  c.health=r.code?Health::Problem:Health::Healthy;if(r.code)c.why=L"winmgmt /verifyrepository says the WMI repository is not consistent.";return c;}
 if(f.id==kProfileFix){
  std::wstring notice;const auto steps=scan(kProfileFix,&notice);
  if(!steps.empty())return {Health::Warning,L"Windows is using a temporary profile for the WayFix account. "+notice};
  if(!notice.empty())return {notice.rfind(L"Could not check",0)==0?Health::Unknown:Health::Warning,notice};
  return {Health::Healthy,L""};
 }
 if(f.id==kCrashDumpFix){
  const auto a=dumpAssessment(dumpSnapshot());
  c.health=a.mode==MAXDWORD?Health::Unknown:a.repair?Health::Problem:a.warning?Health::Warning:Health::Healthy;
  c.why=a.details();return c;
 }
 if(f.id==9040){Val v;if(FIX_SYS_REG_GET(f.steps[0].target,L"PagingFiles",v)||v.type!=REG_MULTI_SZ)return c;std::wstring list;for(auto&n:multiSzNames(v))if(!n.empty())list+=(list.empty()?L"":L", ")+n;
  if(list.empty()){c.health=Health::Warning;c.why=L"Windows has no paging file. Programs can run out of memory. Review the paging configuration separately.";}
  else if(_wcsicmp(list.c_str(),L"?:\\pagefile.sys")==0)c.health=Health::Healthy;else{c.health=Health::Warning;c.why=L"Paging file settings: "+valText(v,true)+L".";}return c;}
 if(f.id==kGroupPolicyFix){bool any=false;for(auto p:{L"\\GroupPolicy\\Machine\\Registry.pol",L"\\GroupPolicy\\User\\Registry.pol"})any=any||FIX_SYS_FILE_EXISTS(nativePath(windowsDir()+L"\\System32"+p,isWow64()));
  c.health=any?Health::Warning:Health::Healthy;if(any)c.why=L"Local Group Policy has settings (Registry.pol). Tweak tools leave these behind; an administrator may also have set them on purpose.";return c;}
 if(f.id==9006){const auto result=scanFilters();if(result.error)return {Health::Unknown,couldNotCheck(result.error)};const auto& bad=result.steps;c.health=bad.empty()?Health::Healthy:Health::Problem;if(!bad.empty())c.why=std::to_wstring(bad.size())+(bad.size()==1?L" driver class lists":L" driver classes list")+L" a filter driver that is not installed.";return c;}
 if(f.id==9008){std::string text;if(FIX_SYS_FILE_READ(nativePath(expand(L"%SystemRoot%\\System32\\drivers\\etc\\hosts"),isWow64()),text,1u<<20)){return c;}
  size_t custom=0,at=0;while(at<=text.size()){size_t end=text.find('\n',at);if(end==std::string::npos)end=text.size();std::string line=text.substr(at,end-at);at=end+1;
   const size_t b=line.find_first_not_of(" \t\r");if(b==std::string::npos||line[b]=='#')continue;line=line.substr(b);if(line.find("localhost")!=std::string::npos&&(line.rfind("127.0.0.1",0)==0||line.rfind("::1",0)==0))continue;++custom;}
  c.health=custom?Health::Warning:Health::Healthy;if(custom)c.why=L"The hosts file has "+std::to_wstring(custom)+(custom==1?L" custom entry":L" custom entries")+L"; ad blockers add these, and so does malware.";return c;}
 bool judged=false;
 for(auto&s:f.steps){
  if(s.kind==StepKind::ServiceStartType){DWORD cur=0;if(FIX_SYS_SVC_GET(s.target,cur))continue;judged=true;if(cur==SERVICE_DISABLED&&s.data!=SERVICE_DISABLED){c.health=Health::Problem;c.why=s.target+L" is disabled; Windows expects it to start "+(s.data==SERVICE_AUTO_START?L"automatically.":L"when needed.");return c;}}
  else if(s.kind==StepKind::RegistrySet&&s.regType!=REG_MULTI_SZ){Val v;if(FIX_SYS_REG_GET(s.target,s.value,v))continue;judged=true;const Val want=stepVal(s); // a value missing on this Windows build is not judged
   const bool same=(v.bytes==want.bytes||(stringValue(v.type)&&stringValue(want.type)&&_wcsicmp(valText(v).c_str(),valText(want).c_str())==0));
   if(!same){c.health=Health::Problem;c.why=s.target+(s.value.empty()?L"":L"\\"+s.value)+L" is "+L"\""+valText(v)+L"\", not the Windows default.";return c;}}
  else if(s.kind==StepKind::RegistryDelete&&!s.value.empty()){Val v;const DWORD e=FIX_SYS_REG_GET(s.target,s.value,v);if(e&&!notFound(e))continue;judged=true; // a value this fix removes is there
   if(!e&&!(v.type==REG_DWORD&&valText(v)==L"0")){c.health=Health::Problem;c.why=s.target+L"\\"+s.value+L" is set"+(stringValue(v.type)?L" to \""+valText(v)+L"\"":std::wstring())+L".";return c;}}}
 if(f.id==3289){const auto own=userOverrides();if(!own.empty()){c.health=Health::Warning;c.why=overrideText(own);return c;}}
 if(judged)c.health=Health::Healthy;return c;}

// ---- runner ----
inline journal::Entry entry(const std::wstring&what,int kind,std::function<size_t()> revert=nullptr){journal::Entry e;e.what=what;e.note=L"WayFix";e.kind=kind;e.revert=std::move(revert);return e;}
inline size_t putValue(const std::wstring&key,const std::wstring&name,bool had,const Val&old){const DWORD e=had?FIX_SYS_REG_SET(key,name,old):FIX_SYS_REG_DEL_VALUE(key,name);return e&&!notFound(e)?1:0;}
// A key under Classes is a file association: Explorer is told after it changes and after its Undo.
inline bool association(const std::wstring&key){return key.find(L"\\Classes\\")!=std::wstring::npos;}
// Remember the last journaled installation so Undo can hand its restored file identity to the earlier change.
inline std::mutex& fileHistoryMutex(){static std::mutex mutex;return mutex;}
inline std::map<std::wstring,std::weak_ptr<FileChange>>& fileHistory(){
 static std::map<std::wstring,std::weak_ptr<FileChange>> history;
 return history;
}

// ---- Undo records (0.9.9 phase A) ----
// Every reversible change becomes a wayfix_undo::Change: plain data that the in-window Undo all and a later Undo (after
// WayFix closed or Windows restarted) both put back through putBack. With a Saver, the record is written before the change
// (pending) and again once it landed (done), so a crash loses no Undo.
using wayfix_undo::Change;
using ChangeKind=wayfix_undo::Kind;
using ChangeState=wayfix_undo::State;
inline wayfix_undo::Value stored(const Val&v){return {true,v.type,v.bytes};}
inline Val val(const wayfix_undo::Value&v){Val x;x.type=v.type;x.bytes=v.bytes;return x;}
inline bool same(const Val&a,const wayfix_undo::Value&b){return b.present&&a.type==b.type&&a.bytes==b.bytes;}
// link: the one repair the WayLog route asked for; only its finding links back to the WayLog finding (run->from).
struct Saver{std::shared_ptr<wayfix_undo::Run> run;wayfix_undo::Store store;const std::wstring jobId{};unsigned fix=0;bool failed=false;unsigned link=0;
 void save(){if(!store.save(run))failed=true;}};
// Runs this process has open (the window's own and the ones read back), so a file Undo can hand the restored file's
// identity to an older record of the same file, whichever run holds it. Guarded by fileHistoryMutex.
inline std::vector<std::pair<std::weak_ptr<wayfix_undo::Run>,wayfix_undo::Store>>& openRuns(){static std::vector<std::pair<std::weak_ptr<wayfix_undo::Run>,wayfix_undo::Store>> v;return v;}
inline void track(const std::shared_ptr<wayfix_undo::Run>&r,const wayfix_undo::Store&s){std::lock_guard<std::mutex> g(fileHistoryMutex());auto&v=openRuns();
 v.erase(std::remove_if(v.begin(),v.end(),[](const auto&p){return p.first.expired();}),v.end());v.push_back({r,s});}
inline std::shared_ptr<Change> change(ChangeKind kind,const std::wstring&what){auto c=std::make_shared<Change>();c->kind=kind;c->what=what;return c;}
inline void begin(Saver*sv,const std::shared_ptr<Change>&c){if(!sv)return;c->fix=sv->fix;c->state=ChangeState::Pending;sv->run->changes.push_back(c);sv->save();}
inline void dropPending(Saver*sv,const std::shared_ptr<Change>&c){if(!sv)return;auto&v=sv->run->changes;v.erase(std::remove(v.begin(),v.end(),c),v.end());sv->save();}
// Puts one change back. Never over a value someone changed after WayFix: that change is left alone and noted.
inline bool changeTargetAvailable(const Change& c){
 return (c.kind!=ChangeKind::Registry&&c.kind!=ChangeKind::RegistryDeleted)||!offline::map(c.target).empty();
}
inline size_t putBack(Change&c){
 if(!changeTargetAvailable(c))return 1;
 switch(c.kind){
 case ChangeKind::Registry:{Val live;if(FIX_SYS_REG_GET(c.target,c.name,live)||!same(live,c.after)){c.note=L"the value changed after WayFix set it, so it was left as it is";return 1;}
  const size_t failed=putValue(c.target,c.name,c.before.present,val(c.before));if(!failed&&association(c.target))FIX_SYS_ASSOC_CHANGED();return failed;}
 case ChangeKind::RegistryDeleted:{
  size_t failed=0;c.note.clear();
  for(auto it=c.values.begin();it!=c.values.end();){
   Val live;const DWORD error=FIX_SYS_REG_GET(c.target,it->first,live);
   if(notFound(error)&&!FIX_SYS_REG_SET(c.target,it->first,val(it->second))){it=c.values.erase(it);continue;}
   if(!error)c.note=L"the value was recreated after WayFix deleted it, so it was left as it is";
   ++failed;++it;
  }
  return failed;}
 case ChangeKind::ServiceStart:{DWORD now=0;const auto error=FIX_SYS_SVC_GET(c.target,now);
  if(error||now!=c.newNumber){c.note=error?L"the current start type could not be verified":L"the start type changed after WayFix set it";return 1;}
  return FIX_SYS_SVC_SET(c.target,c.oldNumber)?size_t(1):size_t(0);}
 case ChangeKind::ServiceState:{
  if(!wayfix_undo::reversible(c)||FIX_SYS_SVC_CONTROL(c.target,c.oldNumber==SERVICE_RUNNING,30000,nullptr,c.newNumber)){
   c.note=L"the reviewed service state could not be verified or restored";return 1;}
  return 0;}
 case ChangeKind::Attributes:{
  if(!wayfix_undo::reversible(c)){c.note=L"the saved attributes do not include file identities";return 1;}
  for(size_t j=c.attributes.size();j-->0;){
   auto& item=c.attributes[j];
   if(attributeState(item.path,c.other,item,0,true,true))continue;
   c.attributes.erase(c.attributes.begin()+j);
  }
  if(!c.attributes.empty())c.note=L"some file identities or affected attributes changed or could not be verified";
  return c.attributes.size();}
 case ChangeKind::Rename:{
  const auto& t=c.target;const auto& to=c.other;
  BY_HANDLE_FILE_INFORMATION saved{},current{};
  if(!wayfix_undo::reversible(c)||FIX_SYS_NS::directoryVersion(to,saved)||!sys::sameFile(saved,c.directory)){
   c.note=L"the saved folder could not be verified as the original";return 1;}
  const DWORD status=FIX_SYS_NS::directoryVersion(t,current);
  if(notFound(status)){
   if(!FIX_SYS_NS::moveDirectory(to,t,c.directory))return 0;
   c.note=L"the original folder could not be moved back from "+to;return 1;}
  if(status){c.note=L"the rebuilt folder could not be verified";return 1;}
  const auto dir=t.substr(0,t.rfind(L'\\')+1);const auto aside=dir+freeName(dir,t.substr(dir.size())+L".rebuilt");
  if(FIX_SYS_NS::moveDirectory(t,aside,current)){c.note=L"the rebuilt folder could not be moved aside";return 1;}
  if(!FIX_SYS_NS::moveDirectory(to,t,c.directory))return 0;
  c.note=FIX_SYS_NS::moveDirectory(aside,t,current)?
   L"the original folder could not be restored. The rebuilt folder remains at "+aside:
   L"the original folder could not be restored. The rebuilt folder was put back";
  return 1;}
 case ChangeKind::File:{
  if(!c.file)return 1;
  std::lock_guard<std::mutex> guard(fileHistoryMutex());
  BY_HANDLE_FILE_INFORMATION restored{};
  if(FIX_SYS_NS::undoFile(c.target,*c.file,&restored)){c.note=L"the file changed after WayFix wrote it, so it was left as it is";return size_t(1);}
  auto earlier=c.file->earlier.lock();
  if(earlier)earlier->version=restored;
  auto& latest=fileHistory()[c.target];
  if(latest.lock()==c.file)latest=earlier;
  // A record read back from disk has no in-process link: find the change this one replaced in any open run.
  for(auto&[weak,store]:openRuns())if(auto r=weak.lock()){bool dirty=false;
   for(auto&o:r->changes)if(o->file&&o->file!=c.file&&o->state==ChangeState::Done&&!_wcsicmp(o->target.c_str(),c.target.c_str())&&
      sys::sameFile(o->file->version,c.file->beforeVersion)&&o->file->installed==c.file->before){o->file->version=restored;dirty=true;}
   if(dirty)store.save(r);}
  return size_t(0);}
 case ChangeKind::Permanent:return 0;}
 return 0;}
inline int journalKind(ChangeKind k){return k==ChangeKind::Permanent?journal::Permanent:k==ChangeKind::Attributes||k==ChangeKind::Rename||k==ChangeKind::File?journal::Files:journal::Registry;}
// The Undo all entry for a record. Undoing it marks the record undone and saves its run.
inline journal::Entry entryFor(const std::shared_ptr<Change>&c,const std::shared_ptr<wayfix_undo::Run>&run,const wayfix_undo::Store&store){
 auto e=entry(c->what,journalKind(c->kind));e.undone=c->state==ChangeState::Undone;
 if(c->kind!=ChangeKind::Permanent)e.revert=[c,run,store]{if(c->state==ChangeState::Undone)return size_t(0);
  if(run&&(run->damaged||!offline::matches(*run)||!wayfix_undo::withinUndoLimit(*run)))return size_t(1);
  if(c->state!=ChangeState::Done||!wayfix_undo::reversible(*c))return size_t(1);
  if(run){
   c->state=ChangeState::Undoing;
   if(!store.save(run)){
    c->state=ChangeState::Done;run->undoSaveFailed=true;
    return size_t(1);
   }
  }
  const size_t failed=putBack(*c);
  c->state=failed?ChangeState::Done:ChangeState::Undone;
  if(!failed)c->note.clear();
  if(run&&!store.save(run))run->undoSaveFailed=true;
  return failed;};
 return e;}
inline void keep(std::vector<journal::Entry>&session,Saver*sv,const std::shared_ptr<Change>&c){c->state=ChangeState::Done;
 if(sv){c->fix=sv->fix;auto&v=sv->run->changes;if(std::find(v.begin(),v.end(),c)==v.end())v.push_back(c);sv->save();}
 session.push_back(entryFor(c,sv?sv->run:nullptr,sv?sv->store:wayfix_undo::Store{}));}
// A record still pending when it is read back: WayFix stopped between writing it and seeing the change land. Keep it when
// the change is there, drop it when it is not.
inline bool settle(Change&c){
 switch(c.kind){
 case ChangeKind::Registry:{Val live;return !FIX_SYS_REG_GET(c.target,c.name,live)&&same(live,c.after);}
 case ChangeKind::RegistryDeleted:for(auto&v:c.values){Val live;if(notFound(FIX_SYS_REG_GET(c.target,v.first,live)))return true;}return false;
 case ChangeKind::ServiceStart:{DWORD now=0;return !FIX_SYS_SVC_GET(c.target,now)&&now==c.newNumber;}
 case ChangeKind::Attributes:{
  auto& items=c.attributes;
  items.erase(std::remove_if(items.begin(),items.end(),[&](auto& item){return !item.mask||attributeState(item.path,c.other,item,0,false,false,true)!=0;}),items.end());
  return !items.empty();}
 case ChangeKind::Rename:{
  BY_HANDLE_FILE_INFORMATION saved{};
  return wayfix_undo::reversible(c)&&!FIX_SYS_NS::directoryVersion(c.other,saved)&&sys::sameFile(saved,c.directory);}
 case ChangeKind::ServiceState:{DWORD current=0;return wayfix_undo::reversible(c)&&!FIX_SYS_SVC_STATE(c.target,current)&&current==c.newNumber;}

 default:return false;}}
// The saved runs, newest first, pending records settled. Each is tracked for the file hand-over above.
inline std::vector<std::shared_ptr<wayfix_undo::Run>> savedRuns(const wayfix_undo::Store&store,size_t*unreadable=nullptr){
 auto runs=store.runs(unreadable);
 for(auto&r:runs){if(r->damaged||!offline::matches(*r))continue;bool dirty=false;auto&v=r->changes;
  for(auto it=v.begin();it!=v.end();){if((*it)->state!=ChangeState::Pending||!changeTargetAvailable(**it)){++it;continue;}dirty=true;if(settle(**it)){(*it)->state=ChangeState::Done;++it;}else it=v.erase(it);}
  if(dirty)store.save(r);track(r,store);}
 return runs;}
// Undo all entries for a saved run, oldest first (the window undoes them newest first, as for its own changes).
inline bool historyChangeAvailable(const Change& c){
 return c.state==ChangeState::Done&&wayfix_undo::reversible(c)&&changeTargetAvailable(c);
}
inline size_t historyUndoCount(const wayfix_undo::Run& r){
 if(!offline::matches(r)||!wayfix_undo::undoable(r))return 0;
 return std::count_if(r.changes.begin(),r.changes.end(),[](const auto& c){return historyChangeAvailable(*c);});
}
inline std::vector<journal::Entry> entriesFor(const std::shared_ptr<wayfix_undo::Run>&r,const wayfix_undo::Store&store){std::vector<journal::Entry> v;if(!offline::matches(*r)||!wayfix_undo::undoable(*r))return v;for(auto&c:r->changes)if(historyChangeAvailable(*c))v.push_back(entryFor(c,r,store));return v;}

inline DWORD systemFileRepair(const std::wstring&what,std::vector<journal::Entry>&session,std::vector<std::wstring>&notes,std::wstring*detail,Saver*saver,bool*incomplete);
inline DWORD runStep(const Step&s,std::vector<journal::Entry>&session,std::vector<std::wstring>&notes,std::wstring*detail=nullptr,Saver*saver=nullptr,bool*incomplete=nullptr,bool*serviceChanged=nullptr){const std::wstring what=describe(s);const std::wstring t=nativePath(expand(s.target),isWow64());
 switch(s.kind){
 case StepKind::RegistrySet:{const Val nv=stepVal(s);Val old;const DWORD g=FIX_SYS_REG_GET(s.target,s.value,old);if(g&&!notFound(g))return g;const bool had=g==0;
  const auto stale=[&]{
   if(!s.dumpBefore)return false;
   const auto& expected=s.dumpBefore->values[s.value==L"MinidumpDir"?crash_dump::Mini:crash_dump::Mode];
   if(*s.dumpBefore==dumpSnapshot()&&g==expected.error&&(!had||(old.type==expected.type&&old.bytes==expected.bytes)))return false;
   if(detail)*detail=L"The Windows installation or dump settings changed. Review again.";
   return true;
  };
  if(stale())return ERROR_REVISION_MISMATCH;
  if(s.multiBytes&&(s.expectedMultiBytes?(!had||old.type!=REG_MULTI_SZ||old.bytes!=*s.expectedMultiBytes):had)){
   if(detail)*detail=L"The registry list changed since Review. Review it again.";return ERROR_REVISION_MISMATCH;
  }
  if(!s.multiBytes&&had&&old.type==nv.type&&old.bytes==nv.bytes)return 0; // already as wanted
  auto c=change(ChangeKind::Registry,what);c->target=offline::registryTarget(s.target);c->name=s.value;if(had)c->before=stored(old);c->after=stored(nv);
  begin(saver,c);
  if(stale()){dropPending(saver,c);return ERROR_REVISION_MISMATCH;}
  if(s.multiBytes){
   Val live;const auto error=FIX_SYS_REG_GET(s.target,s.value,live);
   if(s.expectedMultiBytes?(error||live.type!=REG_MULTI_SZ||live.bytes!=*s.expectedMultiBytes):!notFound(error)){
    dropPending(saver,c);if(detail)*detail=L"The registry list changed since Review. Review it again.";return ERROR_REVISION_MISMATCH;
   }
  }
  const DWORD e=FIX_SYS_REG_SET(s.target,s.value,nv);if(e){dropPending(saver,c);return e;}if(association(s.target))FIX_SYS_ASSOC_CHANGED();
  keep(session,saver,c);
  if(s.dumpBefore){
   Val actual;const DWORD read=FIX_SYS_REG_GET(s.target,s.value,actual);
   if(read||actual.type!=nv.type||actual.bytes!=nv.bytes){
    if(detail)*detail=L"Windows accepted the write but the new value could not be verified. Check Undo.";
    return read?read:ERROR_WRITE_FAULT;
   }
  }
  return 0;}
 case StepKind::RegistryDelete:{auto c=change(ChangeKind::RegistryDeleted,what);c->target=offline::registryTarget(s.target);
  std::vector<std::wstring> names;DWORD e=FIX_SYS_REG_NAMES(s.target,names);if(e)return notFound(e)?0:e;
  if(!s.value.empty()){names.assign(1,s.value);}
  for(auto&n:names){Val v;e=FIX_SYS_REG_GET(s.target,n,v);if(e)return notFound(e)&&!s.value.empty()?0:e;c->values.push_back({n,stored(v)});}
  begin(saver,c);e=s.value.empty()?FIX_SYS_REG_DEL_KEY(s.target):FIX_SYS_REG_DEL_VALUE(s.target,s.value);if(e){dropPending(saver,c);return notFound(e)?0:e;}
  keep(session,saver,c);return 0;}
 case StepKind::ServiceStartType:{DWORD cur=0;DWORD e=FIX_SYS_SVC_GET(s.target,cur);if(e==ERROR_SERVICE_DOES_NOT_EXIST)return 0; // missing service: skipped
  if(e)return e;if(cur==s.data)return 0;auto c=change(ChangeKind::ServiceStart,what);c->target=s.target;c->oldNumber=cur;c->newNumber=s.data;
  begin(saver,c);e=FIX_SYS_SVC_SET(s.target,s.data);if(e)dropPending(saver,c);if(e==ERROR_ACCESS_DENIED){notes.push_back(L"skipped (protected): "+s.target);return 0;}if(e)return e;
  keep(session,saver,c);return 0;}
 case StepKind::ServiceControl:{const bool start=s.value==L"start";if(!start&&s.value!=L"stop")return ERROR_INVALID_PARAMETER;DWORD cur=0;DWORD e=FIX_SYS_SVC_STATE(s.target,cur);
  if(e==ERROR_SERVICE_DOES_NOT_EXIST){notes.push_back(L"skipped (missing): "+s.target);return 0;}if(e)return e;if(cur==DWORD(start?SERVICE_RUNNING:SERVICE_STOPPED))return 0; // already there: nothing changed, nothing recorded
  DWORD previous=0;e=FIX_SYS_SVC_CONTROL(s.target,start,30000,&previous);if(e||!previous)return e;
  if(serviceChanged)*serviceChanged=previous==SERVICE_RUNNING&&!start;
  auto c=change(ChangeKind::ServiceState,what);c->target=s.target;c->oldNumber=previous;c->newNumber=start?SERVICE_RUNNING:SERVICE_STOPPED;
  keep(session,saver,c);return 0;}
 case StepKind::ProfileGuard:{
  const auto live=verifiedProfile(s.target,FIX_SYS_NS::temporaryProfileSid());
  if(live&&live->value==s.value&&live->extra==s.extra)return 0;
  if(detail)*detail=L"Windows could not confirm that this account is still using the reviewed temporary profile.";
  return ERROR_REVISION_MISMATCH;}
 case StepKind::SystemFileRepair:return systemFileRepair(what,session,notes,detail,saver,incomplete);
 case StepKind::SaveCopy:{ // a failed save stops the fix, so the change that cannot be undone never runs without its copy
  const auto refuse=[&](const std::wstring&why,DWORD e){if(detail)*detail=why+L", so nothing was changed";return e;};
  if(!saver||saver->store.sessionOnly())return refuse(L"there is no WayFix folder to save a copy in",ERROR_PATH_NOT_FOUND);
  saver->save();if(saver->failed)return refuse(L"could not create the folder for the copy",ERROR_WRITE_FAULT);
  const std::wstring file=saver->store.root()+L"\\"+saver->run->id+L"\\"+s.value;
  const auto put=[&](std::wstring x){for(size_t at;(at=x.find(L"%SAVED%"))!=std::wstring::npos;)x.replace(at,7,file);return x;};
  const RunResult r=FIX_SYS_RUN(put(nativePath(expand(s.target),isWow64())));
  if(!r.started||r.code)return refuse(L"could not save a copy first (exit code "+std::to_wstring(r.code)+L")",r.code?r.code:ERROR_GEN_FAILURE);
  notes.push_back(L"saved first: "+file+L". To put it back: "+put(s.extra));return 0;}
 case StepKind::StoreRegister:{
  const auto r=FIX_SYS_RUN(t);
  if(!r.started)return r.code?r.code:ERROR_GEN_FAILURE;
  keep(session,saver,change(ChangeKind::Permanent,what));
  constexpr std::wstring_view prefix=L"WayFix Store: ";
  const auto at=r.output.rfind(prefix);
  std::wstring summary=at==r.output.npos?L"":r.output.substr(at+prefix.size());
  const auto end=summary.find_first_of(L"\r\n");
  if(end!=summary.npos)summary.resize(end);
  static const std::wregex pattern(LR"(^([0-9]{1,9}) attempted, ([0-9]{1,9}) registered, ([0-9]{1,9}) failed[.] *(.*)$)");
  std::wsmatch match;
  if(std::regex_match(summary,match,pattern)){
   const auto attempted=std::stoul(match[1]),registered=std::stoul(match[2]),failed=std::stoul(match[3]);
   if(attempted==registered+failed){
    if(detail)*detail=summary;
    if(incomplete)*incomplete=registered!=0&&failed!=0;
    return failed?(r.code?r.code:ERROR_GEN_FAILURE):r.code;
   }
  }
  if(detail)*detail=L"Store app registration did not return a complete result.";
  return r.code?r.code:ERROR_INVALID_DATA;}
 case StepKind::Command:{const RunResult r=FIX_SYS_RUN(nativePath(expand(s.target),isWow64())); // may have changed things even when it failed
  if(!r.started)return detail?(*detail=L"could not start, Windows error "+std::to_wstring(r.code),r.code):r.code;
  keep(session,saver,change(ChangeKind::Permanent,what));
  if(r.code&&detail){std::wstring out=r.output;while(!out.empty()&&iswspace(out.back()))out.pop_back();const auto cut=out.find_last_of(L"\r\n");if(cut!=std::wstring::npos)out.erase(0,cut+1);
   *detail=L"exit code "+std::to_wstring(r.code)+(out.empty()?L"":L": "+out);}
  return r.code;}
 case StepKind::FileAttributes:{
  DWORD ae=0;const auto items=affected(s,&ae);if(ae==ERROR_REPARSE_POINT_ENCOUNTERED||ae==ERROR_INVALID_PARAMETER){notes.push_back(L"skipped ("+std::wstring(ae==ERROR_INVALID_PARAMETER?L"unsafe path":L"folder is redirected")+L"): "+expand(s.target));return 0;} // checked again at run time
  if(items.empty())return 0;
  auto c=change(ChangeKind::Attributes,what);c->other=t;
  for(auto& i:items){
   wayfix_undo::Attribute item;
   const DWORD error=attributeState(i.path,t,item,clearBits(s,i.attrs));
   if(error)return error;
   if(item.mask)c->attributes.push_back(std::move(item));
  }
  if(c->attributes.empty())return 0;
  begin(saver,c);size_t changed=0;DWORD result=0;
  for(auto& item:c->attributes){result=attributeState(item.path,t,item,0,true);if(result)break;++changed;}
  c->attributes.resize(changed);
  if(changed)keep(session,saver,c);else dropPending(saver,c);
  return result;}
 case StepKind::FileOp:{
  if(s.value==L"rename"){
   auto c=change(ChangeKind::Rename,what);c->target=t;c->other=renameTo(s);
   const DWORD status=FIX_SYS_NS::directoryVersion(t,c->directory);
   if(status)return notFound(status)?0:status;
   begin(saver,c);const DWORD e=FIX_SYS_NS::moveDirectory(t,c->other,c->directory);if(e){dropPending(saver,c);return e;}
   keep(session,saver,c);return 0;}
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
   auto file=std::make_shared<FileChange>();
   {std::lock_guard<std::mutex> guard(fileHistoryMutex());
    auto& latest=fileHistory()[destination];
    const DWORD error=FIX_SYS_NS::installFile(destination,bytes,*file,s.value==L"copy"&&(s.data&2));
    if(error)return error;
    if(auto prior=latest.lock();prior&&file->existed&&sys::sameFile(prior->version,file->beforeVersion)&&
       prior->installed==file->before)file->earlier=prior;
    latest=file;}
   // shortcut: recorded after the file landed (its old bytes are only read inside installFile); a crash in between loses this one Undo.
   auto c=change(ChangeKind::File,what);c->target=destination;c->file=file;keep(session,saver,c);
   return 0;
  }
  if(s.value==L"deleteAtRestart"){if(!safeDir(t))return ERROR_INVALID_PARAMETER;std::vector<std::wstring> hit; // files in use (caches) go before anything opens them again
   for(auto&p:split(s.extra)){if(p.empty()||p.find_first_of(L"\\/")!=std::wstring::npos)return ERROR_INVALID_PARAMETER;if(const DWORD e=FIX_SYS_FILE_MATCHES(t,p,hit))return e;}
   for(auto&p:hit)if(const DWORD e=FIX_SYS_FILE_DELETE_AT_RESTART(p))return e;
   if(!hit.empty())keep(session,saver,change(ChangeKind::Permanent,what));return 0;}
  if(s.value==L"deleteContents"){if(!safeDir(t))return ERROR_INVALID_PARAMETER;const DWORD e=FIX_SYS_FILE_CLEAR(t);keep(session,saver,change(ChangeKind::Permanent,what));return e;}
  if(s.value==L"delete"){DWORD result=0;bool any=false;std::vector<std::wstring> dirs;const auto names=split(s.extra);
   for(auto&dir:split(s.target)){dirs.push_back(nativePath(expand(dir),isWow64()));if(!safeDir(dirs.back()))return ERROR_INVALID_PARAMETER;} // every folder and name is checked before anything is deleted
   for(auto&name:names)if(name.empty()||name.find_first_of(L"\\/*?")!=std::wstring::npos)return ERROR_INVALID_PARAMETER;
   for(auto&d:dirs)for(auto&name:names){const auto p=d+L"\\"+name;if(!FIX_SYS_FILE_EXISTS(p))continue;any=true;const DWORD e=FIX_SYS_FILE_DELETE(p);if(e&&!result)result=e;}
   if(any)keep(session,saver,change(ChangeKind::Permanent,what));return result;}
  return ERROR_INVALID_PARAMETER;}}
 return ERROR_INVALID_PARAMETER;}
// Runs the steps in order and stops at the first failure; steps that already ran stay in `session` for Undo all.
// After a failure only the steps that bring the PC back are still run (service starts, ipconfig /renew), so a
// failed middle step does not leave Windows Update stopped or the network address released.
inline bool restoresAfterFailure(const Step&s){return (s.kind==StepKind::ServiceControl&&s.value==L"start")||(s.kind==StepKind::Command&&s.target.find(L"/renew")!=std::wstring::npos);}
// The one-line result the window and the job log show for a fix.
inline std::wstring resultText(const Fix&f,const Outcome&o){
 if(o.incomplete)return L"incomplete. "+o.detail;
 if(o.ok)return L"done, "+std::to_wstring(o.stepsRun)+(o.stepsRun==1?L" step":L" steps")+(f.restartNeeded?L". Restart needed":L"")+(o.detail.empty()?L"":L". "+o.detail);
 return L"stopped at \""+o.failedStep+L"\" ("+(o.detail.empty()?L"Windows error "+std::to_wstring(o.error):o.detail)+L"). Later steps did not run.";}
// ---- System File Repair (0.9.9 Phase B) ----
// The image on Windows media that matches the Windows being repaired: same edition, same build. Each index is asked on
// its own, so DISM's output stays short. Empty, with why, when there is none.
// "WIM:E:\sources\install.wim:2" as the technician reads it: "E:\sources\install.wim, image 2".
inline std::wstring mediaName(const std::wstring&spec){const auto file=spec.substr(4,spec.rfind(L':')-4);return file+L", image "+spec.substr(spec.rfind(L':')+1);}
inline std::wstring mediaSource(const std::wstring&system32,const sfr::Target&t,std::wstring&why){
 const RunResult current=FIX_SYS_NS::readCommand(sfr::dismEdition(system32,t));
 const auto edition=sfr::field(current.output,L"Current Edition"),build=sfr::build(sfr::field(current.output,L"Image Version"));
 if(current.code||edition.empty()||build.empty()){why=L"DISM could not read the Windows edition, so no Windows media can be matched to it.";return {};}
 const auto media=FIX_SYS_MEDIA();
 for(auto&file:media)for(int i=1;i<=32;++i){
  const RunResult r=FIX_SYS_NS::readCommand(sfr::dismImage(system32,file,i));if(r.code)break; // past the last image
  if(_wcsicmp(sfr::field(r.output,L"Edition").c_str(),edition.c_str())==0&&sfr::build(sfr::field(r.output,L"Version"))==build)return sfr::sourceSpec(file,i);}
 why=media.empty()?L"No Windows media was found. Mount a Windows ISO or insert a Windows USB stick, then try again."
  :L"The Windows media found is not "+edition+L" "+build+L". Use media of the same Windows version.";
 return {};}
// DISM, then SFC. Nothing here can be undone; the job log records that it ran. The summary goes to *detail, also on success.
inline DWORD systemFileRepairCommands(const std::wstring&what,std::vector<journal::Entry>&session,std::vector<std::wstring>&notes,std::wstring*detail,Saver*saver,bool*incomplete){
 const auto say=[&](const std::wstring&m,DWORD e){if(detail)*detail=m;return e;};
 const auto progress=[](int phase,int permille){if(repair::progress)repair::progress(phase,permille);};
 const auto system32=nativePath(windowsDir()+L"\\System32",isWow64());const sfr::Target t=repair::target;
 std::wstring source;
 if(repair::useMedia||t.offline){std::wstring why;source=mediaSource(system32,t,why);if(source.empty())return say(why,ERROR_NOT_FOUND);}
 progress(0,0);
 const RunResult d=FIX_SYS_STREAM(sfr::dismRepair(system32,t,source),[&](const std::wstring&text){const int p=sfr::lastPercent(text);if(p>=0)progress(0,p);});
 if(!d.started)return say(L"DISM could not start, Windows error "+std::to_wstring(d.code),d.code);
 keep(session,saver,change(ChangeKind::Permanent,what));
 if(d.code){wchar_t hex[16];swprintf_s(hex,L"0x%08X",unsigned(d.code));
  if(sfr::needsMedia(d.code))return say(source.empty()?L"DISM could not download repair files ("+std::wstring(hex)+L"). Windows media of the same version can be used instead.":
   L"DISM could not repair Windows from the media ("+std::wstring(hex)+L"). The media may not match this Windows.",d.code);
  return say(L"DISM stopped with "+std::wstring(hex)+L". SFC did not run.",d.code);}
 notes.push_back(source.empty()?L"DISM: the component store is healthy or was repaired.":L"DISM: the component store is healthy or was repaired from "+mediaName(source)+L".");
 if(repair::stop&&repair::stop())return say(L"stopped before SFC started; DISM had finished",ERROR_CANCELLED);
 // Only what SFC writes in this run counts: online, CBS.log from its size now; offline, SFC's own log, written fresh.
 const std::wstring log=t.offline?windowsDir()+L"\\Temp\\WayFix-sfc.log":windowsDir()+L"\\Logs\\CBS\\CBS.log";
 if(t.offline)FIX_SYS_FILE_DELETE(log);
 const unsigned long long from=FIX_SYS_FILE_SIZE(log);
 progress(1,0);int reached=0;
 const RunResult r=FIX_SYS_STREAM(sfr::sfcScan(system32,t,log),[&](const std::wstring&text){const int p=sfr::lastPercent(text);if(p>=0){reached=p;progress(1,p);}});
 if(!r.started)return say(L"SFC could not start, Windows error "+std::to_wstring(r.code),r.code);
 std::string bytes;const DWORD read=FIX_SYS_FILE_FROM(log,from,bytes,size_t(64)<<20);
 const auto scan=sfr::readCbs(sfr::cbsText(bytes));
 // CBS.log says "Verify complete" after every batch of files, so SFC counts as finished only once it said 100%.
 if(read||!scan.verified||reached<1000){
  std::wstring out=r.output;while(!out.empty()&&iswspace(out.back()))out.pop_back();const auto cut=out.find_last_of(L"\r\n");if(cut!=std::wstring::npos)out.erase(0,cut+1);
  return say(L"SFC did not finish its check"+(out.empty()?std::wstring(L"."):L": "+out),r.code?r.code:ERROR_GEN_FAILURE);}
 for(size_t i=0;i<scan.failed.size()&&i<20;++i)notes.push_back(L"could not repair: "+scan.failed[i]);
 for(size_t i=0;i<scan.repaired.size()&&i<20;++i)notes.push_back(L"repaired: "+scan.repaired[i]);
 if(!scan.failed.empty()){
  if(incomplete)*incomplete=true;
  return say(sfr::summary(scan),r.code?r.code:ERROR_GEN_FAILURE);
 }
 if(r.code)return say(L"SFC exited with code "+std::to_wstring(r.code)+L".",r.code);
 return say(sfr::summary(scan),0);}
inline DWORD systemFileRepair(const std::wstring& what,std::vector<journal::Entry>& session,std::vector<std::wstring>& notes,
                              std::wstring* detail,Saver* saver,bool* incomplete){
 auto& offlineState=offline::state();
 if(!repair::target.offline||(!offlineState.on&&!offlineState.suspended))
  return systemFileRepairCommands(what,session,notes,detail,saver,incomplete);
 const auto windows=offlineState.windows;
 if(!report_privacy::samePath(windows,repair::target.windows)){
  if(detail)*detail=L"The selected Windows does not match the offline registry.";
  return ERROR_REVISION_MISMATCH;
 }
 offlineState.suspended=true;
 if(const DWORD error=offline::close()){
  if(detail)*detail=L"Could not unload the offline registry (Windows error "+std::to_wstring(error)+L"). Servicing did not start.";
  return error;
 }
 const DWORD result=systemFileRepairCommands(what,session,notes,detail,saver,incomplete);
 if(const DWORD error=offline::open(windows)){
  notes.push_back(L"Could not reopen the offline registry (Windows error "+std::to_wstring(error)+L").");
  if(!result){
   if(detail)*detail+=L" Windows files were checked. Close and reopen WayFix to use the offline registry again.";
   if(incomplete)*incomplete=true;
   return error;
  }
 }
 return result;
}
// The window passes the captured job with the Undo record. Without a run ID, Undo stays in the session only.
inline Outcome run(const Fix&f,std::vector<journal::Entry>&session,unsigned chosenOptions=0,Saver*context=nullptr){Outcome o{f.id,true,0,0,L"",{}};
 auto*saver=context&&context->run&&!context->run->id.empty()?context:nullptr;
 if(saver)saver->fix=f.id;
 // Only what this run took down is brought back: a service it stopped, an address it released. A service that was
 // already stopped before the fix (or disabled on purpose) is not started by a failure.
 std::vector<std::wstring> stopped;bool released=false;
 const auto tookDown=[&](const Step&s){return s.kind==StepKind::ServiceControl?std::any_of(stopped.begin(),stopped.end(),[&](const std::wstring&n){return _wcsicmp(n.c_str(),s.target.c_str())==0;}):released;};
 for(auto&s:f.steps){if(!runs(s,chosenOptions))continue;if(!o.ok){if(!restoresAfterFailure(s)||!tookDown(s))continue;std::vector<std::wstring> ignored;const DWORD e=runStep(s,session,ignored,nullptr,saver);o.notes.push_back(std::wstring(e?L"after the failure, could not run: ":L"after the failure, still ran: ")+describe(s));continue;}
  bool serviceChanged=false;const DWORD e=runStep(s,session,o.notes,&o.detail,saver,&o.incomplete,&serviceChanged);if(e){o.ok=false;o.error=e;o.failedStep=describe(s);continue;}++o.stepsRun;if(s.kind!=StepKind::SystemFileRepair&&s.kind!=StepKind::StoreRegister)o.detail.clear(); // the repair's detail is its summary
  if(serviceChanged)stopped.push_back(s.target);else if(s.kind==StepKind::Command&&s.target.find(L"/release")!=std::wstring::npos)released=true;}
 if(f.id==3289){const auto own=userOverrides();if(!own.empty())o.notes.push_back(overrideText(own));}
 if(f.id==kCrashDumpFix&&o.ok&&!f.steps.empty()){
  const auto after=dumpAssessment(dumpSnapshot(),true);
  if(!after.restartNeeded){
   o.ok=false;o.error=ERROR_REVISION_MISMATCH;o.failedStep=L"Verify Crash Dump Setup";
   o.detail=L"The final settings could not be confirmed. Check the selected installation and Undo.";
  }else{
   o.detail=after.setting+L" Existing crashes will not gain a dump.";
   if(!after.confirmed)o.detail+=L" Paging capacity could not be confirmed. Check again after restarting Windows.";
  }
 }
 logLine({bench_log::now(),L"WayFix",f.name,L"",L"",L"",o.ok?std::wstring(L"done"):L"failed: "+o.failedStep});
 std::vector<std::wstring> related;
 if(saver){auto&fx=saver->run->fixes;auto it=std::find_if(fx.begin(),fx.end(),[&](const wayfix_undo::FixRun&x){return x.id==f.id;});
  if(it==fx.end()){fx.push_back({});it=std::prev(fx.end());it->id=f.id;it->name=f.name;}
  it->ran=true;it->ok=o.ok;it->restart=f.restartNeeded;it->result=resultText(f,o);it->notes=o.notes;saver->save();}
 if(context&&context->run&&!context->run->from.empty()&&f.id==context->link)related.push_back(context->run->from);
 // The findings board: every repair run is its own finding (a rerun is a new event, so no key). A run opened from a
 // WayLog finding links back to it.
 const auto job=context&&!context->jobId.empty()?context->jobId:job_findings::currentJob();
 job_findings::recordForJob(job,L"WayFix",L"repair",o.ok?L"info":L"problem",o.ok?(f.restartNeeded?L"done - restart needed":L"done"):o.incomplete?L"incomplete":L"failed",
                      std::wstring(f.name)+(o.ok?(f.restartNeeded?L": done. Restart Windows to finish.":L": done."):o.incomplete?L": "+o.detail:L": failed at "+o.failedStep+L"."),{},std::move(related));
 return o;}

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
