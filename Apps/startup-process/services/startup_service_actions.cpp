#include "startup_service_actions.hpp"

namespace startup_services {
namespace {
using namespace startup_core;
using namespace startup_recovery;

StartupResult failure(StartupOutcome outcome,DWORD error){
 StartupResult result;
 result.outcome=outcome;result.error=error;
 return result;
}

WriteResult persist(WriterLease& writer,const Record& record){
 auto next=writer.current.ledger;
 const auto found=std::find_if(next.records.begin(),next.records.end(),
  [&](const Record& value){return value.id==record.id;});
 if(found==next.records.end())next.records.push_back(record);
 else *found=record;
 ++next.generation;
 return writer.commit(std::move(next));
}

Snapshot local(Snapshot value){
 std::get<ServiceId>(value.id).machine.clear();
 return value;
}

bool available(Stage stage){return stage==Stage::AppliedVerified||stage==Stage::AppliedPartial;}
}

StartupResult changeService(WriterLease& writer,RecoveryAction action,const Id& token,
 std::uint64_t time,const ReviewPlan* request,const Authorize& authorize,
 const std::function<bool()>& commit,const Cancel& cancel){
 const auto stopped=[&]{return cancel&&cancel();};
 if(stopped())return failure(StartupOutcome::Cancelled,ERROR_CANCELLED);
 if(writer.writer.value==INVALID_HANDLE_VALUE||writer.uncertain||writer.policy.scope!=Scope::Machine||
    token==Id{}||!time||!commit)
  return failure(StartupOutcome::Refused,ERROR_INVALID_STATE);
 const bool apply=action==RecoveryAction::Apply,restore=action==RecoveryAction::Restore;
 if(!apply&&!restore&&action!=RecoveryAction::Recheck)return failure(StartupOutcome::Refused,ERROR_INVALID_PARAMETER);
 const auto& records=writer.current.ledger.records;
 const auto existing=std::find_if(records.begin(),records.end(),[&](const Record& value){return value.id==token;});
 if(apply?(!request||existing!=records.end()):(request||existing==records.end()))
  return failure(StartupOutcome::Conflict,ERROR_REVISION_MISMATCH);
 Record record;
 if(apply){record.id=token;record.created=time;record.plan=*request;}
 else record=*existing;
 record.updated=std::max(record.updated,time);
 const auto* id=std::get_if<ServiceId>(&record.plan.expected.id);
 if(!id||!storage::target(*id,writer.policy)||!codec::valid(record))
  return failure(StartupOutcome::Refused,ERROR_ACCESS_DENIED);
 if(restore&&!available(record.stage))return failure(StartupOutcome::Refused,ERROR_INVALID_STATE);
 const auto before=local(record.plan.expected);
 if(action==RecoveryAction::Recheck){
  const auto read=inspect(std::get<ServiceId>(before.id),cancel);
  if(read.cancelled||stopped())return failure(StartupOutcome::Cancelled,ERROR_CANCELLED);
  const bool found=read.entries.size()==1&&read.entries.front().snapshot.state==State::Known&&!read.error&&!read.cleanupError;
  if(!found&&read.state!=State::Empty)return failure(StartupOutcome::Refused,read.error?read.error:ERROR_INVALID_DATA);
  const auto conflict=undoStage(record.stage)?Stage::UndoConflict:Stage::Conflict;
  auto stage=conflict;
  std::optional<Snapshot> observed;
  if(found){
   observed=read.entries.front().snapshot;
   auto desired=before;desired.raw=record.plan.intended;
   auto intermediate=before;
   intermediate.raw=nextStartup(std::get<ServiceState>(before.raw),std::get<ServiceState>(desired.raw));
   if(sameSnapshot(*observed,before))
    stage=undoStage(record.stage)?Stage::Undone:record.after?conflict:Stage::NotApplied;
   else if(record.after?sameSnapshot(*observed,local(*record.after)):
           sameSnapshot(*observed,desired)||sameSnapshot(*observed,intermediate))
    stage=sameSnapshot(*observed,desired)?Stage::AppliedVerified:Stage::AppliedPartial;
  }
  if(!transition(record.stage,stage))return failure(StartupOutcome::Conflict,ERROR_REVISION_MISMATCH);
  if(stage!=record.stage){
   if(stopped()||!commit())return failure(StartupOutcome::Cancelled,ERROR_CANCELLED);
   if(available(stage)){
    std::get<ServiceId>(observed->id).machine=id->machine;
    record.after=std::move(observed);
   }
   record.stage=stage;
   record.error=stage==conflict?ERROR_REVISION_MISMATCH:0;
   const auto saved=persist(writer,record);
   if(!saved.ok)return failure(StartupOutcome::Refused,saved.code);
  }
  return stage==conflict?failure(StartupOutcome::Conflict,ERROR_REVISION_MISMATCH):failure(StartupOutcome::Unchanged,0);
 }

 const auto priorStage=record.stage;
 auto operation=record.plan;
 operation.expected=before;
 if(restore){
  operation.expected=local(*record.after);
  operation.intended=before.raw;
  operation.action=Action::ServiceStart;
 }
 bool prepared=false;
 DWORD prepareError=0;
 auto changed=configureStartup(operation,authorize,[&]{
  if(restore)record.stage=Stage::UndoPrepared;
  const auto saved=persist(writer,record);
  prepared=saved.ok;prepareError=saved.code;
  return prepared;
 },commit,cancel);
 if(prepareError)return failure(StartupOutcome::Refused,prepareError);
 if(!prepared)return changed;
 record.error=changed.error;
 if(changed.outcome==StartupOutcome::Verified){
  record.error=0;
  record.stage=restore?Stage::Undone:Stage::AppliedVerified;
 }else if(changed.outcome==StartupOutcome::Partial)
  record.stage=restore?Stage::UndoUnverified:Stage::AppliedPartial;
 else if(changed.outcome==StartupOutcome::Unverified)
  record.stage=restore?Stage::UndoUnverified:Stage::ChangedUnverified;
 else if(changed.outcome==StartupOutcome::Conflict)
  record.stage=restore?Stage::UndoConflict:Stage::Conflict;
 else record.stage=restore?priorStage:Stage::NotApplied;
 if(record.stage==Stage::AppliedVerified)record.error=0;
 if(!restore&&available(record.stage)){
  std::get<ServiceId>(changed.observed->id).machine=id->machine;
  record.after=changed.observed;
 }
 const auto completed=persist(writer,record);
 if(!completed.ok){
  changed.outcome=changed.attempted?StartupOutcome::Unverified:StartupOutcome::Refused;
  changed.error=completed.code;
 }
 return changed;
}
}
