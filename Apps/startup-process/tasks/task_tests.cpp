// Calls the actual provider with all Task Scheduler COM objects/API creation inert.
#include "../recovery/recovery_writer.hpp"
#include "task_fixture.hpp"
#include "startup_tasks.cpp"
#undef BCryptFinishHash
namespace startup_recovery {
struct FakeTaskWriterLease {
 Policy policy;
 StoreSnapshot current;
 struct {HANDLE value=reinterpret_cast<HANDLE>(1);} writer;
 bool uncertain=false, reject=false;
 WriteResult commit(Ledger next){
  if(reject)return {false,ERROR_WRITE_FAULT,"Synthetic disk failure"};
  auto checked=storage::changes(current.ledger,next,policy);
  if(!checked.ok){std::fprintf(stderr,"%s\n",checked.error);return {false,checked.code,checked.error};}
  Bytes encoded;
  checked=encode(next,encoded);
  if(checked.ok)checked=decode(encoded,current.ledger);
  if(!checked.ok)std::fprintf(stderr,"%s\n",checked.error);
  return {checked.ok,checked.code,checked.error};
 }
};
}
#define WriterLease FakeTaskWriterLease
#include "startup_task_actions.cpp"
#undef WriterLease
#include <cassert>
#include <cstdio>
using namespace startup_tasks;using namespace task_fixture;
static void clean(){assert(!f.live&&!f.apartments&&f.strings.empty());}
static startup_core::TaskId id(){return {u"",u"\\Fixture"};}
static void failure(const std::string& call,unsigned at=1){f.fail=call;f.failAt=at;}
int main(){
 reset();auto result=enumerate();assert(result.state==State::Known&&result.entries.size()==1);const auto original=result.entries[0].snapshot;
 assert(result.entries[0].triggers.size()==2&&result.entries[0].hasLogonTrigger&&result.entries[0].rawComplete&&result.entries[0].triggers[0].type==TASK_TRIGGER_LOGON&&result.entries[0].triggers[1].type==TASK_TRIGGER_BOOT&&!result.entries[0].triggers[1].enabled);assert(result.entries[0].actions[0].path==u"C:\\fixture app.exe"&&result.entries[0].principal.logonType==TASK_LOGON_INTERACTIVE_TOKEN);assert(!std::get<startup_core::TaskState>(original.raw).canRestoreWithoutSecret&&std::get<startup_core::TaskState>(original.raw).triggers.size()==2);clean();
 reset();result=inspect(id());assert(result.state==State::Known&&startup_core::sameSnapshot(original,result.entries[0].snapshot)&&f.calls["tasks"]==0);clean();
 reset();f.nodes[0].tasks.clear();result=inspect(id());assert(result.state==State::Empty&&!result.error.code&&result.entries.size()==1&&result.entries[0].rawComplete&&!std::get<startup_core::TaskState>(result.entries[0].snapshot.raw).present);clean();
 for(int logon=TASK_LOGON_NONE;logon<=TASK_LOGON_INTERACTIVE_TOKEN_OR_PASSWORD;++logon){reset();f.nodes[0].tasks[0].logon=static_cast<TASK_LOGON_TYPE>(logon);result=enumerate();assert(result.state==State::Known&&result.entries[0].principal.logonType==logon&&!std::get<startup_core::TaskState>(result.entries[0].snapshot.raw).canRestoreWithoutSecret);clean();}
 // No trigger loss, disabled logon tasks retained; non-logon-only tasks excluded.
 reset();f.nodes[0].tasks[0].enabled=VARIANT_FALSE;result=enumerate();assert(result.entries.size()==1&&!std::get<startup_core::TaskState>(result.entries[0].snapshot.raw).enabled);clean();
 reset();f.nodes[0].tasks[0].triggers.erase(f.nodes[0].tasks[0].triggers.begin());result=enumerate();assert(result.state==State::Empty&&result.entries.empty()&&result.tasksVisited==1);clean();
 reset();f.nodes[0].tasks[0].triggers.clear();result=inspect(id());assert(result.state==State::Unsupported&&result.error.code==static_cast<std::uint32_t>(E_NOTIMPL));clean();
 reset();f.nodes[0].tasks.clear();result=enumerate();assert(result.state==State::Empty&&result.entries.empty()&&result.foldersVisited==1);clean();
 // Recursive folder path/type preservation and local default credentials only.
 reset();f.nodes.push_back(Node{L"\\Sub",{Task{}},{}});f.nodes[1].tasks[0].path=L"\\Sub\\Child";f.nodes[0].children={1};result=enumerate();assert(result.state==State::Known&&result.entries.size()==2&&result.tasksVisited==2&&result.foldersVisited==2);clean();
 reset();f.nodes[0].tasks[0].actions[0].type=TASK_ACTION_COM_HANDLER;result=enumerate();assert(result.state==State::Known&&result.entries[0].actions[0].classId==u"{00000000-0000-0000-0000-000000000001}"&&result.entries[0].actions[0].data==u"fixture");clean();
 reset();f.nodes[0].tasks[0].actions[0].type=static_cast<TASK_ACTION_TYPE>(999);result=enumerate();assert(result.state==State::Partial&&result.entries[0].error.code==static_cast<std::uint32_t>(E_NOTIMPL)&&!result.entries[0].rawComplete&&!std::get<startup_core::TaskState>(result.entries[0].snapshot.raw).xml.empty());clean();
 // A typed/XML/Enabled replacement during observation is never Known.
 for(const auto change:{"xml","principal","enabled","trigger","action"}){reset();f.mutation=change;result=enumerate();assert(result.state==State::Partial&&result.entries.size()==1&&result.entries[0].snapshot.state==State::Stale&&!result.entries[0].rawComplete);clean();}
 reset();f.nodes[0].tasks[0].user=std::wstring(L"one\0two",7);result=enumerate();assert(result.state==State::Known&&result.entries[0].principal.user.size()==7);assert(result.entries[0].snapshot.revision!=original.revision);clean();
 // Every accessed COM boundary has a meaningful denied/error and no leaked ref/BSTR/apartment.
 for(const auto call:{"initialize","create","connect","connected","folder","folder.path","tasks","tasks.count","tasks.item","task.path","task.enabled","definition","xml","principal","principal.id","principal.user","principal.group","principal.logon","principal.run","triggers","triggers.count","triggers.item","trigger.type","trigger.id","trigger.start","trigger.end","trigger.enabled","query.logon","logon.user","actions","actions.count","actions.item","action.type","action.id","query.exec","action.path","action.arguments","action.working","task.reopen","folders","folders.count"}){reset();failure(call);result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(E_ACCESSDENIED)&&result.state!=State::Known&&result.state!=State::Empty);clean();}
 reset();f.nodes[0].children={0};failure("folders.item");result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(E_ACCESSDENIED));clean();
 reset();f.nodes[0].tasks[0].actions[0].type=TASK_ACTION_COM_HANDLER;failure("query.handler");result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(E_ACCESSDENIED));clean();
 for(auto key:{"create","definition","principal","triggers","actions"}){reset();f.nullObject=key;result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(E_POINTER));clean();}
 reset();failure("alloc");result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(E_OUTOFMEMORY));clean();
 reset();f.init=S_FALSE;result=enumerate();assert(result.state==State::Known&&f.calls["uninitialize"]==1);clean();
 reset();f.init=RPC_E_CHANGED_MODE;result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(RPC_E_CHANGED_MODE)&&f.calls["uninitialize"]==0&&f.calls["create"]==0);clean();
 reset();f.connected=false;result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_NOT_CONNECTED)));clean();
 reset();f.hashFail=true;result=enumerate();assert(result.error.kind==ErrorKind::NtStatus&&result.error.code==0xc0000001u&&!result.entries[0].rawComplete);clean();
 reset();f.hashFailAt=2;result=enumerate();assert(result.entries[0].snapshot.state==State::Stale&&result.entries[0].error.kind==ErrorKind::NtStatus&&result.entries[0].error.code==0xc0000001u);clean();
 reset();f.nodes[0].tasks.push_back(f.nodes[0].tasks[0]);result=enumerate();assert(result.state==State::Partial&&result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_DUP_NAME)));clean();
 reset();f.nodes[0].tasks.clear();for(unsigned n=0;n<9;++n){Task task;task.path=L"\\Fixture"+std::to_wstring(n);task.xml=L"<Task>"+std::wstring(maxXmlChars-13,L' ')+L"</Task>";f.nodes[0].tasks.push_back(std::move(task));}result=enumerate();assert(result.state==State::Partial&&result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE))&&result.entries.size()==8);clean();
 // Bounds are source errors, never success/empty, and no unknown defaults leak through.
 reset();f.taskCount=static_cast<LONG>(maxTasks+1);result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_MORE_DATA))&&!f.calls["definition"]);clean();
 reset();f.folderCount=-2;result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_MORE_DATA)));clean();
 for(bool triggers:{true,false}){reset();if(triggers)f.triggerCount=static_cast<LONG>(startup_tasks::maxTriggers+1);else f.actionCount=static_cast<LONG>(maxActions+1);result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_MORE_DATA)));clean();}
 reset();f.nodes[0].tasks[0].xml.assign(maxXmlChars+1,L'x');result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE)));clean();
 reset();f.nodes[0].tasks[0].user.assign(maxFieldChars+1,L'x');result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE)));clean();
 reset();f.nodes[0].tasks[0].xml=std::wstring(L"<Task>\0</Task>",14);result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_INVALID_DATA)));clean();
 reset();f.nodes[0].children={0};result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_DUP_NAME)));clean();
 reset();f.nodes[0].tasks.clear();for(std::size_t n=1;n<maxDepth+3;++n){auto path=f.nodes.back().path;if(path!=L"\\")path+=L"\\";path+=L"Sub";f.nodes.back().children={n};f.nodes.push_back(Node{path,{},{}});}result=enumerate();assert(result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_MORE_DATA)));clean();
 // Cancellation and thrown callback are contained; initial cancellation creates no COM object.
 reset();result=enumerate([](){return true;});assert(result.cancelled&&result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_CANCELLED))&&!f.calls["initialize"]);clean();
 reset();unsigned polls=0;result=enumerate([&](){return ++polls==5;});assert(result.cancelled&&result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_CANCELLED))&&!f.calls["folders"]);clean();
 reset();polls=0;result=enumerate([&](){if(++polls==5)throw 7;return false;});assert(result.error.code==static_cast<std::uint32_t>(E_UNEXPECTED));clean();
 for(auto identity:{startup_core::TaskId{u"remote",u"\\Fixture"},startup_core::TaskId{u"",u"relative"},startup_core::TaskId{u"",u"\\..\\Fixture"},startup_core::TaskId{u"",u"\\\\Fixture"}}){reset();result=inspect(identity);assert(result.error.code==static_cast<std::uint32_t>(E_INVALIDARG)&&!f.calls["initialize"]);clean();}
 puts("PASS actual local Task Scheduler query body through inert COM: folders/tasks/XML/principal/actions/multiple triggers, revisions, bounds, errors/cancel and cleanup; no registration/credentials/host task calls");
 reset();
 f.nodes[0].tasks[0].xml=L"<Task><Settings><Enabled>true</Enabled></Settings></Task>";
 const auto reviewed=inspect(id()).entries[0].snapshot;
 const auto gate=[](){assert(!f.calls["task.put_enabled"]);return true;};
 auto changed=toggle(reviewed,false,gate);
 assert(changed.outcome==ToggleOutcome::Verified&&changed.attempted&&changed.observed&&f.calls["task.put_enabled"]==1);
 assert(!std::get<startup_core::TaskState>(changed.observed->raw).enabled&&
        std::get<startup_core::TaskState>(changed.observed->raw).xml.find(u"<Enabled>false")!=std::u16string::npos);
 changed=toggle(*changed.observed,true,[]{return true;});
 assert(changed.outcome==ToggleOutcome::Verified&&changed.observed&&startup_core::sameSnapshot(*changed.observed,reviewed));
 clean();
 reset();
 changed=toggle(original,false,[]{return false;});
 assert(changed.outcome==ToggleOutcome::Cancelled&&!changed.attempted&&!f.calls["task.put_enabled"]);clean();
 reset();
 changed=toggle(original,false,[]{f.nodes[0].tasks[0].actions[0].arguments=L"replacement";return true;});
 assert(changed.outcome==ToggleOutcome::Conflict&&!changed.attempted&&!f.calls["task.put_enabled"]);clean();
 reset();
 changed=toggle(original,false,[]{f.nodes[0].tasks.clear();return true;});
 assert(changed.outcome==ToggleOutcome::Conflict&&!changed.attempted&&!f.calls["task.put_enabled"]);clean();
 reset();failure("task.put_enabled");
 changed=toggle(original,false,gate);
 assert(changed.outcome==ToggleOutcome::Unchanged&&changed.attempted&&changed.error.code==static_cast<DWORD>(E_ACCESSDENIED));clean();
 reset();failure("task.reopen",3);
 changed=toggle(original,false,gate);
 assert(changed.outcome==ToggleOutcome::Unverified&&changed.attempted&&!changed.observed);clean();
 reset();f.mutation="after-write";
 changed=toggle(original,false,gate);
 assert(changed.outcome==ToggleOutcome::Unverified&&changed.attempted&&changed.observed);clean();
 reset();failure("detached.load");
 changed=toggle(original,false,[]{assert(false);return true;});
 assert(changed.outcome==ToggleOutcome::Refused&&!changed.attempted&&!f.calls["task.put_enabled"]);clean();
 puts("PASS scheduled task toggle: detached definition comparison, exact review, cancellation, conflict and write readback through inert COM");
 reset();
 f.nodes[0].tasks[0].xml=L"<Task><Settings><Enabled>true</Enabled></Settings></Task>";
 auto journalBefore=inspect(id()).entries[0].snapshot;
 std::get<startup_core::TaskId>(journalBefore.id).machine=u"fixture";
 auto intended=std::get<startup_core::TaskState>(journalBefore.raw);
 intended.enabled=false;
 const auto plan=startup_core::plan(journalBefore,startup_core::Action::Disable,intended,{State::Known});
 assert(plan.plan);
 startup_recovery::FakeTaskWriterLease writer;
 writer.policy.scope=startup_recovery::Scope::Machine;
 writer.policy.machine=u"fixture";
 writer.policy.localLogonTasks=true;
 assert(startup_recovery::storage::target(startup_core::TaskId{u"fixture",u"\\Vendor\\AtLogon"},writer.policy));
 for(const auto* path:{u"relative",u"\\Vendor\\..\\AtLogon",u"\\Vendor\\",u"\\mIcRoSoFt\\Windows\\AtLogon"})
  assert(!startup_recovery::storage::target(startup_core::TaskId{u"fixture",path},writer.policy));
 auto userPolicy=writer.policy;userPolicy.scope=startup_recovery::Scope::User;
 assert(!startup_recovery::storage::target(journalBefore.id,userPolicy));
 const startup_recovery::Id cancelledToken{1}, appliedToken{2}, interruptedToken{3};
 writer.reject=true;
 changed=changeTask(writer,RecoveryAction::Apply,cancelledToken,1,&*plan.plan);
 assert(changed.outcome==ToggleOutcome::Refused&&!changed.attempted&&writer.current.ledger.records.empty());
 writer.reject=false;
 changed=changeTask(writer,RecoveryAction::Apply,cancelledToken,1,&*plan.plan,{},[]{return false;});
 if(changed.outcome!=ToggleOutcome::Cancelled)std::fprintf(stderr,"Outcome %u, code %08lx, records %zu\n",
   static_cast<unsigned>(changed.outcome),static_cast<unsigned long>(changed.error.code),writer.current.ledger.records.size());
 assert(changed.outcome==ToggleOutcome::Cancelled&&!changed.attempted&&writer.current.ledger.records.back().stage==startup_recovery::Stage::NotApplied);
 changed=changeTask(writer,RecoveryAction::Apply,appliedToken,2,&*plan.plan,{},[&]{
  assert(writer.current.ledger.records.back().stage==startup_recovery::Stage::Prepared&&!f.calls["task.put_enabled"]);
  return true;
 });
 assert(changed.outcome==ToggleOutcome::Verified&&writer.current.ledger.records.back().stage==startup_recovery::Stage::AppliedPartial);
 changed=changeTask(writer,RecoveryAction::Restore,appliedToken,3,nullptr);
 assert(changed.outcome==ToggleOutcome::Verified&&writer.current.ledger.records.back().stage==startup_recovery::Stage::Undone);
 auto pending=writer.current.ledger;
 startup_recovery::Record record;
 record.id=interruptedToken;record.created=record.updated=4;record.plan=*plan.plan;
 pending.records.push_back(record);++pending.generation;
 assert(writer.commit(std::move(pending)).ok);
 f.nodes[0].tasks[0].enabled=VARIANT_FALSE;
 task_fixture::Object::setXmlEnabled(f.nodes[0].tasks[0].xml,VARIANT_FALSE);
 const auto writes=f.calls["task.put_enabled"];
 changed=changeTask(writer,RecoveryAction::Recheck,interruptedToken,5,nullptr);
 assert(changed.outcome==ToggleOutcome::Unchanged&&f.calls["task.put_enabled"]==writes&&
   writer.current.ledger.records.back().stage==startup_recovery::Stage::AppliedPartial);
 f.nodes[0].tasks[0].actions[0].arguments=L"foreign revision";
 changed=changeTask(writer,RecoveryAction::Restore,interruptedToken,6,nullptr);
 assert(changed.outcome==ToggleOutcome::Conflict&&!changed.attempted&&f.calls["task.put_enabled"]==writes);
 f.nodes[0].tasks.clear();
 changed=changeTask(writer,RecoveryAction::Recheck,interruptedToken,7,nullptr);
 assert(changed.outcome==ToggleOutcome::Conflict&&!changed.attempted&&f.calls["task.put_enabled"]==writes&&
   writer.current.ledger.records.back().stage==startup_recovery::Stage::Conflict&&
   startup_recovery::storage::target(writer.current.ledger.records.back().plan.expected.id,writer.policy));
 clean();
 puts("PASS scheduled task recovery: Prepared gate, cancellation, exact Restore and interrupted write reconciliation");
}
