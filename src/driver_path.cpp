// Resolve only the bundled driver's source path. The original analyzer retains
// every signature, file-copy, service creation/start and error-handling path.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
extern "C" void* memset(void* p,int value,size_t n){auto b=static_cast<unsigned char*>(p);for(size_t i=0;i<n;++i)b[i]=static_cast<unsigned char>(value);return p;}
#ifdef _WIN64
using Assign=void* (*)(void*,const wchar_t*);
#else
using Assign=void* (__thiscall *)(void*,const wchar_t*);
#endif
extern "C" void* DriverSource(void* destination,unsigned char* image,DWORD procRva,DWORD moduleRva,DWORD assignRva){
 auto resolve=*reinterpret_cast<decltype(&::GetProcAddress)*>(image+procRva);
 auto module=*reinterpret_cast<decltype(&::GetModuleHandleW)*>(image+moduleRva);
 auto assign=*reinterpret_cast<Assign*>(image+assignRva);
 HMODULE kernel=module(L"kernel32.dll");
#define API(n) auto api_##n=reinterpret_cast<decltype(&::n)>(resolve(kernel,#n));if(!api_##n)return assign(destination,L"")
 API(GetProcessHeap);API(HeapAlloc);API(HeapFree);API(GetModuleFileNameW);
#undef API
 constexpr unsigned capacity=32768;HANDLE heap=api_GetProcessHeap();
 auto path=static_cast<wchar_t*>(api_HeapAlloc(heap,HEAP_ZERO_MEMORY,capacity*sizeof(wchar_t)));
 if(!path)return assign(destination,L"");
 DWORD n=api_GetModuleFileNameW(nullptr,path,capacity);
 bool ok=n&&n<capacity;
 if(ok){while(n&&path[n-1]!=L'\\'&&path[n-1]!=L'/')--n;ok=n&&n+11<capacity;}
 if(ok){const wchar_t name[]=L"GSProc.sys";for(unsigned i=0;i<11;++i)path[n+i]=name[i];}
#ifdef DRIVER_SOURCE_TRACE
 auto trace=reinterpret_cast<decltype(&::OutputDebugStringW)>(resolve(kernel,"OutputDebugStringW"));
 auto attributes=reinterpret_cast<decltype(&::GetFileAttributesW)>(resolve(kernel,"GetFileAttributesW"));
 if(trace){trace(L"WAYMARK_DRIVER_SOURCE");trace(ok?path:L"<unavailable>");trace(attributes&&ok&&attributes(path)!=INVALID_FILE_ATTRIBUTES?L"WAYMARK_DRIVER_FILE_EXISTS":L"WAYMARK_DRIVER_FILE_MISSING");}
#endif
 void* result=assign(destination,ok?path:L"");
 api_HeapFree(heap,0,path);return result;
}
