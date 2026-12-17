#define NOMINMAX
#include <windows.h>
#include <winevt.h>
#include <cwchar>
#include <cstdio>
#pragma comment(lib,"advapi32.lib")

namespace fixture {
USHORT eventId=1202;
bool wheaAvailable=false,filtered=false;
EVT_HANDLE WINAPI query(EVT_HANDLE,LPCWSTR,LPCWSTR query,DWORD){
 if(wcsstr(query,L"WHEA"))return wheaAvailable?reinterpret_cast<EVT_HANDLE>(2):nullptr;
 filtered=wcsstr(query,L"EventID=1101")&&wcsstr(query,L"EventID=1102")&&
          wcsstr(query,L"EventID=1201")&&wcsstr(query,L"EventID=1202");
 return reinterpret_cast<EVT_HANDLE>(1);
}
BOOL WINAPI next(EVT_HANDLE query,DWORD,PEVT_HANDLE event,DWORD,DWORD,PDWORD got){
 if(query==reinterpret_cast<EVT_HANDLE>(1)&&(!filtered||eventId==1101||eventId==1102||eventId==1201||eventId==1202)){
  *event=reinterpret_cast<EVT_HANDLE>(3);*got=1;return TRUE;
 }
 SetLastError(ERROR_NO_MORE_ITEMS);return FALSE;
}
EVT_HANDLE WINAPI context(DWORD,LPCWSTR*,DWORD){return reinterpret_cast<EVT_HANDLE>(4);}
BOOL WINAPI render(EVT_HANDLE,EVT_HANDLE,DWORD,DWORD,PVOID buffer,PDWORD,PDWORD count){
 auto* values=static_cast<EVT_VARIANT*>(buffer);
 values[EvtSystemEventID].UInt16Val=eventId;
 values[EvtSystemLevel].ByteVal=4;
 values[EvtSystemTimeCreated].FileTimeVal=132000000000000000ull;
 *count=EvtSystemPropertyIdEND;return TRUE;
}
BOOL WINAPI close(EVT_HANDLE){return TRUE;}
}
#define EvtQuery fixture::query
#define EvtNext fixture::next
#define EvtCreateRenderContext fixture::context
#define EvtRender fixture::render
#define EvtClose fixture::close
#include "../src/wdiag_burnin.hpp"

int main(){
 const auto failed=burnin::judgeMemoryHistory(burnin::memoryHistory());
 fixture::eventId=999;
 fixture::wheaAvailable=true;
 const auto unknown=burnin::judgeMemoryHistory(burnin::memoryHistory());
 fixture::eventId=1201;
 const auto passed=burnin::judgeMemoryHistory(burnin::memoryHistory());
 const bool ok=failed.result=="Failed"&&failed.error=="WINDOWS_MEMORY_DIAGNOSTIC"&&
  unknown.result=="Not applicable"&&passed.result=="Passed";
 if(!ok)std::printf("Expected Failed, Not applicable, Passed; got %s, %s, %s\n",
  failed.result.c_str(),unknown.result.c_str(),passed.result.c_str());
 return ok?0:1;
}
