#pragma once
#include <windows.h>
#include <string>
#pragma comment(lib, "advapi32.lib")

namespace waymark_local {
inline std::wstring folder() {
 wchar_t local[32768]{};
 const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", local, _countof(local));
 if (count < 3 || count >= _countof(local) || local[1] != L':' || local[2] != L'\\') return {};
 std::wstring root(local, count);
 if (root.back() != L'\\') root += L'\\';
 root += L"Waymark";
 if (!CreateDirectoryW(root.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return {};
 const DWORD attrs = GetFileAttributesW(root.c_str());
 if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY) || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return {};
 return root;
}
// The one settings file every Waymark tool shares; empty when Local AppData is unusable.
inline std::wstring settingsFile() {
 const auto root = folder();
 return root.empty() ? root : root + L"\\settings.ini";
}
// Removal ("Remove from this PC", Setup's uninstall): the settings file and the old HKCU\Software\Waymark settings.
// Unlike folder(), it never creates the Waymark folder.
inline void removeSettings() {
 RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Waymark");
 wchar_t local[32768]{};
 const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", local, _countof(local));
 if (count && count < _countof(local)) DeleteFileW((std::wstring(local, count) + L"\\Waymark\\settings.ini").c_str());
}
}
