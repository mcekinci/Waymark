#include "fixture_data.hpp"
#include <cstdio>
#include <thread>
using namespace startup_ui;
static int failures=0;
#define CHECK(x) do{if(!(x)){std::printf("FAIL %d: %s\n",__LINE__,#x);++failures;}}while(false)
static void drain(Controller& c){for(unsigned n=0;c.busy()&&n<3000;++n){c.poll();std::this_thread::sleep_for(std::chrono::milliseconds(1));}CHECK(!c.busy());}
struct ThrowCopy {std::shared_ptr<bool> fail;explicit ThrowCopy(std::shared_ptr<bool> f):fail(std::move(f)){}ThrowCopy(const ThrowCopy& old):fail(old.fail){if(*fail)throw 8;}Inventory operator()(const std::shared_ptr<Operation>&)const{return syntheticInventory();}};
int main(){
 auto enabled=std::make_shared<bool>(false);Hooks throwing;throwing.inventory=ThrowCopy(enabled);Controller copy(throwing);*enabled=true;CHECK(!copy.refresh()&&!copy.busy()&&copy.error(View::Locations)==Error::Worker);
 std::promise<void> entered,release;auto gate=release.get_future().share();auto started=entered.get_future();std::atomic<unsigned> calls{0};Hooks hooks;
 hooks.inventory=[&](const std::shared_ptr<Operation>&){const auto call=++calls;if(call==2){entered.set_value();gate.wait();}auto data=syntheticInventory();data.entries[0].name=call>=3?L"Latest":L"Initial";return data;};
 Controller read(hooks);CHECK(read.refresh());drain(read);read.select(0);const auto selection=read.selectedKey();CHECK(read.refresh());CHECK(started.wait_for(std::chrono::seconds(3))==std::future_status::ready);CHECK(read.refresh()&&read.refresh());read.setView(View::Undo);read.select(0);CHECK(!read.undo());const auto otherError=read.message();release.set_value();drain(read);CHECK(calls==3&&read.error(View::Undo)==Error::Refused&&read.message()==otherError);read.setView(View::Locations);CHECK(read.selectedKey()==selection&&read.cell(0,0)==L"Latest");CHECK(read.refresh()&&read.cancel());drain(read);CHECK(read.cell(0,0)==L"Latest");
 std::promise<void> committed,finish;auto done=finish.get_future().share();auto committedFuture=committed.get_future();bool close=false;Hooks action;action.inventory=[](const std::shared_ptr<Operation>&){return syntheticInventory();};action.confirm=[](const std::wstring&){return true;};action.confirmClose=[&](const std::wstring&){return close;};action.apply=[&](const startup_core::ReviewPlan&,std::uint64_t,const std::shared_ptr<Operation>& op){CHECK(op->beginCommit());committed.set_value();done.wait();return Result{Outcome::AppliedVerified,L"Synthetic committed result",{}};};
 Controller write(action);write.refresh();drain(write);write.select(0);CHECK(write.action(startup_core::Action::Disable));CHECK(committedFuture.wait_for(std::chrono::seconds(3))==std::future_status::ready);CHECK(write.committed()&&!write.cancel());CHECK(!write.requestClose()&&!write.closing());close=true;CHECK(!write.requestClose()&&write.closing());finish.set_value();drain(write);CHECK(write.readyToDestroy()&&write.outcome(View::Locations)==Outcome::AppliedVerified);
 action.apply=[](const startup_core::ReviewPlan&,std::uint64_t,const std::shared_ptr<Operation>& op)->Result{op->beginCommit();throw 17;};Controller uncertain(action);uncertain.refresh();drain(uncertain);uncertain.select(0);CHECK(uncertain.action(startup_core::Action::Disable));drain(uncertain);CHECK(uncertain.outcome(View::Locations)==Outcome::ChangedUnverified&&!uncertain.canApply()&&uncertain.message().find(L"may have changed")!=std::wstring::npos);
 std::printf("%s worker lifecycle (%d failures)\n",failures?"FAIL":"PASS",failures);return failures?1:0;
}
