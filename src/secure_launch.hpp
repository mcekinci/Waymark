#pragma once
#include <windows.h>
#include <aclapi.h>
#include <string>
#include <utility>
#include <vector>

namespace secure_launch {
struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE h = INVALID_HANDLE_VALUE) : value(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(std::exchange(other.value, INVALID_HANDLE_VALUE)) {}
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) {
            reset();
            value = std::exchange(other.value, INVALID_HANDLE_VALUE);
        }
        return *this;
    }
    ~Handle() { reset(); }
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
    void reset() {
        if (*this) CloseHandle(value);
        value = INVALID_HANDLE_VALUE;
    }
};

inline Handle pinExecutable(const std::wstring& path) {
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    BY_HANDLE_FILE_INFORMATION attributes{};
    if (!file || !GetFileInformationByHandle(file.value, &attributes) ||
        (attributes.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        return Handle();
    return file;
}

// Open each directory without following a reparse point and keep its name from
// being redirected while Windows opens the executable by path.
struct Pin {
    std::wstring path;
    std::vector<Handle> parents;
    Handle file;
    bool open(const std::wstring& candidate) {
        wchar_t full[32768];
        const DWORD length = GetFullPathNameW(candidate.c_str(), _countof(full), full, nullptr);
        if (length < 4 || length >= _countof(full) || full[1] != L':' || full[2] != L'\\')
            return false;
        Pin held;
        held.path.assign(full, length);
        for (size_t end = held.path.find(L'\\', 3); end != std::wstring::npos;
             end = held.path.find(L'\\', end + 1)) {
            const auto directory = held.path.substr(0, end);
            Handle parent(CreateFileW(directory.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
                                      nullptr));
            BY_HANDLE_FILE_INFORMATION attributes{};
            if (!parent || !GetFileInformationByHandle(parent.value, &attributes) ||
                !(attributes.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
                (attributes.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
            held.parents.push_back(std::move(parent));
        }
        held.file = pinExecutable(held.path);
        if (!held.file) return false;
        *this = std::move(held);
        return true;
    }
};

// Unknown access is treated as a writable folder for review and launch policy.
inline bool folderMayBeUserWritable(std::wstring folder) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE, &token)) return true;
    Handle processToken(token);
    TOKEN_ELEVATION_TYPE type{};
    DWORD returned = 0;
    if (!GetTokenInformation(token, TokenElevationType, &type, sizeof(type), &returned)) return true;
    Handle linkedToken;
    if (type == TokenElevationTypeFull) {
        TOKEN_LINKED_TOKEN linked{};
        if (!GetTokenInformation(token, TokenLinkedToken, &linked, sizeof(linked), &returned)) return true;
        linkedToken = Handle(linked.LinkedToken);
        token = linkedToken.value;
    } else if (type == TokenElevationTypeDefault) {
        TOKEN_ELEVATION elevation{};
        if (!GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &returned)) return true;
        if (elevation.TokenIsElevated) {
            // With UAC disabled there is no linked token. Remove the enabled
            // Administrators SID and privileges from the token used to check the DACL.
            BYTE sid[SECURITY_MAX_SID_SIZE]{};
            DWORD bytes = sizeof(sid);
            HANDLE restricted = nullptr;
            SID_AND_ATTRIBUTES administrators{sid, 0};
            if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, sid, &bytes) ||
                !CreateRestrictedToken(token, DISABLE_MAX_PRIVILEGE, 1, &administrators, 0, nullptr,
                                       0, nullptr, &restricted)) return true;
            linkedToken = Handle(restricted);
            token = linkedToken.value;
        }
    }
    HANDLE impersonation = nullptr;
    if (!DuplicateToken(token, SecurityImpersonation, &impersonation)) return true;
    Handle accessToken(impersonation);
    PSECURITY_DESCRIPTOR security = nullptr;
    const DWORD result = GetNamedSecurityInfoW(folder.data(), SE_FILE_OBJECT,
        OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
        nullptr, nullptr, nullptr, nullptr, &security);
    if (result != ERROR_SUCCESS) return true;
    GENERIC_MAPPING mapping{FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS};
    DWORD rights = 0, size = sizeof(PRIVILEGE_SET);
    PRIVILEGE_SET privileges{};
    BOOL allowed = FALSE;
    const BOOL checked = AccessCheck(security, impersonation, MAXIMUM_ALLOWED, &mapping, &privileges, &size,
                                     &rights, &allowed);
    LocalFree(security);
    constexpr DWORD changes = FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY | FILE_DELETE_CHILD |
        DELETE | WRITE_DAC | WRITE_OWNER;
    return !checked || (allowed && (rights & changes) != 0);
}
}
