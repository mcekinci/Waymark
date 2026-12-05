#pragma once
#include "app_preferences.hpp"
#include <filesystem>
#include <optional>

namespace portable_settings {
namespace fs=std::filesystem;
struct Lock {
 HANDLE handle=nullptr;
 const DWORD error=app_preferences::backend::lock(handle);
 ~Lock(){if(handle)app_preferences::backend::unlock(handle);}
};
inline std::optional<std::wstring> read(const fs::path& path,const wchar_t* section,const wchar_t* key) {
 if(path.empty())return {};
 constexpr wchar_t absent[]=L"{Waymark setting missing}";
 std::wstring value(32768,L'\0');
 value.resize(GetPrivateProfileStringW(section,key,absent,value.data(),
                                       static_cast<DWORD>(value.size()),path.c_str()));
 if(value==absent){
  wchar_t probe[2]{};
  if(!GetPrivateProfileStringW(section,key,L"",probe,_countof(probe),path.c_str()))return {};
 }
 return value;
}
inline bool write(const fs::path& path,const wchar_t* section,const wchar_t* key,const wchar_t* value) {
 if(path.empty())return false;
 std::error_code error;
 fs::create_directories(path.parent_path(),error);
 return !error&&WritePrivateProfileStringW(section,key,value,path.c_str())!=FALSE;
}
inline bool legacyFile(const fs::path& file) {
 if(file.empty())return false;
 const auto folder=GetFileAttributesW(file.parent_path().c_str());
 const auto entry=GetFileAttributesW(file.c_str());
 return folder!=INVALID_FILE_ATTRIBUTES&&(folder&FILE_ATTRIBUTE_DIRECTORY)&&
        !(folder&FILE_ATTRIBUTE_REPARSE_POINT)&&entry!=INVALID_FILE_ATTRIBUTES&&
        !(entry&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
}
}
