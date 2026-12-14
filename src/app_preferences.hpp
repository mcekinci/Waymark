#pragma once
// Owned native preferences only. No legacy registry reads or preference side effects.
#include <windows.h>
#include <sddl.h>
#include <cstdint>
#include <string>
#include <vector>
#include <utility>
#pragma comment(lib,"advapi32.lib")
#include "legacy_registry.hpp"
#include "waymark_local.hpp"
namespace app_preferences {
using Bytes=std::vector<unsigned char>;
enum class ProcessPriority : unsigned char { Idle, Normal, High };
enum DesktopField : std::uint32_t { ComputerName=1, Windows=2, CPU=4, Memory=8, Storage=16, Network=32, User=64, ModelSerial=128, ServicePack=256, BootMode=512, RunningProcesses=1024, IEProxyStatus=2048, Workgroup=4096 };
constexpr std::uint32_t allDesktopFields=0x1fff, v1DesktopFields=0xff, allCleanerLocations=0xfff;
struct Config {
 bool largeWorkspaceIcons=false;
 ProcessPriority processPriority=ProcessPriority::Normal;
 bool logAutosave=true, desktopOnStartup=false;
 std::uint32_t desktopFields=ComputerName|Windows|CPU|Memory;
 bool promptBeforeEndingNoncritical=true;
 // bit (id-1), matching tempclean::locations() ids 1..12; Recycle Bin (8) and Office file cache (11) are off: they can hold things people still want.
 std::uint32_t selectedCleanerLocationIDs=allCleanerLocations&~(1u<<10)&~(1u<<7);
};
struct Snapshot { Config config;bool exists=false;Bytes rawBytes; };
enum class WriteState { NotAttempted, Unchanged, Committed, Unknown };
struct SaveResult { DWORD error=0;WriteState state=WriteState::NotAttempted; };
inline bool valid(const Config& c) {
 return static_cast<unsigned>(c.processPriority)<=static_cast<unsigned>(ProcessPriority::High)
  && !(c.desktopFields&~allDesktopFields)&&!(c.selectedCleanerLocationIDs&~allCleanerLocations)
  && (!c.desktopOnStartup||c.desktopFields!=0);
}
// Fixed 16 bytes: WMPF, version=2 (v1 reads preserve the original eight bits), flags, priority, reserved=0, desktop u32 LE, cleaner u32 LE.
inline Bytes encode(const Config& c) {
 Bytes b{'W','M','P','F',2,static_cast<unsigned char>((c.largeWorkspaceIcons?1:0)|(c.logAutosave?2:0)|(c.desktopOnStartup?4:0)|(c.promptBeforeEndingNoncritical?8:0)),static_cast<unsigned char>(c.processPriority),0};
 for(auto value : {c.desktopFields,c.selectedCleanerLocationIDs})for(unsigned i=0;i<4;++i)b.push_back(static_cast<unsigned char>((value>>(8*i))&255));return b;
}
inline DWORD decode(const Bytes& b,Config& out) {
 if(b.size()!=16||b[0]!='W'||b[1]!='M'||b[2]!='P'||b[3]!='F'||(b[4]!=1&&b[4]!=2)||b[5]>15||b[6]>2||b[7])return ERROR_INVALID_DATA;
 Config c;c.largeWorkspaceIcons=(b[5]&1)!=0;c.logAutosave=(b[5]&2)!=0;c.desktopOnStartup=(b[5]&4)!=0;c.promptBeforeEndingNoncritical=(b[5]&8)!=0;c.processPriority=static_cast<ProcessPriority>(b[6]);
 c.desktopFields=0;c.selectedCleanerLocationIDs=0;for(unsigned i=0;i<4;++i){c.desktopFields|=std::uint32_t(b[8+i])<<(8*i);c.selectedCleanerLocationIDs|=std::uint32_t(b[12+i])<<(8*i);}
 if((b[4]==1&&(c.desktopFields&~v1DesktopFields))||!valid(c))return ERROR_INVALID_DATA;out=c;return 0;
}
namespace backend {
#ifdef APP_PREFERENCES_TEST
// Defined by the test translation unit; real Win32 registry and mutex code is excluded.
DWORD read(bool&,Bytes&);DWORD write(const Bytes&);DWORD flush();DWORD lock(HANDLE&);void unlock(HANDLE);
#else
// Since 0.9.8.5 the preferences live in %LOCALAPPDATA%\Waymark\settings.ini, [Preferences] Config = 32 hex digits.
// The HKCU value of 0.9.8 and earlier is moved there the first time it is read, and then deleted.
constexpr wchar_t section[]=L"Preferences", value[]=L"Config";
inline std::wstring& legacyKey(){static std::wstring k=L"Software\\Waymark\\Preferences";return k;}
inline std::wstring& settingsFile(){static std::wstring f=waymark_local::settingsFile();return f;}
inline DWORD readRegistry(bool& exists,Bytes& out) {
 HKEY h=nullptr;LSTATUS e=RegOpenKeyExW(HKEY_CURRENT_USER,legacyKey().c_str(),0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&h);
 if(e==ERROR_FILE_NOT_FOUND){exists=false;out.clear();return 0;}if(e)return static_cast<DWORD>(e);
 DWORD type=0,size=0;e=RegQueryValueExW(h,value,nullptr,&type,nullptr,&size);
 if(e==ERROR_FILE_NOT_FOUND){const LSTATUS close=RegCloseKey(h);if(close)return static_cast<DWORD>(close);exists=false;out.clear();return 0;}
 if(e){RegCloseKey(h);return static_cast<DWORD>(e);}if(type!=REG_BINARY){RegCloseKey(h);return ERROR_DATATYPE_MISMATCH;}
 if(size!=16){RegCloseKey(h);return ERROR_INVALID_DATA;}Bytes bytes(size);
 e=RegQueryValueExW(h,value,nullptr,&type,bytes.data(),&size);const LSTATUS close=RegCloseKey(h);
 if(e)return static_cast<DWORD>(e);if(close)return static_cast<DWORD>(close);
 if(type!=REG_BINARY||size!=16)return ERROR_INVALID_DATA;exists=true;out=std::move(bytes);return 0;
}
inline DWORD readFile(bool& exists,Bytes& out) {
 // No usable Local AppData: the registry value still loads.
 if(settingsFile().empty()){exists=false;out.clear();return 0;}
 wchar_t text[40]{};const DWORD n=GetPrivateProfileStringW(section,value,L"",text,_countof(text),settingsFile().c_str());
 if(!n){exists=false;out.clear();return 0;}
 if(n!=32)return ERROR_INVALID_DATA;
 Bytes bytes(16);
 for(size_t i=0;i<32;++i){const wchar_t c=text[i];const int d=c>=L'0'&&c<=L'9'?c-L'0':c>=L'a'&&c<=L'f'?c-L'a'+10:-1;if(d<0)return ERROR_INVALID_DATA;bytes[i/2]=static_cast<unsigned char>(bytes[i/2]*16+d);}
 exists=true;out=std::move(bytes);return 0;
}
inline DWORD write(const Bytes& bytes) {
 if(settingsFile().empty())return ERROR_PATH_NOT_FOUND;
 std::wstring text;for(auto b:bytes){constexpr wchar_t hex[]=L"0123456789abcdef";text+=hex[b>>4];text+=hex[b&15];}
 return WritePrivateProfileStringW(section,value,text.c_str(),settingsFile().c_str())?0:GetLastError();
}
// WritePrivateProfileString writes the file through; there is no cache to flush.
inline DWORD flush() { return 0; }
inline DWORD lock(HANDLE& out);inline void unlock(HANDLE h);
// The file wins once it has a value. Otherwise the old registry value is used and moved: written, read back,
// then deleted from HKCU. A failed move keeps the registry value and removes a half-written file value.
inline DWORD read(bool& exists,Bytes& out) {
 const DWORD e=readFile(exists,out);if(e||exists)return e;
 bool old=false;Bytes bytes;const DWORD legacy=readRegistry(old,bytes);if(legacy||!old)return legacy;
 HANDLE held=nullptr;
 if(!lock(held)){
  bool moved=false;Bytes check;
  if(!write(bytes)&&!readFile(moved,check)&&moved&&check==bytes)legacy_registry::forget(legacyKey(),value);
  else WritePrivateProfileStringW(section,value,nullptr,settingsFile().c_str());
  unlock(held);
 }
 exists=true;out=std::move(bytes);return 0;
}
inline DWORD lock(HANDLE& out) {
 HANDLE token=nullptr;if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return GetLastError();
 DWORD size=0;GetTokenInformation(token,TokenUser,nullptr,0,&size);if(!size){const DWORD e=GetLastError();CloseHandle(token);return e;}
 std::vector<unsigned char> data(size);if(!GetTokenInformation(token,TokenUser,data.data(),size,&size)){const DWORD e=GetLastError();CloseHandle(token);return e;}CloseHandle(token);
 LPWSTR sid=nullptr;if(!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid,&sid))return GetLastError();
 const std::wstring name=std::wstring(L"Global\\Waymark.Preferences.")+sid;LocalFree(sid);
 HANDLE h=CreateMutexW(nullptr,FALSE,name.c_str());if(!h)return GetLastError();const DWORD wait=WaitForSingleObject(h,10000);
 if(wait!=WAIT_OBJECT_0&&wait!=WAIT_ABANDONED){const DWORD e=wait==WAIT_TIMEOUT?ERROR_TIMEOUT:GetLastError();CloseHandle(h);return e;}out=h;return 0;
}
inline void unlock(HANDLE h) { ReleaseMutex(h);CloseHandle(h); }
#endif
}
inline DWORD load(Snapshot& out) {
 Snapshot next;const DWORD e=backend::read(next.exists,next.rawBytes);if(e)return e;
 if(next.exists){const DWORD parse=decode(next.rawBytes,next.config);if(parse)return parse;}out=std::move(next);return 0;
}
// A successful value replacement may precede a flush/readback error: callers must inspect state,
// retain their draft, and reload before retrying; failure never mutates out or attempts rollback.
inline SaveResult save(const Snapshot& expected,const Config& proposed,Snapshot& out) {
 if(!valid(proposed))return {ERROR_INVALID_DATA,WriteState::NotAttempted};
 HANDLE handle=nullptr;const DWORD lockError=backend::lock(handle);if(lockError)return {lockError,WriteState::NotAttempted};
 struct Guard { HANDLE handle;~Guard(){backend::unlock(handle);} } guard{handle};
 Snapshot current;const DWORD readError=load(current);if(readError)return {readError,WriteState::NotAttempted};
 if(current.exists!=expected.exists||current.rawBytes!=expected.rawBytes)return {ERROR_REVISION_MISMATCH,WriteState::NotAttempted};
 const Bytes bytes=encode(proposed);const DWORD writeError=backend::write(bytes);
 if(writeError){bool exists=false;Bytes observed;const DWORD probe=backend::read(exists,observed);
  const auto state=probe?WriteState::Unknown:(exists&&observed==bytes?WriteState::Committed:(exists==current.exists&&observed==current.rawBytes?WriteState::Unchanged:WriteState::Unknown));return {writeError,state};}
 const DWORD flushError=backend::flush();if(flushError)return {flushError,WriteState::Committed};
 Snapshot verified;const DWORD verifyError=load(verified);if(verifyError)return {verifyError,WriteState::Committed};
 if(!verified.exists||verified.rawBytes!=bytes)return {ERROR_WRITE_FAULT,WriteState::Unknown};out=std::move(verified);return {0,WriteState::Committed};
}
}



