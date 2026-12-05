#include <windows.h>
#include <string>
#include <vector>
#include <cassert>
#include <iostream>
namespace clipboard {
std::vector<BYTE> memory;unsigned freed=0,opened=0,closed=0,emptied=0,set=0;int failure=0;
HGLOBAL WINAPI allocate(UINT flags,SIZE_T bytes){assert(flags==GMEM_MOVEABLE);if(failure==1)return nullptr;memory.resize(bytes);return reinterpret_cast<HGLOBAL>(1);}
LPVOID WINAPI lock(HGLOBAL){return failure==2?nullptr:memory.data();}
BOOL WINAPI unlock(HGLOBAL){SetLastError(failure==3?ERROR_LOCK_VIOLATION:0);return FALSE;}
HGLOBAL WINAPI release(HGLOBAL){++freed;return nullptr;}
BOOL WINAPI open(HWND){++opened;return failure!=4;}
BOOL WINAPI empty(){++emptied;return failure!=5;}
HANDLE WINAPI put(UINT format,HANDLE h){assert(format==CF_UNICODETEXT);++set;return failure==6?nullptr:h;}
BOOL WINAPI close(){++closed;return TRUE;}
void reset(int fail=0){memory.clear();freed=opened=closed=emptied=set=0;failure=fail;}
}
#define GlobalAlloc clipboard::allocate
#define GlobalLock clipboard::lock
#define GlobalUnlock clipboard::unlock
#define GlobalFree clipboard::release
#define OpenClipboard clipboard::open
#define EmptyClipboard clipboard::empty
#define SetClipboardData clipboard::put
#define CloseClipboard clipboard::close
#include "../native_clipboard.hpp"
int main(){assert(native_clipboard::copy(nullptr,L"Waymark \u00e9"));assert(!clipboard::freed&&clipboard::set==1&&clipboard::closed==1&&std::wstring(reinterpret_cast<const wchar_t*>(clipboard::memory.data()))==L"Waymark \u00e9");for(int fail=1;fail<=6;++fail){clipboard::reset(fail);assert(!native_clipboard::copy(nullptr,L"fixture"));assert(clipboard::freed==(fail==1?0u:1u));assert(clipboard::closed==(fail>=5?1u:0u));if(fail<=4)assert(!clipboard::emptied&&!clipboard::set);}clipboard::reset();assert(!native_clipboard::copy(nullptr,std::wstring(L"a\0b",3))&&!clipboard::opened&&clipboard::memory.empty());std::cout<<"PASS shared Unicode clipboard ownership, allocation/lock/open/write failures and embedded-NUL refusal; clipboard APIs simulated\n";}
