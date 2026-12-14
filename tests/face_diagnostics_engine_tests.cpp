#define WAYMARK_FACE_ENGINE_TEST
#include "../src/face_original_diagnostics_runtime.cpp"
#include "../src/face_original_diagnostics_xml.hpp"
#include "../src/wdiag_verdict.hpp"
#include <iostream>
#include <fstream>
#include <thread>
static std::string text(const face::RunOutput& run){return std::string(run.rawXml.begin(),run.rawXml.end());}
static size_t count(const std::string& haystack,const std::string& needle){size_t n=0;for(size_t at=haystack.find(needle);at!=std::string::npos;at=haystack.find(needle,at+1))++n;return n;}
int wmain(int argc,wchar_t** argv){try{
 auto need=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("FACE diagnostic fixture failed: ")+what);};
 face::testing::outputRoot=argc>1?argv[1]:L"build\\FaceEngineTests";face::testing::stressSeconds=1;face::testing::testMillis=1;face::testing::memoryBytes=32*1024*1024;
 auto profiles=face::GetProfiles();need(profiles.size()==13,"eight original-catalogue profiles plus Battery health");need(std::string(face::label(face::battery::verdict(50000,45000)))=="Passed"&&std::string(face::label(face::battery::verdict(50000,35000)))=="Warning"&&std::string(face::label(face::battery::verdict(50000,20000)))=="Failed"&&std::string(face::label(face::battery::verdict(0,1)))=="Skipped","battery health thresholds: 80% and 60%");
 {using face::battery::Reading;
  const auto multiple=face::batteryChecks({{Reading{50000,49000,13,20000,BATTERY_DISCHARGING,-500,true},
   Reading{50000,20000,350,BATTERY_UNKNOWN_CAPACITY,BATTERY_CRITICAL,0,true},Reading{}}},0);
  need(multiple[0].detail.find("3 system batteries")!=std::string::npos&&multiple[1].result=="Failed"&&multiple[2].result=="Warning","second battery controls wear and critical status despite another unreadable battery");
  need(multiple[1].detail.find("Battery 1:")!=std::string::npos&&multiple[1].detail.find("350 charge cycles")!=std::string::npos&&multiple[2].detail.find("Battery 3:")!=std::string::npos,"each battery has its own readings");
  need(multiple[1].partial&&multiple[2].partial,"missing readings are partial coverage");
  const auto unreadable=face::batteryChecks({{Reading{50000,49000,13,20000,BATTERY_DISCHARGING,-500,true}},1},0);
  need(unreadable[0].result=="Passed"&&unreadable[0].partial&&unreadable[0].detail.find("1 battery interface")!=std::string::npos,
   "battery presence confirms the readable pack and reports the unreadable interface");
  for(size_t i:{1u,2u})need(unreadable[i].result=="Skipped"&&unreadable[i].partial,"one inaccessible interface prevents a complete pass");
  for(const auto& check:face::batteryChecks({{},1},0))need(check.result=="Skipped"&&check.partial,"an unreadable interface leaves system battery presence unknown");
  for(const auto& check:face::batteryChecks({{},0,true},0))need(check.result=="Skipped"&&check.partial,"failed enumeration leaves system battery presence unknown");
  for(const auto& check:face::batteryChecks({},0))need(check.result=="Not applicable"&&!check.partial,"an empty, readable inventory is not applicable");}
 auto profile=[&](face::ProfileId id)->const face::Profile&{for(auto& p:profiles)if(p.id==id)return p;throw std::runtime_error("profile missing");};
 need(profile(face::ProfileId::CpuQuick).expectedNativeNames.size()==15&&profile(face::ProfileId::CpuThorough).expectedNativeNames.size()==16,"CPU Quick 15 / Thorough 16 tests as in original scripts");
 need(profile(face::ProfileId::RamQuick).expectedNativeNames.size()==12&&profile(face::ProfileId::RamThorough).expectedNativeNames.size()==12,"RAM 11 pattern tests plus the Windows Memory Diagnostic result");
 face::testing::memoryHistory=burnin::MemoryHistory{true,0,1,0};
 {// Windows Memory Diagnostic and corrected memory errors
  auto said=burnin::judgeMemoryHistory({});need(said.result=="Skipped","an unreadable log is Skipped");
  said=burnin::judgeMemoryHistory({true,-1,0,0});need(said.result=="Not applicable"&&said.detail.find("Schedule")!=std::string::npos,"never run offers scheduling");
  said=burnin::judgeMemoryHistory({true,0,1,3});need(said.result=="Warning"&&said.detail.find("corrected 3")!=std::string::npos,"corrected memory errors warn");
  said=burnin::judgeMemoryHistory({true,1,1,3});need(said.result=="Failed"&&said.error=="WINDOWS_MEMORY_DIAGNOSTIC","a memory diagnostic failure fails");
  said=burnin::judgeMemoryHistory({true,-1,0,2});need(said.result=="Warning","corrected errors warn even when the diagnostic never ran");
  burnin::MemoryHistory pe;pe.pe=true;said=burnin::judgeMemoryHistory(pe);need(said.result=="Not applicable"&&said.detail.find("Waymark PE")!=std::string::npos,"Waymark PE's own log is not judged");}
 {// Thermal resistance needs paired readings in at least half of the steady samples
  std::vector<burnin::Sample> all,sparse;
  for(int i=0;i<200;++i){burnin::Sample x;x.second=i;x.loaded=true;x.mhz=3000;x.cpu=80;x.packageWatts=40;all.push_back(x);x.packageWatts=i%4?0:40;sparse.push_back(x);}
  auto a=burnin::summarize(all),b=burnin::summarize(sparse);a.roomC=b.roomC=25;
  need(burnin::resistance(a)&&std::abs(*burnin::resistance(a)-55.0/40)<1e-9,"fully paired readings give thermal resistance");
  need(!burnin::resistance(b)&&b.packageWatts>0,"a quarter of paired readings gives no thermal resistance but keeps power");}
 {// The verdict line and its saved form
  wdiag_verdict::Verdict v;need(!v.any(),"an empty verdict");
  const auto add=[&](const wchar_t* c,const wchar_t* n,face::TestState s){face::TestFinding t;t.component=c;t.name=n;t.state=s;v.add(t);};
  add(L"CPU",L"Cache Test",face::TestState::Passed);add(L"Burn-in",L"Temperature",face::TestState::Warning);add(L"Memory",L"Windows Memory Diagnostic",face::TestState::NotApplicable);
  add(L"Storage",L"SMART",face::TestState::Passed);add(L"Storage",L"Short Self-Test",face::TestState::TimedOut);add(L"Burn-in",L"Hardware Error Events",face::TestState::Failed);add(L"Battery",L"Wear",face::TestState::Failed);
  need(v.line()==L"CPU passed \u00b7 Cooling warning \u00b7 Disks incomplete \u00b7 Hardware errors failed","the verdict line names each area once");
  v.when=12345;wdiag_verdict::Verdict back;need(wdiag_verdict::decode(wdiag_verdict::encode(v),back)&&back.line()==v.line()&&back.when==12345,"the verdict survives saving");
  need(!wdiag_verdict::decode("verdict 1 5 9 0 0 0 0 end",back)&&!wdiag_verdict::decode("garbage",back),"a damaged verdict is ignored");}
 // CPU Quick: every test reported, each on every logical processor, no failures on healthy hardware.
 auto cpu=face::RunProfile(face::ProfileId::CpuQuick,nullptr,{});need(cpu.state==face::RunState::Completed,"CPU Quick completes");auto raw=text(cpu);
 need(raw.find("name=\"Register Test\"")!=std::string::npos&&raw.find("name=\"SSE4.2 Test\"")!=std::string::npos&&raw.find("result=\"Failed\"")==std::string::npos,"CPU Quick reports original tests and passes");
 need(raw.find("logical processor")!=std::string::npos,"per-core coverage stated");
 auto cpuFindings=face::ParseNativeResults(cpu.rawXml,profile(face::ProfileId::CpuQuick),cpu.processExit);need(cpuFindings.profileMatched&&cpuFindings.tests.size()==15,"CPU findings match profile");
 for(auto& t:cpuFindings.tests)need(t.state==face::TestState::Passed||t.state==face::TestState::NotApplicable,"CPU tests pass or are not applicable to this CPU");
 need(cpuFindings.complete,"not-applicable instruction sets do not make coverage incomplete");
 // Injected mismatch on one logical processor is reported as that processor's failure.
 face::testing::cpuFault=true;auto fault=face::RunProfile(face::ProfileId::CpuQuick,nullptr,{});face::testing::cpuFault=false;auto bad=text(fault);
 need(count(bad,"result=\"Failed\"")==1&&bad.find("logical processor 0")!=std::string::npos,"single-core fault isolated");need(cpu.resultPath!=fault.resultPath,"unique result folders");
 auto badFindings=face::ParseNativeResults(fault.rawXml,profile(face::ProfileId::CpuQuick),fault.processExit);need(std::any_of(badFindings.tests.begin(),badFindings.tests.end(),[](auto& t){return t.state==face::TestState::Failed;}),"failure parsed");
 // CPU Thorough adds the all-core stress test.
 auto thorough=face::RunProfile(face::ProfileId::CpuThorough,nullptr,{});need(thorough.state==face::RunState::Completed&&text(thorough).find("name=\"Stress Test\" result=\"Passed\"")!=std::string::npos,"stress test runs");
 need(face::ParseNativeResults(thorough.rawXml,profile(face::ProfileId::CpuThorough),thorough.processExit).complete,"CPU Thorough complete");
 // The live view: workers report real progress, and one that stops reporting is called out after five seconds.
 {auto& live=wdiag_live::live;uint64_t checks=0,bytes=0,peakLanes=0;std::atomic<bool> done{false};
  std::thread watcher([&]{while(!done){checks=(std::max)(checks,live.checks.load());bytes=(std::max)(bytes,live.bytes.load());peakLanes=(std::max<uint64_t>)(peakLanes,live.lanes.load());Sleep(5);}});
  face::RunProfile(face::ProfileId::CpuThorough,nullptr,{});face::RunProfile(face::ProfileId::RamQuick,nullptr,{});done=true;watcher.join();
  need(checks>0&&bytes>0,"live view receives verified checks and memory progress");need(peakLanes>=(std::min<size_t>)(wdiag_live::MaxLanes,GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)),"live view has a lane per processor");
  need(live.kind.load()==wdiag_live::Kind::None,"live view clears when a profile ends");
  auto pulse=std::make_unique<wdiag_live::Pulse>();live.begin(wdiag_live::Kind::Cpu,2);live.set(0,wdiag_live::Active);live.set(1,wdiag_live::Active);pulse->sample(live,1000);
  live.verified(1);pulse->sample(live,6100);need(pulse->stalled(live,0,6100)&&!pulse->stalled(live,1,6100),"only the silent worker is stalled");
  live.begin(wdiag_live::Kind::Cpu,1000);need(live.lanes.load()==wdiag_live::MaxLanes,"lanes are bounded");
  live.begin(wdiag_live::Kind::Storage,2);live.scanned(1,999,1000,0,true);live.scanned(1,999,1000,512,false);need(live.map[255].load()==wdiag_live::Bad&&live.map[127].load()==wdiag_live::Untouched,"a bad area stays marked on its own disk");live.end();}
 // Short Burn-in fixtures need a small memory block so the memory worker can finish a pattern under CPU load.
 const size_t normalMemory=face::testing::memoryBytes;
 face::testing::memoryBytes=1u<<20;
 // Burn-in: verified load, partial load, a wrong result, cancellation, the crash record and before and after.
 {namespace b=burnin;b::Answer sse{},avx{};b::loadSse2(sse);int id[4];__cpuid(id,1);
  if((id[2]&(1<<27))&&(id[2]&(1<<28))&&(_xgetbv(0)&6)==6){b::loadAvx(avx);need(b::same(sse,avx),"AVX and SSE2 loads give identical answers");}
  const auto folder=std::filesystem::path(face::testing::outputRoot)/L"Burn-in";std::filesystem::create_directories(folder);
  for(auto name:{L"first.txt",L"latest.txt",L"running.txt"})DeleteFileW((folder/name).c_str());
  auto burn=[&](face::ProfileId id){return face::RunProfile(id,nullptr,{});};face::testing::burnMillis=700;
  auto first=burn(face::ProfileId::BurnThermal);auto raw=text(first);
  need(first.state==face::RunState::Completed&&raw.find("name=\"Verified Load\" result=\"Passed\"")!=std::string::npos&&raw.find("Saved as the Before run")!=std::string::npos,"first thermal check is saved as Before");
  b::Summary before;need(b::readRun(folder/L"first.txt",before),"first saved summary is available");
  need(first.timeline.size()>1&&std::any_of(first.timeline.begin(),first.timeline.end(),[](const face::Point& p){return p.loaded&&p.mhz>=0;})&&first.timeline.front().second<=first.timeline.back().second,"the Burn-in keeps its samples for the run graph");
  auto found=face::ParseNativeResults(first.rawXml,profile(face::ProfileId::BurnThermal),first.processExit);need(found.profileMatched&&!found.complete,"no sensor means incomplete, never a cooling pass");
  const std::string oldLatest="thermal 2 1 132000000000000000 1 2500.000 4000.000 50.000 9.000 70.0 85.0 end\r\n";
  need(b::saveText((folder/L"latest.txt").wstring(),oldLatest),"legacy latest summary is available");
  need(text(burn(face::ProfileId::BurnThermal)).find("Before (")!=std::string::npos,"second thermal check compares with Before");
  b::Summary migrated;need(b::readRun(b::archivePath(folder,132000000000000000ull),migrated)&&migrated.cpuPeak==85,"overwriting latest preserves the legacy run in the picker archive");
  b::Summary second;need(b::readRun(folder/L"latest.txt",second),"second saved summary is available");
  need(text(burn(face::ProfileId::BurnThermal)).find("Previous (")!=std::string::npos,"a third thermal check also compares with the previous one");
  b::Summary third;need(b::readRun(folder/L"latest.txt",third),"third saved summary is available");
  const auto runs=b::savedRuns(folder);
  for(const auto when:{before.when,second.when,third.when,migrated.when})
   need(std::count_if(runs.begin(),runs.end(),[&](const b::Summary& s){return s.when==when;})==1,"saved history retains each run exactly once");
  b::RunPair pair;pair.refresh({before,second,third});need(pair.before==before.when&&pair.after==third.when,"default pair is first and newest");
  pair.select(false,third.when);need(!pair.ready(),"a run is not compared to itself");
  pair.select(true,second.when);pair.refresh({before,second,third});need(pair.ready()&&pair.before==third.when&&pair.after==second.when,"the technician can reverse the pair and refresh preserves the selection");
  need(GetFileAttributesW((folder/L"running.txt").c_str())==INVALID_FILE_ATTRIBUTES,"an orderly end leaves no crash record");
  auto steady=burn(face::ProfileId::BurnHour);need(text(steady).find("name=\"Verified Load\" result=\"Passed\"")!=std::string::npos&&text(steady).find("MB of memory")!=std::string::npos,"stability loads memory with the processor");
  face::testing::stressPinLimit=0;need(text(burn(face::ProfileId::BurnThermal)).find("name=\"Verified Load\" result=\"Skipped\"")!=std::string::npos,"unloaded burn-in is skipped");face::testing::stressPinLimit=-1;
  face::testing::burnFault=true;need(text(burn(face::ProfileId::BurnThermal)).find("BURNIN_MISMATCH")!=std::string::npos,"wrong burn-in result fails");face::testing::burnFault=false;
  face::testing::burnMillis=20000;HANDLE stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);std::thread later([&]{Sleep(500);SetEvent(stop);});const auto asked=GetTickCount64();auto ended=face::RunProfile(face::ProfileId::BurnHour,stop,{});later.join();CloseHandle(stop);
  need(ended.state==face::RunState::Canceled&&GetTickCount64()-asked<5000,"Stop ends burn-in promptly");need(GetFileAttributesW((folder/L"running.txt").c_str())==INVALID_FILE_ATTRIBUTES,"Stop is not reported as a crash");face::testing::burnMillis=0;
  b::Mark mark;mark.started=mark.updated=b::wallClock();mark.minutes=37;mark.total=60;mark.mhz=2800;const auto line=b::encode(mark);b::Mark back;
  need(line.size()==128&&b::decode(line,back)&&back.minutes==37&&!b::decode(line.substr(0,24),back),"crash record survives, torn record is ignored");
  need(b::saveText((folder/L"running.txt").wstring(),line)&&b::interrupted((folder/L"running.txt").wstring()).find(L"minute 37 of 60")!=std::wstring::npos,"cut-short run is reported");DeleteFileW((folder/L"running.txt").c_str());
  std::vector<b::Sample> fake;for(int i=0;i<300;++i)fake.push_back({double(i),i<20?4000.0:2500.0,i<150?100.0:80.0,true,true});const auto sum=b::summarize(fake);
  need(sum.mhz==2500&&sum.firstMhz==4000&&sum.heldShare==50,"steady clock, turbo and limited share");
  auto other=sum;other.version++;need(b::compare(sum,other).find("different load")!=std::string::npos,"different loads are not compared");}

 // Temperatures: the readings decode, the result judges the processor against its limit, and runs compare.
 {need(temps::belowTjMax(0x882c080aull,100)==56&&temps::tjMax(0x08640000ull)==100&&temps::tjMax(0)==100,"Intel readout below TjMax");
  {GROUP_AFFINITY first{},second{},unreachable{},original{};
   first.Group=0;first.Mask=8;second.Group=1;second.Mask=2;unreachable.Group=2;unreachable.Mask=16;original.Group=3;original.Mask=32;
   auto current=original;std::vector<int> readings;
   temps::readCores(readings,{first,second,unreachable},3,[&](const GROUP_AFFINITY& target,GROUP_AFFINITY* previous){
    if(target.Group==unreachable.Group)return false;
    if(previous)*previous=current;
    current=target;return true;
   },[&]{return 40+int(current.Group)*16+int(current.Mask);});
   need(readings==std::vector<int>{48,58,-1}&&current.Group==original.Group&&current.Mask==original.Mask,"temperature lanes follow sparse affinity targets across groups and restore affinity");
  }
  need(temps::tctl(360ull<<21)==45&&temps::tctl((752ull<<21)|(1ull<<19))==45,"AMD Tctl, with and without the range offset");
  namespace b=burnin;std::vector<b::Sample> run;for(int i=0;i<200;++i){b::Sample s{double(i),3000,100,i>=20,true};s.cpu=i<20?40:(i<100?80:90);s.hot=i>=182;s.gpu=i==50?61:-1;s.drive=45;run.push_back(s);}
  const auto heat=b::summarize(run);need(heat.cpuIdle==40&&heat.cpuPeak==90&&heat.cpuSteady>85&&heat.hotShare==10&&heat.gpuPeak==61&&heat.drivePeak==45,"idle, steady, peak, time at the limit, graphics and drive");
  auto judged=b::judgeHeat(heat,100,"");need(judged.result=="Warning"&&judged.detail.find("idle 40 C")!=std::string::npos&&judged.detail.find("10% of the load")!=std::string::npos&&judged.detail.find("Graphics peak 61 C")!=std::string::npos,"time at the heat limit is a warning with the figures");
  auto cool=heat;cool.hotShare=0;cool.cpuPeak=80;need(b::judgeHeat(cool,100,"").result=="Passed","far from the limit passes");
  cool.cpuPeak=96;need(b::judgeHeat(cool,100,"").result=="Warning","within 5 C of the limit warns");
  b::Summary none;none.drivePeak=72;auto missing=b::judgeHeat(none,-1,"PawnIO is not installed");need(missing.result=="Warning"&&missing.detail.find("not read: PawnIO is not installed")!=std::string::npos,"a hot drive warns even without the processor");
  none.drivePeak=-1;need(b::judgeHeat(none,-1,"x").result=="Skipped","nothing read is skipped, never passed");
  auto saved=heat;saved.valid=true;saved.when=b::wallClock();b::Summary back;need(b::decode(b::encode(saved),back)&&back.cpuSteady>85&&back.cpuPeak==90,"the saved run keeps its temperatures");
  b::Summary old;need(b::decode("thermal 1 1 132000000000000000 1 2500.000 4000.000 50.000 9.000 end\r\n",old)&&old.mhz==2500&&old.cpuSteady<0,"runs saved by 0.9.3 still load");
  b::Summary secondOld;need(b::decode("thermal 2 1 132000000000000000 1 2500.000 4000.000 50.000 9.000 70.0 85.0 end\r\n",secondOld)&&!b::resistance(secondOld),"version 2 runs remain readable without resistance");
  for(auto& sample:run)sample.packageWatts=sample.second>=100?75:125;
  auto measured=b::summarize(run);measured.roomC=25;measured.when=saved.when;
  need(measured.packageWatts==((100-79)*125.0+100*75.0)/121.0,"watts use the steady under-load window");
  need(b::resistance(measured)&&std::abs(*b::resistance(measured)-(measured.cpuSteady-25)/measured.packageWatts)<1e-12,"thermal resistance subtracts room temperature and divides by watts");
  b::Summary roundtrip;need(b::decode(b::encode(measured),roundtrip)&&roundtrip.roomC==25&&b::resistance(roundtrip),"version 3 stores room and power");
  measured.roomC.reset();need(!b::resistance(measured),"missing room temperature suppresses resistance");
  measured.roomC=25;measured.packageWatts=0;need(!b::resistance(measured),"zero watts suppresses resistance");
  need(!b::parseRoom(L" ")&&b::parseRoom(L" 23.5 ")==23.5&&!b::parseRoom(L"nan")&&!b::parseRoom(L"22 C"),"room accepts a plain finite number");
  auto later=back;later.cpuSteady=70;need(b::compare(back,later).find("steady processor temperature")!=std::string::npos,"before and after compare the temperature");}
 // Burn-in with a stand-in sensor: idle 50 C, 70 C under load.
 {face::testing::burnMillis=700;face::testing::cpuCelsius=50;
  face::testing::fakeWatts=50;
  auto heatRaw=text(face::RunProfile(face::ProfileId::BurnThermal,nullptr,{},20));need(heatRaw.find("name=\"Temperature\" result=\"Passed\"")!=std::string::npos&&heatRaw.find("steady 70 C under load")!=std::string::npos,"the thermal check reports the processor temperature");
  need(heatRaw.find("Room temperature: 20.0 C.")!=std::string::npos&&heatRaw.find("Steady package power: 50.0 W.")!=std::string::npos&&heatRaw.find("Thermal resistance: 1.00")!=std::string::npos,"the runtime uses the technician's room temperature and the measured power in its report");
  face::testing::fakeWatts=0;
  face::testing::cpuHot=true;heatRaw=text(face::RunProfile(face::ProfileId::BurnThermal,nullptr,{}));need(heatRaw.find("name=\"Temperature\" result=\"Warning\"")!=std::string::npos,"time at the heat limit warns");face::testing::cpuHot=false;
  {auto hour=face::RunProfile(face::ProfileId::BurnHour,nullptr,{});need(text(hour).find("name=\"Temperature\"")!=std::string::npos,"Stability reports temperature when it was read");auto read=face::ParseNativeResults(hour.rawXml,profile(face::ProfileId::BurnHour),hour.processExit);need(read.profileMatched&&read.complete,"a Stability run with a temperature row still matches its profile and is complete");}
  face::testing::cpuCelsius=0;need(text(face::RunProfile(face::ProfileId::BurnHour,nullptr,{})).find("name=\"Temperature\"")==std::string::npos,"Stability without a reading adds no row");
  face::testing::gpuCelsius=62;
  auto gpuOnly=face::RunProfile(face::ProfileId::BurnHour,nullptr,{});
  auto gpuFindings=face::ParseNativeResults(gpuOnly.rawXml,profile(face::ProfileId::BurnHour),gpuOnly.processExit);
  need(wdiag_live::live.gpu==62&&wdiag_live::live.cpu==-1&&text(gpuOnly).find("Graphics peak 62 C")!=std::string::npos,"the live view and report use the same Burn-in reading");
  need(gpuFindings.complete&&gpuFindings.tests.back().state==face::TestState::NotTested,"optional GPU-only row keeps planned Stability coverage complete");
  face::testing::gpuCelsius=0;
  temps::note(L"you chose to continue without PawnIO");need(text(face::RunProfile(face::ProfileId::BurnThermal,nullptr,{})).find("not read: you chose to continue without PawnIO")!=std::string::npos,"the result says why the processor was not read");temps::note(L"");
  face::testing::burnMillis=0;}
 face::testing::memoryBytes=normalMemory;
 // PawnIO install and removal with a stand-in setup and registry: nothing is installed on this PC.
 {const auto root=std::filesystem::absolute(std::filesystem::path(face::testing::outputRoot)/L"PawnIO");std::filesystem::remove_all(root);std::filesystem::create_directories(root/L"bin");
  const auto at=(root/L"bin").wstring()+L"\\";{std::ofstream setup(at+L"PawnIO_setup.exe",std::ios::binary);setup<<"stand-in";}
  wchar_t saved[32768]{};GetEnvironmentVariableW(L"LOCALAPPDATA",saved,32768);SetEnvironmentVariableW(L"LOCALAPPDATA",root.c_str());
  bool installed=false;std::vector<std::wstring> ran;DWORD code=0;const auto realPresent=pawnio::present;const auto realLaunch=pawnio::launch;
  pawnio::present=[&]{return installed;};pawnio::launch=[&](std::wstring c,DWORD){ran.push_back(c);if(!code)installed=c.find(L"-install")!=std::wstring::npos;return code;};
  std::wstring why;need(!pawnio::install(false,why,at)&&ran.empty()&&why.find(L"not the expected file")!=std::string::npos&&GetFileAttributesW(pawnio::marker().c_str())==INVALID_FILE_ATTRIBUTES,"a setup that is not the pinned file never runs");
  pawnio::expected=pawnio::sha256(at+L"PawnIO_setup.exe");
  need(pawnio::install(false,why,at)&&ran.size()==1&&ran[0].find(L"-install -silent")!=std::wstring::npos&&GetFileAttributesW(pawnio::marker().c_str())!=INVALID_FILE_ATTRIBUTES,"install runs silently and notes that it must be removed");
  const auto gateName=L"Local\\Waymark WDIAG PawnIO fixture "+std::to_wstring(GetCurrentProcessId());
  HANDLE gate=CreateMutexW(nullptr,FALSE,gateName.c_str());need(gate!=nullptr,"create the fixture PawnIO gate");
  DWORD duringRemoval=WAIT_FAILED,removalTimeout=0;const auto mockLaunch=pawnio::launch;
  pawnio::launch=[&](std::wstring command,DWORD timeout){
   if(command.find(L"-uninstall")!=std::wstring::npos){
    removalTimeout=timeout;
    std::thread contender([&]{duringRemoval=WaitForSingleObject(gate,0);if(duringRemoval==WAIT_OBJECT_0)ReleaseMutex(gate);});contender.join();
   }
   return mockLaunch(std::move(command),timeout);
  };
  HANDLE removing=CreateEventW(nullptr,TRUE,FALSE,nullptr);need(removing!=nullptr,"create the removal fixture event");
  need(WaitForSingleObject(gate,0)==WAIT_OBJECT_0,"the mock diagnostics own the PawnIO gate");
  bool removed=false;std::thread cleanup([&]{SetEvent(removing);removed=pawnio::removeIfOurs(at);});
  const DWORD entered=WaitForSingleObject(removing,2000);
  const DWORD whileRun=WaitForSingleObject(cleanup.native_handle(),100);
  ReleaseMutex(gate);cleanup.join();CloseHandle(removing);
  need(entered==WAIT_OBJECT_0&&whileRun==WAIT_TIMEOUT,"PawnIO removal waits for the diagnostic run to release the gate");
  need(removed&&ran.size()==2&&ran[1].find(L"-uninstall -silent")!=std::wstring::npos&&GetFileAttributesW(pawnio::marker().c_str())==INVALID_FILE_ATTRIBUTES&&!installed,"WDIAG removes the PawnIO it installed");
  CloseHandle(gate);need(duringRemoval==WAIT_TIMEOUT&&removalTimeout==INFINITE,"PawnIO removal holds the named gate while the uninstaller runs");
  need(pawnio::install(true,why,at)&&installed&&!pawnio::removeIfOurs(at)&&installed,"a kept PawnIO is left installed");
  ran.clear();need(pawnio::install(false,why,at)&&ran.empty(),"a PawnIO already there is used, not reinstalled");installed=false;
  code=5;need(!pawnio::install(false,why,at)&&why.find(L"code 5")!=std::wstring::npos&&GetFileAttributesW(pawnio::marker().c_str())==INVALID_FILE_ATTRIBUTES,"a failed install leaves no removal note");
  SetEnvironmentVariableW(L"LOCALAPPDATA",saved);pawnio::expected=pawnio::SetupSha256;pawnio::present=realPresent;pawnio::launch=realLaunch;std::filesystem::remove_all(root);}
 // A stress run that could not load every processor is never a pass.
 for(int limit:{0,int(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS))-1}){face::testing::stressPinLimit=limit;auto partial=face::RunProfile(face::ProfileId::CpuThorough,nullptr,{});face::testing::stressPinLimit=-1;
  need(text(partial).find("name=\"Stress Test\" result=\"Skipped\"")!=std::string::npos&&text(partial).find("Only "+std::to_string(limit)+" of ")!=std::string::npos,"partly loaded stress is reported as skipped");
  need(!face::ParseNativeResults(partial.rawXml,profile(face::ProfileId::CpuThorough),partial.processExit).complete,"partly loaded stress is incomplete coverage");}
 // The list marks the running row by position, so the planned order is the order the tests run in.
 {const auto order=profile(face::ProfileId::CpuThorough);const auto done=face::ParseNativeResults(thorough.rawXml,order,thorough.processExit);
  for(size_t i=0;i<done.tests.size();++i)need(done.tests[i].name==order.expectedNativeNames[i],"CPU Thorough lists tests in the order they run");}
 // RAM: all 11 pattern tests pass on healthy memory; injected corruption is detected.
 auto memory=face::RunProfile(face::ProfileId::RamQuick,nullptr,{});need(memory.state==face::RunState::Completed,"RAM Quick completes");auto mem=text(memory);
 need(count(mem,"result=\"Passed\"")==12&&mem.find("name=\"Windows Memory Diagnostic\"")!=std::string::npos&&mem.find("name=\"Moving Inversion Test\"")!=std::string::npos&&mem.find("name=\"Modulo-20 Test\"")!=std::string::npos,"RAM 11 tests pass");
 need(face::ParseNativeResults(memory.rawXml,profile(face::ProfileId::RamQuick),memory.processExit).complete,"RAM findings complete");
 face::testing::memoryFault=true;auto damaged=face::RunProfile(face::ProfileId::RamQuick,nullptr,{});face::testing::memoryFault=false;need(count(text(damaged),"result=\"Failed\"")==1,"RAM corruption detected in one test");
 // Cancellation before, during (progress callback) and mid-run from another thread.
 HANDLE cancel=CreateEventW(nullptr,TRUE,TRUE,nullptr);need(face::RunProfile(face::ProfileId::RamQuick,cancel,{}).state==face::RunState::Canceled,"cancel before start");ResetEvent(cancel);
 auto interrupted=face::RunProfile(face::ProfileId::RamQuick,cancel,[&](const std::wstring&){SetEvent(cancel);});need(interrupted.state==face::RunState::Canceled&&interrupted.rawXml.empty(),"cancel from progress");ResetEvent(cancel);
 face::testing::memoryBytes=256*1024*1024;std::thread request([&]{Sleep(30);SetEvent(cancel);});auto midRun=face::RunProfile(face::ProfileId::RamQuick,cancel,{});request.join();need(midRun.state==face::RunState::Canceled,"cancel mid-run");
 ResetEvent(cancel);midRun=face::RunProfile(face::ProfileId::CpuThorough,cancel,[&](const std::wstring& stage){if(stage.find(L"Stress")!=std::wstring::npos)SetEvent(cancel);});need(midRun.state==face::RunState::Canceled,"cancel during stress");CloseHandle(cancel);
 std::cout<<"PASS FACE CPU Quick/Thorough per-core and RAM 11-pattern tests, injected core/memory faults, stress and cancellation; no vendor engine or physical disks\n";return 0;
 }catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
