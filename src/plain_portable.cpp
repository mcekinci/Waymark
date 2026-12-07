#define UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <string>
#include "architecture.hpp"
#include "checked_tool_launch.hpp"
#include "native_ui.hpp"
#include "packed_runtime.hpp"

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR arguments, int) {
    wchar_t module[32768]{};
    const DWORD size = GetModuleFileNameW(nullptr, module, _countof(module));
    if (!size || size >= _countof(module)) return ERROR_BAD_PATHNAME;
    const std::wstring owner(module, size);
    const auto slash = owner.find_last_of(L'\\');
    if (slash == owner.npos) return ERROR_BAD_PATHNAME;
    const std::wstring root = owner.substr(0, slash + (slash == 2));

    // The runtime already contains both optional components.
    const std::wstring args(arguments);
    const std::wstring runtime = L" --runtime \"" + root + L"\"";
    if (args == L"--prepare-network" + runtime || args == L"--prepare-tools" + runtime) return 0;
    if (args.rfind(L"--prepare-", 0) == 0 || args.rfind(L"--repair", 0) == 0 ||
        args.rfind(L"--remove-from-pc", 0) == 0) return ERROR_NOT_SUPPORTED;

    const auto fail=[&](DWORD code,const std::wstring& why){
        if(code!=ERROR_CANCELLED&&args.empty())
            ui::notify(nullptr,L"Waymark Portable Plain",L"Waymark Home could not open.",why.c_str(),TD_ERROR_ICON);
        return static_cast<int>(code);
    };
    const auto relative = DashboardRoute(DetectArchitecture(GetProcAddress, GetModuleHandleW));
    if (!relative) return fail(ERROR_NOT_SUPPORTED,L"This package requires a supported x64 or x86 Windows computer.");
    const std::wstring target = owner.substr(0, slash + 1) + relative;
    if (GetFileAttributesW(target.c_str())==INVALID_FILE_ATTRIBUTES)
        return fail(GetLastError(),L"Extract the complete Portable Plain package. Expected Waymark Home at "+target+L".");
    std::vector<secure_launch::Pin> held;
    std::wstring image;
    if (!checked_tools::pin(root,target,held,image))
        return fail(ERROR_INVALID_IMAGE_HASH,checked_tools::blocked(L"Waymark Home"));
    if (!SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE", owner.c_str()) ||
        !SetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT", root.c_str()) ||
        !SetEnvironmentVariableW(L"WAYMARK_EDITION",L"Plain")) return static_cast<int>(GetLastError());
    const auto error=secure_launch::create(image,args);
    if (!error) return 0;
    if (error != ERROR_ELEVATION_REQUIRED)
        return fail(error,L"Windows error "+std::to_wstring(error)+L". Expected Waymark Home at "+target+L".");

    const auto fallback = packed_runtime::elevationArguments(args, root, owner)+L" --plain-runtime";
    SHELLEXECUTEINFOW request{sizeof(request)};
    request.fMask = SEE_MASK_FLAG_NO_UI|SEE_MASK_NOASYNC;
    request.lpVerb = L"runas";
    request.lpFile = image.c_str();
    const auto directory=image.substr(0,image.find_last_of(L'\\'));
    request.lpParameters = fallback.c_str();
    request.lpDirectory = directory.c_str();
    request.nShow = SW_SHOWNORMAL;
    if(ShellExecuteExW(&request))return 0;
    const auto failure=GetLastError();
    return fail(failure,L"Windows error "+std::to_wstring(failure)+L". Expected Waymark Home at "+target+L".");
}
