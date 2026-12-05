#pragma once
#include <windows.h>
#include <cwctype>
#include <string>
// WayMon's "All processes" sections. A process goes to the first section that fits:
// Drivers and system (the kernel's own processes), Apps (a visible window), Services (hosts a running service),
// Windows (Microsoft-signed in a Windows system directory), then Background programs (everything else).
namespace processes_ui::sections {
enum class Group {Apps,Background,Windows,Services,System,Count};
inline constexpr int count=static_cast<int>(Group::Count);
inline const wchar_t* name(Group g){static const wchar_t* names[]={L"Apps",L"Background programs",L"Windows",L"Services",L"Drivers and system"};return names[static_cast<int>(g)];}
// Sections that start folded: the technician looks at apps and background programs first.
inline bool startsClosed(Group g){return g==Group::Windows||g==Group::Services||g==Group::System;}
struct Facts {DWORD pid=0;std::wstring name,path;bool window=false,service=false,microsoft=false;};
inline std::wstring lower(std::wstring s){for(auto& c:s)c=static_cast<wchar_t>(std::towlower(c));return s;}
inline bool kernel(const Facts& f){
 if(f.pid==0||f.pid==4)return true;
 if(!f.path.empty())return false;
 const auto n=lower(f.name);
 return n==L"system"||n==L"registry"||n==L"secure system"||n==L"memory compression"||n==L"system idle process"||n==L"idle"||n==L"memcompression"||n.compare(0,5,L"vmmem")==0; /* vmmem, vmmemWSL, vmmemCmZygote: virtual machine memory */
}
inline bool windowsFolder(const std::wstring& path){
 const auto p=lower(path);const auto slash=p.find_last_of(L'\\');
 if(slash==std::wstring::npos||p.size()<4||p[1]!=L':')return false;
 const auto dir=p.substr(2,slash-2);
 return dir==L"\\windows"||dir==L"\\windows\\system32"||dir==L"\\windows\\syswow64"||
        dir.rfind(L"\\windows\\systemapps\\",0)==0||dir.rfind(L"\\windows\\winsxs\\",0)==0;
}
inline Group classify(const Facts& f){
 if(kernel(f))return Group::System;
 if(f.window)return Group::Apps;
 if(f.service)return Group::Services;
 if(f.microsoft&&windowsFolder(f.path))return Group::Windows;
 return Group::Background;
}
// Same program in the same section folds into one row: the path, or the name when Windows does not give the path.
inline std::wstring foldKey(const Facts& f){return lower(f.path.empty()?f.name:f.path);}
}
