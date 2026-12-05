#pragma once
#include "controller.hpp"
#include <psapi.h>
#include <cstddef>
#include <limits>
#pragma comment(lib,"psapi.lib")
namespace processes_ui {
struct Topology {std::uint64_t fingerprint=0;DWORD processors=0;WORD groups=0;bool known=false;};
inline Topology parseTopology(const std::vector<BYTE>& bytes,DWORD expected,WORD groups){
 const auto base=offsetof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX,Group)+offsetof(GROUP_RELATIONSHIP,GroupInfo);if(bytes.size()<base||!expected||!groups||(sizeof(KAFFINITY)==4&&expected>32))return {};
 const auto p=reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(bytes.data());const auto& g=p->Group;if(p->Relationship!=RelationGroup||p->Size!=bytes.size()||g.ActiveGroupCount!=groups||g.MaximumGroupCount<groups||groups>(bytes.size()-base)/sizeof(PROCESSOR_GROUP_INFO)||base+groups*sizeof(PROCESSOR_GROUP_INFO)!=bytes.size())return {};
 std::uint64_t hash=14695981039346656037ull;DWORD total=0;const auto mix=[&](std::uint64_t n){for(unsigned i=0;i<8;++i){hash^=n&255;hash*=1099511628211ull;n>>=8;}};mix(groups);
 for(unsigned i=0;i<groups;++i){const auto& info=g.GroupInfo[i];unsigned bits=0;for(auto mask=info.ActiveProcessorMask;mask;mask>>=1)bits+=static_cast<unsigned>(mask&1);if(!bits||bits!=info.ActiveProcessorCount||info.MaximumProcessorCount<info.ActiveProcessorCount||info.MaximumProcessorCount>sizeof(KAFFINITY)*8)return {};total+=bits;mix(i);mix(info.ActiveProcessorMask);}
 if(total!=expected)return {};return {hash,total,groups,true};
}
inline Topology nativeTopology(){DWORD size=0;if(GetLogicalProcessorInformationEx(RelationGroup,nullptr,&size)||GetLastError()!=ERROR_INSUFFICIENT_BUFFER||size>1024*1024||!size)return {};std::vector<BYTE> bytes(size);if(!GetLogicalProcessorInformationEx(RelationGroup,reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(bytes.data()),&size)||size>bytes.size())return {};bytes.resize(size);return parseTopology(bytes,GetActiveProcessorCount(ALL_PROCESSOR_GROUPS),GetActiveProcessorGroupCount());}
inline std::uint64_t fileTicks(const FILETIME& time){return(static_cast<std::uint64_t>(time.dwHighDateTime)<<32)|time.dwLowDateTime;}
class NativeSampler {
 struct Cpu {std::uint64_t idle=0,kernel=0,user=0,topology=0;};std::optional<Cpu> previous_;
public:
 template<class Capture> Sample read(Capture capture,const std::shared_ptr<Operation>& operation){Sample sample;if(operation&&operation->cancelled()){sample.frame.state=process_provider::State::Canceled;sample.frame.error=ERROR_CANCELLED;return sample;}const auto before=nativeTopology();sample.frame=capture(process_provider::All,[operation]{return operation&&operation->cancelled();});sample.nowMs=GetTickCount64();if(operation&&operation->cancelled())return sample;
  const auto after=nativeTopology();if(before.known&&after.known&&before.fingerprint==after.fingerprint){sample.processors=after.processors;sample.topology=after.fingerprint;sample.wholeMachine=true;}
  sample.system.uptimeMs={Knowledge::Known,sample.nowMs,0};MEMORYSTATUSEX memory{sizeof(memory)};if(GlobalMemoryStatusEx(&memory)&&memory.ullAvailPhys<=memory.ullTotalPhys){sample.system.physicalUsed={Knowledge::Known,memory.ullTotalPhys-memory.ullAvailPhys,0};sample.system.physicalTotal={Knowledge::Known,memory.ullTotalPhys,0};}else{const auto error=GetLastError();sample.system.physicalUsed={Knowledge::Failed,{},error};sample.system.physicalTotal={Knowledge::Failed,{},error};}
  PERFORMANCE_INFORMATION performance{sizeof(performance)};if(GetPerformanceInfo(&performance,sizeof(performance))&&performance.PageSize&&performance.CommitTotal<=std::numeric_limits<std::uint64_t>::max()/performance.PageSize&&performance.CommitLimit<=std::numeric_limits<std::uint64_t>::max()/performance.PageSize){sample.system.commitUsed={Knowledge::Known,static_cast<std::uint64_t>(performance.CommitTotal)*performance.PageSize,0};sample.system.commitLimit={Knowledge::Known,static_cast<std::uint64_t>(performance.CommitLimit)*performance.PageSize,0};sample.system.threads={Knowledge::Known,performance.ThreadCount,0};sample.system.handles={Knowledge::Known,performance.HandleCount,0};}else{const auto error=GetLastError();sample.system.commitUsed={Knowledge::Failed,{},error};sample.system.commitLimit={Knowledge::Failed,{},error};sample.system.threads={Knowledge::Failed,{},error};sample.system.handles={Knowledge::Failed,{},error};}
  FILETIME idle{},kernel{},user{};if(!sample.wholeMachine||after.groups!=1){sample.system.cpu={Knowledge::Unsupported,{},ERROR_NOT_SUPPORTED};previous_.reset();}
  else if(!GetSystemTimes(&idle,&kernel,&user)){sample.system.cpu={Knowledge::Failed,{},GetLastError()};previous_.reset();}
  else{const Cpu current{fileTicks(idle),fileTicks(kernel),fileTicks(user),after.fingerprint};if(previous_&&previous_->topology==current.topology){const auto di=process_core::delta(previous_->idle,current.idle),dk=process_core::delta(previous_->kernel,current.kernel),du=process_core::delta(previous_->user,current.user);if(di&&dk&&du&&*dk<=std::numeric_limits<std::uint64_t>::max()-*du){const auto total=*dk+*du;if(total&&*di<=total)sample.system.cpu={Knowledge::Known,100.0*static_cast<double>(total-*di)/static_cast<double>(total),0};}}previous_=current;}
  return sample;
 }
};
}
