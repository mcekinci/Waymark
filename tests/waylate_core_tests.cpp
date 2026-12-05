#include "../src/waylate_trace.hpp"
#include <iostream>
using namespace waylate;
namespace {
int failures=0;
void check(bool condition,const char* name){if(!condition){std::cerr<<"FAIL "<<name<<"\n";++failures;}}
bool has(const std::wstring& text,const std::wstring& part){return text.find(part)!=std::wstring::npos;}
Run finished(double seconds=15.0){Run r;r.phase=RunPhase::Finished;r.seconds=seconds;r.wakeStarted=r.traceStarted=r.trace.lossKnown=true;return r;}
}
int main(){
 const auto run=finished();
 Stats overlap;
 overlap.add(Kind::Wake,3.4,2800.0);overlap.add(Kind::Wake,3.6,2500.0);
 overlap.add(Kind::Dpc,3.2,3200.0,L"ndis.sys",L"NDIS",L"Intel Wi-Fi");
 overlap.add(Kind::Isr,3.1,1400.0,L"USBXHCI.SYS");
 overlap.add(Kind::Dpc,3.3,400.0,L"NDIS.SYS");overlap.add(Kind::Wake,5.3,0.0);
 check(wakeAssociation(overlap,run).episodes==1,"a larger DPC never hides a wake-up episode");
 const auto& same=overlap.seconds()[3];
 check(same.peak(Kind::Wake).micros==2800.0&&same.peak(Kind::Wake).at==3.4&&same.peak(Kind::Dpc).micros==3200.0&&same.peak(Kind::Dpc).file==L"ndis.sys"&&
       same.peak(Kind::Isr).micros==1400.0&&same.peak(Kind::Isr).file==L"USBXHCI.SYS","three independent peaks retain kind, driver and precise time");
 check(!overlap.seconds()[4].peak(Kind::Wake).measured()&&overlap.seconds()[5].peak(Kind::Wake).measured(),"missing seconds differ from observed zero delay");
 const auto list=overlap.drivers();
 check(list.size()==2&&list.front()->highest==3200.0&&list.front()->count==2&&list.front()->total==3600.0&&list.front()->over==1&&list.front()->device==L"Intel Wi-Fi","driver peaks and totals aggregate case-insensitive paths");
 const auto both=judge(overlap,run);
 check(both.level==3&&has(both.headline,L"ndis.sys")&&has(both.observed,L"highest wake-up 2.8 ms"),"both kinds remain visible when driver spike leads");
 {const auto reused=judge(overlap,run,&list);const std::vector<const Driver*> none;const auto empty=judge(overlap,run,&none);
  check(reused.focus==both.focus&&reused.headline==both.headline&&both.focus==L"ndis.sys"&&empty.focus.empty(),"the window's own driver list gives the same verdict as building it again");}

 Stats wakeOnly,driverOnly,calm;
 for(int second=0;second<15;++second){
  wakeOnly.add(Kind::Wake,second+0.2,300.0);driverOnly.add(Kind::Dpc,second+0.1,40.0,L"ndis.sys");
  calm.add(Kind::Wake,second+0.2,300.0);calm.add(Kind::Dpc,second+0.1,40.0,L"ndis.sys");calm.add(Kind::Isr,second+0.5,17.0,L"USBXHCI.SYS");
 }
 const auto wakeVerdict=judge(wakeOnly,run);
 check(has(wakeVerdict.headline,L"Wake-up timing stayed under")&&wakeVerdict.level==0&&!has(wakeVerdict.reason,L"Drivers stayed"),"a started but empty trace cannot certify driver timing");
 check(judge(driverOnly,run).level==0&&has(report(driverOnly,run,L"t",L"pc"),L"Wake-up samples: unavailable"),"driver-only data cannot certify wake timing");
 check(judge(calm,run).level==1&&runLabel(calm,run)==L"Complete","complete coverage supports a good observation");
 check(judge(Stats{},run).headline==L"Partial capture · no measurements","completed timer with no data reports the outcome");
 Run stopped=run;stopped.phase=RunPhase::Stopped;stopped.seconds=0.08;
 check(judge(Stats{},stopped).headline==L"Stopped early · no measurements"&&has(report(Stats{},stopped,L"t",L"pc"),L"elapsed 0:00.080"),"immediate stop retains its own state and measured span");
 Run collecting=run;collecting.phase=RunPhase::Collecting;
 check(runLabel(calm,collecting)==L"Collecting"&&has(judge(Stats{},collecting).headline,L"Collecting")&&sampleLabel(wakeOnly,collecting,Kind::Isr)==L"waiting","collection state differs from finished coverage");
 Run lost=run;lost.queueDrops[index(Kind::Dpc)]=21;lost.trace.eventsLost=2;lost.trace.buffersLost=4;
 const auto lossReport=report(calm,lost,L"t",L"pc");
 check(runLabel(calm,lost)==L"Partial capture"&&has(lossReport,L"0 / 21 / 0")&&has(lossReport,L"2 events, 4 buffers"),"report retains queue and ETW loss independently");
 Run unnamed=run;unnamed.driverNames=false;
 check(has(report(calm,unnamed,L"t",L"pc"),L"Driver names: unavailable in 32-bit WayLate")&&!has(report(calm,run,L"t",L"pc"),L"Driver names:"),"32-bit WayLate on 64-bit Windows says it cannot name drivers");
 Run unknown=run;unknown.trace.lossKnown=false;
 check(runLabel(calm,unknown)==L"Partial capture"&&has(report(calm,unknown,L"t",L"pc"),L"ETW loss: unknown"),"unknown ETW loss is not presented as zero");
 Feed feed;
 for(int i=0;i<500000;++i)feed.push({Kind::Wake,0,0.0,0});
 feed.push({Kind::Wake,0,0.0,0});feed.push({Kind::Dpc,0,0.0,0});feed.push({Kind::Dpc,0,0.0,0});feed.push({Kind::Isr,0,0.0,0});
 check(feed.take().size()==500000&&feed.drops()[index(Kind::Wake)]==1&&feed.drops()[index(Kind::Dpc)]==2&&feed.drops()[index(Kind::Isr)]==1,"bounded feed counts overflow by measurement kind across drains");
 feed.clear();check(feed.drops()==std::array<std::uint64_t,3>{},"new run clears drop counters");

 Stats once,repeated,steady,gaps,periodic,burst;
 for(int sec=0;sec<50;++sec){
  const bool spike=sec%10==3;
  once.add(Kind::Wake,sec+0.2,sec==3?2800.0:300.0);once.add(Kind::Dpc,sec+0.1,sec==3?700.0:40.0,L"ndis.sys");
  repeated.add(Kind::Wake,sec+0.2,spike?2800.0:300.0);repeated.add(Kind::Dpc,sec+0.1,spike?700.0:40.0,L"ndis.sys");
  steady.add(Kind::Wake,sec+0.2,spike?2800.0:300.0);steady.add(Kind::Dpc,sec+0.1,700.0,L"ndis.sys");
  gaps.add(Kind::Wake,sec+0.2,spike?2800.0:300.0);if(sec!=43)gaps.add(Kind::Dpc,sec+0.1,spike?700.0:40.0,L"ndis.sys");
  periodic.add(Kind::Wake,sec+0.2,spike?2800.0:300.0);
  burst.add(Kind::Wake,sec+0.2,sec>=3&&sec<=5?2800.0:300.0);burst.add(Kind::Dpc,sec+0.1,sec>=3&&sec<=5?700.0:40.0,L"ndis.sys");
 }
 const auto v=judge(once,run);
 check(!has(v.headline,L"likely cause")&&has(v.related,L"1 of 1")&&has(v.related,L"Cause unresolved"),"one coincidence shows its count without naming a likely cause");
 const auto recurring=wakeAssociation(repeated,run);
 check(recurring.recurring&&recurring.episodes==5&&recurring.overlap==5&&recurring.baseline==45&&has(judge(repeated,run).related,L"Recurring association"),"repeat overlap is compared against measured seconds without a spike");
 check(!wakeAssociation(steady,run).recurring&&wakeAssociation(steady,run).file.empty(),"busy drivers without elevated activity at spikes are not associated");
 check(!wakeAssociation(gaps,run).recurring&&wakeAssociation(gaps,run).observed==4&&!wakeAssociation(repeated,lost).recurring,"missing trace intervals and reported loss block recurrence claims");
 Stats noObservedBreak;
 for(int sec:{0,1,2,6,7,8}){noObservedBreak.add(Kind::Wake,sec+0.2,300.0);noObservedBreak.add(Kind::Dpc,sec+0.1,40.0,L"ndis.sys");}
 for(int sec:{3,5}){noObservedBreak.add(Kind::Wake,sec+0.2,2800.0);noObservedBreak.add(Kind::Dpc,sec+0.1,700.0,L"ndis.sys");}
 check(!wakeAssociation(noObservedBreak,run).recurring,"an unobserved gap alone cannot prove recurrence across separate episodes");
 check(wakeAssociation(burst,run).episodes==1&&!wakeAssociation(burst,run).recurring,"consecutive seconds form one episode");
 check(has(judge(periodic,run).related,L"every 10 s")&&has(judge(periodic,run).related,L"unresolved"),"periodicity is a measured pattern with unresolved cause");

 overlap.markSymptom(3.456);overlap.markSymptom(11.021);
 const auto exported=report(overlap,run,L"t",L"pc",true);
 check(has(exported,L"replay data")&&has(exported,L"0:03.456")&&has(exported,L"0:03.400 · wake-up 2.8 ms")&&has(exported,L"0:03.200 · DPC 3.2 ms · ndis.sys")&&has(exported,L"0:11.021")&&has(exported,L"No nearby timing samples captured"),"symptom marks and nearby evidence use the same elapsed clock in reports");
 Stats invalid;
 check(!invalid.add(Kind::Dpc,1.0,-5.0,L"x.sys")&&!invalid.add(Kind::Isr,-1.0,10.0,L"x.sys")&&!invalid.add(Kind::Dpc,1.0,1e7,L"x.sys")&&invalid.drivers().empty(),"invalid measurements do not count toward coverage");
 // The verdict word leads the headline; a driver over 1 ms gets its family's fixes in the report.
 check(verdictLine(both).find(L"Not suitable: ")==0&&verdictLine(judge(calm,run)).find(L"Suitable: ")==0&&verdictLine(wakeVerdict)==wakeVerdict.headline,"verdict word only for a judged level");
 check(has(exported,L"Not suitable: ")&&has(exported,L"Fixes to try for ndis.sys")&&has(exported,L"Turn the Wi-Fi adapter off")&&!has(report(calm,run,L"t",L"pc"),L"Fixes to try"),"fixes appear for a driver over the limit only");
 check(family(L"Netwtw10.sys").name==std::wstring(L"network driver")&&family(L"Wdf01000.sys").hidden&&family(L"storport.sys").name==std::wstring(L"storage driver"),"known drivers retain their family information");
 // Gateway ping: two or more lost replies in a row are a drop; a gateway that never answers is not judged.
 Run pinged=run;pinged.pingStarted=true;pinged.gateway=L"192.168.1.1 (Wi-Fi)";
 Stats net,busy,silent,slow;
 for(int i=0;i<60;++i){
  const double at=i*0.25;const bool missing=i==20||i==21||i==22||i==40;
  for(auto* s:{&net,&busy,&silent,&slow}){s->add(Kind::Wake,at,300.0);s->add(Kind::Dpc,at,40.0,L"ndis.sys");s->add(Kind::Isr,at,17.0,L"USBXHCI.SYS");}
  net.addPing(at,missing?-1.0:4000.0+(i%2)*1000.0);busy.addPing(at,missing?-1.0:4000.0);silent.addPing(at,-1.0);slow.addPing(at,i==30?120000.0:4000.0);
 }
 busy.add(Kind::Dpc,10.1,1500.0,L"Netwtw10.sys");
 check(net.pingSent()==60&&net.pingLost()==4&&net.pingDrops()==1&&net.longestLoss()==3&&net.highestPing()==5000.0&&net.jitter()>900.0&&networkLevel(net)==3,"lost replies in a row count as one drop");
 const auto drop=judge(net,pinged);
 check(drop.level==3&&drop.headline==L"Network drops: 4 of 60 gateway replies lost"&&has(drop.observed,L"highest gateway ping 5.0 ms, 4 lost"),"a network drop leads the verdict when drivers stay calm");
 check(has(drop.related,L"stayed normal around the 2 seconds")&&has(drop.next,L"wired Ethernet"),"calm drivers around a drop point outside the PC");
 check(has(judge(busy,pinged).related,L"1 of 2 seconds with lost or slow gateway replies came within a second"),"a busy network driver next to a lost reply is reported");
 check(networkLevel(silent)==0&&judge(silent,pinged).level==1&&has(report(silent,pinged,L"t",L"pc"),L"may ignore ping"),"a gateway that ignores ping is not judged");
 check(networkLevel(slow)==2&&judge(slow,pinged).headline==L"Gateway ping reached 120.0 ms","one slow reply is borderline");
 net.markSymptom(5.3);
 const auto netReport=report(net,pinged,L"t",L"pc");
 check(has(netReport,L"Gateway ping: 192.168.1.1 (Wi-Fi) · 60 sent, 4 lost, 1 drop (longest 3 replies in a row)")&&has(netReport,L"0:05 · 3 gateway replies lost")&&has(report(calm,run,L"t",L"pc"),L"Gateway ping: no IPv4 default gateway"),"report states the gateway result and lost replies near a mark");
 Stats invalidPing;
 check(!invalidPing.addPing(-1.0,4000.0)&&!invalidPing.addPing(1.0,2e7)&&!invalidPing.pingSent(),"invalid pings do not count");
 // Internet ping: losses while the gateway answers are past the router; losses with the gateway are the local link.
 Run webRun=pinged;webRun.internetStarted=true;webRun.internet=L"1.1.1.1 (Cloudflare)";
 Stats beyond,local,blocked,spiky;
 for(int i=0;i<60;++i){
  const double at=i*0.25;const bool gone=at>=5.0&&at<6.0;
  for(auto* s:{&beyond,&local,&blocked,&spiky}){s->add(Kind::Wake,at,300.0);s->add(Kind::Dpc,at,40.0,L"ndis.sys");s->add(Kind::Isr,at,17.0,L"USBXHCI.SYS");}
  beyond.addPing(at,4000.0);local.addPing(at,gone?-1.0:4000.0);blocked.addPing(at,4000.0);spiky.addPing(at,4000.0);
  if(i%2)continue;
  const double web=at==5.0||at==5.5?-1.0:20000.0+(i%4)*500.0;
  beyond.addInternetPing(at,web);local.addInternetPing(at,web);blocked.addInternetPing(at,-1.0);spiky.addInternetPing(at,at==10.0?130000.0:20000.0);
 }
 check(beyond.internetSent()==30&&beyond.internetLost()==2&&beyond.internetDrops()==1&&beyond.internetLongest()==2&&beyond.medianInternet()>=20000.0&&beyond.medianInternet()<=21500.0&&internetLevel(beyond)==3,"two lost internet replies in a row are a drop");
 const auto past=judge(beyond,webRun);
 check(past.level==3&&past.headline==L"Internet drops: 2 of 30 internet replies lost"&&has(past.observed,L"highest internet ping")&&has(past.related,L"past the router")&&has(past.next,L"internet provider"),"internet losses with the router answering point past the router");
 // A gateway that ignores ping (found in Windows Sandbox) must not make internet losses look local.
 Stats mute;
 for(int i=0;i<60;++i){const double at=i*0.25;mute.add(Kind::Wake,at,300.0);mute.addPing(at,-1.0);if(i%2==0)mute.addInternetPing(at,at==5.0||at==5.5?-1.0:20000.0);}
 const auto muted=judge(mute,webRun);
 check(internetMatch(mute).local==0&&internetMatch(mute).unknown==1&&has(muted.related,L"The gateway does not answer ping")&&!has(muted.related,L"local link (Wi-Fi"),"internet losses with a gateway that ignores ping stay unresolved");
 const auto home=judge(local,webRun);
 check(home.headline==L"Network drops: 4 of 60 gateway replies lost"&&has(home.related,L"local link")&&!has(home.next,L"internet provider"),"losses on webRun point to the local link, led by the gateway");
 check(internetLevel(blocked)==0&&judge(blocked,webRun).level==1&&has(report(blocked,webRun,L"t",L"pc"),L"may block ping"),"an internet address that never answers is not judged");
 check(spiky.internetSpikes()==1&&internetLevel(spiky)==2&&judge(spiky,webRun).headline==L"Internet ping spiked to 130.0 ms","a reply far above the run's median is a spike");
 beyond.markSymptom(5.3);
 const auto webReport=report(beyond,webRun,L"t",L"pc");
 check(has(webReport,L"Internet ping: 1.1.1.1 (Cloudflare) · 30 sent, 2 lost, 1 drop (longest 2 replies in a row)")&&has(webReport,L"0:05 · 2 internet replies lost")&&has(report(calm,run,L"t",L"pc"),L"Internet ping: not measured"),"report states the internet result and lost replies near a mark");
 check(!invalidPing.addInternetPing(-1.0,20000.0)&&!invalidPing.addInternetPing(1.0,2e7)&&!invalidPing.internetSent(),"invalid internet pings do not count");
 // CPU speed: held back for a sixth of the run is not suitable; problems that line up with the slow seconds are linked.
 Run timed=run;timed.cpuStarted=true;
 Stats held,linked,steadyCpu;
 for(int i=0;i<240;++i){
  const double at=i*0.25;const bool limited=at>=10.0&&at<20.0;
  for(auto* s:{&held,&linked,&steadyCpu}){s->add(Kind::Wake,at,300.0);s->add(Kind::Dpc,at,40.0,L"ndis.sys");s->add(Kind::Isr,at,17.0,L"USBXHCI.SYS");}
  held.addCpu(at,limited?50.0:100.0,limited?45.0:100.0);linked.addCpu(at,limited?50.0:100.0,limited?45.0:100.0);steadyCpu.addCpu(at,100.0,100.0);
 }
 for(double at:{12.0,15.0,40.0})linked.add(Kind::Wake,at,3000.0);
 check(cpuLevel(held)==3&&held.heldShare()>0.16&&held.heldShare()<0.17&&held.lowestLimit()==45.0&&cpuLevel(steadyCpu)==1,"a CPU held at half speed for a sixth of the run is not suitable");
 const auto slowCpu=judge(held,timed);
 check(slowCpu.level==3&&slowCpu.headline==L"CPU held back: allowed as low as 45% of its speed"&&has(slowCpu.next,L"Best performance")&&has(slowCpu.related,L"Windows held the CPU back during the run.")&&!has(slowCpu.related,L"not at the moments"),"a held-back CPU leads the verdict and suggests power and cooling checks");
 check(has(judge(linked,timed).related,L"The CPU slowed down at the same moments: 2 of 3 problem seconds")&&has(judge(linked,timed).related,L"power or heat limit"),"wake-up spikes during the slow seconds are linked to the CPU limit");
 // A speed dip with a full allowance is not called a limit; a gateway that never answers adds no problem seconds.
 {Stats dip,gatewayMute;for(int i=0;i<240;++i){const double at=i*0.25;const bool dipping=at>=10.0&&at<20.0;for(auto* s:{&dip,&gatewayMute}){s->add(Kind::Wake,at,300.0);s->addCpu(at,dipping?50.0:100.0,100.0);}gatewayMute.addPing(at,-1.0);}
  for(double at:{12.0,15.0,40.0})dip.add(Kind::Wake,at,3000.0);
  check(cpuMatch(dip).limited==0&&has(judge(dip,timed).related,L"running well under its usual speed (Windows reported no limit)")&&!has(judge(dip,timed).related,L"power or heat limit"),"a speed dip without a limit reading is not called a power or heat limit");
  check(cpuMatch(gatewayMute).problems==0,"lost replies from a gateway that never answered are not problem seconds");}
 check(has(report(held,timed,L"t",L"pc"),L"CPU speed: average 92% of normal speed, lowest 50%, held back (allowed under 100%) 17% of the time, lowest allowed 45%")&&has(report(calm,run,L"t",L"pc"),L"CPU speed: not measured")&&judge(steadyCpu,timed).level==1,"report states the CPU speed");
 linked.markSymptom(12.2);
 check(has(report(linked,timed,L"t",L"pc"),L"0:12 · CPU slowed (allowed 45%)"),"symptom marks show a slowed CPU nearby");
 Stats invalidCpu;
 check(!invalidCpu.addCpu(-1.0,90.0,100.0)&&!invalidCpu.addCpu(1.0,-1.0,-1.0)&&!invalidCpu.cpuSpeedSamples()&&!invalidCpu.cpuLimitSamples(),"invalid CPU readings do not count");
 // Wi-Fi: a poor signal for a sixth of the run is not suitable; gateway losses during the weak seconds are linked to it.
 Run aired=run;aired.wifiStarted=true;aired.wifi=L"Intel AX201 · channel 44 · Wi-Fi 6";
 Stats poorAir,linkedAir,steadyAir,roamy,dipped,apartAir;
 for(int i=0;i<240;++i){
  const double at=i*0.25;const bool faded=at>=10.0&&at<20.0;const double quality=faded?20.0:80.0;
  for(auto* s:{&poorAir,&linkedAir,&steadyAir,&roamy,&dipped,&apartAir}){s->add(Kind::Wake,at,300.0);s->add(Kind::Dpc,at,40.0,L"ndis.sys");s->add(Kind::Isr,at,17.0,L"USBXHCI.SYS");}
  poorAir.addWifi(at,quality,quality/2.0-100.0,faded?54.0:866.0,false);linkedAir.addWifi(at,quality,quality/2.0-100.0,866.0,false);steadyAir.addWifi(at,80.0,-60.0,866.0,false);
  roamy.addWifi(at,80.0,-60.0,866.0,i==40||i==120||i==200);dipped.addWifi(at,at>=30.0&&at<31.0?55.0:80.0,-60.0,866.0,false);
  linkedAir.addPing(at,at==12.0||at==15.0||at==40.0?-1.0:4000.0);
  apartAir.addWifi(at,quality,quality/2.0-100.0,866.0,false);apartAir.addPing(at,at==40.0||at==50.0?-1.0:4000.0);
 }
 check(wifiLevel(poorAir)==3&&poorAir.lowestWifi()==20.0&&poorAir.averageWifi()==70.0&&wifiLevel(steadyAir)==1&&wifiLevel(roamy)==2&&roamy.roams()==3&&wifiLevel(dipped)==1,"Wi-Fi levels: poor for a sixth of the run, steady, three access point changes, one short dip");
 check(Stats::weakWifi(dipped.seconds()[30],dipped.medianWifi())&&!Stats::weakWifi(dipped.seconds()[29],dipped.medianWifi()),"a dip of 20 points under the run's median counts as weak even above 40%");
 const auto weakAir=judge(poorAir,aired);
 check(weakAir.level==3&&weakAir.headline==L"Weak Wi-Fi: signal as low as 20%"&&has(weakAir.observed,L"Wi-Fi signal as low as 20%")&&has(weakAir.next,L"5 GHz")&&has(weakAir.related,L"The Wi-Fi signal was weak during the run.")&&!has(weakAir.related,L"not at the moments"),"a weak signal leads the verdict and suggests moving closer or 5 GHz");
 check(has(judge(apartAir,aired).related,L"weak during the run, but not at the moments of network problems"),"gateway losses away from the weak seconds are not blamed on the Wi-Fi");
 const auto airLink=judge(linkedAir,aired);
 check(has(airLink.related,L"The Wi-Fi signal was weak or changed access point at the same moments: 2 of 3 seconds with network problems")&&has(airLink.next,L"5 GHz"),"gateway losses during the weak seconds are linked to the Wi-Fi");
 check(judge(roamy,aired).headline==L"Wi-Fi changed access point 3 times"&&has(judge(roamy,aired).related,L"The PC changed Wi-Fi access point 3 times during the run")&&!has(judge(roamy,aired).related,L"weak")&&judge(steadyAir,aired).level==1,"roaming alone is borderline; a steady signal is fine");
 check(has(report(poorAir,aired,L"t",L"pc"),L"Wi-Fi: Intel AX201 · channel 44 · Wi-Fi 6 · signal average 70%, lowest 20% (-90 dBm), weak (under 40%) 17% of the time, 0 access point changes, lowest link speed 54 Mbps")&&has(report(calm,run,L"t",L"pc"),L"Wi-Fi: not connected to Wi-Fi"),"report states the Wi-Fi result without the network name");
 linkedAir.markSymptom(12.2);roamy.markSymptom(10.1);
 check(has(report(linkedAir,aired,L"t",L"pc"),L"0:12 · Wi-Fi weak (20%)")&&has(report(roamy,aired,L"t",L"pc"),L"0:10 · Wi-Fi changed access point"),"symptom marks show weak Wi-Fi and roaming nearby");
 Stats droppedAir;
 for(int i=0;i<240;++i){const double at=i*0.25;const bool down=(at>=20.0&&at<22.0)||(at>=40.0&&at<41.0);droppedAir.add(Kind::Wake,at,300.0);droppedAir.addWifi(at,down?0.0:80.0,down?0.0:-60.0,866.0,false);}
 const auto dropVerdict=judge(droppedAir,aired);
 check(droppedAir.drops()==2&&wifiLevel(droppedAir)==2&&dropVerdict.headline==L"Wi-Fi connection dropped 2 times"&&has(dropVerdict.observed,L"connection dropped 2 times")&&has(report(droppedAir,aired,L"t",L"pc"),L"lowest 0%, connection dropped 2 times, weakest while connected -60 dBm"),"short Wi-Fi dropouts are counted and named even under 10% of the run");
 droppedAir.markSymptom(20.5);
 check(has(dropVerdict.related,L"The Wi-Fi connection dropped during the run.")&&!has(dropVerdict.related,L"signal was weak")&&!has(dropVerdict.observed,L"as low as")&&has(report(droppedAir,aired,L"t",L"pc"),L"0:20 · Wi-Fi connection dropped"),"a dropout is not described as a weak signal");
 Stats outage;
 for(int i=0;i<240;++i){const double at=i*0.25;const bool down=at>=10.0&&at<40.0;outage.add(Kind::Wake,at,300.0);outage.addWifi(at,down?0.0:80.0,down?0.0:-60.0,866.0,false);}
 check(wifiLevel(outage)==3&&judge(outage,aired).headline==L"Wi-Fi connection dropped once","a long outage is named as a dropout, not as weak Wi-Fi");
 Stats airOnly,airOnlyDrop;
 for(int i=0;i<240;++i){const double at=i*0.25;airOnly.addWifi(at,80.0,-60.0,866.0,false);airOnly.addCpu(at,100.0,100.0);airOnlyDrop.addWifi(at,at>=20.0&&at<21.0?0.0:80.0,at>=20.0&&at<21.0?0.0:-60.0,866.0,false);}
 check(judge(airOnly,aired).headline==L"CPU speed and Wi-Fi stayed under the run limits"&&judge(airOnlyDrop,aired).headline==L"Wi-Fi connection dropped once"&&judge(airOnlyDrop,aired).level==2,"a run with only CPU and Wi-Fi readings still gets a verdict");
 Stats invalidAir;
 check(!invalidAir.addWifi(-1.0,50.0,-60.0,100.0,false)&&!invalidAir.addWifi(1.0,-1.0,-60.0,100.0,false)&&!invalidAir.addWifi(1.0,101.0,-60.0,100.0,false)&&!invalidAir.addWifi(1.0,50.0,5.0,100.0,false)&&!invalidAir.wifiSamples(),"invalid Wi-Fi readings do not count");
 if(!failures)std::cout<<"PASS WayLate measurement integrity, recurrence, queue and trace coverage, gateway and internet ping, CPU speed, Wi-Fi signal, and symptom export\n";
 return failures?1:0;
}
