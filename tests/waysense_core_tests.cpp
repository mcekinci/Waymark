#include "../src/waysense_core.hpp"
#include <cstdio>
#include <cstdlib>
using namespace waysense;
static int failures=0;
static void check(bool ok,const char* what){if(!ok){std::printf("FAIL: %s\n",what);++failures;}}
static Reading r(const wchar_t* g,const wchar_t* n,Kind k,double v,Limit l={}){Reading x;x.group=g;x.name=n;x.kind=k;x.value=v;x.limit=l;return x;}
int main(){
 // Levels: above warn is amber, above hot is red; low=true flips it.
 check(level(Limit{80,90},79.9)==0&&level(Limit{80,90},80)==2&&level(Limit{80,90},95)==3,"high limits");
 check(level(BatteryHealth,95)==0&&level(BatteryHealth,75)==2&&level(BatteryHealth,55)==3,"low-is-bad limits");
 check(level(Limit{},1e9)==0,"no limit never flags");
 check(level(Throttle,1)==3&&level(Throttle,0)==0,"a throttle flag is red when set");
 check(cpuLimit(100).warn==85&&cpuLimit(100).hot==95&&cpuLimit(0).hot==95,"CPU limits follow TjMax");

 // Min, max, average and the trend line.
 Board b;
 b.update({r(L"CPU",L"Package",Kind::Temperature,50,cpuLimit(100)),r(L"GPU",L"Core",Kind::Temperature,40,GpuTemperature)});
 b.update({r(L"CPU",L"Package",Kind::Temperature,70,cpuLimit(100)),r(L"GPU",L"Core",Kind::Temperature,45,GpuTemperature),r(L"CPU",L"Power",Kind::Power,30)});
 const auto* p=b.find(L"CPU",L"Package");
 check(p&&p->last==70&&p->low==50&&p->high==70&&p->average()==60&&p->recent.size()==2,"min/max/average");
 // A device's later sensor joins its own group, not the end of the list.
 check(b.rows().size()==3&&b.rows()[1].name==L"Power"&&b.rows()[2].group==L"GPU","rows stay grouped by device");
 check(b.groups().size()==2&&b.groups()[0]==L"CPU","groups in first-seen order");
 // Missing in a tick: kept but stale, and stale rows never flag.
 b.update({r(L"CPU",L"Package",Kind::Temperature,96,cpuLimit(100))});
 check(!b.find(L"GPU",L"Core")->fresh&&b.find(L"GPU",L"Core")->last==45,"a missing sensor keeps its figures");
 check(b.worst()==3&&b.hottest(L"CPU")->last==96&&!b.hottest(L"GPU"),"worst level and hottest fresh");
 // NaN and infinity are ignored.
 b.update({r(L"CPU",L"Package",Kind::Temperature,std::nan(""))});
 check(b.find(L"CPU",L"Package")->high==96&&!b.find(L"CPU",L"Package")->fresh,"NaN ignored");
 // The trend keeps one minute.
 for(int i=0;i<100;++i)b.update({r(L"CPU",L"Package",Kind::Temperature,static_cast<double>(i))});
 check(b.find(L"CPU",L"Package")->recent.size()==TrendLength&&b.find(L"CPU",L"Package")->recent.back()==99,"trend length");
 // Reset starts min/max/average from the current value.
 b.reset();
 p=b.find(L"CPU",L"Package");
 check(p->low==99&&p->high==99&&p->average()==99&&b.find(L"GPU",L"Core")->count==0,"reset");

 // Formatting.
 check(format(Kind::Temperature,64.6)==L"65 °C"&&format(Kind::Power,7.26)==L"7.3 W"&&format(Kind::Power,45.4)==L"45 W","format temperature and power");
 check(format(Kind::Rate,-12.34)==L"-12.3 W"&&format(Kind::Rate,8)==L"+8.0 W"&&format(Kind::Bytes,8e9)==L"8.0 GB"&&format(Kind::Flag,1)==L"Yes","format rate, bytes, flag");

 // CSV: fixed columns, quoted names, blank cells for stale sensors, units in the header.
 Board c;c.update({r(L"GPU, discrete",L"Core",Kind::Temperature,60),r(L"Battery",L"Rate",Kind::Rate,-9.5)});
 Log log;const auto head=log.start(c);
 check(head==L"Time,Device,Sensor,Value,Unit\r\n","CSV header");
 c.update({r(L"Battery",L"Rate",Kind::Rate,-9.25),r(L"New",L"Fan",Kind::Fan,1200)});
 check(log.line(c,L"10:00:01")==L"10:00:01,Battery,Rate,-9.25,W\r\n10:00:01,New,Fan,1200.0,RPM\r\n","CSV includes new readings and skips stale values");

 // Report.
 const auto rep=report(b,{L"Fans: no fan sensors without a motherboard driver"},L"2 Dec 2026 10:00",L"BENCH-1",90);
 check(rep.find(L"Waymark WaySense report")==0&&rep.find(L"Watched for 1.5 minutes")!=std::wstring::npos,"report heading");
 check(rep.find(L"\r\nCPU\r\n")!=std::wstring::npos&&rep.find(L"Package: 99 °C")!=std::wstring::npos,"report rows");
 check(rep.find(L"Core: not read now")!=std::wstring::npos&&rep.find(L"Not shown\r\n  Fans")!=std::wstring::npos,"report stale and missing");
 Board hot;hot.update({r(L"GPU",L"Core",Kind::Temperature,92,GpuTemperature)});hot.update({r(L"GPU",L"Core",Kind::Temperature,60,GpuTemperature)});
 check(report(hot,{},L"",L"",10).find(L"** over the limit")!=std::wstring::npos,"report flags a past peak");

 Board session;
 session.update({r(L"CPU",L"Core 1 load",Kind::Load,74),r(L"CPU",L"Core 1 clock",Kind::Clock,3100),
  r(L"CPU",L"Throttling for heat",Kind::Flag,0,Throttle),r(L"CPU",L"Package",Kind::Temperature,75,cpuLimit(100)),
  r(L"System",L"On mains power",Kind::Flag,1)},0,L"12:40:00");
 session.update({r(L"CPU",L"Throttling for heat",Kind::Flag,1,Throttle),r(L"CPU",L"Package",Kind::Temperature,97,cpuLimit(100)),
  r(L"System",L"On mains power",Kind::Flag,0),r(L"Battery",L"Battery health",Kind::Percent,77,BatteryHealth),
  r(L"Drive 0",L"Read",Kind::Throughput,25000000),r(L"System",L"Memory committed",Kind::Bytes,8e9),
  r(L"GPU",L"Temperature",Kind::Temperature,std::nan(""))},61,L"12:41:01");
 session.update({r(L"CPU",L"Throttling for heat",Kind::Flag,0,Throttle)},62,L"12:41:02");
 check(session.events().size()==5&&session.events()[0].time==L"12:41:01","throttling, temperature, power source and battery health events");
 check(!session.find(L"GPU",L"Temperature")&&session.groups().size()==4,"hide unread graphics source");
 check(session.find(L"CPU",L"Package")->history.front().at==0&&session.find(L"CPU",L"Package")->history.back().at==61,"timeline spans more than the last minute");
 check(flagHistory(*session.find(L"CPU",L"Throttling for heat"))==L"1 time, last at 12:41:01","flag activation history");
 check(format(Kind::Throughput,25000000)==L"25.0 MB/s"&&format(Kind::Duration,3600)==L"1 h 0 min","new metric units");
 Log added;const auto addedCsv=added.line(session,L"12:41:02");
 check(addedCsv.find(L"Throttling for heat,0,")!=std::wstring::npos&&report(session,{},L"",L"",62).find(L"Memory committed")!=std::wstring::npos&&report(session,{},L"",L"",62).find(L"Battery health")!=std::wstring::npos,"new readings reach both exports");
 {
  // Grouped list: one header per device, the per-core load, clock and temperature combined into one row per core,
  // folded under "Cores (n)" until that device is opened; other sensors keep their own rows.
  int core=0,part=0;
  check(corePart(L"Core 12 clock",core,part)&&core==12&&part==1&&corePart(L"Core 3 temperature",core,part)&&part==2&&
        !corePart(L"Core clock",core,part)&&!corePart(L"Core 1 load (busiest)",core,part)&&!corePart(L"Clock (average)",core,part),"core sensor names");
  Board cpu;
  cpu.update({r(L"CPU",L"Load (total)",Kind::Load,20),r(L"CPU",L"Core 1 load",Kind::Load,10),r(L"CPU",L"Core 1 clock",Kind::Clock,1400),
              r(L"CPU",L"Core 2 load",Kind::Load,30),r(L"CPU",L"Core 2 clock",Kind::Clock,2400),r(L"CPU",L"Core 2 temperature",Kind::Temperature,61),
              r(L"Drive 0",L"Temperature",Kind::Temperature,35)},0,L"10:00");
  const auto all=[](const std::wstring&){return true;};
  auto folded=viewRows(cpu,all,false,{});
  check(folded.size()==5&&folded[0].type==RowType::Header&&folded[1].type==RowType::Sensor&&folded[2].type==RowType::Cores&&folded[2].cores==2&&
        folded[3].type==RowType::Header&&folded[4].type==RowType::Sensor,"cores fold by default, one header per device");
  auto open=viewRows(cpu,all,false,{L"CPU"});
  check(open.size()==7&&open[3].type==RowType::Core&&open[3].core==1&&open[4].core==2&&open[4].temperature!=NoSeries&&open[3].temperature==NoSeries,
        "an open device shows one row per core with its load, clock and temperature");
  check(primary(cpu,open[4])==cpu.find(L"CPU",L"Core 2 load")&&primary(cpu,folded[2])==nullptr,"a core row shows its load");
  const auto temps=viewRows(cpu,all,true,{L"CPU"});
  check(temps.size()==4&&temps[1].type==RowType::Sensor&&cpu.rows()[temps[1].index].name==L"Core 2 temperature","the temperatures-only view keeps plain rows");
  check(viewRows(cpu,[](const std::wstring& g){return g==L"Drive 0";},false,{}).size()==2,"a device filter keeps only its sections");
  const auto shut=viewRows(cpu,all,false,{L"CPU"},{L"CPU"});
  check(shut.size()==3&&shut[0].type==RowType::Header&&shut[1].type==RowType::Header&&shut[2].type==RowType::Sensor,"a folded device keeps only its header");

  // Families: one colour per kind of reading, whatever the device.
  const auto fam=[&](const wchar_t* g,const wchar_t* n){const auto* s=cpu.find(g,n);return s?family(*s):Family::Other;};
  check(fam(L"CPU",L"Load (total)")==Family::Load&&fam(L"CPU",L"Core 1 clock")==Family::Clock&&fam(L"CPU",L"Core 2 temperature")==Family::Temperature&&
        fam(L"Drive 0",L"Temperature")==Family::Temperature,"families by kind");
  Board more;
  more.update({r(L"Battery",L"Charge",Kind::Percent,80),r(L"Drive 0",L"Life used",Kind::Percent,3,LifeUsed),r(L"System",L"Memory in use",Kind::Bytes,8e9),
               r(L"GPU · X",L"Power (of its limit)",Kind::Percent,40),r(L"CPU",L"Package power",Kind::Power,20),r(L"Drive 0",L"Read",Kind::Throughput,1e6),
               r(L"Battery",L"Battery health",Kind::Percent,55,BatteryHealth),r(L"CPU",L"Package",Kind::Temperature,90,cpuLimit(100)),
               r(L"CPU",L"Throttling for heat",Kind::Flag,1,Throttle),r(L"CPU",L"Load (total)",Kind::Load,30)});
  const auto mf=[&](const wchar_t* g,const wchar_t* n){return family(*more.find(g,n));};
  check(mf(L"Battery",L"Charge")==Family::Battery&&mf(L"Drive 0",L"Life used")==Family::Storage&&mf(L"System",L"Memory in use")==Family::Memory&&
        mf(L"GPU · X",L"Power (of its limit)")==Family::Power&&mf(L"CPU",L"Package power")==Family::Power&&mf(L"Drive 0",L"Read")==Family::Storage,"families by device and name");

  // Status words go with every colour past a limit.
  const auto word=[&](const wchar_t* g,const wchar_t* n){return std::wstring(statusWord(*more.find(g,n)));};
  check(word(L"Battery",L"Battery health")==L"Low"&&word(L"CPU",L"Package")==L"Warm"&&word(L"CPU",L"Throttling for heat")==L"Active"&&
        word(L"CPU",L"Load (total)").empty(),"status words");

  // Hybrid core labels.
  const std::vector<unsigned char> hybrid{1,1,0,0,0},same{0,0};
  check(coreType(hybrid,1)==L"P"&&coreType(hybrid,3)==L"E"&&coreType(hybrid,6).empty()&&coreType(hybrid,0).empty()&&coreType(same,1).empty()&&coreType({},1).empty(),
        "P and E only on hybrid processors");

  // Timeline series: three at most, no duplicates, the oldest gives way.
  std::vector<SeriesKey> picked;
  check(addSeries(picked,{L"CPU",L"A"})&&!addSeries(picked,{L"CPU",L"A"})&&addSeries(picked,{L"CPU",L"B"})&&addSeries(picked,{L"CPU",L"C"})&&
        addSeries(picked,{L"CPU",L"D"})&&picked.size()==3&&picked.front().second==L"B"&&picked.back().second==L"D","timeline keeps three series");
  check(scaleSlots({Kind::Load,Kind::Temperature,Kind::Load})==std::vector<int>({0,1,0})&&scaleSlots({Kind::Clock,Kind::Load,Kind::Power})==std::vector<int>({0,1,2}),
        "one scale per kind: left, right, then the chip");
 }
 if(failures){std::printf("%d failure(s)\n",failures);return 1;}
 std::printf("waysense core: all passed\n");return 0;
}
