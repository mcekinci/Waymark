#include "startup_action_owner.hpp"
#include "../tasks/startup_task_actions.hpp"
#include "../services/startup_service_actions.hpp"
#include "service_eligibility.hpp"
#include <limits>
#include "../folders/startup_folder_actions.hpp"
namespace startup_owner {namespace {
using namespace startup_core;using namespace startup_recovery;
bool safe(const Safety& value){return value.assessment==State::Known&&!value.self&&!value.critical&&!value.protectedTarget;}
startup_ui::Result refused(DWORD code,const wchar_t* text){return {code==ERROR_CANCELLED?startup_ui::Outcome::CancelledBeforeWrite:code==ERROR_ACCESS_DENIED?startup_ui::Outcome::Denied:code==ERROR_REVISION_MISMATCH?startup_ui::Outcome::Conflict:startup_ui::Outcome::Failed,std::wstring(text)+L"\r\nWindows error: "+std::to_wstring(code),{}};}
bool sameImageSource(const Snapshot& a,const Snapshot& b){if(!(a.id==b.id))return false;const auto left=std::get_if<RegistryState>(&a.raw),right=std::get_if<RegistryState>(&b.raw);return left&&right?left->type==right->type&&left->bytes==right->bytes:sameSnapshot(a,b);}
bool sameContext(const startup_registry_actions::Context& a,const startup_registry_actions::Context& b){return !_wcsicmp(a.directory.c_str(),b.directory.c_str())&&a.policy.scope==b.policy.scope&&a.policy.ownerSid==b.policy.ownerSid&&a.policy.machine==b.policy.machine;}
std::wstring outcomeDetails(const startup_registry_actions::Result& value){std::wstring text;if(value.message){const std::string message=value.message;text.assign(message.begin(),message.end());}for(const auto& field:std::array<std::pair<const wchar_t*,DWORD>,6>{{{L"Outcome",value.code},{L"Write",value.writeError},{L"Flush",value.flushError},{L"Readback",value.readError},{L"Recovery",value.ledgerError},{L"Cleanup",value.cleanupError}}})if(field.second)text+=L"\r\n"+std::wstring(field.first)+L" error: "+std::to_wstring(field.second);return text;}
startup_ui::Result result(const startup_registry_actions::Result& value){using O=startup_registry_actions::Outcome;using U=startup_ui::Outcome;U outcome=U::Failed;if(value.outcome==O::AppliedVerified)outcome=U::AppliedVerified;else if(value.outcome==O::ChangedUnverified)outcome=U::ChangedUnverified;else if(value.outcome==O::Conflict)outcome=U::Conflict;else if(value.outcome==O::NoChange)outcome=U::NoChange;else if(value.cancelled&&!value.writeAttempted)outcome=U::CancelledBeforeWrite;else if(value.code==ERROR_ACCESS_DENIED)outcome=U::Denied;if(value.writeAttempted&&(value.ledgerError||value.cleanupError))outcome=U::ChangedUnverified;return {outcome,outcomeDetails(value),{}};}
std::uint64_t now(){FILETIME time{};GetSystemTimeAsFileTime(&time);return(static_cast<std::uint64_t>(time.dwHighDateTime)<<32)|time.dwLowDateTime;}
}
startup_ui::Inventory Coordinator::read(const std::shared_ptr<startup_ui::Operation>& operation){auto next=std::make_shared<Frame>();{std::lock_guard<std::mutex> lock(mutex_);if(generation_==(std::numeric_limits<std::uint64_t>::max)())throw std::overflow_error("Review identity exhausted");next->id=++generation_;}
 auto readers=readers_;std::vector<startup_registry::Result> registry;auto collector=readers.registry;if(collector)readers.registry=[&](startup_registry::Source source,const startup_registry::Cancel& cancel){auto observed=collector(source,cancel);const auto key=source.location==startup_registry::Location::Run?u"Software\\Microsoft\\Windows\\CurrentVersion\\Run":u"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";if(observed.source.hive==source.hive&&observed.source.view==source.view&&observed.source.location==source.location&&std::all_of(observed.entries.begin(),observed.entries.end(),[&](const startup_registry::Entry& entry){const auto id=std::get_if<RegistryId>(&entry.snapshot.id);return id&&id->machine.empty()&&id->hive==source.hive&&id->view==source.view&&id->key==key&&std::holds_alternative<RegistryState>(entry.snapshot.raw);}))registry.push_back(observed);return observed;};
 std::set<std::string> folderReady;
 auto folders=readers.folders;
 if(folders)readers.folders=[&](startup_folders::Scope scope,const startup_registry::Cancel& cancel){
  auto observed=folders(scope,cancel);
  if(observed.scope==scope&&!observed.cleanupError&&!observed.cancelled)
   for(const auto& entry:observed.entries)
    if(startup_folders::eligibleForMove(entry))folderReady.insert(startup_ui::identityKey(entry.snapshot.id));
  return observed;
 };
 const auto scoped=[&](Scope scope,const startup_registry::Cancel& cancel){startup_sources::History observed;auto& owned=next->scopes[scope==Scope::User?0:1];const auto resolved=resolve_?resolve_(scope,owned.context):startup_recovery::Result{false,ERROR_NOT_SUPPORTED,"No trusted context resolver"};if(!resolved.ok){observed.error=resolved.code;observed.state=resolved.code==ERROR_ACCESS_DENIED?State::Denied:State::Failed;return observed;}observed=history(owned.context,cancel);owned.checked=observed.state==State::Known||observed.state==State::Empty;owned.store=observed.reviewed;owned.missing=observed.missingParent;return observed;};
 readers.history=[&](const startup_registry::Cancel& cancel){return scoped(Scope::User,cancel);};readers.machineHistory=[&](const startup_registry::Cancel& cancel){return scoped(Scope::Machine,cancel);};auto inventory=startup_sources::read(readers,operation,true);std::map<std::string,std::pair<Id,bool>> overlays;const auto cancelled=[&]{return operation&&operation->cancelled();};
 for(const auto& observed:registry){const auto index=observed.source.hive==Hive::User?0:1;const auto& owned=next->scopes[index];if(!owned.checked)continue;const Ledger empty;const auto& ledger=owned.store?owned.store->ledger:empty;const auto joined=startup_registry_actions::join(observed,ledger,owned.context.policy);const auto key=observed.source.location==startup_registry::Location::Run?u"Software\\Microsoft\\Windows\\CurrentVersion\\Run":u"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";
  std::map<std::string,startup_ui::Entry> original;inventory.entries.erase(std::remove_if(inventory.entries.begin(),inventory.entries.end(),[&](const startup_ui::Entry& entry){const auto id=std::get_if<RegistryId>(&entry.snapshot.id);if(!id||id->hive!=observed.source.hive||id->view!=observed.source.view||id->key!=key)return false;original.emplace(startup_ui::identityKey(entry.snapshot.id),entry);return true;}),inventory.entries.end());std::set<std::string> complete;for(const auto& entry:observed.entries)if(entry.rawComplete&&entry.snapshot.state==State::Known){auto bound=entry.snapshot.id;std::get<RegistryId>(bound).machine=owned.context.policy.machine;complete.insert(startup_ui::identityKey(bound));}
  const auto sourceId=1+static_cast<std::uint64_t>(index)*4+(observed.source.location==startup_registry::Location::RunOnce?2:0)+(observed.source.view==View::Native64?1:0);
  for(const auto& joinedRow:joined){const auto& id=std::get<RegistryId>(joinedRow.snapshot.id);auto local=id;local.machine.clear();auto found=original.find(startup_ui::identityKey(local));startup_ui::Entry row;if(found!=original.end())row=found->second;else{row.source=sourceId;row.name=id.name.empty()?L"(Default value)":startup_ui::wide(id.name);row.detail=L"Owned disabled entry retained by protected recovery history. Full original raw values are available in details.";}row.snapshot=joinedRow.snapshot;row.review=next->id;
   if(joinedRow.conflict)row.detail+=L"\r\nRecovery conflicts with the current source; refresh and inspect history before changing it.";
   const auto identity=startup_ui::identityKey(row.snapshot.id);
   if(row.snapshot.state==State::Known&&!joinedRow.conflict&&(joinedRow.ownedDisabled||complete.count(identity)))next->authority.insert(identity);
   if(!overlays.emplace(identity,std::make_pair(joinedRow.recoveryRecord,joinedRow.ownedDisabled)).second)throw startup_ui::InvalidInventory{};
   inventory.entries.push_back(std::move(row));}
 }
 const auto ownsHistory=[&](const startup_ui::Entry& row){
  const auto overlay=overlays.find(startup_ui::identityKey(row.snapshot.id));
  return overlay!=overlays.end()&&overlay->second.first!=Id{};
 };
 std::map<std::string,std::size_t> shared;
 std::vector<bool> aliases(inventory.entries.size(),false);
 for(std::size_t i=0;i<inventory.entries.size();++i){
  const auto& row=inventory.entries[i];
  const auto* id=std::get_if<RegistryId>(&row.snapshot.id);
  if(!id||!std::get<RegistryState>(row.snapshot.raw).present||!startup_sources::sharedView(id->hive))continue;
  auto canonical=*id;canonical.view=View::Native32;
  auto [found,inserted]=shared.emplace(startup_ui::identityKey(canonical),i);
  if(inserted)continue;
  const auto& other=inventory.entries[found->second];
  if(std::get<RegistryId>(other.snapshot.id).view==id->view||
     row.snapshot.state!=other.snapshot.state||!(std::get<RegistryState>(row.snapshot.raw)==std::get<RegistryState>(other.snapshot.raw))||
     (ownsHistory(row)&&ownsHistory(other)))continue;
  if(ownsHistory(row)||(!ownsHistory(other)&&id->view==View::Native32)){
   aliases[found->second]=true;found->second=i;
  }else aliases[i]=true;
 }
 std::size_t position=0;
 inventory.entries.erase(std::remove_if(inventory.entries.begin(),inventory.entries.end(),[&](const auto& row){
  if(!aliases[position++])return false;
  next->authority.erase(startup_ui::identityKey(row.snapshot.id));
  return true;
 }),inventory.entries.end());
 const auto& machine=next->scopes[1];
 std::set<Id> taskRestorable;
 if(machine.checked&&!cancelled()){
  for(auto& row:inventory.entries){
   auto* id=std::get_if<TaskId>(&row.snapshot.id);
   if(!id||row.snapshot.state!=State::Known||!std::get<TaskState>(row.snapshot.raw).present)continue;
   auto bound=*id;bound.machine=machine.context.policy.machine;
   if(!storage::target(bound,machine.context.policy))continue;
   *id=std::move(bound);
   row.safety={State::Known};
   row.review=next->id;
   next->entries.emplace(startup_ui::identityKey(row.snapshot.id),row);
  }
  if(machine.store)for(const auto& record:machine.store->ledger.records){
   if(std::holds_alternative<TaskId>(record.plan.expected.id)&&
      (record.stage==Stage::AppliedVerified||record.stage==Stage::AppliedPartial)&&
      (record.plan.action==Action::Enable||record.plan.action==Action::Disable))
    taskRestorable.insert(record.id);
  }
 }
 if(machine.checked&&!cancelled()){
  std::map<std::string,const Record*> latest;
  if(machine.store)for(const auto& record:machine.store->ledger.records)
   if(std::holds_alternative<ServiceId>(record.plan.expected.id)&&record.stage!=Stage::NotApplied)
    latest[startup_ui::identityKey(record.plan.expected.id)]=&record;
  for(auto& row:inventory.entries){
   auto* id=std::get_if<ServiceId>(&row.snapshot.id);
   if(!id||row.snapshot.state!=State::Known)continue;
   auto bound=*id;bound.machine=machine.context.policy.machine;
   if(!storage::target(bound,machine.context.policy))continue;
   *id=std::move(bound);
   const auto key=startup_ui::identityKey(row.snapshot.id);
   row.detail+=L"\r\nSelect Verify service to check its publisher and unlock startup settings.";
   row.review=next->id;
   next->authority.insert(key);
   const auto match=latest.find(key);
   if(match!=latest.end()){
    const auto& record=*match->second;
    if((record.stage==Stage::AppliedVerified||record.stage==Stage::AppliedPartial)&&record.after&&
       sameSnapshot(*record.after,row.snapshot)&&std::get<ServiceState>(row.snapshot.raw).start==Start::Disabled){
     row.restore=record.plan.expected.raw;
     next->disabled.emplace(key,record.id);
    }
   }
   next->entries.emplace(key,row);
  }
 }
 std::array<std::set<Id>,2> folderRestorable;
 std::array<std::set<Id>,2> folderResolvable;
 std::array<std::set<Id>,2> folderCopyUnavailable;
 std::optional<bool> copySecurity;
 const auto localCopyAllowed=[&](const FolderId& id,const ScopeReview& scope){
  if(id.path.front()==u'\\'||scope.context.directory.empty()||scope.context.directory.front()==L'\\')return false;
  if(!copySecurity)copySecurity=startup_folders::copySecurityAvailable();
  return *copySecurity;
 };
 constexpr auto unavailableCopy=L"Cross-volume recovery requires local folders and the Windows security privilege in the current token.";
 const auto byName=[](const std::wstring& left,const std::wstring& right){
  return CompareStringOrdinal(left.c_str(),-1,right.c_str(),-1,TRUE)==CSTR_LESS_THAN;
 };
 using Names=std::set<std::wstring,decltype(byName)>;
 std::array<Names,2> activeNames{Names(byName),Names(byName)};
 for(auto& row:inventory.entries){
  auto* id=std::get_if<FolderId>(&row.snapshot.id);
  if(!id)continue;
  const auto i=id->common?1u:0u;
  activeNames[i].insert(startup_ui::wide(id->path));
  const auto& scope=next->scopes[i];
  if(!scope.checked||!folderReady.count(startup_ui::identityKey(row.snapshot.id)))continue;
  auto bound=*id;bound.machine=scope.context.policy.machine;
  const auto volume=scope.store?scope.store->root.volume:scope.missing?scope.missing->volume:0;
  if(!volume||!storage::target(bound,scope.context.policy))continue;
  const bool cross=volume!=bound.volume;
  if(cross&&!localCopyAllowed(bound,scope)){
   row.detail+=L"\r\n"+std::wstring(unavailableCopy);
   continue;
  }
  *id=std::move(bound);
  std::get<FolderState>(row.snapshot.raw).restoreScopeProved=true;
  row.safety={State::Known};
  row.review=next->id;
  row.detail=L"Entry: "+startup_ui::wide(id->path)+(cross?
    L"\r\nDisable verifies a protected copy before removing this file.":L"\r\nDisable moves this file to protected recovery.");
  next->entries.emplace(startup_ui::identityKey(row.snapshot.id),row);
 }
 for(std::size_t i=0;i<next->scopes.size()&&!cancelled();++i){
  const auto& scope=next->scopes[i];
  if(!scope.checked||!scope.store)continue;
  const auto sourceState=inventory.sources.at(8+i).state;
  for(auto it=scope.store->ledger.records.rbegin();it!=scope.store->ledger.records.rend();++it){
   const auto* id=std::get_if<FolderId>(&it->plan.expected.id);
   if(!id||!storage::target(*id,scope.context.policy))continue;
   const bool cross=id->volume!=scope.store->root.volume||it->savedCopy.has_value();
   const bool copyAllowed=!cross||(it->savedCopy&&it->savedCopy->volume==scope.store->root.volume&&localCopyAllowed(*id,scope));
   if(startup_folders::canResolveCopy(*it)){
    if(copyAllowed)folderResolvable[i].insert(it->id);
    else folderCopyUnavailable[i].insert(it->id);
   }
   if(it->stage!=Stage::AppliedVerified||!it->after)continue;
   if(copyAllowed)folderRestorable[i].insert(it->id);
   else folderCopyUnavailable[i].insert(it->id);
   if(it->plan.action!=Action::Disable||(sourceState!=State::Known&&sourceState!=State::Empty))continue;
   const auto path=startup_ui::wide(id->path);
   if(activeNames[i].count(path))continue;
   startup_ui::Entry row;
   row.source=9+i;
   row.snapshot=*it->after;
   row.name=path.substr(path.find_last_of(L'\\')+1);
   row.detail=cross?L"Disabled. A verified copy is held in protected recovery.":
     L"Disabled. The original file is held in protected recovery.";
   if(!copyAllowed)row.detail+=L"\r\n"+std::wstring(unavailableCopy);
   row.review=next->id;
   if(copyAllowed)row.safety={State::Known};
   const auto key=startup_ui::identityKey(row.snapshot.id);
   next->entries.emplace(key,row);
   if(copyAllowed)next->disabled.emplace(key,it->id);
   activeNames[i].insert(path);
   inventory.entries.push_back(std::move(row));
  }
 }
 for(auto& row:inventory.entries)if(std::holds_alternative<RegistryId>(row.snapshot.id)){
  const auto key=startup_ui::identityKey(row.snapshot.id);
  const auto overlay=overlays.find(key);
  if(overlay!=overlays.end()&&overlay->second.second)next->disabled.emplace(key,overlay->second.first);
  if(next->authority.count(key)&&inspect_&&!cancelled())row.safety=inspect_(row.snapshot,InspectionKind::Inventory,cancelled).safety;
  row.review=next->id;next->entries.emplace(key,row);
 }
 std::array<std::set<Id>,2> restorable;
 for(std::size_t i=0;i<next->scopes.size()&&inspect_&&!cancelled();++i){
  const auto& scope=next->scopes[i];if(!scope.checked||!scope.store)continue;
  for(const auto& record:scope.store->ledger.records){
   if(cancelled())break;
   if((record.stage==Stage::AppliedVerified||record.stage==Stage::AppliedPartial)&&std::holds_alternative<RegistryId>(record.plan.expected.id)&&safe(inspect_(record.plan.expected,InspectionKind::Inventory,cancelled).safety))restorable[i].insert(record.id);
  }
 }
 for(auto& row:inventory.recovery){
  row.review=next->id;
  const auto index=row.source==16?0:1;
  row.resolveCopy=row.targetKind==1&&folderResolvable[index].count(row.token);
  if(row.targetKind==1&&folderCopyUnavailable[index].count(row.token))row.detail+=L"\r\n"+std::wstring(unavailableCopy);
  row.restoreReady=row.state==startup_ui::RecoveryState::Available&&(restorable[index].count(row.token)||
    folderRestorable[index].count(row.token)||(row.source==17&&taskRestorable.count(row.token)));
 }
 next->inventory=inventory;if(!cancelled()){std::lock_guard<std::mutex> lock(mutex_);if(!frame_||frame_->id<next->id)frame_=std::move(next);}return inventory;
}
startup_recovery::Result Coordinator::store(const ScopeReview& reviewed,StoreSnapshot& output){if(!reviewed.checked)return {false,ERROR_ACCESS_DENIED,"Recovery was not checked"};if(reviewed.store){output=*reviewed.store;return {true,0,nullptr};}if(!reviewed.missing)return {false,ERROR_REVISION_MISMATCH,"Recovery root was not reviewed"};const auto slash=reviewed.context.directory.find_last_of(L'\\');std::wstring canonical;std::vector<storage::Handle> pins;FileIdentity parent;auto checked=storage::pin(reviewed.context.directory.substr(0,slash),canonical,pins,parent);if(!checked.ok)return checked;if(!(parent==*reviewed.missing))return {false,ERROR_REVISION_MISMATCH,"Recovery parent changed after review"};checked=createDirectory(reviewed.context.directory,reviewed.context.policy);if(!checked.ok)return checked;Store current(reviewed.context.directory,reviewed.context.policy,reviewed.context.waitMilliseconds);checked=current.load(output);if(checked.ok&&(output.exists||output.ledger.generation||!output.ledger.records.empty()))return {false,ERROR_REVISION_MISMATCH,"A new recovery store already contains another writer's history"};return checked;}
startup_ui::Result Coordinator::change(const std::shared_ptr<const Frame>& frame,const ReviewPlan* requested,const startup_ui::Recovery* recovery,const std::shared_ptr<startup_ui::Operation>& operation){const auto cancelled=[&]{return operation&&operation->cancelled();};if(cancelled())return refused(ERROR_CANCELLED,L"Cancelled before changing the source.");if(!frame)return refused(ERROR_REVISION_MISMATCH,L"Refresh before changing an entry.");if((requested&&std::holds_alternative<ServiceId>(requested->expected.id))||(recovery&&recovery->targetKind==3))return changeService(*frame,requested,recovery,false,operation);if((requested&&std::holds_alternative<TaskId>(requested->expected.id))||(recovery&&recovery->targetKind==2))return changeTask(*frame,requested,recovery,false,operation);if((requested&&std::holds_alternative<FolderId>(requested->expected.id))||(recovery&&recovery->targetKind==1))return changeFolder(*frame,requested,recovery,false,operation);const Record* record=nullptr;const startup_ui::Entry* entry=nullptr;const ScopeReview* owned=nullptr;bool restore=recovery!=nullptr;
 if(requested){const auto id=std::get_if<RegistryId>(&requested->expected.id);if(!id)return refused(ERROR_NOT_SUPPORTED,L"This action owner currently handles Run and RunOnce registry entries.");owned=&frame->scopes[id->hive==Hive::User?0:1];const auto key=startup_ui::identityKey(requested->expected.id);const auto found=frame->entries.find(key);if(found==frame->entries.end()||!sameSnapshot(found->second.snapshot,requested->expected)||!requested->requiresDurableRecovery)return refused(ERROR_REVISION_MISMATCH,L"The entry does not match the retained review.");entry=&found->second;if(!safe(entry->safety)||startup_core::plan(requested->expected,requested->action,requested->intended,entry->safety).decision!=Decision::Reviewable)return refused(ERROR_ACCESS_DENIED,L"The reviewed action or source safety is not eligible.");if(requested->action==Action::Enable){const auto disabled=frame->disabled.find(key);if(disabled==frame->disabled.end()||!owned->store)return refused(ERROR_ACCESS_DENIED,L"Enable requires the entry's owned recovery record.");for(const auto& candidate:owned->store->ledger.records)if(candidate.id==disabled->second)record=&candidate;restore=true;}}
 else if(recovery){if(recovery->review!=frame->id||(recovery->source!=16&&recovery->source!=17))return refused(ERROR_REVISION_MISMATCH,L"The recovery selection is from another review.");owned=&frame->scopes[recovery->source==16?0:1];if(!owned->store||recovery->revision!=owned->store->ledger.generation)return refused(ERROR_REVISION_MISMATCH,L"The reviewed recovery revision changed.");for(const auto& candidate:owned->store->ledger.records)if(candidate.id==recovery->token)record=&candidate;if(!record||!std::holds_alternative<RegistryId>(record->plan.expected.id))return refused(ERROR_NOT_SUPPORTED,L"This recovery record does not belong to the registry action owner.");}
 if(!owned||!owned->checked||(restore&&!record))return refused(ERROR_ACCESS_DENIED,L"No checked recovery authority is available.");startup_registry_actions::Context current;const auto resolved=resolve_?resolve_(owned->context.policy.scope,current):startup_recovery::Result{false,ERROR_NOT_SUPPORTED,"No resolver"};if(!resolved.ok)return refused(resolved.code,L"The current recovery context could not be verified.");if(!sameContext(current,owned->context))return refused(ERROR_REVISION_MISMATCH,L"The owner, machine or recovery location changed after review.");const auto& source=restore?record->plan.expected:requested->expected;const auto image=frame->images.find(startup_ui::identityKey(source.id));const auto recoveryImage=recovery?frame->recoveryImages.find({recovery->source,recovery->token}):frame->recoveryImages.end();const auto* proof=recovery?(recoveryImage!=frame->recoveryImages.end()?&recoveryImage->second:nullptr):(image!=frame->images.end()?&image->second:nullptr);const bool imageReviewed=proof&&proof->reviewSource&&sameImageSource(*proof->reviewSource,source);const auto inspection=inspect_?inspect_(source,imageReviewed?InspectionKind::Image:InspectionKind::Inventory,cancelled):Inspection{};const auto safety=inspection.safety;if(imageReviewed&&proof->facts){if(!inspection.facts||!(inspection.facts->identity==proof->facts->identity))return refused(ERROR_REVISION_MISMATCH,L"The inspected image changed after review.");}if(!safe(safety))return refused(ERROR_ACCESS_DENIED,L"Current source safety is unknown or protected; no source change was requested.");if(cancelled())return refused(ERROR_CANCELLED,L"Cancelled before preparing recovery.");StoreSnapshot reviewed;const auto loaded=store(*owned,reviewed);if(!loaded.ok)return refused(loaded.code,L"The retained recovery store could not be prepared; refresh before retrying.");const auto commit=[operation]{return !operation||operation->beginCommit();};startup_registry_actions::Result changed;
 if(restore){if(!actions_.undo)return refused(ERROR_NOT_SUPPORTED,L"The restore backend is unavailable.");changed=actions_.undo(current,reviewed,record->id,now(),true,safety,cancelled,commit);}else{if(!actions_.apply)return refused(ERROR_NOT_SUPPORTED,L"The action backend is unavailable.");startup_registry_actions::Request request;request.plan=*requested;request.safety=safety;request.time=now();request.confirmed=true;const auto status=BCryptGenRandom(nullptr,request.record.data(),static_cast<ULONG>(request.record.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG);if(status<0||request.record==Id{})return refused(ERROR_GEN_FAILURE,L"A unique recovery identity could not be created.");changed=actions_.apply(current,reviewed,request,cancelled,commit);}auto outcome=result(changed);try{outcome.refreshed=read(std::make_shared<startup_ui::Operation>());}catch(...){outcome.detail+=L"\r\nRefresh failed after the reported outcome. Refresh manually before another action.";}return outcome;
}
startup_ui::Result Coordinator::apply(const ReviewPlan& plan,std::uint64_t review,const std::shared_ptr<startup_ui::Operation>& operation){std::shared_ptr<const Frame> frame;{std::lock_guard<std::mutex> lock(mutex_);frame=frame_;}if(!frame||!review||review!=frame->id)return refused(ERROR_REVISION_MISMATCH,L"The displayed entry review is stale. Refresh before retrying.");return change(frame,&plan,nullptr,operation);}
startup_ui::Result Coordinator::undo(const startup_ui::Recovery& recovery,const std::shared_ptr<startup_ui::Operation>& operation){std::shared_ptr<const Frame> frame;{std::lock_guard<std::mutex> lock(mutex_);frame=frame_;}return change(frame,nullptr,&recovery,operation);}

startup_ui::Result Coordinator::reconcile(const startup_ui::Recovery& selected,const std::shared_ptr<startup_ui::Operation>& operation){
 std::shared_ptr<const Frame> frame;{std::lock_guard<std::mutex> lock(mutex_);frame=frame_;}
 if(!frame||selected.review!=frame->id||(selected.source!=16&&selected.source!=17))return refused(ERROR_REVISION_MISMATCH,L"Refresh before rechecking this recovery record.");
 if(selected.targetKind==3)return changeService(*frame,nullptr,&selected,true,operation);
 if(selected.targetKind==2)return changeTask(*frame,nullptr,&selected,true,operation);
 if(selected.targetKind==1)return changeFolder(*frame,nullptr,&selected,true,operation);
 const auto& scope=frame->scopes[selected.source==16?0:1];
 if(!scope.checked||!scope.store||selected.revision!=scope.store->ledger.generation)return refused(ERROR_REVISION_MISMATCH,L"The protected recovery revision changed.");
 const auto record=std::find_if(scope.store->ledger.records.begin(),scope.store->ledger.records.end(),[&](const Record& value){return value.id==selected.token;});
 if(record==scope.store->ledger.records.end()||!std::holds_alternative<RegistryId>(record->plan.expected.id))return refused(ERROR_NOT_SUPPORTED,L"This recheck handles registry records.");
 startup_registry_actions::Context current;
 const auto resolved=resolve_?resolve_(scope.context.policy.scope,current):startup_recovery::Result{false,ERROR_NOT_SUPPORTED,"No resolver"};
 if(!resolved.ok)return refused(resolved.code,L"The recovery context could not be checked.");
 if(!sameContext(current,scope.context))return refused(ERROR_REVISION_MISMATCH,L"The recovery owner or location changed after review.");
 if(!actions_.reconcile)return refused(ERROR_NOT_SUPPORTED,L"Recovery rechecking is unavailable.");
 const auto cancelled=[&]{return operation&&operation->cancelled();};
 if(cancelled())return refused(ERROR_CANCELLED,L"Recovery recheck cancelled before updating history.");
 const auto commit=[&]{return !operation||operation->beginCommit();};
 const auto changed=actions_.reconcile(current,*scope.store,selected.token,now(),true,cancelled,commit);
 auto outcome=result(changed);
 if(changed.ledgerError||changed.cleanupError||changed.outcome==startup_registry_actions::Outcome::ChangedUnverified)outcome.outcome=startup_ui::Outcome::Failed;
 else if(changed.code==ERROR_REVISION_MISMATCH)outcome.outcome=startup_ui::Outcome::Conflict;
 if(changed.cancelled)return outcome;
 try{outcome.refreshed=read(std::make_shared<startup_ui::Operation>());}catch(...){outcome.detail+=L"\r\nRefresh failed after rechecking. Refresh manually before another action.";}
 return outcome;
}

startup_ui::Result Coordinator::changeFolder(const Frame& frame,const ReviewPlan* requested,
 const startup_ui::Recovery* recovery,bool recheck,const std::shared_ptr<startup_ui::Operation>& operation){
 using startup_folders::Change;
 using startup_folders::ChangeOutcome;
 const auto cancelled=[&]{return operation&&operation->cancelled();};
 if(cancelled())return refused(ERROR_CANCELLED,L"Startup folder action cancelled.");
 Change change=recheck?Change::Recheck:recovery?Change::Restore:Change::Disable;
 Id token{};
 std::size_t index=0;
 if(requested){
  const auto& id=std::get<FolderId>(requested->expected.id);
  index=id.common?1:0;
  const auto key=startup_ui::identityKey(id);
  const auto entry=frame.entries.find(key);
  if(entry==frame.entries.end()||!sameSnapshot(entry->second.snapshot,requested->expected)||
     startup_core::plan(requested->expected,requested->action,requested->intended,entry->second.safety).decision!=Decision::Reviewable)
   return refused(ERROR_REVISION_MISMATCH,L"The Startup folder entry changed after review.");
  if(requested->action==Action::Enable){
   const auto disabled=frame.disabled.find(key);
   if(disabled==frame.disabled.end())return refused(ERROR_ACCESS_DENIED,L"Enable requires the original recovery record.");
   token=disabled->second;change=Change::Restore;
  }else if(BCryptGenRandom(nullptr,token.data(),static_cast<ULONG>(token.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0||token==Id{})
   return refused(ERROR_GEN_FAILURE,L"Cannot create a Startup recovery identity.");
 }else{
  if(!recovery||recovery->review!=frame.id||(recovery->source!=16&&recovery->source!=17))
   return refused(ERROR_REVISION_MISMATCH,L"Refresh Startup history before changing this record.");
  index=recovery->source==16?0:1;
  token=recovery->token;
 }
 const auto& scope=frame.scopes[index];
 if(!scope.checked)return refused(ERROR_ACCESS_DENIED,L"Startup folder recovery could not be checked.");
 if(change!=Change::Disable&&(!scope.store||(recovery&&recovery->revision!=scope.store->ledger.generation)))
  return refused(ERROR_REVISION_MISMATCH,L"The Startup folder recovery revision changed.");
 startup_registry_actions::Context context;
 const auto resolved=resolve_?resolve_(scope.context.policy.scope,context):startup_recovery::Result{false,ERROR_NOT_SUPPORTED,"No resolver"};
 if(!resolved.ok)return refused(resolved.code,L"Cannot verify the Startup folder recovery context.");
 if(!sameContext(context,scope.context)||context.policy.startupFolders!=scope.context.policy.startupFolders)
  return refused(ERROR_REVISION_MISMATCH,L"The Startup folder or recovery location changed after review.");
 StoreSnapshot reviewed;
 const auto loaded=store(scope,reviewed);
 if(!loaded.ok)return refused(loaded.code,L"Cannot open the reviewed Startup folder recovery store.");
 startup_folders::ChangeResult changed;
 {
  WriterLease writer(context.policy,context.directory,context.waitMilliseconds);
  const auto opened=writer.open(reviewed);
  if(!opened.ok)return refused(opened.code,L"Cannot lock the reviewed Startup folder history.");
  changed=startup_folders::changeEntry(writer,change,token,now(),change==Change::Disable?requested:nullptr,cancelled,
    [operation]{return !operation||operation->beginCommit();});
  const auto closed=writer.writer.close();
  if(!closed.ok)changed={ChangeOutcome::Unverified,closed.code,"Startup recovery lock close failed"};
 }
 using Outcome=startup_ui::Outcome;
 auto outcome=changed.error==ERROR_ACCESS_DENIED||changed.error==ERROR_PRIVILEGE_NOT_HELD?Outcome::Denied:Outcome::Failed;
 switch(changed.outcome){
 case ChangeOutcome::Moved:outcome=Outcome::AppliedVerified;break;
 case ChangeOutcome::Recorded:outcome=Outcome::NoChange;break;
 case ChangeOutcome::Cancelled:outcome=Outcome::CancelledBeforeWrite;break;
 case ChangeOutcome::Conflict:outcome=Outcome::Conflict;break;
 case ChangeOutcome::Unverified:outcome=Outcome::ChangedUnverified;break;
 default:break;
 }
 const std::string message=changed.detail?changed.detail:"Startup folder action finished.";
 startup_ui::Result result{outcome,std::wstring(message.begin(),message.end()),{}};
 if(changed.error)result.detail+=L"\r\nWindows error: "+std::to_wstring(changed.error);
 try{result.refreshed=read(std::make_shared<startup_ui::Operation>());}catch(...){
  result.detail+=L"\r\nRefresh failed. Refresh manually before another action.";
 }
 return result;
}

startup_ui::Result Coordinator::changeTask(const Frame& frame,const ReviewPlan* requested,
 const startup_ui::Recovery* recovery,bool recheck,const std::shared_ptr<startup_ui::Operation>& operation){
 using startup_folders::Cancel;
 using startup_tasks::RecoveryAction;
 using startup_tasks::ToggleOutcome;
 const Cancel cancelled=[&]{return operation&&operation->cancelled();};
 if(cancelled())return refused(ERROR_CANCELLED,L"Scheduled task action cancelled.");
 const auto& scope=frame.scopes[1];
 if(!scope.checked)return refused(ERROR_ACCESS_DENIED,L"Machine recovery history is unavailable.");
 const auto action=requested?RecoveryAction::Apply:recheck?RecoveryAction::Recheck:RecoveryAction::Restore;
 Id token{};
 if(requested){
  const auto entry=frame.entries.find(startup_ui::identityKey(requested->expected.id));
  if(entry==frame.entries.end()||!sameSnapshot(entry->second.snapshot,requested->expected)||
     (requested->action!=Action::Enable&&requested->action!=Action::Disable)||
     startup_core::plan(requested->expected,requested->action,requested->intended,entry->second.safety).decision!=Decision::Reviewable)
   return refused(ERROR_REVISION_MISMATCH,L"The scheduled task change does not match the reviewed entry.");
  if(BCryptGenRandom(nullptr,token.data(),static_cast<ULONG>(token.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0||token==Id{})
   return refused(ERROR_GEN_FAILURE,L"Cannot create a scheduled task recovery identity.");
 }else{
  if(!recovery||recovery->review!=frame.id||recovery->source!=17||
     !scope.store||recovery->revision!=scope.store->ledger.generation)
   return refused(ERROR_REVISION_MISMATCH,L"Refresh scheduled task history before using this record.");
  token=recovery->token;
 }
 startup_registry_actions::Context context;
 const auto resolved=resolve_?resolve_(Scope::Machine,context):startup_recovery::Result{false,ERROR_NOT_SUPPORTED,"No resolver"};
 if(!resolved.ok)return refused(resolved.code,L"Cannot verify machine recovery ownership.");
 if(!sameContext(context,scope.context)||context.policy.localLogonTasks!=scope.context.policy.localLogonTasks||
    context.policy.taskPaths!=scope.context.policy.taskPaths)
  return refused(ERROR_REVISION_MISMATCH,L"The scheduled task recovery policy changed after review.");
 StoreSnapshot reviewed;
 const auto loaded=store(scope,reviewed);
 if(!loaded.ok)return refused(loaded.code,L"Cannot open machine recovery history.");
 startup_tasks::ToggleResult changed;
 {
  WriterLease writer(context.policy,context.directory,context.waitMilliseconds);
  const auto opened=writer.open(reviewed);
  if(!opened.ok)return refused(opened.code,L"Cannot lock the reviewed scheduled task history.");
  changed=startup_tasks::changeTask(writer,action,token,now(),requested,cancelled,
    [operation]{return !operation||operation->beginCommit();});
  const auto closed=writer.writer.close();
  if(!closed.ok){
   changed.outcome=changed.attempted?ToggleOutcome::Unverified:ToggleOutcome::Refused;
   changed.error={static_cast<DWORD>(HRESULT_FROM_WIN32(closed.code)),startup_tasks::ErrorKind::HResult};
  }
 }
 using Outcome=startup_ui::Outcome;
 auto outcome=changed.error.code==static_cast<DWORD>(E_ACCESSDENIED)?Outcome::Denied:Outcome::Failed;
 std::wstring detail=L"Scheduled task action could not be completed.";
 switch(changed.outcome){
 case ToggleOutcome::Verified:outcome=Outcome::AppliedVerified;detail=L"Windows confirmed the scheduled task state.";break;
 case ToggleOutcome::Unchanged:
  if(!changed.error.code){outcome=Outcome::NoChange;detail=recheck?L"Scheduled task history checked.":L"The scheduled task is already in the requested state.";}
  break;
 case ToggleOutcome::Cancelled:outcome=Outcome::CancelledBeforeWrite;detail=L"Scheduled task action cancelled.";break;
 case ToggleOutcome::Conflict:outcome=Outcome::Conflict;detail=L"The scheduled task no longer matches the reviewed state.";break;
 case ToggleOutcome::Unverified:outcome=Outcome::ChangedUnverified;detail=L"Recheck the scheduled task history before retrying.";break;
 default:break;
 }
 if(changed.error.code){
  wchar_t code[16]{};
  swprintf_s(code,L"0x%08lX",static_cast<unsigned long>(changed.error.code));
  detail+=L"\r\nWindows status: "+std::wstring(code);
 }
 startup_ui::Result result{outcome,std::move(detail),{}};
 try{result.refreshed=read(std::make_shared<startup_ui::Operation>());}catch(...){
  result.detail+=L"\r\nRefresh failed. Refresh manually before another action.";
 }
 return result;
}

startup_ui::Result Coordinator::changeService(const Frame& frame,const ReviewPlan* requested,
 const startup_ui::Recovery* recovery,bool recheck,const std::shared_ptr<startup_ui::Operation>& operation){
 using startup_services::RecoveryAction;
 using startup_services::StartupOutcome;
 const startup_services::Cancel cancelled=[&]{return operation&&operation->cancelled();};
 if(cancelled())return refused(ERROR_CANCELLED,L"Service action cancelled.");
 const auto& scope=frame.scopes[1];
 if(!scope.checked)return refused(ERROR_ACCESS_DENIED,L"Machine recovery history is unavailable.");
 auto action=requested?RecoveryAction::Apply:recheck?RecoveryAction::Recheck:RecoveryAction::Restore;
 Id token{};
 const Snapshot* expected=nullptr;
 if(requested){
  const auto key=startup_ui::identityKey(requested->expected.id);
  const auto entry=frame.entries.find(key);
  if(entry==frame.entries.end()||!sameSnapshot(entry->second.snapshot,requested->expected)||
     startup_core::plan(requested->expected,requested->action,requested->intended,entry->second.safety).decision!=Decision::Reviewable)
   return refused(ERROR_REVISION_MISMATCH,L"The service change does not match the reviewed entry.");
  expected=&entry->second.snapshot;
  if(requested->action==Action::Enable){
   const auto disabled=frame.disabled.find(key);
   if(disabled==frame.disabled.end()||!entry->second.restore||!(*entry->second.restore==requested->intended))
    return refused(ERROR_ACCESS_DENIED,L"Enable requires a matching recovery record. You can choose a startup type explicitly.");
   token=disabled->second;action=RecoveryAction::Restore;
  }else if(BCryptGenRandom(nullptr,token.data(),static_cast<ULONG>(token.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0||token==Id{})
   return refused(ERROR_GEN_FAILURE,L"Cannot create a service recovery identity.");
 }else{
  if(!recovery||recovery->review!=frame.id||recovery->source!=17||
     !scope.store||recovery->revision!=scope.store->ledger.generation)
   return refused(ERROR_REVISION_MISMATCH,L"Refresh service history before using this record.");
  token=recovery->token;
 }
 if(action!=RecoveryAction::Apply){
  if(!scope.store)return refused(ERROR_REVISION_MISMATCH,L"The service recovery record is unavailable.");
  const auto& records=scope.store->ledger.records;
  const auto record=std::find_if(records.begin(),records.end(),[&](const Record& item){return item.id==token;});
  if(record==records.end()||!std::holds_alternative<ServiceId>(record->plan.expected.id))
   return refused(ERROR_REVISION_MISMATCH,L"The service recovery record changed.");
  if(action==RecoveryAction::Restore){
   if(!record->after||(expected&&!sameSnapshot(*expected,*record->after)))
    return refused(ERROR_REVISION_MISMATCH,L"Recheck the service recovery record before restoring.");
   expected=&*record->after;
  }
 }
 const Inspection* proof=nullptr;
 if(!recheck){
  if(recovery){
   const auto found=frame.recoveryImages.find({recovery->source,recovery->token});
   if(found!=frame.recoveryImages.end())proof=&found->second;
  }else if(expected){
   const auto found=frame.images.find(startup_ui::identityKey(expected->id));
   if(found!=frame.images.end())proof=&found->second;
  }
  if(!expected||!proof)return refused(ERROR_ACCESS_DENIED,L"Verify the selected service before changing it.");
  if(!proof->reviewSource||!sameSnapshot(*proof->reviewSource,*expected)||
     (recovery&&(!proof->reviewRecord||*proof->reviewRecord!=recovery->token))||(!recovery&&proof->reviewRecord)||
     !proof->image||!proof->serviceHost||!proof->facts||!safe(proof->safety)||
     !proof->safety.ordinaryService||!proof->safety.verifiedNonMicrosoft)
   return refused(ERROR_ACCESS_DENIED,L"The selected service verification is missing or stale.");
 }
 startup_registry_actions::Context context;
 const auto resolved=resolve_?resolve_(Scope::Machine,context):startup_recovery::Result{false,ERROR_NOT_SUPPORTED,"No resolver"};
 if(!resolved.ok)return refused(resolved.code,L"Cannot verify machine recovery ownership.");
 if(!sameContext(context,scope.context)||context.policy.localServices!=scope.context.policy.localServices||
    context.policy.serviceKeys!=scope.context.policy.serviceKeys)
  return refused(ERROR_REVISION_MISMATCH,L"The service recovery policy changed after review.");
 StoreSnapshot reviewed;
 const auto loaded=store(scope,reviewed);
 if(!loaded.ok)return refused(loaded.code,L"Cannot open machine recovery history.");
 startup_services::StartupResult changed;
 {
  WriterLease writer(context.policy,context.directory,context.waitMilliseconds);
  const auto opened=writer.open(reviewed);
  if(!opened.ok)return refused(opened.code,L"Cannot lock the reviewed service history.");
  ServiceProof fresh;
  const auto authorize=[&](const startup_services::Entry& entry){
   if(!proof)return Safety{};
   fresh=verifyService(entry,cancelled);
   if(!fresh.payload||!fresh.executable||!fresh.facts||
      !(fresh.payload->identity==proof->image->identity)||!(fresh.executable->identity==proof->serviceHost->identity)||
      fresh.facts->sha256.value!=proof->facts->sha256.value)return Safety{};
   return fresh.safety;
  };
  changed=startup_services::changeService(writer,action,token,now(),
    action==RecoveryAction::Apply?requested:nullptr,authorize,
    [operation]{return !operation||operation->beginCommit();},cancelled);
  const auto closed=writer.writer.close();
  if(!closed.ok){
   changed.outcome=changed.attempted?StartupOutcome::Unverified:StartupOutcome::Refused;
   changed.error=closed.code;
  }
 }
 using Outcome=startup_ui::Outcome;
 auto outcome=changed.error==ERROR_ACCESS_DENIED?Outcome::Denied:Outcome::Failed;
 std::wstring detail=L"Service startup settings could not be changed.";
 switch(changed.outcome){
 case StartupOutcome::Verified:outcome=Outcome::AppliedVerified;detail=L"Windows confirmed the service startup settings.";break;
 case StartupOutcome::Unchanged:
  if(!changed.error){outcome=Outcome::NoChange;detail=recheck?L"Service history checked.":L"The service already has those startup settings.";}
  break;
 case StartupOutcome::Cancelled:outcome=Outcome::CancelledBeforeWrite;detail=L"Service startup change cancelled.";break;
 case StartupOutcome::Conflict:outcome=Outcome::Conflict;detail=L"The service no longer matches the reviewed state.";break;
 case StartupOutcome::Partial:outcome=Outcome::Partial;detail=L"Only part of the startup change succeeded. Review service history.";break;
 case StartupOutcome::Unverified:outcome=Outcome::ChangedUnverified;detail=L"Recheck the service history before retrying.";break;
 default:break;
 }
 if(changed.error)detail+=L"\r\nWindows error: "+std::to_wstring(changed.error);
 startup_ui::Result result{outcome,std::move(detail),{}};
 try{result.refreshed=read(std::make_shared<startup_ui::Operation>());}catch(...){
  result.detail+=L"\r\nRefresh failed. Refresh manually before another action.";
 }
 return result;
}
}
namespace startup_owner {
startup_ui::Result Coordinator::add(const startup_ui::NewItem& item,const std::shared_ptr<startup_ui::Operation>& operation){
 const auto cancelled=[&]{return operation&&operation->cancelled();};std::shared_ptr<const Frame> frame;{std::lock_guard<std::mutex> lock(mutex_);frame=frame_;}
 if(cancelled())return refused(ERROR_CANCELLED,L"Cancelled before adding the item.");
 if(!frame)return refused(ERROR_REVISION_MISMATCH,L"Refresh before adding an item.");
 const auto& owned=frame->scopes[item.allUsers?1:0];if(!owned.checked)return refused(ERROR_ACCESS_DENIED,L"No checked undo history is available for this choice.");
 startup_registry_actions::Context current;const auto resolved=resolve_?resolve_(owned.context.policy.scope,current):startup_recovery::Result{false,ERROR_NOT_SUPPORTED,"No resolver"};if(!resolved.ok)return refused(resolved.code,L"The current undo history location could not be verified.");
 if(!sameContext(current,owned.context))return refused(ERROR_REVISION_MISMATCH,L"The owner, machine or undo history location changed after the list was read.");
 if(!actions_.add)return refused(ERROR_NOT_SUPPORTED,L"Adding items is unavailable.");
 StoreSnapshot reviewed;const auto loaded=store(owned,reviewed);if(!loaded.ok)return refused(loaded.code,L"The undo history could not be prepared; refresh before retrying.");
 SYSTEM_INFO system{};GetNativeSystemInfo(&system);
 startup_registry_actions::AddRequest request;request.id=RegistryId{current.policy.machine,u"Software\\Microsoft\\Windows\\CurrentVersion\\Run",std::u16string(item.name.begin(),item.name.end()),item.allUsers?Hive::Machine:Hive::User,system.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_INTEL?View::Native32:View::Native64};
 request.program=item.program;request.arguments=item.arguments;request.time=now();request.confirmed=true;
 const auto status=BCryptGenRandom(nullptr,request.record.data(),static_cast<ULONG>(request.record.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG);if(status<0||request.record==Id{})return refused(ERROR_GEN_FAILURE,L"A unique undo record could not be created.");
 const auto commit=[operation]{return !operation||operation->beginCommit();};
 auto outcome=result(actions_.add(current,reviewed,request,cancelled,commit,{}));
 try{outcome.refreshed=read(std::make_shared<startup_ui::Operation>());}catch(...){outcome.detail+=L"\r\nRefresh failed after the reported outcome. Refresh manually before another change.";}
 return outcome;}
}
