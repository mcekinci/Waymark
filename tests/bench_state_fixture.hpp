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
// settings.ini calls (Preferences and the report folder since 0.9.8.5) use the same map, keyed by file/section/name.
inline DWORD WINAPI profileGet(LPCWSTR section,LPCWSTR name,LPCWSTR fallback,LPWSTR out,DWORD size,LPCWSTR file){
 std::wstring v=fallback?fallback:L"";
 if(readFail!=L"*"&&readFail!=name){auto i=values.find(std::wstring(file)+L"/"+section+L"/"+name);if(i!=values.end())v.assign((const wchar_t*)i->second.bytes.data(),i->second.bytes.size()/sizeof(wchar_t));}
 if(!size)return 0;v=v.substr(0,size-1);memcpy(out,v.c_str(),(v.size()+1)*sizeof(wchar_t));return DWORD(v.size());}
inline BOOL WINAPI profileSet(LPCWSTR section,LPCWSTR name,LPCWSTR text,LPCWSTR file){
 if(!section||!name)return TRUE;
 if(fail==L"*"||fail==name){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
 const auto key=std::wstring(file)+L"/"+section+L"/"+name;
 if(!text)values.erase(key);else if(drop!=name)values[key]={REG_SZ,std::vector<BYTE>((const BYTE*)text,(const BYTE*)(text+wcslen(text)))};
 return TRUE;}
inline BOOL WINAPI open(HWND){return !clipboardBusy;}
inline BOOL WINAPI empty(){return TRUE;}
inline BOOL WINAPI close(){return TRUE;}
inline HANDLE WINAPI put(UINT format,HANDLE data){if(format!=CF_UNICODETEXT)return nullptr;auto p=(const wchar_t*)GlobalLock(data);if(!p)return nullptr;clipboard=p;GlobalUnlock(data);GlobalFree(data);return data;}
}
#define RegSetKeyValueW fixture::set
#define RegGetValueW fixture::get
// Only tests that fail settings-file writes on purpose fake the file; others need it on disk.
#ifdef FIXTURE_FAKE_SETTINGS_FILE
#define GetPrivateProfileStringW fixture::profileGet
#define WritePrivateProfileStringW fixture::profileSet
#endif
#define OpenClipboard fixture::open
#define EmptyClipboard fixture::empty
#define CloseClipboard fixture::close
#define SetClipboardData fixture::put
