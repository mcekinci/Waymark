// Windowless fixture target for testing the BAT dispatch paths; no product code.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
int WINAPI wWinMain(HINSTANCE,HINSTANCE,LPWSTR,int){
 wchar_t path[32768]{},report[32768]{},directory[32768]{};
 DWORD size=GetModuleFileNameW(nullptr,path,32768);
 if(!size||!GetEnvironmentVariableW(L"WAYMARK_TEST_REPORT",report,32768))return 2;
 HANDLE file=CreateFileW(report,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)return 3;
 DWORD written=0;BOOL ok=WriteFile(file,path,size*sizeof(wchar_t),&written,nullptr);
 ok=ok&&WriteFile(file,L"\n",sizeof(wchar_t),&written,nullptr);
 DWORD length=GetCurrentDirectoryW(32768,directory);ok=ok&&length&&length<32768&&WriteFile(file,directory,length*sizeof(wchar_t),&written,nullptr);
 CloseHandle(file);return ok?0:4;
}
