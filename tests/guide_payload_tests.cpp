#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <cassert>
#include <cstring>
#include <iostream>
extern "C" void __cdecl GuideOpen(BYTE*,unsigned,unsigned);
std::wstring supplied,opened;bool fallback=false,allowOpen=true;INT_PTR result=33;unsigned count=0;
DWORD WINAPI Name(HMODULE,LPWSTR out,DWORD size){if(supplied.empty())return 0;if(supplied.size()>=size)return size;wcscpy_s(out,size,supplied.c_str());return (DWORD)supplied.size();}
HINSTANCE WINAPI Open(HWND,LPCWSTR verb,LPCWSTR path,LPCWSTR,LPCWSTR,INT){assert(std::wstring(verb)==L"open");opened=path;return (HINSTANCE)result;}
int WINAPI Box(HWND,LPCWSTR text,LPCWSTR,UINT){fallback=true;assert(wcsstr(text,L"Legacy definition downloads are retired"));return IDOK;}
HMODULE WINAPI Module(LPCWSTR){return (HMODULE)1;}
FARPROC WINAPI Resolve(HMODULE,LPCSTR name){if(!strcmp(name,"GetModuleFileNameW"))return (FARPROC)Name;if(!strcmp(name,"ShellExecuteW"))return allowOpen?(FARPROC)Open:nullptr;if(!strcmp(name,"MessageBoxW"))return (FARPROC)Box;return nullptr;}
void run(const wchar_t* source,const wchar_t* expected,bool expectedFallback){supplied=source;opened.clear();fallback=false;struct {decltype(&Resolve) resolve;decltype(&Module) module;} table={Resolve,Module};GuideOpen((BYTE*)&table,0,sizeof(void*));assert(opened==expected&&fallback==expectedFallback);++count;}
int main(){run(L"C:\\Bench\\Waymark.exe",L"C:\\Bench\\Waymark-Help.html",false);run(L"D:\\Field USB\\Waymark.exe",L"D:\\Field USB\\Waymark-Help.html",false);run(L"C:\\Waymark.exe",L"C:\\Waymark-Help.html",false);run(L"D:\\M\u00fcller\\Waymark.exe",L"D:\\M\u00fcller\\Waymark-Help.html",false);run(L"",L"",true);result=31;run(L"C:\\Bench\\Waymark.exe",L"C:\\Bench\\Waymark-Help.html",true);result=33;allowOpen=false;run(L"C:\\Bench\\Waymark.exe",L"",true);std::cout<<"PASS: "<<count<<" native guide path/fallback cases; no browser or repair action launched.\n";}
