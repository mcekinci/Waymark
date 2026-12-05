// Execute the production provider bodies with every OS boundary replaced before inclusion.
#include <windows.h>
#include <sddl.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#undef assert
#define assert(x) ((x)?void(0):(std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x),std::exit(99)))
namespace provider_fixture {
inline std::map<std::string,unsigned> calls;
inline std::string fail;
inline unsigned failAt=1, regHandles=0, tokenHandles=0, mutexHandles=0, sidStrings=0, acquired=0;
inline DWORD error=ERROR_ACCESS_DENIED, lastError=ERROR_ACCESS_DENIED, type=REG_BINARY, secondType=REG_BINARY, secondSize=16, waitResult=WAIT_OBJECT_0;
inline bool missingKey=false, missingValue=false, setThenFail=false, corruptSet=false;
inline std::vector<BYTE> bytes;
inline HANDLE token(){return reinterpret_cast<HANDLE>(1);}
inline HANDLE mutex(){return reinterpret_cast<HANDLE>(2);}
inline HKEY key(){return reinterpret_cast<HKEY>(3);}
inline bool hit(const char* name){const unsigned n=++calls[name];if(fail==name&&n==failAt){lastError=error;return true;}return false;}
inline void reset(){assert(!regHandles&&!tokenHandles&&!mutexHandles&&!sidStrings&&!acquired);calls.clear();fail.clear();failAt=1;error=lastError=ERROR_ACCESS_DENIED;type=secondType=REG_BINARY;secondSize=16;waitResult=WAIT_OBJECT_0;missingKey=missingValue=setThenFail=corruptSet=false;bytes={'W','M','P','F',1,10,1,0,15,0,0,0,255,11,0,0};}
inline void names(HKEY root,LPCWSTR sub){assert(root==HKEY_CURRENT_USER&&std::wstring(sub)==L"Software\\Waymark\\Preferences");}
LSTATUS WINAPI open(HKEY root,LPCWSTR sub,DWORD reserved,REGSAM access,PHKEY out){names(root,sub);assert(!reserved&&access==(KEY_QUERY_VALUE|KEY_WOW64_64KEY));if(hit("open"))return error;if(missingKey)return ERROR_FILE_NOT_FOUND;++regHandles;*out=key();return 0;}
LSTATUS WINAPI create(HKEY root,LPCWSTR sub,DWORD reserved,LPWSTR cls,DWORD options,REGSAM access,const LPSECURITY_ATTRIBUTES security,PHKEY out,LPDWORD disposition){names(root,sub);assert(!reserved&&!cls&&!options&&access==(KEY_SET_VALUE|KEY_WOW64_64KEY)&&!security&&!disposition);if(hit("create"))return error;++regHandles;*out=key();return 0;}
LSTATUS WINAPI query(HKEY h,LPCWSTR name,LPDWORD reserved,LPDWORD outType,LPBYTE data,LPDWORD size){assert(h==key()&&regHandles&&!reserved&&std::wstring(name)==L"Config");if(hit("query"))return error;if(missingValue)return ERROR_FILE_NOT_FOUND;*outType=data?secondType:type;if(!data){*size=static_cast<DWORD>(bytes.size());return 0;}const DWORD required=secondSize;if(*size<required){*size=required;return ERROR_MORE_DATA;}assert(required<=bytes.size());std::memcpy(data,bytes.data(),required);*size=required;return 0;}
LSTATUS WINAPI set(HKEY h,LPCWSTR name,DWORD reserved,DWORD kind,const BYTE* data,DWORD size){assert(h==key()&&regHandles&&!reserved&&std::wstring(name)==L"Config"&&kind==REG_BINARY&&size==16&&acquired);const bool failed=hit("set");if(failed&&!setThenFail)return error;bytes.assign(data,data+size);missingKey=missingValue=false;if(corruptSet)bytes[5]^=1;return failed?error:0;}
LSTATUS WINAPI close(HKEY h){assert(h==key()&&regHandles);--regHandles;return hit("close")?error:0;}
LSTATUS WINAPI flush(HKEY h){assert(h==key()&&regHandles&&acquired);return hit("flush")?error:0;}
HANDLE WINAPI current(){hit("current");return reinterpret_cast<HANDLE>(4);}
DWORD WINAPI getError(){return lastError;}
BOOL WINAPI openToken(HANDLE process,DWORD access,PHANDLE out){assert(process==reinterpret_cast<HANDLE>(4)&&access==TOKEN_QUERY);if(hit("token"))return FALSE;++tokenHandles;*out=token();return TRUE;}
BOOL WINAPI tokenInfo(HANDLE h,TOKEN_INFORMATION_CLASS kind,LPVOID data,DWORD size,PDWORD needed){assert(h==token()&&tokenHandles&&kind==TokenUser);if(hit("tokenInfo")){*needed=0;return FALSE;}*needed=sizeof(TOKEN_USER);if(!data){lastError=ERROR_INSUFFICIENT_BUFFER;return FALSE;}assert(size>=sizeof(TOKEN_USER));static_cast<TOKEN_USER*>(data)->User.Sid=reinterpret_cast<PSID>(5);return TRUE;}
BOOL WINAPI sidText(PSID sid,LPWSTR* out){assert(sid==reinterpret_cast<PSID>(5));if(hit("sid"))return FALSE;static wchar_t text[]=L"S-1-5-21-fixture";*out=text;++sidStrings;return TRUE;}
HLOCAL WINAPI localFree(HLOCAL memory){assert(memory&&sidStrings);--sidStrings;hit("localFree");return nullptr;}
HANDLE WINAPI createMutex(LPSECURITY_ATTRIBUTES security,BOOL owner,LPCWSTR name){assert(!security&&!owner&&std::wstring(name)==L"Global\\Waymark.Preferences.S-1-5-21-fixture");if(hit("mutex"))return nullptr;++mutexHandles;return mutex();}
DWORD WINAPI wait(HANDLE h,DWORD timeout){assert(h==mutex()&&mutexHandles&&timeout==10000);hit("wait");if(waitResult==WAIT_FAILED)lastError=ERROR_ACCESS_DENIED;if(waitResult==WAIT_OBJECT_0||waitResult==WAIT_ABANDONED)++acquired;return waitResult;}
BOOL WINAPI release(HANDLE h){assert(h==mutex()&&acquired);--acquired;hit("release");return TRUE;}
BOOL WINAPI closeHandle(HANDLE h){if(h==token()){assert(tokenHandles);--tokenHandles;}else{assert(h==mutex()&&mutexHandles&&!acquired);--mutexHandles;}hit("closeHandle");return TRUE;}
}
#define RegOpenKeyExW provider_fixture::open
#define RegCreateKeyExW provider_fixture::create
#define RegQueryValueExW provider_fixture::query
#define RegSetValueExW provider_fixture::set
#define RegCloseKey provider_fixture::close
#define RegFlushKey provider_fixture::flush
#define GetCurrentProcess provider_fixture::current
#define GetLastError provider_fixture::getError
#define OpenProcessToken provider_fixture::openToken
#define GetTokenInformation provider_fixture::tokenInfo
#define ConvertSidToStringSidW provider_fixture::sidText
#define LocalFree provider_fixture::localFree
#define CreateMutexW provider_fixture::createMutex
#define WaitForSingleObject provider_fixture::wait
#define ReleaseMutex provider_fixture::release
#define CloseHandle provider_fixture::closeHandle
#include "../src/app_preferences.hpp"
int wmain(){
 using namespace app_preferences;namespace f=provider_fixture;
 Snapshot sentinel;sentinel.exists=true;sentinel.rawBytes={9,8,7};sentinel.config.largeWorkspaceIcons=true;Snapshot output=sentinel;
 // Regression first: no output reset when missing-value cleanup fails.
 f::reset();f::missingValue=true;f::fail="close";assert(load(output)==ERROR_ACCESS_DENIED&&output.rawBytes==sentinel.rawBytes&&output.config.largeWorkspaceIcons);assert(!f::regHandles);
 f::reset();f::missingKey=true;assert(!load(output)&&!output.exists&&f::calls["create"]==0&&f::calls["query"]==0);
 f::reset();f::missingValue=true;assert(!load(output)&&!output.exists&&f::calls["create"]==0&&f::calls["close"]==1);
 f::reset();Snapshot initial;assert(!load(initial)&&initial.exists&&initial.rawBytes==f::bytes);
 for(const char* call : {"open","query","close"}){f::reset();f::fail=call;output=sentinel;assert(load(output)==ERROR_ACCESS_DENIED&&output.rawBytes==sentinel.rawBytes);assert(!f::regHandles);}
 f::reset();f::fail="query";f::failAt=2;assert(load(output)==ERROR_ACCESS_DENIED&&!f::regHandles);
 f::reset();f::fail="query";f::failAt=2;f::error=ERROR_FILE_NOT_FOUND;assert(load(output)==ERROR_FILE_NOT_FOUND&&!f::regHandles);
 f::reset();f::type=REG_SZ;assert(load(output)==ERROR_DATATYPE_MISMATCH&&!f::regHandles);
 f::reset();f::bytes.pop_back();assert(load(output)==ERROR_INVALID_DATA&&!f::regHandles);
 f::reset();f::secondType=REG_SZ;assert(load(output)==ERROR_INVALID_DATA&&!f::regHandles);
 f::reset();f::secondSize=15;assert(load(output)==ERROR_INVALID_DATA&&!f::regHandles);
 f::reset();f::secondSize=17;assert(load(output)==ERROR_MORE_DATA&&!f::regHandles);
 for(const char* call : {"token","tokenInfo","sid","mutex"}){f::reset();f::fail=call;HANDLE h=nullptr;assert(backend::lock(h)==ERROR_ACCESS_DENIED&&!h);assert(!f::tokenHandles&&!f::mutexHandles&&!f::sidStrings&&!f::acquired);}
 f::reset();f::fail="tokenInfo";f::failAt=2;HANDLE handle=nullptr;assert(backend::lock(handle)==ERROR_ACCESS_DENIED&&!f::tokenHandles);
 for(const DWORD result : {DWORD(WAIT_TIMEOUT),DWORD(WAIT_FAILED)}){f::reset();f::waitResult=result;assert(backend::lock(handle)==DWORD(result==WAIT_TIMEOUT?ERROR_TIMEOUT:ERROR_ACCESS_DENIED));assert(!f::tokenHandles&&!f::mutexHandles&&!f::sidStrings&&!f::acquired);}
 for(const DWORD result : {DWORD(WAIT_OBJECT_0),DWORD(WAIT_ABANDONED)}){f::reset();f::waitResult=result;assert(!backend::lock(handle)&&f::acquired==1);backend::unlock(handle);assert(!f::mutexHandles&&!f::tokenHandles&&f::calls["release"]==1&&f::calls["closeHandle"]==2);}
 Config proposed=initial.config;proposed.largeWorkspaceIcons=true;
 for(const char* call : {"create","set"}){f::reset();f::fail=call;output=sentinel;auto r=save(initial,proposed,output);assert(r.error==ERROR_ACCESS_DENIED&&r.state==WriteState::Unchanged&&output.rawBytes==sentinel.rawBytes);assert(!f::regHandles&&!f::mutexHandles&&!f::acquired);}
 f::reset();f::fail="set";f::setThenFail=true;auto r=save(initial,proposed,output);assert(r.error==ERROR_ACCESS_DENIED&&r.state==WriteState::Committed);
 f::reset();f::fail="close";f::failAt=2;r=save(initial,proposed,output);assert(r.error==ERROR_ACCESS_DENIED&&r.state==WriteState::Committed);
 for(const char* call : {"open","flush","close"}){f::reset();f::fail=call;f::failAt=std::string(call)=="open"?2u:(std::string(call)=="close"?3u:1u);r=save(initial,proposed,output);assert(r.error==ERROR_ACCESS_DENIED&&r.state==WriteState::Committed);assert(!f::regHandles&&!f::mutexHandles&&!f::acquired);}
 f::reset();f::fail="query";f::failAt=3;r=save(initial,proposed,output);assert(r.error==ERROR_ACCESS_DENIED&&r.state==WriteState::Committed);
 f::reset();f::fail="set";f::setThenFail=true;f::secondType=REG_SZ;r=save(initial,proposed,output);assert(r.error==ERROR_INVALID_DATA&&r.state==WriteState::NotAttempted);
 f::reset();f::corruptSet=true;r=save(initial,proposed,output);assert(r.error==ERROR_WRITE_FAULT&&r.state==WriteState::Unknown);
 f::reset();r=save(initial,proposed,output);assert(!r.error&&r.state==WriteState::Committed&&output.config.largeWorkspaceIcons&&output.rawBytes==f::bytes);assert(!f::regHandles&&!f::tokenHandles&&!f::mutexHandles&&!f::acquired&&!f::sidStrings&&f::calls["flush"]==1);
 puts("PASS real preferences provider through inert Win32 call shims: arguments, races, errors, cleanup and postwrite states");
}



