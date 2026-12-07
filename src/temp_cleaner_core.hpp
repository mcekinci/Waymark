#pragma once
// Window-free core of WayClean: the 12 approved locations (current user only), a read-only scan, a contained clean and the
// plain-text summary. Every file-system, environment and Recycle Bin call goes through TC_SYS_*; with TEMP_CLEANER_INERT they land in
// tempclean::fake (in memory), so tests never touch real files, links or the real Recycle Bin. Never Prefetch, cookies, history or Recent.
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <userenv.h>
#include <algorithm>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "bench_log.hpp"
#include "path_rules.hpp"
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"userenv.lib") // GetUserProfileDirectoryW
#pragma comment(lib,"ole32.lib")   // CoTaskMemFree
#pragma comment(lib,"uuid.lib")    // FOLDERID_ProgramData
namespace tempclean {
// path: one or more '|'-separated paths (empty = nothing to scan). The last part of a path may hold wildcards (thumbcache_*.db): that folder is listed, not walked.
// A Recycle Bin location lists drive roots in path instead of folders.
struct Location{unsigned id;const wchar_t*name;std::wstring path;bool recycleBin=false;bool defaultOn=true;std::wstring note={};}; // note: why path is empty when the folder it hangs on was not trusted
// The four folders every location hangs on. They never come from environment text (HKCU\Environment is writable by a standard user, and an elevated run inherits it).
struct Anchors{std::wstring profile,localAppData,windows,programData;};
struct FileIdentity{FILE_ID_INFO info{};LONGLONG size=0,lastWrite=0;bool valid=false;};
struct Found{std::wstring path;ULONGLONG bytes;ULONGLONG items=1;FileIdentity identity={};}; // items: Recycle Bin entries behind a drive row
// roots: one entry per part of Location.path, the part's resolved real path as it was at scan time ("" = skipped or not there). clean() refuses a part whose
// root no longer resolves to the same place. notes: parts skipped on purpose ("skipped: folder is a link: ...").
struct Scan{unsigned location;std::vector<Found> files;ULONGLONG bytes;size_t count;DWORD error;std::vector<std::wstring> roots={};std::vector<std::wstring> notes={};};
struct Result{unsigned location;size_t deleted,inUse,refused;ULONGLONG freed;size_t changed=0;}; // refused: left its location, or could not be removed for any reason except "in use"
struct Entry{std::wstring name;DWORD attrs;ULONGLONG size;};
// Case-insensitive * and ? match (the fake's folder listing and the pattern locations use it).
inline bool wild(const wchar_t*p,const wchar_t*s){if(!*p)return !*s;if(*p==L'*')return wild(p+1,s)||(*s&&wild(p,s+1));return *s&&(*p==L'?'||towlower(*p)==towlower(*s))&&wild(p+1,s+1);}

// ---- real system access ----
namespace sys {
// profile: the user profile directory from the token (HKLM ProfileList); localAppData = profile\AppData\Local; windows: GetSystemWindowsDirectoryW; programData: the known folder.
inline Anchors anchors(){Anchors a;HANDLE tok=nullptr;wchar_t b[MAX_PATH*2];
 if(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&tok)){DWORD n=DWORD(sizeof(b)/sizeof(b[0]));if(GetUserProfileDirectoryW(tok,b,&n))a.profile=b;CloseHandle(tok);}
 if(!a.profile.empty())a.localAppData=a.profile+L"\\AppData\\Local";
 const UINT w=GetSystemWindowsDirectoryW(b,UINT(sizeof(b)/sizeof(b[0])));if(w&&w<sizeof(b)/sizeof(b[0]))a.windows=b;
 PWSTR pd=nullptr;if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData,0,nullptr,&pd))&&pd)a.programData=pd;CoTaskMemFree(pd);return a;}
// \\?\ form so paths over MAX_PATH work; relative paths are left alone.
inline std::wstring lng(const std::wstring&p){if(p.compare(0,4,L"\\\\?\\")==0)return p;if(p.compare(0,2,L"\\\\")==0)return L"\\\\?\\UNC\\"+p.substr(2);return p.size()>=3&&p[1]==L':'?L"\\\\?\\"+p:p;}
inline std::wstring env(const wchar_t*name){wchar_t b[2048];const DWORD n=GetEnvironmentVariableW(name,b,2048);return n&&n<2048?std::wstring(b,n):std::wstring();}
inline std::vector<std::wstring> fixedDrives(){std::vector<std::wstring> out;wchar_t b[512];const DWORD n=GetLogicalDriveStringsW(512,b);if(!n||n>512)return out;for(const wchar_t*p=b;*p;p+=wcslen(p)+1)if(GetDriveTypeW(p)==DRIVE_FIXED)out.push_back(p);return out;}
// One folder level matching pat (never "." or ".."). A folder that does not exist or has no match comes back as ERROR_PATH_NOT_FOUND / ERROR_FILE_NOT_FOUND.
inline DWORD list(const std::wstring&dir,const std::wstring&pat,std::vector<Entry>&out){WIN32_FIND_DATAW d{};HANDLE f=FindFirstFileExW(lng(dir+L"\\"+pat).c_str(),FindExInfoBasic,&d,FindExSearchNameMatch,nullptr,FIND_FIRST_EX_LARGE_FETCH);if(f==INVALID_HANDLE_VALUE)return GetLastError();
 do{const std::wstring n=d.cFileName;if(n==L"."||n==L"..")continue;out.push_back({n,d.dwFileAttributes,ULONGLONG(d.nFileSizeHigh)<<32|d.nFileSizeLow});}while(FindNextFileW(f,&d));const DWORD e=GetLastError();FindClose(f);return e==ERROR_NO_MORE_FILES?0:e;}
inline DWORD finalOf(HANDLE h,std::wstring&out){std::wstring b(512,L'\0');for(;;){const DWORD n=GetFinalPathNameByHandleW(h,b.data(),DWORD(b.size()),VOLUME_NAME_DOS|FILE_NAME_NORMALIZED);if(!n)return GetLastError();if(n<b.size()){b.resize(n);out=b;return 0;}b.resize(n+1);}}
// The folder's real path with every link followed (a redirected Temp resolves to where it points). Prefix handling is the caller's.
inline DWORD resolve(const std::wstring&path,std::wstring&out){HANDLE h=CreateFileW(lng(path).c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);if(h==INVALID_HANDLE_VALUE)return GetLastError();
 const DWORD e=finalOf(h,out);CloseHandle(h);return e;}
// Opens the item itself for deleting; a link is opened as the link (FILE_FLAG_OPEN_REPARSE_POINT), never its target. A file another program holds without sharing fails here.
// Write-attributes is only needed by the old read-only fallback in dispose(): a file whose ACL allows delete but not
// attribute changes is opened again without it.
inline DWORD open(const std::wstring&path,HANDLE&h){for(const DWORD access:{DWORD(DELETE|FILE_READ_ATTRIBUTES|FILE_WRITE_ATTRIBUTES),DWORD(DELETE|FILE_READ_ATTRIBUTES)}){
  h=CreateFileW(lng(path).c_str(),access,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);
  if(h!=INVALID_HANDLE_VALUE)return 0;if(GetLastError()!=ERROR_ACCESS_DENIED)break;}
 return GetLastError();}
inline DWORD identity(HANDLE h,FileIdentity& id){
 FILE_ATTRIBUTE_TAG_INFO attrs{};
 if(!GetFileInformationByHandleEx(h,FileAttributeTagInfo,&attrs,sizeof(attrs)))return GetLastError();
 if(attrs.FileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))return ERROR_INVALID_NAME;
 if(!GetFileInformationByHandleEx(h,FileIdInfo,&id.info,sizeof(id.info)))return GetLastError();
 FILE_STANDARD_INFO size{};
 FILE_BASIC_INFO time{};
 if(!GetFileInformationByHandleEx(h,FileStandardInfo,&size,sizeof(size))||
    !GetFileInformationByHandleEx(h,FileBasicInfo,&time,sizeof(time)))return GetLastError();
 id.size=size.EndOfFile.QuadPart;id.lastWrite=time.LastWriteTime.QuadPart;
 id.valid=true;return 0;
}
inline void scanIdentity(const std::wstring& path,FileIdentity& id){
 HANDLE h=CreateFileW(lng(path).c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                      nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
 if(h!=INVALID_HANDLE_VALUE){identity(h,id);CloseHandle(h);}
}
inline DWORD finalPath(HANDLE h,std::wstring&out){return finalOf(h,out);}
inline DWORD longPath(const std::wstring&path,std::wstring&out){std::wstring b(512,L'\0');for(;;){const DWORD n=GetLongPathNameW(lng(path).c_str(),b.data(),DWORD(b.size()));if(!n)return GetLastError();if(n<b.size()){b.resize(n);out=b;return 0;}b.resize(n+1);}} // 8.3 names expanded; links are not resolved
inline DWORD attrs(const std::wstring&path,DWORD&a){a=GetFileAttributesW(lng(path).c_str());return a==INVALID_FILE_ATTRIBUTES?GetLastError():0;} // the item itself (a link is not followed)
// Marks the opened item for deletion (done when the handle closes). Deleting through the handle checked a moment ago leaves no check-then-delete gap.
// First choice: FileDispositionInfoEx (class 21; DELETE 1 | POSIX_SEMANTICS 2 | IGNORE_READONLY_ATTRIBUTE 0x10, declared here for older SDK headers): the name goes at once, a read-only file
// needs no attribute change, and nothing is left delete-pending. Older Windows rejects it; only then the classic path runs, and read-only is put back if the delete fails.
inline DWORD dispose(HANDLE h){struct DispEx{DWORD Flags;}ex{0x1|0x2|0x10};if(SetFileInformationByHandle(h,FILE_INFO_BY_HANDLE_CLASS(21),&ex,sizeof(ex)))return 0;
 const DWORD first=GetLastError();if(first!=ERROR_INVALID_PARAMETER&&first!=ERROR_INVALID_FUNCTION&&first!=ERROR_NOT_SUPPORTED)return first;
 FILE_BASIC_INFO bi{},orig{};bool cleared=false;if(GetFileInformationByHandleEx(h,FileBasicInfo,&bi,sizeof(bi))&&(bi.FileAttributes&FILE_ATTRIBUTE_READONLY)){orig=bi;bi.FileAttributes&=~DWORD(FILE_ATTRIBUTE_READONLY);if(!bi.FileAttributes)bi.FileAttributes=FILE_ATTRIBUTE_NORMAL;cleared=SetFileInformationByHandle(h,FileBasicInfo,&bi,sizeof(bi))!=0;}
 FILE_DISPOSITION_INFO di{TRUE};if(SetFileInformationByHandle(h,FileDispositionInfo,&di,sizeof(di)))return 0;const DWORD e=GetLastError();if(cleared)SetFileInformationByHandle(h,FileBasicInfo,&orig,sizeof(orig));return e;}
inline void close(HANDLE h){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
inline HRESULT recycleQuery(const std::wstring&drive,ULONGLONG&bytes,ULONGLONG&items){SHQUERYRBINFO i{};i.cbSize=sizeof(i);const HRESULT hr=SHQueryRecycleBinW(drive.c_str(),&i);if(SUCCEEDED(hr)){bytes=ULONGLONG(i.i64Size);items=ULONGLONG(i.i64NumItems);}return hr;}
inline HRESULT recycleEmpty(const std::wstring&drive,DWORD flags){return SHEmptyRecycleBinW(nullptr,drive.c_str(),flags);}
}
// ---- in-memory fake ----
namespace fake {
inline Anchors&anchors(){static Anchors a;return a;}
struct Node{DWORD attrs=FILE_ATTRIBUTE_NORMAL;ULONGLONG size=0;bool inUse=false;ULONGLONG id=0;LONGLONG lastWrite=0;};
inline std::map<std::wstring,Node>&nodes(){static std::map<std::wstring,Node> m;return m;}                 // path -> file or folder
inline std::map<std::wstring,std::wstring>&env(){static std::map<std::wstring,std::wstring> m;return m;}
inline std::vector<std::wstring>&drives(){static std::vector<std::wstring> v;return v;}                    // fixed drives
inline std::map<std::wstring,std::wstring>&finals(){static std::map<std::wstring,std::wstring> m;return m;} // path -> what GetFinalPathNameByHandle would say (default: the path)
inline std::map<std::wstring,std::pair<ULONGLONG,ULONGLONG>>&bins(){static std::map<std::wstring,std::pair<ULONGLONG,ULONGLONG>> m;return m;} // drive -> bytes, items; absent = no bin / drive gone
inline std::vector<std::wstring>&listed(){static std::vector<std::wstring> v;return v;}                    // every folder a scan listed
inline std::map<std::wstring,std::wstring>&longs(){static std::map<std::wstring,std::wstring> m;return m;}   // path -> what GetLongPathName would say (default: the path)
inline std::set<std::wstring>&noLong(){static std::set<std::wstring> s;return s;}                           // paths GetLongPathName fails for
inline std::map<ULONG_PTR,std::wstring>&handles(){static std::map<ULONG_PTR,std::wstring> m;return m;}
inline int&changes(){static int n=0;return n;}              // deletes and Recycle Bin empties; a scan must leave it at 0
inline int&emptyCalls(){static int n=0;return n;}
inline DWORD&lastEmptyFlags(){static DWORD f=0;return f;}
inline void reset(){anchors()=Anchors{};nodes().clear();env().clear();drives().clear();finals().clear();longs().clear();noLong().clear();bins().clear();listed().clear();handles().clear();changes()=0;emptyCalls()=0;lastEmptyFlags()=0;}
inline void addDir(const std::wstring&p){nodes()[p].attrs=FILE_ATTRIBUTE_DIRECTORY;}
inline void addLink(const std::wstring&p){nodes()[p].attrs=FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT;}
inline void addFile(const std::wstring&p,ULONGLONG size,DWORD attrs=FILE_ATTRIBUTE_NORMAL){static ULONGLONG next=0;nodes()[p]={attrs,size,false,++next};}
inline std::wstring env_(const wchar_t*name){auto i=env().find(name);return i==env().end()?std::wstring():i->second;}
inline std::vector<std::wstring> fixedDrives(){return drives();}
inline DWORD list(const std::wstring&dir,const std::wstring&pat,std::vector<Entry>&out){auto d=nodes().find(dir);if(d==nodes().end()||!(d->second.attrs&FILE_ATTRIBUTE_DIRECTORY))return ERROR_PATH_NOT_FOUND;listed().push_back(dir);
 for(auto&n:nodes()){const auto cut=n.first.rfind(L'\\');if(cut==std::wstring::npos||n.first.substr(0,cut)!=dir)continue;const auto leaf=n.first.substr(cut+1);if(wild(pat.c_str(),leaf.c_str()))out.push_back({leaf,n.second.attrs,n.second.size});}
 return out.empty()?ERROR_FILE_NOT_FOUND:0;}
inline DWORD resolve(const std::wstring&path,std::wstring&out){if(!nodes().count(path))return ERROR_PATH_NOT_FOUND;auto f=finals().find(path);out=f==finals().end()?path:f->second;return 0;}
inline DWORD longPath(const std::wstring&path,std::wstring&out){if(noLong().count(path))return ERROR_ACCESS_DENIED;if(!nodes().count(path))return ERROR_PATH_NOT_FOUND;auto l=longs().find(path);out=l==longs().end()?path:l->second;return 0;}
inline DWORD attrs(const std::wstring&path,DWORD&a){auto n=nodes().find(path);if(n==nodes().end())return ERROR_FILE_NOT_FOUND;a=n->second.attrs;return 0;}
inline DWORD open(const std::wstring&path,HANDLE&h){auto n=nodes().find(path);if(n==nodes().end())return ERROR_FILE_NOT_FOUND;if(n->second.inUse)return ERROR_SHARING_VIOLATION;static ULONG_PTR next=0;handles()[++next]=path;h=reinterpret_cast<HANDLE>(next);return 0;}
inline void scanIdentity(const std::wstring& path,FileIdentity& id){
 const auto n=nodes().find(path);if(n==nodes().end()||(n->second.attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return;
 id.info.VolumeSerialNumber=1;std::memcpy(id.info.FileId.Identifier,&n->second.id,sizeof(n->second.id));id.size=LONGLONG(n->second.size);id.lastWrite=n->second.lastWrite;id.valid=true;
}
inline DWORD identity(HANDLE h,FileIdentity& id){
 const auto handle=handles().find(reinterpret_cast<ULONG_PTR>(h));if(handle==handles().end())return ERROR_INVALID_HANDLE;
 scanIdentity(handle->second,id);return id.valid?0:ERROR_INVALID_NAME;
}
inline DWORD finalPath(HANDLE h,std::wstring&out){auto i=handles().find(reinterpret_cast<ULONG_PTR>(h));if(i==handles().end())return ERROR_INVALID_HANDLE;auto f=finals().find(i->second);out=f==finals().end()?i->second:f->second;return 0;}
inline DWORD dispose(HANDLE h){auto i=handles().find(reinterpret_cast<ULONG_PTR>(h));if(i==handles().end())return ERROR_INVALID_HANDLE;const auto p=i->second;
 for(auto&n:nodes())if(n.first.size()>p.size()&&n.first.compare(0,p.size(),p)==0&&n.first[p.size()]==L'\\')return ERROR_DIR_NOT_EMPTY;nodes().erase(p);++changes();return 0;}
inline void close(HANDLE h){handles().erase(reinterpret_cast<ULONG_PTR>(h));}
inline HRESULT recycleQuery(const std::wstring&drive,ULONGLONG&bytes,ULONGLONG&items){auto b=bins().find(drive);if(b==bins().end())return E_FAIL;bytes=b->second.first;items=b->second.second;return S_OK;}
inline HRESULT recycleEmpty(const std::wstring&drive,DWORD flags){++emptyCalls();lastEmptyFlags()=flags;if(!bins().count(drive))return E_FAIL;bins()[drive]={0,0};++changes();return S_OK;}
}
}
#ifdef TEMP_CLEANER_INERT
#define TC_SYS_NS ::tempclean::fake
#define TC_SYS_ENV ::tempclean::fake::env_
#else
#define TC_SYS_NS ::tempclean::sys
#define TC_SYS_ENV ::tempclean::sys::env
#endif
#define TC_SYS_DRIVES TC_SYS_NS::fixedDrives
#define TC_SYS_LIST TC_SYS_NS::list
#define TC_SYS_RESOLVE TC_SYS_NS::resolve
#define TC_SYS_ANCHORS TC_SYS_NS::anchors
#define TC_SYS_ATTRS TC_SYS_NS::attrs
#define TC_SYS_LONG TC_SYS_NS::longPath
#define TC_SYS_OPEN TC_SYS_NS::open
#define TC_SYS_FINAL TC_SYS_NS::finalPath
#define TC_SYS_DISPOSE TC_SYS_NS::dispose
#define TC_SYS_CLOSE TC_SYS_NS::close
#define TC_SYS_RECYCLE_QUERY TC_SYS_NS::recycleQuery
#define TC_SYS_RECYCLE_EMPTY TC_SYS_NS::recycleEmpty
namespace tempclean {
// Where each run's bench-log row (the 7 shared columns) goes; tests replace it, the default appends to the last bench log folder.
inline void (*logLine)(std::initializer_list<std::wstring>)=bench_log::appendToLast;

// ---- path helpers ----
inline bool wildcard(const std::wstring&s){return s.find_first_of(L"*?")!=std::wstring::npos;}
inline std::wstring trimSlash(std::wstring p){while(!p.empty()&&p.back()==L'\\')p.pop_back();return p;}
// A final path without the \\?\ or \\?\UNC\ prefix, so it compares with the plain paths.
inline std::wstring plain(std::wstring p){if(p.compare(0,8,L"\\\\?\\UNC\\")==0)return L"\\"+p.substr(7);if(p.compare(0,4,L"\\\\?\\")==0||p.compare(0,4,L"\\\\.\\")==0)p.erase(0,4);return p;}
// True only when path is strictly below root, on a path boundary: C:\Temp matches C:\Temp\a but neither C:\TempX nor C:\Temp itself. Case is ignored.
inline bool inside(const std::wstring&path,const std::wstring&root){const auto r=trimSlash(root);return !r.empty()&&path.size()>r.size()+1&&_wcsnicmp(path.c_str(),r.c_str(),r.size())==0&&path[r.size()]==L'\\';}
inline bool same(const std::wstring&a,const std::wstring&b){return _wcsicmp(trimSlash(a).c_str(),trimSlash(b).c_str())==0;}
// A drive root (C:) or a UNC server / share root (\\server, \\server\share): never a valid cleaning root.
inline bool shallow(const std::wstring&root){const auto r=trimSlash(root);return r.size()<=2||(r.compare(0,2,L"\\\\")==0&&std::count(r.begin()+2,r.end(),L'\\')<2);}
inline std::vector<std::wstring> parts(const std::wstring&s){std::vector<std::wstring> out;size_t at=0;for(;;){const auto cut=s.find(L'|',at);const auto p=s.substr(at,cut==std::wstring::npos?cut:cut-at);if(!p.empty())out.push_back(p);if(cut==std::wstring::npos)return out;at=cut+1;}}
// base folder + file pattern; recurse = a plain folder (everything below it), false = a wildcard in the last part (that one folder only).
inline bool splitPart(const std::wstring&seg,std::wstring&base,std::wstring&pat){const auto cut=seg.rfind(L'\\');if(cut!=std::wstring::npos&&wildcard(seg.substr(cut+1))){base=seg.substr(0,cut);pat=seg.substr(cut+1);return false;}base=trimSlash(seg);pat=L"*";return true;}
// An environment-based path is used only when pathrules::safeDir accepts the variable (absolute, deeper than a drive root, no ".." segment, no | * ? " < >); otherwise ""
// (never a path relative to the current drive, and a '|' or wildcard in a variable can never add a part or widen a pattern).
inline std::wstring under(const std::wstring&base,const wchar_t*rel){return pathrules::safeDir(base)?trimSlash(base)+rel:std::wstring();}
inline std::wstring joinParts(const std::vector<std::wstring>&v){std::wstring o;for(auto&s:v)if(!s.empty())o+=(o.empty()?L"":L"|")+s;return o;}
// Drops every part whose folder is, or contains, one of the protected folders (profile, local app data, Windows, ProgramData): a TEMP set to C:\Profiles\Me must never be cleaned.
inline std::wstring guarded(const std::wstring&path,const std::vector<std::wstring>&protectedDirs){std::vector<std::wstring> keep;
 for(auto&seg:parts(path)){std::wstring base,pat;splitPart(seg,base,pat);bool bad=false;for(auto&x:protectedDirs)bad=bad||(!x.empty()&&(same(base,x)||inside(x,base)));if(!bad)keep.push_back(seg);}
 return joinParts(keep);}

// The saved tick of location `id` (1-12) is bit id-1, as Preferences reads and writes it; other ids have no bit.
inline std::uint32_t locationBit(unsigned id){return id>=1&&id<=12?1u<<(id-1):0u;}
// ---- the 12 locations ----
// An anchor is trusted only when it is a safe absolute folder whose real path equals its long path (no link, junction, subst or mapped drive on the way) and is not a drive or share root.
inline bool anchorOk(const std::wstring&path,std::wstring&real){std::wstring fin,lg;if(!pathrules::safeDir(path)||TC_SYS_RESOLVE(path,fin)||TC_SYS_LONG(path,lg))return false;real=trimSlash(plain(fin));return same(real,plain(lg))&&!shallow(real);}
inline std::vector<Location> locations(){
 const auto A=TC_SYS_ANCHORS();const auto tmp=trimSlash(TC_SYS_ENV(L"TEMP")); // TEMP is the only value read from the environment
 std::wstring unused;const bool pOk=anchorOk(A.profile,unused),lOk=anchorOk(A.localAppData,unused),wOk=anchorOk(A.windows,unused);std::wstring pdReal;const bool dOk=anchorOk(A.programData,pdReal)&&pdReal.size()>3&&pdReal.rfind(L'\\')==2&&!A.windows.empty()&&towlower(pdReal[0])==towlower(A.windows[0]); // ProgramData must sit directly under the root of the Windows drive (shell32 could honour %ProgramData% from HKCU\Environment)
 auto L_=[&](const wchar_t*rel){return under(A.localAppData,rel);};
 auto browser=[&](const wchar_t*dir){return joinParts({L_((std::wstring(dir)+L"\\Cache").c_str()),L_((std::wstring(dir)+L"\\Code Cache").c_str()),L_((std::wstring(dir)+L"\\GPUCache").c_str())});};
 // Chrome and Edge keep one folder per profile under User Data: "Default", then "Profile 1", "Profile 2" ... (links skipped).
 auto browsers=[&](const wchar_t*userData){std::vector<std::wstring> parts;const auto root=lOk?L_(userData):std::wstring();std::vector<Entry> es;
  if(!root.empty()&&TC_SYS_LIST(root,L"*",es)==0)for(auto&e:es)if((e.attrs&FILE_ATTRIBUTE_DIRECTORY)&&!(e.attrs&FILE_ATTRIBUTE_REPARSE_POINT)&&(e.name==L"Default"||e.name.rfind(L"Profile ",0)==0))
   for(auto sub:{L"\\Cache",L"\\Code Cache",L"\\GPUCache"})parts.push_back(root+L"\\"+e.name+sub);
  return parts.empty()?browser((std::wstring(userData)+L"\\Default").c_str()):joinParts(parts);};
 std::vector<std::wstring> fx;const auto profiles=lOk?L_(L"\\Mozilla\\Firefox\\Profiles"):std::wstring();
 if(!profiles.empty()){std::vector<Entry> es;if(TC_SYS_LIST(profiles,L"*",es)==0)for(auto&e:es)if((e.attrs&FILE_ATTRIBUTE_DIRECTORY)&&!(e.attrs&FILE_ATTRIBUTE_REPARSE_POINT))fx.push_back(profiles+L"\\"+e.name+L"\\cache2");}
 const auto ffPaths=joinParts(fx),drives=joinParts(TC_SYS_DRIVES());const bool unc=tmp.compare(0,2,L"\\\\")==0;
 std::vector<Location> v;
 v.push_back({1,L"User Temp",unc?std::wstring():under(tmp,L"")});
 v.push_back({2,L"Windows Temp",under(A.windows,L"\\Temp")});
 v.push_back({3,L"Chrome cache",browsers(L"\\Google\\Chrome\\User Data")});
 v.push_back({4,L"Edge cache",browsers(L"\\Microsoft\\Edge\\User Data")});
 v.push_back({5,L"Firefox cache",ffPaths});
 v.push_back({6,L"Windows Update downloads",under(A.windows,L"\\SoftwareDistribution\\Download")});
 v.push_back({7,L"Thumbnail cache",L_(L"\\Microsoft\\Windows\\Explorer\\thumbcache_*.db")});
 v.push_back({8,L"Recycle Bin",drives,true,false});
 v.push_back({9,L"Error reports",joinParts({under(A.programData,L"\\Microsoft\\Windows\\WER\\ReportQueue"),under(A.programData,L"\\Microsoft\\Windows\\WER\\ReportArchive")})});
 v.push_back({10,L"Office web cache",L_(L"\\Microsoft\\Office\\16.0\\WebServiceCache")});
 v.push_back({11,L"Office file cache",L_(L"\\Microsoft\\Office\\16.0\\OfficeFileCache"),false,false}); // R1: may hold files waiting to upload, so off by default
 v.push_back({12,L"Java cache",under(A.profile,L"\\AppData\\LocalLow\\Sun\\Java\\Deployment\\cache")});
 // A location whose anchor is not trusted is empty, with a note.
 for(auto&l:v){const wchar_t*what=nullptr;switch(l.id){case 12:if(!pOk)what=L"user profile";break;case 2:case 6:if(!wOk)what=L"Windows";break;case 9:if(!dOk)what=L"ProgramData";break;case 8:break;default:if(!lOk)what=L"Local AppData";}
  if(what){l.path.clear();l.note=std::wstring(L"skipped: the ")+what+L" folder is redirected or unsafe";}}
 if(unc)v[0].note=L"skipped: TEMP is a network path";
 const std::vector<std::wstring> keep{A.profile,A.localAppData,A.windows,A.programData};for(auto&l:v)if(!l.recycleBin)l.path=guarded(l.path,keep);
 return v;}

// ---- scan (read-only) ----
// Walks each folder with an explicit stack and never enters or lists a reparse point (junction or symlink, file or folder). A part whose own folder is a link is
// skipped (0, with a note and error) and never followed. A folder that cannot be read sets error (the first one) and the walk carries on. Missing folders are a quiet 0.
// Each part's resolved root is saved in roots. The Recycle Bin is asked per fixed drive; a drive that is gone or empty reads as 0.
inline bool gone(DWORD e){return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND;}
// The protected folders (profile, local app data, Windows, ProgramData) from the trusted anchors, as written and as they really resolve (8.3 names and links followed).
inline std::vector<std::wstring> protectedReal(){std::vector<std::wstring> v;const auto A=TC_SYS_ANCHORS();for(auto&n:{A.profile,A.localAppData,A.windows,A.programData}){const auto t=trimSlash(n);if(t.empty())continue;v.push_back(t);std::wstring f;if(TC_SYS_RESOLVE(t,f)==0)v.push_back(trimSlash(plain(f)));}return v;}
// One part is usable only if its real path is trustworthy. 0 = usable (real = its resolved path); 1 = not there (a quiet 0); 2 = skipped (note says why).
// 1) the real path must equal the long (8.3-expanded) path: a link, junction, subst or mapped drive anywhere above the base makes them differ, and no long path means skip;
// 2) it must not be, or contain, a protected folder or a drive/share root; 3) User Temp (id 1) must equal or lie inside the real <LocalAppData>\Temp or <Windows>\Temp (trusted anchors only).
inline int partState(const Location&l,const std::wstring&base,std::wstring&real,std::wstring&note){std::wstring fin,lg;const DWORD e=TC_SYS_RESOLVE(base,fin);
 if(e){if(gone(e))return 1;note=L"skipped: folder could not be checked: "+base;return 2;}
 real=trimSlash(plain(fin));if(TC_SYS_LONG(base,lg)||!same(real,plain(lg))){note=L"skipped: folder path is redirected: "+base;return 2;}
 bool bad=shallow(real);for(auto&x:protectedReal())bad=bad||same(real,x)||inside(x,real);
 if(!bad&&l.id==1){const auto A=TC_SYS_ANCHORS();std::wstring lr,wr;const bool lo=anchorOk(A.localAppData,lr),wo=anchorOk(A.windows,wr);const auto lt=lr+L"\\Temp",wt=wr+L"\\Temp";
  bad=!((lo&&(same(real,lt)||inside(real,lt)))||(wo&&(same(real,wt)||inside(real,wt))));}
 if(bad){note=L"skipped: folder is not a safe place to clean: "+base;return 2;}return 0;}
inline bool isLink(const std::wstring&path){DWORD a=0;return TC_SYS_ATTRS(path,a)==0&&(a&FILE_ATTRIBUTE_REPARSE_POINT)!=0;}
inline Scan scan(const Location&l){Scan s{l.id,{},0,0,0};
 if(l.recycleBin){for(auto&d:parts(l.path)){ULONGLONG b=0,n=0;if(SUCCEEDED(TC_SYS_RECYCLE_QUERY(d,b,n))&&n){s.files.push_back({d,b,n});s.bytes+=b;s.count+=size_t(n);}}return s;}
 if(!l.note.empty()){s.notes.push_back(l.note);if(!s.error)s.error=ERROR_REPARSE_POINT_ENCOUNTERED;}
 for(auto&seg:parts(l.path)){std::wstring base,pat;const bool recurse=splitPart(seg,base,pat);std::vector<std::wstring> todo{base};
  if(isLink(base)){s.roots.push_back(L"");s.notes.push_back(L"skipped: folder is a link: "+base);if(!s.error)s.error=ERROR_REPARSE_POINT_ENCOUNTERED;continue;}
  std::wstring real,note;const int st=partState(l,base,real,note);
  if(st){s.roots.push_back(L"");if(st==2){s.notes.push_back(note);if(!s.error)s.error=ERROR_REPARSE_POINT_ENCOUNTERED;}continue;}
  s.roots.push_back(real);
  while(!todo.empty()){const auto dir=todo.back();todo.pop_back();std::vector<Entry> es;const DWORD e=TC_SYS_LIST(dir,pat,es);
   if(e&&e!=ERROR_FILE_NOT_FOUND&&e!=ERROR_PATH_NOT_FOUND&&!s.error)s.error=e;
   for(auto&x:es){if(x.attrs&FILE_ATTRIBUTE_REPARSE_POINT)continue;const auto p=dir+L"\\"+x.name;
    if(x.attrs&FILE_ATTRIBUTE_DIRECTORY){if(recurse)todo.push_back(p);}else{Found file{p,x.size};TC_SYS_NS::scanIdentity(p,file.identity);if(file.identity.valid)file.bytes=ULONGLONG(file.identity.size);s.bytes+=file.bytes;s.files.push_back(std::move(file));++s.count;}}}}
 return s;}

// ---- clean ----
// Each file is opened as itself (links are not followed), its real path is read from that handle and must lie strictly inside the location's resolved
// root, and only then is it deleted through the same handle. Anything else is refused. The location root and anything outside it are never deleted.
inline bool busy(DWORD e){return e==ERROR_SHARING_VIOLATION||e==ERROR_ACCESS_DENIED||e==ERROR_LOCK_VIOLATION;}
// Opens path, re-verifies containment in root, marks it deleted. 0 = removed; ERROR_INVALID_NAME = its real path left the root (refused).
inline DWORD removeIn(const std::wstring&path,const std::wstring&root,const FileIdentity* expected=nullptr){HANDLE h=nullptr;DWORD e=TC_SYS_OPEN(path,h);if(e)return e;std::wstring fin;e=TC_SYS_FINAL(h,fin);
 if(!e&&!inside(plain(fin),root))e=ERROR_INVALID_NAME;
 if(!e&&expected){
  FileIdentity current;e=TC_SYS_NS::identity(h,current);
  if(!e&&(!expected->valid||current.size!=expected->size||current.lastWrite!=expected->lastWrite||
          current.info.VolumeSerialNumber!=expected->info.VolumeSerialNumber||
          std::memcmp(current.info.FileId.Identifier,expected->info.FileId.Identifier,sizeof(current.info.FileId.Identifier))))
   e=ERROR_REVISION_MISMATCH;
 }
 if(!e)e=TC_SYS_DISPOSE(h);TC_SYS_CLOSE(h);return e;}
inline Result clean(const Location&l,const Scan&s){Result r{l.id,0,0,0,0};
 if(l.recycleBin){const auto drives=parts(l.path);
  for(auto&f:s.files){bool known=false;for(auto&d:drives)known=known||same(d,f.path);if(!known){++r.refused;continue;}
   if(SUCCEEDED(TC_SYS_RECYCLE_EMPTY(f.path,SHERB_NOCONFIRMATION|SHERB_NOPROGRESSUI|SHERB_NOSOUND))){r.deleted+=size_t(f.items);r.freed+=f.bytes;}else ++r.refused;}
  return r;}
 // A part is cleaned only if its root still resolves to the place the scan saw, is not a drive or share root, and its folder is still not a link.
 struct Seg{std::wstring base,pat,root;bool recurse,ok;};std::vector<Seg> segs;const auto ps=parts(l.path);
 for(size_t i=0;i<ps.size();++i){Seg g;g.recurse=splitPart(ps[i],g.base,g.pat);g.ok=false;const std::wstring saved=i<s.roots.size()?s.roots[i]:std::wstring();std::wstring now;
  if(!saved.empty()&&!shallow(saved)){g.ok=partState(l,g.base,g.root,now)==0&&same(g.root,saved)&&!isLink(g.base);}
  segs.push_back(g);}
 std::map<std::wstring,size_t> dirs; // emptied-folder candidates: folder -> segment
 for(auto&f:s.files){size_t at=segs.size();
  for(size_t i=0;i<segs.size()&&at==segs.size();++i){const auto&g=segs[i];if(!inside(f.path,g.base))continue;
   if(g.recurse||(same(f.path.substr(0,f.path.rfind(L'\\')),g.base)&&wild(g.pat.c_str(),f.path.c_str()+f.path.rfind(L'\\')+1)))at=i;}
  if(at==segs.size()||!segs[at].ok){++r.refused;continue;}
  const DWORD e=removeIn(f.path,segs[at].root,&f.identity);
  if(!e){++r.deleted;r.freed+=f.bytes;if(segs[at].recurse)for(auto d=f.path.substr(0,f.path.rfind(L'\\'));inside(d,segs[at].base);d.resize(d.rfind(L'\\')))if(!dirs.emplace(d,at).second)break;}
  else if(gone(e)){} // already gone: nothing to do
  else if(e==ERROR_REVISION_MISMATCH)++r.changed;
  else if(busy(e))++r.inUse;else ++r.refused;}
 // Deepest first, so a folder emptied by its subfolder goes too. A folder that still holds something (a skipped file) just refuses to go.
 std::vector<std::pair<std::wstring,size_t>> order(dirs.begin(),dirs.end());std::sort(order.begin(),order.end(),[](const auto&a,const auto&b){return a.first.size()>b.first.size();});
 for(auto&d:order)removeIn(d.first,segs[d.second].root);
 return r;}

// ---- summary and bench log ----
inline std::wstring mb(ULONGLONG bytes){wchar_t t[40];swprintf_s(t,L"%.1f MB",double(bytes)/1e6);return t;}
inline std::wstring summary(const std::vector<Result>&rs){size_t d=0,u=0,f=0,c=0;ULONGLONG freed=0;for(auto&r:rs){d+=r.deleted;u+=r.inUse;f+=r.refused;c+=r.changed;freed+=r.freed;}
 std::wstring out=L"Deleted "+std::to_wstring(d)+(d==1?L" item":L" items")+L", freed "+mb(freed)+L".\r\n";
 if(c)out+=std::to_wstring(c)+L" skipped: changed since Scan or identity could not be verified.\r\n";
 if(u)out+=std::to_wstring(u)+L" in use (skipped).\r\n";if(f)out+=std::to_wstring(f)+L" refused (outside the folder or could not be removed).\r\n";return out;}
// One bench-log row per clean: {now, WayClean, location names, "", "", "", freed N MB | failed: ...}. Nothing deleted although something was skipped is a failure.
inline void logRun(const std::vector<Location>&all,const std::vector<Result>&rs){std::wstring names;size_t d=0,bad=0;ULONGLONG freed=0;
 for(auto&r:rs){for(auto&l:all)if(l.id==r.location)names+=(names.empty()?L"":L", ")+std::wstring(l.name);d+=r.deleted;bad+=r.inUse+r.refused+r.changed;freed+=r.freed;}
 logLine({bench_log::now(),L"WayClean",names,L"",L"",L"",d==0&&bad?L"failed: nothing deleted ("+std::to_wstring(bad)+L" skipped)":L"freed "+mb(freed)});}
}
