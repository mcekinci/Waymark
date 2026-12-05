#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cassert>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
namespace registry_fixture {
struct Value {std::wstring name;DWORD type=REG_SZ;std::vector<BYTE> bytes;};
struct Binding {HKEY root;unsigned depth;};
struct Fixture {std::vector<Value> values;std::map<std::string,unsigned> calls;std::set<HKEY> handles;std::map<HKEY,Binding> bindings;std::string fail;unsigned failAt=1;LSTATUS error=ERROR_ACCESS_DENIED;bool missing=false,native32=false,stampChange=false,replacement=false;unsigned queryMutation=0;bool enumGrow=false,alwaysGrow=false,typeChange=false,oversizeSuccess=false,badName=false;std::vector<REGSAM> access;std::vector<HKEY> roots;unsigned linkDepth=0,missingDepth=0;};
inline Fixture f;
inline bool hit(const char* name){return ++f.calls[name]==f.failAt&&f.fail==name;}
inline void reset(){assert(f.handles.empty());f=Fixture{};}
inline std::vector<BYTE> bytes(const std::wstring& text){std::vector<BYTE> b((text.size()+1)*2);std::memcpy(b.data(),text.c_str(),b.size());return b;}
inline void WINAPI systemInfo(LPSYSTEM_INFO out){*out={};out->wProcessorArchitecture=f.native32?PROCESSOR_ARCHITECTURE_INTEL:PROCESSOR_ARCHITECTURE_AMD64;hit("system");}
inline LSTATUS WINAPI open(HKEY hive,LPCWSTR path,DWORD options,REGSAM access,PHKEY out){assert(options==REG_OPTION_OPEN_LINK&&(access==(KEY_QUERY_VALUE|KEY_WOW64_32KEY)||access==(KEY_QUERY_VALUE|KEY_WOW64_64KEY)));const bool root=hive==HKEY_CURRENT_USER||hive==HKEY_LOCAL_MACHINE;Binding binding{hive,1};if(root)++f.calls["walk"];else{assert(f.handles.count(hive));binding=f.bindings.at(hive);++binding.depth;}const wchar_t* names[]={L"Software",L"Microsoft",L"Windows",L"CurrentVersion"};assert(binding.depth<=5);assert(binding.depth==5?(std::wstring(path)==L"Run"||std::wstring(path)==L"RunOnce"):std::wstring(path)==names[binding.depth-1]);f.access.push_back(access);f.roots.push_back(binding.root);if(hit("open"))return f.error;if(f.missing||f.missingDepth==binding.depth)return ERROR_FILE_NOT_FOUND;auto h=reinterpret_cast<HKEY>(static_cast<UINT_PTR>(100+f.calls["open"]));f.handles.insert(h);f.bindings[h]=binding;*out=h;return 0;}
inline LSTATUS WINAPI close(HKEY h){assert(f.handles.erase(h)==1);assert(f.bindings.erase(h)==1);return hit("close")?f.error:0;}
inline LSTATUS WINAPI info(HKEY h,LPWSTR,LPDWORD,LPDWORD,LPDWORD,LPDWORD,LPDWORD,LPDWORD,LPDWORD,LPDWORD,LPDWORD,PFILETIME time){assert(f.handles.count(h)&&f.bindings.at(h).depth==5);if(hit("info"))return f.error;time->dwLowDateTime=(f.stampChange&&f.calls["info"]>1)||(f.replacement&&f.calls["walk"]>1)?2:1;time->dwHighDateTime=0;return 0;}
inline LSTATUS WINAPI enumValue(HKEY h,DWORD index,LPWSTR name,LPDWORD names,LPDWORD reserved,LPDWORD type,LPBYTE data,LPDWORD count){assert(f.handles.count(h)&&!reserved&&!data);if(hit("enum"))return f.error;if(index>=f.values.size())return ERROR_NO_MORE_ITEMS;const auto& v=f.values[index];if(*names<=v.name.size())return ERROR_MORE_DATA;std::memcpy(name,v.name.c_str(),(v.name.size()+1)*2);*names=f.badName?20000:static_cast<DWORD>(v.name.size());*type=v.type;*count=static_cast<DWORD>(v.bytes.size());return 0;}
inline LSTATUS WINAPI query(HKEY h,LPCWSTR name,LPDWORD reserved,LPDWORD type,LPBYTE data,LPDWORD count){assert(f.handles.count(h)&&!reserved);if(std::wstring(name)==L"SymbolicLinkValue"&&!data){if(hit("link"))return f.error;if(f.linkDepth==f.bindings.at(h).depth){*type=REG_LINK;*count=64;return 0;}if(f.bindings.at(h).depth<5)return ERROR_FILE_NOT_FOUND;for(const auto& v:f.values)if(v.name==name){*type=v.type;*count=static_cast<DWORD>(v.bytes.size());return 0;}return ERROR_FILE_NOT_FOUND;}assert(f.bindings.at(h).depth==5);if(hit("query"))return f.error;for(const auto& v:f.values)if(v.name==name){*type=v.type;const DWORD size=static_cast<DWORD>(v.bytes.size());if(!data){*count=size;return 0;}if(f.alwaysGrow||(f.enumGrow&&f.calls["query"]==2)){*count=size+2;return ERROR_MORE_DATA;}if(*count<size){*count=size;return ERROR_MORE_DATA;}std::memcpy(data,v.bytes.data(),size);*count=f.oversizeSuccess?size+2:size;if(f.typeChange)*type=REG_BINARY;if(f.queryMutation&&f.calls["query"]>=f.queryMutation&&size)data[0]^=1;return 0;}return ERROR_FILE_NOT_FOUND;}
}
#define GetNativeSystemInfo registry_fixture::systemInfo
#define RegOpenKeyExW registry_fixture::open
#define RegCloseKey registry_fixture::close
#define RegQueryInfoKeyW registry_fixture::info
#define RegEnumValueW registry_fixture::enumValue
#define RegQueryValueExW registry_fixture::query
