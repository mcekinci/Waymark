#pragma once
#include <windows.h>
#include <string>
#include <limits>
#include <cstring>
namespace native_clipboard {
inline bool copy(HWND owner,const std::wstring& text){
 if(text.find(L'\0')!=text.npos||text.size()>((std::numeric_limits<SIZE_T>::max)()/sizeof(wchar_t))-1)return false;
 const SIZE_T bytes=(text.size()+1)*sizeof(wchar_t);HGLOBAL memory=GlobalAlloc(GMEM_MOVEABLE,bytes);if(!memory)return false;auto target=GlobalLock(memory);if(!target){GlobalFree(memory);return false;}std::memcpy(target,text.c_str(),bytes);SetLastError(0);if(!GlobalUnlock(memory)&&GetLastError()){GlobalFree(memory);return false;}
 if(!OpenClipboard(owner)){GlobalFree(memory);return false;}const bool copied=EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,memory);const bool closed=CloseClipboard()!=FALSE;if(!copied)GlobalFree(memory);return copied&&closed;
}
}
