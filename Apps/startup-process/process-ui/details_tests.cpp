#include "controller.hpp"
#include "process_connections.hpp"
#include "process_snapshot.hpp"
#include "environment_route.hpp"
#include "../services/startup_services.hpp"
#include <tlhelp32.h>
#include <cassert>
#include <cstring>
#include <iostream>
namespace fake {
DWORD openError=0,snapshotError=0,threadError=0;bool replaced=false,exitAfter=false,badOwner=false,ownerDenied=false,zeroTime=false,badModule=false;unsigned closes=0,timeReads=0,snapshots=0;
HANDLE WINAPI process(DWORD rights,BOOL inherit,DWORD pid){assert((rights==(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE)||rights==(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ|PROCESS_DUP_HANDLE|SYNCHRONIZE))&&!inherit&&pid==42);if(openError){SetLastError(openError);return nullptr;}return reinterpret_cast<HANDLE>(1);}
BOOL WINAPI times(HANDLE,LPFILETIME created,LPFILETIME,LPFILETIME kernel,LPFILETIME user){++timeReads;created->dwLowDateTime=replaced?101:100;kernel->dwLowDateTime=50;user->dwLowDateTime=25;return TRUE;}
DWORD WINAPI wait(HANDLE,DWORD ms){assert(ms==0);return exitAfter&&timeReads>1?WAIT_OBJECT_0:WAIT_TIMEOUT;}
HANDLE WINAPI snapshot(DWORD flags,DWORD pid){assert(flags==TH32CS_SNAPTHREAD||(flags==(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32)&&pid==42));++snapshots;if(snapshotError){SetLastError(snapshotError);return INVALID_HANDLE_VALUE;}return reinterpret_cast<HANDLE>(2);}
BOOL WINAPI close(HANDLE){++closes;return TRUE;}
BOOL WINAPI threadFirst(HANDLE,LPTHREADENTRY32 e){e->dwSize=sizeof(*e);e->th32OwnerProcessID=42;e->th32ThreadID=77;return TRUE;}
BOOL WINAPI threadNext(HANDLE,LPTHREADENTRY32){SetLastError(ERROR_NO_MORE_FILES);return FALSE;}
HANDLE WINAPI thread(DWORD rights,BOOL inherit,DWORD tid){assert(rights==THREAD_QUERY_LIMITED_INFORMATION&&!inherit&&tid==77);if(threadError){SetLastError(threadError);return nullptr;}return reinterpret_cast<HANDLE>(3);}
DWORD WINAPI owner(HANDLE){if(ownerDenied){SetLastError(ERROR_ACCESS_DENIED);return 0;}return badOwner?43:42;}
BOOL WINAPI threadTimes(HANDLE,LPFILETIME created,LPFILETIME,LPFILETIME kernel,LPFILETIME user){created->dwLowDateTime=zeroTime?0:88;kernel->dwLowDateTime=10;user->dwLowDateTime=20;return TRUE;}
int WINAPI priority(HANDLE){return THREAD_PRIORITY_NORMAL;}
BOOL WINAPI moduleFirst(HANDLE,LPMODULEENTRY32W e){e->dwSize=sizeof(*e);e->th32ProcessID=42;wcscpy_s(e->szModule,L"fixture.dll");wcscpy_s(e->szExePath,L"C:\\Synthetic\\fixture.dll");if(badModule)std::fill(std::begin(e->szModule),std::end(e->szModule),L'x');e->modBaseAddr=reinterpret_cast<BYTE*>(0x12340000);e->modBaseSize=4096;return TRUE;}
BOOL WINAPI moduleNext(HANDLE,LPMODULEENTRY32W){SetLastError(ERROR_NO_MORE_FILES);return FALSE;}
void reset(){openError=snapshotError=threadError=0;replaced=exitAfter=badOwner=ownerDenied=zeroTime=badModule=false;closes=timeReads=snapshots=0;}
}
namespace startup_services {Result enumerate(const Cancel&){Result result;result.state=startup_core::State::Known;Entry row;row.snapshot.id=startup_core::ServiceId{u"",u"FixtureService"};row.status.state=startup_core::State::Known;row.status.value.pid=42;result.entries.push_back(row);return result;}}
namespace processes_ui {PaneData processConnections(Identity id,const std::shared_ptr<Operation>&){PaneData result;result.target=id;result.pane=Pane::Tcp;result.state=Knowledge::Known;result.rows.push_back({{{L"Fixture endpoint",Knowledge::Known,0,false}}, {}});return result;}}
namespace processes_ui {SnapshotApi snapshotApi(){return {};}PaneData processHandles(HANDLE,Identity id,const std::shared_ptr<Operation>&,const SnapshotApi&){PaneData result;result.target=id;result.pane=Pane::Handles;result.state=Knowledge::Known;result.rows.push_back({{{L"Fixture handle",Knowledge::Known,0,false}}, {}});return result;}}
namespace processes_ui {EnvironmentData routedEnvironment(Identity,const std::shared_ptr<Operation>&){EnvironmentData data;data.state=Knowledge::Known;return data;}PaneData environmentPane(Identity id,const EnvironmentData& data){PaneData pane;pane.target=id;pane.pane=Pane::Environment;pane.state=data.state;return pane;}}
#define OpenProcess fake::process
#define GetProcessTimes fake::times
#define WaitForSingleObject fake::wait
#define CreateToolhelp32Snapshot fake::snapshot
#define CloseHandle fake::close
#define Thread32First fake::threadFirst
#define Thread32Next fake::threadNext
#define OpenThread fake::thread
#define GetProcessIdOfThread fake::owner
#define GetThreadTimes fake::threadTimes
#define GetThreadPriority fake::priority
#define Module32FirstW fake::moduleFirst
#define Module32NextW fake::moduleNext
#include "process_details.cpp"
int main(){using namespace processes_ui;auto op=std::make_shared<Operation>();const Identity id{42,100};
 auto rows=nativeDetails(id,Pane::Threads,op);assert(rows.state==Knowledge::Known&&rows.rows.size()==1&&rows.rows[0].thread&&rows.rows[0].thread->creation==88&&rows.rows[0].thread->owner==id&&fake::closes==3);
 fake::reset();rows=nativeDetails(id,Pane::Modules,op);assert(rows.state==Knowledge::Known&&rows.rows.size()==1&&rows.rows[0].cells[0].text==L"fixture.dll"&&rows.rows[0].cells[1].text==L"0x12340000"&&fake::closes==2);
 fake::reset();fake::openError=ERROR_ACCESS_DENIED;rows=nativeDetails(id,Pane::Threads,op);assert(rows.state==Knowledge::Denied&&rows.rows.empty()&&!fake::snapshots);
 fake::reset();fake::replaced=true;rows=nativeDetails(id,Pane::Modules,op);assert(rows.state==Knowledge::Stale&&rows.rows.empty()&&!fake::snapshots&&fake::closes==1);
 fake::reset();fake::threadError=ERROR_ACCESS_DENIED;rows=nativeDetails(id,Pane::Threads,op);assert(rows.state==Knowledge::Known&&rows.rows.size()==1&&!rows.rows[0].thread&&rows.rows[0].cells[1].state==Knowledge::Denied);
 fake::reset();fake::badOwner=true;rows=nativeDetails(id,Pane::Threads,op);assert(!rows.rows[0].thread&&rows.rows[0].cells[1].state==Knowledge::Stale);
 fake::reset();fake::ownerDenied=true;rows=nativeDetails(id,Pane::Threads,op);assert(!rows.rows[0].thread&&rows.rows[0].cells[1].state==Knowledge::Denied&&rows.rows[0].cells[1].error==5);
 fake::reset();fake::zeroTime=true;rows=nativeDetails(id,Pane::Threads,op);assert(!rows.rows[0].thread&&rows.rows[0].cells[1].state==Knowledge::Failed);
 fake::reset();fake::badModule=true;rows=nativeDetails(id,Pane::Modules,op);assert(rows.rows.empty()&&rows.error==ERROR_INVALID_DATA);
 fake::reset();fake::exitAfter=true;rows=nativeDetails(id,Pane::Modules,op);assert(rows.state==Knowledge::Stale&&rows.rows.empty());
 fake::reset();fake::snapshotError=ERROR_BAD_LENGTH;rows=nativeDetails(id,Pane::Modules,op);assert(rows.state==Knowledge::Failed&&fake::snapshots==3&&fake::closes==1);
 fake::reset();fake::snapshotError=ERROR_PARTIAL_COPY;rows=nativeDetails(id,Pane::Modules,op);assert(rows.error==ERROR_PARTIAL_COPY&&rows.state!=Knowledge::Known&&rows.rows.empty());
 fake::reset();rows=nativeDetails(id,Pane::Services,op);assert(rows.state==Knowledge::Known&&rows.rows.size()==1&&!fake::snapshots&&fake::closes==1);
 fake::reset();fake::exitAfter=true;rows=nativeDetails(id,Pane::Services,op);assert(rows.state==Knowledge::Stale&&rows.rows.empty());
 fake::reset();rows=nativeDetails(id,Pane::Tcp,op);assert(rows.state==Knowledge::Known&&rows.rows.size()==1&&!fake::snapshots&&fake::closes==1);
 fake::reset();fake::exitAfter=true;rows=nativeDetails(id,Pane::Tcp,op);assert(rows.state==Knowledge::Stale&&rows.rows.empty());
 fake::reset();rows=nativeDetails(id,Pane::Handles,op);assert(rows.state==Knowledge::Known&&rows.rows.size()==1&&!fake::snapshots&&fake::closes==1);
 fake::reset();fake::exitAfter=true;rows=nativeDetails(id,Pane::Handles,op);assert(rows.state==Knowledge::Stale&&rows.rows.empty());
 fake::reset();rows=nativeDetails(id,Pane::Environment,op);assert(rows.state==Knowledge::Known&&!fake::snapshots&&fake::closes==1);
 fake::reset();fake::exitAfter=true;rows=nativeDetails(id,Pane::Environment,op);assert(rows.state==Knowledge::Stale&&rows.rows.empty());
 fake::reset();op->cancel();rows=nativeDetails(id,Pane::Modules,op);assert(rows.error==ERROR_CANCELLED&&!fake::snapshots&&!fake::closes);
 std::cout<<"PASS Processes Threads/Modules real provider bodies: identities, denied rows, cross-architecture errors, bounded retry, cancellation, cleanup and target exit; APIs simulated\n";
}
