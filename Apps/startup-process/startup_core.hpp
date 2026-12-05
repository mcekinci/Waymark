#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <tuple>
#include <variant>
#include <vector>
namespace startup_core {
enum class State { Known, Empty, Pending, Partial, Denied, Unsupported, Stale, Failed };
enum class Hive { User, Machine };
enum class View { Native32, Native64 };
struct RegistryId { std::u16string machine,key,name; Hive hive=Hive::User; View view=View::Native32;
 friend bool operator==(const RegistryId&a,const RegistryId&b){return std::tie(a.machine,a.hive,a.view,a.key,a.name)==std::tie(b.machine,b.hive,b.view,b.key,b.name);} };
struct FolderId { std::u16string machine,path; bool common=false; std::uint64_t volume=0,fileLow=0,fileHigh=0;
 friend bool operator==(const FolderId&a,const FolderId&b){return std::tie(a.machine,a.path,a.common,a.volume,a.fileLow,a.fileHigh)==std::tie(b.machine,b.path,b.common,b.volume,b.fileLow,b.fileHigh);} };
struct TaskId { std::u16string machine,path; friend bool operator==(const TaskId&a,const TaskId&b){return a.machine==b.machine&&a.path==b.path;} };
struct ServiceId { std::u16string machine,key; friend bool operator==(const ServiceId&a,const ServiceId&b){return a.machine==b.machine&&a.key==b.key;} };
using Identity=std::variant<RegistryId,FolderId,TaskId,ServiceId>;
using Bytes=std::vector<std::uint8_t>;
struct RegistryState { bool present=true; std::uint32_t type=1; Bytes bytes;
 friend bool operator==(const RegistryState&a,const RegistryState&b){return a.present==b.present&&a.type==b.type&&a.bytes==b.bytes;} };
struct FolderState { bool active=true; Bytes content,restoreMetadata; bool restoreScopeProved=false;
 friend bool operator==(const FolderState&a,const FolderState&b){return std::tie(a.active,a.content,a.restoreMetadata,a.restoreScopeProved)==std::tie(b.active,b.content,b.restoreMetadata,b.restoreScopeProved);} };
struct TaskState { bool present=true,enabled=true,canRestoreWithoutSecret=false; std::u16string xml,principal; std::vector<std::u16string> triggers;
 friend bool operator==(const TaskState&a,const TaskState&b){return std::tie(a.present,a.enabled,a.canRestoreWithoutSecret,a.xml,a.principal,a.triggers)==std::tie(b.present,b.enabled,b.canRestoreWithoutSecret,b.xml,b.principal,b.triggers);} };
enum class Start { Automatic, Manual, Disabled, Boot, System };
struct ServiceState { Start start=Start::Manual; bool delayed=false; std::u16string image,account; Bytes configuration;
 friend bool operator==(const ServiceState&a,const ServiceState&b){return std::tie(a.start,a.delayed,a.image,a.account,a.configuration)==std::tie(b.start,b.delayed,b.image,b.account,b.configuration);} };
using RawState=std::variant<RegistryState,FolderState,TaskState,ServiceState>;
struct Snapshot { Identity id; RawState raw; State state=State::Pending; std::array<std::uint8_t,32> revision{}; };
enum class Action { Disable, Enable, DeleteEntry, ServiceStart };
struct Safety { State assessment=State::Pending; bool self=false,critical=false,protectedTarget=false,ordinaryService=false,verifiedNonMicrosoft=false; };
enum class Decision { Reviewable, NoChange, Unknown, Unsafe, Unsupported, InvalidTransition };
struct ReviewPlan { Snapshot expected; RawState intended; Action action; bool requiresDurableRecovery=true; };
struct PlanResult { Decision decision=Decision::Unknown; std::optional<ReviewPlan> plan; };
inline bool sameSnapshot(const Snapshot&a,const Snapshot&b){return a.id==b.id&&a.raw==b.raw&&a.state==b.state&&a.revision==b.revision;}
// A review plan is not write authorization. A later adapter must persist recovery,
// re-read the expected snapshot and enforce its provider/permissions contract.
inline PlanResult plan(const Snapshot& source,Action action,const RawState& intended,const Safety& safety){
 const auto deny=[](Decision d){return PlanResult{d,{}};};
 if(source.id.index()!=source.raw.index()||source.raw.index()!=intended.index())return deny(Decision::InvalidTransition);
 if(source.state!=State::Known||safety.assessment!=State::Known)return deny(Decision::Unknown);
 if(safety.self||safety.critical||safety.protectedTarget)return deny(Decision::Unsafe);
 if(action!=Action::Disable&&action!=Action::Enable&&action!=Action::DeleteEntry&&action!=Action::ServiceStart)return deny(Decision::Unsupported);
 const bool enabled=action==Action::Enable;
 if(const auto registryBefore=std::get_if<RegistryState>(&source.raw)){
  const auto& after=std::get<RegistryState>(intended);
  if(action==Action::ServiceStart)return deny(Decision::Unsupported);
  if(registryBefore->type!=after.type||registryBefore->bytes!=after.bytes||after.present!=enabled)return deny(Decision::InvalidTransition);
 }else if(const auto folderBefore=std::get_if<FolderState>(&source.raw)){
  const auto& after=std::get<FolderState>(intended);
  if(action==Action::ServiceStart||!folderBefore->restoreScopeProved||!after.restoreScopeProved)return deny(Decision::Unsupported);
  if(folderBefore->content!=after.content||folderBefore->restoreMetadata!=after.restoreMetadata||after.active!=enabled)return deny(Decision::InvalidTransition);
 }else if(const auto taskBefore=std::get_if<TaskState>(&source.raw)){
  const auto& after=std::get<TaskState>(intended);
  if(action==Action::ServiceStart||(action==Action::DeleteEntry&&!taskBefore->canRestoreWithoutSecret))return deny(Decision::Unsupported);
  if(taskBefore->xml!=after.xml||taskBefore->principal!=after.principal||taskBefore->triggers!=after.triggers||taskBefore->canRestoreWithoutSecret!=after.canRestoreWithoutSecret)return deny(Decision::InvalidTransition);
  if(action==Action::DeleteEntry){if(after.present||taskBefore->enabled!=after.enabled)return deny(Decision::InvalidTransition);}
  else if(!taskBefore->present||!after.present||after.enabled!=enabled)return deny(Decision::InvalidTransition);
 }else if(const auto serviceBefore=std::get_if<ServiceState>(&source.raw)){
  const auto& after=std::get<ServiceState>(intended);
  if(action==Action::DeleteEntry||serviceBefore->start==Start::Boot||serviceBefore->start==Start::System||after.start==Start::Boot||after.start==Start::System)return deny(Decision::Unsupported);
  if(serviceBefore->start!=Start::Automatic&&serviceBefore->start!=Start::Manual&&serviceBefore->start!=Start::Disabled)return deny(Decision::Unsupported);
  if(!safety.ordinaryService||!safety.verifiedNonMicrosoft)return deny(Decision::Unsafe);
  if(after.start!=Start::Automatic&&after.start!=Start::Manual&&after.start!=Start::Disabled)return deny(Decision::Unsupported);
  if((after.delayed&&after.start!=Start::Automatic)||serviceBefore->image!=after.image||serviceBefore->account!=after.account||serviceBefore->configuration!=after.configuration)return deny(Decision::InvalidTransition);
  if((action==Action::Disable&&after.start!=Start::Disabled)||(action==Action::Enable&&after.start==Start::Disabled))return deny(Decision::InvalidTransition);
 }
 if(source.raw==intended)return deny(Decision::NoChange);
 return {Decision::Reviewable,ReviewPlan{source,intended,action,true}};
}
}
