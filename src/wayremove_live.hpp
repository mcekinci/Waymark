#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <taskschd.h>
#include <iwscapi.h>
#include <wscapi.h>
#include <wrl/client.h>
#include <array>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string_view>
#include "bench_log.hpp"
#include "secure_launch.hpp"
#include "wayremove_core.hpp"
#include "wayremove_journal.hpp"
#include "registry/startup_registry.hpp"
#include "folders/startup_folders.hpp"
#include "services/startup_services.hpp"
#pragma comment(lib, "taskschd.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "ole32.lib")

namespace wayremove_live {
using namespace wayremove;
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;
constexpr wchar_t uninstallKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
constexpr wchar_t servicesKey[] = L"SYSTEM\\CurrentControlSet\\Services";

struct Key {
    HKEY handle = nullptr;
    Key(HKEY root, const std::wstring& path, REGSAM view) {
        RegOpenKeyExW(root, path.c_str(), REG_OPTION_OPEN_LINK, KEY_READ | view, &handle);
    }
    Key(const Key&) = delete;
    Key& operator=(const Key&) = delete;
    ~Key() { if (handle) RegCloseKey(handle); }
};

inline HKEY hive(Source source) { return source == Source::HKCU ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE; }
inline REGSAM view(Source source) {
    if (source == Source::HKCU) return KEY_WOW64_64KEY;
    return source == Source::HKLM64 ? KEY_WOW64_64KEY : KEY_WOW64_32KEY;
}

inline bool os64() {
    SYSTEM_INFO info{};
    GetNativeSystemInfo(&info);
    return info.wProcessorArchitecture != PROCESSOR_ARCHITECTURE_INTEL &&
           info.wProcessorArchitecture != PROCESSOR_ARCHITECTURE_ARM;
}

inline std::wstring wide(const std::u16string& value) { return {value.begin(), value.end()}; }

inline std::wstring readText(HKEY key, const wchar_t* name) {
    DWORD type = 0, bytes = 0;
    if (!key || RegQueryValueExW(key, name, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || bytes > 65536 || bytes % sizeof(wchar_t)) return {};
    std::wstring value(bytes / sizeof(wchar_t), L'\0');
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(value.data()), &bytes) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || bytes % sizeof(wchar_t)) return {};
    value.resize(bytes / sizeof(wchar_t));
    while (!value.empty() && value.back() == L'\0') value.pop_back();
    return value.find(L'\0') == std::wstring::npos ? value : std::wstring{};
}

inline DWORD readNumber(HKEY key, const wchar_t* name) {
    DWORD value = 0, size = sizeof(value), type = 0;
    if (key && RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&value), &size) == ERROR_SUCCESS &&
        type == REG_DWORD && size == sizeof(value)) return value;
    const auto text = trim(readText(key, name));
    return text == L"1" || lower(text) == L"true" || lower(text) == L"yes" ? 1u : 0u;
}

inline std::wstring expand(const std::wstring& text) {
    wchar_t result[32768]{};
    const auto count = ExpandEnvironmentStringsW(text.c_str(), result, static_cast<DWORD>(std::size(result)));
    return count && count <= std::size(result) ? result : L"";
}

inline std::wstring known(REFKNOWNFOLDERID id) {
    PWSTR path = nullptr;
    const HRESULT hr = SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &path);
    std::wstring result = SUCCEEDED(hr) && path ? path : L"";
    CoTaskMemFree(path);
    return result;
}

inline std::wstring nativePath(std::wstring path) {
    path = expand(path);
    // A 32-bit build on a 64-bit host inherits the x86 Program Files environment.
    return filePath(std::move(path));
}

inline std::wstring existingLongPath(const std::wstring& path) {
    const auto full = filePath(path);
    if (full.empty() || GetDriveTypeW(full.substr(0, 3).c_str()) != DRIVE_FIXED) return {};
    const auto longName = bench_log::longPathOf(full);
    const auto& expected = longName.empty() ? full : longName;
    HANDLE handle = CreateFileW(full.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    const bool plain = bench_log::plainHandle(handle, expected);
    CloseHandle(handle);
    return plain ? expected : L"";
}

template<class Visitor> void subkeys(HKEY key, Visitor visitor) {
    if (!key) return;
    wchar_t name[256]{};
    for (DWORD i = 0;; ++i) {
        DWORD count = static_cast<DWORD>(std::size(name));
        if (RegEnumKeyExW(key, i, name, &count, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        visitor(std::wstring(name, count));
    }
}

inline bool uninstallerMissing(const Program& program);

inline std::vector<Program> programs() {
    std::vector<Program> rows;
    const auto nativeFiles = os64() ? known(FOLDERID_ProgramFilesX64) : L"";
    std::vector<std::wstring> programRoots;
    for (const auto* id : {&FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX64, &FOLDERID_ProgramFilesX86})
        if (auto path = known(*id); !path.empty()) programRoots.push_back(std::move(path));
    for (const auto source : {Source::HKLM64, Source::HKLM32, Source::HKCU}) {
        if (source == Source::HKLM64 && !os64()) continue;
        Key key(hive(source), uninstallKey, view(source));
        subkeys(key.handle, [&](const std::wstring& name) {
            Program row;
            row.source = source;
            row.key = std::wstring(uninstallKey) + L"\\" + name;
            Key record(hive(source), row.key, view(source));
            if (!record.handle) return;
            row.name = trim(readText(record.handle, L"DisplayName"));
            row.publisher = trim(readText(record.handle, L"Publisher"));
            row.version = readText(record.handle, L"DisplayVersion");
            row.installDate = trim(readText(record.handle, L"InstallDate"));
            const auto rawLocation = readText(record.handle, L"InstallLocation");
            row.location = nativePath(rawLocation);
            if (source == Source::HKLM64 && lower(rawLocation).find(L"%programfiles%\\") == 0 && !nativeFiles.empty())
                row.location = nativePath(nativeFiles + rawLocation.substr(14));
            const auto canonical = existingLongPath(row.location);
            if (!canonical.empty()) row.location = canonical;
            row.icon = readText(record.handle, L"DisplayIcon");
            row.uninstall = readText(record.handle, L"UninstallString");
            row.quietUninstall = readText(record.handle, L"QuietUninstallString");
            row.parentKey = readText(record.handle, L"ParentKeyName");
            row.releaseType = readText(record.handle, L"ReleaseType");
            row.sizeKB = readNumber(record.handle, L"EstimatedSize");
            row.systemComponent = readNumber(record.handle, L"SystemComponent") != 0;
            row.minorUpgrade = readNumber(record.handle, L"IsMinorUpgrade") != 0;
            row.windowsInstaller = readNumber(record.handle, L"WindowsInstaller") != 0;
            if (row.windowsInstaller && productGuid(name)) row.productCode = name;
            if (row.location.empty()) {
                auto icon = expand(trim(row.icon));
                const auto comma = icon.find_last_of(L',');
                if (comma != std::wstring::npos && icon.find_first_not_of(L" -0123456789", comma + 1) == std::wstring::npos)
                    icon.resize(comma);
                const auto uninstaller = parseCommand(expand(row.uninstall));
                const auto guessed = wayremove::guessedLocation(row, {icon, uninstaller.msi ? L"" : uninstaller.executable},
                                                                programRoots);
                const auto found = existingLongPath(guessed);
                row.location = found.empty() ? guessed : found;
                row.locationGuessed = !row.location.empty();
            }
            row.uninstallerMissing = uninstallerMissing(row);
            rows.push_back(std::move(row));
        });
    }
    return rows;
}

inline std::wstring systemExe(const wchar_t* name) {
    wchar_t directory[MAX_PATH]{};
    const UINT n = GetSystemDirectoryW(directory, static_cast<UINT>(std::size(directory)));
    return n && n < std::size(directory) ? std::wstring(directory) + L"\\" + name : L"";
}

// quiet: the entry's QuietUninstallString, else msiexec /qn for an MSI product, else an empty command.
inline Command command(const Program& program, bool quiet) {
    const bool msiOnly = quiet && program.quietUninstall.empty();
    auto cmd = parseCommand(quiet && !msiOnly ? program.quietUninstall : program.uninstall, program.productCode);
    if (msiOnly) cmd = quietMsi(std::move(cmd));
    if (cmd.executable.empty()) return {};
    if (cmd.msi) {
        cmd.executable = systemExe(L"msiexec.exe");
        // A technician may handle the restart after the combined review.
        if (lower(cmd.arguments).find(L" /norestart") == std::wstring::npos) cmd.arguments += L" /norestart";
    } else {
        auto executable = cmd.executable;
        const auto machinePath = program.source == Source::HKLM64 && os64() ? known(FOLDERID_ProgramFilesX64) : L"";
        if (!machinePath.empty() && lower(executable).find(L"%programfiles%\\") == 0)
            executable = machinePath + executable.substr(14);
        cmd.executable = nativePath(std::move(executable));
    }
    cmd.perUser = program.source == Source::HKCU;
    cmd.store = program.store;
    return cmd;
}

inline bool available(const Command& cmd) {
    if (existingLongPath(cmd.executable).empty()) return false;
    const DWORD flags = GetFileAttributesW(cmd.executable.c_str());
    return flags != INVALID_FILE_ATTRIBUTES && !(flags & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

// The entry names an EXE uninstaller that is gone, and its install folder is gone too (MSI entries never count).
inline bool uninstallerMissing(const Program& program) {
    if (program.store || program.windowsInstaller) return false;
    const auto normal = command(program, false), quiet = command(program, true);
    if ((normal.executable.empty() && quiet.executable.empty()) || normal.msi || quiet.msi) return false;
    if (available(normal) || available(quiet)) return false;
    return program.location.empty() || GetFileAttributesW(program.location.c_str()) == INVALID_FILE_ATTRIBUTES;
}

struct Handle {
    HANDLE value = nullptr;
    explicit Handle(HANDLE h = nullptr) : value(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

struct StoreAccount {
    std::wstring processSid, desktopSid, name;
    bool canRemove() const { return !processSid.empty() && processSid == desktopSid; }
    const wchar_t* blockedReason() const {
        return desktopSid.empty() || processSid.empty()
            ? L"Store removal is unavailable because the desktop account could not be verified."
            : L"Store removal is unavailable because WayRemove is running under a different account.";
    }
};

inline StoreAccount storeAccount() {
    StoreAccount account;
    account.processSid = wayremove_journal::detail::currentUserSid();
    DWORD pid = 0;
    if (const HWND shell = GetShellWindow()) GetWindowThreadProcessId(shell, &pid);
    if (pid) {
        const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        HANDLE opened = nullptr;
        if (process.value && OpenProcessToken(process.value, TOKEN_QUERY, &opened)) {
            const Handle token(opened);
            account.desktopSid = wayremove_journal::detail::tokenUserSid(token.value);
        }
    }
    PSID sid = nullptr;
    if (!account.processSid.empty() && ConvertStringSidToSidW(account.processSid.c_str(), &sid)) {
        wchar_t user[256]{}, domain[256]{};
        DWORD users = DWORD(std::size(user)), domains = DWORD(std::size(domain));
        SID_NAME_USE use{};
        if (LookupAccountSidW(nullptr, sid, user, &users, domain, &domains, &use))
            account.name = domain[0] ? std::wstring(domain) + L"\\" + user : user;
        LocalFree(sid);
    }
    if (account.name.empty()) account.name = account.processSid.empty() ? L"the WayRemove account" : account.processSid;
    return account;
}

using LaunchPin = std::shared_ptr<secure_launch::Pin>;
inline LaunchPin reviewExecutable(const Command& cmd) {
    if (!available(cmd)) return {};
    auto pin = std::make_shared<secure_launch::Pin>();
    return pin->open(cmd.executable) ? pin : LaunchPin{};
}

inline std::wstring executableWarning(const Command& cmd, const LaunchPin& pin) {
    if (!pin || cmd.perUser) return {};
    const auto folder = pin->path.substr(0, pin->path.find_last_of(L'\\'));
    if (!secure_launch::folderMayBeUserWritable(folder.size() == 2 ? folder + L"\\" : folder)) return {};
    return L"Warning: This uninstaller's folder may be writable by a standard user. "
           L"Run it with administrator rights only if you trust its source.";
}

// Runs the pinned command and waits for its whole process tree. Returns an error text, or empty with exitCode set.
inline std::wstring launchTracked(const Command& cmd, LaunchPin pinned, DWORD& exitCode) {
    if (!pinned) return L"Could not keep the reviewed uninstaller available for launch.";
    const DWORD flags = CREATE_SUSPENDED | (cmd.hidden ? CREATE_NO_WINDOW : 0);
    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (!job.value) return L"Could not create the uninstaller tracking job.";
    const auto& executable = pinned->path;
    const auto work = executable.substr(0, executable.find_last_of(L'\\') + 1);
    auto line = L"\"" + executable + L"\"";
    if (!cmd.arguments.empty()) line += L" " + cmd.arguments;
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    PROCESS_INFORMATION info{};
    BOOL started = FALSE;
    if (cmd.perUser) {
        HANDLE rawToken = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &rawToken)) return L"Could not check standard-user rights.";
        Handle current(rawToken);
        DWORD bytes = 0;
        TOKEN_ELEVATION_TYPE type{};
        // No split token (UAC off, built-in Administrator, Windows Sandbox): this is the desktop account's only token.
        // Store removal is System32 PowerShell for the same account (runUninstaller checks it), so it runs as is.
        const bool single = cmd.store &&
            GetTokenInformation(current.value, TokenElevationType, &type, sizeof(type), &bytes) &&
            type == TokenElevationTypeDefault;
        if (single) {
            started = CreateProcessW(executable.c_str(), line.data(), nullptr, nullptr, FALSE, flags,
                                     nullptr, work.c_str(), &start, &info);
        } else {
            TOKEN_LINKED_TOKEN linked{};
            if (!GetTokenInformation(current.value, TokenLinkedToken, &linked, sizeof(linked), &bytes))
                return L"No linked standard-user token is available for this per-user uninstaller.";
            Handle limited(linked.LinkedToken);
            TOKEN_ELEVATION elevation{};
            if (!GetTokenInformation(limited.value, TokenElevation, &elevation, sizeof(elevation), &bytes) ||
                elevation.TokenIsElevated)
                return L"The linked token does not provide standard-user rights.";
            started = CreateProcessWithTokenW(limited.value, 0, executable.c_str(), line.data(),
                                              flags, nullptr, work.c_str(), &start, &info);
        }
    } else {
        started = CreateProcessW(executable.c_str(), line.data(), nullptr, nullptr, FALSE, flags,
                                 nullptr, work.c_str(), &start, &info);
    }
    if (!started)
        return L"Could not start the uninstaller (Windows error " + std::to_wstring(GetLastError()) + L").";
    pinned.reset();
    Handle process(info.hProcess), thread(info.hThread);
    if (!AssignProcessToJobObject(job.value, process.value) || ResumeThread(thread.value) == DWORD(-1)) {
        TerminateProcess(process.value, ERROR_CANCELLED);
        WaitForSingleObject(process.value, INFINITE);
        return L"Could not track the uninstaller and its child processes. No cleanup was started.";
    }
    // A root process can finish while child installers are still running.
    const auto deadline = GetTickCount64() + 30 * 60 * 1000;
    for (;;) {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION status{};
        if (!QueryInformationJobObject(job.value, JobObjectBasicAccountingInformation, &status, sizeof(status), nullptr))
            return L"The uninstaller process tree could not be verified. No cleanup was started.";
        if (!status.ActiveProcesses) break;
        if (GetTickCount64() >= deadline)
            return L"The uninstaller still has active processes after 30 minutes. No cleanup was started.";
        Sleep(250);
    }
    if (!GetExitCodeProcess(process.value, &exitCode)) return L"Could not read the uninstaller result.";
    return {};
}

inline std::wstring launchUninstaller(const Command& cmd, bool& completed, LaunchPin pinned) {
    DWORD exitCode = 0;
    if (auto failure = launchTracked(cmd, std::move(pinned), exitCode); !failure.empty()) return failure;
    completed = exitCode == ERROR_SUCCESS;
    if (exitCode == ERROR_SUCCESS_REBOOT_REQUIRED || exitCode == ERROR_SUCCESS_REBOOT_INITIATED)
        return L"The uninstaller requires a restart (exit " + std::to_wstring(exitCode) + L"). Review leftovers after restarting.";
    return L"Uninstaller exited with code " + std::to_wstring(exitCode) + L".";
}

inline std::wstring runUninstaller(const Command& cmd, bool& completed, LaunchPin pinned,
                                   StoreAccount (*accountForDesktop)() = storeAccount,
                                   std::wstring (*launch)(const Command&, bool&, LaunchPin) = launchUninstaller) {
    completed = false;
    if (cmd.store) {
        const auto account = accountForDesktop();
        if (!account.canRemove()) return account.blockedReason();
    }
    return launch(cmd, completed, std::move(pinned));
}

inline std::wstring runUninstaller(const Command& cmd, bool& completed) {
    return runUninstaller(cmd, completed, reviewExecutable(cmd));
}

// A System Restore point before a batch. Windows makes at most one a day, so a point from the last 24 hours counts.
// Exit codes of the script: 0 made, 3 a recent one kept, 2 none made, 1 System Restore refused.
inline std::wstring restorePoint(bool& ready) {
    ready = false;
    Command cmd{systemExe(L"WindowsPowerShell\\v1.0\\powershell.exe"),
        L"-NoProfile -NonInteractive -Command \"$ErrorActionPreference='Stop';try{"
        L"$b=(Get-ComputerRestorePoint|Measure-Object SequenceNumber -Maximum).Maximum;"
        L"Checkpoint-Computer -Description 'WayRemove batch removal' -RestorePointType APPLICATION_UNINSTALL -WarningAction SilentlyContinue;"
        L"$r=Get-ComputerRestorePoint|Sort-Object SequenceNumber|Select-Object -Last 1;"
        L"if($r -and $r.SequenceNumber -gt $b){exit 0};"
        L"if($r -and [Management.ManagementDateTimeConverter]::ToDateTime($r.CreationTime) -gt (Get-Date).AddDays(-1)){exit 3};exit 2"
        L"}catch{exit 1}\""};
    cmd.hidden = true;
    DWORD code = 0;
    if (auto failure = launchTracked(cmd, reviewExecutable(cmd), code); !failure.empty()) return failure;
    ready = code == 0 || code == 3;
    return code == 0 ? L"Made a new restore point."
         : code == 3 ? L"Windows kept the restore point from the last 24 hours instead of making a new one."
         : L"No restore point could be made. System Restore may be turned off for the Windows drive.";
}

// Read-only facts for the "often unwanted" and "worth a look" signals. Call with COM initialised (any apartment).
inline Facts facts() {
    Facts f;
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t today[16]{};
    swprintf_s(today, L"%04u%02u%02u", now.wYear, now.wMonth, now.wDay);
    f.today = civilDay(today);

    // Feature updates reset InstallDate; each earlier Windows keeps its own under SYSTEM\Setup\Source OS (...).
    const auto setup = [&](HKEY key) {
        if (const DWORD seconds = readNumber(key, L"InstallDate")) {
            const int day = static_cast<int>(seconds / 86400);
            if (f.setupDay < 0 || day < f.setupDay) f.setupDay = day;
        }
    };
    { Key key(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", KEY_WOW64_64KEY); setup(key.handle); }
    {
        Key key(HKEY_LOCAL_MACHINE, L"SYSTEM\\Setup", KEY_WOW64_64KEY);
        subkeys(key.handle, [&](const std::wstring& name) {
            if (name.compare(0, 10, L"Source OS ") != 0) return;
            Key old(HKEY_LOCAL_MACHINE, L"SYSTEM\\Setup\\" + name, KEY_WOW64_64KEY);
            setup(old.handle);
        });
    }

    {
        Key key(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Appx\\AppxAllUserStore\\Applications", KEY_WOW64_64KEY);
        subkeys(key.handle, [&](const std::wstring& name) { f.provisioned.push_back(lower(name.substr(0, name.find(L'_')))); });
    }

    // UserAssist: ROT13 names, last run as a FILETIME at offset 60 of each 72-byte record.
    {
        Key key(HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\UserAssist\\{CEBFF5CD-ACE2-4F4F-9178-9926F41749EA}\\Count",
                KEY_WOW64_64KEY);
        wchar_t name[1024];
        BYTE data[128];
        for (DWORD i = 0; key.handle; ++i) {
            DWORD chars = static_cast<DWORD>(std::size(name)), bytes = sizeof(data), type = 0;
            const LONG status = RegEnumValueW(key.handle, i, name, &chars, nullptr, &type, data, &bytes);
            if (status == ERROR_NO_MORE_ITEMS) break;
            if (status != ERROR_SUCCESS || type != REG_BINARY || bytes < 68) continue;
            f.openedKnown = true;
            FILETIME last{};
            std::memcpy(&last, data + 60, sizeof(last));
            const auto ticks = (static_cast<unsigned long long>(last.dwHighDateTime) << 32) | last.dwLowDateTime;
            if (ticks < 116444736000000000ull) continue; // never run
            auto path = rot13(std::wstring(name, chars));
            // Known-folder prefixes such as {6D809377-...}\7-Zip\7zFM.exe become real paths.
            if (path.size() > 38 && path[0] == L'{' && path[37] == L'}') {
                GUID folder{};
                if (SUCCEEDED(CLSIDFromString(path.substr(0, 38).c_str(), &folder)))
                    if (auto root = known(folder); !root.empty()) path = root + path.substr(38);
            }
            f.opened.emplace_back(lower(path), static_cast<int>((ticks - 116444736000000000ull) / 10000000ull / 86400ull));
        }
    }

    // Windows Security Center: third-party antivirus that is off, expired or out of date.
    ComPtr<IWSCProductList> list;
    if (SUCCEEDED(CoCreateInstance(__uuidof(WSCProductList), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&list))) &&
        SUCCEEDED(list->Initialize(WSC_SECURITY_PROVIDER_ANTIVIRUS))) {
        LONG count = 0;
        list->get_Count(&count);
        for (LONG i = 0; i < count; ++i) {
            ComPtr<IWscProduct> product;
            BSTR productName = nullptr;
            WSC_SECURITY_PRODUCT_STATE state{};
            WSC_SECURITY_SIGNATURE_STATUS signatures = WSC_SECURITY_PRODUCT_UP_TO_DATE;
            if (FAILED(list->get_Item(static_cast<ULONG>(i), &product)) || !product ||
                FAILED(product->get_ProductName(&productName)) || !productName) continue;
            const auto title = lower(trim(productName));
            SysFreeString(productName);
            if (FAILED(product->get_ProductState(&state))) continue;
            product->get_SignatureStatus(&signatures);
            if (title.find(L"defender") != std::wstring::npos) continue; // built into Windows, not an installed program
            const wchar_t* text = state == WSC_SECURITY_PRODUCT_STATE_EXPIRED ? L"expired"
                                : state == WSC_SECURITY_PRODUCT_STATE_OFF ? L"turned off"
                                : signatures == WSC_SECURITY_PRODUCT_OUT_OF_DATE ? L"out of date" : nullptr;
            if (text) f.antivirus.emplace_back(title, text);
        }
    }

    ULONG languages = 0, chars = 0;
    if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &languages, nullptr, &chars) && chars) {
        std::wstring buffer(chars, L'\0');
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &languages, buffer.data(), &chars))
            for (const wchar_t* item = buffer.c_str(); *item; item += std::wcslen(item) + 1) {
                const std::wstring culture = lower(item);
                f.languages.push_back(culture.substr(0, culture.find(L'-')));
            }
    }
    return f;
}

inline std::vector<std::wstring> protectedRoots() {
    std::vector<std::wstring> roots;
    for (const auto* id : {&FOLDERID_Windows, &FOLDERID_System, &FOLDERID_SystemX86, &FOLDERID_ProgramFiles,
            &FOLDERID_ProgramFilesX64, &FOLDERID_ProgramFilesX86, &FOLDERID_ProgramFilesCommon,
            &FOLDERID_ProgramFilesCommonX64, &FOLDERID_ProgramFilesCommonX86, &FOLDERID_ProgramData, &FOLDERID_UserProfiles,
            &FOLDERID_Profile, &FOLDERID_LocalAppData, &FOLDERID_LocalAppDataLow, &FOLDERID_RoamingAppData,
            &FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads, &FOLDERID_Pictures,
            &FOLDERID_Music, &FOLDERID_Videos, &FOLDERID_Public, &FOLDERID_Startup, &FOLDERID_CommonStartup,
            &FOLDERID_Programs, &FOLDERID_CommonPrograms}) {
        auto path = filePath(known(*id));
        if (!path.empty()) roots.push_back(std::move(path));
    }
    roots.push_back(expand(L"%LOCALAPPDATA%\\Waymark\\WayRemove"));
    return roots;
}

inline std::wstring referencePath(std::wstring text) {
    text = trim(expand(text));
    if (text.size() > 4 && text.compare(0, 4, L"\\??\\") == 0) text.erase(0, 4);
    auto path = filePath(text);
    if (!path.empty()) {
        const auto ending = lower(path.substr(path.find_last_of(L'.') == std::wstring::npos ?
                                              path.size() : path.find_last_of(L'.')));
        if (ending == L".exe" || ending == L".sys" || ending == L".com") return path;
    }
    const auto parsed = parseCommand(text);
    return parsed.msi ? L"" : filePath(parsed.executable);
}

inline std::wstring shortcutTarget(const std::wstring& path) {
    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) return {};
    ComPtr<IPersistFile> file;
    if (FAILED(link.As(&file)) || FAILED(file->Load(path.c_str(), STGM_READ | STGM_SHARE_DENY_WRITE))) return {};
    wchar_t target[32768]{};
    if (FAILED(link->GetPath(target, static_cast<int>(std::size(target)), nullptr, SLGP_RAWPATH))) return {};
    return filePath(expand(target));
}

inline void addLink(std::vector<Candidate>& out, Kind kind, const std::wstring& path) {
    if (lower(fs::path(path).extension().wstring()) != L".lnk") return;
    const auto identity = wayremove_journal::fileIdentity(path);
    if (identity.empty()) return;
    const auto exe = shortcutTarget(path);
    if (!exe.empty()) out.emplace_back(kind, path, exe, L"", Source::HKCU, false, identity);
}

inline void startupCandidates(std::vector<Candidate>& out) {
    for (const auto source : startup_registry::sources()) {
        if (source.hive == startup_core::Hive::User && source.view == startup_core::View::Native32 && os64()) continue;
        if (source.view == startup_core::View::Native64 && !os64()) continue;
        for (const auto& entry : startup_registry::enumerate(source).entries) {
            if (!entry.rawComplete || entry.textState != startup_registry::TextState::Valid ||
                entry.snapshot.state != startup_core::State::Known) continue;
            const auto& id = std::get<startup_core::RegistryId>(entry.snapshot.id);
            const auto cmd = wide(entry.command);
            const auto exe = referencePath(cmd);
            const auto origin = id.hive == startup_core::Hive::User ? Source::HKCU :
                id.view == startup_core::View::Native64 ? Source::HKLM64 : Source::HKLM32;
            if (!exe.empty() && !id.name.empty())
                out.emplace_back(Kind::Startup, wide(id.key), exe, wide(id.name), origin, false, cmd);
        }
    }
    for (const auto scope : {startup_folders::Scope::User, startup_folders::Scope::Common})
        for (const auto& entry : startup_folders::enumerate(scope).entries)
            if (entry.identityComplete && entry.snapshot.state == startup_core::State::Known) {
                const auto count = out.size();
                addLink(out, Kind::Startup, wide(std::get<startup_core::FolderId>(entry.snapshot.id).path));
                if (out.size() != count && scope == startup_folders::Scope::Common) out.back().source = Source::HKLM64;
            }
}

inline void serviceCandidates(std::vector<Candidate>& out) {
    auto add = [&](const std::wstring& name) {
        Key key(HKEY_LOCAL_MACHINE, std::wstring(servicesKey) + L"\\" + name, KEY_WOW64_64KEY);
        const auto raw = readText(key.handle, L"ImagePath"), image = referencePath(raw);
        if (!image.empty()) out.emplace_back(Kind::Service, name, image, L"", Source::HKLM64, false, raw);
    };
    for (const auto& entry : startup_services::enumerate().entries)
        if (entry.configComplete) add(wide(std::get<startup_core::ServiceId>(entry.snapshot.id).key));
    // The WayStart SCM reader handles Win32 services. Driver registrations are inspected separately.
    Key key(HKEY_LOCAL_MACHINE, servicesKey, KEY_WOW64_64KEY);
    subkeys(key.handle, [&](const std::wstring& name) {
        Key item(HKEY_LOCAL_MACHINE, std::wstring(servicesKey) + L"\\" + name, KEY_WOW64_64KEY);
        if (readNumber(item.handle, L"Type") & SERVICE_DRIVER) add(name);
    });
}

struct Bstr {
    BSTR value = nullptr;
    ~Bstr() { SysFreeString(value); }
    std::wstring text() const { return value ? std::wstring(value, SysStringLen(value)) : L""; }
};

inline void readTasks(ITaskFolder* folder, std::vector<Candidate>& out, unsigned depth, unsigned& budget) {
    if (!budget || depth > 32) return;
    --budget;
    ComPtr<IRegisteredTaskCollection> tasks;
    long size = 0;
    if (SUCCEEDED(folder->GetTasks(TASK_ENUM_HIDDEN, &tasks)) && tasks && SUCCEEDED(tasks->get_Count(&size))) {
        for (long i = 1; i <= size && budget; ++i, --budget) {
            VARIANT index{};
            index.vt = VT_I4;
            index.lVal = i;
            ComPtr<IRegisteredTask> task;
            ComPtr<ITaskDefinition> definition;
            ComPtr<IActionCollection> actions;
            ComPtr<IAction> action;
            ComPtr<IExecAction> exec;
            long count = 0;
            if (FAILED(tasks->get_Item(index, &task)) || !task || FAILED(task->get_Definition(&definition)) ||
                !definition || FAILED(definition->get_Actions(&actions)) || !actions ||
                FAILED(actions->get_Count(&count)) || count != 1 || FAILED(actions->get_Item(1, &action)) ||
                !action || FAILED(action.As(&exec))) continue;
            Bstr path, exe, xml;
            if (FAILED(exec->get_Path(&exe.value)) || FAILED(task->get_Path(&path.value)) ||
                lower(path.text()).find(L"\\microsoft\\") == 0) continue;
            const auto target = filePath(expand(exe.text()));
            if (!target.empty() && SUCCEEDED(task->get_Xml(&xml.value)) && xml.value &&
                SysStringLen(xml.value) <= 1024 * 1024)
                out.emplace_back(Kind::Task, path.text(), target, L"", Source::HKLM64, false, xml.text());
        }
    }
    ComPtr<ITaskFolderCollection> folders;
    if (FAILED(folder->GetFolders(0, &folders)) || !folders || FAILED(folders->get_Count(&size))) return;
    for (long i = 1; i <= size && budget; ++i) {
        VARIANT index{};
        index.vt = VT_I4;
        index.lVal = i;
        ComPtr<ITaskFolder> child;
        if (SUCCEEDED(folders->get_Item(index, &child)) && child) readTasks(child.Get(), out, depth + 1, budget);
        else --budget;
    }
}

inline void taskCandidates(std::vector<Candidate>& out) {
    ComPtr<ITaskService> service;
    VARIANT none{};
    if (FAILED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service))) ||
        FAILED(service->Connect(none, none, none, none))) return;
    ComPtr<ITaskFolder> root;
    Bstr name;
    name.value = SysAllocString(L"\\");
    unsigned budget = 8192;
    if (name.value && SUCCEEDED(service->GetFolder(name.value, &root)) && root) readTasks(root.Get(), out, 0, budget);
}

inline void shortcutCandidates(std::vector<Candidate>& out) {
    for (const auto* id : {&FOLDERID_Desktop, &FOLDERID_PublicDesktop, &FOLDERID_Programs, &FOLDERID_CommonPrograms}) {
        const auto folder = existingLongPath(known(*id));
        if (folder.empty()) continue;
        std::error_code error;
        fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, error), end;
        for (unsigned remaining = 8192; !error && it != end && remaining; --remaining, it.increment(error)) {
            const auto path = it->path().wstring();
            const auto attributes = GetFileAttributesW(path.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) || it.depth() >= 8)
                it.disable_recursion_pending();
            else if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
                const auto count = out.size();
                addLink(out, Kind::Shortcut, path);
                if (out.size() != count && (id == &FOLDERID_PublicDesktop || id == &FOLDERID_CommonPrograms))
                    out.back().source = Source::HKLM64;
            }
        }
    }
}

inline void associationCandidates(std::vector<Candidate>& out, Source source) {
    const std::wstring base = L"Software\\Classes";
    Key classes(hive(source), base, view(source));
    subkeys(classes.handle, [&](const std::wstring& name) {
        if (name.empty() || name.front() == L'.' || name.find(L'.') == std::wstring::npos) return;
        const auto path = base + L"\\" + name;
        Key shell(hive(source), path + L"\\shell", view(source));
        if (!shell.handle) return;
        unsigned count = 0;
        bool open = false;
        subkeys(shell.handle, [&](const std::wstring& verb) { ++count; open = open || lower(verb) == L"open"; });
        if (count != 1 || !open) return;
        Key commandKey(hive(source), path + L"\\shell\\open\\command", view(source));
        if (!readText(commandKey.handle, L"DelegateExecute").empty()) return;
        const auto exe = referencePath(readText(commandKey.handle, nullptr));
        if (!exe.empty()) out.emplace_back(Kind::Association, path, exe, L"", source);
    });
}

inline std::wstring qualified(Source source, const std::wstring& key) {
    return (source == Source::HKCU ? L"HKCU\\" : L"HKLM\\") + key;
}

// Runs a console tool without a window and returns its standard output; false when it did not start or ran past the deadline.
inline bool captureOutput(const std::wstring& tool, std::wstring arguments, std::string& output, DWORD timeoutMs) {
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &inherit, 0)) return false;
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = write;
    startup.hStdError = write;
    PROCESS_INFORMATION process{};
    std::wstring line = L"\"" + tool + L"\" " + arguments;
    const BOOL started = CreateProcessW(tool.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    CloseHandle(write);
    if (!started) { CloseHandle(read); return false; }
    const auto until = GetTickCount64() + timeoutMs;
    bool finished = false;
    char buffer[4096];
    for (;;) {
        DWORD waiting = 0, got = 0;
        if (PeekNamedPipe(read, nullptr, 0, nullptr, &waiting, nullptr) && waiting) {
            if (!ReadFile(read, buffer, sizeof(buffer), &got, nullptr) || !got) break;
            output.append(buffer, got);
            continue;
        }
        if (WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0) {
            while (ReadFile(read, buffer, sizeof(buffer), &got, nullptr) && got) output.append(buffer, got);
            finished = true;
            break;
        }
        if (GetTickCount64() >= until) break;
        Sleep(20);
    }
    if (!finished && TerminateProcess(process.hProcess, ERROR_TIMEOUT)) WaitForSingleObject(process.hProcess, 5000);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    CloseHandle(read);
    return finished;
}
// "@{Package?ms-resource://...}" and similar resource names, as Settings shows them.
inline std::wstring resourceText(const std::wstring& value) {
    if (value.empty() || value[0] != L'@') return value;
    wchar_t text[512]{};
    return SUCCEEDED(SHLoadIndirectString(value.c_str(), text, 512, nullptr)) ? std::wstring(text) : L"";
}
inline std::wstring storeDisplayName(const std::wstring& full) {
    const auto key = L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppModel\\Repository\\Packages\\" + full;
    wchar_t value[1024]{};
    DWORD bytes = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"DisplayName", RRF_RT_REG_SZ, nullptr, value, &bytes) != ERROR_SUCCESS) return L"";
    const std::wstring name = value;
    return name.rfind(L"ms-resource:", 0) == 0 ? L"" : resourceText(name);
}
inline std::wstring manifestPublisher(const std::wstring& folder) {
    if (folder.empty()) return L"";
    HANDLE file = CreateFileW((folder + L"\\AppxManifest.xml").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return L"";
    std::string text(256 * 1024, '\0');
    DWORD got = 0;
    if (!ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &got, nullptr)) got = 0;
    CloseHandle(file);
    text.resize(got);
    const auto open = text.find("<PublisherDisplayName>"), close = text.find("</PublisherDisplayName>");
    if (open == std::string::npos || close == std::string::npos || close <= open) return L"";
    const auto value = text.substr(open + 22, close - open - 22);
    if (value.rfind("ms-resource:", 0) == 0) return L"";
    const int n = MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    std::wstring wide(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), wide.data(), n);
    return wide;
}
// The Store apps of the account WayRemove runs as. Empty when PowerShell is missing (Waymark PE) or did not answer.
inline std::vector<Program> storeApps() {
    std::vector<Program> rows;
    const auto shell = systemExe(L"WindowsPowerShell\\v1.0\\powershell.exe");
    if (shell.empty() || GetFileAttributesW(shell.c_str()) == INVALID_FILE_ATTRIBUTES) return rows;
    std::string output;
    if (!captureOutput(shell, L"-NoProfile -NonInteractive -Command \"[Console]::OutputEncoding=[Text.Encoding]::UTF8;"
                              L"Get-AppxPackage|ForEach-Object{$_.PackageFullName+'|'+[int]$_.IsFramework+'|'+[int]$_.NonRemovable+'|'+$_.SignatureKind+'|'+$_.Version+'|'+$_.InstallLocation+'|'+$_.Publisher}\"",
                       output, 60000)) return rows;
    const int n = MultiByteToWideChar(CP_UTF8, 0, output.data(), static_cast<int>(output.size()), nullptr, 0);
    std::wstring text(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, output.data(), static_cast<int>(output.size()), text.data(), n);
    std::size_t start = 0;
    while (start < text.size()) {
        auto end = text.find(L'\n', start);
        if (end == std::wstring::npos) end = text.size();
        StoreLine line;
        Program program;
        if (parseStoreLine(text.substr(start, end - start), line) &&
            storeProgram(line, storeDisplayName(line.full), manifestPublisher(line.location), shell, program))
            rows.push_back(std::move(program));
        start = end + 1;
    }
    return rows;
}

inline std::vector<Match> scan(const std::vector<Program>& chosen, const std::vector<Program>& inventory) {
    const auto targets = leftoverTargets(chosen);
    if (targets.empty()) return {};
    const auto roots = protectedRoots();
    auto installed = programs();
    std::vector<Candidate> candidates;
    std::vector<std::wstring> appData;
    for (const auto* id : {&FOLDERID_LocalAppData, &FOLDERID_LocalAppDataLow, &FOLDERID_RoamingAppData}) {
        const auto path = lower(filePath(known(*id)));
        if (!path.empty()) appData.push_back(path);
    }
    auto dataRoots = appData;
    const auto programData = filePath(known(FOLDERID_ProgramData));
    if (!programData.empty()) dataRoots.push_back(programData);
    auto folderRoots = dataRoots;
    for (const auto* id : {&FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX64, &FOLDERID_ProgramFilesX86}) {
        const auto path = filePath(known(*id));
        if (!path.empty()) folderRoots.push_back(path);
    }
    // Exact product names are also looked for directly under Program Files, in Documents and in the Start Menu;
    // none of these is ticked by default.
    auto bareRoots = folderRoots;
    const auto documents = lower(filePath(known(FOLDERID_Documents)));
    for (const auto* id : {&FOLDERID_Documents, &FOLDERID_Programs, &FOLDERID_CommonPrograms}) {
        const auto path = filePath(known(*id));
        if (path.empty()) continue;
        folderRoots.push_back(path);
        bareRoots.push_back(path);
    }
    const auto windows = lower(filePath(known(FOLDERID_Windows)));
    const auto profile = lower(filePath(known(FOLDERID_Profile)));
    auto addFolder = [&](const std::wstring& raw) {
        const auto path = existingLongPath(raw);
        if (path.empty()) return;
        const auto folded = lower(path);
        if (within(folded, windows)) return;
        const auto userFolder = within(folded, profile) || std::any_of(appData.begin(), appData.end(), [&](const auto& root) {
            return within(folded, root);
        });
        const auto flags = GetFileAttributesW(path.c_str());
        const auto identity = wayremove_journal::fileIdentity(path);
        if (flags != INVALID_FILE_ATTRIBUTES && (flags & FILE_ATTRIBUTE_DIRECTORY) && !identity.empty())
            candidates.emplace_back(Kind::Folder, path, L"", L"", userFolder ? Source::HKCU : Source::HKLM64, false, identity);
    };
    const auto& verified = installed;
    for (const auto& program : verified)
        if (selectedProduct(program, targets))
            candidates.emplace_back(Kind::RegistryKey, program.key, L"", L"", program.source);
    for (const auto& target : targets) {
        addFolder(target.location);
        const auto paths = productPaths(target);
        const auto addRegistry = [&](const std::wstring& relative) {
            if (protectedSoftwarePath(lower(relative))) return;
            const auto path = L"Software\\" + relative;
            for (const auto source : {Source::HKLM64, Source::HKLM32, Source::HKCU}) {
                if ((source == Source::HKLM64 && !os64()) ||
                    (target.source == Source::HKCU && source != Source::HKCU)) continue;
                Key key(hive(source), path, view(source));
                if (key.handle) candidates.emplace_back(Kind::RegistryKey, path, L"", L"", source);
            }
        };
        for (const auto& relative : paths.nested) {
            for (const auto& root : folderRoots) addFolder(root + L"\\" + relative);
            addRegistry(relative);
        }
        for (const auto& relative : paths.bare) {
            for (const auto& root : bareRoots) addFolder(root + L"\\" + relative);
            addRegistry(relative);
        }
    }

    startupCandidates(candidates);
    serviceCandidates(candidates);
    taskCandidates(candidates);
    shortcutCandidates(candidates);
    for (const auto source : {Source::HKLM64, Source::HKLM32, Source::HKCU})
        if (source != Source::HKLM64 || os64()) associationCandidates(candidates, source);

    // Keep pre-uninstall registrations in the inventory only for sharing checks.
    for (const auto& older : inventory)
        if (!selectedProduct(older, targets) && !selectedProduct(older, installed)) installed.push_back(older);
    std::vector<Match> matched = matchLeftovers(targets, installed, candidates, roots, bareRoots);
    for (auto& match : matched)
        if (match.item.kind == Kind::Folder && within(lower(filePath(match.item.path)), documents)) {
            match.reason += L" (in Documents: may hold the user's own files)";
            match.checked = false;
        }
    matched.erase(std::remove_if(matched.begin(), matched.end(), [](Match& match) {
        auto& item = match.item;
        if (item.kind != Kind::RegistryKey && item.kind != Kind::Association) return false;
        item.evidence = wayremove_journal::registryIdentity(qualified(item.source, item.path), view(item.source));
        return item.evidence.empty();
    }), matched.end());
    return matched;
}

inline wayremove_journal::Outcome apply(const std::vector<Match>& matches, const std::vector<Program>& reviewedTargets) {
    using J = wayremove_journal::Kind;
    std::vector<wayremove_journal::Target> targets;
    wayremove_journal::Outcome kept;
    const auto installed = programs();
    std::vector<std::wstring> folders;
    for (const auto& match : matches)
        if (match.checked && match.item.kind == Kind::Folder) folders.push_back(lower(filePath(match.item.path)));
    for (const auto& match : matches) {
        if (!match.checked) continue;
        const auto& item = match.item;
        // A ticked item inside a ticked folder goes with the folder (a Start Menu folder and its shortcut).
        const auto own = lower(filePath(item.path));
        if (item.kind != Kind::RegistryKey && item.kind != Kind::Association && item.kind != Kind::Service &&
            item.kind != Kind::Task && !own.empty() && std::any_of(folders.begin(), folders.end(), [&](const auto& folder) {
                return own != folder && within(own, folder);
            })) continue;
        if (item.kind == Kind::Folder) {
            const auto path = lower(filePath(item.path));
            const bool nowShared = std::any_of(installed.begin(), installed.end(), [&](const Program& program) {
                const auto location = lower(filePath(program.location));
                return !selectedProduct(program, reviewedTargets) && (within(path, location) || within(location, path));
            });
            if (nowShared) {
                ++kept.failed;
                kept.lines.push_back(L"Kept " + item.path + L". Another installed program uses this folder.");
                continue;
            }
        }
        const bool registryValue = item.kind == Kind::Startup && !item.value.empty();
        if (item.kind == Kind::Folder || item.kind == Kind::Shortcut || (item.kind == Kind::Startup && !registryValue))
            targets.push_back({J::File, item.path, L"", 0, item.evidence});
        else if (item.kind == Kind::Service) targets.push_back({J::Service, item.path, L"", 0, item.evidence});
        else if (item.kind == Kind::Task) targets.push_back({J::Task, item.path, L"", 0, item.evidence});
        else targets.push_back({registryValue ? J::RegistryValue : J::RegistryKey,
            qualified(item.source, item.path), item.value, view(item.source), item.evidence});
    }
    auto outcome = wayremove_journal::apply(targets);
    outcome.failed += kept.failed;
    outcome.lines.insert(outcome.lines.begin(), kept.lines.begin(), kept.lines.end());
    return outcome;
}
}

