#include "controller.hpp"
#include <psapi.h>
#include <cassert>
#include <iostream>
static std::vector<BYTE> groups(WORD count);
namespace platform {
unsigned n=1,reads=0;bool fail=false,change=false;
BOOL WINAPI topology(LOGICAL_PROCESSOR_RELATIONSHIP,PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX out,PDWORD size){if(fail){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}auto bytes=groups(1);if(!out||*size<bytes.size()){*size=static_cast<DWORD>(bytes.size());SetLastError(ERROR_INSUFFICIENT_BUFFER);return FALSE;}if(change&&++reads%2==0)reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(bytes.data())->Group.GroupInfo[0].ActiveProcessorMask=30;std::memcpy(out,bytes.data(),bytes.size());*size=static_cast<DWORD>(bytes.size());return TRUE;}
DWORD WINAPI count(WORD){return 4;}WORD WINAPI groupCount(){return 1;}ULONGLONG WINAPI ticks(){return n*1000;}
BOOL WINAPI memory(LPMEMORYSTATUSEX out){if(fail){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}out->ullTotalPhys=1000;out->ullAvailPhys=400;return TRUE;}
BOOL WINAPI performance(PPERFORMANCE_INFORMATION out,DWORD){if(fail){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}out->PageSize=4096;out->CommitTotal=2;out->CommitLimit=8;out->ThreadCount=12;out->HandleCount=34;return TRUE;}
BOOL WINAPI times(LPFILETIME idle,LPFILETIME kernel,LPFILETIME user){idle->dwLowDateTime=n*10;kernel->dwLowDateTime=n*100;user->dwLowDateTime=n*100;return TRUE;}
}
#define GetLogicalProcessorInformationEx platform::topology
#define GetActiveProcessorCount platform::count
#define GetActiveProcessorGroupCount platform::groupCount
#define GetTickCount64 platform::ticks
#define GlobalMemoryStatusEx platform::memory
#undef GetPerformanceInfo
#define GetPerformanceInfo platform::performance
#define GetSystemTimes platform::times
#include "native_sample.hpp"
#undef GetLogicalProcessorInformationEx
#undef GetActiveProcessorCount
#undef GetActiveProcessorGroupCount
#undef GetTickCount64
#undef GlobalMemoryStatusEx
#undef GetPerformanceInfo
#undef GetSystemTimes
static std::vector<BYTE> groups(WORD count){const auto size=offsetof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX,Group)+offsetof(GROUP_RELATIONSHIP,GroupInfo)+count*sizeof(PROCESSOR_GROUP_INFO);std::vector<BYTE> bytes(size);auto p=reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(bytes.data());p->Relationship=RelationGroup;p->Size=static_cast<DWORD>(size);p->Group.ActiveGroupCount=p->Group.MaximumGroupCount=count;for(unsigned i=0;i<count;++i){p->Group.GroupInfo[i].ActiveProcessorCount=p->Group.GroupInfo[i].MaximumProcessorCount=4;p->Group.GroupInfo[i].ActiveProcessorMask=15;}return bytes;}
int main(){using namespace processes_ui;auto bytes=groups(1);auto first=parseTopology(bytes,4,1);assert(first.known&&first.processors==4&&first.groups==1&&first.fingerprint);auto p=reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(bytes.data());p->Group.GroupInfo[0].ActiveProcessorMask=30;auto moved=parseTopology(bytes,4,1);assert(moved.known&&moved.fingerprint!=first.fingerprint);assert(!parseTopology(bytes,8,1).known);bytes.pop_back();assert(!parseTopology(bytes,4,1).known);bytes=groups(2);assert(parseTopology(bytes,8,2).known);p=reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(bytes.data());p->Group.GroupInfo[1].ActiveProcessorMask=0;assert(!parseTopology(bytes,8,2).known);p->Group.GroupInfo[1].ActiveProcessorMask=15;p->Size=0;assert(!parseTopology(bytes,8,2).known);assert(!parseTopology({},4,1).known);
 NativeSampler sampler;unsigned captures=0;const auto capture=[&](unsigned fields,const process_provider::Cancel& cancel){assert(fields==process_provider::All&&!cancel());++captures;process_provider::Frame frame;frame.state=process_provider::State::Empty;frame.enumerationComplete=frame.identitiesComplete=true;return frame;};auto op=std::make_shared<Operation>();auto sample=sampler.read(capture,op);assert(sample.wholeMachine&&sample.processors==4&&!sample.system.cpu.value&&sample.system.physicalUsed.value==600&&sample.system.commitUsed.value==8192&&sample.system.threads.value==12);++platform::n;sample=sampler.read(capture,op);assert(sample.system.cpu.state==Knowledge::Known&&sample.system.cpu.value==95.0);platform::change=true;sample=sampler.read(capture,op);assert(!sample.wholeMachine&&sample.system.cpu.state==Knowledge::Unsupported);platform::fail=true;sample=sampler.read(capture,op);assert(!sample.wholeMachine&&!sample.system.physicalUsed.value&&sample.system.physicalUsed.error==5&&!sample.system.commitUsed.value);platform::fail=false;op->cancel();const auto before=captures;sample=sampler.read(capture,op);assert(captures==before&&sample.frame.state==process_provider::State::Canceled);
 std::cout<<"PASS Processes native sampler: exact topology, system/per-process collection contract, CPU baseline, query errors, cancellation; all APIs simulated\n";}
