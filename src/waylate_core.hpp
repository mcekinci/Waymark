#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cwctype>
#include <map>
#include <optional>
#include <string>
#include <vector>
// WayLate's engine without Windows calls: measurements in microseconds go in, per-driver statistics, a per-second
// graph with the driver behind each second's highest delay, a plain verdict, advice for the worst driver and a
// plain-text report come out. Tests drive it directly.
namespace waylate {
enum class Kind {Dpc,Isr,Wake};
// buckets: how many of the driver's DPC/ISR times fell under 0.25, 0.5, 1, 2 and 4 ms, and at 4 ms or more (Bucket limits).
struct Driver {std::wstring file,description,device;std::uint64_t count=0,over=0;double highest=0.0,total=0.0;Kind worst=Kind::Dpc;std::array<std::uint64_t,6> buckets{};};
inline constexpr double Buckets[]={250.0,500.0,1000.0,2000.0,4000.0};
inline std::size_t bucketOf(double micros){std::size_t n=0;while(n<5&&micros>=Buckets[n])++n;return n;}
inline std::wstring lower(std::wstring text){for(auto& c:text)c=static_cast<wchar_t>(std::towlower(c));return text;}
// Driver families, by file name, with what a technician should try for each. `hidden` marks Windows' own driver framework
// and kernel: many drivers run their work through them, so Windows does not name the driver behind the delay.
struct Family {const wchar_t* name;std::vector<std::wstring> advice;bool hidden=false;};
inline const Family& family(const std::wstring& file){
 static const Family network{L"network driver",{L"Update the network adapter driver from the PC or adapter maker, or roll back a recent update.",L"Turn the Wi-Fi adapter off (or unplug the network cable) and measure again to confirm it is the cause.",L"Turn off power saving for the adapter in Device Manager."}};
 static const Family graphics{L"graphics driver",{L"Update the graphics driver from the PC maker or the GPU maker, or roll back a recent update.",L"Close games and video apps and measure again.",L"On laptops with two GPUs, test with the other GPU."}};
 static const Family storage{L"storage driver",{L"Update the storage controller driver and the drive firmware.",L"Check the drive in Drive Health: a failing drive causes long storage delays."}};
 static const Family power{L"power or ACPI driver",{L"Switch the power plan to High performance and measure again.",L"Update the BIOS/UEFI from the PC maker.",L"In the BIOS, try turning off deep C-states and other CPU power saving to test."}};
 static const Family usb{L"USB driver",{L"Unplug USB devices one at a time and measure again to find the one that causes delays.",L"Update the chipset/USB drivers from the PC maker."}};
 static const Family audio{L"audio driver",{L"Update or roll back the audio driver.",L"Disable audio enhancements for the playback device."}};
 static const Family framework{L"Windows driver framework or kernel: the driver behind it is not named",{L"Many drivers run through this part of Windows, so the one causing the delay is not named here.",L"Turn devices off one at a time in Device Manager (Wi-Fi, Bluetooth, webcam, card reader, touchpad) and measure again: the delays stop when the right device is off.",L"Update the chipset, Wi-Fi and Bluetooth drivers from the PC maker."},true};
 static const Family other{L"driver",{L"Update or roll back this driver, then measure again.",L"Find the device in Device Manager and disable it briefly to test whether the delays stop."}};
 const auto f=lower(file);const auto has=[&](const wchar_t* part){return f.find(part)!=std::wstring::npos;};
 if(has(L"wdf01000")||has(L"ntoskrnl")||has(L"ntkrnl")||f==L"hal.dll")return framework;
 if(has(L"ndis")||has(L"tcpip")||has(L"netwtw")||has(L"netwbw")||has(L"rtwlan")||has(L"rtwlane")||has(L"athw")||has(L"bcmwl")||has(L"e1d")||has(L"rt640")||has(L"wdiwifi")||has(L"vwifi")||has(L"qcwlan"))return network;
 if(has(L"nvlddmkm")||has(L"amdkmdag")||has(L"atikmpag")||has(L"igdkmd")||has(L"dxgkrnl")||has(L"dxgmms"))return graphics;
 if(has(L"storport")||has(L"stornvme")||has(L"storahci")||has(L"iastor")||has(L"nvme")||has(L"disk.sys")||has(L"ataport"))return storage;
 if(has(L"acpi")||has(L"intelppm")||has(L"amdppm")||has(L"processr"))return power;
 if(has(L"usb")||has(L"xhci"))return usb;
 if(has(L"hdaud")||has(L"portcls")||has(L"audio")||has(L"rtkvhd")||has(L"ks.sys"))return audio;
 return other;
}
inline std::wstring kindName(Kind k){return k==Kind::Isr?L"interrupt (ISR)":k==Kind::Dpc?L"DPC":L"wake-up";}
inline std::wstring millis(double micros){wchar_t t[32];if(micros>=1000.0)swprintf_s(t,L"%.1f ms",micros/1000.0);else swprintf_s(t,L"%.0f µs",micros);return t;}
// Driver DPC/ISR limits as audio work needs them; timer wake-ups run about half a millisecond late even on a healthy PC, so they get their own limits.
inline constexpr double Good=1000.0,Bad=2000.0,WakeGood=2000.0,WakeBad=4000.0;
inline constexpr Kind Types[]={Kind::Wake,Kind::Dpc,Kind::Isr};
inline std::size_t index(Kind kind){return static_cast<std::size_t>(kind);}
inline double limit(Kind kind){return kind==Kind::Wake?WakeGood:Good;}
inline std::wstring elapsedText(double seconds,bool precise=false){
 const auto ms=static_cast<unsigned long long>(std::max(0.0,seconds)*1000.0+0.5);wchar_t text[40]{};
 if(precise)swprintf_s(text,L"%llu:%02llu.%03llu",ms/60000,ms/1000%60,ms%1000);
 else swprintf_s(text,L"%llu:%02llu",ms/60000,ms/1000%60);
 return text;
}
struct Peak {
 double micros=-1.0,at=0.0;
 std::wstring file;
 bool measured()const{return micros>=0.0;}
};
// Gateway ping, in microseconds: a router on the same network answers within a few ms; Wi-Fi power saving and drops show
// as slow or missing replies. Two or more missing replies in a row (half a second or more) count as a network drop.
inline constexpr double PingGood=50000.0,PingBad=200000.0;
// Internet ping (an address past the router): its normal time depends on distance, so a reply counts as a spike when it is
// InternetSpike or more above the run's own median, not against a fixed limit. Losses count like the gateway's.
inline constexpr double InternetSpike=100000.0;
// CPU speed from Windows' counters, in % of the CPU's normal speed (over 100 is turbo) and the % Windows allows it (under 100
// means held back by a power or heat limit). A run is limited when the allowance stays under CpuLimited for at least a tenth of it.
inline constexpr double CpuLimited=90.0,CpuHeld=70.0,CpuSlowed=0.7;
// Wi-Fi signal quality from Windows (0-100 %, roughly -100 to -50 dBm). A second is weak when the quality is under WifiWeak or
// WifiDip points or more under the run's own median, or when the PC changed access point (roaming briefly stops traffic).
inline constexpr double WifiWeak=40.0,WifiPoor=25.0,WifiDip=20.0;
struct Second {
 std::array<Peak,3> peaks;
 Peak ping,internet;
 std::uint32_t pingLost=0,internetLost=0;
 double cpuSpeed=-1.0,cpuLimit=-1.0; // the lowest reading in this second; -1 not measured
 double wifi=-1.0;bool roamed=false,wifiDown=false; // the lowest Wi-Fi quality in this second (-1 not measured), an access point change, a dropped link
 std::map<std::wstring,double> driverMicros;
 const Peak& peak(Kind kind)const{return peaks[index(kind)];}
 bool hasDriverTiming()const{return peak(Kind::Dpc).measured()||peak(Kind::Isr).measured();}
};
class Stats {
 std::map<std::wstring,Driver> drivers_;
 std::vector<Second> seconds_;
 std::array<double,3> highest_{};
 std::array<std::uint64_t,3> counts_{};
 double wakeTotal_=0.0;
 std::vector<double> symptoms_;
 std::uint64_t pingSent_=0,pingLost_=0,pingDrops_=0,lostRun_=0,longestLoss_=0;
 double pingHighest_=0.0,pingTotal_=0.0,jitterTotal_=0.0,lastPing_=-1.0;
 std::uint64_t jitterCount_=0;
 std::uint64_t netSent_=0,netLost_=0,netDrops_=0,netRun_=0,netLongest_=0,cpuLimitSamples_=0;
 double netHighest_=0.0,netTotal_=0.0,netJitter_=0.0,lastNet_=-1.0;std::uint64_t netJitterCount_=0;
 std::vector<double> netReplies_;
 std::vector<double> speeds_;
 std::uint64_t cpuLimited_=0,cpuHeld_=0,cpuBelow_=0;double lowestSpeed_=-1.0,lowestLimit_=-1.0;
 std::vector<double> wifi_;std::uint64_t wifiWeak_=0,wifiPoor_=0,roams_=0,drops_=0;bool down_=false;double lowestDbm_=0.0,lowestRate_=-1.0;
 Second& secondAt(std::size_t second){if(seconds_.size()<=second)seconds_.resize(second+1);return seconds_[second];}
public:
 bool add(Kind kind,double at,double micros,const std::wstring& file={},const std::wstring& description={},const std::wstring& device={}){
  if(!std::isfinite(at)||at<0.0||at>=36000.0||!(micros>=0.0)||micros>1e6)return false;
  auto& top=highest_[index(kind)];top=std::max(top,micros);++counts_[index(kind)];
  auto& bucket=secondAt(static_cast<std::size_t>(at));auto& peak=bucket.peaks[index(kind)];
  if(micros>peak.micros)peak={micros,at,file};
  if(kind==Kind::Wake){wakeTotal_+=micros;return true;}
  if(file.empty())return true;
  const auto key=lower(file);auto& d=drivers_[key];
  if(d.file.empty())d.file=file;if(d.description.empty())d.description=description;if(d.device.empty())d.device=device;
  ++d.count;d.total+=micros;if(micros>=Good)++d.over;++d.buckets[bucketOf(micros)];
  if(micros>d.highest){d.highest=micros;d.worst=kind;}
  bucket.driverMicros[key]+=micros;return true;
 }
 // One gateway ping sent at `at` seconds: its round trip in microseconds, or a negative value when no reply came.
 bool addPing(double at,double micros){
  if(!std::isfinite(at)||at<0.0||at>=36000.0||micros>1e7)return false;
  auto& bucket=secondAt(static_cast<std::size_t>(at));++pingSent_;
  if(!(micros>=0.0)){++pingLost_;++bucket.pingLost;if(++lostRun_==2)++pingDrops_;longestLoss_=std::max(longestLoss_,lostRun_);return true;}
  lostRun_=0;pingHighest_=std::max(pingHighest_,micros);pingTotal_+=micros;
  if(lastPing_>=0.0){jitterTotal_+=std::fabs(micros-lastPing_);++jitterCount_;}lastPing_=micros;
  if(micros>bucket.ping.micros)bucket.ping={micros,at,{}};
  return true;
 }
 // One internet ping, as addPing.
 bool addInternetPing(double at,double micros){
  if(!std::isfinite(at)||at<0.0||at>=36000.0||micros>1e7)return false;
  auto& bucket=secondAt(static_cast<std::size_t>(at));++netSent_;
  if(!(micros>=0.0)){++netLost_;++bucket.internetLost;if(++netRun_==2)++netDrops_;netLongest_=std::max(netLongest_,netRun_);return true;}
  netRun_=0;netHighest_=std::max(netHighest_,micros);netTotal_+=micros;netReplies_.push_back(micros);
  if(lastNet_>=0.0){netJitter_+=std::fabs(micros-lastNet_);++netJitterCount_;}lastNet_=micros;
  if(micros>bucket.internet.micros)bucket.internet={micros,at,{}};
  return true;
 }
 std::uint64_t internetSent()const{return netSent_;}
 std::uint64_t internetLost()const{return netLost_;}
 std::uint64_t internetReplies()const{return netSent_-netLost_;}
 std::uint64_t internetDrops()const{return netDrops_;}
 std::uint64_t internetLongest()const{return netLongest_;}
 double highestInternet()const{return netHighest_;}
 // Average change between one internet reply and the next: what makes a call stutter even without lost replies.
 double internetJitter()const{return netJitterCount_?netJitter_/static_cast<double>(netJitterCount_):0.0;}
 double averageInternet()const{return internetReplies()?netTotal_/static_cast<double>(internetReplies()):0.0;}
 double medianInternet()const{if(netReplies_.empty())return 0.0;auto v=netReplies_;const auto mid=v.begin()+static_cast<std::ptrdiff_t>(v.size()/2);std::nth_element(v.begin(),mid,v.end());return *mid;}
 // Seconds whose slowest internet reply was InternetSpike or more above the median.
 std::size_t internetSpikes()const{const double over=medianInternet()+InternetSpike;std::size_t n=0;for(const auto& b:seconds_)n+=b.internet.measured()&&b.internet.micros>=over;return n;}
 // One CPU speed reading at `at` seconds: speed and allowance in %, either negative when Windows did not report it.
 bool addCpu(double at,double speed,double allowed){
  if(!std::isfinite(at)||at<0.0||at>=36000.0||!(speed>=0.0||allowed>=0.0)||speed>1000.0||allowed>1000.0)return false;
  auto& b=secondAt(static_cast<std::size_t>(at));
  if(speed>=0.0){speeds_.push_back(speed);lowestSpeed_=lowestSpeed_<0.0?speed:std::min(lowestSpeed_,speed);b.cpuSpeed=b.cpuSpeed<0.0?speed:std::min(b.cpuSpeed,speed);}
  if(allowed>=0.0){++cpuLimitSamples_;cpuBelow_+=allowed<100.0;cpuLimited_+=allowed<CpuLimited;cpuHeld_+=allowed<=CpuHeld;lowestLimit_=lowestLimit_<0.0?allowed:std::min(lowestLimit_,allowed);b.cpuLimit=b.cpuLimit<0.0?allowed:std::min(b.cpuLimit,allowed);}
  return true;
 }
 std::uint64_t cpuLimitSamples()const{return cpuLimitSamples_;}
 std::size_t cpuSpeedSamples()const{return speeds_.size();}
 double averageSpeed()const{double sum=0.0;for(double v:speeds_)sum+=v;return speeds_.empty()?0.0:sum/static_cast<double>(speeds_.size());}
 double medianSpeed()const{if(speeds_.empty())return 0.0;auto v=speeds_;const auto mid=v.begin()+static_cast<std::ptrdiff_t>(v.size()/2);std::nth_element(v.begin(),mid,v.end());return *mid;}
 double lowestSpeed()const{return lowestSpeed_;}
 double lowestLimit()const{return lowestLimit_;}
 // Shares of the allowance readings: under 100 %, under CpuLimited, at or under CpuHeld.
 double belowShare()const{return cpuLimitSamples_?static_cast<double>(cpuBelow_)/static_cast<double>(cpuLimitSamples_):0.0;}
 double limitedShare()const{return cpuLimitSamples_?static_cast<double>(cpuLimited_)/static_cast<double>(cpuLimitSamples_):0.0;}
 double heldShare()const{return cpuLimitSamples_?static_cast<double>(cpuHeld_)/static_cast<double>(cpuLimitSamples_):0.0;}
 // A second the CPU ran slow: held back by a limit, or well under its usual speed in this run.
 // Pass medianSpeed(), computed once: it copies and partly sorts every reading, so calling it per second was quadratic.
 static bool slowed(const Second& b,double medianSpeed){return (b.cpuLimit>=0.0&&b.cpuLimit<100.0)||(b.cpuSpeed>=0.0&&b.cpuSpeed<=CpuSlowed*medianSpeed);}
 // One Wi-Fi reading at `at` seconds: quality in %, signal in dBm (0 when not read), receive link speed in Mbps (negative when
 // not read), and whether the access point changed since the last reading.
 bool addWifi(double at,double quality,double dbm,double mbps,bool roamed){
  if(!std::isfinite(at)||at<0.0||at>=36000.0||!(quality>=0.0)||quality>100.0||dbm>0.0||dbm<-150.0)return false;
  auto& b=secondAt(static_cast<std::size_t>(at));wifi_.push_back(quality);wifiWeak_+=quality<WifiWeak;wifiPoor_+=quality<WifiPoor;
  b.wifi=b.wifi<0.0?quality:std::min(b.wifi,quality);
  // WifiSignal reports a dropped link as quality 0 with no dBm; each run of such readings counts once.
  const bool down=quality==0.0&&dbm==0.0;drops_+=down&&!down_;down_=down;b.wifiDown|=down;
  if(dbm<0.0)lowestDbm_=std::min(lowestDbm_,dbm);
  if(mbps>0.0)lowestRate_=lowestRate_<0.0?mbps:std::min(lowestRate_,mbps);
  if(roamed){b.roamed=true;++roams_;}
  return true;
 }
 std::size_t wifiSamples()const{return wifi_.size();}
 double averageWifi()const{double sum=0.0;for(double v:wifi_)sum+=v;return wifi_.empty()?0.0:sum/static_cast<double>(wifi_.size());}
 double medianWifi()const{if(wifi_.empty())return 0.0;auto v=wifi_;const auto mid=v.begin()+static_cast<std::ptrdiff_t>(v.size()/2);std::nth_element(v.begin(),mid,v.end());return *mid;}
 double lowestWifi()const{return wifi_.empty()?-1.0:*std::min_element(wifi_.begin(),wifi_.end());}
 double lowestDbm()const{return lowestDbm_;} // 0 when never read
 double lowestRate()const{return lowestRate_;}
 std::uint64_t roams()const{return roams_;}
 std::uint64_t drops()const{return drops_;}
 // Shares of the readings under WifiWeak and under WifiPoor.
 double weakShare()const{return wifi_.empty()?0.0:static_cast<double>(wifiWeak_)/static_cast<double>(wifi_.size());}
 double poorShare()const{return wifi_.empty()?0.0:static_cast<double>(wifiPoor_)/static_cast<double>(wifi_.size());}
 // A second the Wi-Fi was weak, dipped well under the run's median quality (pass medianWifi(), computed once), or changed access point.
 static bool weakWifi(const Second& b,double median){return b.roamed||(b.wifi>=0.0&&(b.wifi<WifiWeak||b.wifi<=median-WifiDip));}
 std::uint64_t pingSent()const{return pingSent_;}
 std::uint64_t pingLost()const{return pingLost_;}
 std::uint64_t pingReplies()const{return pingSent_-pingLost_;}
 std::uint64_t pingDrops()const{return pingDrops_;}
 std::uint64_t longestLoss()const{return longestLoss_;}
 double highestPing()const{return pingHighest_;}
 double averagePing()const{return pingReplies()?pingTotal_/static_cast<double>(pingReplies()):0.0;}
 double jitter()const{return jitterCount_?jitterTotal_/static_cast<double>(jitterCount_):0.0;}
 double highest(Kind kind)const{return highest_[index(kind)];}
 std::uint64_t count(Kind kind)const{return counts_[index(kind)];}
 std::uint64_t wakes()const{return count(Kind::Wake);}
 double averageWake()const{return wakes()?wakeTotal_/static_cast<double>(wakes()):0.0;}
 const std::vector<Second>& seconds()const{return seconds_;}
 void markSymptom(double at){if(std::isfinite(at)&&at>=0.0)symptoms_.push_back(at);}
 const std::vector<double>& symptoms()const{return symptoms_;}
 const Driver* find(const std::wstring& file)const{const auto d=drivers_.find(lower(file));return d==drivers_.end()?nullptr:&d->second;}
 std::vector<const Driver*> drivers()const{
  std::vector<const Driver*> out;for(const auto& pair:drivers_)out.push_back(&pair.second);
  std::stable_sort(out.begin(),out.end(),[](const Driver* a,const Driver* b){return a->highest>b->highest;});return out;
 }
 void clear(){*this=Stats{};}
};
enum class RunPhase {Ready,Collecting,Stopped,Finished};
struct TraceHealth {
 bool lossKnown=false,interrupted=false;
 std::uint64_t eventsLost=0,buffersLost=0;
};
struct Run {
 RunPhase phase=RunPhase::Ready;
 double seconds=0.0;
 bool wakeStarted=false,wakeInterrupted=false,traceStarted=false,driverNames=true,pingStarted=false;
 std::wstring gateway; // the pinged default gateway and its adapter, e.g. "192.168.1.1 (Wi-Fi)"
 bool internetStarted=false,cpuStarted=false,wifiStarted=false;
 std::wstring internet; // the pinged internet address, e.g. "1.1.1.1 (Cloudflare)"
 std::wstring wifi; // the connected Wi-Fi adapter, channel and generation (never the network name)
 TraceHealth trace;
 std::array<std::uint64_t,3> queueDrops{};
};
inline bool driverLoss(const Run& run){return run.queueDrops[index(Kind::Dpc)]||run.queueDrops[index(Kind::Isr)]||run.trace.eventsLost||run.trace.buffersLost;}
inline bool partial(const Stats& s,const Run& run){
 return !run.wakeStarted||!run.traceStarted||!s.wakes()||!s.count(Kind::Dpc)||!s.count(Kind::Isr)||run.wakeInterrupted||run.trace.interrupted||
        !run.trace.lossKnown||run.queueDrops[index(Kind::Wake)]||driverLoss(run);
}
inline std::wstring runLabel(const Stats& s,const Run& run){
 switch(run.phase){
  case RunPhase::Ready:return L"Ready";
  case RunPhase::Collecting:return L"Collecting";
  case RunPhase::Stopped:return L"Stopped early";
  case RunPhase::Finished:return partial(s,run)?L"Partial capture":L"Complete";
 }
 return {};
}
inline std::wstring sampleLabel(const Stats& s,const Run& run,Kind kind){
 const auto total=s.count(kind);
 if(total)return std::to_wstring(total);
 const bool started=kind==Kind::Wake?run.wakeStarted:run.traceStarted;
 const bool interrupted=kind==Kind::Wake?run.wakeInterrupted:run.trace.interrupted;
 return run.phase==RunPhase::Collecting&&started&&!interrupted?L"waiting":L"unavailable";
}
inline std::wstring lossLabel(const Run& run){
 const auto total=run.queueDrops[0]+run.queueDrops[1]+run.queueDrops[2];
 std::wstring text=total?L"Dropped "+std::to_wstring(total)+L" in WayLate queue":L"Queue drops 0";
 if(run.traceStarted){
  if(run.trace.lossKnown)text+=L" · ETW "+std::to_wstring(run.trace.eventsLost)+L" events, "+std::to_wstring(run.trace.buffersLost)+L" buffers lost";
  else text+=L" · ETW loss unknown";
 }
 return text;
}
struct Association {std::wstring file;std::size_t episodes=0,overlap=0,observed=0,baseline=0;bool recurring=false;};
inline Association wakeAssociation(const Stats& s,const Run& run){
 Association out;std::map<std::wstring,double> baseline;
 for(const auto& bucket:s.seconds()){
  const auto& wake=bucket.peak(Kind::Wake);
  if(!wake.measured()||wake.micros>=WakeGood||!bucket.hasDriverTiming())continue;
  ++out.baseline;for(const auto& [file,micros]:bucket.driverMicros)baseline[file]+=micros;
 }
 std::map<std::wstring,std::size_t> votes;
 bool inEpisode=false,covered=false,quietSinceEpisode=false,separated=true,allSpikesCovered=true;
 std::map<std::wstring,double> activity;
 const auto finish=[&]{
  if(!inEpisode)return;
  ++out.episodes;if(covered)++out.observed;
  for(const auto& [file,micros]:activity){
   if(micros<100.0||file==L"unknown driver")continue;
   const auto other=baseline.find(file);
   const double usual=other==baseline.end()?0.0:other->second/static_cast<double>(out.baseline);
   if(out.baseline==0||micros>=2.0*usual)++votes[file];
  }
  inEpisode=false;covered=false;activity.clear();
 };
 for(const auto& bucket:s.seconds()){
  const auto& wake=bucket.peak(Kind::Wake);
  if(wake.micros<WakeGood){finish();quietSinceEpisode|=wake.measured();continue;}
  if(!inEpisode){if(out.episodes&&!quietSinceEpisode)separated=false;quietSinceEpisode=false;}
  inEpisode=true;
  if(bucket.hasDriverTiming()){
   covered=true;for(const auto& [file,micros]:bucket.driverMicros)activity[file]=std::max(activity[file],micros);
  }else allSpikesCovered=false;
 }
 finish();
 if(votes.empty())return out;
 const auto best=std::max_element(votes.begin(),votes.end(),[](const auto& a,const auto& b){return a.second<b.second;});
 if(const auto* driver=s.find(best->first))out.file=driver->file;
 out.overlap=best->second;
 std::size_t runnerUp=0;
 for(auto it=votes.begin();it!=votes.end();++it)if(it!=best)runnerUp=std::max(runnerUp,it->second);
 out.recurring=out.overlap>runnerUp&&out.overlap*2>=runnerUp*3&&out.overlap>=2&&out.baseline>=3&&separated&&allSpikesCovered&&out.overlap*3>=out.episodes*2&&
               run.trace.lossKnown&&!driverLoss(run)&&!run.trace.interrupted&&!run.wakeInterrupted&&!run.queueDrops[index(Kind::Wake)];
 return out;
}
struct Pattern {std::wstring source;std::size_t count=0,period=0;};
inline std::vector<Pattern> patterns(const Stats& s){
 std::map<std::wstring,std::vector<std::size_t>> hits;
 for(std::size_t sec=0;sec<s.seconds().size();++sec){
  for(const auto kind:Types){
   const auto& p=s.seconds()[sec].peak(kind);
   if(p.micros<limit(kind)||(kind!=Kind::Wake&&p.file.empty()))continue;
   auto& list=hits[kind==Kind::Wake?L"":lower(p.file)];
   if(list.empty()||list.back()!=sec)list.push_back(sec);
  }
 }
 std::vector<Pattern> out;
 for(const auto& [key,list]:hits){
  std::vector<std::size_t> gaps;std::size_t last=list.front(),episode=last;
  for(const auto sec:list){
   if(sec>last+1){gaps.push_back(sec-episode);episode=sec;}
   last=sec;
  }
  if(gaps.size()<3)continue;
  auto sorted=gaps;std::sort(sorted.begin(),sorted.end());const auto typical=sorted[sorted.size()/2];
  if(typical<3)continue;
  const double slack=std::max(1.0,static_cast<double>(typical)*0.1);
  if(std::all_of(gaps.begin(),gaps.end(),[&](std::size_t gap){return std::fabs(static_cast<double>(gap)-static_cast<double>(typical))<=slack;})){
   const auto* driver=s.find(key);out.push_back({key.empty()?L"Wake-up":driver?driver->file:key,gaps.size()+1,typical});
  }
 }
 std::stable_sort(out.begin(),out.end(),[](const Pattern& a,const Pattern& b){return a.count>b.count;});return out;
}
// The gateway ping's level like the others: 0 not judged (not started, or the gateway never answered: many routers
// ignore ping), 1 fine, 2 an isolated lost or slow reply, 3 a network drop or a reply slower than PingBad.
inline int networkLevel(const Stats& s){
 if(!s.pingReplies())return 0;
 return s.pingDrops()||s.highestPing()>=PingBad?3:s.pingLost()||s.highestPing()>=PingGood?2:1;
}
inline std::wstring pingText(const Stats& s,const Run& run){
 if(!run.pingStarted)return L"no IPv4 default gateway";
 std::wstring text=run.gateway+L" · "+std::to_wstring(s.pingSent())+L" sent";
 if(s.pingSent()&&!s.pingReplies())return text+L", no replies: the gateway may ignore ping, so it is not judged";
 text+=L", "+std::to_wstring(s.pingLost())+L" lost";
 if(s.pingDrops())text+=L", "+std::to_wstring(s.pingDrops())+(s.pingDrops()==1?L" drop":L" drops")+L" (longest "+std::to_wstring(s.longestLoss())+L" replies in a row)";
 if(s.pingReplies())text+=L", highest "+millis(s.highestPing())+L", average "+millis(s.averagePing())+L", jitter "+millis(s.jitter());
 return text;
}
// The internet ping's level: 0 not judged (not started, or nothing answered: some networks block ping), 1 fine,
// 2 a lost reply or a spike, 3 a drop (two or more lost in a row) or spikes in three or more seconds.
inline int internetLevel(const Stats& s){
 if(!s.internetReplies())return 0;const auto spikes=s.internetSpikes();
 return s.internetDrops()||spikes>=3?3:s.internetLost()||spikes?2:1;
}
inline std::wstring internetText(const Stats& s,const Run& run){
 if(!run.internetStarted)return L"not measured";
 std::wstring text=run.internet+L" · "+std::to_wstring(s.internetSent())+L" sent";
 if(s.internetSent()&&!s.internetReplies())return text+L", no replies: this network may block ping, so it is not judged";
 text+=L", "+std::to_wstring(s.internetLost())+L" lost";
 if(s.internetDrops())text+=L", "+std::to_wstring(s.internetDrops())+(s.internetDrops()==1?L" drop":L" drops")+L" (longest "+std::to_wstring(s.internetLongest())+L" replies in a row)";
 if(s.internetReplies())text+=L", typical "+millis(s.medianInternet())+L", highest "+millis(s.highestInternet())+L", "+std::to_wstring(s.internetSpikes())+L" spike seconds (≥ "+millis(InternetSpike)+L" over typical)";
 return text;
}
// Seconds with a lost internet reply or a spike, split by what the gateway did in the same second: also lost or slow
// (`local`: the Wi-Fi link, cable or router), answered normally (`beyond`: past the router), or not pinged (`unknown`).
struct InternetMatch {std::size_t problems=0,local=0,beyond=0,unknown=0;};
inline InternetMatch internetMatch(const Stats& s){
 // A gateway that never answered ignores ping: its "lost" replies say nothing about the link, so those seconds stay unknown.
 InternetMatch out;const double over=s.medianInternet()+InternetSpike;const bool gatewayAnswers=s.pingReplies()>0;
 for(const auto& b:s.seconds()){
  if(!b.internetLost&&!(b.internet.measured()&&b.internet.micros>=over))continue;
  ++out.problems;
  if(!gatewayAnswers)++out.unknown;else if(b.pingLost||b.ping.micros>=PingGood)++out.local;else if(b.ping.measured())++out.beyond;else ++out.unknown;
 }
 return out;
}
// The CPU speed level: 0 not measured, 1 fine, 2 held under CpuLimited for at least a tenth of the run, 3 held at or under
// CpuHeld for at least a tenth of it.
inline int cpuLevel(const Stats& s){
 if(!s.cpuLimitSamples())return 0;
 return s.heldShare()>=0.1?3:(s.limitedShare()>=0.1||s.belowShare()>=0.5)?2:1;
}
inline std::wstring percentText(double value){wchar_t t[16];swprintf_s(t,L"%.0f%%",value);return t;}
inline std::wstring cpuText(const Stats& s,const Run& run){
 if(!run.cpuStarted||(!s.cpuSpeedSamples()&&!s.cpuLimitSamples()))return L"not measured";
 std::wstring text;
 if(s.cpuSpeedSamples())text=L"average "+percentText(s.averageSpeed())+L" of normal speed, lowest "+percentText(s.lowestSpeed());
 if(s.cpuLimitSamples()){if(!text.empty())text+=L", ";text+=L"held back (allowed under 100%) "+percentText(100.0*s.belowShare())+L" of the time, lowest allowed "+percentText(s.lowestLimit());}
 return text;
}
// Seconds with a symptom (a driver or wake-up spike, a lost or slow gateway reply, a lost internet reply) and how many of them
// had the CPU running slow within a second.
struct CpuMatch {std::size_t problems=0,slowed=0,limited=0;}; // limited: slowed seconds where Windows reported a reduced allowance
inline CpuMatch cpuMatch(const Stats& s){
 // Lost replies count only from a target that answered at some point: a router or firewall that ignores ping proves nothing.
 CpuMatch out;const auto& list=s.seconds();const double median=s.medianSpeed();const bool gateway=s.pingReplies()>0,internet=s.internetReplies()>0;
 for(std::size_t sec=0;sec<list.size();++sec){
  const auto& b=list[sec];bool problem=(gateway&&b.pingLost)||b.ping.micros>=PingGood||(internet&&b.internetLost);
  for(const auto kind:Types)problem|=b.peak(kind).micros>=limit(kind);
  if(!problem)continue;
  ++out.problems;bool slow=false,limit=false;
  for(std::size_t n=sec?sec-1:0;n<list.size()&&n<=sec+1;++n){slow|=Stats::slowed(list[n],median);limit|=list[n].cpuLimit>=0.0&&list[n].cpuLimit<100.0;}
  out.slowed+=slow;out.limited+=slow&&limit;
 }
 return out;
}
// The Wi-Fi level: 0 not measured, 1 fine, 2 under WifiWeak for at least a tenth of the run or three or more access point
// changes, 3 under WifiPoor for at least a tenth of it.
inline int wifiLevel(const Stats& s){
 if(!s.wifiSamples())return 0;
 return s.poorShare()>=0.1?3:s.weakShare()>=0.1||s.roams()>=3||s.drops()?2:1;
}
inline std::wstring wifiText(const Stats& s,const Run& run){
 if(!run.wifiStarted)return L"not connected to Wi-Fi";
 if(!s.wifiSamples())return run.wifi+L" · no readings";
 std::wstring text=run.wifi+L" · signal average "+percentText(s.averageWifi())+L", lowest "+percentText(s.lowestWifi());
 if(s.drops())text+=L", connection dropped "+std::to_wstring(s.drops())+(s.drops()==1?L" time":L" times");
 if(s.lowestDbm()<0.0){wchar_t dbm[40];swprintf_s(dbm,s.drops()?L", weakest while connected %.0f dBm":L" (%.0f dBm)",s.lowestDbm());text+=dbm;}
 text+=L", weak (under "+percentText(WifiWeak)+L") "+percentText(100.0*s.weakShare())+L" of the time, "+std::to_wstring(s.roams())+(s.roams()==1?L" access point change":L" access point changes");
 if(s.lowestRate()>0.0){wchar_t rate[40];swprintf_s(rate,L", lowest link speed %.0f Mbps",s.lowestRate());text+=rate;}
 return text;
}
// Seconds with a lost or slow gateway reply or a lost or spiking internet reply, and how many of them had weak Wi-Fi (or an
// access point change) within a second.
struct WifiMatch {std::size_t problems=0,weak=0;};
inline WifiMatch wifiMatch(const Stats& s){
 WifiMatch out;if(!s.wifiSamples())return out;const auto& list=s.seconds();const double median=s.medianWifi(),spike=s.medianInternet()+InternetSpike;
 const bool gateway=s.pingReplies()>0,internet=s.internetReplies()>0; // as in cpuMatch: losses from a silent target are not evidence
 for(std::size_t sec=0;sec<list.size();++sec){
  const auto& b=list[sec];
  if(!(gateway&&b.pingLost)&&b.ping.micros<PingGood&&!(internet&&b.internetLost)&&!(b.internet.measured()&&b.internet.micros>=spike))continue;
  ++out.problems;bool weak=false;
  for(std::size_t n=sec?sec-1:0;n<list.size()&&n<=sec+1;++n)weak|=Stats::weakWifi(list[n],median);
  out.weak+=weak;
 }
 return out;
}
// Seconds with a lost or slow gateway reply, and how many of them had a wake-up spike or a busy network driver within a
// second; `covered` counts those where driver timings were measured at all.
struct NetworkMatch {std::size_t problems=0,nearby=0,covered=0;};
inline NetworkMatch networkMatch(const Stats& s){
 NetworkMatch out;const auto& list=s.seconds();const std::wstring networkName=family(L"ndis.sys").name;
 for(std::size_t sec=0;sec<list.size();++sec){
  if(!list[sec].pingLost&&list[sec].ping.micros<PingGood)continue;
  ++out.problems;bool timed=false,busy=false;
  for(std::size_t n=sec?sec-1:0;n<list.size()&&n<=sec+1;++n){
   const auto& b=list[n];timed|=b.hasDriverTiming();
   busy|=b.peak(Kind::Wake).micros>=WakeGood;
   for(const auto& [file,micros]:b.driverMicros)busy|=micros>=Good&&family(file).name==networkName;
  }
  if(timed)++out.covered;
  if(busy)++out.nearby;
 }
 return out;
}
struct Verdict {
 int level=0;
 std::wstring headline,reason,observed,related,next,focus;
};
// sorted: the driver list the caller already built with s.drivers() (the window's table), so it is not built and sorted twice per refresh.
inline Verdict judge(const Stats& s,const Run& run,const std::vector<const Driver*>* sorted=nullptr){
 Verdict v;
 if(run.phase==RunPhase::Ready){v.headline=L"Ready to measure";v.reason=L"Choose a duration and reproduce the workload where you notice the delay.";return v;}
 const bool wake=s.wakes()>0,kernel=s.count(Kind::Dpc)||s.count(Kind::Isr);const int netLevel=networkLevel(s),webLevel=internetLevel(s),speedLevel=cpuLevel(s),airLevel=wifiLevel(s);
 if(!wake&&!kernel&&!netLevel&&!webLevel&&!speedLevel&&!airLevel){
  v.headline=run.phase==RunPhase::Collecting?L"Collecting…":runLabel(s,run)+L" · no measurements";
  v.reason=run.phase==RunPhase::Collecting?L"Waiting for usable timing samples.":L"Repeat the run to collect wake-up and driver timings.";
  return v;
 }
 const double driverPeak=std::max(s.highest(Kind::Dpc),s.highest(Kind::Isr)),wakePeak=s.highest(Kind::Wake);
 const int driverLevel=driverPeak<Good?1:driverPeak<Bad?2:3,wakeLevel=wakePeak<WakeGood?1:wakePeak<WakeBad?2:3;
 const auto own=sorted?std::vector<const Driver*>():s.drivers();const auto& list=sorted?*sorted:own;const Driver* worst=list.empty()?nullptr:list.front();
 if(driverLevel>=2&&driverLevel>=wakeLevel&&worst&&worst->highest==driverPeak)v.focus=worst->file;
 v.level=std::max({driverLevel,wakeLevel,netLevel,webLevel,speedLevel,airLevel});
 constexpr const wchar_t* names[]={L"highest DPC",L"highest ISR",L"highest wake-up"};
 for(const auto kind:Types)if(s.count(kind)){
  if(!v.observed.empty())v.observed+=L" · ";
  v.observed+=std::wstring(names[index(kind)])+L" "+millis(s.highest(kind));
 }
 if(netLevel){if(!v.observed.empty())v.observed+=L" · ";v.observed+=L"highest gateway ping "+millis(s.highestPing())+(s.pingLost()?L", "+std::to_wstring(s.pingLost())+L" lost":L"");}
 if(speedLevel>=2){if(!v.observed.empty())v.observed+=L" · ";v.observed+=L"CPU held under "+percentText(CpuLimited)+L" "+percentText(100.0*s.limitedShare())+L" of the time";}
 if(webLevel){if(!v.observed.empty())v.observed+=L" · ";v.observed+=L"highest internet ping "+millis(s.highestInternet())+(s.internetLost()?L", "+std::to_wstring(s.internetLost())+L" lost":L"");}
 if(airLevel>=2){if(!v.observed.empty())v.observed+=L" · ";v.observed+=(s.drops()?L"Wi-Fi connection dropped "+std::to_wstring(s.drops())+(s.drops()==1?L" time":L" times"):L"Wi-Fi signal as low as "+percentText(s.lowestWifi()))+(s.roams()?L", "+std::to_wstring(s.roams())+(s.roams()==1?L" access point change":L" access point changes"):L"");}
 if(v.level==1){
  v.level=run.phase==RunPhase::Finished&&!partial(s,run)?1:0;
  // Without wake-up or driver timings, name the source that was measured (CPU and Wi-Fi alone when no ping answered).
  v.headline=!wake&&!kernel?(netLevel?L"Gateway ping stayed under the run limits":webLevel?L"Internet ping stayed under the run limits":speedLevel&&airLevel?L"CPU speed and Wi-Fi stayed under the run limits":speedLevel?L"CPU speed stayed under the run limits":L"Wi-Fi signal stayed under the run limits"):wake&&kernel?L"Observed delays stayed below the run limits":wake?L"Wake-up timing stayed under the run limits":L"Observed driver timing stayed under the run limits";
 }else if(airLevel>driverLevel&&airLevel>wakeLevel&&airLevel>netLevel&&airLevel>webLevel&&airLevel>speedLevel){
  // A dropped link reads 0%, so name the drops first: "Weak Wi-Fi: as low as 0%" would describe an outage as a weak signal.
  v.headline=s.drops()?L"Wi-Fi connection dropped "+(s.drops()==1?std::wstring(L"once"):std::to_wstring(s.drops())+L" times"):s.weakShare()>=0.1?L"Weak Wi-Fi: signal as low as "+percentText(s.lowestWifi()):L"Wi-Fi changed access point "+std::to_wstring(s.roams())+L" times";
 }else if(speedLevel>driverLevel&&speedLevel>wakeLevel&&speedLevel>netLevel&&speedLevel>webLevel){
  v.headline=L"CPU held back: allowed as low as "+percentText(s.lowestLimit())+L" of its speed";
 }else if(webLevel>driverLevel&&webLevel>wakeLevel&&webLevel>netLevel){
  v.headline=s.internetDrops()?L"Internet drops: "+std::to_wstring(s.internetLost())+L" of "+std::to_wstring(s.internetSent())+L" internet replies lost":
             s.internetLost()?L"Internet lost "+std::to_wstring(s.internetLost())+L" of "+std::to_wstring(s.internetSent())+L" replies":L"Internet ping spiked to "+millis(s.highestInternet());
 }else if(netLevel>=webLevel&&netLevel>driverLevel&&netLevel>wakeLevel){
  v.headline=s.pingDrops()?L"Network drops: "+std::to_wstring(s.pingLost())+L" of "+std::to_wstring(s.pingSent())+L" gateway replies lost":
             s.highestPing()>=PingGood?L"Gateway ping reached "+millis(s.highestPing()):L"Gateway lost "+std::to_wstring(s.pingLost())+L" of "+std::to_wstring(s.pingSent())+L" replies";
 }else if(driverLevel>=wakeLevel){
  const Kind kind=s.highest(Kind::Dpc)>=s.highest(Kind::Isr)?Kind::Dpc:Kind::Isr;
  v.headline=std::wstring(L"Driver delay reached ")+millis(driverPeak)+L" ("+kindName(kind)+L")";
  if(!v.focus.empty())v.headline+=L" · "+v.focus;
 }else v.headline=L"Wake-up delay reached "+millis(wakePeak);
 const auto association=wakeAssociation(s,run);
 if(association.episodes){
  if(!association.file.empty()){
   const auto count=std::to_wstring(association.overlap)+L" of "+std::to_wstring(association.episodes)+L" wake-up spike episodes";
   v.related=association.recurring?L"Recurring association: "+association.file+L" had elevated activity in "+count+L", compared with "+std::to_wstring(association.baseline)+L" measured seconds without a spike.":
    association.file+L" was active during "+count+L". Cause unresolved.";
  }else v.related=association.observed?L"No driver activity stood out during the observed wake-up spikes. Cause unresolved.":L"No driver timings covered the wake-up spikes. Cause unresolved.";
 }
 const auto periodic=patterns(s);
 if(!periodic.empty()){
  const auto& p=periodic.front();if(!v.related.empty())v.related+=L" ";
  v.related+=p.source+L" spikes recurred about every "+std::to_wstring(p.period)+L" s ("+std::to_wstring(p.count)+L" episodes). The pattern alone leaves the cause unresolved.";
 }
 if(const auto* unknown=s.find(L"Unknown driver");unknown&&unknown->over){
  if(!v.related.empty())v.related+=L" ";
  v.related+=L"Some driver delays could not be matched to a driver file.";
 }
 if(netLevel>=2){
  const auto match=networkMatch(s);if(!v.related.empty())v.related+=L" ";
  const auto count=std::to_wstring(match.problems)+L" second"+(match.problems==1?L"":L"s")+L" with lost or slow gateway replies";
  if(match.nearby)v.related+=std::to_wstring(match.nearby)+L" of "+count+L" came within a second of a wake-up spike or a busy network driver on this PC.";
  else if(match.covered==match.problems)v.related+=L"Wake-up and network driver timing stayed normal around the "+count+L", so the delay was outside this PC's drivers: the Wi-Fi link, cable or router.";
  else v.related+=L"Driver timings did not cover all "+count+L", so the PC's part in them is unresolved.";
 }
 const auto web=internetMatch(s);
 if(webLevel>=2&&web.problems){
  if(!v.related.empty())v.related+=L" ";
  const auto count=std::to_wstring(web.problems)+L" second"+(web.problems==1?L"":L"s")+L" with lost or slow internet replies";
  if(web.beyond&&!web.local)v.related+=L"The router answered normally in "+(web.beyond==web.problems?L"all "+count:std::to_wstring(web.beyond)+L" of "+count)+L", so the problem is past the router: the internet provider or the line.";
  else if(web.local&&!web.beyond)v.related+=L"The router also stopped answering or slowed down in "+(web.local==web.problems?L"all "+count:std::to_wstring(web.local)+L" of "+count)+L", so the local link (Wi-Fi, cable or router) is involved.";
  else if(web.local)v.related+=L"Of "+count+L", "+std::to_wstring(web.local)+L" came with the router also failing (local link) and "+std::to_wstring(web.beyond)+L" with the router answering (past the router).";
  else v.related+=(s.pingSent()&&!s.pingReplies()?L"The gateway does not answer ping, so for the "+count+L" it is unresolved whether the local link or the internet provider was at fault.":L"The gateway was not pinged in the "+count+L", so where they happened is unresolved.");
 }
 const auto cpu=cpuMatch(s);const bool cpuLinked=cpu.problems>=2&&cpu.slowed*2>cpu.problems;
 if(cpuLinked){if(!v.related.empty())v.related+=L" ";v.related+=L"The CPU slowed down at the same moments: "+std::to_wstring(cpu.slowed)+L" of "+std::to_wstring(cpu.problems)+(cpu.limited?L" problem seconds came within a second of a power or heat limit.":L" problem seconds came within a second of the CPU running well under its usual speed (Windows reported no limit).");}
 else if(speedLevel>=2){if(!v.related.empty())v.related+=L" ";v.related+=cpu.problems?L"Windows held the CPU back during the run, but not at the moments of the problems.":L"Windows held the CPU back during the run.";}
 const auto air=wifiMatch(s);const bool airLinked=air.problems>=2&&air.weak*2>air.problems;
 if(airLinked){if(!v.related.empty())v.related+=L" ";v.related+=std::wstring(s.drops()?L"The Wi-Fi link was weak, dropped or changed access point":L"The Wi-Fi signal was weak or changed access point")+L" at the same moments: "+std::to_wstring(air.weak)+L" of "+std::to_wstring(air.problems)+L" seconds with network problems.";}
 else if(airLevel>=2){
  // Name what made the Wi-Fi borderline: a weak signal, dropouts, or repeated access point changes.
  if(!v.related.empty())v.related+=L" ";
  v.related+=(s.weakShare()>=0.1?std::wstring(L"The Wi-Fi signal was weak"):s.drops()?std::wstring(L"The Wi-Fi connection dropped"):L"The PC changed Wi-Fi access point "+std::to_wstring(s.roams())+L" times")+(air.problems?L" during the run, but not at the moments of network problems.":L" during the run.");
 }
 v.next=L"Repeat with the same workload and mark the symptom when it occurs.";
 if(!v.focus.empty()&&family(v.focus).name==family(L"ndis.sys").name)v.next=L"If the symptom occurs during Wi-Fi use, compare with a run on wired Ethernet.";
 else if(!v.focus.empty()&&family(v.focus).hidden)v.next=L"Windows reports time in its driver framework. Compare runs after changing one connected device at a time.";
 else if(airLinked||(airLevel>=2&&airLevel>=driverLevel&&airLevel>=wakeLevel&&airLevel>=speedLevel))v.next=L"Move closer to the router or a mesh point, or use the 5 GHz band, then measure again; a run on wired Ethernet confirms whether the Wi-Fi link is the cause.";
 else if(netLevel>=2&&netLevel>=driverLevel&&netLevel>=wakeLevel)v.next=L"Repeat on wired Ethernet next to the router: if replies are still lost or slow, check the cable and the router; if not, the Wi-Fi link is dropping.";
 else if(cpuLinked||(speedLevel>=2&&speedLevel>=driverLevel&&speedLevel>=wakeLevel))v.next=L"Set the power mode to Best performance, check the fans and vents for dust, and run a laptop on its charger, then measure again.";
 else if(webLevel>=2&&webLevel>=driverLevel&&webLevel>=wakeLevel&&web.beyond&&!web.local)v.next=L"Contact the internet provider with this report: the router answered while the internet did not. Repeat at another time of day to see whether it follows busy hours.";
 else if(wakeLevel>=2&&association.episodes>=4&&association.file.empty())v.next=L"Repeat under the same workload with one change, such as the power plan, to check whether the pattern returns.";
 v.reason=runLabel(s,run)+L" · "+v.observed;
 return v;
}
// The headline with the plain verdict in front: Suitable (only for a complete run), Borderline or Not suitable.
inline std::wstring verdictLine(const Verdict& v){const wchar_t* word=v.level==3?L"Not suitable":v.level==2?L"Borderline":v.level==1?L"Suitable":nullptr;return word?std::wstring(word)+L": "+v.headline:v.headline;}
inline std::wstring peakText(Kind kind,const Peak& peak){
 return kindName(kind)+L" "+millis(peak.micros)+(peak.file.empty()?L"":L" · "+peak.file);
}
inline std::wstring report(const Stats& s,const Run& run,const std::wstring& when,const std::wstring& computer,bool replay=false){
 const auto v=judge(s,run);
 std::wstring out=L"WayLate report\r\n"+when+L" · "+computer+L"\r\n"+runLabel(s,run)+L" · elapsed "+elapsedText(run.seconds,true)+(replay?L" · replay data":L"")+L"\r\n\r\n"+verdictLine(v)+L"\r\n\r\n";
 const auto samples=[&](Kind kind){return sampleLabel(s,run,kind)+(s.count(kind)?L"":L" (0)");};
 out+=L"Coverage\r\nWake-up samples: "+samples(Kind::Wake)+L"\r\nDPC events: "+samples(Kind::Dpc)+L"\r\nISR events: "+samples(Kind::Isr)+L"\r\n";
 out+=L"Wake probe: "+std::wstring(run.wakeStarted?(run.wakeInterrupted?L"interrupted":L"started"):L"unavailable")+L"\r\nDriver trace: "+(run.traceStarted?(run.trace.interrupted?std::wstring(L"interrupted"):L"started"):L"unavailable")+L"\r\n";
 out+=L"Queue drops (wake-up / DPC / ISR): "+std::to_wstring(run.queueDrops[index(Kind::Wake)])+L" / "+std::to_wstring(run.queueDrops[index(Kind::Dpc)])+L" / "+std::to_wstring(run.queueDrops[index(Kind::Isr)])+L"\r\n";
 if(run.traceStarted&&!run.driverNames)out+=L"Driver names: unavailable in 32-bit WayLate on 64-bit Windows; run the 64-bit WayLate to see which driver\r\n";
 out+=L"Gateway ping: "+pingText(s,run)+L"\r\n";
 out+=L"Internet ping: "+internetText(s,run)+L"\r\n";
 out+=L"CPU speed: "+cpuText(s,run)+L"\r\n";
 out+=L"Wi-Fi: "+wifiText(s,run)+L"\r\n";
 if(run.traceStarted)out+=L"ETW loss: "+(run.trace.lossKnown?std::to_wstring(run.trace.eventsLost)+L" events, "+std::to_wstring(run.trace.buffersLost)+L" buffers":L"unknown")+L"\r\n";
 for(const auto kind:Types)if(s.count(kind))out+=L"Highest "+kindName(kind)+L": "+millis(s.highest(kind))+L"\r\n";
 if(s.wakes())out+=L"Average wake-up delay: "+millis(s.averageWake())+L"\r\n";
 if(!v.related.empty())out+=L"\r\nRelated activity\r\n"+v.related+L"\r\n";
 if(!v.next.empty())out+=L"\r\nNext check\r\n"+v.next+L"\r\n";
 if(const auto* focus=v.focus.empty()?nullptr:s.find(v.focus);focus&&focus->highest>=Good){out+=L"\r\nFixes to try for "+focus->file+L"\r\n";for(const auto& step:family(focus->file).advice)out+=L"- "+step+L"\r\n";}
 const auto list=s.drivers();if(!list.empty()){
  out+=L"\r\nDrivers, worst first\r\n";
  for(const auto* d:list)out+=d->file+(d->description.empty()?L"":L" · "+d->description)+(d->device.empty()?L"":L" · "+d->device)+L": highest "+millis(d->highest)+L", ≥ 1 ms "+std::to_wstring(d->over)+L", count "+std::to_wstring(d->count)+L", total "+millis(d->total)+L"\r\n";
 }
 if(!s.symptoms().empty()){
  out+=L"\r\nSymptom marks (elapsed)\r\n";const double wifiMedian=s.medianWifi(),speedMedian=s.medianSpeed(),internetSpike=s.medianInternet()+InternetSpike;
  for(double at:s.symptoms()){
   out+=elapsedText(at,true)+L"\r\n";
   const auto second=static_cast<std::size_t>(at);
   bool nearby=false;
   for(std::size_t sec=second?second-1:0;sec<s.seconds().size()&&sec<=second+1;++sec){
    for(const auto kind:Types){
     const auto& peak=s.seconds()[sec].peak(kind);if(!peak.measured())continue;
     nearby=true;out+=L"  "+elapsedText(peak.at,true)+L" · "+peakText(kind,peak)+L"\r\n";
    }
    const auto& b=s.seconds()[sec];
    if(b.pingLost){nearby=true;out+=L"  "+elapsedText(static_cast<double>(sec))+L" · "+std::to_wstring(b.pingLost)+L" gateway "+(b.pingLost==1?L"reply":L"replies")+L" lost\r\n";}
    if(b.ping.measured()&&b.ping.micros>=PingGood){nearby=true;out+=L"  "+elapsedText(b.ping.at,true)+L" · gateway ping "+millis(b.ping.micros)+L"\r\n";}
    if(b.internetLost){nearby=true;out+=L"  "+elapsedText(static_cast<double>(sec))+L" · "+std::to_wstring(b.internetLost)+L" internet "+(b.internetLost==1?L"reply":L"replies")+L" lost\r\n";}
    if(b.internet.measured()&&b.internet.micros>=internetSpike){nearby=true;out+=L"  "+elapsedText(b.internet.at,true)+L" · internet ping "+millis(b.internet.micros)+L"\r\n";}
   }
   for(std::size_t sec=second?second-1:0;sec<s.seconds().size()&&sec<=second+1;++sec)
    if(const auto& b=s.seconds()[sec];Stats::slowed(b,speedMedian)){nearby=true;out+=L"  "+elapsedText(static_cast<double>(sec))+L" · CPU slowed"+(b.cpuLimit>=0.0&&b.cpuLimit<100.0?L" (allowed "+percentText(b.cpuLimit)+L")":std::wstring())+L"\r\n";}
   for(std::size_t sec=second?second-1:0;sec<s.seconds().size()&&sec<=second+1;++sec)
    if(const auto& b=s.seconds()[sec];Stats::weakWifi(b,wifiMedian)){nearby=true;out+=L"  "+elapsedText(static_cast<double>(sec))+(b.wifiDown?L" · Wi-Fi connection dropped":b.roamed?L" · Wi-Fi changed access point":L" · Wi-Fi weak ("+percentText(b.wifi)+L")")+L"\r\n";}
   if(!nearby)out+=L"  No nearby timing samples captured.\r\n";
  }
 }
 return out;
}
}
