#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <ktmw32.h>
#include <sddl.h>
#include <shlobj.h>
#include <taskschd.h>
#include <winternl.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

#include "wayprivacy_core.hpp"
#include "wayremove_journal_codec.hpp"

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ktmw32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "taskschd.lib")
#pragma comment(lib, "uuid.lib")

namespace wayremove_journal {

enum class Kind { File, RegistryKey, RegistryValue, Service, Task };
struct Target {
    Kind kind;
    std::wstring path;
    std::wstring value;
    REGSAM view = 0;
    std::wstring expected;
};
struct Outcome {
    std::wstring location;
    std::vector<std::wstring> lines;
    unsigned succeeded = 0;
    unsigned failed = 0;
};

inline std::wstring root() {
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &local)) || !local) return {};
    const auto path = std::wstring(local) + L"\\Waymark\\WayRemove";
    CoTaskMemFree(local);
    return path;
}

namespace detail {
using Microsoft::WRL::ComPtr;
struct Handle {
    HANDLE value;
    explicit Handle(HANDLE handle) : value(handle) {}
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(other.value) { other.value = INVALID_HANDLE_VALUE; }
};
struct Key {
    HKEY value = nullptr;
    ~Key() { if (value) RegCloseKey(value); }
    Key() = default;
    Key(const Key&) = delete;
    Key& operator=(const Key&) = delete;
};
struct ComApartment {
    HRESULT status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~ComApartment() { if (SUCCEEDED(status)) CoUninitialize(); }
    bool ready() const { return SUCCEEDED(status) || status == RPC_E_CHANGED_MODE; }
};
struct AutomationString {
    BSTR value = nullptr;
    AutomationString() = default;
    explicit AutomationString(const std::wstring& text) : value(SysAllocString(text.c_str())) {}
    ~AutomationString() { SysFreeString(value); }
    std::wstring text() const { return value ? std::wstring(value, SysStringLen(value)) : std::wstring{}; }
    AutomationString(const AutomationString&) = delete;
    AutomationString& operator=(const AutomationString&) = delete;
};

constexpr DWORD MaxRecordBytes = 32 * 1024 * 1024;
constexpr wchar_t Version[] = L"WayRemove 1";

inline bool equal(const std::wstring& first, const std::wstring& second) {
    return CompareStringOrdinal(first.c_str(), -1, second.c_str(), -1, TRUE) == CSTR_EQUAL;
}

inline bool absent(DWORD error) {
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

inline bool plainName(const std::wstring& name) {
    return !name.empty() && name != L"." && name != L".." && name.find_first_of(L"\\/:") == std::wstring::npos &&
        name.find(L'\0') == std::wstring::npos;
}

inline bool localPath(const std::wstring& path, bool missingLeaf = false) {
    if (path.size() < 4 || path[1] != L':' || path[2] != L'\\' ||
        path.find_first_of(L"/:", 3) != std::wstring::npos || path.find(L'\0') != std::wstring::npos) return false;
    const auto drive = path.substr(0, 3);
    if (GetDriveTypeW(drive.c_str()) != DRIVE_FIXED) return false;
    size_t end = 2;
    do {
        const size_t begin = end + 1;
        end = path.find(L'\\', begin);
        const auto name = path.substr(begin, end == std::wstring::npos ? end : end - begin);
        if (!plainName(name) || name.back() == L'.' || name.back() == L' ') return false;
        const DWORD attributes = GetFileAttributesW(path.substr(0, end).c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES)
            return missingLeaf && end == std::wstring::npos && absent(GetLastError());
        if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) return false;
        if (end != std::wstring::npos && !(attributes & FILE_ATTRIBUTE_DIRECTORY)) return false;
    } while (end != std::wstring::npos);
    return true;
}

inline std::wstring identity(const std::wstring& path) {
    if (!localPath(path)) return {};
    const Handle file(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (file.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(file.value, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return {};
    return std::to_wstring(info.dwVolumeSerialNumber) + L":" + std::to_wstring(info.nFileIndexHigh) +
        L":" + std::to_wstring(info.nFileIndexLow) + L":" + std::to_wstring(info.ftLastWriteTime.dwHighDateTime) +
        L":" + std::to_wstring(info.ftLastWriteTime.dwLowDateTime) + L":" + std::to_wstring(info.nFileSizeHigh) +
        L":" + std::to_wstring(info.nFileSizeLow);
}

inline bool existingDirectory(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
        (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY;
}

inline bool pinDirectory(const std::wstring& path, std::vector<Handle>& pinned) {
    Handle folder(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (folder.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(folder.value, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != FILE_ATTRIBUTE_DIRECTORY)
        return false;
    pinned.push_back(std::move(folder));
    return true;
}

inline bool pinJournal(const std::wstring& base, std::vector<Handle>& pinned) {
    constexpr wchar_t suffix[] = L"\\Waymark\\WayRemove";
    if (base.size() <= ARRAYSIZE(suffix) + 2 || base[1] != L':' || base[2] != L'\\' ||
        base.find_first_of(L"/:", 3) != std::wstring::npos || GetDriveTypeW(base.substr(0, 3).c_str()) != DRIVE_FIXED)
        return false;
    const size_t localEnd = base.size() - ARRAYSIZE(suffix) + 1;
    size_t end = 2;
    do {
        const size_t begin = end + 1;
        end = base.find(L'\\', begin);
        const auto component = base.substr(begin, end == std::wstring::npos ? end : end - begin);
        const auto path = base.substr(0, end);
        if (!plainName(component) || component.back() == L'.' || component.back() == L' ') return false;
        if (begin > localEnd && !CreateDirectoryW(path.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
            return false;
        if (!pinDirectory(path, pinned)) return false;
    } while (end != std::wstring::npos);
    return true;
}

inline std::wstring guid() {
    GUID id{};
    wchar_t text[40]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, text, ARRAYSIZE(text))) return {};
    return std::wstring(text + 1, 36);
}

inline bool isStamp(const std::wstring& name) {
    constexpr wchar_t mask[] = L"0000-00-00 00-00-00.000-00000000-0000-0000-0000-000000000000";
    if (name.size() != ARRAYSIZE(mask) - 1) return false;
    for (size_t i = 0; i < name.size(); ++i) {
        const wchar_t ch = name[i];
        if (mask[i] != L'0') {
            if (ch != mask[i]) return false;
        } else if (!((ch >= L'0' && ch <= L'9') ||
                     (i >= 24 && ((ch >= L'a' && ch <= L'f') || (ch >= L'A' && ch <= L'F'))))) return false;
    }
    return true;
}

inline std::wstring newSession(const std::wstring& base) {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    wchar_t stamp[30]{};
    swprintf_s(stamp, L"%04u-%02u-%02u %02u-%02u-%02u.%03u-", unsigned(now.wYear), unsigned(now.wMonth),
        unsigned(now.wDay), unsigned(now.wHour), unsigned(now.wMinute), unsigned(now.wSecond),
        unsigned(now.wMilliseconds));
    const auto suffix = guid();
    if (suffix.empty()) return {};
    auto folder = base + L"\\" + stamp + suffix;
    return CreateDirectoryW(folder.c_str(), nullptr) ? folder : std::wstring{};
}

// Retain the high-integrity label when a staged record is renamed over the prior state.
// A process running without elevation can read history but cannot edit trusted record contents.
inline bool trustedFile(HANDLE file) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) return false;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    PSID owner = nullptr;
    PACL access = nullptr;
    PACL label = nullptr;
    if (GetSecurityInfo(file, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION |
        LABEL_SECURITY_INFORMATION, &owner, nullptr, &access,
        &label, &descriptor) != ERROR_SUCCESS) return false;
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    bool protectedAccess = owner && IsWellKnownSid(owner, WinBuiltinAdministratorsSid) && access &&
        GetSecurityDescriptorControl(descriptor, &control, &revision) && (control & SE_DACL_PROTECTED);
    for (WORD index = 0; protectedAccess && index < access->AceCount; ++index) {
        void* raw = nullptr;
        if (!GetAce(access, index, &raw)) {
            protectedAccess = false;
            break;
        }
        const auto* allowed = static_cast<const ACCESS_ALLOWED_ACE*>(raw);
        if (allowed->Header.AceType != ACCESS_ALLOWED_ACE_TYPE) {
            protectedAccess = false;
            break;
        }
        PSID sid = const_cast<DWORD*>(&allowed->SidStart);
        if (!IsWellKnownSid(sid, WinBuiltinAdministratorsSid) && !IsWellKnownSid(sid, WinLocalSystemSid) &&
            (allowed->Mask & ~(FILE_GENERIC_READ | GENERIC_READ))) protectedAccess = false;
    }
    void* ace = nullptr;
    bool valid = false;
    if (label && label->AceCount == 1 && GetAce(label, 0, &ace)) {
        const auto* mandatory = static_cast<SYSTEM_MANDATORY_LABEL_ACE*>(ace);
        if (mandatory->Header.AceType == SYSTEM_MANDATORY_LABEL_ACE_TYPE &&
            (mandatory->Mask & SYSTEM_MANDATORY_LABEL_NO_WRITE_UP)) {
            PSID sid = const_cast<DWORD*>(&mandatory->SidStart);
            valid = IsWellKnownSid(sid, WinHighLabelSid);
        }
    }
    LocalFree(descriptor);
    return valid && protectedAccess;
}

inline std::wstring tokenUserSid(HANDLE token) {
    DWORD length = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &length);
    if (!length) return {};
    std::vector<BYTE> data(length);
    if (!GetTokenInformation(token, TokenUser, data.data(), length, &length)) return {};
    LPWSTR text = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid, &text)) return {};
    const std::wstring sid(text);
    LocalFree(text);
    return sid;
}

inline std::wstring currentUserSid() {
    HANDLE opened = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &opened)) return {};
    const Handle token(opened);
    return tokenUserSid(token.value);
}

inline bool writeFile(const std::wstring& path, const void* data, DWORD size) {
    const auto sid = currentUserSid();
    if (sid.empty()) return false;
    const auto sddl = L"O:BAD:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FR;;;" + sid + L")S:(ML;;NW;;;HI)";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),
        SDDL_REVISION_1, &descriptor, nullptr)) return false;
    SECURITY_ATTRIBUTES security{sizeof(security), descriptor, FALSE};
    const Handle file(CreateFileW(path.c_str(), GENERIC_WRITE | READ_CONTROL, 0, &security, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    LocalFree(descriptor);
    DWORD written = 0;
    return file.value != INVALID_HANDLE_VALUE && trustedFile(file.value) &&
        WriteFile(file.value, data, size, &written, nullptr) && written == size && FlushFileBuffers(file.value);
}

inline bool store(const std::wstring& path, const std::vector<std::wstring>& record) {
    const auto encoded = encodeFields(record);
    if (encoded.size() > MaxRecordBytes) return false;
    const auto suffix = guid();
    if (suffix.empty()) return false;
    const auto stage = path + L"." + suffix + L".pending";
    if (!writeFile(stage, encoded.data(), static_cast<DWORD>(encoded.size()))) return false;
    return MoveFileExW(stage.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
}

inline bool load(const std::wstring& path, std::vector<std::wstring>& record) {
    const Handle file(CreateFileW(path.c_str(), GENERIC_READ | READ_CONTROL, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    LARGE_INTEGER size{};
    if (file.value == INVALID_HANDLE_VALUE || !trustedFile(file.value) || !GetFileSizeEx(file.value, &size) ||
        size.QuadPart <= 0 || size.QuadPart > MaxRecordBytes) return false;
    std::string encoded(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    return ReadFile(file.value, encoded.data(), static_cast<DWORD>(encoded.size()), &read, nullptr) &&
        read == encoded.size() && decodeFields(encoded, record);
}

inline std::wstring bytesToField(const BYTE* bytes, size_t size) {
    std::wstring field;
    field.reserve(size);
    for (size_t i = 0; i < size; ++i) field += static_cast<wchar_t>(bytes[i]);
    return field;
}

inline std::vector<BYTE> fieldToBytes(const std::wstring& field) {
    std::vector<BYTE> bytes;
    bytes.reserve(field.size());
    for (const auto unit : field) bytes.push_back(static_cast<BYTE>(unit));
    return bytes;
}

inline bool number(const std::wstring& field, DWORD& result) {
    if (field.empty() || field.size() > 10) return false;
    unsigned long long value = 0;
    for (const auto ch : field) {
        if (ch < L'0' || ch > L'9') return false;
        value = value * 10 + ch - L'0';
    }
    if (value > MAXDWORD) return false;
    result = static_cast<DWORD>(value);
    return true;
}

inline bool openTarget(const Target& target, HKEY& hive, std::wstring& path) {
    if (target.view != 0 && target.view != KEY_WOW64_32KEY && target.view != KEY_WOW64_64KEY) return false;
    if (target.path.size() < 6 || target.path[4] != L'\\' || target.path.find(L'\0') != std::wstring::npos) return false;
    const auto name = target.path.substr(0, 4);
    if (equal(name, L"HKLM")) hive = HKEY_LOCAL_MACHINE;
    else if (equal(name, L"HKCU")) hive = HKEY_CURRENT_USER;
    else return false;
    path = target.path.substr(5);
    return path.front() != L'\\' && path.back() != L'\\' && path.find(L"\\\\") == std::wstring::npos &&
        target.value.find(L'\0') == std::wstring::npos;
}

inline bool registryLink(HKEY key) {
    DWORD type = 0;
    const auto status = RegQueryValueExW(key, L"SymbolicLinkValue", nullptr, &type, nullptr, nullptr);
    return status != ERROR_FILE_NOT_FOUND && (status != ERROR_SUCCESS || type == REG_LINK);
}

inline bool openRegistryKey(HKEY parent, const std::wstring& component, REGSAM access, HANDLE transaction, Key& key) {
    if (!transaction) {
        return RegOpenKeyExW(parent, component.c_str(), REG_OPTION_OPEN_LINK, access,
            &key.value) == ERROR_SUCCESS && !registryLink(key.value);
    }
    // RegOpenKeyTransacted reserves ulOptions. Its native counterpart can open the link
    // itself while joining the transaction, so a symbolic link cannot redirect a removal.
    using OpenKey = NTSTATUS (NTAPI*)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, ULONG, HANDLE);
    static const OpenKey open = [] {
        const auto symbol = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtOpenKeyTransactedEx");
        OpenKey function = nullptr;
        static_assert(sizeof(function) == sizeof(symbol));
        std::memcpy(&function, &symbol, sizeof(function));
        return function;
    }();
    if (!open) return false;
    Key user;
    auto name = component;
    HANDLE root = parent;
    if (parent == HKEY_LOCAL_MACHINE) {
        root = nullptr;
        name = L"\\Registry\\Machine\\" + name;
    } else if (parent == HKEY_CURRENT_USER) {
        if (RegOpenCurrentUser(KEY_QUERY_VALUE, &user.value) != ERROR_SUCCESS) return false;
        root = user.value;
    }
    if (name.size() > 32766) return false;
    const auto bytes = static_cast<USHORT>(name.size() * sizeof(wchar_t));
    UNICODE_STRING nativeName{bytes, bytes, name.data()};
    OBJECT_ATTRIBUTES attributes{sizeof(attributes), root, &nativeName, OBJ_CASE_INSENSITIVE, nullptr, nullptr};
    HANDLE opened = nullptr;
    if (open(&opened, access, &attributes, REG_OPTION_OPEN_LINK, transaction) < 0) return false;
    key.value = static_cast<HKEY>(opened);
    return !registryLink(key.value);
}

inline bool openRegistryPath(HKEY hive, const std::wstring& path, REGSAM access, REGSAM view,
                             HANDLE transaction, Key& result) {
    size_t begin = 0;
    Key previous;
    while (true) {
        const size_t end = path.find(L'\\', begin);
        Key key;
        const auto component = path.substr(begin, end == std::wstring::npos ? end : end - begin);
        const auto desired = KEY_QUERY_VALUE | view | (end == std::wstring::npos ? access : 0);
        if (component.empty() || !openRegistryKey(previous.value ? previous.value : hive, component, desired, transaction, key))
            return false;
        if (end == std::wstring::npos) {
            result.value = key.value;
            key.value = nullptr;
            return true;
        }
        std::swap(key.value, previous.value);
        begin = end + 1;
    }
}

inline std::wstring registryTime(HKEY key) {
    FILETIME time{};
    if (RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        nullptr, nullptr, &time) != ERROR_SUCCESS) return {};
    return std::to_wstring(time.dwHighDateTime) + L":" + std::to_wstring(time.dwLowDateTime);
}

struct SavedValue {
    std::wstring name;
    DWORD type = REG_NONE;
    std::vector<BYTE> data;
};
struct SavedKey {
    std::wstring relativePath;
    std::vector<SavedValue> values;
};

inline bool readValue(HKEY key, const std::wstring& name, SavedValue& saved) {
    DWORD size = 0;
    if (RegQueryValueExW(key, name.c_str(), nullptr, &saved.type, nullptr, &size) != ERROR_SUCCESS ||
        size > MaxRecordBytes / 4) return false;
    saved.name = name;
    saved.data.resize(size);
    if (RegQueryValueExW(key, name.c_str(), nullptr, &saved.type, saved.data.data(), &size) != ERROR_SUCCESS ||
        size > saved.data.size()) return false;
    saved.data.resize(size);
    return saved.type != REG_LINK;
}

inline bool snapshot(HKEY key, const std::wstring& path, REGSAM view, HANDLE transaction,
                     std::vector<SavedKey>& saved, size_t& budget, unsigned depth = 0) {
    DWORD children = 0, values = 0, maxChild = 0, maxValue = 0, maxData = 0;
    if (depth > 64 || RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &children, &maxChild, nullptr,
        &values, &maxValue, &maxData, nullptr, nullptr) != ERROR_SUCCESS || maxData > MaxRecordBytes / 4 ||
        children > 100000 || values > 100000 || budget < path.size() + 32) return false;
    budget -= path.size() + 32;
    SavedKey entry{path, {}};
    std::wstring name(static_cast<size_t>(maxValue) + 1, L'\0');
    std::vector<BYTE> data(static_cast<size_t>(maxData) + 1);
    for (DWORD index = 0; index < values; ++index) {
        DWORD nameSize = static_cast<DWORD>(name.size()), dataSize = static_cast<DWORD>(data.size()), type = 0;
        if (RegEnumValueW(key, index, name.data(), &nameSize, nullptr, &type, data.data(), &dataSize) != ERROR_SUCCESS ||
            type == REG_LINK || budget < nameSize + dataSize + 32) return false;
        budget -= nameSize + dataSize + 32;
        entry.values.push_back({name.substr(0, nameSize), type, {data.begin(), data.begin() + dataSize}});
    }
    saved.push_back(std::move(entry));
    name.resize(static_cast<size_t>(maxChild) + 1);
    for (DWORD index = 0; index < children; ++index) {
        DWORD length = static_cast<DWORD>(name.size());
        if (RegEnumKeyExW(key, index, name.data(), &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            return false;
        const auto child = name.substr(0, length);
        Key opened;
        if (!openRegistryKey(key, child, KEY_READ | view, transaction, opened) ||
            !snapshot(opened.value, path.empty() ? child : path + L"\\" + child, view, transaction, saved, budget, depth + 1))
            return false;
    }
    return true;
}

inline void packRegistry(const std::vector<SavedKey>& saved, std::vector<std::wstring>& record) {
    for (const auto& key : saved) {
        record.push_back(key.relativePath);
        record.push_back(std::to_wstring(key.values.size()));
        for (const auto& value : key.values) {
            record.push_back(value.name);
            record.push_back(std::to_wstring(value.type));
            record.push_back(bytesToField(value.data.data(), value.data.size()));
        }
    }
}

inline bool unpackRegistry(const std::vector<std::wstring>& record, size_t start, std::vector<SavedKey>& saved) {
    while (start < record.size()) {
        if (record.size() - start < 2) return false;
        SavedKey key{record[start++], {}};
        DWORD count = 0;
        if (!number(record[start++], count) || count > (record.size() - start) / 3) return false;
        for (DWORD i = 0; i < count; ++i) {
            SavedValue value{record[start++], 0, {}};
            if (!number(record[start++], value.type) || value.type == REG_LINK) return false;
            value.data = fieldToBytes(record[start++]);
            key.values.push_back(std::move(value));
        }
        saved.push_back(std::move(key));
    }
    return !saved.empty() && saved.front().relativePath.empty();
}

inline std::wstring quotedRegName(const std::wstring& text) {
    std::wstring quoted = L"\"";
    for (wchar_t ch : text) {
        if (ch == L'\\' || ch == L'"') quoted += L'\\';
        quoted += ch;
    }
    return quoted + L"\"";
}

inline bool exportRegistry(const std::wstring& file, const Target& target, const std::vector<SavedKey>& saved) {
    constexpr wchar_t digits[] = L"0123456789abcdef";
    const auto hive = equal(target.path.substr(0, 4), L"HKLM") ? L"HKEY_LOCAL_MACHINE" : L"HKEY_CURRENT_USER";
    const auto base = hive + target.path.substr(4);
    std::wstring text = L"\ufeffWindows Registry Editor Version 5.00\r\n";
    for (const auto& key : saved) {
        const auto path = key.relativePath.empty() ? base : base + L"\\" + key.relativePath;
        if (path.find_first_of(L"\r\n[]") != std::wstring::npos) return false;
        text += L"\r\n[" + path + L"]\r\n";
        for (const auto& value : key.values) {
            if (value.name.find_first_of(L"\r\n") != std::wstring::npos) return false;
            text += value.name.empty() ? L"@" : quotedRegName(value.name);
            wchar_t type[20]{};
            swprintf_s(type, L"=hex(%x):", value.type);
            text += type;
            for (size_t i = 0; i < value.data.size(); ++i) {
                if (i) text += i % 24 ? L"," : L",\\\r\n  ";
                const BYTE byte = value.data[i];
                text += digits[byte >> 4];
                text += digits[byte & 15];
            }
            text += L"\r\n";
        }
    }
    if (text.size() > MaxRecordBytes / sizeof(wchar_t)) return false;
    return writeFile(file, text.data(), static_cast<DWORD>(text.size() * sizeof(wchar_t)));
}

inline bool valueCommandMatches(const SavedValue& value, const std::wstring& expected) {
    if (expected.empty()) return true;
    if ((value.type != REG_SZ && value.type != REG_EXPAND_SZ) || value.data.size() % sizeof(wchar_t)) return false;
    std::wstring text(value.data.size() / sizeof(wchar_t), L'\0');
    if (!text.empty()) memcpy(text.data(), value.data.data(), value.data.size());
    while (!text.empty() && text.back() == L'\0') text.pop_back();
    return equal(text, expected);
}

inline bool deleteTree(HKEY hive, HKEY root, const std::wstring& name, REGSAM view, HANDLE transaction,
                       const std::vector<SavedKey>& saved) {
    for (auto it = saved.rbegin(); it != saved.rend() && !it->relativePath.empty(); ++it) {
        const auto split = it->relativePath.rfind(L'\\');
        Key parent;
        if (split != std::wstring::npos &&
            !openRegistryPath(root, it->relativePath.substr(0, split), KEY_ENUMERATE_SUB_KEYS, view, transaction, parent))
            return false;
        const auto leaf = split == std::wstring::npos ? it->relativePath : it->relativePath.substr(split + 1);
        if (RegDeleteKeyTransactedW(parent.value ? parent.value : root, leaf.c_str(), view, 0, transaction,
            nullptr) != ERROR_SUCCESS)
            return false;
    }
    const auto split = name.rfind(L'\\');
    Key parent;
    if (split != std::wstring::npos &&
        !openRegistryPath(hive, name.substr(0, split), KEY_ENUMERATE_SUB_KEYS, view, transaction, parent)) return false;
    const auto leaf = split == std::wstring::npos ? name : name.substr(split + 1);
    return RegDeleteKeyTransactedW(parent.value ? parent.value : hive, leaf.c_str(), view, 0, transaction,
        nullptr) == ERROR_SUCCESS;
}

inline bool removeRegistry(const Target& target, const std::wstring& file,
                           std::vector<std::wstring>& record, std::wstring& why) {
    HKEY hive = nullptr;
    std::wstring path;
    if (!openTarget(target, hive, path)) return false;
    const Handle transaction(CreateTransaction(nullptr, nullptr, 0, 0, 0, 0, nullptr));
    if (transaction.value == INVALID_HANDLE_VALUE) return false;
    Key key;
    const bool valueOnly = target.kind == Kind::RegistryValue;
    if (!openRegistryPath(hive, path, valueOnly ? KEY_SET_VALUE : KEY_READ | DELETE, target.view,
        transaction.value, key)) return false;
    std::vector<SavedKey> saved;
    if (valueOnly) {
        SavedValue value;
        if (!readValue(key.value, target.value, value) || !valueCommandMatches(value, target.expected)) {
            why = L"The registry value was unavailable or changed after review.";
            return false;
        }
        saved.push_back({L"", {std::move(value)}});
    } else {
        if (target.expected.empty() || registryTime(key.value) != target.expected) {
            why = L"The registry key changed after review or its original state could not be verified.";
            return false;
        }
        size_t budget = MaxRecordBytes / 4;
        if (!snapshot(key.value, {}, target.view, transaction.value, saved, budget)) return false;
    }
    packRegistry(saved, record);
    if (!exportRegistry(file + L".reg", target, saved) || !store(file, record)) {
        why = L"The registry backup could not be saved.";
        return false;
    }
    const bool removed = valueOnly ? RegDeleteValueW(key.value, target.value.c_str()) == ERROR_SUCCESS :
        deleteTree(hive, key.value, path, target.view, transaction.value, saved);
    return removed && CommitTransaction(transaction.value);
}

inline bool restoreRegistry(const Target& target, const std::vector<std::wstring>& record, std::wstring& why) {
    HKEY hive = nullptr;
    std::wstring path;
    std::vector<SavedKey> saved;
    if (!openTarget(target, hive, path) || !unpackRegistry(record, 8, saved)) return false;
    const Handle transaction(CreateTransaction(nullptr, nullptr, 0, 0, 0, 0, nullptr));
    if (transaction.value == INVALID_HANDLE_VALUE) return false;
    if (target.kind == Kind::RegistryValue) {
        if (saved.size() != 1 || saved[0].values.size() != 1 || saved[0].values[0].name != target.value) return false;
        Key key;
        if (!openRegistryPath(hive, path, KEY_SET_VALUE, target.view, transaction.value, key)) return false;
        if (RegQueryValueExW(key.value, target.value.c_str(), nullptr, nullptr, nullptr, nullptr) != ERROR_FILE_NOT_FOUND) {
            why = L"The value already exists or its absence could not be verified.";
            return false;
        }
        const auto& value = saved[0].values[0];
        if (RegSetValueExW(key.value, value.name.c_str(), 0, value.type, value.data.data(),
            static_cast<DWORD>(value.data.size())) != ERROR_SUCCESS) return false;
    } else {
        const auto split = path.rfind(L'\\');
        if (split == std::wstring::npos) return false;
        Key parent, root;
        if (!openRegistryPath(hive, path.substr(0, split), KEY_CREATE_SUB_KEY, target.view, transaction.value, parent))
            return false;
        DWORD disposition = 0;
        if (RegCreateKeyTransactedW(parent.value, path.substr(split + 1).c_str(), 0, nullptr, 0,
            KEY_WRITE | target.view, nullptr, &root.value, &disposition, transaction.value, nullptr) != ERROR_SUCCESS ||
            disposition != REG_CREATED_NEW_KEY) {
            why = L"The key already exists or a new key could not be created.";
            return false;
        }
        for (const auto& entry : saved) {
            Key child;
            HKEY key = root.value;
            if (!entry.relativePath.empty()) {
                if (RegCreateKeyTransactedW(root.value, entry.relativePath.c_str(), 0, nullptr, 0, KEY_WRITE | target.view,
                    nullptr, &child.value, &disposition, transaction.value, nullptr) != ERROR_SUCCESS ||
                    disposition != REG_CREATED_NEW_KEY) return false;
                key = child.value;
            }
            for (const auto& value : entry.values) {
                if (RegSetValueExW(key, value.name.c_str(), 0, value.type, value.data.data(),
                    static_cast<DWORD>(value.data.size())) != ERROR_SUCCESS) return false;
            }
        }
    }
    return CommitTransaction(transaction.value) != FALSE;
}

inline std::wstring recycleIdentity(IShellItem* item) {
    PIDLIST_ABSOLUTE id = nullptr;
    if (!item || FAILED(SHGetIDListFromObject(item, &id)) || !id) return {};
    const auto identity = bytesToField(reinterpret_cast<const BYTE*>(id), ILGetSize(id));
    CoTaskMemFree(id);
    return identity;
}

inline std::wstring shellName(IShellItem* item, SIGDN type) {
    LPWSTR path = nullptr;
    if (!item || FAILED(item->GetDisplayName(type, &path)) || !path) return {};
    const std::wstring result(path);
    CoTaskMemFree(path);
    return result;
}

inline HRESULT recycleContents(ComPtr<IEnumShellItems>& contents) {
    ComPtr<IShellItem> recycle;
    const HRESULT found = SHGetKnownFolderItem(FOLDERID_RecycleBinFolder, KF_FLAG_DEFAULT, nullptr,
        IID_PPV_ARGS(&recycle));
    return FAILED(found) ? found : recycle->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&contents));
}

inline ComPtr<IShellItem> savedShellItem(const std::wstring& saved) {
    ComPtr<IShellItem> item;
    const auto bytes = fieldToBytes(saved);
    // Validate the component lengths before passing a persisted ITEMIDLIST to the Shell.
    for (size_t offset = 0; offset + sizeof(USHORT) <= bytes.size();) {
        USHORT length = 0;
        std::memcpy(&length, bytes.data() + offset, sizeof(length));
        if (!length) {
            if (offset && offset + sizeof(length) == bytes.size())
                SHCreateItemFromIDList(reinterpret_cast<PCIDLIST_ABSOLUTE>(bytes.data()), IID_PPV_ARGS(&item));
            break;
        }
        if (length < sizeof(length) || length > bytes.size() - offset) break;
        offset += length;
    }
    return item;
}

inline std::wstring recycleBackingPath(IShellItem* item) {
    constexpr wchar_t bin[] = L"\\$Recycle.Bin\\";
    for (const auto type : {SIGDN_FILESYSPATH, SIGDN_DESKTOPABSOLUTEPARSING}) {
        auto path = shellName(item, type);
        const auto folder = path.find(L'\\', 3);
        const auto leaf = path.rfind(L'\\');
        if (path.size() > 3 && path[1] == L':' && path[2] == L'\\' && folder != std::wstring::npos &&
            equal(path.substr(2, ARRAYSIZE(bin) - 1), bin) && leaf > folder &&
            path.compare(leaf + 1, 2, L"$R") == 0) return path;
    }
    return {};
}

class FileProgress final : public IFileOperationProgressSink {
    ULONG refs = 1;
    std::wstring path;
    std::wstring expected;
    const std::wstring* recordPath;
    std::vector<std::wstring>* record;
public:
    HRESULT result = E_FAIL;
    std::wstring destination;
    bool saved = false;

    FileProgress(std::wstring original, std::wstring identityValue, const std::wstring* file,
                 std::vector<std::wstring>* fields)
        : path(std::move(original)), expected(std::move(identityValue)), recordPath(file), record(fields) {}

    STDMETHODIMP QueryInterface(REFIID iid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (iid != IID_IUnknown && iid != __uuidof(IFileOperationProgressSink)) return E_NOINTERFACE;
        *object = static_cast<IFileOperationProgressSink*>(this);
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs; }
    STDMETHODIMP_(ULONG) Release() override {
        const auto count = --refs;
        if (!count) delete this;
        return count;
    }
    STDMETHODIMP StartOperations() override { return S_OK; }
    STDMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
    STDMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return E_ABORT; }
    STDMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    STDMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override {
        if (record || !localPath(path, true) || GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES ||
            !absent(GetLastError())) return E_ABORT;
        return S_OK;
    }
    STDMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT status, IShellItem* item) override {
        result = status;
        if (SUCCEEDED(status)) destination = shellName(item, SIGDN_FILESYSPATH);
        return S_OK;
    }
    STDMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return E_ABORT; }
    STDMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    STDMETHODIMP PreDeleteItem(DWORD flags, IShellItem*) override {
        return (flags & TSF_DELETE_RECYCLE_IF_POSSIBLE) && !expected.empty() && identity(path) == expected ? S_OK : E_ABORT;
    }
    STDMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT status, IShellItem* item) override {
        result = status;
        if (FAILED(status) || !record) return S_OK;
        (*record)[6] = recycleIdentity(item);
        saved = !(*record)[6].empty() && store(*recordPath, *record);
        return saved ? S_OK : E_FAIL;
    }
    STDMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return E_ABORT; }
    STDMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    STDMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
    STDMETHODIMP ResetTimer() override { return S_OK; }
    STDMETHODIMP PauseTimer() override { return S_OK; }
    STDMETHODIMP ResumeTimer() override { return S_OK; }
};

constexpr DWORD ShellFlags = FOF_NO_UI | FOFX_EARLYFAILURE;

inline bool removeFile(const Target& target, const std::wstring& file,
                       std::vector<std::wstring>& record, std::wstring& why) {
    if (target.expected.empty() || identity(target.path) != target.expected) {
        why = L"The file or folder changed after review or is on an unsupported drive.";
        return false;
    }
    const ComApartment com;
    ComPtr<IShellItem> item;
    ComPtr<IFileOperation> operation;
    if (!com.ready() || FAILED(SHCreateItemFromParsingName(target.path.c_str(), nullptr, IID_PPV_ARGS(&item))) ||
        FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&operation))) ||
        FAILED(operation->SetOperationFlags(ShellFlags | FOF_ALLOWUNDO | FOFX_RECYCLEONDELETE))) return false;
    if (!store(file, record)) {
        why = L"The pending undo record could not be saved.";
        return false;
    }
    ComPtr<FileProgress> progress;
    progress.Attach(new FileProgress(target.path, target.expected, &file, &record));
    if (FAILED(operation->DeleteItem(item.Get(), progress.Get()))) return false;
    const HRESULT performed = operation->PerformOperations();
    BOOL aborted = TRUE;
    operation->GetAnyOperationsAborted(&aborted);
    if (progress->saved) return true;
    if (SUCCEEDED(progress->result)) {
        why = L"Windows did not provide a saved Recycle Bin identity. Check the Recycle Bin for this exact original path.";
        return false;
    }
    if (FAILED(performed) || aborted) why = L"Windows could not recycle the item. No permanent removal was requested.";
    return false;
}

inline bool restoreFile(const Target& target, const std::wstring& saved, std::wstring& why) {
    if (saved.empty()) {
        why = L"The removal was interrupted before the Recycle Bin identity was saved. Check the Recycle Bin manually.";
        return false;
    }
    if (!localPath(target.path, true) || GetFileAttributesW(target.path.c_str()) != INVALID_FILE_ATTRIBUTES ||
        !absent(GetLastError())) {
        why = L"The original destination already exists or is unavailable.";
        return false;
    }
    const auto split = target.path.rfind(L'\\');
    const auto parent = target.path.substr(0, split == 2 ? 3 : split);
    const auto name = target.path.substr(split + 1);
    const ComApartment com;
    ComPtr<IShellItem> destination, item;
    ComPtr<IEnumShellItems> contents;
    if (!com.ready() || recycleContents(contents) != S_OK || !contents ||
        FAILED(SHCreateItemFromParsingName(parent.c_str(), nullptr, IID_PPV_ARGS(&destination)))) return false;
    const auto recorded = savedShellItem(saved);
    const auto backing = recycleBackingPath(recorded.Get());
    ComPtr<IShellItem> candidate;
    HRESULT enumerated = S_OK;
    while ((enumerated = contents->Next(1, candidate.ReleaseAndGetAddressOf(), nullptr)) == S_OK && candidate) {
        int order = 0;
        const auto candidateBacking = recycleBackingPath(candidate.Get());
        const bool sameItem = !backing.empty() && !candidateBacking.empty() ? equal(backing, candidateBacking) :
            recorded && candidate->Compare(recorded.Get(), SICHINT_CANONICAL, &order) == S_OK && order == 0;
        if (!sameItem && recycleIdentity(candidate.Get()) != saved) continue;
        if (item) {
            why = L"More than one Recycle Bin item matched the history record.";
            return false;
        }
        item = candidate;
    }
    if (FAILED(enumerated)) {
        why = L"The Recycle Bin contents could not be read.";
        return false;
    }
    if (!item) {
        why = L"The exact item is no longer available in the Recycle Bin.";
        return false;
    }
    ComPtr<IFileOperation> operation;
    ComPtr<FileProgress> progress;
    progress.Attach(new FileProgress(target.path, {}, nullptr, nullptr));
    if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&operation))) ||
        FAILED(operation->SetOperationFlags(ShellFlags | FOF_RENAMEONCOLLISION | FOFX_PRESERVEFILEEXTENSIONS)) ||
        FAILED(operation->MoveItem(item.Get(), destination.Get(), name.c_str(), progress.Get()))) return false;
    const HRESULT performed = operation->PerformOperations();
    BOOL aborted = TRUE;
    operation->GetAnyOperationsAborted(&aborted);
    if (FAILED(performed) || aborted || FAILED(progress->result)) return false;
    if (!progress->destination.empty() && !equal(progress->destination, target.path))
        why = L"A new item appeared at the original path. The recovered item was saved to " + progress->destination + L".";
    return true;
}

struct ServiceHandle {
    SC_HANDLE value;
    explicit ServiceHandle(SC_HANDLE handle) : value(handle) {}
    ~ServiceHandle() { if (value) CloseServiceHandle(value); }
    ServiceHandle(const ServiceHandle&) = delete;
    ServiceHandle& operator=(const ServiceHandle&) = delete;
};

inline bool removeService(const Target& target, const std::wstring& file,
                          std::vector<std::wstring>& record, std::wstring& why) {
    if (!plainName(target.path) || target.expected.empty()) return false;
    const ServiceHandle manager(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!manager.value) return false;
    const ServiceHandle service(OpenServiceW(manager.value, target.path.c_str(), SERVICE_QUERY_CONFIG | DELETE));
    if (!service.value) return false;
    DWORD size = 0;
    QueryServiceConfigW(service.value, nullptr, 0, &size);
    if (size < sizeof(QUERY_SERVICE_CONFIGW) || size > 8192) return false;
    std::vector<BYTE> config(size);
    const auto* queried = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(config.data());
    if (!QueryServiceConfigW(service.value, reinterpret_cast<QUERY_SERVICE_CONFIGW*>(config.data()), size, &size) ||
        !queried->lpBinaryPathName) {
        why = L"The service command changed after review.";
        return false;
    }
    const std::wstring originalConfig = queried->lpBinaryPathName;
    const Target backup{Kind::RegistryKey, L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\" + target.path, {}, 0, {}};
    HKEY hive = nullptr;
    std::wstring path;
    if (!openTarget(backup, hive, path)) return false;
    const Handle transaction(CreateTransaction(nullptr, nullptr, 0, 0, 0, 0, nullptr));
    Key key;
    std::vector<SavedKey> saved;
    size_t budget = MaxRecordBytes / 4;
    DWORD controlSet = 0, controlSetSize = sizeof(controlSet);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\Select", L"Current", RRF_RT_REG_DWORD, nullptr,
        &controlSet, &controlSetSize) != ERROR_SUCCESS || !controlSet || controlSet > 999) return false;
    wchar_t controlSetName[20]{};
    swprintf_s(controlSetName, L"ControlSet%03lu", controlSet);
    path = std::wstring(L"SYSTEM\\") + controlSetName + L"\\Services\\" + target.path;
    if (transaction.value == INVALID_HANDLE_VALUE ||
        !openRegistryPath(hive, path, KEY_READ, 0, transaction.value, key) ||
        !snapshot(key.value, {}, 0, transaction.value, saved, budget)) return false;
    SavedValue binaryPath;
    if (!readValue(key.value, L"ImagePath", binaryPath) || !valueCommandMatches(binaryPath, target.expected) ||
        !exportRegistry(file + L".reg", backup, saved)) return false;
    record[6] = L"Repair or reinstall the original product to recreate its service or driver. The exported settings are in " +
        file + L".reg. Service credentials and security descriptors may need to be reconfigured.";
    if (!store(file, record) ||
        !QueryServiceConfigW(service.value, reinterpret_cast<QUERY_SERVICE_CONFIGW*>(config.data()),
            static_cast<DWORD>(config.size()), &size) ||
        !queried->lpBinaryPathName || originalConfig != queried->lpBinaryPathName) return false;
    if (!DeleteService(service.value)) return false;
    why = L"Service marked for removal. Windows may complete it after the service stops.";
    return true;
}

inline bool openTaskFolder(const Target& target, ComPtr<ITaskFolder>& folder, std::wstring& taskName) {
    if (target.path.empty() || target.path.front() != L'\\' ||
        target.path.find(L'\0') != std::wstring::npos || target.path.find(L"\\\\") != std::wstring::npos) return false;
    const auto split = target.path.rfind(L'\\');
    taskName = target.path.substr(split + 1);
    if (!plainName(taskName)) return false;
    const AutomationString folderName(split ? target.path.substr(0, split) : L"\\");
    ComPtr<ITaskService> scheduler;
    VARIANT empty{};
    return folderName.value &&
        SUCCEEDED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&scheduler))) &&
        SUCCEEDED(scheduler->Connect(empty, empty, empty, empty)) &&
        SUCCEEDED(scheduler->GetFolder(folderName.value, &folder));
}

inline bool supportedLogon(TASK_LOGON_TYPE logon, const std::wstring& account) {
    if (account.empty()) return false;
    if (logon == TASK_LOGON_INTERACTIVE_TOKEN || logon == TASK_LOGON_GROUP) return true;
    if (logon != TASK_LOGON_SERVICE_ACCOUNT) return false;
    const wchar_t* const builtIn[] = { L"SYSTEM", L"LOCAL SERVICE", L"NETWORK SERVICE", L"LOCALSERVICE",
        L"NETWORKSERVICE", L"NT AUTHORITY\\SYSTEM", L"NT AUTHORITY\\LOCAL SERVICE",
        L"NT AUTHORITY\\NETWORK SERVICE", L"NT AUTHORITY\\LOCALSERVICE", L"NT AUTHORITY\\NETWORKSERVICE",
        L"S-1-5-18", L"S-1-5-19", L"S-1-5-20" };
    return std::any_of(std::begin(builtIn), std::end(builtIn), [&](const wchar_t* candidate) {
        return equal(account, candidate);
    });
}

inline bool removeTask(const Target& target, const std::wstring& file,
                       std::vector<std::wstring>& record, std::wstring& why) {
    const ComApartment com;
    ComPtr<ITaskFolder> folder;
    std::wstring taskName;
    if (target.expected.empty() || !com.ready() || !openTaskFolder(target, folder, taskName)) return false;
    const AutomationString name(taskName);
    ComPtr<IRegisteredTask> task;
    AutomationString xml;
    if (!name.value || FAILED(folder->GetTask(name.value, &task)) ||
        FAILED(task->get_Xml(&xml.value)) || xml.text() != target.expected) {
        why = L"The scheduled task was unavailable or changed after review.";
        return false;
    }
    ComPtr<ITaskDefinition> definition;
    ComPtr<IPrincipal> principal;
    TASK_LOGON_TYPE logon = TASK_LOGON_NONE;
    AutomationString account, descriptor;
    if (FAILED(task->get_Definition(&definition)) || FAILED(definition->get_Principal(&principal)) ||
        FAILED(principal->get_LogonType(&logon)) ||
        FAILED(logon == TASK_LOGON_GROUP ? principal->get_GroupId(&account.value) : principal->get_UserId(&account.value)) ||
        !supportedLogon(logon, account.text())) {
        why = L"The task's run-as credentials cannot be recovered automatically.";
        return false;
    }
    if (FAILED(task->GetSecurityDescriptor(DACL_SECURITY_INFORMATION, &descriptor.value)) ||
        descriptor.text().empty()) return false;
    const auto text = L"\ufeff" + xml.text();
    if (text.size() > MaxRecordBytes / sizeof(wchar_t) ||
        !writeFile(file + L".xml", text.data(), static_cast<DWORD>(text.size() * sizeof(wchar_t)))) return false;
    record[6] = L"Import " + file + L".xml from the original folder in Task Scheduler, then verify the original run-as account.";
    record.insert(record.end(), {xml.text(), std::to_wstring(logon), account.text(), descriptor.text()});
    AutomationString current;
    return store(file, record) && SUCCEEDED(folder->GetTask(name.value, task.ReleaseAndGetAddressOf())) &&
        SUCCEEDED(task->get_Xml(&current.value)) && current.text() == target.expected &&
        SUCCEEDED(folder->DeleteTask(name.value, 0));
}

inline bool restoreTask(const Target& target, const std::vector<std::wstring>& record, std::wstring& why) {
    why = record[6];
    DWORD type = 0;
    if (record.size() != 12 || !number(record[9], type) || !supportedLogon(static_cast<TASK_LOGON_TYPE>(type), record[10]))
        return false;
    const ComApartment com;
    ComPtr<ITaskFolder> folder;
    std::wstring taskName;
    if (!com.ready() || !openTaskFolder(target, folder, taskName)) return false;
    const AutomationString name(taskName), xml(record[8]), account(record[10]), security(record[11]);
    if (!name.value || !xml.value || !account.value || !security.value) return false;
    VARIANT user{}, password{}, sddl{};
    user.vt = VT_BSTR;
    user.bstrVal = account.value;
    sddl.vt = VT_BSTR;
    sddl.bstrVal = security.value;
    ComPtr<IRegisteredTask> task;
    if (FAILED(folder->RegisterTask(name.value, xml.value, TASK_CREATE | TASK_IGNORE_REGISTRATION_TRIGGERS |
        TASK_DONT_ADD_PRINCIPAL_ACE, user, password, static_cast<TASK_LOGON_TYPE>(type), sddl, &task))) return false;
    why.clear();
    return true;
}

inline std::wstring display(const Target& target) {
    return target.kind == Kind::RegistryValue ? target.path + L" [" + target.value + L"]" : target.path;
}

inline void addResult(Outcome& outcome, bool success, const std::wstring& title, const std::wstring& why) {
    if (success) ++outcome.succeeded;
    else ++outcome.failed;
    outcome.lines.push_back(title + (why.empty() ? L"" : L" " + why));
}

inline bool lockJournal(const std::wstring& base, std::vector<Handle>& pinned, wayprivacy::JournalLock& lock,
                        Outcome& outcome, unsigned count) {
    std::wstring explanation;
    if (pinJournal(base, pinned) && lock.acquire(base + L"\\journal", explanation))
        return true;
    outcome.failed = count;
    outcome.lines.push_back(L"The WayRemove history could not be locked. Close other WayRemove cleanup windows and retry.");
    return false;
}

inline bool readTarget(const std::vector<std::wstring>& record, const std::wstring& stamp, Target& target) {
    DWORD kind = 0, view = 0;
    if (record.size() < 8 || record[0] != Version || record[7] != stamp || !number(record[2], kind) ||
        kind > static_cast<DWORD>(Kind::Task) || !number(record[5], view)) return false;
    target = {static_cast<Kind>(kind), record[3], record[4], view, {}};
    return true;
}

}

inline std::wstring fileIdentity(const std::wstring& path) {
    return detail::identity(path);
}

inline std::wstring registryIdentity(const std::wstring& path, REGSAM view) {
    using namespace detail;
    const Target target{Kind::RegistryKey, path, {}, view, {}};
    HKEY hive = nullptr;
    std::wstring subkey;
    Key key;
    if (!openTarget(target, hive, subkey) || !openRegistryPath(hive, subkey, KEY_READ, view, nullptr, key)) return {};
    return registryTime(key.value);
}

inline Outcome apply(const std::vector<Target>& targets) {
    using namespace detail;
    Outcome outcome;
    if (targets.empty()) return outcome;
    std::vector<Handle> pinned;
    wayprivacy::JournalLock lock;
    const auto base = root();
    if (!lockJournal(base, pinned, lock, outcome, static_cast<unsigned>(targets.size()))) return outcome;
    outcome.location = newSession(base);
    if (outcome.location.empty() || !pinDirectory(outcome.location, pinned)) {
        outcome.failed = static_cast<unsigned>(targets.size());
        outcome.lines.push_back(L"The history folder could not be created.");
        return outcome;
    }
    const auto stamp = std::filesystem::path(outcome.location).filename().wstring();
    for (size_t i = 0; i < targets.size(); ++i) {
        const auto& target = targets[i];
        const auto file = outcome.location + L"\\" + std::to_wstring(i + 1) + L".undo";
        std::vector<std::wstring> record{Version, L"pending", std::to_wstring(static_cast<unsigned>(target.kind)),
            target.path, target.value, std::to_wstring(target.view), L"", stamp};
        std::wstring why;
        bool removed = false;
        switch (target.kind) {
        case Kind::File: removed = removeFile(target, file, record, why); break;
        case Kind::RegistryKey:
        case Kind::RegistryValue: removed = removeRegistry(target, file, record, why); break;
        case Kind::Service: removed = removeService(target, file, record, why); break;
        case Kind::Task: removed = removeTask(target, file, record, why); break;
        }
        if (removed) {
            record[1] = L"removed";
            if (!store(file, record)) why += L" The pending history record still contains the recovery data.";
        }
        addResult(outcome, removed, (removed ? L"Removed " : L"Could not remove ") + display(target) + L".", why);
    }
    return outcome;
}

inline std::vector<std::wstring> history() {
    const auto base = root();
    std::vector<std::wstring> names;
    if (base.empty() || !detail::localPath(base) || !detail::existingDirectory(base)) return names;
    std::error_code error;
    for (std::filesystem::directory_iterator dir(base, error), end; !error && dir != end; dir.increment(error)) {
        const auto name = dir->path().filename().wstring();
        if (!detail::isStamp(name) || !detail::existingDirectory(dir->path().wstring())) continue;
        std::error_code innerError;
        for (std::filesystem::directory_iterator entry(dir->path(), innerError); !innerError && entry != end;
             entry.increment(innerError)) {
            if (entry->path().extension() != L".undo") continue;
            names.push_back(name);
            break;
        }
    }
    std::sort(names.rbegin(), names.rend());
    return names;
}

inline Outcome restore(const std::wstring& stamp) {
    using namespace detail;
    Outcome outcome;
    if (!isStamp(stamp)) {
        addResult(outcome, false, L"The history identifier is invalid.", {});
        return outcome;
    }
    std::vector<Handle> pinned;
    wayprivacy::JournalLock lock;
    const auto base = root();
    if (!lockJournal(base, pinned, lock, outcome, 1)) return outcome;
    outcome.location = base + L"\\" + stamp;
    if (!pinDirectory(outcome.location, pinned)) {
        addResult(outcome, false, L"The history folder is unavailable.", {});
        return outcome;
    }
    std::vector<std::pair<DWORD, std::wstring>> files;
    std::error_code error;
    for (std::filesystem::directory_iterator entry(outcome.location, error), end; !error && entry != end;
         entry.increment(error)) {
        DWORD index = 0;
        if (entry->path().extension() == L".undo" && number(entry->path().stem().wstring(), index))
            files.emplace_back(index, entry->path().wstring());
    }
    if (error || files.empty()) {
        addResult(outcome, false, L"The history records are unavailable.", {});
        return outcome;
    }
    std::sort(files.rbegin(), files.rend());
    for (const auto& entry : files) {
        std::vector<std::wstring> record;
        Target target{};
        if (!load(entry.second, record) || !readTarget(record, stamp, target)) {
            addResult(outcome, false, L"A history record could not be validated.", {});
            continue;
        }
        if (record[1] == L"restored") {
            outcome.lines.push_back(L"Already restored " + display(target) + L".");
            continue;
        }
        if (record[1] != L"removed" && record[1] != L"pending") {
            addResult(outcome, false, L"A history record has an invalid state.", {});
            continue;
        }
        std::wstring why;
        bool restored = false;
        switch (target.kind) {
        case Kind::File: restored = restoreFile(target, record[6], why); break;
        case Kind::RegistryKey:
        case Kind::RegistryValue: restored = restoreRegistry(target, record, why); break;
        case Kind::Service: why = record[6]; break;
        case Kind::Task: restored = restoreTask(target, record, why); break;
        }
        if (restored) {
            record[1] = L"restored";
            if (!store(entry.second, record)) why += L" The restored item could not be marked in history.";
        }
        addResult(outcome, restored, (restored ? L"Restored " : L"Could not restore automatically ") + display(target) +
            L".", why);
    }
    return outcome;
}

}
