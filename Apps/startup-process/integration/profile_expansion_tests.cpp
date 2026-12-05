#include "profile_expansion.hpp"
#include <userenv.h>
#include <cassert>
#include <iostream>
namespace fake {
DWORD failure=0;bool missingTerminator=false;unsigned opened=0,expanded=0;bool noLibrary=false,noExport=false;
BOOL WINAPI token(HANDLE process,DWORD access,PHANDLE output){assert(process==GetCurrentProcess()&&access==(TOKEN_QUERY|TOKEN_DUPLICATE|TOKEN_IMPERSONATE));++opened;if(failure==ERROR_ACCESS_DENIED){SetLastError(failure);return FALSE;}*output=CreateEventW(nullptr,FALSE,FALSE,nullptr);return *output!=nullptr;}
BOOL WINAPI expand(HANDLE token,LPCWSTR input,LPWSTR output,DWORD size){assert(token&&input&&size==32768);++expanded;if(failure){SetLastError(failure);return FALSE;}if(missingTerminator)return TRUE;const std::wstring value=L"\"C:\\Synthetic\\Program Files\\fixture.exe\" --argument";std::copy(value.begin(),value.end(),output);output[value.size()]=0;return TRUE;}
HMODULE WINAPI load(LPCWSTR name,HANDLE file,DWORD flags){assert(std::wstring(name)==L"userenv.dll"&&!file&&flags==LOAD_LIBRARY_SEARCH_SYSTEM32);if(noLibrary){SetLastError(ERROR_MOD_NOT_FOUND);return nullptr;}return reinterpret_cast<HMODULE>(1);}
FARPROC WINAPI proc(HMODULE module,LPCSTR name){assert(module==reinterpret_cast<HMODULE>(1)&&std::string(name)=="ExpandEnvironmentStringsForUserW");if(noExport)return nullptr;return reinterpret_cast<FARPROC>(reinterpret_cast<void*>(expand));}
BOOL WINAPI free(HMODULE module){assert(module==reinterpret_cast<HMODULE>(1));return TRUE;}
}
#define LoadLibraryExW fake::load
#define GetProcAddress fake::proc
#define FreeLibrary fake::free
#define OpenProcessToken fake::token
#define ExpandEnvironmentStringsForUserW fake::expand
#include "profile_expansion.cpp"
int main(){using namespace startup_owner;using startup_core::State;startup_core::RegistryId source;const auto result=profileExpansion(source,L"\"%ProgramFiles%\\fixture.exe\" --argument");assert(result.state==State::Known&&result.value.find(L"C:\\Synthetic")!=std::wstring::npos&&fake::opened==1&&fake::expanded==1);assert(profileExpansion(source,{}).error==ERROR_INVALID_DATA&&fake::opened==1);fake::failure=ERROR_ACCESS_DENIED;assert(profileExpansion(source,L"%USERPROFILE%").state==State::Denied);fake::failure=ERROR_INSUFFICIENT_BUFFER;assert(profileExpansion(source,L"%USERPROFILE%").error==ERROR_INSUFFICIENT_BUFFER);fake::failure=0;fake::missingTerminator=true;assert(profileExpansion(source,L"%USERPROFILE%").error==ERROR_INVALID_DATA);fake::missingTerminator=false;const auto calls=fake::opened;fake::noLibrary=true;assert(profileExpansion(source,L"%USERPROFILE%").state==State::Unsupported&&fake::opened==calls);fake::noLibrary=false;fake::noExport=true;assert(profileExpansion(source,L"%USERPROFILE%").error==ERROR_PROC_NOT_FOUND&&fake::opened==calls);std::cout<<"PASS user-profile expansion real body: explicit current-token rights, bounded UTF16 output, denied/failure/terminator validation; userenv/token APIs simulated\n";}
