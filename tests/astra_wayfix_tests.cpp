#define WINDOWS_FIXES_INERT
#include "../src/windows_fixes_core.hpp"
#include <cstdio>
using namespace fixes;
static int failed;
#define CHECK(e) do { if (!(e)) { std::printf("line %d: %s\n", __LINE__, #e); ++failed; } } while (0)

static void persistenceFailure(){
 fake::reset();
 wayfix_undo::Store store;store.clear();
 std::string persisted;
 bool failCompletion=false;
 wayfix_undo::Store::allowSave=[&](const auto& r){
  if(failCompletion&&r.changes.front()->state==ChangeState::Undone)return false;
  persisted=wayfix_undo::serialise(r);return true;
 };
 auto record=std::make_shared<wayfix_undo::Run>();
 record->id=job_findings::detail::newId();record->createdMs=job_findings::detail::nowMs();
 fake::services()[L"test"]=SERVICE_DEMAND_START;
 Fix service{42,L"Service",L"",{{StepKind::ServiceStartType,L"test",L"",SERVICE_AUTO_START}}};
 Saver saver{record,store,L"fixture"};std::vector<journal::Entry> session;
 CHECK(run(service,session,0,&saver).ok&&!saver.failed&&session.size()==1);
 if(!saver.failed&&session.size()==1){
  failCompletion=true;
  CHECK(journal::undo(session.front())==0&&record->undoSaveFailed&&fake::services()[L"test"]==SERVICE_DEMAND_START);
  auto saved=std::make_shared<wayfix_undo::Run>();
  CHECK(wayfix_undo::parse(persisted,*saved)&&saved->changes.size()==1);
  CHECK(!saved->changes.empty()&&saved->changes.front()->state==ChangeState::Undoing&&entriesFor(saved,store).empty());
 }
 wayfix_undo::Store::allowSave={};store.clear();
}
static void offlineServicing(){
 const std::wstring windows=L"D:\\Windows",config=windows+L"\\System32\\config\\SYSTEM";
 for(bool refuse:{false,true}){
  fake::reset();
  fake::keys()[config+L"\\Select"][L"Current"]=dwordVal(1);
  fake::keys()[config+L"\\ControlSet001"];
  CHECK(offline::open(windows)==0);
  repair::target={true,L"D:\\",windows};
  fake::files()[L"E:\\sources\\install.wim"]="fixture";
  bool dismRead=false,sfcRan=false;
  fake::outputs().push_back({L"/Get-CurrentEdition",{{L"Image Version: 10.0.19045\r\nCurrent Edition : Enterprise\r\n"},0,[&]{
   dismRead=true;CHECK(fake::hives().empty()&&offline::map(L"HKLM\\SOFTWARE\\Fixture").empty());
  }}});
  fake::outputs().push_back({L"/Index:1",{{L"Edition : Enterprise\r\nVersion : 10.0.19045\r\n"},0,{}}});
  fake::outputs().push_back({L"/scannow",{{L"Verification 100% complete."},0,[&]{
   sfcRan=true;CHECK(fake::hives().empty());
   fake::files()[windowsDir()+L"\\Temp\\WayFix-sfc.log"]="[SR] Verify complete\r\n";
  }}});
  std::vector<journal::Entry> session;
  Fix registry{42,L"Offline registry",L"",{{StepKind::RegistrySet,L"HKLM\\SYSTEM\\CurrentControlSet\\Fixture",L"v",7}}};
  CHECK(run(registry,session).ok&&fake::hives().size()==2);
  if(refuse)fake::failAt()=fake::calls()+1;
  const Fix servicing{9020,L"System File Repair",L"",{{StepKind::SystemFileRepair,L""}}};
  const auto result=run(servicing,session);
  if(refuse)CHECK(!result.ok&&result.error==ERROR_BUSY&&!dismRead&&!sfcRan&&offline::map(L"HKLM\\SOFTWARE\\Fixture").empty());
  else CHECK(result.ok&&dismRead&&sfcRan&&fake::hives().size()==2&&offline::state().on);
  CHECK(offline::close()==0);
  offline::state().suspended=false;repair::target={};
 }
}
static void guardedPendingAttributes(){
 fake::reset();
 const std::wstring path=L"C:\\Test\\file";
 fake::attrs()[path]=FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM;
 const auto runRecord=std::make_shared<wayfix_undo::Run>();
 runRecord->id=job_findings::detail::newId();runRecord->createdMs=job_findings::detail::nowMs();
 wayfix_undo::Store store;store.clear();
 Saver saver{runRecord,store,L"fixture"};std::vector<journal::Entry> session;
 const Fix f{3287,L"Attributes",L"",{{StepKind::FileAttributes,L"C:\\Test",L"unhide",FILE_ATTRIBUTE_HIDDEN}}};
 CHECK(run(f,session,0,&saver).ok&&runRecord->changes.size()==1);
 if(runRecord->changes.empty())return;
 wayfix_undo::Run saved;
 CHECK(wayfix_undo::parse(wayfix_undo::serialise(*runRecord),saved)&&!saved.damaged&&saved.changes.size()==1);
 if(saved.changes.empty())return;
 auto pending=*saved.changes.front();pending.state=ChangeState::Pending;
 CHECK(settle(pending));
 ++fake::fileIdentities()[path];
 CHECK(putBack(*saved.changes.front())!=0&&fake::attrs()[path]==FILE_ATTRIBUTE_SYSTEM);
 CHECK(!settle(pending));
 store.clear();
}
int main(){
 for(auto state:{ChangeState::Pending,ChangeState::Done}){
  fake::reset();auto& cc=fake::keys()[crashKey];cc[L"CrashDumpEnabled"]=dwordVal(0);
  Fix f{kCrashDumpFix,L"Crash Dump Setup",L"",scan(kCrashDumpFix)};
  auto record=std::make_shared<wayfix_undo::Run>();
  record->id=job_findings::detail::newId();record->createdMs=job_findings::detail::nowMs();
  wayfix_undo::Store store;store.clear();Saver sv{record,store};
  wayfix_undo::Store::allowSave=[&](const auto& r){
   if(!r.changes.empty()&&r.changes.front()->state==state)cc[L"MinidumpDir"]=szVal(L"D:\\Changed");
   return true;
  };
  std::vector<journal::Entry> entries;
  auto result=run(f,entries,0,&sv);
  wayfix_undo::Store::allowSave={};
  CHECK(!result.ok&&result.error==(state==ChangeState::Done?ERROR_WRITE_FAULT:ERROR_REVISION_MISMATCH));
  CHECK(entries.size()==size_t(state==ChangeState::Done)&&cc.at(L"CrashDumpEnabled").bytes==dwordVal(0).bytes);
  store.clear();
 }
 for(int failure:{1,2}){
  fake::reset();auto& cc=fake::keys()[crashKey];cc[L"CrashDumpEnabled"]=dwordVal(0);
  Fix f{kCrashDumpFix,L"Crash Dump Setup",L"",scan(kCrashDumpFix)};
  std::vector<journal::Entry> session;
  fake::failAt()=failure;auto result=run(f,session);
  CHECK(!result.ok&&result.error==ERROR_ACCESS_DENIED&&result.stepsRun==failure-1&&session.size()==size_t(failure-1));
  CHECK(cc.at(L"CrashDumpEnabled").bytes==dwordVal(0).bytes);
  if(!session.empty())CHECK(!journal::undo(session.front()));
  CHECK(!cc.count(L"MinidumpDir"));
 }
 logLine=[](auto){};
 job_findings::recorder=[](auto&){return job_findings::Saved::Stored;};
 std::vector<journal::Entry> session;
 persistenceFailure();offlineServicing();guardedPendingAttributes();
 const auto get=[](unsigned id)->Fix {for(const auto& f:catalog())if(f.id==id)return f;std::abort();};

 fake::reset();
 const auto pl=profileList()+L"\\";
 fake::keys()[pl+L"random.bak"][L"ProfileImagePath"]=szVal(L"C:" L"\\Users\\Old");
 fake::keys()[pl+L"S-1-5-21-1-2-3-1001.bak"][L"ProfileImagePath"]=szVal(L"C:" L"\\Users\\Old");
 fake::keys()[pl+L"S-1-5-21-1-2-3-1001"][L"ProfileImagePath"]=szVal(L"C:" L"\\Users\\Working");
 CHECK(scan(kProfileFix).empty()&&checkFix(get(kProfileFix)).health!=Health::Problem);
 fake::profileText()=L"C:" L"\\Users\\TEMP";
 fake::temporarySid()=L"S-1-5-21-1-2-3-1002";
 fake::keys()[pl+fake::temporarySid()][L"ProfileImagePath"]=szVal(fake::profileText());
 fake::keys()[pl+fake::temporarySid()+L".bak"][L"ProfileImagePath"]=szVal(L"C:" L"\\Users\\Original");
 fake::files()[L"C:" L"\\Users\\TEMP\\test"]="temporary";
 fake::files()[L"C:" L"\\Users\\Original\\test"]="original";
 std::wstring notice;
 auto profile=get(kProfileFix);profile.steps=scan(profile.id,&notice);
 CHECK(profile.steps.size()==6&&notice.find(L"left alone")!=notice.npos&&matchesReview(profile));
 CHECK(checkFix(get(kProfileFix)).health==Health::Warning);
 fake::files().erase(L"C:" L"\\Users\\Original\\test");
 CHECK(!matchesReview(profile));

 fake::reset();
 const std::wstring cleanup=L"C:\\Data\\Redirect\\ordinary";
 fake::redirectedRoots().insert(L"C:\\Data\\Redirect");
 fake::files()[cleanup+L"\\keep"]= "present";
 CHECK(fake::fileClear(cleanup)!=0&&fake::files().count(cleanup+L"\\keep"));

 fake::reset();
 const std::wstring boot=L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager";
 auto& value=fake::keys()[boot][L"BootExecute"];
 value=szVal(L"unexpected");
 CHECK(scan(kCheckDiskFix).empty());
 value=multiSzVal({L"autocheck autochk *"});value.bytes.pop_back();
 CHECK(scan(kCheckDiskFix).empty());
 value=multiSzVal({L"tool | boot"});
 auto disk=get(kCheckDiskFix);disk.steps=scan(disk.id);
 CHECK(run(disk,session).ok&&multiSzNames(value).front()==L"tool | boot");
 value=multiSzVal({L"new boot entry"});
 CHECK(!run(disk,session).ok&&multiSzNames(value).front()==L"new boot entry");

 fake::reset();
 session.clear();
 fake::serviceStates()[L"bits"]=SERVICE_STOPPED;
 fake::files()[L"C:\\Data\\source\\keep"]="original";
 fake::failAt()=1;
 Fix service{42,L"Service test",L"",{{StepKind::ServiceControl,L"bits",L"stop"},
  {StepKind::FileOp,L"C:\\Data\\source",L"rename",0,L"old"},
  {StepKind::ServiceControl,L"bits",L"start"}}};
 CHECK(!run(service,session).ok&&fake::serviceStates()[L"bits"]==SERVICE_STOPPED);

 fake::reset();
 CHECK(checkFix(get(kFilterFix)).health==Health::Unknown);
 const auto filter=findFix(kFilterFix);
 CHECK(filter&&review({&*filter}).find(L"Could not check")!=std::wstring::npos);
 Change start;start.kind=ChangeKind::ServiceStart;start.target=L"unreadable";start.oldNumber=3;start.newNumber=2;
 CHECK(putBack(start)!=0&&fake::calls()==0);
 fake::serviceStates()[L"changed"]=SERVICE_PAUSED;
 Change serviceState;serviceState.kind=ChangeKind::ServiceState;serviceState.target=L"changed";
 serviceState.oldNumber=SERVICE_RUNNING;serviceState.newNumber=SERVICE_STOPPED;
 CHECK(putBack(serviceState)!=0&&fake::serviceStates()[L"changed"]==SERVICE_PAUSED);

 fake::reset();session.clear();
 const std::wstring attr=L"C:\\Test\\file";
 fake::attrs()[attr]=FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_ARCHIVE;
 Fix attributes{3287,L"Attributes",L"",{{StepKind::FileAttributes,L"C:\\Test",L"unhide",FILE_ATTRIBUTE_HIDDEN}}};
 CHECK(run(attributes,session).ok&&session.size()==1);
 fake::attrs()[attr]|=FILE_ATTRIBUTE_READONLY;
 CHECK(journal::undo(session.back())==0&&fake::attrs()[attr]==(FILE_ATTRIBUTE_READONLY|FILE_ATTRIBUTE_ARCHIVE|FILE_ATTRIBUTE_HIDDEN));

 fake::reset();session.clear();
 const std::wstring folder=L"C:\\Test\\Source", saved=L"C:\\Test\\Old";
 const Fix rename{9002,L"Rename",L"",{{StepKind::FileOp,folder,L"rename",0,L"Old"}}};
 fake::files()[folder+L"\\old"]="original";
 CHECK(run(rename,session).ok&&session.size()==1);
 fake::files().erase(saved+L"\\old");fake::files()[saved+L"\\replacement"]="different";
 ++fake::fileIdentities()[saved];
 fake::files()[folder+L"\\live"]="current";
 CHECK(journal::undo(session.back())!=0&&fake::files().count(folder+L"\\live")==1);

 auto log=std::make_shared<wayfix_undo::Run>();
 for(unsigned id:{3287u,9028u,9030u,9037u}){
  const auto fix=get(id);
  log->fixes.push_back({id,fix.name,L"account DOMAIN\\PrivateAccount using https://private.example/config",
    L"done under C:" L"\\Users\\PrivateAccount\\private-file",true,true,false,{L"saved first: C:" L"\\Users\\PrivateAccount\\AppData\\backup"}});
 }
 const auto exported=wayfix_undo::logText(*log);
 CHECK(exported.find(L"PrivateAccount")==exported.npos&&exported.find(L"private.example")==exported.npos);

 fake::reset();session.clear();
 auto storeFix=get(9035);
 fake::outputs().push_back({L"Add-AppxPackage",{{L"WayFix Store: 3 attempted, 2 registered, 1 failed. Package.Example"},0,{}}});
 const auto outcome=run(storeFix,session);
 CHECK(!outcome.ok&&outcome.incomplete&&outcome.detail.find(L"Package.Example")!=outcome.detail.npos);
 std::printf(failed?"FAIL: Astra WayFix (%d checks failed)\n":"PASS: Astra WayFix core regressions\n",failed);
 return failed?1:0;
}
