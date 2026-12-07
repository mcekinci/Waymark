// Waymark Support handles portable maintenance and older Home shortcuts.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <cstdio>
#include "architecture.hpp"
#include "native_ui.hpp"
#include "packed_runtime.hpp"
#include "tool_links.hpp"
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"gdi32.lib")
static std::wstring moduleDir(){std::vector<wchar_t>b(32768);DWORD n=GetModuleFileNameW(nullptr,b.data(),(DWORD)b.size());if(!n||n>=b.size())return {};std::wstring s(b.data(),n);auto p=s.find_last_of(L"\\/");return p==s.npos?L"":s.substr(0,p+1);}
static bool validFile(const std::wstring& p){DWORD a=GetFileAttributesW(p.c_str());return a!=INVALID_FILE_ATTRIBUTES&&!(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));}
static bool normalize(const std::wstring& input,std::wstring& out){std::vector<wchar_t>b(32768);DWORD n=GetFullPathNameW(input.c_str(),(DWORD)b.size(),b.data(),nullptr);if(!n||n>=b.size())return false;out.assign(b.data(),n);return true;}
static void tell(const std::wstring&instruction,const std::wstring&content,PCWSTR icon){ui::notify(nullptr,L"Waymark",instruction.c_str(),content.c_str(),icon);}
// Packed Portable removes its local cache through the protected maintenance component.
static int removeFromPc(){
 if(PlainEdition()){tell(L"Remove the extracted Waymark folder.",L"Your reports and images remain where you saved them.",TD_INFORMATION_ICON);return 3;}
 if(!PackedMaintenance()){tell(L"Nothing to remove.",L"Remove from this PC applies to the packed portable edition. The installed edition has its own uninstaller.",TD_INFORMATION_ICON);return 3;}
 if(StartPackedRemoval())return 0;
 tell(L"Waymark could not start removal.",L"Reopen the packed copy and try again.",TD_ERROR_ICON);
 return 5;
}
static int repair(){if(PlainEdition()){tell(L"Re-extract the complete Waymark package.",L"Choose a new folder for the extracted tools.",TD_INFORMATION_ICON);return 3;}if(!PackedMaintenance()){tell(L"Nothing to repair.",L"Repair Waymark files applies to the portable edition. Reinstall Waymark to repair an installed copy.",TD_INFORMATION_ICON);return 3;}
 if(!EnsurePackedComponent(nullptr,L"repair")){tell(L"Some Waymark files could not be repaired.",L"Check the free space on this drive, or extract the portable edition again.",TD_WARNING_ICON);return 4;}
 return 0;} // the launcher itself reports the verified files
static int openHome(){const auto a=DetectArchitecture(GetProcAddress,GetModuleHandleW);std::wstring p;
 if(a!=SuiteArchitecture::X64&&a!=SuiteArchitecture::X86){tell(L"Waymark runs on x64 and x86 Windows.",L"This PC has an ARM processor.",TD_INFORMATION_ICON);return 3;}
 if(!normalize(moduleDir()+(a==SuiteArchitecture::X64?L"..\\..\\Legacy\\X64\\WaymarkHome.exe":L"..\\..\\Legacy\\X86\\WaymarkHome.exe"),p)||!validFile(p)){tell(L"Waymark Home is missing.",L"Extract the complete Waymark package and keep its Apps folder together.",TD_ERROR_ICON);return 4;}
 return tool_links::open(nullptr,p,L"",L"Waymark Home")?0:5;}
static int selftest(const wchar_t* path);
static int dispatch(int count,const wchar_t* const* args){
 const std::wstring first=count>1?args[1]:L"";
 if(count==3&&first==L"--self-test")return selftest(args[2]);
 if(count==2&&first==L"--repair")return repair();
 if(count==2&&first==L"--remove-from-pc")return removeFromPc();
 return count==1?openHome():2;
}
static int selftest(const wchar_t* path){
 FILE* f=nullptr;if(_wfopen_s(&f,path,L"wb")||!f)return 2;
 const wchar_t* args[]={L"WaymarkSupport.exe",L"--open",nullptr};
 bool rejected=true;
 for(auto name:{L"sensors",L"crash",L"data",L"partitions"}){
  args[2]=name;rejected=dispatch(3,args)==2&&rejected;
 }
 std::wstring absolute;
 const bool canonical=normalize(moduleDir()+L"..\\..\\Legacy\\WaymarkHome.exe",absolute)&&absolute.find(L"..\\")==std::wstring::npos;
 fprintf(f,"%s: retired routes are rejected and Home paths are canonical; no tools launched.\n",rejected&&canonical?"PASS":"FAIL");
 fclose(f);return rejected&&canonical?0:1;
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,LPWSTR,int){
 int count=0;auto args=CommandLineToArgvW(GetCommandLineW(),&count);if(!args)return 2;
 ui::awareness();const int result=dispatch(count,args);LocalFree(args);return result;
}
