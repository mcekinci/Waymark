#define UNICODE
#define _UNICODE
#include <windows.h>
#include <cstdio>
#include <string>
std::wstring marker;
void record(unsigned command){HANDLE file=CreateFileW(marker.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)return;char text[64]{};const int count=command?sprintf_s(text,"command=%u\n",command):sprintf_s(text,"started\n");DWORD bytes=0;WriteFile(file,text,DWORD(count),&bytes,nullptr);CloseHandle(file);}
LRESULT CALLBACK fixture(HWND w,UINT m,WPARAM a,LPARAM b){if(m==WM_COMMAND){record(LOWORD(a));return 0;}if(m==WM_TIMER){DestroyWindow(w);return 0;}if(m==WM_DESTROY){PostQuitMessage(0);return 0;}return DefWindowProcW(w,m,a,b);}
int WINAPI wWinMain(HINSTANCE image,HINSTANCE,PWSTR,int){wchar_t path[32768]{};if(!GetModuleFileNameW(nullptr,path,32768))return 1;marker=std::wstring(path)+L".launch";record(0);const auto name=std::wstring(path).substr(std::wstring(path).find_last_of(L"\\/")+1);if(_wcsicmp(name.c_str(),L"Waymark.exe"))return 0;
 WNDCLASSW cls{};cls.hInstance=image;cls.lpszClassName=L"Waymark.InertLaunchFixture";cls.lpfnWndProc=fixture;RegisterClassW(&cls);HWND w=CreateWindowW(cls.lpszClassName,L"Waymark inert launch fixture",WS_OVERLAPPEDWINDOW,20,20,360,160,nullptr,nullptr,image,nullptr);if(!w)return 2;SetTimer(w,1,10000,nullptr);ShowWindow(w,SW_SHOWNOACTIVATE);MSG message{};while(GetMessageW(&message,nullptr,0,0)>0)DispatchMessageW(&message);return 0;
}
