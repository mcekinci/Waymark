#include "fixture_data.hpp"
#include <cassert>
#include <thread>
#include <iostream>
namespace {void drain(startup_ui::Controller& controller){for(unsigned n=0;controller.busy()&&n<5000;++n){controller.poll();std::this_thread::sleep_for(std::chrono::milliseconds(1));}assert(!controller.busy());}}
int main(){using namespace startup_ui;auto data=syntheticInventory();data.entries[0].review=0x100000002ull;data.recovery[0].restoreReady=false;unsigned reads=0,inspections=0;Hooks hooks;hooks.inventory=[&](const std::shared_ptr<Operation>&){++reads;return data;};hooks.inspect=[&](const Selection& selected,const std::shared_ptr<Operation>& operation){assert(!operation->cancelled());++inspections;auto result=data;if(const auto entry=std::get_if<Entry>(&selected)){assert(entry->review==0x100000002ull&&startup_core::sameSnapshot(entry->snapshot,data.entries[0].snapshot));result.entries[0].company=L"Inspected company";result.entries[0].inspection=L"Metadata observation; no source mutation.";result.entries[0].inspectionValues=L"private-candidate --sensitive";}else{const auto& recovery=std::get<Recovery>(selected);assert(recovery.token==data.recovery[0].token&&recovery.id==data.recovery[0].id);result.recovery[0].restoreReady=true;result.recovery[0].inspection=L"Recovery image inspected";}return result;};hooks.restore=[](const Recovery&,const std::shared_ptr<Operation>&){return Result{Outcome::NoChange,L"Synthetic only",{}};};hooks.confirmClose=[](const std::wstring&){return true;};Controller controller(hooks);assert(controller.refresh());drain(controller);controller.select(0);assert(controller.canInspect()&&controller.inspectSelected()&&controller.busy()&&controller.reading()&&controller.inspecting()&&!controller.committed());drain(controller);assert(reads==1&&inspections==1&&controller.details().find(L"Inspected company")!=std::wstring::npos&&controller.details().find(L"Metadata observation")!=std::wstring::npos&&controller.details().find(L" tail")==std::wstring::npos&&!controller.outcome(View::Locations));assert(controller.details().find(L"private-candidate")==std::wstring::npos);controller.reveal(true);assert(controller.details().find(L"private-candidate")!=std::wstring::npos);controller.reveal(false);controller.setView(View::Addons);controller.select(0);assert(!controller.canInspect());controller.setView(View::Undo);controller.select(0);assert(!controller.canUndo()&&controller.canInspect()&&controller.inspectSelected());drain(controller);assert(controller.canUndo()&&controller.details().find(L"Recovery image inspected")!=std::wstring::npos);
 std::promise<void> started,finish;auto ready=started.get_future();auto release=finish.get_future().share();hooks.inspect=[&](const Selection&,const std::shared_ptr<Operation>& operation){started.set_value();release.wait();assert(operation->cancelled());auto result=data;result.entries[0].company=L"Must not publish";return result;};Controller cancelled(hooks);assert(cancelled.refresh());drain(cancelled);cancelled.select(0);assert(cancelled.inspectSelected());assert(ready.wait_for(std::chrono::seconds(5))==std::future_status::ready);assert(cancelled.refresh());finish.set_value();drain(cancelled);assert(cancelled.details().find(L"Must not publish")==std::wstring::npos&&!cancelled.committed());std::promise<void> directStarted;auto directReady=directStarted.get_future();auto directHooks=hooks;directHooks.inspect=[&](const Selection&,const std::shared_ptr<Operation>& operation){directStarted.set_value();for(unsigned n=0;n<5000&&!operation->cancelled();++n)std::this_thread::sleep_for(std::chrono::milliseconds(1));assert(operation->cancelled());return data;};Controller direct(directHooks);assert(direct.refresh());drain(direct);direct.select(0);assert(direct.inspectSelected());assert(directReady.wait_for(std::chrono::seconds(5))==std::future_status::ready);assert(direct.cancel());drain(direct);assert(!direct.canInspect()&&direct.message().find(L"refresh")!=std::wstring::npos);assert(direct.refresh());drain(direct);assert(direct.canInspect()&&direct.requestClose());assert(controller.requestClose()&&controller.readyToDestroy()&&cancelled.requestClose());std::cout<<"PASS selected Startup inspection: exact review, owned async read, no extra inventory scan, metadata visible/raw hidden, recovery gating, unsupported view, cancellation/queued-refresh stale discard and drain; providers synthetic\n";
 // A check that reclassifies the selected row (a Microsoft-hosted entry found to be a vendor's) moves it from System to Startup items, still selected.
 {auto hosted=syntheticInventory();hosted.entries.resize(1);hosted.entries[0].review=0x100000002ull;hosted.entries[0].command=L"C:\\Windows\\System32\\svchost.exe -k Fixture";hosted.entries[0].company=L"Microsoft Corporation";hosted.entries[0].microsoftSigned=true;
  hosted.entries[0].snapshot.id=startup_core::ServiceId{u"",u"Fixture"};
  hosted.entries[0].snapshot.raw=startup_core::ServiceState{startup_core::Start::Automatic};
  Hooks moving;moving.inventory=[&](const std::shared_ptr<Operation>&){return hosted;};
  moving.inspect=[&](const Selection&,const std::shared_ptr<Operation>&){auto result=hosted;result.entries[0].company=L"Fabrikam";result.entries[0].signer=L"Fabrikam";result.entries[0].microsoftSigned=false;return result;};
  Controller follow(moving);assert(follow.refresh());drain(follow);follow.setView(View::System);follow.showWindowsItems(true);follow.select(0);
  assert(follow.details().find(hosted.entries[0].name)!=std::wstring::npos&&follow.inspectSelected());drain(follow);
  assert(follow.view()==View::Locations&&follow.details().find(L"Fabrikam")!=std::wstring::npos);}
 auto history=data;history.recovery[0].state=RecoveryState::Incomplete;history.recovery[0].targetKind=2;
 bool confirmed=false;unsigned rechecks=0;
 Hooks historyHooks;historyHooks.inventory=[&](const std::shared_ptr<Operation>&){return history;};
 historyHooks.confirm=[&](const std::wstring& prompt){assert(prompt.find(L"is not applied again")!=std::wstring::npos);return confirmed;};
 historyHooks.reconcile=[&](const Recovery& selected,const std::shared_ptr<Operation>& operation){assert(selected.token==history.recovery[0].token&&operation->beginCommit());++rechecks;auto updated=history;updated.recovery[0].state=RecoveryState::NotApplied;return Result{Outcome::NoChange,L"Rechecked recovery without replay.",updated};};
 Controller journal(historyHooks);assert(journal.refresh());drain(journal);
 journal.select(0);assert(!journal.canReconcile());journal.setView(View::Undo);journal.select(0);
 assert(journal.canReconcile()&&!journal.canUndo()&&!journal.reconcile()&&!rechecks);
 confirmed=true;assert(journal.reconcile());drain(journal);
 assert(rechecks==1&&journal.outcome(View::Undo)==Outcome::NoChange&&journal.message().find(L"without replay")!=std::wstring::npos);

 history.recovery[0].targetKind=1;history.recovery[0].resolveCopy=true;
 unsigned resolves=0;
 historyHooks.confirm=[](const std::wstring& prompt){return prompt.find(L"Finish this interrupted startup change")!=std::wstring::npos;};
 historyHooks.restore=[&](const Recovery& selected,const std::shared_ptr<Operation>& operation){
  assert(selected.resolveCopy&&selected.token==history.recovery[0].token&&operation->beginCommit());
  ++resolves;auto updated=history;updated.recovery[0].resolveCopy=false;
  updated.recovery[0].state=RecoveryState::Restored;
  return Result{Outcome::AppliedVerified,L"Interrupted copy resolved.",updated};
 };
 Controller copyHistory(historyHooks);assert(copyHistory.refresh());drain(copyHistory);
 copyHistory.setView(View::Undo);copyHistory.select(0);
 assert(copyHistory.isCopyResolution()&&copyHistory.canUndo()&&copyHistory.undo());drain(copyHistory);
 assert(resolves==1&&!copyHistory.canUndo()&&copyHistory.message().find(L"resolved")!=std::wstring::npos);
}
