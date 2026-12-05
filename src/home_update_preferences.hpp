#pragma once
#include "app_preferences.hpp"
#include "home_updates.hpp"
#include <shlobj.h>
#include <algorithm>
#pragma comment(lib,"shell32.lib")

namespace home_updates {
// The completed result and the in-flight reservation have separate INI keys.
struct Preferences {
 bool automatic=true;
 std::int64_t checkedMs=0;
 State result=State::Error;
 std::string version, url, notes;
 bool legacyResult=false;
};
struct PreferenceLock {
 HANDLE handle=nullptr;
 const DWORD error=app_preferences::backend::lock(handle);
 ~PreferenceLock(){if(handle)app_preferences::backend::unlock(handle);}
};
inline std::wstring preferencesPath() {
 wchar_t path[MAX_PATH]{};
 if(FAILED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,SHGFP_TYPE_CURRENT,path)))return {};
 const auto folder=std::wstring(path)+L"\\Waymark";
 if(!CreateDirectoryW(folder.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return {};
 return folder+L"\\settings.ini";
}
inline bool readPreferences(const std::wstring& path,Preferences& preferences) {
 if(path.empty())return false;
 wchar_t text[8192]{};
 const DWORD count=GetPrivateProfileStringW(L"HomeUpdates",L"State",L"1 0 0",text,_countof(text),path.c_str());
 if(count<5||count>=_countof(text)-1)return false;
 std::string bytes;
 for(DWORD i=0;i<count;++i){
  if(text[i]>127)return false;
  bytes+=static_cast<char>(text[i]);
 }
 const auto end=bytes.find(' ',2);
 if(bytes[1]!=' '||(bytes[0]!='0'&&bytes[0]!='1')||end==bytes.npos||end+1>=bytes.size()||
    bytes[end+1]<'0'||bytes[end+1]>'4')return false;
 std::int64_t time=0;
 const auto number=std::from_chars(bytes.data()+2,bytes.data()+end,time);
 if(number.ec!=std::errc{}||number.ptr!=bytes.data()+end||time<0)return false;
 preferences={bytes[0]=='1',time,static_cast<State>(bytes[end+1]-'0')};
 // Older builds stored both HTTP 404 and an equal version as Current.
 if(end+2==bytes.size()){
  preferences.legacyResult=preferences.result==State::Current||preferences.result==State::Newer;
  return true;
 }
 if(preferences.result==State::Current&&bytes.substr(end+2)==" !")return true;
 if(preferences.result!=State::Newer||bytes[end+2]!=' ')return false;
 const auto versionEnd=bytes.find(' ',end+3);
 if(versionEnd==bytes.npos)return false;
 const auto urlEnd=bytes.find(' ',versionEnd+1);
 preferences.version=bytes.substr(end+3,versionEnd-end-3);
 preferences.url=bytes.substr(versionEnd+1,urlEnd==bytes.npos?bytes.npos:urlEnd-versionEnd-1);
 if(!versionParts(preferences.version)||!safeUrl(preferences.url))return false;
 if(urlEnd==bytes.npos)return true;
 const auto hex=std::string_view(bytes).substr(urlEnd+1);
 if(hex.size()%2)return false;
 for(size_t i=0;i<hex.size();i+=2){
  unsigned value=0;
  const auto pair=std::from_chars(hex.data()+i,hex.data()+i+2,value,16);
  if(pair.ec!=std::errc{}||pair.ptr!=hex.data()+i+2)return false;
  preferences.notes+=static_cast<char>(value);
 }
 return true;
}
inline bool savePreferences(const std::wstring& path,const Preferences& preferences) {
 if(path.empty())return false;
 auto value=std::to_wstring(preferences.automatic)+L" "+std::to_wstring(preferences.checkedMs)+
            L" "+std::to_wstring(static_cast<int>(preferences.result));
 if(preferences.result==State::Current&&!preferences.legacyResult)value+=L" !";
 if(preferences.result==State::Newer&&!preferences.version.empty()){
  value+=L" "+std::wstring(preferences.version.begin(),preferences.version.end());
  value+=L" "+std::wstring(preferences.url.begin(),preferences.url.end());
  if(!preferences.notes.empty()){
   value+=L" ";
   constexpr wchar_t digits[]=L"0123456789abcdef";
   size_t length=(std::min)(size_t(3072),preferences.notes.size());
   while(length<preferences.notes.size()&&(static_cast<unsigned char>(preferences.notes[length])&0xc0)==0x80)--length;
   for(const unsigned char byte:std::string_view(preferences.notes).substr(0,length)){
    value+=digits[byte>>4];value+=digits[byte&15];
   }
  }
 }
 return WritePrivateProfileStringW(L"HomeUpdates",L"State",value.c_str(),path.c_str())!=FALSE;
}
inline std::string dismissedVersion(const std::wstring& path) {
 wchar_t text[64]{};
 GetPrivateProfileStringW(L"HomeUpdates",L"Later",L"",text,_countof(text),path.c_str());
 const std::wstring_view value(text);
 if(value.find_first_not_of(L"0123456789.")!=value.npos)return {};
 std::string version;
 for(const auto digit:value)version+=static_cast<char>(digit);
 return version;
}
inline void dismissVersion(const std::wstring& path,const std::string& version) {
 if(!path.empty())WritePrivateProfileStringW(L"HomeUpdates",L"Later",
     std::wstring(version.begin(),version.end()).c_str(),path.c_str());
}
inline bool setAutomatic(bool enabled) {
 PreferenceLock lock;
 if(lock.error)return false;
 const auto path=preferencesPath();
 Preferences preferences;
 if(!readPreferences(path,preferences))return false;
 preferences.automatic=enabled;
 return savePreferences(path,preferences);
}
}
