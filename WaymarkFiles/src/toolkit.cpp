#include "../../resources/build_version.hpp"
#include "toolkit.hpp"
#include "ui_theme.hpp"
#include "../../src/architecture.hpp"
#include "../../src/packed_runtime.hpp"
#include <shellapi.h>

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
// The installed and Plain suites have Home beside their tools. Packed can prepare it on demand.
static wchar_t* HomePath() {
    const auto relative=DashboardRoute(DetectArchitecture(GetProcAddress,GetModuleHandleW));
    if (!relative) return nullptr;
    const auto path=checked_tools::root()+L"\\"+relative;
    return Executable(path.c_str())?Duplicate(path.c_str()):nullptr;
}
bool WaymarkHomeAvailable() {
    auto path=HomePath();
    const bool available=path!=nullptr||PackedMaintenance();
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
    const auto base=checked_tools::root();
    std::vector<secure_launch::Pin> held;
    secure_launch::Pin packed;
    std::wstring image;
    if (target==SuiteApp::Home&&PackedMaintenance()) {
        if (PinPackedCallback(packed,base)) image=packed.path;
    } else if (path) {
        checked_tools::pin(base,path,held,image);
    }
    Release(path);
    auto error=image.empty()?ERROR_INVALID_IMAGE_HASH:secure_launch::create(image,filesApp?L"--files":L"");
    if (error==ERROR_ELEVATION_REQUIRED&&target==SuiteApp::Home) {
        const auto directory=image.substr(0,image.find_last_of(L'\\'));
        SHELLEXECUTEINFOW request{sizeof(request)};
        request.hwnd=owner;
        request.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
        request.lpVerb=L"runas";
        request.lpFile=image.c_str();
        request.lpDirectory=directory.c_str();
        request.nShow=SW_SHOWNORMAL;
        error=ShellExecuteExW(&request)?ERROR_SUCCESS:GetLastError();
        if(request.hProcess)CloseHandle(request.hProcess);
    }
    if (error) {
        wchar_t message[700]={};
        if (error==ERROR_INVALID_IMAGE_HASH) {
            const auto name=filesApp?L"WayFile":target==SuiteApp::Home?L"Waymark Home":L"WayMon";
            CopyText(message,_countof(message),checked_tools::blocked(name).c_str());
        } else ErrorText(error,message,_countof(message));
        UiAsk(owner,message,L"The selected application could not be started.",MB_OK|MB_ICONWARNING);
    }
    return error==ERROR_SUCCESS;
}
