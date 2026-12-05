#include "startup_task_actions.hpp"

namespace startup_tasks {
namespace {
using namespace startup_core;
using namespace startup_recovery;

ToggleResult failure(ToggleOutcome outcome,DWORD code){
 ToggleResult result;
 result.outcome=outcome;
 result.error={static_cast<DWORD>(HRESULT_FROM_WIN32(code)),ErrorKind::HResult};
 return result;
}

auto findRecord(Ledger& ledger,const Id& token){
 return std::find_if(ledger.records.begin(),ledger.records.end(),[&](const Record& item){return item.id==token;});
}

WriteResult persist(WriterLease& writer,const Record& record){
 auto next=writer.current.ledger;
 const auto existing=findRecord(next,record.id);
 if(existing==next.records.end())next.records.push_back(record);
 else *existing=record;
 ++next.generation;
 return writer.commit(std::move(next));
}

Snapshot local(Snapshot snapshot){
 std::get<TaskId>(snapshot.id).machine.clear();
 return snapshot;
}

bool available(Stage stage){return stage==Stage::AppliedVerified||stage==Stage::AppliedPartial;}
}

ToggleResult changeTask(WriterLease& writer,RecoveryAction action,const Id& token,std::uint64_t time,
 const ReviewPlan* request,const Cancel& cancel,const std::function<bool()>& commit){
 const auto stopped=[&]{return cancel&&cancel();};
 const auto gate=[&]{return !stopped()&&(!commit||commit());};
 if(stopped())return failure(ToggleOutcome::Cancelled,ERROR_CANCELLED);
 if(writer.writer.value==INVALID_HANDLE_VALUE||writer.uncertain||writer.policy.scope!=Scope::Machine||token==Id{}||!time)
  return failure(ToggleOutcome::Refused,ERROR_INVALID_STATE);
 const bool apply=action==RecoveryAction::Apply, restore=action==RecoveryAction::Restore;
 if(!apply&&!restore&&action!=RecoveryAction::Recheck)return failure(ToggleOutcome::Refused,ERROR_INVALID_PARAMETER);
 const auto previous=findRecord(writer.current.ledger,token);
 if(apply?(!request||previous!=writer.current.ledger.records.end()):(previous==writer.current.ledger.records.end()||request))
  return failure(ToggleOutcome::Conflict,ERROR_REVISION_MISMATCH);
 Record record;
 if(apply){
  record.id=token;
  record.created=time;
  record.plan=*request;
 }else record=*previous;
 record.updated=std::max(record.updated,time);
 const auto* id=std::get_if<TaskId>(&record.plan.expected.id);
 if(!id||!storage::target(*id,writer.policy)||!codec::valid(record)||
    (record.plan.action!=startup_core::Action::Enable&&record.plan.action!=startup_core::Action::Disable))
  return failure(ToggleOutcome::Refused,ERROR_ACCESS_DENIED);
 const auto original=local(record.plan.expected);
 const auto enabled=std::get<TaskState>(record.plan.intended).enabled;
 if(restore&&!available(record.stage))return failure(ToggleOutcome::Refused,ERROR_INVALID_STATE);

 if(action==RecoveryAction::Recheck){
  auto observed=inspectToggle(original,enabled,cancel);
  if(observed.outcome==ToggleOutcome::Refused||observed.outcome==ToggleOutcome::Cancelled)return observed;
  Stage stage;
  if(observed.outcome==ToggleOutcome::Unchanged)
   stage=undoStage(record.stage)?Stage::Undone:record.after?Stage::Conflict:Stage::NotApplied;
  else if(observed.outcome==ToggleOutcome::Verified&&observed.observed&&
          (!record.after||sameSnapshot(local(*record.after),*observed.observed))){
   std::get<TaskId>(observed.observed->id).machine=id->machine;
   stage=observed.observed->raw==record.plan.intended?Stage::AppliedVerified:Stage::AppliedPartial;
  }else stage=undoStage(record.stage)?Stage::UndoConflict:Stage::Conflict;
  if(!transition(record.stage,stage))return failure(ToggleOutcome::Conflict,ERROR_REVISION_MISMATCH);
  if(stage!=record.stage){
   if(!gate())return failure(ToggleOutcome::Cancelled,ERROR_CANCELLED);
   record.stage=stage;
   if(available(stage))record.after=observed.observed;
   record.error=stage==Stage::Conflict||stage==Stage::UndoConflict?ERROR_REVISION_MISMATCH:0;
   const auto written=persist(writer,record);
   if(!written.ok)return failure(ToggleOutcome::Refused,written.code);
  }
  return stage==Stage::Conflict||stage==Stage::UndoConflict?
   failure(ToggleOutcome::Conflict,ERROR_REVISION_MISMATCH):failure(ToggleOutcome::Unchanged,0);
 }

 const auto stableStage=record.stage;
 bool prepared=false;
 DWORD prepareError=0;
 auto changed=toggle(restore?local(*record.after):original,restore?!enabled:enabled,[&]{
  if(stopped())return false;
  if(restore)record.stage=Stage::UndoPrepared;
  const auto written=persist(writer,record);
  prepared=written.ok;
  prepareError=written.code;
  return prepared&&gate();
 },cancel);
 if(prepareError)return failure(ToggleOutcome::Refused,prepareError);
 if(!prepared)return changed;
 if(changed.outcome==ToggleOutcome::Verified&&changed.observed){
  record.error=0;
  if(restore)record.stage=Stage::Undone;
  else{
   std::get<TaskId>(changed.observed->id).machine=id->machine;
   record.after=changed.observed;
   record.stage=record.after->raw==record.plan.intended?Stage::AppliedVerified:Stage::AppliedPartial;
  }
 }else{
  record.error=changed.error.code;
  if(changed.outcome==ToggleOutcome::Unverified)
   record.stage=restore?Stage::UndoUnverified:Stage::ChangedUnverified;
  else if(changed.outcome==ToggleOutcome::Conflict)
   record.stage=restore?Stage::UndoConflict:Stage::Conflict;
  else record.stage=restore?stableStage:Stage::NotApplied;
  if(record.stage==Stage::AppliedVerified)record.error=0;
 }
 const auto completed=persist(writer,record);
 if(!completed.ok){
  changed.outcome=changed.attempted?ToggleOutcome::Unverified:ToggleOutcome::Refused;
  changed.error=failure(changed.outcome,completed.code).error;
 }
 return changed;
}
}
