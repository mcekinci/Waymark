#include "../../resources/build_version.hpp"
#include "toolkit.hpp"
#include "ui_theme.hpp"

static wchar_t* ModulePath() {
    auto path=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
    DWORD length=path ? GetModuleFileNameW(nullptr,path,PATH_LIMIT) : 0;
    if (!length || length>=PATH_LIMIT) { Release(path); return nullptr; }
    return path;
}
static wchar_t* Adjacent(const wchar_t* leaf) {
    auto module=ModulePath(); if (!module) return nullptr;
    *const_cast<wchar_t*>(Leaf(module))=0;
    auto path=Join(module,leaf); Release(module); return path;
}
static bool Executable(const wchar_t* path) {
    DWORD a=path ? GetFileAttributesW(path) : INVALID_FILE_ATTRIBUTES;
    return a!=INVALID_FILE_ATTRIBUTES && !(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
}
// Waymark Home can come from the packed owner, the adjacent launcher, or the portable root.
static wchar_t* HomePath() {
    wchar_t packedOwner[PATH_LIMIT]={};
    DWORD length=GetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",packedOwner,PATH_LIMIT);
    if (length && length<PATH_LIMIT && Executable(packedOwner)) return Duplicate(packedOwner);
    auto path=Adjacent(L"Waymark.exe");
    if (Executable(path)) return path;
    Release(path);
#if defined(_M_ARM64) || defined(__aarch64__)
    return nullptr;
#elif defined(_WIN64)
    path=Adjacent(L"..\\..\\..\\Waymark-x64.exe");
#else
    path=Adjacent(L"..\\..\\..\\Waymark-x32.exe");
#endif
#if !defined(_M_ARM64) && !defined(__aarch64__)
    if (Executable(path)) return path;
    Release(path); return nullptr;
#endif
}
bool WaymarkHomeAvailable() {
    auto path=HomePath();
    const bool available=path!=nullptr;
    Release(path);
    return available;
}
static wchar_t* ProcessesPath() {
#if defined(_M_ARM64) || defined(__aarch64__)
    constexpr auto arch=L"ARM64";
#elif defined(_WIN64)
    constexpr auto arch=L"X64";
#else
    constexpr auto arch=L"X86";
#endif
    wchar_t relative[80]=L"..\\..\\Legacy\\";
    lstrcatW(relative,arch);
    lstrcatW(relative,L"\\Processes\\WaymarkProcesses.exe");
    auto path=Adjacent(relative);
    if (Executable(path)) return path;
    Release(path); return nullptr;
}
bool LaunchSuiteApplication(HWND owner,SuiteApp target) {
    bool filesApp=target==SuiteApp::Files;
    auto path=target==SuiteApp::Processes ? ProcessesPath() : target==SuiteApp::Home ? HomePath() : Adjacent(L"WaymarkFileManager.exe");
    if (filesApp && !Executable(path)) { Release(path); path=ModulePath(); }
    auto directory=path ? Duplicate(path) : nullptr;
    auto command=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
    bool valid=path && directory && command && Length(path)<PATH_LIMIT-32;
    if (valid) {
        *const_cast<wchar_t*>(Leaf(directory))=0;
        CopyText(command,PATH_LIMIT,L"\""); lstrcatW(command,path); lstrcatW(command,L"\"");
        if (filesApp) lstrcatW(command,L" --files");
    }
    STARTUPINFOW si={}; si.cb=sizeof(si); PROCESS_INFORMATION pi={};
    bool launched=valid && CreateProcessW(path,command,nullptr,nullptr,FALSE,0,nullptr,directory,&si,&pi);
    DWORD error=GetLastError();
    if (launched) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    else {
        wchar_t message[700]={};
        ErrorText(valid ? error : ERROR_FILE_NOT_FOUND,message,700);
        UiAsk(owner,message,L"The selected application could not be started.",MB_OK|MB_ICONWARNING);
    }
    Release(command); Release(directory); Release(path); return launched;
}
