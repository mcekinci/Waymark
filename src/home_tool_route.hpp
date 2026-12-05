#pragma once
#include "home_model.hpp"
#include <windows.h>
#include <shellapi.h>
#include <limits>
#include <optional>
#include <string>

namespace home {
inline constexpr std::size_t WayLateTool=16, WayMonTool=17;
constexpr const wchar_t* InspectProcess=L"--inspect-process";
struct InspectedProcess {DWORD pid=0; std::uint64_t created=0;};

template<class Number> bool routeNumber(const wchar_t* text,Number& value){
 value=0;
 if(!text||!*text)return false;
 for(auto p=text;*p;++p){
  if(*p<L'0'||*p>L'9')return false;
  const auto digit=static_cast<Number>(*p-L'0');
  if(value>((std::numeric_limits<Number>::max)()-digit)/10)return false;
  value=value*10+digit;
 }
 return value!=0;
}
inline std::optional<InspectedProcess> inspectProcess(const wchar_t* pid,const wchar_t* created){
 InspectedProcess result;
 if(!routeNumber(pid,result.pid)||!routeNumber(created,result.created))return {};
 return result;
}
inline std::wstring inspectArguments(InspectedProcess process){
 return std::wstring(InspectProcess)+L" "+std::to_wstring(process.pid)+L" "+std::to_wstring(process.created);
}
inline std::wstring connectedToolPath(std::wstring module,std::size_t from,std::size_t to){
 if((from!=WayMonTool||to!=WayLateTool)&&(from!=WayLateTool||to!=WayMonTool))return {};
 const auto slash=module.find_last_of(L"\\/");
 if(slash==std::wstring::npos)return {};
 module.resize(slash+1);
#if defined(_M_ARM64)
 const auto path=arm64ToolPath(static_cast<int>(to));
#elif defined(_WIN64)
 const auto path=tools[to].x64;
#else
 const auto path=tools[to].x86;
#endif
 if(!path||!*path)return {};
 if(from==WayMonTool)module+=L"..\\";
#ifdef _WIN64
 else module+=L"..\\..\\Legacy\\X64\\";
#else
 else module+=L"..\\..\\Legacy\\X86\\";
#endif
 wchar_t target[32768]{};
 const DWORD n=GetFullPathNameW((module+path).c_str(),static_cast<DWORD>(std::size(target)),target,nullptr);
 return n&&n<std::size(target)?target:L"";
}
inline std::wstring availableConnectedTool(std::size_t from,std::size_t to){
 wchar_t module[32768]{};
 const DWORD n=GetModuleFileNameW(nullptr,module,static_cast<DWORD>(std::size(module)));
 if(!n||n>=std::size(module))return {};
 auto path=connectedToolPath(std::wstring(module,n),from,to);
 if(path.empty())return {};
 const auto attributes=GetFileAttributesW(path.c_str());
 return attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))?path:L"";
}
inline bool openConnectedTool(HWND owner,const std::wstring& path,const wchar_t* args=nullptr){
 if(path.empty())return false;
 const auto folder=path.substr(0,path.find_last_of(L'\\'));
 SHELLEXECUTEINFOW open{};
 open.cbSize=sizeof(open);open.hwnd=owner;open.fMask=SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
 open.lpFile=path.c_str();open.lpParameters=args;open.lpDirectory=folder.c_str();open.nShow=SW_SHOWNORMAL;
 return ShellExecuteExW(&open)||GetLastError()==ERROR_CANCELLED;
}
}
