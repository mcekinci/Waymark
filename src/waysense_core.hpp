#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>
// WaySense's model without Windows calls: readings come in once a second, grouped by device; it keeps the value,
// minimum, maximum, average and the last minute per sensor, judges them against their limits, and writes the CSV log
// and the plain-text report. Tests drive it directly.
namespace waysense {

enum class Kind {Temperature,Clock,Load,Power,Voltage,Fan,Bytes,Percent,Rate,Energy,Hours,Count,Flag,Throughput,Duration};
// warn/hot: amber and red. low=true: lower is worse (battery health, spare blocks).
struct Limit {double warn=0.0,hot=0.0;bool low=false;bool set()const{return warn!=0.0||hot!=0.0;}};
struct Reading {std::wstring group,name;Kind kind=Kind::Temperature;double value=0.0;Limit limit;};
inline std::wstring key(const std::wstring& group,const std::wstring& name){return group+L"\x1F"+name;}

inline const wchar_t* unit(Kind k){
 switch(k){case Kind::Temperature:return L"°C";case Kind::Clock:return L"MHz";case Kind::Load:case Kind::Percent:return L"%";case Kind::Power:case Kind::Rate:return L"W";
  case Kind::Voltage:return L"V";case Kind::Fan:return L"RPM";case Kind::Bytes:return L"GB";case Kind::Energy:return L"Wh";case Kind::Hours:return L"h";case Kind::Throughput:return L"MB/s";case Kind::Duration:return L"s";default:return L"";}
}
inline std::wstring number(double v,int digits){wchar_t b[48];swprintf_s(b,L"%.*f",digits,v);return b;}
inline std::wstring format(Kind k,double v){
 switch(k){
  case Kind::Temperature:return number(v,0)+L" °C";case Kind::Clock:return number(v,0)+L" MHz";case Kind::Load:case Kind::Percent:return number(v,0)+L" %";
  case Kind::Power:return number(v,v<10.0?1:0)+L" W";case Kind::Rate:return (v>0.05?L"+":L"")+number(v,1)+L" W";case Kind::Voltage:return number(v,3)+L" V";
  case Kind::Fan:return number(v,0)+L" RPM";case Kind::Bytes:return number(v/1e9,1)+L" GB";case Kind::Energy:return number(v,1)+L" Wh";
  case Kind::Hours:return number(v,0)+L" h";case Kind::Throughput:return number(v/1e6,1)+L" MB/s";
  case Kind::Duration:return number(std::floor(v/3600),0)+L" h "+number(std::floor(v/60)-60*std::floor(v/3600),0)+L" min";case Kind::Flag:return v>=0.5?L"Yes":L"No";default:return number(v,0);
 }
}
// 0 within limits, 2 past warn, 3 past hot.
inline int level(const Limit& l,double v){if(!l.set())return 0;if(l.low)return v<=l.hot?3:v<=l.warn?2:0;return l.hot>0.0&&v>=l.hot?3:l.warn>0.0&&v>=l.warn?2:0;}

struct Sample {double at=0.0,value=0.0;};
struct Event {std::wstring time,description;};
struct Series {
 std::wstring group,name;Kind kind=Kind::Temperature;Limit limit;
 double last=0.0,low=0.0,high=0.0,sum=0.0;std::uint64_t count=0;bool fresh=false; // fresh: read in the latest tick
 std::deque<double> recent; // the last minute, oldest first, for the trend line
 std::vector<Sample> history;
 double stride=1.0,previous=0.0;
 bool seen=false;
 std::uint64_t activations=0;
 std::wstring lastActive;
 double average()const{return count?sum/static_cast<double>(count):0.0;}
 int level()const{return fresh?waysense::level(limit,last):0;}
};
inline std::wstring flagHistory(const Series& s){
 if(!s.activations)return L"Never in this session";
 return std::to_wstring(s.activations)+(s.activations==1?L" time, last at ":L" times, last at ")+s.lastActive;
}
inline constexpr std::size_t TrendLength=60;
class Board {
 std::deque<Event> events_;
 double elapsed_=0.0;
 std::vector<Series> rows_;std::map<std::wstring,std::size_t> index_;std::vector<std::wstring> groups_;
public:
 // One tick. A sensor missing from this tick keeps its figures but is no longer fresh (shown greyed).
 void update(const std::vector<Reading>& tick,double elapsed=-1.0,const std::wstring& time={}){
  elapsed_=elapsed<0.0?elapsed_+1.0:elapsed;
  for(auto& s:rows_)s.fresh=false;
  for(const auto& r:tick){
   if(!std::isfinite(r.value))continue;
   const auto k=key(r.group,r.name);auto it=index_.find(k);
   if(it==index_.end()){
    if(std::find(groups_.begin(),groups_.end(),r.group)==groups_.end())groups_.push_back(r.group);
    Series s;s.group=r.group;s.name=r.name;s.kind=r.kind;s.low=s.high=r.value;
    // Keep each device's rows together, in the order the devices first appeared.
    std::size_t at=rows_.size();for(std::size_t i=rows_.size();i-->0;)if(rows_[i].group==r.group){at=i+1;break;}
    rows_.insert(rows_.begin()+static_cast<std::ptrdiff_t>(at),s);index_.clear();for(std::size_t i=0;i<rows_.size();++i)index_[key(rows_[i].group,rows_[i].name)]=i;
    it=index_.find(k);
   }
   auto& s=rows_[it->second];s.limit=r.limit;s.last=r.value;s.fresh=true;s.low=std::min(s.low,r.value);s.high=std::max(s.high,r.value);s.sum+=r.value;++s.count;
   s.recent.push_back(r.value);while(s.recent.size()>TrendLength)s.recent.pop_front();
   const bool active=r.value>=0.5,previousActive=s.previous>=0.5;
   const auto addEvent=[&](const std::wstring& label){
    events_.push_back({time,r.group+L" · "+label});if(events_.size()>1024)events_.pop_front();
   };
   if(s.kind==Kind::Flag){
    if(active&&(!s.seen||!previousActive)){++s.activations;s.lastActive=time;}
    if(r.name==L"On mains power"){
     if(s.seen&&active!=previousActive)addEvent(active?L"Switched to mains power":L"Switched to battery power");
    }else if(r.limit.set()&&active!=previousActive)addEvent(r.name+(active?L" started":L" stopped"));
   }else{
    const int current=waysense::level(r.limit,r.value),previous=s.seen?waysense::level(r.limit,s.previous):0;
    if(current!=previous&&(s.kind==Kind::Temperature||r.name==L"Battery health"))
     addEvent(r.name+L" "+format(r.kind,r.value)+(current==3?L" reached problem limit":current==2?L" reached watch range":L" returned to normal"));
    // Keep the first point and progressively thin older samples. The live point remains available separately.
    if(s.history.empty()||elapsed_-s.history.back().at>=s.stride){
     if(s.history.size()>=2048){
      for(std::size_t i=1;i<1024;++i)s.history[i]=s.history[2*i];
      s.history.resize(1024);s.stride*=2.0;
     }
     s.history.push_back({elapsed_,r.value});
    }
   }
   s.previous=r.value;s.seen=true;
  }
 }
 void reset(){for(auto& s:rows_){s.low=s.high=s.last;s.sum=s.last;s.count=s.fresh?1:0;}}
 double elapsed()const{return elapsed_;}
 const std::deque<Event>& events()const{return events_;}
 const std::vector<Series>& rows()const{return rows_;}
 const std::vector<std::wstring>& groups()const{return groups_;}
 const Series* find(const std::wstring& group,const std::wstring& name)const{const auto it=index_.find(key(group,name));return it==index_.end()?nullptr:&rows_[it->second];}
 // The hottest fresh temperature in a group whose name starts with prefix (for the headline), or nullptr.
 const Series* hottest(const std::wstring& prefix)const{const Series* best=nullptr;for(const auto& s:rows_)if(s.fresh&&s.kind==Kind::Temperature&&s.group.rfind(prefix,0)==0&&(!best||s.last>best->last))best=&s;return best;}
 int worst()const{int w=0;for(const auto& s:rows_)w=std::max(w,s.level());return w;}
};

// The colour family of a reading: the same family keeps one colour on tiles, rows and the timeline.
enum class Family {Load,Clock,Temperature,Power,Memory,Battery,Storage,Other};
inline Family family(const Series& s){
 if(s.kind==Kind::Temperature)return Family::Temperature;
 if(s.group.rfind(L"Battery",0)==0)return Family::Battery;
 if(s.group.rfind(L"Drive",0)==0||s.kind==Kind::Throughput)return Family::Storage;
 switch(s.kind){
  case Kind::Clock:return Family::Clock;
  case Kind::Load:return Family::Load;
  case Kind::Power:case Kind::Rate:case Kind::Energy:case Kind::Voltage:return Family::Power;
  case Kind::Bytes:return Family::Memory;
  case Kind::Percent:return s.name.find(L"Power")!=std::wstring::npos?Family::Power:Family::Load;
  default:return Family::Other;
 }
}
// One word beside a reading past its limit, so the state is never shown by colour alone.
inline const wchar_t* statusWord(const Series& s){
 const int l=s.level();
 if(l<2)return L"";
 if(s.kind==Kind::Flag)return L"Active";
 if(s.limit.low)return l==3?L"Low":L"Getting low";
 if(s.kind==Kind::Temperature)return l==3?L"Hot":L"Warm";
 return l==3?L"Over limit":L"High";
}
// "P" or "E" for core n (from 1) on a hybrid processor; empty when every core has the same efficiency class.
// classes: one EfficiencyClass per physical core, in WaySense's core order (higher is faster).
inline std::wstring coreType(const std::vector<unsigned char>& classes,int core){
 if(classes.empty()||core<1||static_cast<std::size_t>(core)>classes.size())return {};
 const auto [low,high]=std::minmax_element(classes.begin(),classes.end());
 if(*low==*high)return {};
 return classes[static_cast<std::size_t>(core-1)]==*high?L"P":L"E";
}
// The timeline's series: at most three, no duplicates; a fourth replaces the oldest.
using SeriesKey=std::pair<std::wstring,std::wstring>;
inline constexpr std::size_t TimelineSeries=3;
inline bool addSeries(std::vector<SeriesKey>& picked,const SeriesKey& k){
 if(std::find(picked.begin(),picked.end(),k)!=picked.end())return false;
 if(picked.size()>=TimelineSeries)picked.erase(picked.begin());
 picked.push_back(k);return true;
}
enum class Preset {Overview,Cpu,Graphics,Storage,Battery,Temperatures,Custom};
inline constexpr const wchar_t* presetNames[]={L"Overview",L"CPU",L"Graphics",L"Storage",L"Battery",L"Temperatures",L"Custom"};
inline Preset savedPreset(const std::wstring& name){
 for(int i=0;i<static_cast<int>(Preset::Custom);++i)if(name==presetNames[i])return static_cast<Preset>(i);
 return Preset::Overview;
}
inline std::vector<SeriesKey> presetSeries(const Board& board,Preset preset,const std::wstring& drive={}){
 std::vector<SeriesKey> result;
 auto add=[&](const Series* s){if(s&&s->fresh)addSeries(result,{s->group,s->name});};
 auto find=[&](const wchar_t* prefix,const wchar_t* name)->const Series*{
  for(const auto& s:board.rows())if(s.fresh&&s.group.rfind(prefix,0)==0&&s.name==name)return &s;
  return nullptr;
 };
 const auto* cpu=find(L"CPU",L"Package temperature");
 if(!cpu)cpu=board.hottest(L"CPU");
 switch(preset){
 case Preset::Overview:case Preset::Cpu:
  add(cpu);add(find(L"CPU",L"Load (total)"));
  add(preset==Preset::Cpu?find(L"CPU",L"Package power"):find(L"GPU",L"Load"));break;
 case Preset::Graphics:
  add(find(L"GPU",L"Temperature"));add(find(L"GPU",L"Load"));add(find(L"GPU",L"Power (of its limit)"));break;
 case Preset::Storage:{
  auto group=drive;
  if(group.empty())for(const auto& s:board.rows())if(s.fresh&&s.group.rfind(L"Drive",0)==0&&
   (s.kind==Kind::Temperature||s.kind==Kind::Throughput)){group=s.group;break;}
  for(auto name:{L"Temperature",L"Read activity",L"Write activity"})add(board.find(group,name));
  break;}
 case Preset::Battery:add(find(L"Battery",L"Charge"));add(find(L"Battery",L"Charge rate"));add(board.hottest(L"Battery"));break;
 case Preset::Temperatures:add(cpu);add(board.hottest(L"GPU"));add(board.hottest(L"Drive"));break;
 case Preset::Custom:break;
 }
 return result;
}
// Series of one kind share a scale. Each series gets its scale's place: 0 is labelled on the left, 1 on the right,
// 2 in its legend chip.
inline std::vector<int> scaleSlots(const std::vector<Kind>& kinds){
 std::vector<Kind> seen;std::vector<int> slots;
 for(auto k:kinds){auto it=std::find(seen.begin(),seen.end(),k);if(it==seen.end()){seen.push_back(k);it=seen.end()-1;}slots.push_back(static_cast<int>(it-seen.begin()));}
 return slots;
}

// The list under the device tabs: a header per device, its sensors, then each core's load, clock and temperature combined
// into one row, folded under "Cores (n)" unless that device's cores are open. A folded device shows only its header.
enum class RowType {Header,Sensor,Cores,Core};
inline constexpr std::size_t NoSeries=static_cast<std::size_t>(-1);
struct ViewRow {RowType type=RowType::Sensor;std::size_t index=0;int core=0;std::size_t load=NoSeries,clock=NoSeries,temperature=NoSeries,cores=0;};
// "Core 3 load" gives core 3, part 0 (load), 1 (clock) or 2 (temperature).
inline bool corePart(const std::wstring& name,int& core,int& part){
 if(name.rfind(L"Core ",0)!=0)return false;
 std::size_t at=5;core=0;
 while(at<name.size()&&at<9&&name[at]>=L'0'&&name[at]<=L'9'){core=core*10+(name[at]-L'0');++at;}
 if(at==5)return false;
 const auto rest=name.substr(at);
 part=rest==L" load"?0:rest==L" clock"?1:rest==L" temperature"?2:-1;
 return part>=0;
}
template<class Pick> std::vector<ViewRow> viewRows(const Board& b,Pick pickGroup,bool temperaturesOnly,const std::set<std::wstring>& openCores,const std::set<std::wstring>& folded={}){
 std::vector<ViewRow> v;const auto& rows=b.rows();const auto& groups=b.groups();
 for(std::size_t g=0;g<groups.size();++g){
  if(!pickGroup(groups[g]))continue;
  const auto header=v.size();v.push_back({RowType::Header,g});
  std::map<int,ViewRow> cores;
  for(std::size_t i=0;i<rows.size();++i){
   if(rows[i].group!=groups[g]||(temperaturesOnly&&rows[i].kind!=Kind::Temperature))continue;
   int core=0,part=0;
   if(!temperaturesOnly&&corePart(rows[i].name,core,part)){
    auto& c=cores[core];c.type=RowType::Core;c.index=g;c.core=core;(part==0?c.load:part==1?c.clock:c.temperature)=i;continue;
   }
   v.push_back({RowType::Sensor,i});
  }
  if(!cores.empty()){
   ViewRow fold{RowType::Cores,g};fold.cores=cores.size();v.push_back(fold);
   if(openCores.count(groups[g]))for(const auto& c:cores)v.push_back(c.second);
  }
  if(v.size()==header+1)v.pop_back();
  else if(folded.count(groups[g]))v.resize(header+1);
 }
 return v;
}
// The series a combined row shows in its number and trend columns: the load, else the clock, else the temperature.
inline const Series* primary(const Board& b,const ViewRow& r){
 const auto& rows=b.rows();
 if(r.type==RowType::Sensor)return r.index<rows.size()?&rows[r.index]:nullptr;
 if(r.type!=RowType::Core)return nullptr;
 for(auto i:{r.load,r.clock,r.temperature})if(i<rows.size())return &rows[i];
 return nullptr;
}

// A row per current reading keeps columns stable as sensors appear and disappear.
inline std::wstring csvField(const std::wstring& v){if(v.find_first_of(L",\"\r\n")==std::wstring::npos)return v;std::wstring o=L"\"";for(auto c:v){if(c==L'"')o+=L'"';o+=c;}return o+L"\"";}
struct Log {
 std::wstring start(const Board&)const{return L"Time,Device,Sensor,Value,Unit\r\n";}
 std::wstring line(const Board& b,const std::wstring& time)const{
  const auto stamp=csvField(time);std::wstring out;
  for(const auto& s:b.rows()){
   if(!s.fresh)continue;
   const auto value=s.kind==Kind::Bytes?number(s.last/1e9,2):
    s.kind==Kind::Throughput?number(s.last/1e6,2):
    s.kind==Kind::Flag?std::wstring(s.last>=0.5?L"1":L"0"):
    number(s.last,s.kind==Kind::Voltage?3:s.kind==Kind::Power||s.kind==Kind::Rate||s.kind==Kind::Energy?2:1);
   const std::wstring units=s.kind==Kind::Temperature?L"C":unit(s.kind);
   out+=stamp+L","+csvField(s.group)+L","+csvField(s.name)+L","+value+L","+units+L"\r\n";
  }
  return out;
 }
};

// The report: each device with its sensors' now / min / max / average, flagged when past a limit; then what is missing.
inline std::wstring report(const Board& b,const std::vector<std::wstring>& missing,const std::wstring& stamp,const std::wstring& computer,double seconds){
 std::wstring o=L"Waymark WaySense report\r\n"+stamp+L" · "+computer+L"\r\nWatched for "+number(seconds/60.0,seconds<600?1:0)+L" minutes\r\n";
 for(const auto& g:b.groups()){
  o+=L"\r\n"+g+L"\r\n";
  for(const auto& s:b.rows()){if(s.group!=g)continue;const int l=waysense::level(s.limit,s.high>s.last&&!s.limit.low?s.high:s.last);
   if(s.kind==Kind::Flag){o+=L"  "+s.name+L": "+(s.fresh?format(s.kind,s.last):std::wstring(L"not read now"))+L"  ("+flagHistory(s)+L")\r\n";continue;}
   o+=L"  "+s.name+L": "+(s.fresh?format(s.kind,s.last):std::wstring(L"not read now"))+L"  (min "+format(s.kind,s.low)+L", max "+format(s.kind,s.high)+L", average "+format(s.kind,s.average())+L")"+(l==3?L"  ** over the limit":l==2?L"  * high":L"")+L"\r\n";}
 }
 if(!b.events().empty()){o+=L"\r\nSession events\r\n";for(const auto& e:b.events())o+=L"  "+e.time+L"  "+e.description+L"\r\n";}
 if(!missing.empty()){o+=L"\r\nNot shown\r\n";for(const auto& m:missing)o+=L"  "+m+L"\r\n";}
 return o;
}
// Limits used by the sources.
inline Limit cpuLimit(int tjMax){return tjMax>0?Limit{static_cast<double>(tjMax-15),static_cast<double>(tjMax-5)}:Limit{85.0,95.0};}
inline const Limit GpuTemperature{83.0,90.0},NvmeTemperature{65.0,75.0},AtaTemperature{55.0,65.0},ZoneTemperature{85.0,95.0},BatteryHealth{80.0,60.0,true},LifeUsed{80.0,100.0},Throttle{0.5,0.5};
}
