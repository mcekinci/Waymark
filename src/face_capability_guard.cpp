#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>
#include "../resources/build_version.hpp"
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"shell32.lib")
// Every invocation is refused before parsing or opening any configuration.
// The preserved engine stays in the external baseline, outside this candidate.
int WINAPI wWinMain(HINSTANCE,HINSTANCE,LPWSTR,int){
 int count=0;auto arguments=CommandLineToArgvW(GetCommandLineW(),&count);bool check=false;
 for(int i=1;arguments&&i<count;++i)if(lstrcmpW(arguments[i],L"--capability-check")==0)check=true;
 if(arguments)LocalFree(arguments);
 if(!check)MessageBoxW(nullptr,L"This legacy automation configuration cannot be run.\n\nOpen WDIAG from Waymark Home to test the processor and memory.\n\nLegacy scanner, repair and PE automation configurations are not executed by this helper. No job or restart was started.",L"Waymark legacy automation / Version " WAYMARK_VERSION_TEXT,MB_OK|MB_ICONINFORMATION|MB_TASKMODAL);
 return ERROR_NOT_SUPPORTED;
}
