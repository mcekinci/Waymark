#pragma once
#include "waylate_core.hpp"
#include <optional>
// WayLate's results for the technician, built on the run's measurements (no Windows calls; tests drive it directly):
// - a scorecard: every area Good / Watch / Problem / Not measured, with its value and the limit it was compared with,
//   so what was ruled out shows too;
// - fitness for use: real-time audio, gaming, video calls and general use, each with its own limits;
// - findings, worst and best-supported first: the evidence, how sure WayLate is, the likely cause, the steps for this
//   condition and what a fixed PC looks like on the next run;
// - a short summary of the run to keep, and better / same / worse against the last one.
namespace waylate {
enum class Grade {NotMeasured,Good,Watch,Problem};
inline const wchar_t* gradeName(Grade g){static const wchar_t* names[]={L"Not measured",L"Good",L"Watch",L"Problem"};return names[static_cast<int>(g)];}
inline Grade gradeOf(int level){return level<=0?Grade::NotMeasured:level==1?Grade::Good:level==2?Grade::Watch:Grade::Problem;}
// The native_ui tone for a grade: 0 neutral, 1 good, 2 warning, 3 problem.
inline int toneOf(Grade g){return static_cast<int>(g);}
inline Grade worse(Grade a,Grade b){return static_cast<int>(a)>=static_cast<int>(b)?a:b;}
inline Grade gradeBy(double value,double watch,double problem){return value>=problem?Grade::Problem:value>=watch?Grade::Watch:Grade::Good;}

enum class AreaId {Wake,Drivers,Cpu,Wifi,Gateway,Internet,Storage,Audio};
inline constexpr std::size_t AreaCount=8;
inline const wchar_t* areaName(AreaId a){static const wchar_t* names[]={L"Wake-up delay",L"Driver delays",L"CPU speed and limits",L"Wi-Fi signal",L"Gateway (local network)",L"Internet",L"Storage driver",L"Audio driver"};return names[static_cast<int>(a)];}
// Short names for the summary file: stable across wording changes.
inline const wchar_t* areaKey(AreaId a){static const wchar_t* keys[]={L"wake",L"drivers",L"cpu",L"wifi",L"gateway",L"internet",L"storage",L"audio"};return keys[static_cast<int>(a)];}
struct Area {AreaId id=AreaId::Wake;Grade grade=Grade::NotMeasured;std::wstring value,limit;};
using Scorecard=std::array<Area,AreaCount>;

inline bool sameFamily(const std::wstring& file,const wchar_t* sample){return family(file).name==family(sample).name;}
// The worst driver of one family (storage, audio), or none.
inline const Driver* worstOf(const Stats& s,const wchar_t* sample){const Driver* best=nullptr;for(const auto* d:s.drivers())if(sameFamily(d->file,sample)&&(!best||d->highest>best->highest))best=d;return best;}
inline bool driversTimed(const Stats& s,const Run& run){return run.traceStarted&&(s.count(Kind::Dpc)||s.count(Kind::Isr));}
inline std::wstring countText(std::uint64_t n,const wchar_t* one,const wchar_t* many){return std::to_wstring(n)+L" "+(n==1?one:many);}

inline Area familyArea(const Stats& s,const Run& run,AreaId id,const wchar_t* sample,const wchar_t* kind){
 Area a{id};a.limit=L"Good under 1 ms, problem from 2 ms";
 if(!driversTimed(s,run)){a.value=L"Driver timings not measured";return a;}
 const auto* d=worstOf(s,sample);
 if(!d){a.grade=Grade::Good;a.value=std::wstring(L"No ")+kind+L" driver activity";return a;}
 a.grade=gradeBy(d->highest,Good,Bad);a.value=d->file+L" highest "+millis(d->highest)+(d->over?L", "+countText(d->over,L"time",L"times")+L" over 1 ms":L"");return a;
}
inline Scorecard scorecard(const Stats& s,const Run& run){
 Scorecard card;
 {Area& a=card[0];a.id=AreaId::Wake;a.limit=L"Good under 2 ms, problem from 4 ms";
  if(s.wakes()){a.grade=gradeBy(s.highest(Kind::Wake),WakeGood,WakeBad);a.value=L"Highest "+millis(s.highest(Kind::Wake))+L", average "+millis(s.averageWake());}
  else a.value=run.wakeStarted?L"No wake-up samples":L"Wake-up probe not started";}
 {Area& a=card[1];a.id=AreaId::Drivers;a.limit=L"Good under 1 ms, problem from 2 ms";
  if(driversTimed(s,run)){const double peak=std::max(s.highest(Kind::Dpc),s.highest(Kind::Isr));a.grade=gradeBy(peak,Good,Bad);
   const auto list=s.drivers();a.value=L"Highest "+millis(peak)+L" ("+kindName(s.highest(Kind::Dpc)>=s.highest(Kind::Isr)?Kind::Dpc:Kind::Isr)+L")"+(list.empty()?L"":L" · "+list.front()->file);}
  else a.value=run.traceStarted?L"No driver timings":L"Driver trace not started (needs administrator)";}
 {Area& a=card[2];a.id=AreaId::Cpu;a.limit=L"Watch below 90% for a tenth of readings or below full speed for half. Problem at 70% or less for a tenth.";
  a.grade=gradeOf(cpuLevel(s));a.value=a.grade==Grade::NotMeasured?L"Not measured":cpuText(s,run);}
 {Area& a=card[3];a.id=AreaId::Wifi;a.limit=L"Watch under 40% for a tenth of the run, a drop or 3 access point changes; problem under 25%";
  a.grade=gradeOf(wifiLevel(s));
  if(a.grade==Grade::NotMeasured)a.value=run.wifiStarted?L"No readings":L"Not on Wi-Fi";
  else a.value=L"Average "+percentText(s.averageWifi())+L", lowest "+percentText(s.lowestWifi())+(s.drops()?L", "+countText(s.drops(),L"drop",L"drops"):L"")+(s.roams()?L", "+countText(s.roams(),L"access point change",L"access point changes"):L"");}
 {Area& a=card[4];a.id=AreaId::Gateway;a.limit=L"Good under 50 ms with no loss; problem from 200 ms or a drop";
  a.grade=gradeOf(networkLevel(s));
  if(a.grade==Grade::NotMeasured)a.value=!run.pingStarted?L"No IPv4 gateway":L"The gateway does not answer ping";
  else a.value=std::to_wstring(s.pingLost())+L" of "+std::to_wstring(s.pingSent())+L" lost, average "+millis(s.averagePing())+L", jitter "+millis(s.jitter())+L", highest "+millis(s.highestPing());}
 {Area& a=card[5];a.id=AreaId::Internet;a.limit=L"Good with no loss and no reply 100 ms over typical; problem from a drop or 3 spike seconds";
  a.grade=gradeOf(internetLevel(s));
  if(a.grade==Grade::NotMeasured)a.value=!run.internetStarted?L"Not measured":L"This network blocks ping";
  else a.value=std::to_wstring(s.internetLost())+L" of "+std::to_wstring(s.internetSent())+L" lost, typical "+millis(s.medianInternet())+L", jitter "+millis(s.internetJitter())+(s.internetSpikes()?L", "+countText(s.internetSpikes(),L"spike second",L"spike seconds"):L"");}
 card[6]=familyArea(s,run,AreaId::Storage,L"storport.sys",L"storage");
 card[7]=familyArea(s,run,AreaId::Audio,L"portcls.sys",L"audio");
 return card;
}
inline const Area& area(const Scorecard& card,AreaId id){return card[static_cast<std::size_t>(id)];}

// Fitness for use. Each use reads the areas it depends on with its own limits.
enum class Use {Audio,Gaming,Calls,General};
inline constexpr std::size_t UseCount=4;
inline const wchar_t* useName(Use u){static const wchar_t* names[]={L"Real-time audio",L"Gaming",L"Video calls",L"General use"};return names[static_cast<int>(u)];}
inline const wchar_t* useShort(Use u){static const wchar_t* names[]={L"Audio",L"Gaming",L"Calls",L"General"};return names[static_cast<int>(u)];}
struct Fitness {Use use=Use::Audio;Grade grade=Grade::NotMeasured;std::wstring because;};
inline std::array<Fitness,UseCount> fitness(const Stats& s,const Run& run,const Scorecard& card){
 std::array<Fitness,UseCount> out;
 const double driverPeak=std::max(s.highest(Kind::Dpc),s.highest(Kind::Isr)),wakePeak=s.highest(Kind::Wake);
 const bool timed=driversTimed(s,run),woke=s.wakes()>0;
 for(std::size_t u=0;u<UseCount;++u){
  auto& f=out[u];f.use=static_cast<Use>(u);std::vector<std::pair<Grade,std::wstring>> parts;
  const auto take=[&](AreaId id,Grade grade){if(grade==Grade::NotMeasured)return;parts.push_back({grade,std::wstring(areaName(id))+L": "+area(card,id).value});};
  const auto as=[&](AreaId id){take(id,area(card,id).grade);};
  const auto capped=[&](AreaId id,Grade cap){const auto g=area(card,id).grade;take(id,g==Grade::NotMeasured?g:static_cast<Grade>(std::min(static_cast<int>(g),static_cast<int>(cap))));};
  switch(f.use){
   case Use::Audio: // sub-millisecond driver work: the scorecard's own limits
    as(AreaId::Wake);as(AreaId::Drivers);as(AreaId::Storage);as(AreaId::Audio);as(AreaId::Cpu);break;
   case Use::Gaming: // a frame takes 7-16 ms: driver stalls matter from 2 ms, the network by loss and spikes
    if(timed)take(AreaId::Drivers,gradeBy(driverPeak,Bad,2*Bad));if(woke)take(AreaId::Wake,gradeBy(wakePeak,WakeBad,2*WakeBad));
    as(AreaId::Cpu);as(AreaId::Gateway);as(AreaId::Internet);as(AreaId::Wifi);break;
   case Use::Calls: // loss and jitter break a call; the PC itself only when it stalls for several milliseconds
    as(AreaId::Internet);as(AreaId::Gateway);as(AreaId::Wifi);capped(AreaId::Cpu,Grade::Watch);
    if(timed)take(AreaId::Drivers,gradeBy(driverPeak,2*Bad,4*Bad));break;
   case Use::General: // only stalls and outages a person notices
    if(timed)take(AreaId::Drivers,gradeBy(driverPeak,4*Bad,10000.0));
    take(AreaId::Gateway,s.pingDrops()?Grade::Problem:area(card,AreaId::Gateway).grade==Grade::NotMeasured?Grade::NotMeasured:Grade::Good);
    take(AreaId::Internet,s.internetDrops()?Grade::Problem:area(card,AreaId::Internet).grade==Grade::NotMeasured?Grade::NotMeasured:Grade::Good);
    take(AreaId::Wifi,s.drops()?Grade::Problem:area(card,AreaId::Wifi).grade==Grade::Problem?Grade::Watch:area(card,AreaId::Wifi).grade==Grade::NotMeasured?Grade::NotMeasured:Grade::Good);
    capped(AreaId::Cpu,cpuLevel(s)==3?Grade::Problem:Grade::Watch);break;
  }
  for(const auto& p:parts)f.grade=worse(f.grade,p.first);
  if(f.grade==Grade::NotMeasured){f.because=L"Nothing this use depends on was measured.";continue;}
  if(f.grade==Grade::Good){f.because=std::to_wstring(parts.size())+(parts.size()==1?L" area it depends on was":L" areas it depends on were")+L" within its limits.";}
  else for(const auto& p:parts)if(p.first==f.grade){if(!f.because.empty())f.because+=L"; ";f.because+=p.second;}
  if(run.phase!=RunPhase::Collecting&&run.seconds<60.0)f.because+=L" Short run ("+elapsedText(run.seconds)+L"): a longer run is more certain.";
 }
 return out;
}

// The seconds an area had a problem, for confidence and for linking areas to each other.
inline std::vector<std::size_t> problemSeconds(const Stats& s,AreaId id){
 std::vector<std::size_t> out;const auto& list=s.seconds();const double wifi=s.medianWifi(),spike=s.medianInternet()+InternetSpike;
 const bool gateway=s.pingReplies()>0,internet=s.internetReplies()>0;
 const auto familyOver=[&](const Second& b,const wchar_t* sample){for(const auto& [file,micros]:b.driverMicros)if(micros>=Good&&sameFamily(file,sample))return true;return false;};
 for(std::size_t sec=0;sec<list.size();++sec){
  const auto& b=list[sec];bool hit=false;
  switch(id){
   case AreaId::Wake:hit=b.peak(Kind::Wake).micros>=WakeGood;break;
   case AreaId::Drivers:hit=b.peak(Kind::Dpc).micros>=Good||b.peak(Kind::Isr).micros>=Good;break;
   case AreaId::Cpu:hit=b.cpuLimit>=0.0&&b.cpuLimit<100.0;break;
   case AreaId::Wifi:hit=b.wifiDown||Stats::weakWifi(b,wifi);break;
   case AreaId::Gateway:hit=(gateway&&b.pingLost)||b.ping.micros>=PingGood;break;
   case AreaId::Internet:hit=(internet&&b.internetLost)||(b.internet.measured()&&b.internet.micros>=spike);break;
   case AreaId::Storage:hit=familyOver(b,L"storport.sys");break;
   case AreaId::Audio:hit=familyOver(b,L"portcls.sys");break;
  }
  if(hit)out.push_back(sec);
 }
 return out;
}
// Runs of problem seconds separated by at least one quiet second.
inline std::size_t episodes(const std::vector<std::size_t>& seconds){std::size_t n=0;for(std::size_t i=0;i<seconds.size();++i)n+=i==0||seconds[i]>seconds[i-1]+1;return n;}
// How many of `a` came within a second of one of `b`.
inline std::size_t nearby(const std::vector<std::size_t>& a,const std::vector<std::size_t>& b){
 std::size_t n=0;for(const auto x:a)n+=std::any_of(b.begin(),b.end(),[&](std::size_t y){return (x>y?x-y:y-x)<=1;});return n;
}
inline bool symptomNear(const Stats& s,const std::vector<std::size_t>& seconds){
 for(const double at:s.symptoms()){const auto m=static_cast<std::size_t>(at);for(const auto x:seconds)if((x>m?x-m:m-x)<=1)return true;}return false;
}

enum class Confidence {Once,Recurring,Symptom};
inline const wchar_t* confidenceName(Confidence c){return c==Confidence::Symptom?L"Matched to a marked symptom":c==Confidence::Recurring?L"Recurring":L"Seen once";}
struct Finding {AreaId area=AreaId::Wake;Grade grade=Grade::Watch;Confidence confidence=Confidence::Once;std::wstring title,evidence,cause,fixed;std::vector<std::wstring> steps;};

inline std::vector<std::wstring> familySteps(const std::wstring& file,bool wifiLinked,bool wired){
 std::vector<std::wstring> steps;const auto add=[&](std::wstring step){if(std::find(steps.begin(),steps.end(),step)==steps.end())steps.push_back(std::move(step));};
 const auto lowerFile=lower(file);
 if(sameFamily(file,L"ndis.sys")){
  if(wifiLinked)add(L"The delays came with Wi-Fi trouble: run WayLate again on wired Ethernet. If they stop, the Wi-Fi adapter or its driver is the cause.");
  else if(!wired)add(L"Run WayLate again with Wi-Fi turned off and a network cable in: if the delays stop, it is the Wi-Fi adapter or its driver.");
 }
 if(sameFamily(file,L"usbxhci.sys"))add(L"Unplug USB devices one at a time (docks and hubs first, then webcams, audio interfaces and dongles), measuring after each: the delays stop when the right one is out.");
 if(sameFamily(file,L"nvlddmkm.sys"))add(lowerFile.find(L"dxg")!=std::wstring::npos?L"dxgkrnl is Windows' graphics core: update the GPU driver with a clean install from the GPU maker, then measure again.":L"Update the GPU driver with a clean install from the GPU maker (or roll back a recent update), then measure again.");
 // The network family's own advice repeats the wired test as a general step; the specific one above replaces it.
 const bool tested=sameFamily(file,L"ndis.sys")&&!steps.empty();
 for(const auto& step:family(file).advice)if(!tested||std::wstring(step).find(L"Wi-Fi adapter off")==std::wstring::npos)add(step);
 return steps;
}
inline bool driverTooShort(double driver,double wake){return wake>=WakeGood&&driver<wake/3.0;}
inline Kind topDriverKind(const Second& b){return b.peak(Kind::Dpc).micros>=b.peak(Kind::Isr).micros?Kind::Dpc:Kind::Isr;}
inline std::optional<std::size_t> chartSecond(int x,int left,int right,double span,std::size_t count){
 if(x<left||x>right||right<=left||span<=0.0||!count)return {};
 const auto second=x==right?static_cast<std::size_t>(std::ceil(span))-1:static_cast<std::size_t>(span*(x-left)/(right-left));
 return second<count?std::optional<std::size_t>(second):std::nullopt;
}
inline std::array<std::wstring,6> secondDetails(const Second& b,std::size_t second){
 const auto reading=[](const Peak& p){return p.measured()?millis(p.micros):std::wstring(L"not measured");};
 const auto driver=[&](Kind k){const auto& p=b.peak(k);return (p.file.empty()?L"":p.file+L" ")+reading(p);};
 const auto ping=[&](const Peak& p,std::uint32_t lost){return lost?std::wstring(L"lost"):reading(p);};
 const auto& wake=b.peak(Kind::Wake);const auto kind=topDriverKind(b);
 const auto& top=b.peak(kind);const auto& other=b.peak(kind==Kind::Dpc?Kind::Isr:Kind::Dpc);
 const bool held=b.cpuLimit>=0.0&&b.cpuLimit<100.0;
 const auto cpu=held?L"CPU held back to "+percentText(b.cpuLimit)+L" of normal":
   b.cpuLimit>=0.0?std::wstring(L"CPU not held back"):std::wstring(L"CPU limit not measured");
 auto cause=std::wstring(L"No clear cause in this second");
 if(top.micros>=Good&&top.micros>=1.5*other.micros&&!driverTooShort(top.micros,wake.micros)&&!top.file.empty()&&lower(top.file)!=L"unknown driver"&&!family(top.file).hidden)
  cause=top.file+(kind==Kind::Dpc?L" DPC ":L" ISR ")+millis(top.micros);
 else if(held&&wake.micros>=WakeGood)cause=cpu;
 else if(b.wifiDown)cause=L"Wi-Fi link dropped";
 return {elapsedText(static_cast<double>(second)),L"Wake-up "+reading(wake),
  L"DPC "+driver(Kind::Dpc)+L"  |  ISR "+driver(Kind::Isr),
  L"Gateway "+ping(b.ping,b.pingLost)+L"  |  Internet "+ping(b.internet,b.internetLost),
  cpu+L"  |  Wi-Fi "+(b.wifi>=0.0?percentText(b.wifi):L"not measured"),cause};
}
inline std::vector<Finding> findings(const Stats& s,const Run& run,const Scorecard& card){
 std::vector<Finding> out;
 const auto wifiSeconds=problemSeconds(s,AreaId::Wifi),cpuSeconds=problemSeconds(s,AreaId::Cpu);
 const auto web=internetMatch(s);const auto cpu=cpuMatch(s);const bool cpuLinked=cpu.problems>=2&&cpu.slowed*2>cpu.problems;
 const auto air=wifiMatch(s);const bool airLinked=air.problems>=2&&air.weak*2>air.problems;const bool wired=!run.wifiStarted&&run.pingStarted;
 for(const auto& a:card){
  if(a.grade!=Grade::Watch&&a.grade!=Grade::Problem)continue;
  Finding f;f.area=a.id;f.grade=a.grade;const auto seconds=problemSeconds(s,a.id);
  f.confidence=symptomNear(s,seconds)?Confidence::Symptom:episodes(seconds)>=2?Confidence::Recurring:Confidence::Once;
  const auto linkWifi=[&]{if(wifiSeconds.empty()||seconds.empty())return std::wstring();const auto n=nearby(seconds,wifiSeconds);return n?L", "+std::to_wstring(n)+L" of "+std::to_wstring(seconds.size())+L" during weak or dropped Wi-Fi":std::wstring();};
  const auto linkCpu=[&]{if(cpuSeconds.empty()||seconds.empty())return std::wstring();const auto n=nearby(seconds,cpuSeconds);return n?L", "+std::to_wstring(n)+L" of "+std::to_wstring(seconds.size())+L" while the CPU was held back":std::wstring();};
  switch(a.id){
   case AreaId::Drivers:case AreaId::Storage:case AreaId::Audio:{
    const Driver* d=a.id==AreaId::Storage?worstOf(s,L"storport.sys"):a.id==AreaId::Audio?worstOf(s,L"portcls.sys"):nullptr;
    if(!d){const auto list=s.drivers();d=list.empty()?nullptr:list.front();}
    if(!d)continue;
    const bool linked=airLinked||nearby(seconds,wifiSeconds)*2>seconds.size();
    f.title=d->file+L": "+kindName(d->worst)+L" delays up to "+millis(d->highest);
    f.evidence=d->file+L" "+millis(d->highest)+L", "+countText(d->over,L"time",L"times")+L" over 1 ms in "+countText(d->count,L"event",L"events")+linkWifi()+linkCpu()+L".";
    f.cause=family(d->file).name;f.steps=familySteps(d->file,linked,wired);
    if(cpuLinked)f.steps.push_back(L"The CPU was held back at the same moments: set the power mode to Best performance and run a laptop on its charger, then measure again.");
    f.fixed=L"Next run: "+d->file+L" under 1 ms, with no seconds over the limit.";
    break;}
   case AreaId::Wake:{
    const auto association=wakeAssociation(s,run);
    f.title=L"Wake-up delays up to "+millis(s.highest(Kind::Wake));
    f.evidence=countText(seconds.size(),L"second",L"seconds")+L" over 2 ms in "+countText(episodes(seconds),L"episode",L"episodes")+linkCpu()+L".";
    const auto* driver=association.recurring?s.find(association.file):nullptr;
    double nextDriverPeak=0.0;
    if(driver)for(const auto* candidate:s.drivers())if(candidate!=driver)nextDriverPeak=std::max(nextDriverPeak,candidate->highest);
    if(driver&&driver->highest>=Good&&driver->highest>=1.5*nextDriverPeak&&
       !family(driver->file).hidden&&!driverTooShort(driver->highest,s.highest(Kind::Wake))){
     f.evidence+=L" "+driver->file+L" had elevated activity in "+std::to_wstring(association.overlap)+L" of "+std::to_wstring(association.episodes)+L" episodes.";
     f.cause=family(driver->file).name;f.steps=familySteps(driver->file,airLinked,wired);
    }else{
     const double driverPeak=std::max(s.highest(Kind::Dpc),s.highest(Kind::Isr));
     if(driversTimed(s,run)&&driverTooShort(driverPeak,s.highest(Kind::Wake)))
      f.evidence+=L" The measured DPC and ISR peaks are too short to explain the longest wake-up delays.";
     f.cause=cpuLinked&&cpu.limited?L"CPU power or heat limit":cpuLinked?L"CPU running below its usual speed":L"Unresolved";
     f.steps={L"Plug in the laptop, choose Best performance in Windows, then measure again.",
      L"Check the PC maker's power and thermal settings and review the power settings in BIOS.",
      L"Check which high-priority processes were active during the delay, then repeat with the same workload."};
    }
    f.fixed=L"Goal: wake-up delays under 2 ms.";break;}
   case AreaId::Cpu:{
    f.title=L"CPU held back: allowed as low as "+percentText(s.lowestLimit())+L" of its speed";
    f.evidence=L"Held below full speed in "+percentText(100.0*s.belowShare())+L" of readings"+(cpu.problems?L"; "+std::to_wstring(cpu.slowed)+L" of "+countText(cpu.problems,L"problem second",L"problem seconds")+L" came while it ran slow":L"")+L".";
    f.cause=L"power or heat limit";
    f.steps={L"Run a laptop on its charger and set the power mode to Best performance.",L"Check the fans and vents for dust, and the temperatures in WDIAG while the PC is busy.",L"Update the BIOS/UEFI and the chipset driver from the PC maker.",L"Check the PC maker’s power and thermal settings, including quiet or battery-saver profiles in BIOS."};
    f.fixed=L"Next run: the CPU allowed 100% almost all the time.";break;}
   case AreaId::Wifi:{
    f.title=s.drops()?L"Wi-Fi connection dropped "+countText(s.drops(),L"time",L"times"):s.weakShare()>=0.1?L"Weak Wi-Fi: signal as low as "+percentText(s.lowestWifi()):L"Wi-Fi changed access point "+countText(s.roams(),L"time",L"times");
    f.evidence=area(card,AreaId::Wifi).value+(air.problems?L"; "+std::to_wstring(air.weak)+L" of "+countText(air.problems,L"second",L"seconds")+L" with network problems came with weak Wi-Fi":L"")+L".";
    f.cause=L"Wi-Fi link";
    if(s.drops())f.steps.push_back(L"Turn off power saving for the Wi-Fi adapter (Device Manager, Power Management) and update its driver from the PC maker.");
    if(s.weakShare()>=0.1)f.steps.push_back(L"Move closer to the router or a mesh point, or use the 5 GHz band, then measure again.");
    if(s.roams()>=3)f.steps.push_back(L"The PC kept changing access point: lower the adapter's roaming aggressiveness, or give the mesh points separate names to test.");
    f.steps.push_back(L"Run WayLate on wired Ethernet to confirm: if the network is fine there, the Wi-Fi link is the cause.");
    f.fixed=L"Next run: signal over 40% throughout, no drops.";break;}
   case AreaId::Gateway:{
    const auto match=networkMatch(s);
    f.title=s.pingDrops()?L"Local network drops: "+std::to_wstring(s.pingLost())+L" of "+std::to_wstring(s.pingSent())+L" gateway replies lost":L"Gateway slow: up to "+millis(s.highestPing());
    f.evidence=area(card,AreaId::Gateway).value+linkWifi()+(match.nearby?L"; "+std::to_wstring(match.nearby)+L" came next to a wake-up spike or a busy network driver":L"")+L".";
    f.cause=airLinked||nearby(seconds,wifiSeconds)*2>seconds.size()?L"Wi-Fi link":match.nearby*2>match.problems?L"this PC's network driver":L"local network: link, cable or router";
    if(run.wifiStarted)f.steps.push_back(L"Run WayLate on wired Ethernet next to the router: if replies are still lost, it is the router or cable; if not, the Wi-Fi link.");
    else f.steps.push_back(L"Try another network cable and router port, then measure again.");
    f.steps.push_back(L"Restart the router and check for a firmware update.");
    if(match.nearby)f.steps.push_back(L"Update the network adapter driver: this PC's network driver was busy at the same moments.");
    f.fixed=L"Next run: no lost gateway replies, all under 50 ms.";break;}
   case AreaId::Internet:{
    f.title=s.internetDrops()?L"Internet drops: "+std::to_wstring(s.internetLost())+L" of "+std::to_wstring(s.internetSent())+L" replies lost":s.internetLost()?L"Internet lost "+std::to_wstring(s.internetLost())+L" of "+std::to_wstring(s.internetSent())+L" replies":L"Internet ping spiked to "+millis(s.highestInternet());
    f.evidence=area(card,AreaId::Internet).value;
    if(web.problems)f.evidence+=L"; the router answered normally in "+std::to_wstring(web.beyond)+L" and also failed in "+std::to_wstring(web.local)+L" of "+countText(web.problems,L"problem second",L"problem seconds");
    f.evidence+=L".";
    if(web.beyond&&!web.local){f.cause=L"internet provider or line";f.steps={L"Contact the internet provider with this report: the router answered while the internet did not.",L"Measure again at another time of day to see whether it follows busy hours.",L"Restart the modem/router once, then measure again."};}
    else if(web.local){f.cause=L"local link: Wi-Fi, cable or router";f.steps={run.wifiStarted?L"Run WayLate on wired Ethernet next to the router to separate the Wi-Fi from the router.":L"Try another network cable and router port.",L"Restart the router and check for a firmware update."};}
    else{f.cause=L"not placed: the gateway does not answer ping";f.steps={L"Measure again on wired Ethernet next to the router.",L"If it continues, contact the internet provider with this report."};}
    f.fixed=L"Next run: no lost internet replies and no spikes.";break;}
  }
  out.push_back(std::move(f));
 }
 std::stable_sort(out.begin(),out.end(),[](const Finding& a,const Finding& b){
  if(a.grade!=b.grade)return static_cast<int>(a.grade)>static_cast<int>(b.grade);
  return static_cast<int>(a.confidence)>static_cast<int>(b.confidence);});
 return out;
}

// A run kept for the next one: when, and each area's grade and value.
struct Summary {std::wstring when;std::array<std::pair<Grade,std::wstring>,AreaCount> areas{};};
inline Summary summarize(const Scorecard& card,const std::wstring& when){Summary s;s.when=when;for(std::size_t i=0;i<AreaCount;++i)s.areas[i]={card[i].grade,card[i].value};return s;}
inline std::wstring serialize(const Summary& s){
 std::wstring out=L"WayLate last run 1\r\nwhen="+s.when+L"\r\n";
 for(std::size_t i=0;i<AreaCount;++i){auto value=s.areas[i].second;for(auto& c:value)if(c==L'\r'||c==L'\n')c=L' ';out+=std::wstring(areaKey(static_cast<AreaId>(i)))+L"="+std::to_wstring(static_cast<int>(s.areas[i].first))+L"|"+value+L"\r\n";}
 return out;
}
inline std::optional<Summary> parse(const std::wstring& text){
 if(text.rfind(L"WayLate last run 1",0)!=0)return {};
 Summary s;std::size_t start=0;bool any=false;
 while(start<text.size()){auto end=text.find(L'\n',start);if(end==std::wstring::npos)end=text.size();auto line=text.substr(start,end-start);start=end+1;if(!line.empty()&&line.back()==L'\r')line.pop_back();
  const auto eq=line.find(L'=');if(eq==std::wstring::npos)continue;const auto key=line.substr(0,eq),value=line.substr(eq+1);
  if(key==L"when"){s.when=value;continue;}
  for(std::size_t i=0;i<AreaCount;++i)if(key==areaKey(static_cast<AreaId>(i))){const auto bar=value.find(L'|');if(bar==std::wstring::npos||bar!=1||value[0]<L'0'||value[0]>L'3')return {};s.areas[i]={static_cast<Grade>(value[0]-L'0'),value.substr(bar+1)};any=true;}
 }
 if(!any)return {};return s;
}
enum class Change {None,Better,Same,Worse};
inline Change compare(Grade before,Grade now){
 if(before==Grade::NotMeasured||now==Grade::NotMeasured)return Change::None;
 return now==before?Change::Same:static_cast<int>(now)<static_cast<int>(before)?Change::Better:Change::Worse;
}
inline const wchar_t* changeName(Change c){return c==Change::Better?L"better":c==Change::Worse?L"worse":c==Change::Same?L"same":L"";}

// The report's results part: scorecard, fitness, findings with their steps, and the comparison with the last run.
inline std::wstring results(const Stats& s,const Run& run,const std::optional<Summary>& previous){
 const auto card=scorecard(s,run);std::wstring out=L"Scorecard\r\n";
 for(const auto& a:card){
  out+=std::wstring(areaName(a.id))+L": "+gradeName(a.grade)+L" · "+a.value;
  if(previous){const auto& before=previous->areas[static_cast<std::size_t>(a.id)];const auto c=compare(before.first,a.grade);if(c!=Change::None)out+=std::wstring(L" · ")+changeName(c)+L" than the last run ("+gradeName(before.first)+L")";}
  out+=L"\r\n";
 }
 if(previous)out+=L"Last run: "+previous->when+L"\r\n";
 out+=L"\r\nFitness for use\r\n";
 for(const auto& f:fitness(s,run,card))out+=std::wstring(useName(f.use))+L": "+gradeName(f.grade)+L" · "+f.because+L"\r\n";
 const auto list=findings(s,run,card);
 out+=L"\r\nFindings, most important first\r\n";
 if(list.empty())out+=L"Nothing over the limits in the measured areas.\r\n";
 for(std::size_t i=0;i<list.size();++i){const auto& f=list[i];
  out+=std::to_wstring(i+1)+L". "+f.title+L" ("+gradeName(f.grade)+L", "+confidenceName(f.confidence)+L")\r\n   Evidence: "+f.evidence+L"\r\n   Likely cause: "+f.cause+L"\r\n";
  for(const auto& step:f.steps)out+=L"   - "+step+L"\r\n";
  out+=L"   "+f.fixed+L"\r\n";
 }
 // How the worst drivers' times were spread, so one long delay reads differently from many.
 const auto drivers=s.drivers();std::size_t shown=0;
 for(const auto* d:drivers){if(shown==3||d->highest<Good)break;if(!shown)out+=L"\r\nDelay spread of the worst drivers (under 0.25 / 0.5 / 1 / 2 / 4 ms / 4 ms or more)\r\n";++shown;
  out+=d->file+L": ";for(std::size_t b=0;b<d->buckets.size();++b)out+=(b?L" / ":L"")+std::to_wstring(d->buckets[b]);out+=L"\r\n";}
 return out;
}
// The saved report: the core report with the plain headline (the fitness verdicts replace the single verdict word) and the
// results before the coverage details.
inline std::wstring fullReport(const Stats& s,const Run& run,const std::wstring& when,const std::wstring& computer,bool replay,const std::optional<Summary>& previous){
 auto out=report(s,run,when,computer,replay);
 const auto v=judge(s,run);const auto line=verdictLine(v);
 if(const auto at=out.find(L"\r\n\r\n"+line+L"\r\n");at!=std::wstring::npos&&line!=v.headline)out.replace(at+4,line.size(),v.headline);
 if(run.phase==RunPhase::Ready)return out;
 const auto coverage=out.find(L"\r\nCoverage\r\n");
 if(coverage!=std::wstring::npos)out.insert(coverage+2,results(s,run,previous)+L"\r\n");
 return out;
}
}
