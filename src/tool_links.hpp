#pragma once
#include "checked_tool_launch.hpp"
#include "native_ui.hpp"
#include <cstdint>
#include "tool_route_kind.hpp"

namespace tool_links {
inline constexpr const wchar_t* argument(Kind kind){
 switch(kind){
 case Kind::Volume:return L"--route-volume";
 case Kind::Dump:return L"--route-dump";
 case Kind::Repair:return L"--route-repair";
 case Kind::Program:return L"--route-program";
 case Kind::Network:return L"--route-network";
 case Kind::Temperatures:return L"--route-temperatures";
 }
 return L"";
}
inline std::uint64_t number(std::wstring_view text){
 if(text.empty()||text.size()>20)return 0;
 std::uint64_t result=0;
 for(const auto ch:text){
  if(ch<L'0'||ch>L'9'||result>(UINT64_MAX-(ch-L'0'))/10)return 0;
  result=result*10+(ch-L'0');
 }
 return result;
}
// A route may be followed by "--from <finding id>": the saved finding that led here (WayLog to WayFix).
inline std::uint64_t route(Kind kind,const wchar_t* command=GetCommandLineW()){
 int count=0;
 auto args=CommandLineToArgvW(command,&count);
 const bool shape=args&&(count==3||(count==5&&!wcscmp(args[3],L"--from")));
 const auto value=shape&&!wcscmp(args[1],argument(kind))?number(args[2]):0;
 if(args)LocalFree(args);
 if(kind==Kind::Volume)return value>=1&&value<=26?value:0;
 if(kind==Kind::Temperatures)return value==1?value:0;
 if(kind==Kind::Repair)return value<=MAXDWORD?value:0;
 return value;
}
inline std::wstring encode(Kind kind,std::uint64_t value){
 return value?std::wstring(argument(kind))+L" "+std::to_wstring(value):L"";
}
inline bool findingId(std::wstring_view s){return s.size()==32&&s.find_first_not_of(L"0123456789abcdef")==s.npos;}
// encode() plus the finding that led here; a route that is empty, or an id that is not one, is passed on unchanged.
inline std::wstring withFrom(const std::wstring& args,const std::wstring& finding){
 return args.empty()||!findingId(finding)?args:args+L" --from "+finding;
}
inline std::wstring from(const wchar_t* command=GetCommandLineW()){
 int count=0;
 auto args=CommandLineToArgvW(command,&count);
 std::wstring id=args&&count==5&&!wcsncmp(args[1],L"--route-",8)&&!wcscmp(args[3],L"--from")&&findingId(args[4])?args[4]:L"";
 if(args)LocalFree(args);
 return id;
}
inline std::uint64_t identity(std::wstring name){
 const auto slash=name.find_last_of(L"\\/");
 if(slash!=name.npos)name.erase(0,slash+1);
 if(name.empty()||name.size()>255)return 0;
 std::wstring folded(name.size(),L'\0');
 if(LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_LOWERCASE,name.c_str(),static_cast<int>(name.size()),
                  folded.data(),static_cast<int>(folded.size()),nullptr,nullptr,0)<=0)return 0;
 std::uint64_t value=14695981039346656037ull;
 for(const wchar_t c:folded){value^=static_cast<std::uint16_t>(c);value*=1099511628211ull;}
 return value;
}
inline unsigned volume(std::wstring_view text){
 if(text.size()!=2||text[1]!=L':')return 0;
 const auto letter=text[0]>=L'a'&&text[0]<=L'z'?text[0]-L'a'+L'A':text[0];
 return letter>=L'A'&&letter<=L'Z'?static_cast<unsigned>(letter-L'A'+1):0;
}
inline constexpr const wchar_t* arch(){
#if defined(_M_ARM64)
 return L"ARM64";
#elif defined(_WIN64)
 return L"X64";
#else
 return L"X86";
#endif
}
inline std::wstring path(const wchar_t* group,const wchar_t* executable){
 return checked_tools::root()+L"\\Apps\\"+group+L"\\"+arch()+L"\\"+executable;
}
inline bool open(HWND owner,const std::wstring& target,const std::wstring& args,const std::wstring& name){
 const auto error=checked_tools::start(checked_tools::root(),target,args.c_str());
 if(!error||error==ERROR_CANCELLED)return true;
 const auto detail=error==ERROR_INVALID_IMAGE_HASH?checked_tools::blocked(name):
      L"Windows could not start the tool. Error "+std::to_wstring(error)+L".";
 ui::notify(owner,L"Waymark",(L"Could not open "+name).c_str(),detail.c_str(),TD_ERROR_ICON);
 return false;
}
}
