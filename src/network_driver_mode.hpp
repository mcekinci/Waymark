#pragma once
#include <string>
namespace network_mode {
inline const wchar_t* tool(bool pe){return pe?L"drvload.exe":L"pnputil.exe";}
// The caller supplies a quoted, validated INF path from the matched package.
inline std::wstring arguments(bool pe,const std::wstring& quotedInf){return pe?quotedInf:L"/add-driver "+quotedInf+L" /install";}
}
