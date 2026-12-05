#include "../src/waylate_analysis.hpp"
#include "../src/waylate_graph.hpp"
#include <iostream>
using namespace waylate;
namespace {
int failures=0;
void check(bool condition,const char* name){if(!condition){std::cerr<<"FAIL "<<name<<"\n";++failures;}}
bool has(const std::wstring& text,const std::wstring& part){return text.find(part)!=std::wstring::npos;}
Run measured(double seconds=120.0){Run r;r.phase=RunPhase::Finished;r.seconds=seconds;r.wakeStarted=r.traceStarted=r.trace.lossKnown=true;
 r.pingStarted=r.internetStarted=r.cpuStarted=r.wifiStarted=true;r.gateway=L"192.168.1.1 (Wi-Fi)";r.internet=L"1.1.1.1";r.wifi=L"Wi-Fi adapter";return r;}
// A healthy two minutes: every area measured and inside its limits. `change` alters one second before it is added.
struct Tick {double wake=500.0,dpc=120.0,isr=60.0,ping=3000.0,internet=20000.0,allowed=100.0,wifi=80.0;const wchar_t* driver=L"ndis.sys";};
template<class Change> Stats run(Change change){
 Stats s;
 for(int t=0;t<120;++t){Tick x;change(t,x);const double at=t+0.3;
  s.add(Kind::Wake,at,x.wake);s.add(Kind::Dpc,at,x.dpc,x.driver,L"",L"Device");s.add(Kind::Isr,at+0.1,x.isr,L"USBXHCI.SYS");
  s.addPing(at,x.ping);s.addInternetPing(at+0.2,x.internet);s.addCpu(at,x.allowed<100.0?x.allowed:98.0,x.allowed);s.addWifi(at,x.wifi,x.wifi>0.0?-55.0:0.0,400.0,false);}
 return s;
}
Stats clean(){return run([](int,Tick&){});}
const Finding* find(const std::vector<Finding>& list,AreaId id){for(const auto& f:list)if(f.area==id)return &f;return nullptr;}
bool anyStep(const Finding* f,const std::wstring& part){if(!f)return false;for(const auto& s:f->steps)if(has(s,part))return true;return false;}
}
int main(){
 const auto r=measured();
 {// A clean PC: every area Good, nothing to fix, every use fine, and the ruled-out areas still listed.
  const auto s=clean();const auto card=scorecard(s,r);
  bool allGood=true;for(const auto& a:card)allGood&=a.grade==Grade::Good;check(allGood,"clean run: every area is Good");
  check(has(area(card,AreaId::Storage).value,L"No storage driver activity")&&has(area(card,AreaId::Drivers).limit,L"1 ms"),"clean run: storage ruled out, limits shown");
  check(findings(s,r,card).empty(),"clean run: no findings");
  bool fit=true;for(const auto& f:fitness(s,r,card))fit&=f.grade==Grade::Good;check(fit,"clean run: fit for every use");
  check(has(results(s,r,std::nullopt),L"Nothing over the limits"),"clean report says nothing was over the limits");
 }
 {// Nothing started: Not measured, never Good.
  Run bare;bare.phase=RunPhase::Finished;bare.seconds=60.0;const auto card=scorecard(Stats{},bare);
  bool none=true;for(const auto& a:card)none&=a.grade==Grade::NotMeasured;check(none,"no sources: every area Not measured");
  check(fitness(Stats{},bare,card)[0].grade==Grade::NotMeasured,"no sources: fitness not measured");
 }
 // CPU held back for a quarter of the run.
 const auto cpu=run([](int t,Tick& x){if(t>=10&&t<40)x.allowed=45.0;});
 const auto cpuCard=scorecard(cpu,r);const auto cpuFindings=findings(cpu,r,cpuCard);
 check(area(cpuCard,AreaId::Cpu).grade==Grade::Problem&&area(cpuCard,AreaId::Drivers).grade==Grade::Good,"CPU run: only the CPU row fails");
 check(cpuFindings.size()==1&&anyStep(find(cpuFindings,AreaId::Cpu),L"charger")&&has(find(cpuFindings,AreaId::Cpu)->cause,L"power or heat"),"CPU run: power steps");
 check(fitness(cpu,r,cpuCard)[static_cast<int>(Use::Calls)].grade==Grade::Watch&&fitness(cpu,r,cpuCard)[static_cast<int>(Use::Audio)].grade==Grade::Problem,"CPU limits matter more to audio than to calls");
 // Weak Wi-Fi for twenty seconds, with gateway replies lost inside it.
 const auto air=run([](int t,Tick& x){if(t>=30&&t<50)x.wifi=20.0;if(t==35||t==36)x.ping=-1.0;});
 const auto airCard=scorecard(air,r);const auto airFindings=findings(air,r,airCard);
 check(area(airCard,AreaId::Wifi).grade==Grade::Problem&&area(airCard,AreaId::Gateway).grade==Grade::Problem&&area(airCard,AreaId::Drivers).grade==Grade::Good,"Wi-Fi run: Wi-Fi and gateway fail, drivers fine");
 check(anyStep(find(airFindings,AreaId::Wifi),L"5 GHz")&&find(airFindings,AreaId::Gateway)&&find(airFindings,AreaId::Gateway)->cause==L"Wi-Fi link","Wi-Fi run: the gateway losses are put on the Wi-Fi link");
 check(fitness(air,r,airCard)[static_cast<int>(Use::Calls)].grade==Grade::Problem&&fitness(air,r,airCard)[static_cast<int>(Use::Audio)].grade==Grade::Good,"Wi-Fi run: bad for calls, fine for audio");
 // The internet provider: internet replies lost while the router answers.
 const auto isp=run([](int t,Tick& x){if(t>=50&&t<53)x.internet=-1.0;if(t==90)x.internet=-1.0;});
 const auto ispCard=scorecard(isp,r);const auto ispFindings=findings(isp,r,ispCard);
 check(area(ispCard,AreaId::Internet).grade==Grade::Problem&&area(ispCard,AreaId::Gateway).grade==Grade::Good,"ISP run: only the internet fails");
 check(ispFindings.size()==1&&ispFindings[0].cause==L"internet provider or line"&&anyStep(&ispFindings[0],L"Contact the internet provider")&&ispFindings[0].confidence==Confidence::Recurring,"ISP run: provider steps, recurring");
 check(fitness(isp,r,ispCard)[static_cast<int>(Use::General)].grade==Grade::Problem,"an internet drop is noticed in general use");
 // A network driver over the limit three times, with no network trouble.
 const auto drv=run([](int t,Tick& x){if(t==20||t==60||t==100)x.dpc=3000.0;});
 const auto drvCard=scorecard(drv,r);const auto drvFindings=findings(drv,r,drvCard);const auto drvFit=fitness(drv,r,drvCard);
 check(area(drvCard,AreaId::Drivers).grade==Grade::Problem&&has(area(drvCard,AreaId::Drivers).value,L"ndis.sys"),"driver run: the driver row names ndis.sys");
 check(drvFindings.size()==1&&drvFindings[0].confidence==Confidence::Recurring&&has(drvFindings[0].evidence,L"3 times over 1 ms")&&anyStep(&drvFindings[0],L"Wi-Fi turned off")&&!anyStep(&drvFindings[0],L"Wi-Fi adapter off"),"driver run: evidence and one off-Wi-Fi test, not two");
 check(drvFit[static_cast<int>(Use::Audio)].grade==Grade::Problem&&drvFit[static_cast<int>(Use::Gaming)].grade==Grade::Watch&&drvFit[static_cast<int>(Use::Calls)].grade==Grade::Good&&has(drvFit[0].because,L"ndis.sys"),"driver run: each use reads the 3 ms with its own limits");
 const auto* worst=drv.find(L"ndis.sys");check(worst&&worst->buckets[0]==117&&worst->buckets[4]==3&&has(results(drv,r,std::nullopt),L"ndis.sys: 117 / 0 / 0 / 0 / 3 / 0"),"driver run: delay spread per driver");
 // Storage and USB drivers get their own steps.
 const auto disk=run([](int t,Tick& x){if(t==40){x.dpc=1500.0;x.driver=L"storport.sys";}});
 const auto diskFindings=findings(disk,r,scorecard(disk,r));
 check(area(scorecard(disk,r),AreaId::Storage).grade==Grade::Watch&&anyStep(find(diskFindings,AreaId::Storage),L"Drive Health")&&anyStep(find(diskFindings,AreaId::Storage),L"firmware"),"storage run: firmware and Drive Health");
 const auto usb=run([](int t,Tick& x){if(t==40||t==80){x.dpc=2500.0;x.driver=L"USBXHCI.SYS";}});
 check(anyStep(find(findings(usb,r,scorecard(usb,r)),AreaId::Drivers),L"Unplug USB devices one at a time"),"USB run: unplug order");
 check(drvFindings[0].steps.front()!=find(diskFindings,AreaId::Storage)->steps.front()&&ispFindings[0].steps.front()!=cpuFindings[0].steps.front(),"recommendations differ by condition");
 // Mixed: a held CPU, a driver spike in the same seconds and a marked symptom there.
 auto mixed=run([](int t,Tick& x){if(t>=60&&t<75)x.allowed=40.0;if(t==62||t==70)x.dpc=2600.0;});mixed.markSymptom(62.5);
 const auto mixedFindings=findings(mixed,r,scorecard(mixed,r));const auto* driverFinding=find(mixedFindings,AreaId::Drivers);
 check(mixedFindings.size()==2&&driverFinding&&driverFinding->confidence==Confidence::Symptom&&mixedFindings[0].area==AreaId::Drivers,"mixed run: the symptom-matched finding ranks first");
 check(has(driverFinding->evidence,L"2 of 2 while the CPU was held back")&&anyStep(driverFinding,L"Best performance"),"mixed run: the driver finding names the CPU limit");
 Stats dell;
 for(int t=0;t<130;++t){
  const double at=t+0.5;
  dell.add(Kind::Wake,at,t%2?500.0:15100.0);
  dell.add(Kind::Dpc,at,t%2==0&&t<28?308.0:90.0,L"iaStorVD.sys");
  dell.add(Kind::Isr,at,t==0?1300.0:60.0,L"ACPI.sys");
  dell.addCpu(at,79.0,79.0);dell.addPing(at,-1.0);dell.addInternetPing(at,42000.0);
  dell.addWifi(at,65.0,-60.0,400.0,false);
 }
 const auto dellCard=scorecard(dell,r);const auto dellFindings=findings(dell,r,dellCard);
 const auto* wakeFinding=find(dellFindings,AreaId::Wake);
 check(wakeFinding&&has(wakeFinding->cause,L"power")&&has(wakeFinding->evidence,L"too short"),"Dell capture: investigate CPU or power");
 check(area(dellCard,AreaId::Cpu).grade>=Grade::Watch&&area(dellCard,AreaId::Storage).grade==Grade::Good&&!find(dellFindings,AreaId::Storage),"Dell capture: CPU and storage agree across findings and scorecard");
 const auto* diskFinding=find(diskFindings,AreaId::Storage);
 check(diskFinding&&std::count_if(diskFinding->steps.begin(),diskFinding->steps.end(),[](const auto& step){return has(step,L"firmware");})==1,"storage advice mentions drive firmware once");
 const auto detail=secondDetails(dell.seconds()[0],0);
 check(detail[0]==L"0:00"&&has(detail[1],L"15.1 ms")&&has(detail[2],L"iaStorVD.sys")&&has(detail[2],L"ACPI.sys")&&has(detail[3],L"lost")&&has(detail[3],L"42.0 ms")&&has(detail[4],L"79%")&&has(detail[4],L"65%")&&has(detail[5],L"CPU held back"),"Dell capture: tooltip data");
 check(chartSecond(10,10,110,130.0,130)==std::size_t{0}&&chartSecond(60,10,110,130.0,130)==std::size_t{65}&&chartSecond(110,10,110,130.0,130)==std::size_t{129}&&!chartSecond(9,10,110,130.0,130)&&!chartSecond(60,10,110,130.0,3),"chart hit test");
 const auto dominant=run([](int t,Tick& x){if(t%12==0){x.wake=4500.0;x.dpc=2800.0;x.driver=L"storport.sys";}});
 const auto dominantFindings=findings(dominant,r,scorecard(dominant,r));
 check(find(dominantFindings,AreaId::Wake)&&find(dominantFindings,AreaId::Wake)->cause==L"storage driver","dominant recurring driver is named");
 const auto closeDriver=run([](int t,Tick& x){if(t%12==0){x.wake=4500.0;x.dpc=2800.0;x.driver=L"storport.sys";}if(t==59)x.isr=2400.0;});
 const auto closeFindings=findings(closeDriver,r,scorecard(closeDriver,r));
 check(find(closeFindings,AreaId::Wake)&&find(closeFindings,AreaId::Wake)->cause!=L"storage driver","driver peak needs a clear lead");
 // Jitter on the internet line.
 const auto jumpy=run([](int t,Tick& x){x.internet=t%2?20000.0:60000.0;});check(jumpy.internetJitter()==40000.0&&has(area(scorecard(jumpy,r),AreaId::Internet).value,L"jitter 40.0 ms"),"internet jitter is measured");
 // The kept summary and the comparison with the last run.
 const auto before=summarize(drvCard,L"2026-12-01 10:00");const auto text=serialize(before);const auto back=parse(text);
 check(back&&back->when==L"2026-12-01 10:00"&&back->areas[1].first==Grade::Problem&&back->areas[1].second==area(drvCard,AreaId::Drivers).value,"summary round trip");
 check(!parse(L"something else")&&!parse(L"WayLate last run 1\r\nwake=7|x\r\n")&&!parse(L"WayLate last run 1\r\n"),"a damaged summary is ignored");
 check(compare(Grade::Problem,Grade::Good)==Change::Better&&compare(Grade::Good,Grade::Watch)==Change::Worse&&compare(Grade::Good,Grade::Good)==Change::Same&&compare(Grade::NotMeasured,Grade::Good)==Change::None,"better / same / worse");
 const auto after=results(clean(),r,back);check(has(after,L"Driver delays: Good")&&has(after,L"better than the last run (Problem)")&&has(after,L"Last run: 2026-12-01 10:00"),"the report compares with the last run");
 // The full report: results before the coverage details, the plain headline without the single verdict word.
 const auto full=fullReport(drv,r,L"t",L"pc",false,std::nullopt);
 check(has(full,L"Scorecard\r\n")&&has(full,L"Fitness for use\r\n")&&has(full,L"Findings, most important first")&&full.find(L"Scorecard")<full.find(L"Coverage\r\n")&&!has(full,L"Not suitable: ")&&has(full,L"Driver delay reached 3.0 ms"),"full report structure");
 Run ready;check(!has(fullReport(Stats{},ready,L"t",L"pc",false,std::nullopt),L"Scorecard"),"a run not started has no results");
 using namespace graph;
 Stats readings;
 for(std::size_t i=0;i<12;++i){
  const double at=static_cast<double>(i)+0.5;
  readings.add(Kind::Wake,at,i==0?2000.0:i==2?4000.0:i==5?6000.0:500.0);
  if(i<3||i>=6)readings.add(Kind::Dpc,at,100.0+100.0*static_cast<double>(i),L"a.sys");
 }
 readings.addInternetPing(0.5,19000.0);readings.addInternetPing(1.5,19000.0);readings.addInternetPing(6.5,450000.0);
 readings.addWifi(7.5,20.0,-90.0,6.0,false);
 const auto chart=prepare(readings,4);
 check(chart.buckets.size()==4&&chart.buckets[0].ranges[Dpc].low==100.0&&chart.buckets[0].ranges[Dpc].high==300.0&&
       !chart.buckets[1].ranges[Dpc].measured()&&chart.buckets[2].ranges[Dpc].fromPrevious==false&&
       chart.buckets[3].ranges[Dpc].fromPrevious,"min/max grouping keeps empty buckets and breaks context lines at missing seconds");
 check(chart.episodes.size()==2&&chart.episodes[0].first==0&&chart.episodes[0].end==3&&
       chart.episodes[0].count==2&&chart.episodes[0].peak==2&&chart.episodes[1].first==5&&
       chart.episodes[1].count==1,"one quiet second merges, two separate episodes and quiet seconds are excluded from the count");
 check(chart.top[0].series==Internet&&chart.top[1].series==Wake&&chart.top[1].second==5&&
       chart.top[2].series==Wake&&chart.top[2].second==2,"three worst peaks rank across series against their own watch limits");
 check(chart.buckets[0].wake==2&&chart.buckets[0].episode==0&&chart.buckets[1].episode==1&&
       chart.buckets[2].episode==none,"compressed buckets retain the highest wake sample and resolve episode hits");
 Stats missing;
 missing.add(Kind::Wake,0.5,3000.0);missing.add(Kind::Wake,2.5,3000.0);
 const auto tied=prepare(missing,100);
 check(tied.episodes.size()==2&&tied.top[0].second==0&&tied.top[1].second==2&&tied.top[2].second==none,
       "unmeasured time breaks episodes and ties keep their earliest peak");
 const Box plot{10,20,410,220};
 const auto right=placeTooltip(plot,32,36,18,240,80,10);
 const auto left=placeTooltip(plot,375,380,250,240,80,10);
 check(right.left==46&&right.top==20&&right.right<=plot.right&&left.right==365&&left.bottom==220&&left.left>=plot.left,
       "tooltip sits beside the anchor with the most room and clamps to both vertical edges");
 const auto narrow=placeTooltip(Box{0,0,100,80},40,60,40,260,65,6);
 check(narrow.left==66&&(narrow.right-narrow.left)*(narrow.bottom-narrow.top)<=2000&&
       placeTooltip(plot,10,410,40,200,65,10).right==0,"wide anchors shrink the tooltip to one quarter or leave it hidden if no space");
 if(failures)return 1;
 std::cout<<"PASS WayLate analysis: scorecard, fitness per use, ranked findings, delay spread, jitter, last-run comparison, report, graph envelopes, episodes, peaks and tooltip placement\n";
 return 0;
}
