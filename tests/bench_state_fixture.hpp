#pragma once
// Inert Win32 persistence/clipboard boundary: include before the production source.
#include <windows.h>
#include <map>
#include <string>
#include <vector>
namespace fixture {
struct Value {DWORD type;std::vector<BYTE> bytes;};
inline std::map<std::wstring,Value> values;
inline std::wstring fail,drop,readFail,clipboard;
inline bool clipboardBusy=false;
inline LSTATUS WINAPI set(HKEY,LPCWSTR sub,LPCWSTR name,DWORD type,LPCVOID data,DWORD size){
 if(fail==L"*"||fail==name)return ERROR_ACCESS_DENIED;
 if(drop!=name)values[std::wstring(sub)+L"/"+name]={type,std::vector<BYTE>((const BYTE*)data,(const BYTE*)data+size)};
 return ERROR_SUCCESS;}
inline LSTATUS WINAPI get(HKEY,LPCWSTR sub,LPCWSTR name,DWORD flags,LPDWORD type,PVOID data,LPDWORD size){
 if(readFail==L"*"||readFail==name)return ERROR_ACCESS_DENIED;
 auto i=values.find(std::wstring(sub)+L"/"+name);if(i==values.end())return ERROR_FILE_NOT_FOUND;
 const auto&v=i->second;if((v.type==REG_SZ&&!(flags&RRF_RT_REG_SZ))||(v.type==REG_QWORD&&!(flags&RRF_RT_REG_QWORD)))return ERROR_UNSUPPORTED_TYPE;
 if(type)*type=v.type;if(*size<v.bytes.size()){*size=DWORD(v.bytes.size());return ERROR_MORE_DATA;}
 memcpy(data,v.bytes.data(),v.bytes.size());*size=DWORD(v.bytes.size());return ERROR_SUCCESS;}
inline BOOL WINAPI open(HWND){return !clipboardBusy;}
inline BOOL WINAPI empty(){return TRUE;}
inline BOOL WINAPI close(){return TRUE;}
inline HANDLE WINAPI put(UINT format,HANDLE data){if(format!=CF_UNICODETEXT)return nullptr;auto p=(const wchar_t*)GlobalLock(data);if(!p)return nullptr;clipboard=p;GlobalUnlock(data);GlobalFree(data);return data;}
}
#define RegSetKeyValueW fixture::set
#define RegGetValueW fixture::get
#define OpenClipboard fixture::open
#define EmptyClipboard fixture::empty
#define CloseClipboard fixture::close
#define SetClipboardData fixture::put
