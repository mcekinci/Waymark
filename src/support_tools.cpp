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
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"gdi32.lib")
static std::wstring moduleDir(){std::vector<wchar_t>b(32768);DWORD n=GetModuleFileNameW(nullptr,b.data(),(DWORD)b.size());if(!n||n>=b.size())return {};std::wstring s(b.data(),n);auto p=s.find_last_of(L"\\/");return p==s.npos?L"":s.substr(0,p+1);}
static bool validFile(const std::wstring& p){DWORD a=GetFileAttributesW(p.c_str());return a!=INVALID_FILE_ATTRIBUTES&&!(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));}
static bool normalize(const std::wstring& input,std::wstring& out){std::vector<wchar_t>b(32768);DWORD n=GetFullPathNameW(input.c_str(),(DWORD)b.size(),b.data(),nullptr);if(!n||n>=b.size())return false;out.assign(b.data(),n);return true;}
static void tell(const std::wstring&instruction,const std::wstring&content,PCWSTR icon){ui::notify(nullptr,L"Waymark",instruction.c_str(),content.c_str(),icon);}
// Starts a program; one that needs administrator rights is started through the Windows permission prompt.
static bool start(const std::wstring& path,const wchar_t* arguments,const std::wstring& name){
 const std::wstring dir=path.substr(0,path.find_last_of(L"\\/"));std::wstring line=L"\""+path+L"\"";if(arguments){line+=L" ";line+=arguments;}
 STARTUPINFOW si={};si.cb=sizeof(si);PROCESS_INFORMATION pi={};
 if(CreateProcessW(path.c_str(),&line[0],nullptr,nullptr,FALSE,0,nullptr,dir.c_str(),&si,&pi)){CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return true;}
 DWORD e=GetLastError();
 if(e==ERROR_ELEVATION_REQUIRED){SHELLEXECUTEINFOW sh={};sh.cbSize=sizeof(sh);sh.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_FLAG_NO_UI;sh.lpVerb=L"runas";sh.lpFile=path.c_str();sh.lpParameters=arguments;sh.lpDirectory=dir.c_str();sh.nShow=SW_SHOWNORMAL;if(ShellExecuteExW(&sh)){if(sh.hProcess)CloseHandle(sh.hProcess);return true;}e=GetLastError();if(e==ERROR_CANCELLED)return false;}
 wchar_t text[768],detail[512]={};FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,e,0,detail,512,nullptr);swprintf_s(text,L"Windows error %lu: %s",e,detail);tell(L"Could not open "+name+L".",text,TD_ERROR_ICON);return false;
}
// The portable edition's "Remove from this PC": the owner program removes the unpacked copy once this process has ended.
static int removeFromPc(){wchar_t owner[32768]{};if(!GetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",owner,32768)){tell(L"Nothing to remove.",L"Remove from this PC applies to the portable edition; the installed edition has its own uninstaller.",TD_INFORMATION_ICON);return 3;}
 const std::wstring line=L"--remove-from-pc --wait "+std::to_wstring(GetCurrentProcessId());return start(owner,line.c_str(),L"Waymark")?0:5;}
static int repair(){if(!PortableEdition()){tell(L"Nothing to repair.",L"Repair Waymark files applies to the portable edition. Reinstall Waymark to repair an installed copy.",TD_INFORMATION_ICON);return 3;}
 if(!EnsurePackedComponent(nullptr,L"repair")){tell(L"Some Waymark files could not be repaired.",L"Check the free space on this drive, or extract the portable edition again.",TD_WARNING_ICON);return 4;}
 return 0;} // the launcher itself reports the verified files
static int openHome(){const auto a=DetectArchitecture(GetProcAddress,GetModuleHandleW);std::wstring p;
 if(a!=SuiteArchitecture::X64&&a!=SuiteArchitecture::X86){tell(L"Waymark runs on x64 and x86 Windows.",L"This PC has an ARM processor.",TD_INFORMATION_ICON);return 3;}
 if(!normalize(moduleDir()+(a==SuiteArchitecture::X64?L"..\\..\\Legacy\\X64\\WaymarkHome.exe":L"..\\..\\Legacy\\X86\\WaymarkHome.exe"),p)||!validFile(p)){tell(L"Waymark Home is missing.",L"Extract the complete Waymark package and keep its Apps folder together.",TD_ERROR_ICON);return 4;}
 return start(p,nullptr,L"Waymark Home")?0:5;}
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
