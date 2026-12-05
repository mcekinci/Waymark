#pragma once
#include <string>
// A root has no browsable filesystem parent; support the canonical forms returned by Windows.
inline bool IsFilesystemRoot(std::wstring path){
 while(!path.empty()&&(path.back()==L'\\'||path.back()==L'/'))path.pop_back();
 if(path.size()==2&&path[1]==L':')return true;
 if(path.rfind(L"\\\\?\\",0)==0){
  path.erase(0,4);
  if(path.size()==2&&path[1]==L':')return true;
  if(path.rfind(L"Volume{",0)==0&&path.back()==L'}'&&path.find(L'\\')==std::wstring::npos)return true;
  if(path.rfind(L"UNC\\",0)==0)path=L"\\\\"+path.substr(4);else return false;
 }
 if(path.rfind(L"\\\\",0)!=0)return false;
 const auto share=path.find(L'\\',2);
 return share!=std::wstring::npos&&share+1<path.size()&&path.find(L'\\',share+1)==std::wstring::npos;
}
