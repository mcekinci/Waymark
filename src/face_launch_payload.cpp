// Import-free Start WDIAG adapter. Opens the owned GUI only; never starts a test.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
using FaceResolve=FARPROC(WINAPI*)(HMODULE,LPCSTR);
using FaceModule=HMODULE(WINAPI*)(LPCWSTR);
extern "C" void __cdecl FaceOpen(BYTE* base,unsigned resolveRva,unsigned moduleRva){
 auto resolve=*reinterpret_cast<FaceResolve*>(base+resolveRva);auto module=*reinterpret_cast<FaceModule*>(base+moduleRva);
 auto kernel=module(L"kernel32.dll"),user=module(L"user32.dll");
 using Filename=DWORD(WINAPI*)(HMODULE,LPWSTR,DWORD);using Attributes=DWORD(WINAPI*)(LPCWSTR);
 using Allocate=LPVOID(WINAPI*)(LPVOID,SIZE_T,DWORD,DWORD);using Release=BOOL(WINAPI*)(LPVOID,SIZE_T,DWORD);
 using Create=BOOL(WINAPI*)(LPCWSTR,LPWSTR,LPSECURITY_ATTRIBUTES,LPSECURITY_ATTRIBUTES,BOOL,DWORD,LPVOID,LPCWSTR,LPSTARTUPINFOW,LPPROCESS_INFORMATION);
 using Close=BOOL(WINAPI*)(HANDLE);using Box=int(WINAPI*)(HWND,LPCWSTR,LPCWSTR,UINT);
 auto box=user?reinterpret_cast<Box>(resolve(user,"MessageBoxW")):nullptr;
 if(kernel){
  auto filename=reinterpret_cast<Filename>(resolve(kernel,"GetModuleFileNameW"));auto attributes=reinterpret_cast<Attributes>(resolve(kernel,"GetFileAttributesW"));
  auto allocate=reinterpret_cast<Allocate>(resolve(kernel,"VirtualAlloc"));auto release=reinterpret_cast<Release>(resolve(kernel,"VirtualFree"));
  auto create=reinterpret_cast<Create>(resolve(kernel,"CreateProcessW"));auto close=reinterpret_cast<Close>(resolve(kernel,"CloseHandle"));
  if(filename&&attributes&&allocate&&release&&create&&close){
   constexpr unsigned capacity=32768;
   auto path=static_cast<wchar_t*>(allocate(nullptr,3*capacity*sizeof(wchar_t),MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
   if(path){
    auto command=path+capacity,directory=command+capacity;DWORD n=filename(nullptr,path,capacity);bool opened=false;
    if(n&&n<capacity){
     DWORD slash=n;while(slash&&path[slash-1]!=L'\\'&&path[slash-1]!=L'/')--slash;
     const wchar_t* leaf=L"WaymarkWdiag.exe";unsigned i=0;while(slash&&leaf[i]&&slash+i+3<capacity){path[slash+i]=leaf[i];++i;}
     if(slash&&!leaf[i]){
      path[slash+i]=0;for(DWORD j=0;j<slash;++j)directory[j]=path[j];directory[slash]=0;
      command[0]=L'"';DWORD j=0;while(path[j]){command[j+1]=path[j];++j;}command[j+1]=L'"';command[j+2]=0;
      DWORD flags=attributes(path);
      if(flags!=INVALID_FILE_ATTRIBUTES&&!(flags&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))){
       STARTUPINFOW start;for(unsigned k=0;k<sizeof(start);++k)reinterpret_cast<volatile BYTE*>(&start)[k]=0;start.cb=sizeof(start);PROCESS_INFORMATION process;
       if(create(path,command,nullptr,nullptr,FALSE,0,nullptr,directory,&start,&process)){close(process.hThread);close(process.hProcess);opened=true;}
      }
     }
    }
    release(path,0,MEM_RELEASE);if(opened)return;
   }
  }
 }
 if(box)box(nullptr,L"Waymark WDIAG could not open. Reopen the portable suite or check that WaymarkWdiag.exe is present in the Waymark runtime.\n\nNo diagnostic test was started.",L"Waymark WDIAG",MB_OK|MB_ICONWARNING|MB_TASKMODAL);
}
