// Run WayFile's suite launcher (toolkit.cpp) with only the file-system, process and dialog boundaries substituted.
// The Toolkit Home window was retired; WayFile now opens Waymark Home, a second WayFile or native Processes through this code.
#include "../src/toolkit.hpp"
#include "../src/ui_theme.hpp"
#include <cstdio>
#include <string>
static bool processesAvailable=true,homeAvailable=true,filesAvailable=true;
static unsigned launches=0,dialogs=0;
static std::wstring launchedPath,launchedCommand,launchedDirectory,ownerHome;
static bool EndsWith(const std::wstring& text,const wchar_t* tail){
    const size_t n=wcslen(tail);return text.size()>=n&&_wcsicmp(text.c_str()+text.size()-n,tail)==0;
}
static DWORD WINAPI TestAttributes(LPCWSTR path){
    const std::wstring p=path;
    if(processesAvailable&&EndsWith(p,L"\\Processes\\WaymarkProcesses.exe"))return FILE_ATTRIBUTE_NORMAL;
    if(homeAvailable&&!ownerHome.empty()&&p==ownerHome)return FILE_ATTRIBUTE_NORMAL;
    if(filesAvailable&&EndsWith(p,L"\\WaymarkFileManager.exe"))return FILE_ATTRIBUTE_NORMAL;
    return INVALID_FILE_ATTRIBUTES;
}
static BOOL WINAPI TestLaunch(LPCWSTR path,LPWSTR command,LPSECURITY_ATTRIBUTES,LPSECURITY_ATTRIBUTES,BOOL,DWORD,LPVOID,LPCWSTR directory,LPSTARTUPINFOW,LPPROCESS_INFORMATION process){
    ++launches;launchedPath=path;launchedCommand=command;launchedDirectory=directory;
    DuplicateHandle(GetCurrentProcess(),GetCurrentProcess(),GetCurrentProcess(),&process->hProcess,0,FALSE,DUPLICATE_SAME_ACCESS);
    DuplicateHandle(GetCurrentProcess(),GetCurrentThread(),GetCurrentProcess(),&process->hThread,0,FALSE,DUPLICATE_SAME_ACCESS);
    return TRUE;
}
static int TestDialog(const TASKDIALOGCONFIG& config){++dialogs;return config.nDefaultButton?config.nDefaultButton:IDOK;}
#define GetFileAttributesW TestAttributes
#define CreateProcessW TestLaunch
#include "../src/toolkit.cpp"
#undef GetFileAttributesW
#undef CreateProcessW
static void Reset(){launches=dialogs=0;launchedPath.clear();launchedCommand.clear();launchedDirectory.clear();}
static bool LaunchedAsChild(const wchar_t* tail,const wchar_t* arguments){
    const size_t slash=launchedPath.find_last_of(L'\\');
    return launches==1&&!dialogs&&EndsWith(launchedPath,tail)&&slash!=std::wstring::npos&&
        launchedDirectory==launchedPath.substr(0,slash+1)&&launchedCommand==L"\""+launchedPath+L"\""+arguments;
}
int main(){
    UiDialogHook=TestDialog;
    const wchar_t* processesTail=sizeof(void*)==8?L"\\Legacy\\X64\\Processes\\WaymarkProcesses.exe":L"\\Legacy\\X86\\Processes\\WaymarkProcesses.exe";

    Reset();processesAvailable=true;
    const bool processesOpens=LaunchSuiteApplication(nullptr,SuiteApp::Processes)&&LaunchedAsChild(processesTail,L"");
    std::printf("%s: Processes opens its native WaymarkProcesses.exe with a quoted command and its own working folder\n",processesOpens?"PASS":"FAIL");

    Reset();processesAvailable=false;
    auto absent=ProcessesPath();
    const bool processesRefused=!absent&&!LaunchSuiteApplication(nullptr,SuiteApp::Processes)&&!launches&&dialogs==1;Release(absent);
    std::printf("%s: missing Processes executable starts nothing and shows one warning\n",processesRefused?"PASS":"FAIL");

    wchar_t module[MAX_PATH]={};GetModuleFileNameW(nullptr,module,MAX_PATH);
    ownerHome=module;ownerHome.resize(ownerHome.find_last_of(L'\\')+1);ownerHome+=L"Owner Waymark Home.exe";
    SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",ownerHome.c_str());
    Reset();homeAvailable=true;
    const bool homeOpens=WaymarkHomeAvailable()&&LaunchSuiteApplication(nullptr,SuiteApp::Home)&&LaunchedAsChild(L"\\Owner Waymark Home.exe",L"")&&launchedPath==ownerHome;
    std::printf("%s: Waymark Home opens from the packed owner executable\n",homeOpens?"PASS":"FAIL");

    Reset();homeAvailable=false;
    const bool homeRefused=!WaymarkHomeAvailable()&&!LaunchSuiteApplication(nullptr,SuiteApp::Home)&&!launches&&dialogs==1;
    SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",nullptr);
    std::printf("%s: missing Waymark Home is reported unavailable and starts nothing\n",homeRefused?"PASS":"FAIL");

    Reset();filesAvailable=true;
    const bool filesOpens=LaunchSuiteApplication(nullptr,SuiteApp::Files)&&LaunchedAsChild(L"\\WaymarkFileManager.exe",L" --files");
    std::printf("%s: a second WayFile opens the adjacent WaymarkFileManager.exe with --files\n",filesOpens?"PASS":"FAIL");

    Reset();filesAvailable=false;
    const bool filesFallback=LaunchSuiteApplication(nullptr,SuiteApp::Files)&&launches==1&&!dialogs&&
        _wcsicmp(launchedPath.c_str(),module)==0&&EndsWith(launchedCommand,L"\" --files");
    std::printf("%s: without an adjacent WaymarkFileManager.exe a second WayFile reuses this executable\n",filesFallback?"PASS":"FAIL");

    return processesOpens&&processesRefused&&homeOpens&&homeRefused&&filesOpens&&filesFallback?0:1;
}
