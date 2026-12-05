#include "process_details.hpp"
#include "process_connections.hpp"
#include "process_service_rows.hpp"
#include "process_snapshot.hpp"
#include "environment_route.hpp"
#include <tlhelp32.h>
#include <cstddef>
namespace processes_ui {namespace {
struct Handle {HANDLE h=nullptr;explicit Handle(HANDLE value):h(value){}~Handle(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);}Handle(const Handle&)=delete;};
Knowledge failed(DWORD code){return code==ERROR_ACCESS_DENIED?Knowledge::Denied:code==ERROR_PARTIAL_COPY&&sizeof(void*)==4?Knowledge::Unsupported:Knowledge::Failed;}
Cell cell(std::wstring text,Knowledge state=Knowledge::Known,DWORD error=0){return {std::move(text),state,error,false};}
std::uint64_t ticks(const FILETIME& value){return(static_cast<std::uint64_t>(value.dwHighDateTime)<<32)|value.dwLowDateTime;}
bool identity(HANDLE h,Identity expected){FILETIME created{},exit{},kernel{},user{};if(!GetProcessTimes(h,&created,&exit,&kernel,&user))return false;if(ticks(created)!=expected.creation){SetLastError(ERROR_REVISION_MISMATCH);return false;}const auto wait=WaitForSingleObject(h,0);if(wait==WAIT_TIMEOUT)return true;if(wait!=WAIT_FAILED)SetLastError(ERROR_PROCESS_ABORTED);return false;}
template<std::size_t N> std::optional<std::wstring> bounded(const wchar_t(&text)[N]){const auto end=std::find(text,text+N,L'\0');if(end==text+N)return {};return std::wstring(text,end);}
}
static PaneData collectDetails(Identity target,Pane pane,const std::shared_ptr<Operation>& operation,
    const startup_services::Result* serviceSnapshot){PaneData out;out.target=target;out.pane=pane;out.sampledMs=GetTickCount64();out.source=L"Read-only Toolhelp snapshot with retained process identity";
 const auto cancelled=[&]{return operation&&operation->cancelled();};if(cancelled()){out.state=Knowledge::Stale;out.error=ERROR_CANCELLED;return out;}if(pane!=Pane::Threads&&pane!=Pane::Modules&&pane!=Pane::Services&&pane!=Pane::Tcp&&pane!=Pane::Handles&&pane!=Pane::Environment){out.state=Knowledge::Unsupported;out.error=ERROR_NOT_SUPPORTED;out.limit=L"This retained detail provider is still being implemented.";return out;}
 if(!target.pid||!target.creation){out.state=Knowledge::Stale;out.error=ERROR_INVALID_PARAMETER;return out;}
 const DWORD rights=pane==Pane::Handles?PROCESS_QUERY_INFORMATION|PROCESS_VM_READ|PROCESS_DUP_HANDLE|SYNCHRONIZE:PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE;Handle process(OpenProcess(rights,FALSE,target.pid));if(!process.h){out.error=GetLastError();out.state=failed(out.error);return out;}if(!identity(process.h,target)){out.error=GetLastError();out.state=out.error==ERROR_REVISION_MISMATCH||out.error==ERROR_PROCESS_ABORTED?Knowledge::Stale:failed(out.error);return out;}
 const auto finish=[&](PaneData result){if(cancelled()){result.state=Knowledge::Stale;result.error=ERROR_CANCELLED;}if(!identity(process.h,target)){result.error=GetLastError();result.state=Knowledge::Stale;result.rows.clear();result.limit=L"The process ended or changed while it was being read. Refresh and select it again.";}return result;};
 if(pane==Pane::Environment)return finish(environmentPane(target,routedEnvironment(target,operation)));
 if(pane==Pane::Services){auto result=serviceRows(target,serviceSnapshot?*serviceSnapshot:startup_services::enumerate(cancelled));result.sampledMs=GetTickCount64();return finish(std::move(result));}
 if(pane==Pane::Tcp)return finish(processConnections(target,operation));
 if(pane==Pane::Handles)return finish(processHandles(process.h,target,operation,snapshotApi()));
 HANDLE raw=INVALID_HANDLE_VALUE;for(unsigned attempt=0;attempt<3&&!cancelled();++attempt){raw=CreateToolhelp32Snapshot(pane==Pane::Threads?TH32CS_SNAPTHREAD:TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pane==Pane::Threads?0:target.pid);if(raw!=INVALID_HANDLE_VALUE||GetLastError()!=ERROR_BAD_LENGTH)break;}
 Handle snapshot(raw);if(cancelled()){out.state=Knowledge::Stale;out.error=ERROR_CANCELLED;return out;}if(raw==INVALID_HANDLE_VALUE){out.error=GetLastError();out.state=failed(out.error);if(out.error==ERROR_PARTIAL_COPY)out.limit=L"Modules of this process can only be read by the 64-bit Waymark tools.";return out;}
 DWORD ended=ERROR_NO_MORE_FILES;std::size_t scanned=0,payload=0;const auto append=[&](PaneRow row){std::size_t size=sizeof(row)+row.cells.size()*sizeof(Cell);for(const auto& value:row.cells)size+=value.text.size()*sizeof(wchar_t);if(size>64*1024*1024-payload)return false;payload+=size;out.rows.push_back(std::move(row));return true;};
 if(pane==Pane::Threads){out.columns={L"TID",L"Creation (100ns)",L"Kernel (100ns)",L"User (100ns)",L"Priority"};THREADENTRY32 entry{};entry.dwSize=sizeof(entry);BOOL more=Thread32First(raw,&entry);if(!more)ended=GetLastError();
  while(more){if(cancelled()){ended=ERROR_CANCELLED;break;}if(++scanned>100000||entry.dwSize<offsetof(THREADENTRY32,th32OwnerProcessID)+sizeof(entry.th32OwnerProcessID)){ended=ERROR_INVALID_DATA;break;}
   if(entry.th32OwnerProcessID==target.pid){PaneRow row;row.cells.push_back(cell(std::to_wstring(entry.th32ThreadID)));Handle thread(OpenThread(THREAD_QUERY_LIMITED_INFORMATION,FALSE,entry.th32ThreadID));DWORD error=thread.h?0:GetLastError();FILETIME creation{},exit{},kernel{},user{};
    if(thread.h){const auto owner=GetProcessIdOfThread(thread.h);if(!owner)error=GetLastError();else if(owner!=target.pid)error=ERROR_REVISION_MISMATCH;}
    if(!error&&!GetThreadTimes(thread.h,&creation,&exit,&kernel,&user))error=GetLastError();
    if(!error&&!ticks(creation))error=ERROR_INVALID_DATA;
    if(error){for(unsigned i=0;i<4;++i)row.cells.push_back(cell(L"Unavailable",error==ERROR_REVISION_MISMATCH?Knowledge::Stale:failed(error),error));}
    else{row.thread=process_core::ThreadIdentity{target,entry.th32ThreadID,ticks(creation)};row.cells.push_back(cell(std::to_wstring(ticks(creation))));row.cells.push_back(cell(std::to_wstring(ticks(kernel))));row.cells.push_back(cell(std::to_wstring(ticks(user))));const int priority=GetThreadPriority(thread.h);const auto priorityError=priority==THREAD_PRIORITY_ERROR_RETURN?GetLastError():0;row.cells.push_back(priorityError?cell(L"Unavailable",failed(priorityError),priorityError):cell(std::to_wstring(priority)));}if(!append(std::move(row))){ended=ERROR_MORE_DATA;break;}}
   entry.dwSize=sizeof(entry);more=Thread32Next(raw,&entry);if(!more)ended=GetLastError();
  }
 }else{out.columns={L"Module",L"Base address",L"Image bytes",L"Path"};MODULEENTRY32W entry{};entry.dwSize=sizeof(entry);BOOL more=Module32FirstW(raw,&entry);if(!more)ended=GetLastError();
  while(more){if(cancelled()){ended=ERROR_CANCELLED;break;}if(++scanned>100000||entry.dwSize<sizeof(entry)||entry.th32ProcessID!=target.pid){ended=ERROR_INVALID_DATA;break;}const auto name=bounded(entry.szModule),path=bounded(entry.szExePath);if(!name||!path){ended=ERROR_INVALID_DATA;break;}wchar_t address[24]{};swprintf_s(address,L"0x%llX",static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(entry.modBaseAddr)));if(!append({{cell(*name),cell(address),cell(std::to_wstring(entry.modBaseSize)),cell(*path)}, {}})){ended=ERROR_MORE_DATA;break;}entry.dwSize=sizeof(entry);more=Module32NextW(raw,&entry);if(!more)ended=GetLastError();
  }
 }
 out.error=ended==ERROR_NO_MORE_FILES?0:ended;out.state=out.error==ERROR_CANCELLED?Knowledge::Stale:out.error?failed(out.error):Knowledge::Known;
 if(out.rows.empty()&&!out.error)out.limit=L"None found.";
 return finish(std::move(out));
}
PaneData nativeDetails(Identity target,Pane pane,const std::shared_ptr<Operation>& operation){
 return collectDetails(target,pane,operation,nullptr);
}
SearchResult nativeSearch(const std::vector<process_provider::Entry>& targets,bool limited,SearchScope scope,
    const std::wstring& query,const std::shared_ptr<Operation>& operation){
 std::optional<startup_services::Result> services;
 return searchSnapshot(targets,limited,scope,query,operation,[&](Identity id,SearchScope selected,const auto& control){
  if(selected==SearchScope::Services&&!services)
   services=startup_services::enumerate([&]{return control->cancelled();});
  return collectDetails(id,searchPane(selected),control,services?&*services:nullptr);
 });
}
}
