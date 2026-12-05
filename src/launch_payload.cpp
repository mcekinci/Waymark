// Local suite launcher, shared by historical command handlers and root executables.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#ifdef AUTO_ARCH_ENTRY
#include "architecture.hpp"
#define SUITE_LAYOUT_HINT L"\r\n\r\nKeep the complete Apps folder beside Waymark.exe.\r\n\r\n"
#else
#define SUITE_LAYOUT_HINT L"\r\n\r\nKeep the complete Apps folder beside the architecture launchers.\r\n\r\n"
#endif
#ifndef LAUNCH_PAYLOAD_TEST
extern "C" void* memset(void* p,int v,size_t n){auto b=static_cast<unsigned char*>(p);for(size_t i=0;i<n;++i)b[i]=static_cast<unsigned char>(v);return p;}
extern "C" void* memcpy(void* p,const void* s,size_t n){auto b=static_cast<unsigned char*>(p);auto a=static_cast<const unsigned char*>(s);for(size_t i=0;i<n;++i)b[i]=a[i];return p;}
#endif
constexpr unsigned capacity=32768;
struct Buffers{wchar_t module[capacity],path[capacity],directory[capacity],line[capacity+64],error[capacity+512];};
static unsigned Length(const wchar_t* s){unsigned n=0;while(s[n])++n;return n;}
static bool Copy(wchar_t* out,unsigned limit,const wchar_t* s){unsigned n=Length(s);if(n>=limit)return false;for(unsigned i=0;i<=n;++i)out[i]=s[i];return true;}
static bool Append(wchar_t* out,unsigned limit,const wchar_t* s){unsigned n=Length(out);return n<limit&&Copy(out+n,limit-n,s);}
static const wchar_t* Route(unsigned route,bool root){
#ifdef _WIN64
#ifdef HOME_ENTRY
#ifdef NATIVE_HOME_ENTRY
 if(root&&route==0)return L"..\\..\\Legacy\\X64\\WaymarkHome.exe";
#else
 if(root&&route==0)return L"..\\..\\Legacy\\X64\\WaymarkHome.exe";
#endif
#endif
 if(root)return route==0?L"Apps\\Legacy\\X64\\WaymarkHome.exe":route==5||route==6?L"Apps\\Files\\X64\\WaymarkFileManager.exe":nullptr;
 if(route==5||route==6)return L"..\\..\\Files\\X64\\WaymarkFileManager.exe";
#else
#ifdef HOME_ENTRY
#ifdef NATIVE_HOME_ENTRY
 if(root&&route==0)return L"..\\..\\Legacy\\X86\\WaymarkHome.exe";
#else
 if(root&&route==0)return L"..\\..\\Legacy\\X86\\WaymarkHome.exe";
#endif
#endif
 if(root)return route==0?L"Apps\\Legacy\\X86\\WaymarkHome.exe":route==5||route==6?L"Apps\\Files\\X86\\WaymarkFileManager.exe":nullptr;
 if(route==5||route==6)return L"..\\..\\Files\\X86\\WaymarkFileManager.exe";
#endif
 if(route==1)return L"startup-manager.exe";
 if(route==8)return L"Processes\\WaymarkProcesses.exe";
 if(route==3)return L"system-updater.exe";
 return nullptr;
}
static bool Launch(decltype(&::GetProcAddress) resolve,decltype(&::GetModuleHandleW) module,unsigned route,bool root){
 HMODULE kernel=module(L"kernel32.dll"),user=module(L"user32.dll");if(!kernel)return false;
 auto load=reinterpret_cast<decltype(&::LoadLibraryW)>(resolve(kernel,"LoadLibraryW"));if(!user&&load)user=load(L"user32.dll");
#define API(n) auto api_##n=reinterpret_cast<decltype(&::n)>(resolve(kernel,#n));if(!api_##n)return false
 API(GetProcessHeap);API(HeapAlloc);API(HeapFree);API(GetModuleFileNameW);API(GetFullPathNameW);API(GetFileAttributesW);API(CreateProcessW);API(CloseHandle);API(GetLastError);
#undef API
 auto message=user?reinterpret_cast<decltype(&::MessageBoxW)>(resolve(user,"MessageBoxW")):nullptr;
 auto format=reinterpret_cast<decltype(&::FormatMessageW)>(resolve(kernel,"FormatMessageW"));
#ifdef AUTO_ARCH_ENTRY
 SuiteArchitecture architecture=DetectArchitecture(resolve,module);
 const wchar_t* relative=root?ArchitectureRoute(architecture,route):Route(route,false);
 if(!relative){if(message)message(nullptr,
  architecture==SuiteArchitecture::Arm64?L"Waymark runs on x64 and x86 Windows. This PC has an ARM processor.":
  L"Could not identify a supported Windows architecture. Use Start.bat from the complete suite as a native-script fallback.",
  L"Waymark - architecture unavailable",MB_OK|MB_ICONWARNING);return false;}
#else
 const wchar_t* relative=Route(route,root);if(!relative)return false;
#endif
 HANDLE heap=api_GetProcessHeap();auto b=static_cast<Buffers*>(api_HeapAlloc(heap,HEAP_ZERO_MEMORY,sizeof(Buffers)));if(!b)return false;
 DWORD error=ERROR_BAD_PATHNAME,n=0;bool ok=false;
 n=api_GetModuleFileNameW(nullptr,b->module,capacity);ok=n&&n<capacity;
 if(ok){while(n&&b->module[n-1]!=L'\\'&&b->module[n-1]!=L'/')--n;b->module[n]=0;ok=n&&Append(b->module,capacity,relative);}
 if(ok){n=api_GetFullPathNameW(b->module,capacity,b->path,nullptr);ok=n&&n<capacity;}
 if(ok){DWORD a=api_GetFileAttributesW(b->path);ok=a!=INVALID_FILE_ATTRIBUTES&&!(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));if(!ok)error=a==INVALID_FILE_ATTRIBUTES?api_GetLastError():ERROR_BAD_EXE_FORMAT;}
 if(ok){Copy(b->directory,capacity,b->path);n=Length(b->directory);while(n&&b->directory[n-1]!=L'\\'&&b->directory[n-1]!=L'/')--n;b->directory[n]=0;
 Copy(b->line,capacity+64,L"\"");Append(b->line,capacity+64,b->path);Append(b->line,capacity+64,L"\"");if(route==6)Append(b->line,capacity+64,L" --toolkit");
 STARTUPINFOW si={};si.cb=sizeof(si);PROCESS_INFORMATION pi={};ok=api_CreateProcessW(b->path,b->line,nullptr,nullptr,FALSE,0,nullptr,b->directory,&si,&pi)!=FALSE;
 if(ok){api_CloseHandle(pi.hThread);api_CloseHandle(pi.hProcess);}else{
  error=api_GetLastError();
  // CreateProcess cannot start a requireAdministrator application from the
  // unelevated root launcher. Let Windows request consent only for error 740.
  // Keep the original manifest, explicit executable, mode and working directory.
  if(error==ERROR_ELEVATION_REQUIRED&&load){
   HMODULE shell=module(L"shell32.dll");if(!shell)shell=load(L"shell32.dll");
   auto execute=shell?reinterpret_cast<decltype(&::ShellExecuteExW)>(resolve(shell,"ShellExecuteExW")):nullptr;
   if(execute){SHELLEXECUTEINFOW info={};info.cbSize=sizeof(info);
    info.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
    info.lpVerb=L"runas";info.lpFile=b->path;info.lpParameters=route==6?L"--toolkit":nullptr;
    info.lpDirectory=b->directory;info.nShow=SW_SHOWNORMAL;
    ok=execute(&info)!=FALSE;
    if(ok){if(info.hProcess)api_CloseHandle(info.hProcess);}else error=api_GetLastError();
   }
  }
 }}
 if(!ok&&message){Copy(b->error,capacity+512,L"Could not open this suite application:\r\n");Append(b->error,capacity+512,b->path[0]?b->path:b->module);
 Append(b->error,capacity+512,error==ERROR_CANCELLED?
  L"\r\n\r\nAdministrator approval was cancelled. This application was not started.\r\n\r\n":
  error==ERROR_ELEVATION_REQUIRED?L"\r\n\r\nThis application requires administrator approval.\r\n\r\n":
  SUITE_LAYOUT_HINT);unsigned at=Length(b->error);
 if(format)format(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,error,0,b->error+at,capacity+512-at,nullptr);
 message(nullptr,b->error,L"Waymark - application could not start",MB_OK|MB_ICONWARNING);}
 api_HeapFree(heap,0,b);return ok;
}
extern "C" int SuiteLaunch(unsigned char* image,DWORD getProcRva,DWORD getModuleRva,unsigned route){
 auto resolve=*reinterpret_cast<decltype(&::GetProcAddress)*>(image+getProcRva);auto module=*reinterpret_cast<decltype(&::GetModuleHandleW)*>(image+getModuleRva);
 return Launch(resolve,module,route,false)?0:1;
}
#ifdef ROOT_ENTRY
extern "C" void WINAPI SuiteEntry(){
 unsigned route=0;const wchar_t* command=GetCommandLineW();bool quoted=false;unsigned at=0;
 while(command[at]&&(quoted||(command[at]!=L' '&&command[at]!=L'\t'))){if(command[at]==L'"')quoted=!quoted;++at;}
 while(command[at]){while(command[at]==L' '||command[at]==L'\t')++at;const wchar_t* flag=command+at;unsigned length=0;
 while(command[at]&&command[at]!=L' '&&command[at]!=L'\t'){++at;++length;}
 const wchar_t* choices[]={L"--files",L"--toolkit"};
 for(unsigned i=0;i<sizeof(choices)/sizeof(choices[0]);++i){unsigned j=0;while(j<length&&choices[i][j]&&flag[j]==choices[i][j])++j;if(j==length&&!choices[i][j])route=i==0?5:6;}}
 ExitProcess(Launch(GetProcAddress,GetModuleHandleW,route,true)?0:1);
}
#endif
