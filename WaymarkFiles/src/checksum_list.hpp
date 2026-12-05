#pragma once
// SHA-256 checksum lists: "Create SHA-256 list" hashes every file under a folder into <folder>.sha256 beside it (inside a
// drive root, as checksums.sha256); "Verify against list" reports files that are missing, changed or extra. The list uses
// the sha256sum format ("<hash> *<relative/path>", UTF-8), so other tools can check it too. Links are not followed.
#include <windows.h>
#include <bcrypt.h>
#include "filesystem_root.hpp"
#include <algorithm>
#include <cctype>
#include <map>
#include <string>
#include <vector>
#pragma comment(lib,"bcrypt.lib")
#pragma comment(lib,"user32.lib")
namespace checksum_list {
enum class Kind { Missing, Changed, Extra, Unreadable };
struct Problem { std::wstring relative; Kind kind; DWORD error; };
struct Result { unsigned files=0; ULONGLONG bytes=0; std::vector<Problem> problems; bool canceled=false,listFailed=false; DWORD listError=0; size_t listErrorLine=0; };
inline std::wstring listPath(std::wstring folder){const bool root=IsFilesystemRoot(folder);while(!folder.empty()&&(folder.back()==L'\\'||folder.back()==L'/'))folder.pop_back();
 return root?folder+L"\\checksums.sha256":folder+L".sha256";}
// Lowercase hex SHA-256 of a file's data; false (with the Windows error set) when it cannot be read.
inline bool hashFile(const std::wstring&path,std::wstring&hex,const volatile LONG*cancel,ULONGLONG&bytes){
 HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);if(f==INVALID_HANDLE_VALUE)return false;
 BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE h=nullptr;bool ok=BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0&&BCryptCreateHash(alg,&h,nullptr,0,nullptr,0,0)>=0;
 std::vector<BYTE> buffer(1<<20);DWORD got=0,error=ok?0:ERROR_NOT_SUPPORTED;
 while(ok){if(cancel&&*cancel){ok=false;error=ERROR_CANCELLED;break;}if(!ReadFile(f,buffer.data(),DWORD(buffer.size()),&got,nullptr)){ok=false;error=GetLastError();break;}if(!got)break;bytes+=got;if(BCryptHashData(h,buffer.data(),got,0)<0){ok=false;error=ERROR_NOT_SUPPORTED;}}
 BYTE digest[32]{};if(ok)ok=BCryptFinishHash(h,digest,32,0)>=0;
 if(h)BCryptDestroyHash(h);if(alg)BCryptCloseAlgorithmProvider(alg,0);CloseHandle(f);
 if(!ok){SetLastError(error?error:ERROR_NOT_SUPPORTED);return false;}
 static const wchar_t digits[]=L"0123456789abcdef";hex.clear();for(BYTE b:digest){hex+=digits[b>>4];hex+=digits[b&15];}return true;}
// Every file under root (relative paths, links skipped), except the list itself. Unreadable folders become problems.
inline void files(const std::wstring&root,const std::wstring&relative,const std::wstring&skip,std::vector<std::wstring>&out,Result&r,const volatile LONG*cancel,unsigned depth=0){
 if(cancel&&*cancel)return;if(depth>256){r.problems.push_back({relative,Kind::Unreadable,ERROR_DIRECTORY});return;}const auto dir=relative.empty()?root:root+L"\\"+relative;WIN32_FIND_DATAW d{};HANDLE f=FindFirstFileW((dir+L"\\*").c_str(),&d);
 if(f==INVALID_HANDLE_VALUE){if(GetLastError()!=ERROR_FILE_NOT_FOUND)r.problems.push_back({relative,Kind::Unreadable,GetLastError()});return;}
 do{if(cancel&&*cancel){FindClose(f);return;}const std::wstring n=d.cFileName;if(n==L"."||n==L".."||(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))continue;const auto rel=relative.empty()?n:relative+L"\\"+n;
  if(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)files(root,rel,skip,out,r,cancel,depth+1);else if(_wcsicmp((root+L"\\"+rel).c_str(),skip.c_str()))out.push_back(rel);}while(FindNextFileW(f,&d));
 const DWORD error=GetLastError();FindClose(f);if(error!=ERROR_NO_MORE_FILES)r.problems.push_back({relative,Kind::Unreadable,error});}
inline std::string utf8(const std::wstring&w){std::string s(size_t(WideCharToMultiByte(CP_UTF8,0,w.c_str(),int(w.size()),nullptr,0,nullptr,nullptr)),'\0');WideCharToMultiByte(CP_UTF8,0,w.c_str(),int(w.size()),s.data(),int(s.size()),nullptr,nullptr);return s;}
inline std::wstring wide(const std::string&s){std::wstring w(size_t(MultiByteToWideChar(CP_UTF8,0,s.c_str(),int(s.size()),nullptr,0)),L'\0');MultiByteToWideChar(CP_UTF8,0,s.c_str(),int(s.size()),w.data(),int(w.size()));return w;}
inline std::wstring trimmed(std::wstring folder){while(folder.size()>3&&(folder.back()==L'\\'||folder.back()==L'/'))folder.pop_back();if(folder.size()==3&&folder.back()==L'\\')folder.pop_back();return folder;}
// Written to a side file and swapped in, so an interrupted run never leaves half a list.
inline Result create(const std::wstring&folder,const volatile LONG*cancel=nullptr,bool replace=false){Result r;const auto root=trimmed(folder),list=listPath(folder);std::vector<std::wstring> all;files(root,L"",list,all,r,cancel);
 if(cancel&&*cancel){r.canceled=true;return r;}
 if(!r.problems.empty()){r.listFailed=true;r.listError=r.problems.front().error;return r;}
 std::sort(all.begin(),all.end(),[](const std::wstring&a,const std::wstring&b){return _wcsicmp(a.c_str(),b.c_str())<0;});std::string text;
 for(auto&rel:all){if(cancel&&*cancel){r.canceled=true;return r;}std::wstring hex;if(!hashFile(root+L"\\"+rel,hex,cancel,r.bytes)){if(cancel&&*cancel){r.canceled=true;return r;}r.problems.push_back({rel,Kind::Unreadable,GetLastError()});continue;}
  auto slash=rel;std::replace(slash.begin(),slash.end(),L'\\',L'/');text+=utf8(hex)+" *"+utf8(slash)+"\n";++r.files;}
 if(cancel&&*cancel){r.canceled=true;return r;}
 if(!r.problems.empty()){r.listFailed=true;r.listError=r.problems.front().error;return r;}
 std::wstring side;HANDLE h=INVALID_HANDLE_VALUE;
 for(unsigned attempt=0;attempt<100;++attempt){side=list+L".new-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(attempt);
  h=CreateFileW(side.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(h!=INVALID_HANDLE_VALUE||GetLastError()!=ERROR_FILE_EXISTS&&GetLastError()!=ERROR_ALREADY_EXISTS)break;}
 if(h==INVALID_HANDLE_VALUE){r.listFailed=true;r.listError=GetLastError();return r;}
 DWORD wrote=0;bool ok=WriteFile(h,text.data(),DWORD(text.size()),&wrote,nullptr)&&wrote==text.size()&&FlushFileBuffers(h);DWORD error=GetLastError();
 if(!CloseHandle(h)&&ok){ok=false;error=GetLastError();}
 if(cancel&&*cancel){DeleteFileW(side.c_str());r.canceled=true;return r;}
 if(ok&&!MoveFileExW(side.c_str(),list.c_str(),MOVEFILE_WRITE_THROUGH|(replace?MOVEFILE_REPLACE_EXISTING:0))){ok=false;error=GetLastError();}
 if(!ok){r.listFailed=true;r.listError=error?error:ERROR_WRITE_FAULT;DeleteFileW(side.c_str());}return r;}
using Entries=std::map<std::wstring,std::string>;

struct CaseLess {
 bool operator()(const std::wstring& left,const std::wstring& right) const {
  return CompareStringOrdinal(left.c_str(),-1,right.c_str(),-1,TRUE)==CSTR_LESS_THAN;
 }
};

inline bool relativePath(const std::wstring& path) {
 if(path.empty()||path.find_first_of(L":\r\n")!=path.npos||path.find(L'\0')!=path.npos)return false;
 size_t at=0;
 for(;;){
  const auto next=path.find(L'\\',at);
  const auto part=path.substr(at,next-at);
  if(part.empty()||part==L"."||part==L"..")return false;
  if(next==path.npos)return true;
  at=next+1;
 }
}

// Returns a one-based line number on malformed text or a conflicting digest.
inline size_t parse(const std::string& text,Entries& entries) {
 size_t at=text.compare(0,3,"\xef\xbb\xbf")==0?3:0;
 size_t number=0;
 while(at<text.size()){
  auto end=text.find('\n',at);
  if(end==text.npos)end=text.size();
  auto line=text.substr(at,end-at);
  at=end+1;
  ++number;
  if(!line.empty()&&line.back()=='\r')line.pop_back();
  if(line.find_first_not_of(" \t")==line.npos)continue;
  if(line.size()<67||line[64]!=' '||(line[65]!='*'&&line[65]!=' '))return number;
  auto digest=line.substr(0,64);
  if(!std::all_of(digest.begin(),digest.end(),[](unsigned char c){return std::isxdigit(c)!=0;}))return number;
  std::transform(digest.begin(),digest.end(),digest.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
  const auto name=line.substr(66);
  const int length=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,name.data(),static_cast<int>(name.size()),nullptr,0);
  if(!length)return number;
  auto path=wide(name);
  std::replace(path.begin(),path.end(),L'/',L'\\');
  if(!relativePath(path))return number;
  const auto inserted=entries.emplace(path,digest);
  if(!inserted.second&&inserted.first->second!=digest)return number;
 }
 return 0;
}

inline Result verify(const std::wstring&folder,const volatile LONG*cancel=nullptr){
 Result r;
 const auto root=trimmed(folder),list=listPath(folder);
 HANDLE h=CreateFileW(list.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
 if(h==INVALID_HANDLE_VALUE){r.listFailed=true;r.listError=GetLastError();return r;}
 LARGE_INTEGER size{};
 std::string text;
 if(!GetFileSizeEx(h,&size)){r.listFailed=true;r.listError=GetLastError();CloseHandle(h);return r;}
 if(size.QuadPart>(256ll<<20)){r.listFailed=true;r.listError=ERROR_FILE_TOO_LARGE;CloseHandle(h);return r;}
 text.resize(size_t(size.QuadPart));
 DWORD got=0;
 const BOOL read=ReadFile(h,text.data(),DWORD(text.size()),&got,nullptr);
 const DWORD error=read?ERROR_HANDLE_EOF:GetLastError();
 CloseHandle(h);
 if(!read||got!=text.size()){r.listFailed=true;r.listError=error;return r;}
 if(cancel&&*cancel){r.canceled=true;return r;}
 Entries expected;
 r.listErrorLine=parse(text,expected);
 if(r.listErrorLine){r.listFailed=true;r.listError=ERROR_INVALID_DATA;return r;}
 std::vector<std::wstring> all;
 files(root,L"",list,all,r,cancel);
 if(cancel&&*cancel){r.canceled=true;return r;}
 std::map<std::wstring,size_t,CaseLess> diskCounts;
 std::map<std::wstring,std::vector<std::wstring>,CaseLess> expectedNames;
 for(const auto& path:all)++diskCounts[path];
 for(const auto& entry:expected)expectedNames[entry.first].push_back(entry.first);
 for(const auto& rel:all){
  if(cancel&&*cancel){r.canceled=true;return r;}
  auto it=expected.find(rel);
  if(it==expected.end()&&diskCounts.at(rel)==1){
   const auto aliases=expectedNames.find(rel);
   if(aliases!=expectedNames.end()&&aliases->second.size()==1)it=expected.find(aliases->second.front());
  }
  if(it==expected.end()){r.problems.push_back({rel,Kind::Extra,0});continue;}
  const auto want=it->second;
  expected.erase(it);
  std::wstring hex;
  if(!hashFile(root+L"\\"+rel,hex,cancel,r.bytes)){
   if(cancel&&*cancel){r.canceled=true;return r;}
   r.problems.push_back({rel,Kind::Unreadable,GetLastError()});
   continue;
  }
  ++r.files;
  if(utf8(hex)!=want)r.problems.push_back({rel,Kind::Changed,0});
 }
 if(cancel&&*cancel){r.canceled=true;return r;}
 for(const auto& entry:expected)r.problems.push_back({entry.first,Kind::Missing,0});
 return r;
}
inline const wchar_t*label(Kind k){return k==Kind::Missing?L"Missing (in the list, not on disk)":k==Kind::Changed?L"Changed (SHA-256 differs)":k==Kind::Extra?L"Extra (not in the list)":L"Could not be read";}
}
