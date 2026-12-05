#define UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <string>
#include "architecture.hpp"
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

    const auto relative = DashboardRoute(DetectArchitecture(GetProcAddress, GetModuleHandleW));
    if (!relative) return ERROR_NOT_SUPPORTED;
    const std::wstring target = owner.substr(0, slash + 1) + relative;
    const std::wstring directory = target.substr(0, target.find_last_of(L'\\'));
    if (!SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE", owner.c_str()) ||
        !SetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT", root.c_str())) return GetLastError();

    std::wstring line = L"\"" + target + L"\" " + args;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (CreateProcessW(target.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr,
                       directory.c_str(), &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return 0;
    }
    const DWORD error = GetLastError();
    if (error != ERROR_ELEVATION_REQUIRED) return error;

    const auto fallback = packed_runtime::elevationArguments(args, root, owner);
    SHELLEXECUTEINFOW request{sizeof(request)};
    request.fMask = SEE_MASK_FLAG_NO_UI;
    request.lpVerb = L"runas";
    request.lpFile = target.c_str();
    request.lpParameters = fallback.c_str();
    request.lpDirectory = directory.c_str();
    request.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&request) ? 0 : GetLastError();
}
