// Findings store tests: a scratch store under %TEMP%, never the technician's Local AppData.
#include "../src/job_findings.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>
using namespace job_findings;
static int failures=0;
static void check(bool ok,const char* what){if(!ok){std::printf("FAIL: %s\n",what);++failures;}}
static const std::wstring jobA=L"0123456789abcdef0123456789abcdef",jobB=L"fedcba9876543210fedcba9876543210";
static Finding make(const std::wstring& job,const wchar_t* summary=L"Disk 0 healthy"){
 Finding f;f.job=job;f.tool=L"Drive Health";f.type=L"disk-health";f.severity=L"info";f.outcome=L"completed";f.summary=summary;return f;
}
static void write(const std::wstring& path,const std::string& bytes){std::ofstream(path,std::ios::binary)<<bytes;}
static void age(const std::wstring& path,std::uint64_t daysAgo){
 HANDLE h=CreateFileW(path.c_str(),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
 FILETIME now{};GetSystemTimeAsFileTime(&now);
 auto t=((std::uint64_t(now.dwHighDateTime)<<32)|now.dwLowDateTime)-daysAgo*24ull*3600*10000000;
 FILETIME old{DWORD(t),DWORD(t>>32)};
 SetFileTime(h,nullptr,nullptr,&old);CloseHandle(h);
}
static std::wstring scratchRoot;
static bool exists(const std::wstring& p){return GetFileAttributesW(p.c_str())!=INVALID_FILE_ATTRIBUTES;}
static size_t count(const std::wstring& folder){
 size_t n=0;WIN32_FIND_DATAW d{};HANDLE h=FindFirstFileW((folder+L"\\*").c_str(),&d);
 if(h==INVALID_HANDLE_VALUE)return 0;
 do{if(!(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))++n;}while(FindNextFileW(h,&d));
 FindClose(h);return n;
}

int main(){
 wchar_t temp[MAX_PATH]{};
 const DWORD length=GetTempPathW(_countof(temp),temp);
 if(!length||length>=_countof(temp)){std::puts("FAIL: could not locate Findings scratch directory");return 1;}
 const std::wstring base=std::wstring(temp)+L"wm-find-"+std::to_wstring(GetCurrentProcessId());
 if(!CreateDirectoryW(base.c_str(),nullptr)){std::puts("FAIL: could not create Findings scratch directory");return 1;}
 const std::wstring root=bench_log::longPathOf(base)+L"\\Findings";
 Store store(root);
 check(!store.sessionOnly(),"a folder store persists");

 // Round trip: id and time filled in, profile path scrubbed, control characters flattened.
 wchar_t profile[MAX_PATH]{};GetEnvironmentVariableW(L"USERPROFILE",profile,MAX_PATH);
 auto f=make(jobA,(std::wstring(L"Report in ")+profile+L"\\Desktop\tsaved\r\n").c_str());
 f.related={jobB};
 check(store.save(f)==Saved::Stored,"save stores");
 check(detail::hexId(f.id)&&f.timeMs>0,"id and time filled in");
 check(f.summary==L"Report in %USERPROFILE%\\Desktop saved","summary scrubbed and flattened");
 check(exists(root+L"\\"+jobA+L"\\"+f.id+L".json"),"one file per finding");
 auto loaded=store.load(jobA);
 check(loaded.findings.size()==1&&loaded.skipped==0&&!loaded.unreadable,"load finds it");
 if(!loaded.findings.empty()){
  const auto& g=loaded.findings[0];
  check(g.id==f.id&&g.timeMs==f.timeMs&&g.tool==f.tool&&g.type==f.type&&g.severity==f.severity&&g.outcome==f.outcome&&
        g.summary==f.summary&&g.related==f.related,"every field round-trips");
 }
 check(store.load(jobB).findings.empty(),"another job sees nothing");

 // Bad input is refused before anything is written.
 auto bad=make(jobA);bad.severity=L"critical";check(store.save(bad)==Saved::Invalid,"unknown severity");
 bad=make(L"..\\escape");check(store.save(bad)==Saved::Invalid,"job id cannot be a path");
 bad=make(jobA);bad.tool=std::wstring(41,L'x');check(store.save(bad)==Saved::Invalid,"tool name too long");
 bad=make(jobA);bad.related={L"nope"};check(store.save(bad)==Saved::Invalid,"related ids are checked");
 auto longOne=make(jobA,std::wstring(5000,L'a').c_str());
 check(store.save(longOne)==Saved::Stored&&longOne.summary.size()==summaryChars,"summary capped");
 auto again=f;check(store.save(again)==Saved::Duplicate,"a duplicate id is refused");
 auto unassignedOne=make(unassigned);check(store.save(unassignedOne)==Saved::Stored,"unassigned findings save");

 // Two tools saving at once: nothing is lost.
 {
  std::vector<std::thread> tools;
  for(int t=0;t<4;++t)tools.emplace_back([&]{for(int i=0;i<50;++i){auto x=make(jobB);Store(root).save(x);}});
  for(auto& t:tools)t.join();
  loaded=store.load(jobB);
  check(loaded.findings.size()==200&&loaded.skipped==0,"200 concurrent saves all load");
 }

 // Damaged, oversized, misplaced and newer records are skipped and counted.
 const auto folderA=root+L"\\"+jobA;
 write(folderA+L"\\aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.json","{\"schema\":1,\"job\":");
 write(folderA+L"\\bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb.json",std::string(recordBytes+1,' '));
 auto moved=make(jobA);moved.id=std::wstring(32,L'c');moved.timeMs=1;
 write(folderA+L"\\dddddddddddddddddddddddddddddddd.json",detail::serialise(moved));
 auto other=make(jobB);other.id=std::wstring(32,L'e');other.timeMs=1;
 write(folderA+L"\\eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee.json",detail::serialise(other));
 write(folderA+L"\\ffffffffffffffffffffffffffffffff.json",
       "{\"schema\":2,\"job\":\"0123456789abcdef0123456789abcdef\",\"colour\":\"red\"}");
 const auto supportFile=folderA+L"\\support.json";
 write(supportFile,std::string(capBytes+1,'s'));
 loaded=store.load(jobA);
 check(loaded.findings.size()==2&&loaded.skipped==4&&loaded.newer==1,"bad records skipped, newer counted");
 for(size_t i=1;i<loaded.findings.size();++i)check(loaded.findings[i-1].timeMs<=loaded.findings[i].timeMs,"oldest first");

 // Retention: 30 days, and half-written files after an hour.
 const auto oldFile=folderA+L"\\dddddddddddddddddddddddddddddddd.json";
 age(oldFile,31);
 const auto staleWrite=folderA+L"\\"+std::wstring(32,L'1')+L".json.waymark-report-1-2-3";
 const auto activeWrite=folderA+L"\\"+std::wstring(32,L'2')+L".json.waymark-report-1-2-4";
 const auto otherWrite=folderA+L"\\support.json.waymark-report-1-2-3";
 write(staleWrite,"partial");age(staleWrite,1);
 write(activeWrite,"in progress");
 write(otherWrite,"supporting data");age(otherWrite,31);
 store.prune();
 check(!exists(oldFile),"31-day-old finding pruned");
 check(!exists(staleWrite),"stale half-written file pruned");
 check(exists(activeWrite),"a write in progress is kept");
 check(exists(otherWrite),"retention preserves noncanonical temporary names");
 check(exists(folderA+L"\\"+f.id+L".json"),"recent finding kept");

 // Size cap: the oldest go first until 5 MB.
 const auto bulk=root+L"\\"+std::wstring(32,L'9');
 CreateDirectoryW(bulk.c_str(),nullptr);
 const auto bulkFile=[&](int i){return bulk+L"\\"+std::wstring(28,L'0')+std::to_wstring(1000+i)+L".json";};
 for(int i=0;i<400;++i){
  const auto p=bulkFile(i);
  write(p,std::string(16*1024,'x'));age(p,std::uint64_t(25-i/20));
 }
 store.prune();
 std::vector<detail::Entry> files;std::vector<std::wstring> folders;detail::entries(root,files,folders,true);
 std::uint64_t total=0;for(const auto& e:files)total+=e.bytes;
 check(total<=capBytes&&total>capBytes-64*1024,"store trimmed to 5 MB");
 check(!exists(bulkFile(0))&&exists(bulkFile(399)),"oldest removed first");
 check(exists(supportFile),"size pruning preserves supporting files");

 // A junction in place of the store is never followed.
 const auto target=base+L"\\elsewhere",link=base+L"\\linked";
 CreateDirectoryW(target.c_str(),nullptr);
 _wsystem((L"mklink /J \""+link+L"\" \""+target+L"\" >nul").c_str());
 if(exists(link)){
  Store linked(link);
  auto x=make(jobA);
  check(linked.save(x)==Saved::Failed,"save refuses a junction");
  check(count(target)==0,"nothing written through the junction");
  check(linked.load(jobA).findings.empty(),"load reads nothing through a junction");
  RemoveDirectoryW(link.c_str());
 }else check(false,"junction fixture");
 // A job folder that is a junction is refused too.
 const std::wstring jobC(32,L'1');
 const auto jobLink=root+L"\\"+jobC;
 _wsystem((L"mklink /J \""+jobLink+L"\" \""+target+L"\" >nul").c_str());
 if(exists(jobLink)){
  auto x=make(jobC);
  check(store.save(x)==Saved::Failed&&count(target)==0,"save refuses a junction job folder");
  check(store.load(jobC).unreadable,"load reports a junction job folder");
  RemoveDirectoryW(jobLink.c_str());
 }else check(false,"job junction fixture");

 // Session only (WinPE, no Local AppData): kept in this process.
 Store session;
 auto s=make(jobA);
 check(session.sessionOnly()&&session.save(s)==Saved::SessionOnly,"session save");
 check(session.load(jobA).findings.size()==1,"session load");
 check(session.clear()&&session.load(jobA).findings.empty(),"session clear");

 // Clear history removes owned files and empty job folders.
 check(store.clear(),"clear succeeds");
 files.clear();folders.clear();detail::entries(root,files,folders,true);
 check(files.empty()&&folders==std::vector<std::wstring>{folderA}&&!exists(bulk),
       "clear removes owned data and empty job folders");
 check(exists(supportFile)&&exists(otherWrite),"clear preserves supporting files");
 check(store.load(jobA).findings.empty()&&!store.load(jobA).unreadable,"empty store reads as empty");

 // Writers: the current job comes from settings.ini; a keyed result is saved once.
 const std::wstring local=base+L"\\local";
 CreateDirectoryW(local.c_str(),nullptr);
 SetEnvironmentVariableW(L"LOCALAPPDATA",local.c_str());
 check(currentJob()==unassigned,"no settings: unassigned");
 const auto ini=waymark_local::settingsFile();
 WritePrivateProfileStringW(L"Findings",L"Job",jobB.c_str(),ini.c_str());
 check(currentJob()==jobB,"current job read from settings");
 WritePrivateProfileStringW(L"Findings",L"Job",L"..\\..\\x",ini.c_str());
 check(currentJob()==unassigned,"a job value that is not an id is ignored");
 WritePrivateProfileStringW(L"Findings",L"Job",jobA.c_str(),ini.c_str());
 check(keyId(L"a")==keyId(L"a")&&detail::hexId(keyId(L"a"))&&keyId(L"a")!=keyId(L"b"),"key ids are stable and distinct");
 scratchRoot=root;
 {
  static std::wstring received;
  const auto original=recorder;
  recorder=[](Finding& f){received=f.id;return Saved::Invalid;};
  const std::wstring pattern=L"Windows Update recorded failures|12345";
  recordForJob(jobA,L"WayLog",L"event-pattern",L"warning",L"2 entries",L"Update failed",pattern);
  check(received==keyId(jobA+L"|WayLog|event-pattern|"+pattern),"WayLog return link matches the recorded finding");
  recorder=original;
 }
 recorder=[](Finding& x){return Store(scratchRoot).save(x);};
 check(record(L"Drive Health",L"disk-health",L"problem",L"Replace",L"Disk 0: Replace.",L"disk0|2")==Saved::Stored,"keyed record stored");
 check(record(L"Drive Health",L"disk-health",L"problem",L"Replace",L"Disk 0: Replace.",L"disk0|2")==Saved::Duplicate,"same key saved once");
 check(record(L"WayFix",L"repair",L"info",L"done",L"Fix: done.")==Saved::Stored&&record(L"WayFix",L"repair",L"info",L"done",L"Fix: done.")==Saved::Stored,
       "unkeyed records are each saved");
 check(store.load(jobA).findings.size()==3,"records land in the current job");
 {const auto list=store.jobs();check(list.size()==1&&list[0].id==jobA&&list[0].label.empty(),
                                    "findings keep a job visible without job.json");}
 check(record(L"Drive Health",L"disk/health",L"problem",L"x",L"y")==Saved::Invalid,"bad words refused");
 check(std::wstring(severityOf(-1))==L"info"&&std::wstring(severityOf(1))==L"warning"&&std::wstring(severityOf(3))==L"problem","severity words");
 check(store.clear(),"clear after writers");

 // Step C: jobs, the current job, Home's order and the report.
 auto j1=store.newJob(L"Ticket 4471\r\nsecond line");
 const auto j2=store.newJob(std::wstring(60,L'x'));
 check(detail::hexId(j1.id)&&j1.label==L"Ticket 4471 second line","a job gets an id and a one-line label");
 check(j2.label.size()==labelChars,"long labels are cut");
 check(exists(root+L"\\"+j1.id+L"\\job.json"),"job.json written");
 // Persist distinct times so the check also works when both jobs are created in the same millisecond.
 j1.createdMs=j2.createdMs-1000;
 write(root+L"\\"+j1.id+L"\\job.json",detail::serialiseJob(j1));
 {const auto list=store.jobs();check(list.size()==2&&list[0].id==j2.id&&list[1].id==j1.id,"jobs listed newest first");}
 write(root+L"\\"+j2.id+L"\\job.json","{\"schema\":1,\"id\":\"bad");
 {bool found=false;for(const auto& j:store.jobs())if(j.id==j2.id)found=j.label.empty()&&j.createdMs;check(found,"a damaged job.json keeps the job without a label");}
 check(setCurrentJob(j1.id)&&currentJob()==j1.id,"Home picks a job");
 check(setCurrentJob(unassigned)&&currentJob()==unassigned,"No job clears it");
 check(!setCurrentJob(L"..\\x"),"a bad job id is refused");
 setCurrentJob(j1.id);
 check(record(L"WDIAG",L"diagnostic-run",L"info",L"passed",L"Quick check: All batches passed")==Saved::Stored&&
       record(L"Drive Health",L"disk-health",L"problem",L"Replace",L"Disk 0: Replace.",L"d0")==Saved::Stored,"records land in the picked job");
 auto jobLoad=store.load(j1.id);
 check(jobLoad.findings.size()==2&&jobLoad.skipped==0,"job.json is not read as a finding");
 Finding older=make(j1.id);older.severity=L"warning";older.timeMs=1000;Finding newer=make(j1.id);newer.severity=L"warning";newer.timeMs=2000;
 if(jobLoad.findings.size()==2){auto ranked=top({jobLoad.findings[0],older,jobLoad.findings[1],newer},3);
  check(ranked.size()==3&&ranked[0].severity==L"problem"&&ranked[1].timeMs==2000&&ranked[2].timeMs==1000,"problems first, then warnings, newest first");}
 setCurrentJob(unassigned);
 check(record(L"WayFix",L"repair",L"info",L"done",L"Fix: done.")==Saved::Stored,"an unassigned finding");
 const auto spare=store.load(unassigned).findings;
 const auto text=reportText(j1,jobLoad.findings,{},L"0.9.9",5000);
 check(text==reportText(j1,jobLoad.findings,{},L"0.9.9",5000),"the same snapshot gives the same report");
 check(text.find(L"Ticket 4471")!=text.npos&&text.find(L"Disk 0: Replace.")!=text.npos&&text.find(L"Fix: done.")==text.npos,"only the job's findings");
 check(jobLoad.findings.size()==2&&(text.find(L"Drive Health")<text.find(L"WDIAG")||jobLoad.findings[0].tool==L"WDIAG"),"time order");
 const auto both=reportText(j1,jobLoad.findings,spare,L"0.9.9",5000);
 check(both.find(L"Fix: done.")!=both.npos&&both.find(L"(unassigned)")!=both.npos&&both.find(L"1 unassigned, included")!=both.npos,"ticked unassigned findings are marked");
 Finding leak=make(j1.id,(std::wstring(L"Saved to ")+profile+L"\\x.txt").c_str());leak.timeMs=3000;
 check(reportText(j1,{leak},{},L"0.9.9",5000).find(profile)==std::wstring::npos,"the report redacts profile paths again");
 check(reportText(Job{},{},{},L"0.9.9",5000).find(L"No findings were saved")!=std::wstring::npos,"empty report says so");
 {Finding cause=make(j1.id,L"Windows Update failed 3 times");cause.tool=L"WayLog";cause.timeMs=1000;cause.id=std::wstring(32,L'1');
  Finding fixed=make(j1.id,L"Windows Update Fix: done.");fixed.tool=L"WayFix";fixed.timeMs=2000;fixed.id=std::wstring(32,L'2');fixed.related={cause.id,std::wstring(32,L'f')};
  const auto linked=reportText(j1,{cause,fixed},{},L"0.9.9",5000);
  check(linked.find(L"    after WayLog: Windows Update failed 3 times")!=linked.npos,"a repair names the finding that led to it");
  check(reportText(j1,{fixed},{},L"0.9.9",5000).find(L"after ")==std::wstring::npos,"a link to a finding outside the report is left out");}
 {const auto name=reportFileName(5000);check(name.rfind(L"Waymark job report ",0)==0&&name.find(j1.id)==name.npos&&name.find(L"Ticket")==name.npos,"report file name has no identifiers");}
 check(store.clear()&&store.jobs().empty(),"Clear history removes jobs too");
 Store pe;
 const auto sj=pe.newJob(L"PE");
 check(detail::hexId(sj.id)&&pe.jobs().size()==1&&pe.clear()&&pe.jobs().empty(),"session jobs");
 DeleteFileW(ini.c_str());RemoveDirectoryW((local+L"\\Waymark").c_str());RemoveDirectoryW(local.c_str());

 DeleteFileW(supportFile.c_str());DeleteFileW(otherWrite.c_str());RemoveDirectoryW(folderA.c_str());
 RemoveDirectoryW(root.c_str());RemoveDirectoryW(target.c_str());RemoveDirectoryW(base.c_str());
 if(failures){std::printf("job findings: %d failed\n",failures);return 1;}
 std::printf("job findings: all passed\n");
 return 0;
}
