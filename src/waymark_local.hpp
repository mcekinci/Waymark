#pragma once
#include <windows.h>
#include <string>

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
}
