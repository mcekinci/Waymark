#include "startup_store_owner.hpp"
#include <shlobj.h>
#include <cassert>
#include <iostream>
namespace fake {
DWORD registryError=0;bool invalidGuid=false,badSid=false;unsigned registryReads=0,folderReads=0;
const std::array<BYTE,28> userSid{1,5,0,0,0,0,0,5,21,0,0,0,123,0,0,0,124,0,0,0,125,0,0,0,233,3,0,0};
BOOL WINAPI token(HANDLE process,DWORD rights,PHANDLE out){assert(process==GetCurrentProcess()&&rights==(TOKEN_QUERY|TOKEN_IMPERSONATE));*out=CreateEventW(nullptr,FALSE,FALSE,nullptr);return *out!=nullptr;}
BOOL WINAPI information(HANDLE,TOKEN_INFORMATION_CLASS kind,LPVOID data,DWORD bytes,PDWORD needed){assert(kind==TokenUser);*needed=sizeof(TOKEN_USER)+static_cast<DWORD>(userSid.size());if(!data){SetLastError(ERROR_INSUFFICIENT_BUFFER);return FALSE;}assert(bytes>=*needed);auto entry=static_cast<TOKEN_USER*>(data);auto sid=static_cast<BYTE*>(data)+sizeof(TOKEN_USER);std::copy(userSid.begin(),userSid.end(),sid);entry->User.Sid=badSid?reinterpret_cast<PSID>(1):sid;return TRUE;}
LSTATUS WINAPI registry(HKEY key,LPCWSTR path,LPCWSTR name,DWORD flags,LPDWORD type,PVOID data,LPDWORD bytes){++registryReads;assert(key==HKEY_LOCAL_MACHINE&&std::wstring(path)==L"SOFTWARE\\Microsoft\\Cryptography"&&std::wstring(name)==L"MachineGuid"&&flags==(RRF_RT_REG_SZ|RRF_SUBKEY_WOW6464KEY|RRF_NOEXPAND));if(registryError)return registryError;const std::wstring guid=invalidGuid?L"invalid":L"12345678-90AB-CDEF-1234-567890ABCDEF";assert(*bytes>=(guid.size()+1)*2);std::memcpy(data,guid.c_str(),(guid.size()+1)*2);*bytes=static_cast<DWORD>((guid.size()+1)*2);*type=REG_SZ;return 0;}
HRESULT WINAPI folder(REFKNOWNFOLDERID id,DWORD flags,HANDLE token,PWSTR* out){++folderReads;assert(flags==KF_FLAG_DONT_VERIFY);assert((IsEqualGUID(id,FOLDERID_LocalAppData)&&token)||(IsEqualGUID(id,FOLDERID_ProgramData)&&!token));const std::wstring text=L"C:\\Synthetic\\KnownFolder";*out=static_cast<PWSTR>(CoTaskMemAlloc((text.size()+1)*2));assert(*out);std::copy(text.begin(),text.end(),*out);(*out)[text.size()]=0;return S_OK;}
}
#define OpenProcessToken fake::token
#define GetTokenInformation fake::information
#define RegGetValueW fake::registry
#define SHGetKnownFolderPath fake::folder
#include "startup_store_owner.cpp"
int main(){using namespace startup_owner;DWORD before=0,after=0;assert(GetProcessHandleCount(GetCurrentProcess(),&before));startup_registry_actions::Context current;assert(resolve(Scope::User,current).ok&&current.policy.ownerSid==startup_core::Bytes(fake::userSid.begin(),fake::userSid.end()));assert(resolve(Scope::Machine,current).ok&&IsWellKnownSid(current.policy.ownerSid.data(),WinBuiltinAdministratorsSid));const auto directory=current.directory;fake::registryError=ERROR_ACCESS_DENIED;assert(resolve(Scope::User,current).code==ERROR_ACCESS_DENIED&&current.directory==directory);fake::registryError=0;fake::invalidGuid=true;assert(!resolve(Scope::User,current).ok);fake::invalidGuid=false;fake::badSid=true;const auto reads=fake::registryReads;assert(resolve(Scope::User,current).code==ERROR_INVALID_SID&&fake::registryReads==reads);fake::badSid=false;const auto calls=fake::registryReads;auto result=history(Scope::User,[]{return true;});assert(result.state==startup_core::State::Stale&&fake::registryReads==calls);assert(GetProcessHandleCount(GetCurrentProcess(),&after)&&before==after);std::cout<<"PASS real Startup context resolver body: current-token owner bounds, scoped known folders, explicit64-bit MachineGuid read, denial/invalid input/cancel and token cleanup; registry/folder/token APIs simulated\n";}
