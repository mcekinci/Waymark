#pragma once
#include <cstdint>
#include "portable_settings.hpp"
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <string>
#include <system_error>
#pragma comment(lib,"shell32.lib")

namespace network_catalog {
namespace fs=std::filesystem;

inline fs::path environment(const wchar_t* name) {
 wchar_t value[32768]{};
 DWORD length=GetEnvironmentVariableW(name,value,_countof(value));
 return length&&length<_countof(value)?fs::path(value):fs::path{};
}
inline fs::path portableData(const fs::path& owner) {
 return owner.is_absolute()?owner.parent_path()/L"Waymark-Data":fs::path{};
}
inline fs::path portableData(){return portableData(environment(L"WAYMARK_OWNER_EXE"));}
inline fs::path localData() {
 auto local=environment(L"LOCALAPPDATA");
 return local.is_absolute()?local/L"Waymark":fs::path{};
}
inline fs::path packRoot(const fs::path& data) {
 return data.empty()?fs::path{}:data/L"Drivers"/L"Network";
}
inline bool directoryExists(const fs::path& path) {
 std::error_code error;
 return !path.empty()&&fs::is_directory(path,error);
}
inline const wchar_t* runningArchitecture() {
 SYSTEM_INFO system{};
 GetNativeSystemInfo(&system);
 switch(system.wProcessorArchitecture){
 case PROCESSOR_ARCHITECTURE_AMD64:return L"X64";
 case PROCESSOR_ARCHITECTURE_INTEL:return L"X86";
 case PROCESSOR_ARCHITECTURE_ARM64:return L"ARM64";
 default:return L"Unsupported";
 }
}
inline bool hasPack(const fs::path& root, const std::wstring& architecture=runningArchitecture()) {
 if(!directoryExists(root))return false;
 std::error_code error;
 for(fs::directory_iterator it(root/architecture,error),end;!error&&it!=end;it.increment(error)){
  if(it->path().filename().wstring().rfind(L"Catalog-",0)==0&&
     fs::is_regular_file(it->path()/L"PROVENANCE.json",error))return true;
 }
 return false;
}
inline bool pe() {
 HKEY key{};
 const bool found=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\MiniNT",0,KEY_READ,&key)==ERROR_SUCCESS;
 if(key)RegCloseKey(key);
 return found;
}
inline bool shouldPrompt(bool inPe,bool online,bool hasCatalog,bool decided) {
 return !inPe&&online&&!hasCatalog&&!decided;
}
inline bool suppressFirstStart(const std::wstring& choice,std::int64_t now){
 if(choice==L"never")return true;
 if(choice.compare(0,6,L"retry:")!=0)return false;
 wchar_t* end=nullptr;
 const auto until=_wcstoi64(choice.c_str()+6,&end,10);
 return end!=choice.c_str()+6&&!*end&&until>now&&until-now<=60*60*1000;
}
inline constexpr wchar_t section[]=L"NetworkDrivers", firstStart[]=L"FirstStart";
inline std::wstring preference(const fs::path& path) {
 return portable_settings::read(path,section,firstStart).value_or(L"");
}
inline bool savePreference(const fs::path& path,const wchar_t* value) {
 portable_settings::Lock lock;
 return !lock.error&&portable_settings::write(path,section,firstStart,value);
}
inline fs::path settings() {
 const auto local=localData();
 return local.empty()?fs::path{}:local/L"settings.ini";
}
struct FirstStartChoice {std::wstring value;bool saveFailed=false;};
inline FirstStartChoice firstStartChoice(const fs::path& target) {
 portable_settings::Lock lock;
 if(const auto current=portable_settings::read(target,section,firstStart))return {*current};
 const auto portable=portableData();
 if(portable.empty())return {};
 const auto source=portable/L"settings.ini";
 if(!portable_settings::legacyFile(source))return {};
 const auto legacy=preference(source);
 if(legacy!=L"never"&&legacy!=L"later"&&legacy!=L"download")return {};
 return {legacy,lock.error||!portable_settings::write(target,section,firstStart,legacy.c_str())};
}
inline const wchar_t* origin(const fs::path& relative) {
 if(relative.empty())return L"";
 const auto folder=relative.begin()->wstring();
 return folder.rfind(L"Catalog-",0)==0?L"Catalog":folder.rfind(L"Imported-",0)==0?L"Imported":L"Bundled";
}
}

