#pragma once
// Compare folders: what differs between two folder trees, by name, last-write time and size. Read-only.
// "Newer" is the copy's own "Update newer" rule (a strictly later last-write time), so "Copy missing and newer" copies
// exactly the rows marked on that side. Links are listed, never followed.
#include <windows.h>
#include <algorithm>
#include <string>
#include <vector>
namespace folder_compare {
enum class Kind { OnlyLeft, OnlyRight, NewerLeft, NewerRight, Differs, Unreadable, LinkNotCompared };
struct Difference { std::wstring relative; Kind kind; bool folder; };
struct Entry { std::wstring name; bool folder,link; ULONGLONG size; FILETIME written; };
// >0 when a was written later than b. FAT stores last-write times in 2-second steps, so closer times count as equal.
inline int newer(const FILETIME&a,const FILETIME&b){const LONGLONG d=LONGLONG((ULONGLONG(a.dwHighDateTime)<<32)|a.dwLowDateTime)-LONGLONG((ULONGLONG(b.dwHighDateTime)<<32)|b.dwLowDateTime);return d>20000000?1:d<-20000000?-1:0;}
inline int order(const std::wstring&a,const std::wstring&b){return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)-CSTR_EQUAL;}
inline bool list(const std::wstring&dir,std::vector<Entry>&out){WIN32_FIND_DATAW d{};HANDLE f=FindFirstFileExW((dir+L"\\*").c_str(),FindExInfoBasic,&d,FindExSearchNameMatch,nullptr,FIND_FIRST_EX_LARGE_FETCH);
 if(f==INVALID_HANDLE_VALUE)return GetLastError()==ERROR_FILE_NOT_FOUND;
 do{const std::wstring n=d.cFileName;if(n==L"."||n==L"..")continue;out.push_back({n,(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0,(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)!=0,(ULONGLONG(d.nFileSizeHigh)<<32)|d.nFileSizeLow,d.ftLastWriteTime});}while(FindNextFileW(f,&d));
 const bool complete=GetLastError()==ERROR_NO_MORE_FILES;FindClose(f);std::sort(out.begin(),out.end(),[](const Entry&a,const Entry&b){return order(a.name,b.name)<0;});return complete;}
struct Walk {const volatile LONG*cancel;size_t limit;std::vector<Difference> out;bool limited=false;
 bool add(const std::wstring&relative,Kind kind,bool folder){if(out.size()>=limit){limited=true;return false;}out.push_back({relative,kind,folder});return true;}
 void run(const std::wstring&left,const std::wstring&right,const std::wstring&relative,unsigned depth){
  if((cancel&&*cancel)||limited)return;if(depth>128){limited=true;return;}
  std::vector<Entry> a,b;const auto from=relative.empty()?left:left+L"\\"+relative,to=relative.empty()?right:right+L"\\"+relative;
  if(!list(from,a)||!list(to,b)){add(relative,Kind::Unreadable,true);return;}
  size_t i=0,j=0;while((i<a.size()||j<b.size())&&!limited&&!(cancel&&*cancel)){
   const int c=i==a.size()?1:j==b.size()?-1:order(a[i].name,b[j].name);
   if(c<0){add(relative.empty()?a[i].name:relative+L"\\"+a[i].name,Kind::OnlyLeft,a[i].folder);++i;continue;}
   if(c>0){add(relative.empty()?b[j].name:relative+L"\\"+b[j].name,Kind::OnlyRight,b[j].folder);++j;continue;}
   const Entry&l=a[i++],&r=b[j++];const auto path=relative.empty()?l.name:relative+L"\\"+l.name;
   if(l.folder!=r.folder){add(path,Kind::Differs,false);continue;}
   if(l.link||r.link){add(path,Kind::LinkNotCompared,l.folder);continue;} // never follow targets
   if(l.folder){run(left,right,path,depth+1);continue;}
   const int t=newer(l.written,r.written);
   if(t>0)add(path,Kind::NewerLeft,false);else if(t<0)add(path,Kind::NewerRight,false);else if(l.size!=r.size)add(path,Kind::Differs,false);}}};
inline Walk compare(const std::wstring&left,const std::wstring&right,const volatile LONG*cancel=nullptr,size_t limit=5000){Walk w{cancel,limit};w.run(left,right,L"",0);return w;}
inline const wchar_t*label(Kind k){switch(k){case Kind::OnlyLeft:return L"Only on the left";case Kind::OnlyRight:return L"Only on the right";case Kind::NewerLeft:return L"Newer on the left";case Kind::NewerRight:return L"Newer on the right";
 case Kind::Differs:return L"Different size or object type (not copied)";case Kind::LinkNotCompared:return L"Link not compared (not copied)";default:return L"Could not be read";}}
}
