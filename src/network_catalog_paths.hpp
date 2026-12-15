#pragma once
#include <cstdint>
#include "portable_settings.hpp"
#include "waymark_local.hpp"
#include <windows.h>
#include <shlobj.h>
#include <sddl.h>
#include <aclapi.h>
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
// The system Windows directory is authoritative even when an inherited SystemDrive was changed.
inline fs::path sharedRoot(){
 wchar_t windows[MAX_PATH]{};
 const auto n=GetSystemWindowsDirectoryW(windows,MAX_PATH);
 if(!n||n>=MAX_PATH||pe())return {};
 return fs::path(windows).root_path()/L"Waymark"/L"WayNet"/L"Drivers"/L"Network";
}
inline bool plainFolders(const fs::path& path,bool allowMissing=false){
 if(!path.is_absolute()||path.lexically_normal()!=path)return false;
 auto current=path.root_path();
 for(const auto& component:path.relative_path()){
  if(component==L".."||component==L".")return false;
  current/=component;
  const auto attr=GetFileAttributesW(current.c_str());
  if(attr==INVALID_FILE_ATTRIBUTES){
   const DWORD error=GetLastError();
   return allowMissing&&(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND);
  }
  if(!(attr&FILE_ATTRIBUTE_DIRECTORY)||(attr&FILE_ATTRIBUTE_REPARSE_POINT))return false;
 }
 return true;
}
inline bool trustedDirectory(const fs::path& path);
inline fs::path sharedSource(){
 const auto root=sharedRoot();
 if(!plainFolders(root))return {};
 auto current=root.root_path();
 for(const auto& part:root.relative_path()){
  current/=part;
  if(!trustedDirectory(current))return {};
 }
 for(auto arch:{L"X64",L"X86"}){
  const auto dir=root/arch;
  if(!plainFolders(dir,true)||(directoryExists(dir)&&!trustedDirectory(dir)))return {};
 }
 return root;
}
inline bool trustedDirectory(const fs::path& path){
 PSID owner=nullptr;PSECURITY_DESCRIPTOR descriptor=nullptr;PACL acl=nullptr;
 if(GetNamedSecurityInfoW(path.c_str(),SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,
                          &owner,nullptr,&acl,nullptr,&descriptor)!=ERROR_SUCCESS)return false;
 const auto trusted=[](PSID sid){return sid&&(IsWellKnownSid(sid,WinBuiltinAdministratorsSid)||IsWellKnownSid(sid,WinLocalSystemSid));};
 bool ok=trusted(owner)&&acl;
 for(DWORD i=0;ok&&i<acl->AceCount;++i){
  void* ace=nullptr;
  if(!GetAce(acl,i,&ace)){ok=false;break;}
  auto* entry=static_cast<ACCESS_ALLOWED_ACE*>(ace);
  if(entry->Header.AceType==ACCESS_DENIED_ACE_TYPE)continue;
  if(entry->Header.AceType!=ACCESS_ALLOWED_ACE_TYPE||
     ((entry->Mask&~(FILE_GENERIC_READ|FILE_GENERIC_EXECUTE))&&!trusted(&entry->SidStart)))ok=false;
 }
 LocalFree(descriptor);return ok;
}
inline bool prepareShared(const fs::path& path,bool create){
 if(path.empty()||path!=sharedRoot()||!IsUserAnAdmin()||!plainFolders(path,create))return false;
 PSECURITY_DESCRIPTOR descriptor=nullptr;
 if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(
   L"O:BAD:P(A;OICI;FA;;;BA)(A;OICI;FA;;;SY)(A;OICI;FRFX;;;BU)",SDDL_REVISION_1,&descriptor,nullptr))return false;
 SECURITY_ATTRIBUTES sa{sizeof(sa),descriptor,FALSE};
 bool ok=true;
 auto current=path.root_path();
 for(const auto& part:path.relative_path()){
  current/=part;
  if(create&&!CreateDirectoryW(current.c_str(),&sa)&&GetLastError()!=ERROR_ALREADY_EXISTS){ok=false;break;}
  if(!plainFolders(current)||!trustedDirectory(current)){ok=false;break;}
 }
 LocalFree(descriptor);
 return ok&&sharedSource()==path;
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
 return waymark_local::settingsFile();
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

