#include "startup_core.hpp"
#include "process_core.hpp"
#include <cstdio>
#include <limits>
static int failures=0;
#define CHECK(x) do {if(!(x)){std::printf("FAIL line %d: %s\n",__LINE__,#x);++failures;}}while(false)
static void startup(){using namespace startup_core;
 RegistryId a{u"machine",u"RunOnce",u"!*Task",Hive::User,View::Native32},b=a;b.view=View::Native64;
 Snapshot s{a,RegistryState{true,2,{65,0,0,0,66,0}},State::Known,{}};auto other=s;other.id=b;CHECK(!sameSnapshot(s,other));other=s;std::get<RegistryState>(other.raw).bytes.back()=1;CHECK(!sameSnapshot(s,other));other=s;std::get<RegistryState>(other.raw).type=1;CHECK(!sameSnapshot(s,other));
 Safety safe{State::Known};RegistryState disabled=std::get<RegistryState>(s.raw);disabled.present=false;
 auto p=plan(s,Action::Disable,disabled,safe);CHECK(p.decision==Decision::Reviewable);CHECK(p.plan&&p.plan->requiresDurableRecovery);if(p.plan){CHECK(sameSnapshot(p.plan->expected,s));CHECK(std::get<RegistryState>(p.plan->expected.raw).bytes==std::get<RegistryState>(s.raw).bytes);}
 auto alreadyDisabled=s;alreadyDisabled.raw=disabled;CHECK(plan(alreadyDisabled,Action::Disable,disabled,safe).decision==Decision::NoChange);CHECK(plan(s,Action::Disable,s.raw,safe).decision==Decision::InvalidTransition);CHECK(plan(s,Action::Disable,disabled,Safety{}).decision==Decision::Unknown);
 for(int k=0;k<3;++k){auto danger=safe;if(k==0)danger.self=true;if(k==1)danger.critical=true;if(k==2)danger.protectedTarget=true;CHECK(plan(s,Action::Disable,disabled,danger).decision==Decision::Unsafe);}
 for(auto st:{State::Pending,State::Partial,State::Denied,State::Stale,State::Failed}){auto unknown=s;unknown.state=st;CHECK(plan(unknown,Action::Disable,disabled,safe).decision==Decision::Unknown);}
 CHECK(plan(s,Action::Disable,TaskState{},safe).decision==Decision::InvalidTransition);
 Snapshot file{FolderId{u"machine",u"Startup/link",false,1,0x100000001ull,0x200000003ull},FolderState{true,{1,2},{3},false},State::Known,{}};auto fileOff=std::get<FolderState>(file.raw);fileOff.active=false;CHECK(plan(file,Action::Disable,fileOff,safe).decision==Decision::Unsupported);std::get<FolderState>(file.raw).restoreScopeProved=true;fileOff.restoreScopeProved=true;CHECK(plan(file,Action::Disable,fileOff,safe).decision==Decision::Reviewable);other=file;std::get<FolderId>(other.id).fileHigh++;CHECK(!sameSnapshot(file,other));
 Snapshot task{TaskId{u"machine",u"/logon"},TaskState{true,true,false,u"xml",u"principal",{u"logon",u"timer"}},State::Known,{}};auto taskOff=std::get<TaskState>(task.raw);taskOff.enabled=false;CHECK(plan(task,Action::Disable,taskOff,safe).decision==Decision::Reviewable);taskOff.present=false;CHECK(plan(task,Action::DeleteEntry,taskOff,safe).decision==Decision::Unsupported);
 Snapshot service{ServiceId{u"machine",u"svc"},ServiceState{Start::Manual,false,u"image",u"account",{1}},State::Known,{}};auto target=std::get<ServiceState>(service.raw);target.start=Start::Disabled;CHECK(plan(service,Action::Disable,target,safe).decision==Decision::Unsafe);safe.ordinaryService=true;safe.verifiedNonMicrosoft=true;CHECK(plan(service,Action::Disable,target,safe).decision==Decision::Reviewable);CHECK(plan(service,Action::DeleteEntry,target,safe).decision==Decision::Unsupported);target.start=Start::Boot;CHECK(plan(service,Action::ServiceStart,target,safe).decision==Decision::Unsupported);
}
static void processes(){using namespace process_core;
 Identity a{42,0x100000001ull},b{42,0x200000001ull};CHECK(!sameTarget(a,b));CHECK(sameTarget(a,a));ThreadIdentity t{a,12,0x300000001ull},u=t;u.creation++;CHECK(!sameTarget(t,u));u=t;u.owner=b;CHECK(!sameTarget(t,u));
 Safety safe{Knowledge::Known};CHECK(endPolicy(safe,false)==ActionDecision::NeedsConfirmation);CHECK(endPolicy(safe,true)==ActionDecision::NeedsConfirmation);CHECK(endPolicy(Safety{},false)==ActionDecision::Refused);for(int k=0;k<4;++k){auto s=safe;if(k==0)s.self=true;if(k==1)s.owned=true;if(k==2)s.critical=true;if(k==3)s.protectedTarget=true;CHECK(endPolicy(s,false)==ActionDecision::Refused);}
 CpuSample x{a,100,20,10,7,4,true},y{a,200,120,110,7,4,true};auto c=cpu(x,y);CHECK(c.state==SampleState::Valid&&c.percent&&*c.percent==50.0);auto z=y;z.id=b;CHECK(cpu(x,z).state==SampleState::IdentityChanged);z=y;z.topology++;CHECK(cpu(x,z).state==SampleState::TopologyChanged);z=y;z.logicalProcessors=0;CHECK(cpu(x,z).state==SampleState::InvalidTopology);z=y;z.wholeMachine=false;CHECK(cpu(x,z).state==SampleState::InvalidTopology);z=y;z.monotonic100ns=100;CHECK(cpu(x,z).state==SampleState::InvalidInterval);z=y;z.kernel100ns=19;CHECK(cpu(x,z).state==SampleState::CounterRegression);CHECK(!delta(9,8));CHECK(delta(8,9)&&*delta(8,9)==1);
 x={a,1,0,0,1,1,true};y={a,2,(std::numeric_limits<std::uint64_t>::max)(),1,1,1,true};CHECK(cpu(x,y).state==SampleState::Inconsistent);Baseline baseline;CHECK(baseline.observe(x).state==SampleState::Initial);baseline.observe(y);baseline.reset();CHECK(baseline.observe(x).state==SampleState::Initial);
 History h(2,100);CHECK(h.update({a},1,true).accepted);CHECK(h.current().size()==1);auto v=h.update({b},2,true);CHECK(v.created.size()==1&&v.exited.size()==1&&v.exited[0]==a);CHECK(h.exited().size()==1);auto partial=h.update({},3,false);CHECK(partial.accepted&&partial.exited.empty()&&h.current().size()==1);auto bad=h.update({b,b},4,true);CHECK(!bad.accepted&&h.current().size()==1);h.update({},5,true);CHECK(h.exited().size()==2);h.update({{9,9}},6,true);h.update({},7,true);CHECK(h.exited().size()==2);h.update({},107,true);CHECK(h.exited().empty());
 std::vector<Identity> many;std::vector<Row> rows;for(std::uint32_t i=0;i<100000;++i){many.push_back({i+1,0x100000000ull+i});rows.push_back({many.back(),u"name",u"path",u"user",u"publisher",i%2?Knowledge::Known:Knowledge::Pending});}History large;auto first=large.update(many,1,true);CHECK(first.accepted&&first.created.size()==many.size());CHECK(first.work.comparisons<5000000&&first.work.visits<=300000);auto second=large.update(many,2,true);CHECK(second.accepted&&second.created.empty()&&second.exited.empty());CHECK(second.work.comparisons<10000000&&second.work.visits<=400000);auto filtered=filter(rows,{{Field::Signer,Mode::Include,u"publisher"},{Field::Name,Mode::Highlight,u"name"}});CHECK(filtered.rows.size()==50000&&filtered.highlighted.size()==50000);CHECK(filtered.work.visits==100000);auto excluded=filter(rows,{{Field::Name,Mode::Include,u"name"},{Field::Path,Mode::Exclude,u"path"}});CHECK(excluded.rows.empty());std::printf("100k history comparisons=%llu visits=%llu; filter visits=%llu\n",static_cast<unsigned long long>(second.work.comparisons),static_cast<unsigned long long>(second.work.visits),static_cast<unsigned long long>(filtered.work.visits));
}
static void startupEdges(){using namespace startup_core;
 Snapshot s{RegistryId{u"target",u"Run",u"",Hive::Machine,View::Native64},RegistryState{true,1,{0,255,0,128}},State::Known,{}};
 auto modified=s;modified.revision[31]=1;CHECK(!sameSnapshot(s,modified));modified=s;modified.state=State::Stale;CHECK(!sameSnapshot(s,modified));
 Safety safe{State::Known};auto off=std::get<RegistryState>(s.raw);off.present=false;auto reviewed=plan(s,Action::DeleteEntry,off,safe);CHECK(reviewed.decision==Decision::Reviewable);std::get<RegistryState>(s.raw).bytes[1]=2;CHECK(reviewed.plan&&std::get<RegistryState>(reviewed.plan->expected.raw).bytes[1]==255);
 auto invalid=s;invalid.id=TaskId{u"target",u"/task"};CHECK(plan(invalid,Action::Disable,off,safe).decision==Decision::InvalidTransition);
 CHECK(plan(s,static_cast<Action>(255),off,safe).decision==Decision::Unsupported);
 Snapshot task{TaskId{u"target",u"/task"},TaskState{true,true,true,u"definition",u"user",{u"logon",u"timer"}},State::Known,{}};auto removed=std::get<TaskState>(task.raw);removed.present=false;CHECK(plan(task,Action::DeleteEntry,removed,safe).decision==Decision::Reviewable);auto altered=removed;altered.triggers.pop_back();CHECK(plan(task,Action::DeleteEntry,altered,safe).decision==Decision::InvalidTransition);
 Snapshot service{ServiceId{u"target",u"ordinary"},ServiceState{Start::Disabled,false,u"image",u"user",{0,1}},State::Known,{}};safe.ordinaryService=true;safe.verifiedNonMicrosoft=true;
 auto manual=std::get<ServiceState>(service.raw);manual.start=Start::Manual;CHECK(plan(service,Action::Enable,manual,safe).decision==Decision::Reviewable);manual.delayed=true;CHECK(plan(service,Action::Enable,manual,safe).decision==Decision::InvalidTransition);manual.start=Start::Automatic;CHECK(plan(service,Action::Enable,manual,safe).decision==Decision::Reviewable);manual.configuration.push_back(2);CHECK(plan(service,Action::Enable,manual,safe).decision==Decision::InvalidTransition);
 std::get<ServiceState>(service.raw).start=Start::Boot;CHECK(plan(service,Action::ServiceStart,manual,safe).decision==Decision::Unsupported);
 std::get<ServiceState>(service.raw).start=static_cast<Start>(255);manual.configuration=std::get<ServiceState>(service.raw).configuration;manual.start=Start::Manual;manual.delayed=false;CHECK(plan(service,Action::ServiceStart,manual,safe).decision==Decision::Unsupported);
}
static void processEdges(){using namespace process_core;
 Identity id{1,0x8000000000000001ull};const auto max=(std::numeric_limits<std::uint64_t>::max)();
 CpuSample a{id,10,max-50,0,1,1,true},b{id,110,max,0,1,1,true};auto valid=cpu(a,b);CHECK(valid.percent&&*valid.percent==50.0);b.kernel100ns=a.kernel100ns;CHECK(cpu(a,b).percent&&*cpu(a,b).percent==0.0);b.monotonic100ns=9;CHECK(cpu(a,b).state==SampleState::InvalidInterval);b=a;b.monotonic100ns=110;b.logicalProcessors=2;CHECK(cpu(a,b).state==SampleState::TopologyChanged);
 a={id,0,0,0,1,2,true};b={id,max,max,max,1,2,true};valid=cpu(a,b);CHECK(valid.state==SampleState::Valid&&valid.percent&&*valid.percent==100.0);
 const std::uint64_t exactBoundary=1ull<<53;a={id,0,0,0,1,1,true};b={id,exactBoundary,exactBoundary+1,0,1,1,true};CHECK(cpu(a,b).state==SampleState::Inconsistent&&!cpu(a,b).percent);
 a={id,0,0,0,1,1,true};b={id,10,9,1,1,1,true};CHECK(cpu(a,b).state==SampleState::Valid&&cpu(a,b).percent&&*cpu(a,b).percent==100.0);b.user100ns=2;CHECK(cpu(a,b).state==SampleState::Inconsistent);b={id,max,max-1,max-1,1,1,true};CHECK(cpu(a,b).state==SampleState::Inconsistent);a.logicalProcessors=2;b.logicalProcessors=2;CHECK(cpu(a,b).state==SampleState::Valid);
 Baseline baseline;baseline.observe({id,100,100,100,1,4,true});CHECK(baseline.observe({id,200,1,1,1,4,true}).state==SampleState::CounterRegression);CHECK(baseline.observe({id,300,101,101,1,4,true}).state==SampleState::Valid);
 History history(1,10);history.update({id},100,true);CHECK(!history.update({},99,true).accepted&&history.current().size()==1);history.update({},101,true);history.update({},110,true);CHECK(history.exited().size()==1);history.update({},111,true);CHECK(history.exited().empty());History noHistory(0,10);noHistory.update({id},1,true);noHistory.update({},2,true);CHECK(noHistory.exited().empty());
 std::vector<Row> rows{{id,u"\u0130\u4e2d",std::u16string(u"a\0b",3),u"user",u"unknown",Knowledge::Denied},{{2,2},u"other",u"c",u"user",u"known",Knowledge::Known}};
 auto matches=filter(rows,{{Field::Name,Mode::Include,u"\u4e2d"},{Field::Name,Mode::Include,u"other"},{Field::User,Mode::Include,u"user"}});CHECK(matches.rows.size()==2);matches=filter(rows,{{Field::Path,Mode::Include,std::u16string(u"\0b",2)}});CHECK(matches.rows.size()==1&&matches.rows[0]==0);matches=filter(rows,{{Field::Signer,Mode::Include,u"unknown"}});CHECK(matches.rows.empty());matches=filter(rows,{{Field::Name,Mode::Highlight,u"other"}});CHECK(matches.rows.size()==2&&matches.highlighted.size()==1&&matches.highlighted[0]==1);CHECK(matches.work.comparisons==2);
}
static void partialReuse(){using namespace process_core;
 const Identity old{42,100},replacement{42,200},unseen{7,10};History h;
 CHECK(h.update({old,unseen},1,true).accepted);
 const auto reused=h.update({replacement},2,false);
 CHECK(reused.accepted&&reused.created.size()==1&&reused.created[0]==replacement);
 CHECK(reused.exited.size()==1&&reused.exited[0]==old);
 CHECK(h.current().size()==2&&h.current()[0]==unseen&&h.current()[1]==replacement);
 CHECK(h.exited().size()==1&&h.exited()[0].id==old);
 const auto saved=h.current();const auto count=h.exited().size();
 const auto contradictory=h.update({old,replacement},3,false);
 CHECK(!contradictory.accepted&&contradictory.created.empty()&&contradictory.exited.empty());
 CHECK(h.current()==saved&&h.exited().size()==count);
 CHECK(!h.update({old,replacement},3,true).accepted&&h.current()==saved);
 const auto absent=h.update({},4,false);CHECK(absent.accepted&&absent.exited.empty()&&h.current()==saved);
}
int main(){startup();processes();startupEdges();processEdges();partialReuse();std::printf("%s (%d failures)\n",failures?"FAIL":"PASS",failures);return failures?1:0;}
