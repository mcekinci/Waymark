// Only mock Win32 dispatch is used: never launch a child, dialog or diagnostics.
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <cassert>
#include <cstring>
#include <string>
#include <cstdio>
#include "../src/face_launch_payload.cpp"
namespace {
bool moduleOk=true,createOk=true,fileOk=true,filenameOk=true,allocateOk=true,apiOk=true;
unsigned launches=0,boxes=0,closes=0;
std::wstring expected=L"C:\\Portable suite\\Apps\\Legacy\\X64\\WaymarkWdiag.exe";
HMODULE WINAPI Module(LPCWSTR name){return moduleOk?reinterpret_cast<HMODULE>(INT_PTR(name[0]==L'k'?1:2)):nullptr;}
DWORD WINAPI Filename(HMODULE module,LPWSTR out,DWORD count){assert(!module);if(!filenameOk)return count;std::wstring path=L"C:\\Portable suite\\Apps\\Legacy\\X64\\Waymark.exe";assert(path.size()+1<count);memcpy(out,path.c_str(),(path.size()+1)*2);return DWORD(path.size());}
DWORD WINAPI Attributes(LPCWSTR path){assert(path==expected);return fileOk?FILE_ATTRIBUTE_NORMAL:INVALID_FILE_ATTRIBUTES;}
LPVOID WINAPI Allocate(LPVOID address,SIZE_T bytes,DWORD kind,DWORD protect){return allocateOk?VirtualAlloc(address,bytes,kind,protect):nullptr;}
BOOL WINAPI Create(LPCWSTR path,LPWSTR command,LPSECURITY_ATTRIBUTES p,LPSECURITY_ATTRIBUTES t,BOOL inherit,DWORD flags,LPVOID environment,LPCWSTR directory,LPSTARTUPINFOW start,LPPROCESS_INFORMATION info){
 assert(path==expected&&std::wstring(command)==L"\""+expected+L"\"");assert(!p&&!t&&!inherit&&!flags&&!environment);assert(std::wstring(directory)==L"C:\\Portable suite\\Apps\\Legacy\\X64\\");assert(start->cb==sizeof(*start)&&!start->dwFlags&&!start->hStdInput&&!start->hStdOutput&&!start->hStdError);
 ++launches;if(!createOk)return FALSE;info->hProcess=reinterpret_cast<HANDLE>(3);info->hThread=reinterpret_cast<HANDLE>(4);return TRUE;
}
BOOL WINAPI Close(HANDLE handle){assert(handle==reinterpret_cast<HANDLE>(3)||handle==reinterpret_cast<HANDLE>(4));++closes;return TRUE;}
int WINAPI Box(HWND owner,LPCWSTR text,LPCWSTR title,UINT){assert(!owner&&wcsstr(text,L"No diagnostic test was started")&&wcsstr(title,L"WDIAG"));++boxes;return IDOK;}
FARPROC WINAPI Resolve(HMODULE module,LPCSTR name){
 if(!module)return nullptr;
 if(!strcmp(name,"MessageBoxW"))return reinterpret_cast<FARPROC>(Box);
 if(!apiOk)return nullptr;
 if(!strcmp(name,"GetModuleFileNameW"))return reinterpret_cast<FARPROC>(Filename);
 if(!strcmp(name,"GetFileAttributesW"))return reinterpret_cast<FARPROC>(Attributes);
 if(!strcmp(name,"VirtualAlloc"))return reinterpret_cast<FARPROC>(Allocate);
 if(!strcmp(name,"VirtualFree"))return reinterpret_cast<FARPROC>(VirtualFree);
 if(!strcmp(name,"CreateProcessW"))return reinterpret_cast<FARPROC>(Create);
 if(!strcmp(name,"CloseHandle"))return reinterpret_cast<FARPROC>(Close);
 assert(false);return nullptr;
}
}
int main(){
 struct {decltype(&Resolve) resolve;decltype(&Module) module;} apis{Resolve,Module};
 auto call=[&]{FaceOpen(reinterpret_cast<BYTE*>(&apis),0,sizeof(void*));};
 call();assert(launches==1&&closes==2&&!boxes);
 createOk=false;call();assert(launches==2&&closes==2&&boxes==1);createOk=true;
 fileOk=false;call();assert(launches==2&&boxes==2);fileOk=true;
 filenameOk=false;call();assert(launches==2&&boxes==3);filenameOk=true;
 allocateOk=false;call();assert(launches==2&&boxes==4);allocateOk=true;
 apiOk=false;call();assert(launches==2&&boxes==5);apiOk=true;
 moduleOk=false;call();assert(launches==2&&boxes==5);
 std::puts("PASS FACE launcher: exact quoted sibling GUI, no arguments/elevation/inheritance, handle cleanup and safe failures; no process launched");
}
