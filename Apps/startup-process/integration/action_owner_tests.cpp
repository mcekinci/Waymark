#include "startup_action_owner.hpp"
#include <cassert>
#include <filesystem>
#include <iostream>
namespace fake {
using namespace startup_core;using namespace startup_recovery;using namespace startup_registry_actions;
bool present=true,protectedImage=false,changedContext=false,cleanupFailure=false;unsigned applies=0,undos=0;std::shared_ptr<startup_ui::Operation> cancelAtCommit;Context context;
RegistryState raw(){return {present,REG_SZ,{65,0,0,0}};}
startup_registry::Result inventory(startup_registry::Source source,const Cancel&){startup_registry::Result out;out.source=source;out.state=State::Empty;if(present&&source.hive==Hive::User&&source.view==View::Native64&&source.location==startup_registry::Location::Run){startup_registry::Entry entry;entry.snapshot={RegistryId{u"",u"Software\\Microsoft\\Windows\\CurrentVersion\\Run",u"Owned fixture",Hive::User,View::Native64},raw(),State::Known,{}};entry.rawComplete=true;entry.command=u"C:\\Synthetic\\fixture.exe";out.entries.push_back(entry);out.state=State::Known;}return out;}
startup_recovery::Result resolve(Scope scope,Context& out){if(scope==Scope::Machine)return {false,ERROR_ACCESS_DENIED,"Synthetic unavailable machine scope"};out=context;if(changedContext)out.policy.machine=u"another-machine";return {true,0,nullptr};}
bool metadata=false;std::uint64_t imageRevision=1;
startup_owner::Inspection inspect(const Snapshot&,startup_owner::InspectionKind kind,const Cancel&){startup_owner::Inspection out;out.safety={State::Known};out.safety.protectedTarget=protectedImage;if(metadata&&kind==startup_owner::InspectionKind::Image){image_metadata::Facts facts;facts.state=State::Known;facts.identity.size=imageRevision;facts.path=L"C:\\Synthetic\\fixture.exe";facts.machine={State::Known,IMAGE_FILE_MACHINE_AMD64,0};facts.company={State::Known,L"Inspected company",0};facts.sha256={State::Known,L"012345",0};out.facts=facts;out.image=std::make_shared<image_metadata::Lease>();out.detail=L"Synthetic image observation";}return out;}
startup_registry_actions::Result apply(const Context& c,const StoreSnapshot& reviewed,const Request& request,const Cancel&,const CommitGate& commit){++applies;startup_registry_actions::Result out;out.record=request.record;assert(request.confirmed&&request.record!=Id{}&&request.time&&request.safety.assessment==State::Known);Store store(c.directory,c.policy);Ledger pending=reviewed.ledger;Record record;record.id=request.record;record.created=record.updated=request.time;record.plan=request.plan;pending.records.push_back(record);++pending.generation;StoreSnapshot prepared;auto saved=store.save(reviewed,pending,prepared);if(!saved.ok){out.outcome=Outcome::Conflict;out.code=saved.code;return out;}if(cancelAtCommit)cancelAtCommit->cancel();const bool allowed=commit();auto final=prepared.ledger;auto& changed=final.records.back();++final.generation;if(allowed){present=false;out.writeAttempted=out.flushVerified=true;out.outcome=Outcome::AppliedVerified;changed.stage=Stage::AppliedVerified;changed.after=request.plan.expected;changed.after->raw=request.plan.intended;}else{out.cancelled=true;out.code=ERROR_CANCELLED;changed.stage=Stage::NotApplied;changed.error=ERROR_CANCELLED;}StoreSnapshot completed;assert(store.save(prepared,final,completed).ok);if(cleanupFailure)out.cleanupError=ERROR_INVALID_HANDLE;return out;}
startup_registry_actions::Result undo(const Context& c,const StoreSnapshot& reviewed,const Id& id,std::uint64_t time,bool confirmed,const Safety& safety,const Cancel&,const CommitGate& commit){++undos;assert(confirmed&&time&&safety.assessment==State::Known);Store store(c.directory,c.policy);auto pending=reviewed.ledger;auto selected=std::find_if(pending.records.begin(),pending.records.end(),[&](const Record& record){return record.id==id;});assert(selected!=pending.records.end());selected->stage=Stage::UndoPrepared;++pending.generation;StoreSnapshot prepared;assert(store.save(reviewed,pending,prepared).ok);startup_registry_actions::Result out;assert(commit());present=true;out.outcome=Outcome::AppliedVerified;out.writeAttempted=out.flushVerified=true;auto final=prepared.ledger;for(auto& record:final.records)if(record.id==id)record.stage=Stage::Undone;++final.generation;StoreSnapshot completed;assert(store.save(prepared,final,completed).ok);return out;}
unsigned rechecks=0;
startup_registry_actions::Result reconcile(const Context& c,const StoreSnapshot& reviewed,const Id& id,std::uint64_t time,bool confirmed,const Cancel& cancel,const CommitGate& commit){
 assert(!cancel());++rechecks;assert(confirmed&&time&&present);
 Store store(c.directory,c.policy);auto next=reviewed.ledger;
 auto selected=std::find_if(next.records.begin(),next.records.end(),[&](const Record& record){return record.id==id;});
 assert(selected!=next.records.end()&&selected->stage==Stage::Prepared);
 assert(commit());selected->stage=Stage::NotApplied;++next.generation;
 StoreSnapshot updated;const auto saved=store.save(reviewed,next,updated);
 startup_registry_actions::Result out;out.outcome=saved.ok?Outcome::NoChange:Outcome::NotAttempted;out.code=saved.code;return out;
}
}
int wmain(int argc,wchar_t** argv){using namespace startup_core;using namespace startup_owner;using startup_ui::Outcome;wchar_t temp[MAX_PATH]{},name[MAX_PATH]{};assert(argc<=2);if(argc==1)assert(GetTempPathW(MAX_PATH,temp));assert(GetTempFileNameW(argc==2?argv[1]:temp,L"wma",0,name));assert(DeleteFileW(name)&&CreateDirectoryW(name,nullptr));HANDLE raw=nullptr;assert(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&raw));startup_recovery::storage::Handle token(raw);DWORD bytes=0;GetTokenInformation(raw,TokenUser,nullptr,0,&bytes);std::vector<BYTE> info(bytes);assert(GetTokenInformation(raw,TokenUser,info.data(),bytes,&bytes));auto sid=reinterpret_cast<TOKEN_USER*>(info.data())->User.Sid;Bytes owner(static_cast<const BYTE*>(sid),static_cast<const BYTE*>(sid)+GetLengthSid(sid));assert(context(Scope::User,owner,L"12345678-90AB-CDEF-1234-567890ABCDEF",name,fake::context).ok);startup_sources::Readers readers;readers.registry=fake::inventory;Coordinator coordinator(readers,fake::inspect,fake::resolve,{fake::apply,fake::undo,nullptr});auto inventory=coordinator.read(std::make_shared<startup_ui::Operation>());assert(inventory.entries.size()==1&&inventory.sources.back().state==State::Denied&&GetFileAttributesW(fake::context.directory.c_str())==INVALID_FILE_ATTRIBUTES);if(inventory.sources[15].state!=State::Empty)std::wcerr<<inventory.sources[15].detail<<L" ("<<inventory.sources[15].error<<L")\n";auto entry=inventory.entries[0];auto planned=[&](Action action,const startup_ui::Entry& row){auto intended=std::get<RegistryState>(row.snapshot.raw);intended.present=action==Action::Enable;auto result=startup_core::plan(row.snapshot,action,intended,row.safety);assert(result.plan);return *result.plan;};auto plan=planned(Action::Disable,entry);
 auto result=coordinator.apply(plan,entry.review+1,std::make_shared<startup_ui::Operation>());assert(result.outcome==Outcome::Conflict&&!fake::applies);fake::protectedImage=true;result=coordinator.apply(plan,entry.review,std::make_shared<startup_ui::Operation>());assert(result.outcome==Outcome::Denied&&!fake::applies&&GetFileAttributesW(fake::context.directory.c_str())==INVALID_FILE_ATTRIBUTES);fake::protectedImage=false;fake::changedContext=true;result=coordinator.apply(plan,entry.review,std::make_shared<startup_ui::Operation>());assert(result.outcome==Outcome::Conflict&&!fake::applies);fake::changedContext=false;
 auto operation=std::make_shared<startup_ui::Operation>();result=coordinator.apply(plan,entry.review,operation);assert(result.outcome==Outcome::AppliedVerified&&operation->phase==startup_ui::Phase::Committing&&fake::applies==1&&!fake::present&&result.refreshed&&result.refreshed->entries.size()==1);inventory=*result.refreshed;assert(!std::get<RegistryState>(inventory.entries[0].snapshot.raw).present&&inventory.recovery.size()==1);auto recovery=inventory.recovery[0];auto stale=recovery;++stale.review;result=coordinator.undo(stale,std::make_shared<startup_ui::Operation>());assert(result.outcome==Outcome::Conflict&&!fake::undos);result=coordinator.apply(plan,entry.review,std::make_shared<startup_ui::Operation>());assert(result.outcome==Outcome::Conflict&&fake::applies==1);result=coordinator.undo(recovery,std::make_shared<startup_ui::Operation>());assert(result.outcome==Outcome::AppliedVerified&&fake::undos==1&&fake::present&&result.refreshed->recovery[0].state==startup_ui::RecoveryState::Restored);
 inventory=*result.refreshed;entry=inventory.entries[0];plan=planned(Action::Disable,entry);result=coordinator.apply(plan,entry.review,std::make_shared<startup_ui::Operation>());assert(result.outcome==Outcome::AppliedVerified);inventory=*result.refreshed;entry=inventory.entries[0];plan=planned(Action::Enable,entry);const auto applies=fake::applies;result=coordinator.apply(plan,entry.review,std::make_shared<startup_ui::Operation>());assert(result.outcome==Outcome::AppliedVerified&&fake::applies==applies&&fake::undos==2&&fake::present);
 inventory=*result.refreshed;entry=inventory.entries[0];plan=planned(Action::Disable,entry);startup_recovery::Store external(fake::context.directory,fake::context.policy);startup_recovery::StoreSnapshot current,prepared,updated;assert(external.load(current).ok);auto newer=current.ledger;auto foreign=newer.records.back();foreign.id[15]^=127;foreign.stage=startup_recovery::Stage::Prepared;foreign.after.reset();foreign.error=0;newer.records.push_back(foreign);++newer.generation;assert(external.save(current,newer,prepared).ok);newer=prepared.ledger;newer.records.back().stage=startup_recovery::Stage::NotApplied;++newer.generation;assert(external.save(prepared,newer,updated).ok);result=coordinator.apply(plan,entry.review,std::make_shared<startup_ui::Operation>());assert(result.outcome==Outcome::Conflict&&fake::present&&result.refreshed);inventory=*result.refreshed;entry=inventory.entries[0];plan=planned(Action::Disable,entry);fake::cancelAtCommit=std::make_shared<startup_ui::Operation>();result=coordinator.apply(plan,entry.review,fake::cancelAtCommit);assert(result.outcome==Outcome::CancelledBeforeWrite&&fake::present&&result.refreshed);fake::cancelAtCommit.reset();inventory=*result.refreshed;entry=inventory.entries[0];plan=planned(Action::Disable,entry);fake::cleanupFailure=true;result=coordinator.apply(plan,entry.review,std::make_shared<startup_ui::Operation>());assert(result.outcome==Outcome::ChangedUnverified&&!fake::present&&result.detail.find(L"Cleanup error")!=std::wstring::npos);fake::present=true;fake::context.directory+=L"-incomplete";auto incompleteReaders=readers;incompleteReaders.registry=[](startup_registry::Source source,const startup_registry::Cancel& cancel){auto result=fake::inventory(source,cancel);for(auto& entry:result.entries)entry.rawComplete=false;return result;};Coordinator incomplete(incompleteReaders,fake::inspect,fake::resolve,{fake::apply,fake::undo,nullptr});const auto unproved=incomplete.read(std::make_shared<startup_ui::Operation>());assert(unproved.entries.size()==1&&unproved.entries[0].safety.assessment==State::Pending);fake::context.directory+=L"-inspection";fake::metadata=true;Coordinator inspected(readers,fake::inspect,fake::resolve,{fake::apply,fake::undo,nullptr});auto selected=inspected.read(std::make_shared<startup_ui::Operation>());auto staleEntry=selected.entries[0];selected=inspected.inspect(startup_ui::Selection{staleEntry},std::make_shared<startup_ui::Operation>());assert(selected.entries[0].company==L"Inspected company"&&selected.entries[0].review!=staleEntry.review&&selected.entries[0].inspection.find(L"Synthetic image")!=std::wstring::npos);bool rejected=false;try{inspected.inspect(startup_ui::Selection{staleEntry},std::make_shared<startup_ui::Operation>());}catch(...){rejected=true;}assert(rejected);auto changedPlan=planned(Action::Disable,selected.entries[0]);const auto beforeChange=fake::applies;++fake::imageRevision;auto changedImage=inspected.apply(changedPlan,selected.entries[0].review,std::make_shared<startup_ui::Operation>());assert(changedImage.outcome==Outcome::Conflict&&fake::applies==beforeChange);selected=inspected.inspect(startup_ui::Selection{selected.entries[0]},std::make_shared<startup_ui::Operation>());auto currentPlan=planned(Action::Disable,selected.entries[0]);fake::cleanupFailure=false;auto appliedImage=inspected.apply(currentPlan,selected.entries[0].review,std::make_shared<startup_ui::Operation>());assert(appliedImage.outcome==Outcome::AppliedVerified&&appliedImage.refreshed);auto historyImage=*appliedImage.refreshed;auto row=std::find_if(historyImage.recovery.begin(),historyImage.recovery.end(),[](const startup_ui::Recovery& item){return item.state==startup_ui::RecoveryState::Available;});assert(row!=historyImage.recovery.end()&&row->restoreReady);auto inspectedHistory=inspected.inspect(startup_ui::Selection{*row},std::make_shared<startup_ui::Operation>());assert(std::any_of(inspectedHistory.recovery.begin(),inspectedHistory.recovery.end(),[](const startup_ui::Recovery& item){return item.restoreReady&&item.inspection.find(L"Inspected company")!=std::wstring::npos;}));std::cout<<"PASS Startup action owner: retained scoped review, no-create read, confirmed first-store creation, stale/protected/foreign-context refusal, durable private history, disabled overlay, Apply/Undo/Enable identity, atomic cancel gate, actual-outcome cleanup diagnostics and refresh; registry mutation backend simulated, owned files retained\n";
 fake::present=true;fake::context.directory+=L"-recheck";
 Coordinator rechecked(readers,fake::inspect,fake::resolve,{fake::apply,fake::undo,fake::reconcile});
 auto initial=rechecked.read(std::make_shared<startup_ui::Operation>());
 auto applied=rechecked.apply(planned(Action::Disable,initial.entries[0]),initial.entries[0].review,std::make_shared<startup_ui::Operation>());
 assert(applied.outcome==Outcome::AppliedVerified);
 startup_recovery::Store journal(fake::context.directory,fake::context.policy);
 startup_recovery::StoreSnapshot before,pending;assert(journal.load(before).ok);
 auto interrupted=before.ledger;auto record=interrupted.records.back();record.id[15]^=127;record.stage=startup_recovery::Stage::Prepared;record.after.reset();interrupted.records.push_back(record);++interrupted.generation;assert(journal.save(before,interrupted,pending).ok);
 fake::present=true;
 const auto review=rechecked.read(std::make_shared<startup_ui::Operation>());
 const auto selectedRecord=std::find_if(review.recovery.begin(),review.recovery.end(),[&](const startup_ui::Recovery& item){return item.token==record.id;});
 assert(selectedRecord!=review.recovery.end()&&selectedRecord->state==startup_ui::RecoveryState::Incomplete&&!selectedRecord->restoreReady);
 auto invalid=*selectedRecord;++invalid.revision;
 assert(rechecked.reconcile(invalid,std::make_shared<startup_ui::Operation>()).outcome==Outcome::Conflict&&!fake::rechecks);
 invalid=*selectedRecord;invalid.token[12]^=127;
 assert(rechecked.reconcile(invalid,std::make_shared<startup_ui::Operation>()).outcome==Outcome::Failed&&!fake::rechecks);
 auto canceled=std::make_shared<startup_ui::Operation>();assert(canceled->cancel());
 assert(rechecked.reconcile(*selectedRecord,canceled).outcome==Outcome::CancelledBeforeWrite&&!fake::rechecks);
 auto committed=std::make_shared<startup_ui::Operation>();const auto checked=rechecked.reconcile(*selectedRecord,committed);
 assert(checked.outcome==Outcome::NoChange&&checked.refreshed&&fake::rechecks==1&&fake::present&&committed->phase==startup_ui::Phase::Committing);
 assert(std::any_of(checked.refreshed->recovery.begin(),checked.refreshed->recovery.end(),[&](const startup_ui::Recovery& item){return item.token==record.id&&item.state==startup_ui::RecoveryState::NotApplied;}));
 assert(rechecked.reconcile(*selectedRecord,std::make_shared<startup_ui::Operation>()).outcome==Outcome::Conflict&&fake::rechecks==1);
 std::cout<<"PASS Startup Recheck: exact token and revision, cancel before journal update, refreshed NotApplied without source write\n";

 fake::present=true;fake::context.directory=std::wstring(name)+L"\\shared-views";
 auto aliases=readers;
 aliases.registry=[](startup_registry::Source source,const startup_registry::Cancel& cancel){
  auto observed=fake::inventory({startup_core::Hive::User,startup_core::View::Native64,source.location},cancel);
  observed.source=source;
  for(auto& entry:observed.entries){
   auto& id=std::get<RegistryId>(entry.snapshot.id);id.view=source.view;id.hive=source.hive;
   if(source.hive==Hive::Machine&&source.view==View::Native64)std::get<RegistryState>(entry.snapshot.raw).bytes[0]='B';
  }
  return observed;
 };
 Coordinator sharedOwner(aliases,fake::inspect,fake::resolve,{fake::apply,fake::undo,nullptr});
 auto aliasFrame=sharedOwner.read(std::make_shared<startup_ui::Operation>());
 auto userRow=[](const startup_ui::Entry& row){return std::get<RegistryId>(row.snapshot.id).hive==Hive::User;};
 assert(aliasFrame.entries.size()==3&&std::count_if(aliasFrame.entries.begin(),aliasFrame.entries.end(),userRow)==1);
 auto physical=*std::find_if(aliasFrame.entries.begin(),aliasFrame.entries.end(),userRow);
 assert(std::get<RegistryId>(physical.snapshot.id).view==View::Native32);
 // Use the existing 64-bit-only provider to create a recovery record under that view.
 Coordinator owner64(readers,fake::inspect,fake::resolve,{fake::apply,fake::undo,nullptr});
 auto available64=owner64.read(std::make_shared<startup_ui::Operation>()).entries.front();
 assert(owner64.apply(planned(Action::Disable,available64),available64.review,std::make_shared<startup_ui::Operation>()).outcome==Outcome::AppliedVerified);
 fake::present=true; // an external value now conflicts with the 64-bit disable record
 aliasFrame=sharedOwner.read(std::make_shared<startup_ui::Operation>());
 assert(aliasFrame.entries.size()==3&&std::count_if(aliasFrame.entries.begin(),aliasFrame.entries.end(),userRow)==1);
 physical=*std::find_if(aliasFrame.entries.begin(),aliasFrame.entries.end(),userRow);
 assert(std::get<RegistryId>(physical.snapshot.id).view==View::Native64&&physical.safety.assessment==State::Pending&&aliasFrame.recovery.size()==1);
 const auto other=std::find_if(aliasFrame.entries.begin(),aliasFrame.entries.end(),[&](const auto& row){return !userRow(row);});
 // Prove that a second check preserves the first proof and that Apply still rechecks the file.
 fake::context.directory=std::wstring(name)+L"\\multi-inspection";
 Coordinator multi(aliases,fake::inspect,fake::resolve,{fake::apply,fake::undo,nullptr});
 auto multiFrame=multi.read(std::make_shared<startup_ui::Operation>());
 auto first=std::find_if(multiFrame.entries.begin(),multiFrame.entries.end(),userRow);
 multiFrame=multi.inspect(startup_ui::Selection{*first},std::make_shared<startup_ui::Operation>());
 auto another=*std::find_if(multiFrame.entries.begin(),multiFrame.entries.end(),[&](const auto& row){return row.source==other->source;});
 multiFrame=multi.inspect(startup_ui::Selection{another},std::make_shared<startup_ui::Operation>());
 first=std::find_if(multiFrame.entries.begin(),multiFrame.entries.end(),userRow);
 assert(first->safety.assessment==State::Known&&first->company==L"Inspected company");
 ++fake::imageRevision;
 assert(multi.apply(planned(Action::Disable,*first),first->review,std::make_shared<startup_ui::Operation>()).outcome==Outcome::Conflict);

 fake::context.directory=std::wstring(name)+L"\\folder-recovery";
 const auto fixtureFolder=std::wstring(name)+L"\\startup-fixture";
 const auto fixtureFile=fixtureFolder+L"\\test.lnk";
 assert(CreateDirectoryW(fixtureFolder.c_str(),nullptr));
 assert(CloseHandle(CreateFileW(fixtureFile.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)));
 fake::context.policy.startupFolders.emplace_back(fixtureFolder.begin(),fixtureFolder.end());
 startup_sources::Readers folderReaders;
 folderReaders.folders=[&](startup_folders::Scope scope,const startup_folders::Cancel& cancel){
  startup_folders::Result result;result.scope=scope;result.state=State::Empty;
  if(scope!=startup_folders::Scope::User)return result;
  startup_recovery::storage::Handle file(CreateFileW(fixtureFile.c_str(),GENERIC_READ|READ_CONTROL,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
  if(file.value==INVALID_HANDLE_VALUE){assert(GetLastError()==ERROR_FILE_NOT_FOUND);return result;}
  return startup_folders::inspectPinned(file.value,fixtureFile,scope,cancel);
 };
 Coordinator folderOwner(folderReaders,{},fake::resolve,{nullptr,nullptr,nullptr});
 auto folderInventory=folderOwner.read(std::make_shared<startup_ui::Operation>());
 assert(folderInventory.entries.size()==1&&folderInventory.entries[0].safety.assessment==State::Known);
 auto folderRow=folderInventory.entries[0];auto intendedFolder=std::get<FolderState>(folderRow.snapshot.raw);intendedFolder.active=false;
 auto folderPlan=startup_core::plan(folderRow.snapshot,Action::Disable,intendedFolder,folderRow.safety);
 assert(folderPlan.plan);
 auto movedFolder=folderOwner.apply(*folderPlan.plan,folderRow.review,std::make_shared<startup_ui::Operation>());
 assert(movedFolder.outcome==Outcome::AppliedVerified&&movedFolder.refreshed&&movedFolder.refreshed->entries.size()==1&&
   !std::get<FolderState>(movedFolder.refreshed->entries[0].snapshot.raw).active&&movedFolder.refreshed->recovery[0].restoreReady);
 auto recheckedFolder=folderOwner.reconcile(movedFolder.refreshed->recovery[0],std::make_shared<startup_ui::Operation>());
 assert(recheckedFolder.outcome==Outcome::NoChange&&recheckedFolder.refreshed);
 auto restoredFolder=folderOwner.undo(recheckedFolder.refreshed->recovery[0],std::make_shared<startup_ui::Operation>());
 assert(restoredFolder.outcome==Outcome::AppliedVerified&&restoredFolder.refreshed&&restoredFolder.refreshed->entries.size()==1&&
   std::get<FolderState>(restoredFolder.refreshed->entries[0].snapshot.raw).active&&GetFileAttributesW(fixtureFile.c_str())!=INVALID_FILE_ATTRIBUTES);
 auto afterRestore=*restoredFolder.refreshed;
 auto intendedDelete=std::get<FolderState>(afterRestore.entries.front().snapshot.raw);intendedDelete.active=false; /* the restore rewrote the file's restore metadata: plan from the refreshed row */
 auto deletePlan=startup_core::plan(afterRestore.entries.front().snapshot,Action::DeleteEntry,intendedDelete,afterRestore.entries.front().safety);
 assert(deletePlan.plan);
 auto deletedFolder=folderOwner.apply(*deletePlan.plan,afterRestore.entries.front().review,std::make_shared<startup_ui::Operation>());
 assert(deletedFolder.outcome==Outcome::AppliedVerified&&deletedFolder.refreshed&&deletedFolder.refreshed->entries.empty());
 const auto deletedRecord=std::find_if(deletedFolder.refreshed->recovery.begin(),deletedFolder.refreshed->recovery.end(),[](const auto& recovery){return recovery.name==L"Delete entry";});
 assert(deletedRecord!=deletedFolder.refreshed->recovery.end()&&deletedRecord->restoreReady);
 assert(folderOwner.undo(*deletedRecord,std::make_shared<startup_ui::Operation>()).outcome==Outcome::AppliedVerified);
 assert(DeleteFileW(fixtureFile.c_str()));
 std::cout<<"PASS Startup folder owner: reviewed entry, disabled overlay, Recheck and Restore through native hooks\n";

 startup_sources::Readers taskReaders;
 taskReaders.tasks=[](const startup_tasks::Cancel&){
  startup_tasks::Result observed;observed.state=State::Known;
  for(const auto* path:{u"\\Vendor\\OnLogon",u"\\Microsoft\\Windows\\OnLogon"}){
   startup_tasks::Entry task;
   task.snapshot={TaskId{u"",path},TaskState{true,true,false,u"<Task/>",u"fixture",{}},State::Known,{}};
   task.rawComplete=task.hasLogonTrigger=true;
   observed.entries.push_back(std::move(task));
  }
  return observed;
 };
 bool policyChanged=false;
 startup_registry_actions::Context taskContext;
 Bytes administrators(SECURITY_MAX_SID_SIZE);DWORD adminBytes=SECURITY_MAX_SID_SIZE;
 assert(CreateWellKnownSid(WinBuiltinAdministratorsSid,nullptr,administrators.data(),&adminBytes));
 administrators.resize(adminBytes);
 assert(context(Scope::Machine,administrators,L"12345678-90AB-CDEF-1234-567890ABCDEF",name,taskContext).ok);
 taskContext.directory+=L"-machine-fixture";
 taskContext.policy.localLogonTasks=true;
 Coordinator taskOwner(taskReaders,{},[&](Scope scope,startup_registry_actions::Context& output){
  if(scope==Scope::User)return startup_recovery::Result{false,ERROR_ACCESS_DENIED,"Synthetic unavailable user scope"};
  output=taskContext;output.policy.localLogonTasks=!policyChanged;return startup_recovery::Result{true,0,nullptr};
 },{nullptr,nullptr,nullptr});
 const auto taskInventory=taskOwner.read(std::make_shared<startup_ui::Operation>());
 assert(taskInventory.entries.size()==2);
 const auto& taskRow=taskInventory.entries[0];
 assert(taskRow.safety.assessment==State::Known&&!std::get<TaskId>(taskRow.snapshot.id).machine.empty());
 assert(taskInventory.entries[1].safety.assessment==State::Pending);
 auto intendedTask=std::get<TaskState>(taskRow.snapshot.raw);intendedTask.enabled=false;
 const auto taskPlan=startup_core::plan(taskRow.snapshot,Action::Disable,intendedTask,taskRow.safety);
 assert(taskPlan.plan);
 policyChanged=true;
 const auto denied=taskOwner.apply(*taskPlan.plan,taskRow.review,std::make_shared<startup_ui::Operation>());
 assert(denied.outcome==Outcome::Conflict&&GetFileAttributesW(taskContext.directory.c_str())==INVALID_FILE_ATTRIBUTES);
 std::cout<<"PASS Startup scheduled task owner: machine review binding, system namespace refusal and changed policy rejection\n";
 startup_sources::Readers serviceReaders;
 serviceReaders.services=[](const startup_services::Cancel&){
  startup_services::Result observed;observed.state=State::Known;
  startup_services::Entry service;
  service.snapshot={ServiceId{u"",u"FixtureService"},ServiceState{},State::Known,{}};
  service.displayName={State::Known,u"Fixture service",0};
  observed.entries.push_back(std::move(service));
  return observed;
 };
 taskContext.policy.localServices=true;policyChanged=false;
 unsigned serviceInspections=0;
 Coordinator serviceOwner(serviceReaders,[&](const Snapshot& source,InspectionKind kind,const startup_registry::Cancel&){
  assert(kind==InspectionKind::Image&&std::get<ServiceId>(source.id).key==u"FixtureService");
  ++serviceInspections;
  Inspection proof;
  proof.safety={State::Known,false,false,false,true,true};
  proof.image=std::make_shared<image_metadata::Lease>();
  proof.serviceHost=proof.image;
  proof.facts=image_metadata::Facts{};
  proof.detail=L"Fixture service publisher";
  return proof;
 },[&](Scope scope,startup_registry_actions::Context& output){
  if(scope!=Scope::Machine)return startup_recovery::Result{false,ERROR_ACCESS_DENIED,"Synthetic unavailable user scope"};
  output=taskContext;output.policy.localServices=!policyChanged;return startup_recovery::Result{true,0,nullptr};
 },{nullptr,nullptr,nullptr});
 auto serviceInventory=serviceOwner.read(std::make_shared<startup_ui::Operation>());
 assert(serviceInventory.entries.size()==1&&serviceInventory.entries[0].safety.assessment==State::Pending&&serviceInspections==0);
 const auto serviceRow=serviceInventory.entries[0];
 assert(!std::get<ServiceId>(serviceRow.snapshot.id).machine.empty());
 serviceInventory=serviceOwner.inspect(startup_ui::Selection{serviceRow},std::make_shared<startup_ui::Operation>());
 const auto& verifiedService=serviceInventory.entries[0];
 assert(verifiedService.review!=serviceRow.review&&verifiedService.safety.verifiedNonMicrosoft&&serviceInspections==1);
 auto intendedService=std::get<ServiceState>(verifiedService.snapshot.raw);intendedService.start=Start::Disabled;
 const auto servicePlan=startup_core::plan(verifiedService.snapshot,Action::Disable,intendedService,verifiedService.safety);
 assert(servicePlan.plan);
 assert(serviceOwner.apply(*servicePlan.plan,serviceRow.review,std::make_shared<startup_ui::Operation>()).outcome==Outcome::Conflict);
 policyChanged=true;
 assert(serviceOwner.apply(*servicePlan.plan,verifiedService.review,std::make_shared<startup_ui::Operation>()).outcome==Outcome::Conflict);
 assert(GetFileAttributesW(taskContext.directory.c_str())==INVALID_FILE_ATTRIBUTES);
 std::cout<<"PASS Startup service owner: selected verification, exact review and machine policy rejection before write\n";
}
