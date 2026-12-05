#pragma once
#include <windows.h>
#include <shlobj.h>
#include <string>
#include <string_view>
#include "bench_log.hpp"
#pragma comment(lib,"shell32.lib")

namespace report_privacy {
inline std::wstring localRoot(){
 wchar_t path[MAX_PATH]{};
 if(FAILED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,SHGFP_TYPE_CURRENT,path))||
    path[1]!=L':'||path[2]!=L'\\')return {};
 const wchar_t drive[]={path[0],L':',L'\\',L'\0'};
 const UINT type=GetDriveTypeW(drive);
 return type==DRIVE_FIXED||type==DRIVE_RAMDISK?std::wstring(path)+L"\\Waymark":L"";
}

inline bool separator(wchar_t c){return c==L'\\'||c==L'/';}

inline std::wstring redact(std::wstring_view text){
 std::wstring result;
 size_t copied=0;
 for(size_t i=0;i+9<=text.size();++i){
  const wchar_t drive=text[i]|0x20;
  if(drive<L'a'||drive>L'z'||text[i+1]!=L':'||!separator(text[i+2])||
     CompareStringOrdinal(text.data()+i+3,5,L"Users",5,TRUE)!=CSTR_EQUAL||!separator(text[i+8]))continue;
  const size_t name=i+9;
  size_t end=text.find_first_of(L"\\/:*?\"<>|\r\n\t;,)",name);
  if(end==text.npos)end=text.size();
  while(end>name&&text[end-1]==L' ')--end;
  if(end==name)continue;
  size_t start=i;
  if(i>=4&&(text.substr(i-4,4)==LR"(\\?\)"||text.substr(i-4,4)==LR"(\\.\)"))start-=4;
  result.append(text.substr(copied,start-copied));
  result.append(L"%USERPROFILE%");
  copied=end;
  i=end-1;
 }
 result.append(text.substr(copied));
 return result;
}

inline bool isLocal(const std::wstring& file,const std::wstring& root){
 if(root.empty()||!bench_log::plainFolder(root))return false;
 std::wstring full(32768,L'\0');
 const DWORD n=GetFullPathNameW(file.c_str(),DWORD(full.size()),full.data(),nullptr);
 if(!n||n>=full.size())return false;
 full.resize(n);
 const size_t separatorIndex=full.find_last_of(L"\\/");
 if(separatorIndex==full.npos)return false;
 const auto parent=full.substr(0,separatorIndex);
 if(!bench_log::plainFolder(parent))return false;
 const auto longRoot=bench_log::longPathOf(root);
 const auto longParent=bench_log::longPathOf(parent);
 if(longRoot.empty()||longParent.size()<longRoot.size()||
    CompareStringOrdinal(longRoot.c_str(),int(longRoot.size()),longParent.c_str(),int(longRoot.size()),TRUE)!=CSTR_EQUAL)return false;
 if(longParent.size()>longRoot.size()&&!separator(longParent[longRoot.size()]))return false;
 const DWORD attributes=GetFileAttributesW(full.c_str());
 if(attributes!=INVALID_FILE_ATTRIBUTES)return !(attributes&FILE_ATTRIBUTE_REPARSE_POINT);
 return GetLastError()==ERROR_FILE_NOT_FOUND;
}

inline std::wstring forDestination(const std::wstring& file,const std::wstring& text,const std::wstring& root=localRoot()){
 return isLocal(file,root)?text:redact(text);
}
}
