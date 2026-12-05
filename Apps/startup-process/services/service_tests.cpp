#include "../recovery/recovery_writer.hpp"
#include "service_fixture.hpp"
#include "startup_services.cpp"
#undef GetLastError
namespace startup_recovery {
struct ServiceWriterFixture {
 Policy policy;
 StoreSnapshot current;
 struct {HANDLE value=reinterpret_cast<HANDLE>(1);} writer;
 bool uncertain=false,reject=false;
 WriteResult commit(Ledger next){
  if(reject)return {false,ERROR_WRITE_FAULT,"Simulated disk failure"};
  auto checked=storage::changes(current.ledger,next,policy);
  if(!checked.ok)return {false,checked.code,checked.error};
  Bytes encoded;
  checked=encode(next,encoded);
  if(checked.ok)checked=decode(encoded,current.ledger);
  if(checked.ok)service_fixture::writePrepared=true;
  return {checked.ok,checked.code,checked.error};
 }
};
}
#define WriterLease ServiceWriterFixture
#include "startup_service_actions.cpp"
#undef WriterLease
#include <cstdio>
static int failures=0;
#define CHECK(x) do{if(!(x)){std::printf("FAIL %d: %s\n",__LINE__,#x);++failures;}}while(false)
int main(){using namespace startup_services;service_fixture::reset();auto shared=service_fixture::rows[0];shared.key=L"shared";shared.type=SERVICE_WIN32_SHARE_PROCESS;shared.start=SERVICE_AUTO_START;shared.delayed=1;service_fixture::rows.push_back(shared);service_fixture::pageSize=1;
 auto result=enumerate();CHECK(result.state==State::Known&&result.entries.size()==2);CHECK(service_fixture::rights&&service_fixture::handles.empty());
 if(result.entries.size()==2){const auto& e=result.entries[1];CHECK(e.configComplete&&e.snapshot.id.index()==3&&std::get<startup_core::ServiceId>(e.snapshot.id).key==u"shared");CHECK(e.dependencies.value.size()==2&&e.dependencies.value[1]==u"+load group");CHECK(e.delayedAuto.value==1&&e.launchProtection.value==0&&e.status.value.accepted==(SERVICE_ACCEPT_STOP|SERVICE_ACCEPT_PAUSE_CONTINUE));CHECK(e.serviceDll.state==State::Known&&e.serviceDllText.value==u"%SystemRoot%\\fixture.dll");CHECK(e.ownership==Ownership::Unknown&&e.safety.assessment!=State::Known&&!e.safety.verifiedNonMicrosoft);}
 service_fixture::reset();service_fixture::managerError=ERROR_ACCESS_DENIED;result=enumerate();CHECK(result.state==State::Denied&&result.error==ERROR_ACCESS_DENIED&&result.entries.empty());
 service_fixture::reset();result=enumerate([]{return true;});CHECK(result.cancelled&&service_fixture::opens==0&&service_fixture::handles.empty());
 service_fixture::reset();result=inspect({u"remote",u"svc"});CHECK(result.state==State::Failed&&service_fixture::opens==0);
 service_fixture::reset();result=inspect({u"",u"svc\\Parameters"});CHECK(result.error==ERROR_INVALID_NAME&&service_fixture::opens==0);
 service_fixture::reset();result=inspect({u"",u"missing"});CHECK(result.state==State::Empty&&result.error==ERROR_SERVICE_DOES_NOT_EXIST&&service_fixture::handles.empty()&&service_fixture::enums==0);
 service_fixture::reset();auto a=inspect({u"",u"svc"}),b=inspect({u"",u"svc"});CHECK(a.entries.size()==1&&b.entries.size()==1);if(!a.entries.empty()&&!b.entries.empty())CHECK(startup_core::sameSnapshot(a.entries[0].snapshot,b.entries[0].snapshot));CHECK(service_fixture::rights&&service_fixture::handles.empty());
 service_fixture::reset();service_fixture::rows.clear();result=enumerate();CHECK(result.state==State::Empty&&result.entries.empty()&&service_fixture::handles.empty());
 service_fixture::reset();service_fixture::rows[0].openError=ERROR_ACCESS_DENIED;result=enumerate();CHECK(result.state==State::Partial&&result.entries.size()==1&&result.entries[0].snapshot.state==State::Denied&&service_fixture::handles.empty());
 for(DWORD start:{DWORD(SERVICE_BOOT_START),DWORD(SERVICE_SYSTEM_START),DWORD(99)}){service_fixture::reset();service_fixture::rows[0].start=start;result=enumerate();CHECK(result.state==State::Partial&&result.entries.size()==1&&result.entries[0].snapshot.state==State::Unsupported&&result.entries[0].safety.assessment!=State::Known&&service_fixture::handles.empty());}
 service_fixture::reset();service_fixture::rows[0].type=SERVICE_KERNEL_DRIVER;result=enumerate();CHECK(result.state==State::Partial&&result.entries.size()==1&&result.entries[0].snapshot.state==State::Unsupported&&service_fixture::opens==1&&service_fixture::handles.empty());
 service_fixture::reset();service_fixture::rows[0].protection=SERVICE_LAUNCH_PROTECTED_WINDOWS_LIGHT;result=enumerate();CHECK(result.entries.size()==1&&result.entries[0].safety.protectedTarget&&result.entries[0].safety.assessment!=State::Known);
 service_fixture::reset();service_fixture::rows[0].protectError=ERROR_INVALID_LEVEL;result=enumerate();CHECK(result.state==State::Partial&&result.entries.size()==1&&result.entries[0].launchProtection.state==State::Unsupported&&!result.entries[0].safety.verifiedNonMicrosoft);
 for(bool pointers:{true,false}){service_fixture::reset();service_fixture::rows[0].badPointer=pointers;service_fixture::rows[0].badDependencies=!pointers;result=enumerate();CHECK(result.state==State::Partial&&result.error==ERROR_INVALID_DATA&&service_fixture::handles.empty());}
 service_fixture::reset();service_fixture::configBytes=100000;result=enumerate();CHECK(result.error==ERROR_FILE_TOO_LARGE&&service_fixture::configs==1&&service_fixture::handles.empty());
 service_fixture::reset();service_fixture::rows[0].statusError=ERROR_ACCESS_DENIED;result=enumerate();CHECK(result.entries.size()==1&&result.entries[0].status.state==State::Stale&&result.entries[0].status.value.current==SERVICE_RUNNING&&result.state==State::Partial);
 service_fixture::reset();service_fixture::rows[0].type=SERVICE_WIN32_SHARE_PROCESS;service_fixture::regError=ERROR_ACCESS_DENIED;result=enumerate();CHECK(result.state==State::Partial&&result.entries.size()==1&&result.entries[0].serviceDll.state==State::Denied&&service_fixture::handles.empty());
 service_fixture::reset();service_fixture::rows[0].type=SERVICE_WIN32_SHARE_PROCESS;service_fixture::regError=ERROR_FILE_NOT_FOUND;result=enumerate();CHECK(result.state==State::Known&&result.entries.size()==1&&result.entries[0].serviceDll.state==State::Empty&&result.entries[0].ownership==Ownership::Unknown);
 for(bool odd:{false,true}){service_fixture::reset();service_fixture::rows[0].type=SERVICE_WIN32_SHARE_PROCESS;service_fixture::dllType=odd?REG_EXPAND_SZ:REG_BINARY;service_fixture::oddDll=odd;result=enumerate();CHECK(result.state==State::Partial&&result.entries.size()==1&&result.entries[0].serviceDll.state==State::Known&&result.entries[0].serviceDllText.state!=State::Known&&service_fixture::handles.empty());}
 service_fixture::reset();service_fixture::noProgress=true;result=enumerate();CHECK(result.state==State::Failed&&result.error==ERROR_RETRY&&service_fixture::enums<=3&&service_fixture::handles.empty());
 service_fixture::reset();service_fixture::closeError=ERROR_ACCESS_DENIED;result=enumerate();CHECK(result.state==State::Partial&&result.cleanupError==ERROR_ACCESS_DENIED&&service_fixture::handles.empty());
 service_fixture::reset();service_fixture::throwConfig=true;result=enumerate();CHECK(result.state==State::Failed&&result.error==ERROR_UNHANDLED_EXCEPTION&&service_fixture::handles.empty());
 service_fixture::reset();unsigned checks=0;result=enumerate([&]{return ++checks==4;});CHECK(result.cancelled&&result.state==State::Partial&&service_fixture::handles.empty());
 service_fixture::reset();result=enumerate([]()->bool{throw 8;});CHECK(result.state==State::Failed&&result.error==ERROR_UNHANDLED_EXCEPTION&&service_fixture::opens==0);
 const auto serviceId=startup_core::ServiceId{u"",u"svc"};
 const auto request=[&](startup_core::Start start,bool delayed=false){
  const auto observed=inspect(serviceId).entries.at(0).snapshot;
  auto target=std::get<startup_core::ServiceState>(observed.raw);
  target.start=start;target.delayed=delayed;
  return startup_core::ReviewPlan{observed,std::move(target),startup_core::Action::ServiceStart,true};
 };
 const auto authorize=[](const Entry& entry){
  auto safety=entry.safety;safety.assessment=State::Known;safety.verifiedNonMicrosoft=true;return safety;
 };
 const auto prepare=[](){service_fixture::writePrepared=true;return true;};
 const auto commit=[](){return true;};
 using startup_core::Start;
 using service_fixture::rows;
 using service_fixture::writes;
 service_fixture::reset();rows[0].group.clear();
 auto changed=configureStartup(request(Start::Automatic,true),authorize,prepare,commit);
 CHECK(changed.outcome==StartupOutcome::Verified&&changed.attempted&&changed.observed&&
   writes==std::vector<char>({'S','D'})&&rows[0].start==SERVICE_AUTO_START&&rows[0].delayed&&
   service_fixture::rights&&service_fixture::handles.empty());
 writes.clear();
 changed=configureStartup(request(Start::Disabled),authorize,prepare,commit);
 CHECK(changed.outcome==StartupOutcome::Verified&&writes==std::vector<char>({'D','S'})&&
   rows[0].start==SERVICE_DISABLED&&!rows[0].delayed&&service_fixture::handles.empty());
 service_fixture::reset();rows[0].group.clear();service_fixture::failWrite=2;
 changed=configureStartup(request(Start::Automatic,true),authorize,prepare,commit);
 CHECK(changed.outcome==StartupOutcome::Partial&&changed.error==ERROR_ACCESS_DENIED&&changed.observed&&
   rows[0].start==SERVICE_AUTO_START&&!rows[0].delayed&&writes.size()==2);
 service_fixture::reset();service_fixture::failWrite=1;
 changed=configureStartup(request(Start::Disabled),authorize,prepare,commit);
 CHECK(changed.outcome==StartupOutcome::Unchanged&&changed.error==ERROR_ACCESS_DENIED&&rows[0].start==SERVICE_DEMAND_START);
 service_fixture::reset();service_fixture::writeOpenError=ERROR_ACCESS_DENIED;
 changed=configureStartup(request(Start::Disabled),authorize,prepare,commit);
 CHECK(changed.outcome==StartupOutcome::Refused&&!changed.attempted&&writes.empty()&&service_fixture::rights);
 service_fixture::reset();
 changed=configureStartup(request(Start::Disabled),authorize,[]{return false;},commit);
 CHECK(changed.outcome==StartupOutcome::Cancelled&&!changed.attempted&&!service_fixture::writePrepared&&writes.empty());
 service_fixture::reset();
 changed=configureStartup(request(Start::Disabled),authorize,prepare,[]{rows[0].account=L"Changed";return true;});
 CHECK(changed.outcome==StartupOutcome::Conflict&&!changed.attempted&&writes.empty());
 service_fixture::reset();service_fixture::changeAfterWrite=true;
 changed=configureStartup(request(Start::Disabled),authorize,prepare,commit);
 CHECK(changed.outcome==StartupOutcome::Unverified&&changed.attempted&&writes.size()==1);
 service_fixture::reset();rows[0].protection=SERVICE_LAUNCH_PROTECTED_WINDOWS;
 changed=configureStartup(request(Start::Disabled),authorize,prepare,commit);
 CHECK(changed.outcome==StartupOutcome::Refused&&!service_fixture::writePrepared&&writes.empty());
 service_fixture::reset();
 changed=configureStartup(request(Start::Automatic,true),authorize,prepare,commit);
 CHECK(changed.outcome==StartupOutcome::Refused&&!service_fixture::writePrepared&&writes.empty());
 service_fixture::reset();
 changed=configureStartup(request(Start::Disabled),[](const Entry&){return startup_core::Safety{};},prepare,commit);
 CHECK(changed.outcome==StartupOutcome::Refused&&!service_fixture::writePrepared&&writes.empty());
 service_fixture::reset();rows[0].group.clear();
 startup_recovery::ServiceWriterFixture journal;
 journal.policy.scope=startup_recovery::Scope::Machine;
 journal.policy.machine=u"fixture";
 journal.policy.localServices=true;
 CHECK(startup_recovery::storage::target(startup_core::ServiceId{u"fixture",serviceId.key},journal.policy));
 CHECK(!startup_recovery::storage::target(startup_core::ServiceId{u"fixture",u"svc\\Parameters"},journal.policy));
 auto userPolicy=journal.policy;userPolicy.scope=startup_recovery::Scope::User;
 CHECK(!startup_recovery::storage::target(startup_core::ServiceId{u"fixture",serviceId.key},userPolicy));
 auto desired=request(Start::Automatic,true);
 std::get<startup_core::ServiceId>(desired.expected.id).machine=journal.policy.machine;
 const startup_recovery::Id applied{1},interrupted{2};
 journal.reject=true;
 changed=changeService(journal,RecoveryAction::Apply,applied,1,&desired,authorize,commit);
 CHECK(changed.outcome==StartupOutcome::Refused&&!changed.attempted&&writes.empty()&&journal.current.ledger.records.empty());
 journal.reject=false;service_fixture::failWrite=2;
 changed=changeService(journal,RecoveryAction::Apply,applied,1,&desired,authorize,[&]{
  CHECK(journal.current.ledger.records.back().stage==startup_recovery::Stage::Prepared&&writes.empty());
  return true;
 });
 CHECK(changed.outcome==StartupOutcome::Partial&&journal.current.ledger.records.back().stage==startup_recovery::Stage::AppliedPartial);
 service_fixture::failWrite=0;
 changed=changeService(journal,RecoveryAction::Restore,applied,2,nullptr,authorize,commit);
 CHECK(changed.outcome==StartupOutcome::Verified&&journal.current.ledger.records.back().stage==startup_recovery::Stage::Undone&&
  rows[0].start==SERVICE_DEMAND_START&&!rows[0].delayed);
 auto pending=journal.current.ledger;
 startup_recovery::Record record;
 record.id=interrupted;record.created=record.updated=3;record.plan=desired;
 pending.records.push_back(record);++pending.generation;
 CHECK(journal.commit(std::move(pending)).ok);
 rows[0].start=SERVICE_AUTO_START;
 const auto writeCount=writes.size();
 changed=changeService(journal,RecoveryAction::Recheck,interrupted,4,nullptr,{},commit);
 CHECK(changed.outcome==StartupOutcome::Unchanged&&journal.current.ledger.records.back().stage==startup_recovery::Stage::AppliedPartial&&
  writes.size()==writeCount);
 rows[0].image=L"changed";
 changed=changeService(journal,RecoveryAction::Restore,interrupted,5,nullptr,authorize,commit);
 CHECK(changed.outcome==StartupOutcome::Conflict&&writes.size()==writeCount);
 rows.clear();
 changed=changeService(journal,RecoveryAction::Recheck,interrupted,6,nullptr,{},commit);
 CHECK(changed.outcome==StartupOutcome::Conflict&&writes.size()==writeCount&&
   journal.current.ledger.records.back().stage==startup_recovery::Stage::Conflict&&
   startup_recovery::storage::target(journal.current.ledger.records.back().plan.expected.id,journal.policy));
 std::printf("%s service inventory and startup configuration (%d failures)\n",failures?"FAIL":"PASS",failures);return failures?1:0;
}
