#include "../src/finding_steps.hpp"
#include "../src/windows_fixes_core.hpp"
#include <cassert>
#include <iostream>
using namespace win_events;
static Event ev(const wchar_t* log,const wchar_t* provider,unsigned id,int level=2){Event e;e.log=log;e.provider=provider;e.id=id;e.level=level;return e;}

static void scanFindings(const std::vector<Event>& events){
 auto clean=[](const std::wstring& text){
  assert(text.find_first_of(L"%<>{}")==text.npos);
  for(auto marker:{L"Microsoft-Windows-",L"Kernel-Power",L"WHEA-Logger",L"storport",L"BugcheckCode",L"bla bla",L"&lt;",L"placeholder",L"the the",L"debug:"})
   assert(!has(text,marker));
 };
 for(const auto& f:incidents(events,findings(events))){
  clean(findingText(f));clean(f.meaning);clean(f.advice);clean(f.driveDetail);clean(f.driveName);
  for(auto& line:f.lines)clean(line);
  for(auto& label:f.related)clean(label);
  for(auto i:f.members){clean(eventLine(events[i]));clean(help(events[i]).meaning);clean(help(events[i]).advice);}
 }
}
void timelineFixtures(){
 constexpr auto minute=ticksPerMinute,hour=ticksPerHour;
 constexpr std::int64_t start=134090954400000000;
 const auto make=[&](const wchar_t* provider,unsigned id,std::int64_t offset,const std::wstring& message=L"",int level=2){
  auto e=ev(L"System",provider,id,level);e.time=start+offset;e.message=message;return e;
 };
 const auto one=[](const std::vector<Event>& events,Action action,std::size_t count){
  scanFindings(events);
  const auto result=timelineFindings(events);
  assert(result.size()==1&&result[0].action==action&&result[0].members.size()==count);
  assert(result[0].meaning.find(L"likely")!=std::wstring::npos);
  return result[0];
 };
 const auto write=make(L"Application Popup",26,0,LR"(Delayed Write Failed for "E:\report.txt")");
 const auto flush=make(L"Ntfs",140,minute,LR"(Failed to flush the transaction log on volume E:.)");
 auto wrong=flush;wrong.message=L"Failed to flush the transaction log on volume D:.";
 assert(timelineFindings({write,wrong}).empty());
 auto distant=flush;distant.time+=4*minute;
 assert(timelineFindings({write,distant}).empty());
 std::vector<Event> drive;
 for(int i=0;i<14;++i){
  auto e=write;e.time+=i*minute/14;
  e.message=L"Delayed Write Failed for \"E:\\\\"+(i?L"report"+std::to_wstring(i)+L".txt":L"$Mft")+L"\"";
  drive.push_back(e);
 }
 drive.push_back(flush);
 for(int i=0;i<4;++i)drive.push_back(make(L"Ntfs",55,hour+i*minute,L"Corruption on volume D:."));
 std::reverse(drive.begin(),drive.end());
 const auto burst=one(drive,Action::DriveHealth,19);
 auto pathWrite=write;pathWrite.message=LR"(Delayed Write Failed for "\Device\HarddiskVolume4\$Mft")";
 auto namedFlush=flush;namedFlush.message=LR"(VolumeId: E:, DeviceName: \Device\HarddiskVolume4)";
 assert(one({pathWrite,namedFlush},Action::DriveHealth,2).label.find(L"E:")!=std::wstring::npos);
 assert(burst.meaning.find(L"14")!=std::wstring::npos&&burst.meaning.find(L"file table")!=std::wstring::npos&&
        burst.meaning.find(L"D:")!=std::wstring::npos&&burst.meaning.find(L"4 later")!=std::wstring::npos);
 assert(findings(drive).front().members==burst.members);
 {
  std::vector<Event> photo(332,write);
  photo.insert(photo.end(),12,flush);
  const auto patterns=findings(photo);
  const auto cards=incidents(photo,patterns);
  assert(cards.size()==1&&cards.front().times==344&&cards.front().lines.size()==344&&!cards.front().related.empty());
  auto extra=patterns;
  extra[0].members={0,1};extra[1].members={1,2,3};extra[1].lines={L"timeline"};
  extra.resize(2);Finding broad;broad.members={2,3,4};extra.push_back(broad);
  const auto split=incidents(photo,extra);
  assert(split.size()==2&&split[0].times==4&&split[0].related.size()==2&&split[1].members==std::vector<std::size_t>{4});
  assert(patterns.size()>1&&patterns.front().members.size()==344);
  assert(patterns[1].members.size()==patterns[1].times&&patterns[1].members.front()<344);
  assert(groupRows(photo).size()==2&&groupRows(photo,{},L"TRANSACTION").front().times==12);
  assert(groupRows(photo,{},L"unrelated").empty());
 }
 auto healthy=make(L"Microsoft-Windows-Ntfs",98,2*hour,L"Volume D: is healthy. No action is needed.",4);
 healthy.corruptionState=L"0";
 drive.push_back(healthy);
 assert(one(drive,Action::DriveHealth,19).members.size()==19);
 healthy.corruptionState=L"1";healthy.message=L"Volume D: requires a repair.";
 drive.back()=healthy;
 one(drive,Action::DriveHealth,20);
 auto guidDisk=make(L"Ntfs",55,minute,L"Corruption on Volume{00112233-4455-6677-8899-aabbccddeeff}.");
 scanFindings({guidDisk});
 assert(eventLine(guidDisk).find(L'{')==std::wstring::npos);
 const auto whea=make(L"Microsoft-Windows-WHEA-Logger",18,0);
 const auto crash=make(L"Microsoft-Windows-Kernel-Power",41,4*minute);
 const auto report=make(L"EventLog",6008,4*minute);
 one({crash,whea,report},Action::Diagnostics,3);
 auto lateCrash=crash;lateCrash.time+=2*minute;
 assert(timelineFindings({whea,lateCrash}).empty());
 const auto reset=make(L"storport",129,0,L"",3);
 const auto retry=make(L"disk",153,hour,L"",3);
 const auto second=make(L"Microsoft-Windows-WER-SystemErrorReporting",1001,hour+9*minute);
 one({crash,reset,retry,second,report},Action::DriveHealth,5);
 assert(timelineFindings({crash,reset,report}).empty());
 auto nextShutdown=crash;nextShutdown.time+=3*minute;
 assert(timelineFindings({reset,crash,nextShutdown}).empty());
 auto lateRestart=second;lateRestart.time+=2*minute;
 assert(timelineFindings({crash,reset,retry,lateRestart}).empty());
 auto install=make(L"Microsoft-Windows-UserPnp",20001,0,L"Driver installation for graphics adapter",4);
 const auto display=make(L"Display",4101,hour);
 auto again=display;again.time+=hour;
 one({again,display,install},Action::Recovery,3);
 again.time=start+49*hour;
 assert(timelineFindings({install,display,again}).empty());
 install.message=L"Driver installation concluded.";
 install.classGuid=L"{4d36e968-e325-11ce-bfc1-08002be10318}";
 again.time=start+2*hour;
 one({install,display,again},Action::Recovery,3);
 install.classGuid.clear();
 install.message=L"Driver installation for network adapter";
 assert(timelineFindings({install,display,make(L"Display",4101,2*hour)}).empty());
 auto power=crash;power.bugcheckCode=L"0";
 const auto battery=make(L"Microsoft-Windows-Kernel-Power",524,2*minute,L"Critical battery trigger met",4);
 const auto noDump=one({power,battery},Action::Diagnostics,2);
 assert(noDump.meaning.find(L"battery")!=std::wstring::npos);
 auto nonzero=power;nonzero.bugcheckCode=L"10";
 assert(timelineFindings({nonzero,battery}).empty());
 auto dump=second;dump.time=power.time+minute;
 assert(timelineFindings({power,battery,dump}).empty());
 assert(timelineFindings({power,make(L"volmgr",46,power.time-start)}).empty());
 const std::wstring lead=L"Installation Failure: Windows failed to install the following update with error ";
 const auto update=make(L"Microsoft-Windows-WindowsUpdateClient",20,0,lead+L"0x80073D02: Update A.");
 const auto later=make(update.provider.c_str(),20,24*hour,lead+L"0x8024200B: Update A.");
 for(auto bad:{L"%1",L"%%1234",L"{00-a}",L"<Data>",L"bla bla",L"the the",L"Microsoft-Windows-Test/Operational",L"&lt;",L"placeholder",L"debug: x",L"partial..."}){
  auto broken=update;broken.updateName=bad;broken.updateCode=bad;broken.message=bad;
  broken.updateGuid=L"{00112233-4455-6677-8899-aabbccddeeff}";
  assert(title(broken)==genericEvent(broken));
  auto f=one({broken,broken},Action::Fix,2);
  assert(f.label.find(L"event 20")!=f.label.npos);
 }
 const auto loop=one({later,update},Action::Fix,2);
 assert(loop.meaning.find(L"2 failed attempts")!=std::wstring::npos);
 assert(loop.lines[0].find(L"0x80073D02")!=std::wstring::npos&&loop.lines[1].find(L"0x8024200B")!=std::wstring::npos);
 auto different=later;different.message=lead+L"0x8024200B: Update B.";
 assert(timelineFindings({update,different}).empty());
 auto guidA=update,guidB=later;
 guidA.updateGuid=L"{aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa}";
 guidB.updateGuid=L"{bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb}";
 assert(timelineFindings({guidA,guidB}).empty());
 guidB.updateGuid=guidA.updateGuid;
 guidA.updateName=guidB.updateName=L"9PLM9XGG6VKS-Update A";
 assert(one({guidA,guidB},Action::Fix,2).label==L"Repeated update failures: Update A");
 auto old=later;old.time=start+4*24*hour;
 assert(timelineFindings({update,old}).empty());
 const auto success=make(update.provider.c_str(),19,hour,L"Installation Successful: Windows successfully installed the following update: Update A.",4);
 assert(timelineFindings({update,success,later}).empty());
 const auto a=make(L"Microsoft-Windows-Kernel-PnP",219,0,L"The driver \\Driver\\WUDFRd failed to load for the device PCI\\ONE.");
 const auto b=make(a.provider.c_str(),219,minute,L"The driver \\Driver\\WUDFRd failed to load for the device PCI\\TWO.");
 assert(rowTitle(groupRows({a,b}).front(),{a,b})==L"A driver didn't load: \\Driver\\WUDFRd");
 const auto diskA=make(L"disk",11,0,L"Controller error\r\nDisk 2");
 const auto diskB=make(L"disk",11,minute,L"Controller error\r\nDisk 2 details");
 assert(rowTitle(groupRows({diskA,diskB}).front(),{diskA,diskB})==L"Controller error");
}

int wmain(int argc,wchar_t**){
 timelineFixtures();
 assert(classify(ev(L"System",L"Microsoft-Windows-Kernel-Power",41,1))==Crashes&&classify(ev(L"System",L"EventLog",6008))==Crashes&&classify(ev(L"Application",L"Application Error",1000))==ProgramCrashes);
 assert(classify(ev(L"System",L"Microsoft-Windows-Kernel-Power",109,3))!=Crashes); // only the unexpected-restart event counts
 for(int g=0;g<GroupCount;++g)assert(appGroup(g)==(g==ProgramCrashes||g==Apps||g==Other)); // System events hold the Windows groups, App events the program groups
 assert(classify(ev(L"System",L"disk",7))==Storage&&classify(ev(L"System",L"Microsoft-Windows-Ntfs",55))==Storage&&classify(ev(L"System",L"stornvme",11))==Storage&&classify(ev(L"System",L"iaStorAC",129,3))==Storage);
 assert(classify(ev(L"System",L"Microsoft-Windows-WHEA-Logger",19,3))==Hardware&&classify(ev(L"System",L"Display",4101,3))==Hardware&&classify(ev(L"System",L"Microsoft-Windows-Kernel-PnP",219,3))==Hardware);
 assert(classify(ev(L"System",L"Microsoft-Windows-WindowsUpdateClient",20))==Updates&&classify(ev(L"System",L"Microsoft-Windows-DNS Client Events",1014,3))==Network&&classify(ev(L"System",L"Service Control Manager",7000))==Services);
 {std::vector<Event> dcom,disk;for(int i=0;i<6;++i){auto d=ev(L"System",L"Microsoft-Windows-DistributedCOM",10016,3);d.time=1000000000000+i*2*ticksPerHour;dcom.push_back(d);auto k=ev(L"System",L"disk",153,3);k.time=d.time;disk.push_back(k);}
  const auto dcomRows=groupRows(dcom),diskRows=groupRows(disk);
  assert(dcomRows.size()==1&&dcomRows[0].folded&&"a repeating warning Microsoft documents as safe to ignore still folds");
  assert(diskRows.size()==1&&diskRows[0].repeatEvery&&!diskRows[0].folded&&"an explained warning that matters stays visible");
  assert(classify(dcom[0])==Services);}
 assert(classify(ev(L"Application",L"SomeVendorApp",5))==Apps&&classify(ev(L"System",L"SomethingElse",5))==Other);
 assert(classify(ev(L"System",L"Diskette",1))==Storage); // shortcut: prefix match also takes rare names that start with "disk"; they are storage devices anyway
 assert(!hint(ev(L"System",L"disk",7)).empty()&&hint(ev(L"System",L"disk",7)).find(L"Back up")!=std::wstring::npos&&hint(ev(L"System",L"SomethingElse",5)).empty());
 assert(hint(ev(L"System",L"Service Control Manager",7000)).find(L"WayFix")!=std::wstring::npos);
 std::vector<Event> some{ev(L"System",L"Microsoft-Windows-Kernel-Power",41,1),ev(L"System",L"disk",7,2),ev(L"Application",L"App",1,3)};
 {
  auto power=some.front();power.time=10*ticksPerMinute;power.bugcheckCode=L"239";
  auto wer=ev(L"System",L"BugCheck",1001,2);wer.time=power.time+ticksPerMinute;
  auto shutdown=ev(L"System",L"EventLog",6008,2);shutdown.time=power.time+1;
  assert(restartGroups({wer,power,shutdown}).size()==1);
  const auto correlated=findings({wer,power,shutdown});
  assert(correlated.size()==1&&correlated.front().times==3&&correlated.front().label.find(L"blue-screen")!=std::wstring::npos);
  assert(summary({wer,power,shutdown},7)==L"1 blue screen  ·  3 errors  ·  0 warnings\nLast 7 days  ·  3 restart reports");
  assert(restartGroups({power,power}).size()==2);
  power.parameters[0]=1;wer.parameters[0]=2;
  assert(restartGroups({power,wer}).size()==2);
  wer.parameters[0]=1;
  auto again=power;again.time+=10*ticksPerMinute;again.bugcheckCode=L"0";
  auto errors=some[1],warnings=some[2],context=warnings;errors.times=90;warnings.times=635;context.level=4;context.times=416;
  Row row{};row.newest=5;row.times=39;row.repeatEvery=ticksPerHour;std::vector<Row> grouped{row};
  assert(summary({wer,power,shutdown,again,errors,warnings,context},7,&grouped)==
   L"1 blue screen  ·  1 unexpected restart  ·  94 errors  ·  597 warnings\nLast 7 days  ·  4 restart reports  ·  416 context events  ·  38 repeats grouped");
  errors.times=4000000000u;assert(summary({errors},7).find(L"4000000000 errors")==0);
 }
 assert(summary(some,7)==L"1 unexpected restart  ·  2 errors  ·  1 warning\nLast 7 days  ·  1 restart report"&&summary({},7)==L"Windows recorded no errors or warnings in the last 7 days.");
 assert(std::wstring(levelName(1))==L"Critical"&&tone(2)==3&&tone(3)==2&&std::wstring(groupName(Storage))==L"Disks and storage");
 if(argc>1){std::vector<Event> real;DWORD error=0;const bool ok=read(real,7,250,&error);size_t groups[GroupCount]{};for(auto& e:real)++groups[classify(e)]; // read-only look at this PC
  std::wcout<<L"live read ok="<<ok<<L" error="<<error<<L" events="<<real.size()<<L"\n";for(int g=0;g<GroupCount;++g)std::wcout<<L"  "<<groupName(g)<<L": "<<groups[g]<<L"\n";
  for(size_t i=0;i<real.size()&&i<3;++i)std::wcout<<L"  "<<timeText(real[i].time)<<L" "<<levelName(real[i].level)<<L" "<<real[i].provider<<L" "<<real[i].id<<L" | "<<real[i].message.substr(0,90)<<L"\n";}
 // crashesOnly: the System log alone, filtered by Windows to the crash IDs (41, 6008, 1001); the full read takes both logs and every error and warning.
 assert(queryText(7,true)==L"*[System[(Level=1 or Level=2 or Level=3) and (EventID=41 or EventID=6008 or EventID=1001) and TimeCreated[timediff(@SystemTime) <= 604800000]]]");
 assert(queryText(2,false)==L"*[System[(Level=1 or Level=2 or Level=3) and TimeCreated[timediff(@SystemTime) <= 172800000]]]");
 {const auto crash=logsRead(true),all=logsRead(false);assert(crash.size()==1&&std::wstring(crash[0])==L"System"&&all.size()==2&&std::wstring(all[1])==L"Application");}
 {std::vector<Event> only;bool cut=true;if(read(only,7,1000,nullptr,true,&cut))for(auto& e:only)assert(classify(e)==Crashes||e.id==1001); // a live read of this PC, when the log opens: System crash events only, no messages
  assert(only.empty()||only[0].message.empty());}
 {Event c=ev(L"Application",L"Application Error",1000);c.message=L"Faulting application name: app.exe, version: 1.0";assert(title(c)==L"app.exe crashed");c.message=L"First\r\nSecond";assert(title(c)==L"First");c.message=L": The embedded controller timed out\r\nMore";assert(title(c)==L"The embedded controller timed out");}
 {std::vector<Event> r;for(int i=0;i<3;++i){Event c=ev(L"Application",L"Application Error",1000);c.message=L"Faulting application name: app.exe, version: "+std::to_wstring(i);c.time=100-i;r.push_back(c);}
  Event other=ev(L"System",L"disk",7);other.message=L"Bad block";other.time=50;r.push_back(other);const auto groups=groupRows(r);
  assert(groups.size()==2&&groups[0].times==3&&r[groups[0].newest].time==100&&groups[1].times==1&&summary(r,7)==L"4 errors  ·  0 warnings\nLast 7 days");} // three crashes of one program are one row, counted three times
 {std::vector<Event> r;for(int i=0;i<40;++i){Event e=ev(L"System",L"Microsoft-Windows-Kernel-PnP",225,3);e.message=L"The application program"+std::to_wstring(i)+L" with process id 1 stopped the removal";e.time=100-i;r.push_back(e);}
  for(int disk:{1,2}){Event e=ev(L"System",L"disk",11);e.message=L"The driver detected a controller error on Harddisk"+std::to_wstring(disk);r.push_back(e);}
  const auto groups=groupRows(r);assert(groups.size()==2&&groups[0].times==40&&title(r[0])==L"A program blocked the removal of a device");
  assert(rowTitle(groups[1],r).find(L"2 disks or volumes")!=std::wstring::npos); }
 {
  auto a=ev(L"System",L"Ntfs",50);a.message=LR"(Delayed Write Failed for E:\one.txt)";a.time=900000000000ll;
  auto b=a;b.message=LR"(Delayed Write Failed for E:\two.txt)";b.time+=864000000000ll;
  auto warning=b;warning.level=3;auto otherLog=b;otherLog.log=L"Application";
  const std::vector<Event> records{a,b,warning,otherLog};
  const auto rows=groupRows(records);
  assert(rows.size()==3&&rows[0].members.size()==2&&rows[0].newest==1&&rows[0].times==2);
  assert(rowTitle(rows[0],records).find(L"2 files on E:")!=std::wstring::npos);
  auto disk=ev(L"System",L"disk",157);disk.message=L"Disk 3 has been surprise removed.";
  auto crash=ev(L"Application",L"Application Error",1000);
  crash.message=L"Faulting application name: demo.exe, version: 1.0";
  auto shutdown=ev(L"System",L"Microsoft-Windows-Kernel-Power",41,1);
  auto bugcheck=ev(L"System",L"Microsoft-Windows-WER-SystemErrorReporting",1001);
  auto update=ev(L"System",L"Microsoft-Windows-WindowsUpdateClient",20);
  const auto issues=findings({a,b,disk,crash,shutdown,bugcheck,update,crash});
  assert(issues.size()==6&&issues[0].times==2&&issues[0].first==a.time&&issues[0].last==b.time);
  assert(issues[0].label.find(L"E:")!=std::wstring::npos&&issues[0].action==Action::Recovery);
  assert(issues[1].action==Action::DriveHealth&&issues[3].action==Action::BlueScreens);
  assert(issues[4].times==2&&issues[4].label.find(L"demo.exe")!=std::wstring::npos&&issues[5].action==Action::Fix);
  assert(findings({crash}).empty());
  for(auto id:{50u,57u,140u})assert(!hint(ev(L"System",L"Ntfs",id)).empty());
  assert(!hint(disk).empty()&&!hint(ev(L"System",L"volmgr",161)).empty());
  assert(!hint(ev(L"System",L"Microsoft-Windows-Kernel-Power",137)).empty());
  assert(!hint(ev(L"System",L"Microsoft-Windows-UserPnp",20001)).empty());
  assert(!hint(ev(L"System",L"Tcpip",4199)).empty());
 }
 {
  auto a=ev(L"System",L"Microsoft-Windows-WindowsUpdateClient",20);
  const std::wstring lead=L"Installation Failure: Windows failed to install the following update with error ";
  a.message=lead+L"0x80073D02: 9MZ95KL8MR0L-AppUp.IntelArcSoftware.";
  auto b=a;b.message=lead+L"0x80073D02: OpenAI.Codex.";b.time=a.time+1;
  const std::vector<Event> updates{a,b,b};
  assert(rowTitle(groupRows(updates)[0],updates)==L"Windows Update: 2 apps failed to install (0x80073D02)");
  const std::vector<Event> identical{b,b};
  assert(rowTitle(groupRows(identical)[0],identical)==title(b));
  b.message=lead+L"0x8024200B: OpenAI.Codex.";
  const std::vector<Event> mixedCodes{a,b};
  assert(rowTitle(groupRows(mixedCodes)[0],mixedCodes)==L"Windows Update: 2 apps failed to install");
  auto unidentified=b;unidentified.message=L"An update could not be installed.";
  const std::vector<Event> partial{a,unidentified};
  assert(rowTitle(groupRows(partial)[0],partial)==L"Windows Update installation failed");
  for(unsigned id:{25u,31u}){
   auto check=a;check.id=id;check.message=L"Windows Update reported error A.";
   auto other=check;other.message=L"Windows Update reported error B.";
   const std::vector<Event> failures{check,other};
   assert(rowTitle(groupRows(failures)[0],failures)==L"Windows Update failed");
  }
  auto file=ev(L"System",L"Ntfs",50);
  file.message=LR"(Delayed Write Failed for "E:\First File")";
  auto variant=file;variant.message=LR"(Delayed Write Failed for "e:\first file")";
  auto distinct=file;distinct.message=LR"(Delayed Write Failed for "E:\Other File")";
  const std::vector<Event> files{file,variant,distinct};
  const auto details=summarizeRow(groupRows(files)[0],files);
  assert(details.title==L"Delayed write failed \x00B7 2 files on E:");
  assert(details.items==LR"(E:\First File)"+std::wstring(L"\r\n")+LR"(E:\Other File)");
 }
 {
  constexpr std::int64_t minute=600000000, hour=60*minute, day=24*hour;
  constexpr std::int64_t first=134080704000000000;
  std::vector<Event> records;
  const auto add=[&](Event e,int count,std::int64_t gap){
   for(int i=0;i<count;++i){e.time=first+i*gap;records.push_back(e);}
  };
  add(ev(L"System",L"Driver",1,3),6,2*hour);
  add(ev(L"System",L"Driver",1,2),6,2*hour);
  add(ev(L"System",L"Driver",2,3),20,minute);
  add(ev(L"System",L"Microsoft-Windows-WHEA-Logger",1,3),6,2*hour);
  auto crash=ev(L"Application",L"Application Error",1000);
  crash.message=L"Faulting application name: demo.exe, version: 1";
  add(crash,6,2*hour);
  auto irregular=ev(L"Application",L"ESENT",1,3);
  for(int i=0;i<12;++i){irregular.time=first+i*i*hour;records.push_back(irregular);}
  const auto rows=groupRows(records);
  for(const auto& row:rows){
   const auto& e=records[row.newest];
   if(e.id==2){assert(!row.repeatEvery&&!row.folded);continue;}
   assert(row.repeatEvery&&(row.repeatEvery==2*hour||e.provider==L"ESENT"));
   assert(row.folded==(e.level==3&&(e.provider==L"Driver"||e.provider==L"ESENT")));
   assert(repeatText(row,records,first+6*day).find(L"entries \x00B7 about every ")!=std::wstring::npos);
  }
  assert(summary(records,7,&rows)==L"12 errors  ·  23 warnings\nLast 7 days  ·  21 repeats grouped");
  scanFindings(records);
  const auto issues=findings(records);
  assert(issues.size()==1&&issues.front().times==6&&issues.front().label.find(L"demo.exe")!=std::wstring::npos);
 }
 {FILETIME f{};SYSTEMTIME noon{2026,11,3,11,12,0,0,0};SystemTimeToFileTime(&noon,&f);const std::int64_t now=std::int64_t((std::uint64_t(f.dwHighDateTime)<<32)|f.dwLowDateTime),hour=36000000000ll,day=24*hour;
  // local-time words around a pinned UTC "now"; the 2-hour offsets stay inside the same local day for any time zone at noon UTC +-10 h
  assert(whenText(now,now).rfind(L"Today ",0)==0||whenText(now,now).rfind(L"Yesterday ",0)==0||whenText(now,now).find(L"Nov")!=std::wstring::npos);
  assert(whenText(now-day,now).rfind(L"Yesterday ",0)==0&&whenText(now-3*day,now).find(L" Nov ")!=std::wstring::npos&&whenText(now,now).rfind(L"Today ",0)==0);}
 {const auto titled=[](std::wstring drive,std::wstring detail=L""){Finding f;f.label=L"Windows reported file-system problems"+std::wstring(unnamedDrive);f.driveName=drive;
   std::vector<Event> all(1);all[0].driveDetail=detail;f.members={0};nameDrive(f,all);return f;};
  assert(titled(L"Probably JMicron Generic").label==L"Windows reported file-system problems, probably on JMicron Generic");
  assert(titled(L"Kingston DataTraveler 3.0").label==L"Windows reported file-system problems on Kingston DataTraveler 3.0");
  assert(titled(L"Possible drives").label==L"Windows reported file-system problems (several possible drives)");
  const auto none=titled(L"",L"Drive unknown.");assert(none.label==L"Windows reported file-system problems (drive not recorded by Windows)"&&none.driveDetail==L"Drive unknown.");}
 {using namespace finding_steps;
  const auto first=[](Finding f,std::vector<Event> all){f.members.clear();for(std::size_t i=0;i<all.size();++i)f.members.push_back(i);return steps(facts(f,all));};
  Event write{1,2,50,L"System",L"Ntfs",L"{Delayed Write Failed}"};
  Finding usbGone;usbGone.driveName=L"Probably JMicron Generic";
  auto s=first(usbGone,{write});assert(s.size()==3&&std::wstring(s[0].what).find(L"Copy again")==0&&std::wstring(s[1].what).find(L"Safely Remove")!=std::wstring::npos);
  Finding internal;internal.driveDetail=L"Internal, NVMe, 512 GB.";
  s=first(internal,{write});assert(std::wstring(s[0].what).find(L"Back up")==0&&std::wstring(s[2].what).find(L"Reseat")==0);
  Finding usbStill;usbStill.driveDetail=L"Kingston DataTraveler 3.0, USB, 32 GB, serial ...1234.";
  assert(std::wstring(first(usbStill,{write})[2].what).find(L"USB port")!=std::wstring::npos);
  Event reset{1,2,129,L"System",L"stornvme",L"Reset to device"};assert(std::wstring(first({},{reset})[0].why).find(L"129")!=std::wstring::npos);
  Event bad{1,2,7,L"System",L"disk",L"bad block"};assert(std::wstring(first({},{bad})[2].what).find(L"Replace")==0);
  Finding blue;blue.label=L"Windows recorded blue-screen reports";assert(first(blue,{}).size()==2);blue.related={L"x"};assert(first(blue,{}).size()==3);
  {// Every quoted WayFix name in a step is a real fix title, so a technician can find it.
   finding_steps::Facts every;every.update=every.diskSpace=every.componentStore=true;
   std::vector<finding_steps::Step> all=finding_steps::steps(every);
   every={};every.shutdown=true;for(auto step:finding_steps::steps(every))all.push_back(step);
   every={};every.program=every.systemModule=true;for(auto step:finding_steps::steps(every))all.push_back(step);
   int quoted=0;
   for(const auto& step:all){const std::wstring what=step.what;const auto a=what.find(L'"');if(a==what.npos)continue;
    const auto name=what.substr(a+1,what.find(L'"',a+1)-a-1);++quoted;
    assert(std::any_of(fixes::catalog().begin(),fixes::catalog().end(),[&](const fixes::Fix& x){return name==x.name;}));}
   assert(quoted==4);
  }
  Finding off;off.label=L"Windows recorded unexpected-shutdown entries";assert(std::wstring(first(off,{})[1].what).find(L"Crash Dump Setup")!=std::wstring::npos);
  Event crash{1,2,1000,L"Application",L"Application Error",L"Faulting application name: demo.exe, faulting module name: ntdll.dll"};
  assert(first({},{crash}).size()==2);
  assert(finding_steps::advice({},{}).empty());
  usbGone.members={0};const auto text=finding_steps::advice(usbGone,{write});assert(text.rfind(L"1. Copy again",0)==0&&text.find(L"\r\n3. ")!=std::wstring::npos&&text.find(L"Why: ")!=std::wstring::npos);}
 std::cout<<"PASS Windows events: grouping, hints, summary wording, unnamed drives, What to try steps\n";return 0;}
