#pragma once
// Where the portable edition keeps its unpacked tools, and the quick start-up check of them.
#include "secure_launch.hpp"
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
struct Choice {std::wstring path,reason;};
inline Choice chooseCache(const std::wstring& localAppData,const std::wstring& name,size_t limit=120) {
 const auto home=localAppData+L"\\Waymark";
 const auto path=home+L"\\"+name;
 if(localAppData.empty())return {{},L"Windows did not provide a Local AppData folder."};
 if(path.size()>limit)return {{},L"The portable cache path exceeds the supported length: "+path};
 secure_launch::DirectoryChain local;
 if(!local.open(localAppData)||local.path!=localAppData)return {{},L"Waymark could not safely open "+localAppData+L"."};
 if(!CreateDirectoryW(home.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)
  return {{},L"Waymark could not create "+home+L"."};
 if(!local.open(home))return {{},L"Waymark could not safely open "+home+L"."};
 return {path,{}};
}
inline std::wstring choose(const std::wstring&,const std::wstring& localAppData,const std::wstring& name,size_t limit=120) {
 return chooseCache(localAppData,name,limit).path;
}
inline bool holdCache(const std::wstring& path,secure_launch::DirectoryChain& chain) {
 const auto slash=path.find_last_of(L'\\');
 if(slash==path.npos||!chain.open(path.substr(0,slash)))return false;
 if(!secure_launch::createProtectedDirectory(path)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
 secure_launch::DirectoryChain held;
 if(!held.open(path,READ_CONTROL))return false;
 if(!secure_launch::protectedObject(held.parents.back().value,true))return false;
 chain=std::move(held);
 return true;
}
struct Fact {unsigned long long size=0,written=0;std::wstring digest;};
using Stamp=std::map<std::wstring,Fact>; // relative name -> what it was when its SHA-256 last matched
inline bool facts(const std::wstring&path,Fact&f){WIN32_FILE_ATTRIBUTE_DATA a{};if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&a)||(a.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return false;
 f.size=(static_cast<unsigned long long>(a.nFileSizeHigh)<<32)|a.nFileSizeLow;f.written=(static_cast<unsigned long long>(a.ftLastWriteTime.dwHighDateTime)<<32)|a.ftLastWriteTime.dwLowDateTime;return true;}
inline std::wstring stampPath(const std::wstring&root){return root+L"\\.waymark-verified";}
inline Stamp readStamp(const std::wstring&root){Stamp s;HANDLE h=CreateFileW(stampPath(root).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);if(h==INVALID_HANDLE_VALUE)return s;LARGE_INTEGER size{};
 if(GetFileSizeEx(h,&size)&&size.QuadPart>0&&size.QuadPart<(16<<20)){std::wstring text(size_t(size.QuadPart/2),L'\0');DWORD got=0;if(ReadFile(h,text.data(),DWORD(size.QuadPart),&got,nullptr)){
  for(size_t at=0;at<text.size();){auto end=text.find(L'\n',at);if(end==std::wstring::npos)end=text.size();auto line=text.substr(at,end-at);at=end+1;size_t a=line.find(L'\t'),b=a==std::wstring::npos?a:line.find(L'\t',a+1),c=b==std::wstring::npos?b:line.find(L'\t',b+1);if(c==std::wstring::npos)continue;
   Fact f;f.size=wcstoull(line.substr(a+1,b-a-1).c_str(),nullptr,10);f.written=wcstoull(line.substr(b+1,c-b-1).c_str(),nullptr,10);f.digest=line.substr(c+1);s[line.substr(0,a)]=f;}}}
 CloseHandle(h);return s;}
// Written to a side file first and swapped in, so a crash never leaves a half stamp that could vouch for a bad file.
inline bool writeStamp(const std::wstring&root,const Stamp&s){std::wstring text;for(auto&e:s)text+=e.first+L"\t"+std::to_wstring(e.second.size)+L"\t"+std::to_wstring(e.second.written)+L"\t"+e.second.digest+L"\n";
 const auto side=stampPath(root)+L".new-"+std::to_wstring(GetCurrentProcessId())+L"-"+
     std::to_wstring(GetTickCount64());
 HANDLE h=CreateFileW(side.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_HIDDEN,nullptr);
 if(h==INVALID_HANDLE_VALUE)return false;
 DWORD wrote=0;const DWORD bytes=DWORD(text.size()*sizeof(wchar_t));
 const bool ready=WriteFile(h,text.data(),bytes,&wrote,nullptr)&&wrote==bytes&&FlushFileBuffers(h);
 CloseHandle(h);
 const bool ok=ready&&MoveFileExW(side.c_str(),stampPath(root).c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
 if(!ok)DeleteFileW(side.c_str());
 return ok;}
// shortcut: size + last-write time stand in for the full SHA-256 on later starts (the home is as trusted as Waymark.exe
// itself); "Repair Waymark files" and any mismatch fall back to the full hash.
// Open each entry without following reparse points. Remove the object by its held handle.
inline size_t removePinnedTree(const std::wstring& path){
 secure_launch::Handle entry(CreateFileW(path.c_str(),DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,
      OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));
 BY_HANDLE_FILE_INFORMATION attributes{};
 if(!entry||!GetFileInformationByHandle(entry.value,&attributes))return 1;
 size_t failed=0;
 if((attributes.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))==FILE_ATTRIBUTE_DIRECTORY){
  WIN32_FIND_DATAW child{};
  HANDLE search=FindFirstFileW((path+L"\\*").c_str(),&child);
  if(search==INVALID_HANDLE_VALUE){if(GetLastError()!=ERROR_FILE_NOT_FOUND)return 1;}
  else{
   do{
    if(wcscmp(child.cFileName,L".")&&wcscmp(child.cFileName,L".."))
     failed+=removePinnedTree(path+L"\\"+child.cFileName);
   }while(FindNextFileW(search,&child));
   if(GetLastError()!=ERROR_NO_MORE_FILES)++failed;
   FindClose(search);
  }
 }
 FILE_DISPOSITION_INFO disposition{TRUE};
 return failed?failed:!SetFileInformationByHandle(entry.value,FileDispositionInfo,&disposition,sizeof(disposition));
}
inline size_t removeTree(const std::wstring& path){
 const auto slash=path.find_last_of(L'\\');
 secure_launch::DirectoryChain parents;
 if(slash==path.npos||!parents.open(path.substr(0,slash==2?3:slash)))return 1;
 return removePinnedTree(path);
}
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
