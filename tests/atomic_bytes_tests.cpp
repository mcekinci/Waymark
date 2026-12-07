#include <windows.h>
#include <string>
#include <cassert>
#include <cstdio>
namespace fake {
enum Failure { none,collision,open,write,shortWrite,flush,close,rename };
Failure failure=none; std::string target="old",temporary; bool targetExists=true; unsigned opens=0,closes=0,deletes=0;
HANDLE WINAPI create(LPCWSTR,DWORD,DWORD,LPSECURITY_ATTRIBUTES,DWORD,DWORD,HANDLE) {
 ++opens; if (failure==open || failure==collision) { SetLastError(failure==open?ERROR_ACCESS_DENIED:ERROR_FILE_EXISTS);return INVALID_HANDLE_VALUE; }
 temporary.clear();return reinterpret_cast<HANDLE>(1);
}
BOOL WINAPI put(HANDLE,LPCVOID data,DWORD size,LPDWORD written,LPOVERLAPPED) {
 if(failure==write){if(size)temporary.assign(static_cast<const char*>(data),1);SetLastError(ERROR_DISK_FULL);return FALSE;}
 temporary.assign(static_cast<const char*>(data),size);*written=failure==shortWrite&&size?size-1:size;return TRUE;
}
BOOL WINAPI sync(HANDLE){if(failure==flush){SetLastError(ERROR_WRITE_FAULT);return FALSE;}return TRUE;}
BOOL WINAPI shut(HANDLE){++closes;if(failure==close && closes==1){SetLastError(ERROR_INVALID_HANDLE);return FALSE;}return TRUE;}
BOOL WINAPI move(LPCWSTR,LPCWSTR,DWORD flags){
 if(failure==rename){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
 if(targetExists&&!(flags&MOVEFILE_REPLACE_EXISTING)){SetLastError(ERROR_ALREADY_EXISTS);return FALSE;}
 target=temporary;targetExists=true;temporary.clear();return TRUE;
}
BOOL WINAPI remove(LPCWSTR){++deletes;temporary.clear();SetLastError(ERROR_SHARING_VIOLATION);return TRUE;}
void reset(Failure f){failure=f;target="old";targetExists=true;temporary.clear();opens=closes=deletes=0;}
}
#define CreateFileW fake::create
#define WriteFile fake::put
#define FlushFileBuffers fake::sync
#define CloseHandle fake::shut
#define MoveFileExW fake::move
#define DeleteFileW fake::remove
#include "../src/atomic_text_save.hpp"
#undef CreateFileW
#undef WriteFile
#undef FlushFileBuffers
#undef CloseHandle
#undef MoveFileExW
#undef DeleteFileW
int main(){
 const std::string binary("A\0B",3);fake::reset(fake::none);assert(atomic_text_save::save_bytes(L"fixture",binary));assert(fake::target==binary&&fake::closes==1);
 fake::reset(fake::none);assert(atomic_text_save::save_bytes(L"fixture",{}));assert(fake::target.empty());
 for(auto f:{fake::collision,fake::open,fake::write,fake::shortWrite,fake::flush,fake::close,fake::rename}){
  fake::reset(f);assert(!atomic_text_save::save_bytes(L"fixture",binary));assert(fake::target=="old");
  if(f==fake::close)assert(fake::closes==1&&GetLastError()==ERROR_INVALID_HANDLE);
  if(f==fake::write)assert(GetLastError()==ERROR_DISK_FULL);
  if(f==fake::collision)assert(fake::opens==100);if(f==fake::open)assert(fake::closes==0);if(f!=fake::collision&&f!=fake::open)assert(fake::deletes==1);
 }
 #if defined(_WIN64)
 fake::reset(fake::none);assert(!atomic_text_save::save_bytes(L"fixture",std::string_view("",static_cast<size_t>(MAXDWORD)+1)));assert(fake::opens==0);
 #endif
 fake::reset(fake::none);assert(atomic_text_save::save(L"fixture",L"A\u00e9\U0001f642"));assert(fake::target=="A\xc3\xa9\xf0\x9f\x99\x82");
 fake::reset(fake::none);assert(atomic_text_save::save(L"fixture",std::wstring(L"A\0B",3)));assert(fake::target==binary);
 using atomic_text_save::Mode;
 fake::reset(fake::write);fake::targetExists=false;
 assert(!atomic_text_save::save_bytes(L"fixture",binary,Mode::CreateOnly));
 assert(!fake::targetExists&&fake::temporary.empty()&&fake::deletes==1&&GetLastError()==ERROR_DISK_FULL);
 fake::failure=fake::none;
 assert(atomic_text_save::save(L"fixture",L"Report",Mode::CreateOnly)&&fake::target=="Report");
 assert(!atomic_text_save::save_bytes(L"fixture",binary,Mode::CreateOnly));
 assert(fake::target=="Report"&&fake::temporary.empty()&&GetLastError()==ERROR_ALREADY_EXISTS);
 fake::reset(fake::shortWrite);fake::targetExists=false;
 assert(!atomic_text_save::save_bytes(L"fixture",binary,Mode::CreateOnly)&&!fake::targetExists&&fake::temporary.empty()&&
  fake::closes==1&&fake::deletes==1&&GetLastError()==ERROR_WRITE_FAULT);
 puts("PASS atomic binary/text and injected failures");
}
