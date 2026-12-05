#include "../resources/build_version.hpp"
// Import-free native Help adapter. The guide is resolved beside the launcher module.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
using Resolve=FARPROC(WINAPI*)(HMODULE,LPCSTR);
using Module=HMODULE(WINAPI*)(LPCWSTR);
extern "C" void __cdecl GuideOpen(BYTE* base,unsigned resolveRva,unsigned moduleRva){
 auto resolve=*reinterpret_cast<Resolve*>(base+resolveRva);auto module=*reinterpret_cast<Module*>(base+moduleRva);
 wchar_t kernel[]={L'k',L'e',L'r',L'n',L'e',L'l',L'3',L'2',L'.',L'd',L'l',L'l',0};
 wchar_t shell[]={L's',L'h',L'e',L'l',L'l',L'3',L'2',L'.',L'd',L'l',L'l',0};
 wchar_t user[]={L'u',L's',L'e',L'r',L'3',L'2',L'.',L'd',L'l',L'l',0};
 using Filename=DWORD(WINAPI*)(HMODULE,LPWSTR,DWORD);using Open=HINSTANCE(WINAPI*)(HWND,LPCWSTR,LPCWSTR,LPCWSTR,LPCWSTR,INT);using Box=int(WINAPI*)(HWND,LPCWSTR,LPCWSTR,UINT);
 auto filename=reinterpret_cast<Filename>(resolve(module(kernel),"GetModuleFileNameW"));auto open=reinterpret_cast<Open>(resolve(module(shell),"ShellExecuteW"));auto box=reinterpret_cast<Box>(resolve(module(user),"MessageBoxW"));
 wchar_t path[1024];DWORD n=filename?filename(nullptr,path,1024):0;
 if(n&&n<1024){DWORD slash=n;while(slash&&path[slash-1]!=L'\\'&&path[slash-1]!=L'/')--slash;const wchar_t leaf[]=L"Waymark-Help.html";unsigned i=0;while(leaf[i]&&slash+i+1<1024){path[slash+i]=leaf[i];++i;}path[slash+i]=0;if(!leaf[i]&&open&&reinterpret_cast<INT_PTR>(open(nullptr,L"open",path,nullptr,nullptr,SW_SHOWNORMAL))>32)return;}
 if(box)box(nullptr,L"Waymark quick guide\n\nWDIAG offers Quick check, Full check, Thermal check and Stability for the CPU, memory, storage, heat and crashes under load. Custom picks each test. Choose a check, start, then review the findings test by test. Saved legacy scanner/repair configurations and unconfigured PE handoff remain blocked.\n\nLegacy definition downloads are retired. Use a supported current scanner for malware diagnosis.\n\nThe full guide is Waymark-Help.html beside the Waymark program.",L"Waymark - Guide",MB_OK|MB_ICONINFORMATION);
}
