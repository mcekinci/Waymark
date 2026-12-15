#pragma once
#include <windows.h>
#include <shlobj.h>
#include <string>
#include <string_view>
#include <algorithm>
#include <regex>
#include <vector>
#include "bench_log.hpp"
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"advapi32.lib")

namespace report_privacy {
// Never disclose a complete short serial, even when it fits in the suffix.
inline std::wstring maskedSerial(const std::wstring& serial){
 if(serial.empty())return {};
 return serial.size()<=4?L"...":L"..."+serial.substr(serial.size()-4);
}
inline std::wstring maskKnown(std::wstring text,const std::wstring& serial){
 if(serial.size()<4)return text;
 const auto mask=maskedSerial(serial);
 for(size_t i=0;i+serial.size()<=text.size();){
  if(_wcsnicmp(text.data()+i,serial.c_str(),serial.size())){++i;continue;}
  text.replace(i,serial.size(),mask);i+=mask.size();
 }
 return text;
}
inline std::wstring localRoot(){
 wchar_t path[MAX_PATH]{};
 if(FAILED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,SHGFP_TYPE_CURRENT,path))||
    path[1]!=L':'||path[2]!=L'\\')return {};
 const wchar_t drive[]={path[0],L':',L'\\',L'\0'};
 const UINT type=GetDriveTypeW(drive);
 return type==DRIVE_FIXED||type==DRIVE_RAMDISK?std::wstring(path)+L"\\Waymark":L"";
}

inline bool separator(wchar_t c){return c==L'\\'||c==L'/';}

using ProfileRoots=std::vector<std::wstring>;

inline size_t pathPrefix(std::wstring_view path){
 return path.size()>=4&&separator(path[0])&&separator(path[1])&&
        (path[2]==L'?'||path[2]==L'.')&&separator(path[3])?4:0;
}

inline const ProfileRoots& profileRoots(){
 static const auto roots=[]{
  ProfileRoots result;
  wchar_t profile[MAX_PATH]{};
  if(SUCCEEDED(SHGetFolderPathW(nullptr,CSIDL_PROFILE,nullptr,SHGFP_TYPE_CURRENT,profile)))
   result.emplace_back(profile);
  HKEY list{};
  if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,LR"(SOFTWARE\Microsoft\Windows NT\CurrentVersion\ProfileList)",
                  0,KEY_READ|KEY_WOW64_64KEY,&list)==ERROR_SUCCESS){
   for(DWORD index=0;;++index){
    wchar_t subkey[256]{};
    DWORD length=DWORD(std::size(subkey));
    if(RegEnumKeyExW(list,index,subkey,&length,nullptr,nullptr,nullptr,nullptr)!=ERROR_SUCCESS)break;
    wchar_t path[32768]{};
    DWORD bytes=sizeof(path);
    if(RegGetValueW(list,subkey,L"ProfileImagePath",RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,
                   nullptr,path,&bytes)==ERROR_SUCCESS&&path[0])
     result.emplace_back(path);
   }
   RegCloseKey(list);
  }
  return result;
 }();
 return roots;
}

inline bool samePath(std::wstring_view a,std::wstring_view b){
 if(a.size()!=b.size())return false;
 for(size_t j=0;j<a.size();++j)
  if(!(separator(a[j])&&separator(b[j]))&&
     CompareStringOrdinal(a.data()+j,1,b.data()+j,1,TRUE)!=CSTR_EQUAL)return false;
 return true;
}

inline std::wstring redact(std::wstring_view text,const ProfileRoots& roots=profileRoots()){
 constexpr std::wstring_view pathEnd=L":*?\"<>|\r\n\t";
 std::wstring result;
 size_t copied=0;
 for(size_t i=0;i+3<=text.size();++i){
  const wchar_t drive=text[i]|0x20;
  if(drive<L'a'||drive>L'z'||text[i+1]!=L':'||!separator(text[i+2]))continue;
  const size_t start=i>=4&&pathPrefix(text.substr(i-4,4))?i-4:i;
  if(start<copied)continue;
  size_t end=i;
  const auto match=[&](const ProfileRoots& candidates){
   for(std::wstring_view root:candidates){
    root.remove_prefix(pathPrefix(root));
    while(root.size()>3&&separator(root.back()))root.remove_suffix(1);
    if(root.size()<4||root.size()>text.size()-i)continue;
    const size_t after=i+root.size();
    if(after<text.size()&&!separator(text[after])&&pathEnd.find(text[after])==pathEnd.npos)continue;
    if(after>end&&samePath(text.substr(i,root.size()),root))end=after;
   }
  };
  const auto& installed=profileRoots();
  if(&roots!=&installed)match(installed);
  match(roots);
  if(end==i&&i+9<=text.size()&&samePath(text.substr(i+3,5),L"Users")&&separator(text[i+8])){
   const size_t name=i+9;
   // A space and punctuation are legal inside a component.
   end=text.find_first_of(L"\\/:*?\"<>|\r\n\t",name);
   if(end==text.npos)end=text.size();
   // A semicolon followed by another absolute path separates report fields.
   for(size_t j=name;j<end&&j+4<text.size();++j){
    if(text[j]!=L';'||text[j+1]!=L' '||text[j+3]!=L':'||!separator(text[j+4]))continue;
    end=j;
    break;
   }
   while(end>name&&text[end-1]==L' ')--end;
   if(end==name)continue;
  }
  if(end==i)continue;
  result.append(text.substr(copied,start-copied));
  result.append(L"%USERPROFILE%");
  copied=end;
  i=end-1;
 }
 result.append(text.substr(copied));
 return result;
}

// A free-form label can contain an account name in any language. Share only a recognizable ticket reference.
inline std::wstring ticketReference(std::wstring_view label){
 static const std::wregex ticket(
     LR"((?:^|[ \t])((?:[Tt][Ii][Cc][Kk][Ee][Tt][ \t:#-]+#?(?:[A-Za-z]{1,12}-?)?[0-9]+|#[0-9]+|(?:INC|REQ|RITM|SR|CASE|WO)-?[0-9]+))(?=$|[ \t,:;)]))");
 static const std::wregex number(LR"(^([0-9]+)(?=$|[ \t,;]))");
 std::match_results<std::wstring_view::const_iterator> match;
 if(std::regex_search(label.begin(),label.end(),match,ticket)||
    std::regex_search(label.begin(),label.end(),match,number))return match[1].str();
 return {};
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

inline std::wstring forDestination(const std::wstring& file,const std::wstring& text,const std::wstring& root=localRoot(),
                                   const ProfileRoots& profiles=profileRoots()){
 return isLocal(file,root)?text:redact(text,profiles);
}
}
