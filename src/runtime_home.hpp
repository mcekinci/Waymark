#pragma once
// Where the portable edition keeps its unpacked tools, and the quick start-up check of them.
#include <windows.h>
#include <cwchar>
#include <map>
#include <string>
#include <vector>
namespace runtime_home {
// Opt-in diagnostic. Each process has its own log in the active runtime.
// The monotonic timestamps can be compared across launcher and Home processes.
struct StartupTiming {
 const bool enabled=GetEnvironmentVariableW(L"WAYMARK_STARTUP_TIMING",nullptr,0)>0;
 HANDLE file=INVALID_HANDLE_VALUE;
 ULONGLONG clock()const{
  if(!enabled)return 0;
  LARGE_INTEGER now{},hz{};QueryPerformanceCounter(&now);QueryPerformanceFrequency(&hz);
  return static_cast<ULONGLONG>(double(now.QuadPart)*1000000.0/double(hz.QuadPart));
 }
 const ULONGLONG start=clock();
 ~StartupTiming(){if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);}
 void open(const std::wstring& root){
  if(!enabled||file!=INVALID_HANDLE_VALUE||root.empty())return;
  const auto path=root+L"\\.waymark-startup-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(start)+L".log";
  file=CreateFileW(path.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
 }
 void record(const wchar_t* phase,ULONGLONG began,const wchar_t* entry=L"")const{
  if(file==INVALID_HANDLE_VALUE)return;
  const auto end=clock();
  wchar_t row[512]{};
  const int n=swprintf_s(row,L"%llu\t%llu\t%ls\t%ls\n",end,end-began,phase,entry);
  DWORD wrote{};
  if(n>0)WriteFile(file,row,DWORD(n*sizeof(wchar_t)),&wrote,nullptr);
 }
};
inline bool writableFolder(const std::wstring&dir){if(!CreateDirectoryW(dir.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
 HANDLE h=CreateFileW((dir+L"\\.waymark-write-probe").c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);if(h==INVALID_HANDLE_VALUE)return false;CloseHandle(h);return true;}
// This PC's own disk first (%LOCALAPPDATA%\Waymark): started from a USB stick, the tools still unpack once per PC and
// then load from the fast internal drive, or use the portable data folder beside Waymark.exe when
// local app data is missing, read-only or too deep for the unpacked paths.
inline std::wstring choose(const std::wstring&exeDir,const std::wstring&localAppData,const std::wstring&name,size_t limit=120){
 const auto local=localAppData+L"\\Waymark";if(!localAppData.empty()&&local.size()+1+name.size()<=limit&&writableFolder(local))return local+L"\\"+name;
 const auto beside=exeDir+L"\\Waymark-Data";if(beside.size()+1+name.size()<=limit&&writableFolder(beside))return beside+L"\\"+name;
 return {};}
struct Fact {unsigned long long size=0,written=0;std::wstring digest;};
using Stamp=std::map<std::wstring,Fact>; // relative name -> what it was when its SHA-256 last matched
inline bool facts(const std::wstring&path,Fact&f){WIN32_FILE_ATTRIBUTE_DATA a{};if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&a)||(a.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return false;
 f.size=(static_cast<unsigned long long>(a.nFileSizeHigh)<<32)|a.nFileSizeLow;f.written=(static_cast<unsigned long long>(a.ftLastWriteTime.dwHighDateTime)<<32)|a.ftLastWriteTime.dwLowDateTime;return true;}
inline std::wstring stampPath(const std::wstring&root){return root+L"\\.waymark-verified";}
inline Stamp readStamp(const std::wstring&root){Stamp s;HANDLE h=CreateFileW(stampPath(root).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);if(h==INVALID_HANDLE_VALUE)return s;LARGE_INTEGER size{};
 if(GetFileSizeEx(h,&size)&&size.QuadPart>0&&size.QuadPart<(16<<20)){std::wstring text(size_t(size.QuadPart/2),L'\0');DWORD got=0;if(ReadFile(h,text.data(),DWORD(size.QuadPart),&got,nullptr)){
  for(size_t at=0;at<text.size();){auto end=text.find(L'\n',at);if(end==std::wstring::npos)end=text.size();auto line=text.substr(at,end-at);at=end+1;size_t a=line.find(L'\t'),b=a==std::wstring::npos?a:line.find(L'\t',a+1),c=b==std::wstring::npos?b:line.find(L'\t',b+1);if(c==std::wstring::npos)continue;
   Fact f;f.size=wcstoull(line.substr(a+1,b-a-1).c_str(),nullptr,10);f.written=wcstoull(line.substr(b+1,c-b-1).c_str(),nullptr,10);f.digest=line.substr(c+1);s[line.substr(0,a)]=f;}}}
 CloseHandle(h);return s;}
// Written to a side file first and swapped in, so a crash never leaves a half stamp that could vouch for a bad file.
inline bool writeStamp(const std::wstring&root,const Stamp&s){std::wstring text;for(auto&e:s)text+=e.first+L"\t"+std::to_wstring(e.second.size)+L"\t"+std::to_wstring(e.second.written)+L"\t"+e.second.digest+L"\n";
 const auto side=stampPath(root)+L".new";HANDLE h=CreateFileW(side.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_HIDDEN,nullptr);if(h==INVALID_HANDLE_VALUE)return false;DWORD wrote=0;const DWORD bytes=DWORD(text.size()*sizeof(wchar_t));
 const bool ok=WriteFile(h,text.data(),bytes,&wrote,nullptr)&&wrote==bytes;CloseHandle(h);return ok&&MoveFileExW(side.c_str(),stampPath(root).c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);}
// shortcut: size + last-write time stand in for the full SHA-256 on later starts (the home is as trusted as Waymark.exe
// itself); "Repair Waymark files" and any mismatch fall back to the full hash.
// Deletes a folder tree without following junctions or symbolic links; returns how many entries could not be removed.
// The folder passed in is checked too: a junction there is removed itself, never entered.
inline size_t removeTree(const std::wstring&dir){const DWORD rootAttributes=GetFileAttributesW(dir.c_str());
 if(rootAttributes!=INVALID_FILE_ATTRIBUTES&&(rootAttributes&FILE_ATTRIBUTE_REPARSE_POINT))return RemoveDirectoryW(dir.c_str())?0:1;
 size_t failed=0;WIN32_FIND_DATAW d{};HANDLE f=FindFirstFileW((dir+L"\\*").c_str(),&d);
 if(f!=INVALID_HANDLE_VALUE){do{const std::wstring n=d.cFileName;if(n==L"."||n==L"..")continue;const auto p=dir+L"\\"+n;const bool folder=(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0,link=(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)!=0;
  if(folder&&!link)failed+=removeTree(p);else{SetFileAttributesW(p.c_str(),FILE_ATTRIBUTE_NORMAL);if(folder?!RemoveDirectoryW(p.c_str()):!DeleteFileW(p.c_str()))++failed;}}while(FindNextFileW(f,&d));FindClose(f);}
 SetFileAttributesW(dir.c_str(),FILE_ATTRIBUTE_NORMAL);if(!RemoveDirectoryW(dir.c_str()))++failed;return failed;}
// True when a program has a file in this tree open: a running exe cannot be opened for writing with no sharing (a folder
// holding one can still be renamed, so a rename does not tell). Nothing is changed.
inline bool inUse(const std::wstring&dir){bool busy=false;WIN32_FIND_DATAW d{};HANDLE f=FindFirstFileW((dir+L"\\*").c_str(),&d);if(f==INVALID_HANDLE_VALUE)return false;
 do{const std::wstring n=d.cFileName;if(n==L"."||n==L".."||(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))continue;const auto p=dir+L"\\"+n;
  if(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)busy=inUse(p);else{HANDLE h=CreateFileW(p.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);else busy=GetLastError()==ERROR_SHARING_VIOLATION;}}while(!busy&&FindNextFileW(f,&d));
 FindClose(f);return busy;}
// Unpacked copies of other Waymark builds of the same kind in this home are removed, so an
// update does not leave the old build on the PC. Only folders carrying Waymark's own stamp are touched, copies of this build
// (including its fresh-folder fallbacks) are kept, and so is a copy holding network drivers the user imported.
// A build that is still open is left for a later start.
inline size_t sweepOld(const std::wstring&home,const std::wstring&kind,const std::wstring&current){std::vector<std::wstring> old;WIN32_FIND_DATAW d{};HANDLE f=FindFirstFileW((home+L"\\"+kind+L"*").c_str(),&d);if(f==INVALID_HANDLE_VALUE)return 0;
 do{const std::wstring n=d.cFileName;if(!(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||n.compare(0,current.size(),current)==0)continue;const auto p=home+L"\\"+n;
  if(GetFileAttributesW(stampPath(p).c_str())==INVALID_FILE_ATTRIBUTES)continue;bool imported=false;for(auto a:{L"X64",L"X86",L"ARM64"})imported|=GetFileAttributesW((p+L"\\Drivers\\Network\\"+a+L"\\Imported-user").c_str())!=INVALID_FILE_ATTRIBUTES;if(!imported&&!inUse(p))old.push_back(p);}while(FindNextFileW(f,&d));FindClose(f);
 size_t removed=0;for(auto&p:old)removed+=removeTree(p)==0;return removed;}
inline bool trusted(const Stamp&s,const std::wstring&root,const std::wstring&name,const std::wstring&digest){auto it=s.find(name);if(it==s.end()||it->second.digest!=digest)return false;Fact now;return facts(root+L"\\"+name,now)&&now.size==it->second.size&&now.written==it->second.written;}
}
