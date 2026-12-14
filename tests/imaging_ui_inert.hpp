#pragma once
// Inert boundaries for UI geometry/lifecycle tests: no host registry, taskbar, power or device inventory.
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shobjidl.h>
#include <filesystem>
#include <string>
namespace image_ui_inert {
inline HRESULT WINAPI noCom(REFCLSID,LPUNKNOWN,DWORD,REFIID,LPVOID* result){*result=nullptr;return E_NOINTERFACE;}
inline LSTATUS WINAPI noRegGet(HKEY,LPCWSTR,LPCWSTR,DWORD,LPDWORD,PVOID,LPDWORD){return ERROR_FILE_NOT_FOUND;}
inline LSTATUS WINAPI noRegOpen(HKEY,LPCWSTR,DWORD,REGSAM,PHKEY){return ERROR_FILE_NOT_FOUND;}
inline LSTATUS WINAPI noRegCreate(HKEY,LPCWSTR,DWORD,LPWSTR,DWORD,REGSAM,const LPSECURITY_ATTRIBUTES,PHKEY,LPDWORD){return ERROR_ACCESS_DENIED;}
inline LSTATUS WINAPI noRegDelete(HKEY,LPCWSTR){return ERROR_FILE_NOT_FOUND;}
inline EXECUTION_STATE WINAPI noAwake(EXECUTION_STATE){return 0;}
inline BOOL WINAPI noFlash(PFLASHWINFO){return TRUE;}
inline std::filesystem::path prepare(){wchar_t temp[32768]{};GetTempPathW(32768,temp);auto base=std::filesystem::path(temp)/(L"Waymark-inert-imaging-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));std::filesystem::create_directories(base/L"Images");std::filesystem::create_directories(base/L"Local");SetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",(base/L"Runtime").c_str());SetEnvironmentVariableW(L"LOCALAPPDATA",(base/L"Local").c_str());return base;}
}
#define CoCreateInstance image_ui_inert::noCom
#define RegGetValueW image_ui_inert::noRegGet
#define RegOpenKeyExW image_ui_inert::noRegOpen
#define RegCreateKeyExW image_ui_inert::noRegCreate
#define RegDeleteTreeW image_ui_inert::noRegDelete
#define FlashWindowEx image_ui_inert::noFlash
