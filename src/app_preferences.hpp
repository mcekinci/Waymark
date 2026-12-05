#pragma once
// Owned native preferences only. No legacy registry reads or preference side effects.
#include <windows.h>
#include <sddl.h>
#include <cstdint>
#include <string>
#include <vector>
#include <utility>
#pragma comment(lib,"advapi32.lib")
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
constexpr wchar_t key[]=L"Software\\Waymark\\Preferences", value[]=L"Config";
inline DWORD read(bool& exists,Bytes& out) {
 HKEY h=nullptr;LSTATUS e=RegOpenKeyExW(HKEY_CURRENT_USER,key,0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&h);
 if(e==ERROR_FILE_NOT_FOUND){exists=false;out.clear();return 0;}if(e)return static_cast<DWORD>(e);
 DWORD type=0,size=0;e=RegQueryValueExW(h,value,nullptr,&type,nullptr,&size);
 if(e==ERROR_FILE_NOT_FOUND){const LSTATUS close=RegCloseKey(h);if(close)return static_cast<DWORD>(close);exists=false;out.clear();return 0;}
 if(e){RegCloseKey(h);return static_cast<DWORD>(e);}if(type!=REG_BINARY){RegCloseKey(h);return ERROR_DATATYPE_MISMATCH;}
 if(size!=16){RegCloseKey(h);return ERROR_INVALID_DATA;}Bytes bytes(size);
 e=RegQueryValueExW(h,value,nullptr,&type,bytes.data(),&size);const LSTATUS close=RegCloseKey(h);
 if(e)return static_cast<DWORD>(e);if(close)return static_cast<DWORD>(close);
 if(type!=REG_BINARY||size!=16)return ERROR_INVALID_DATA;exists=true;out=std::move(bytes);return 0;
}
inline DWORD write(const Bytes& bytes) {
 HKEY h=nullptr;LSTATUS e=RegCreateKeyExW(HKEY_CURRENT_USER,key,0,nullptr,0,KEY_SET_VALUE|KEY_WOW64_64KEY,nullptr,&h,nullptr);if(e)return static_cast<DWORD>(e);
 e=RegSetValueExW(h,value,0,REG_BINARY,bytes.data(),static_cast<DWORD>(bytes.size()));const LSTATUS close=RegCloseKey(h);return static_cast<DWORD>(e?e:close);
}
inline DWORD flush() { HKEY h=nullptr;LSTATUS e=RegOpenKeyExW(HKEY_CURRENT_USER,key,0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&h);if(e)return static_cast<DWORD>(e);e=RegFlushKey(h);const LSTATUS close=RegCloseKey(h);return static_cast<DWORD>(e?e:close); }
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



