#include "controller.hpp"
#include <cassert>
#include <iostream>
#include <chrono>
#include <thread>
using namespace processes_ui;
static Sample frame(unsigned n,std::uint64_t creation=100){Sample s;s.nowMs=n*1000;s.topology=1;s.processors=4;s.wholeMachine=true;s.frame.state=process_provider::State::Known;s.frame.enumerationComplete=s.frame.identitiesComplete=true;process_provider::Entry e;e.pid=42;e.snapshotName=L"Synthetic.exe";e.identity={Knowledge::Known,Identity{42,creation},0};e.times={Knowledge::Known,process_provider::Times{n*10000000ull,0,n*10000000ull},0};e.memory={Knowledge::Known,process_provider::Memory{4096},0};s.frame.rows.push_back(e);return s;}
static void drain(Controller& c){const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(10);while(c.busy()&&std::chrono::steady_clock::now()<end){c.poll();std::this_thread::sleep_for(std::chrono::milliseconds(1));}assert(!c.busy());} // a time limit, not a yield count: the release builds run alongside
int main(){
 {Controller c;assert(!c.refresh()&&!c.canEnd()&&c.count()==0);}
 unsigned calls=0;Sample current=frame(1);Hooks hooks;hooks.sample=[&](const auto&){++calls;return current;};hooks.confirmClose=[](const auto&){return true;};
 Controller c(hooks);assert(c.refresh());drain(c);assert(c.count()==1&&c.cell(0,2)==L"Unknown"&&c.cell(0,4)==L"Not read");c.select(0);assert(c.selected()&&c.selected()->creation==100);assert(c.details().find(L"42")!=std::wstring::npos);for(const wchar_t* debug:{L"sampled",L" / error ",L"Pending",L"[Known]",L"creation"})assert(c.details().find(debug)==std::wstring::npos&&c.status().find(debug)==std::wstring::npos);
 current=frame(2);c.refresh();drain(c);assert(c.cell(0,2).find(L"25.")==0);assert(c.selected()->creation==100&&c.selectedRow()==std::size_t{0});
 current=frame(4);c.refresh();drain(c);assert(c.cell(0,0).find(L"[new]")==std::wstring::npos);
 c.rate(Rate::Paused);unsigned before=calls;c.tick(100000);assert(calls==before&&!c.busy());current=frame(5);assert(c.refresh());drain(c);assert(calls==before+1&&c.cell(0,2)==L"Unknown");
 c.rate(Rate::Fast);c.tick(499);assert(!c.busy());current=frame(6);c.tick(1);drain(c);assert(calls==before+2);
 c.showExited(true);current=frame(7,200);c.refresh();drain(c);assert(c.count()==2&&c.selected()->creation==100&&c.history().size()==1);assert(c.cell(*c.selectedRow(),0).find(L"exited")!=std::wstring::npos);
 current=frame(8,200);current.frame.rows.clear();current.frame.state=process_provider::State::Partial;current.frame.enumerationComplete=current.frame.identitiesComplete=false;c.refresh();drain(c);assert(c.history().size()==1&&c.count()==2);
 current=frame(9,200);current.frame.state=process_provider::State::Failed;current.frame.error=5;current.frame.rows.clear();current.frame.enumerationComplete=current.frame.identitiesComplete=false;c.refresh();drain(c);assert(c.count()==2&&c.status().find(L"failed")!=std::wstring::npos);
 c.clearHistory();assert(c.history().empty()&&c.count()==1);c.filter(L"missing");assert(c.count()==0&&!c.selectedRow());c.filter(L"");assert(c.count()==1);c.resetCounters();assert(c.graphs().empty());
 {std::atomic<bool> release{false},entered{false};Hooks h;h.sample=[&](const auto&){entered=true;while(!release)std::this_thread::yield();return frame(1);};h.confirmClose=[](const auto&){return true;};Controller slow(h);assert(slow.refresh());while(!entered)std::this_thread::yield();assert(!slow.requestClose()&&slow.closing()&&!slow.readyToDestroy());release=true;drain(slow);assert(slow.readyToDestroy()&&slow.count()==0);}
 {Sample s=frame(1);auto other=s.frame.rows[0];other.pid=43;other.identity.value=Identity{43,101};s.frame.rows.push_back(other);s.frame.rows[0].image={Knowledge::Denied,{},ERROR_ACCESS_DENIED};Hooks h;h.sample=[&](const auto&){return s;};Controller isolated(h);isolated.refresh();drain(isolated);isolated.select(0);assert(isolated.paneData().rows[2].cells[1].state==Knowledge::Denied);s.nowMs=2000;isolated.refresh();drain(isolated);assert(!isolated.graphs().empty());isolated.select(1);assert(isolated.graphs().empty());}
 {
  auto sample=frame(1);
  auto& target=sample.frame.rows.front();
  target.image={Knowledge::Known,L"C:\\Fixture\\reviewed.exe",0};
  target.safety={Knowledge::Known};
  auto protectedRow=target;
  protectedRow.pid=43;protectedRow.identity.value=Identity{43,101};
  protectedRow.safety.protectedTarget=true;
  sample.frame.rows.push_back(protectedRow);
  Hooks actions;
  actions.sample=[&](const auto&){return sample;};
  bool confirmed=false;
  unsigned requests=0;
  std::atomic<bool> waiting{false};
  Controller* controller=nullptr;
  actions.confirm=[&](const auto& prompt){
   assert(prompt.find(L"reviewed.exe")!=std::wstring::npos&&prompt.find(L"PID 42")!=std::wstring::npos);
   if(confirmed)controller->select(1);
   return confirmed;
  };
  actions.end=[&](Identity id,const std::wstring& path,const std::shared_ptr<Operation>& operation){
   assert((id==Identity{42,100})&&path==L"C:\\Fixture\\reviewed.exe");
   assert(operation->beginCommit());++requests;waiting=true;
   while(!operation->stopWaiting.load())std::this_thread::yield();
   return EndResult{id,EndState::AcceptedExitUnconfirmed,L"Stopped waiting.",true};
  };
  Controller ending(actions);controller=&ending;
  assert(ending.refresh());drain(ending);
  ending.select(1);assert(!ending.canEnd());
  ending.select(0);ending.filter(L"hidden");assert(!ending.canEnd());
  ending.filter(L"");assert(ending.canEnd()&&!ending.end()&&!requests);
  confirmed=true;assert(ending.end());
  while(!waiting)std::this_thread::yield();
  assert(ending.issued()&&ending.canCancel()&&ending.cancel());
  drain(ending);
  assert(requests==1&&ending.selected()->pid==43&&ending.status().find(L"exit is unconfirmed")!=std::wstring::npos);
 }
 {
  auto sample=frame(1);
  auto& root=sample.frame.rows.front();
  root.image={Knowledge::Known,L"C:\\Fixture\\root.exe",0};
  root.safety={Knowledge::Known};
  auto child=root;
  child.pid=43;child.parentPidUnverified=42;child.identity.value=Identity{43,101};
  child.image.value=L"C:\\Fixture\\child.exe";
  auto grandchild=child;
  grandchild.pid=44;grandchild.parentPidUnverified=43;grandchild.identity.value=Identity{44,102};
  sample.frame.rows.push_back(child);sample.frame.rows.push_back(grandchild);
  unsigned confirmations=0,requests=0;
  Hooks treeHooks;
  treeHooks.sample=[&](const auto&){return sample;};
  treeHooks.end=[](Identity id,const std::wstring&,const auto&){return EndResult{id,EndState::Refused,L"",false};};
  treeHooks.confirmTree=[&](const std::wstring& text){
   ++confirmations;
   assert(text.find(L"PID 44")<text.find(L"PID 43")&&text.find(L"PID 43")<text.find(L"PID 42"));
   sample.frame.rows.back().identity.value=Identity{44,999};
   return true;
  };
  treeHooks.endTree=[&](const EndPlan& plan,const auto&){
   ++requests;
   assert(plan.size()==3&&plan[0].identity.creation==102&&plan[1].identity.pid==43&&plan[2].identity.pid==42);
   return EndResult{plan.back().identity,EndState::TreePartial,L"Tree stopped early.",false,L"PID 43: Not attempted."};
  };
  Controller tree(treeHooks);
  sample.frame.rows.back().safety.critical=true;
  assert(tree.refresh());drain(tree);tree.select(0);
  assert(tree.canEndTree()&&!tree.endTree()&&!confirmations);
  sample.frame.rows.back().safety.critical=false;
  sample.nowMs=2000;
  assert(tree.refresh());drain(tree);
  assert(tree.endTree());drain(tree);
  assert(confirmations==1&&requests==1&&tree.details().find(L"PID 43: Not attempted.")!=std::wstring::npos);
 }
 {using extras::NetworkSource;Sample sample=frame(1);Hooks h;h.sample=[&](const auto&){return sample;};Controller network(h);
  const auto collect=[&](std::uint64_t at,NetworkSource source,std::uint64_t id,std::uint64_t rx,std::uint64_t tx){
   sample.nowMs=at;sample.system.network={source,at,{{id,{rx,tx}}}};assert(network.refresh());drain(network);return network.graphs().back();
  };
  assert(!collect(1000,NetworkSource::Sampler,1,1000,500).networkRx);
  const auto steady=collect(2000,NetworkSource::Sampler,1,1300,700);assert(steady.networkRx==300.0&&steady.networkTx==200.0);
  assert(!collect(3000,NetworkSource::PhysicalAdapters,1,8300,8700).networkRx);
  assert(collect(4000,NetworkSource::PhysicalAdapters,1,8400,8900).networkRx==100.0);
  assert(!collect(5000,NetworkSource::PhysicalAdapters,2,9300,9700).networkRx);
  assert(!collect(6000,NetworkSource::PhysicalAdapters,2,9310,10).networkRx);
  assert(collect(7000,NetworkSource::PhysicalAdapters,2,9360,90).networkTx==80.0);
  assert(!collect(17000,NetworkSource::PhysicalAdapters,2,10000,200).networkRx);
 }
 std::cout<<"PASS Processes controller: sampler, history, frozen End and tree review, protected selection, cancellation and close drain\n";
}
