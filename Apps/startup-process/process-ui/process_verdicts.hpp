#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cwctype>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>
// Plain-language findings for one process, from its recorded history and its file's trust. Each rule needs enough
// history to be fair (a process seen for one minute is never "busy for 10 minutes"), and unread values never count.
namespace processes_ui::verdicts {
// memory is the working set in MB; handles, gdi and user are object counts and privateMB the private bytes in MB (-1 unread).
struct Series {std::deque<std::uint64_t> at,cadence;std::deque<float> cpu,memory,io,handles,gdi,user,privateMB;};
enum class Signed {Unknown,Signed,Unsigned,Invalid,Waymark};
struct Trust {Signed state=Signed::Unknown;std::wstring publisher;};
struct Finding {int level=2;std::wstring tag,reason;};
inline std::wstring publisherLabel(const Trust& trust){
 switch(trust.state){
 case Signed::Signed:return trust.publisher.empty()?L"✓ Signed":L"✓ "+trust.publisher;
 case Signed::Waymark:return L"Verified runtime";
 case Signed::Unsigned:return L"Unsigned";
 case Signed::Invalid:return L"Signature invalid";
 default:return L"—";
 }
}
struct StatusChip {
 std::wstring tag;
 int level=0;
 std::size_t count=0;
 void add(const Finding& finding){
  ++count;
  if(tag.empty()||finding.tag==L"Not responding"||(tag!=L"Not responding"&&finding.level>level)){
   tag=finding.tag;level=finding.level;
  }
 }
 std::wstring label()const{return tag+(count>1?L" +"+std::to_wstring(count-1):L"");}
};
inline std::wstring memoryLabel(double bytes){
 wchar_t text[32]{};
 if(bytes>=1073741824.0)swprintf_s(text,L"%.1f GB",bytes/1073741824.0);
 else swprintf_s(text,L"%.0f MB",bytes/1048576.0);
 return text;
}
inline std::wstring attentionLabel(std::size_t count){return std::to_wstring(count)+(count==1?L" process needs attention":L" processes need attention");}
inline std::wstring groupSummary(const wchar_t* name,std::size_t count,std::optional<std::uint64_t> memory,std::size_t attention){
 return std::wstring(name)+L" · "+std::to_wstring(count)+L" · "+(memory?memoryLabel(static_cast<double>(*memory)):L"—")+
  L" · "+std::to_wstring(attention)+(attention==1?L" needs attention":L" need attention");
}
inline constexpr std::uint64_t Minute=60000;
inline std::wstring lower(std::wstring text){for(auto& c:text)c=static_cast<wchar_t>(std::towlower(c));return text;}
inline std::wstring number(double value){wchar_t t[32];swprintf_s(t,L"%.0f",value);return t;}
// Two scheduled intervals allow normal refresh jitter. A longer gap supplies no evidence.
inline std::uint64_t gapLimit(std::uint64_t cadence){return 2*(std::max<std::uint64_t>)(500,cadence);}
inline std::size_t since(const std::deque<std::uint64_t>& at,std::uint64_t end,std::uint64_t span){
 return static_cast<std::size_t>(std::lower_bound(at.begin(),at.end(),end-(std::min)(end,span))-at.begin());
}
inline double peak(const std::deque<std::uint64_t>& at,const std::deque<float>& values,std::uint64_t end,double floor){
 if(at.size()!=values.size())return floor;
 for(std::size_t i=since(at,end,Minute);i<at.size()&&at[i]<=end;++i)floor=(std::max)(floor,static_cast<double>(values[i]));
 return floor;
}
struct Window {
 double mean=0.0,covered=0.0,rising=0.0;
 float first=-1.f,last=-1.f,low=-1.f,high=-1.f;
 std::uint64_t observed=0;
 std::array<double,3> thirds{};
 bool populated=false;
};
inline Window window(const std::deque<std::uint64_t>& at,const std::deque<float>& values,std::uint64_t span,std::uint64_t cadence=1000,const std::deque<std::uint64_t>* recordedCadence=nullptr){
 Window w;
 if(at.size()<2||values.size()!=at.size()||at.back()<=at.front()||at.back()-at.front()<span*9/10)return w;
 const auto end=at.back(),from=end-(std::min)(end,span);const bool hasCadence=recordedCadence&&recordedCadence->size()==at.size();
 const auto first=since(at,end,span);double sum=0.0;std::uint64_t rising=0;
 std::array<std::uint64_t,3> thirdTime{};
 for(std::size_t i=(std::max<std::size_t>)(1,first);i<at.size();++i){
  if(at[i]<=at[i-1]||at[i]-at[i-1]>gapLimit(hasCadence?(*recordedCadence)[i]:cadence)||values[i]<0.f||values[i-1]<0.f)continue;
  const auto left=(std::max)(from,at[i-1]),right=at[i];if(right<=left)continue;
  const auto elapsed=right-left;
  if(w.first<0.f){w.first=values[i-1];w.low=w.high=w.first;}
  w.last=values[i];w.low=(std::min)(w.low,(std::min)(values[i-1],values[i]));w.high=(std::max)(w.high,(std::max)(values[i-1],values[i]));
  w.observed+=elapsed;sum+=values[i]*static_cast<double>(elapsed);
  if(values[i]>=values[i-1])rising+=elapsed;
  for(std::size_t j=0;j<w.thirds.size();++j){
   const auto lo=(std::max)(left,from+span*j/3),hi=(std::min)(right,from+span*(j+1)/3);
   if(hi>lo){thirdTime[j]+=hi-lo;w.thirds[j]+=values[i]*static_cast<double>(hi-lo);}
  }
 }
 if(!w.observed)return w;
 w.mean=sum/static_cast<double>(w.observed);
 w.covered=static_cast<double>(w.observed)/static_cast<double>(span);
 w.rising=static_cast<double>(rising)/static_cast<double>(w.observed);
 w.populated=true;for(std::size_t i=0;i<w.thirds.size();++i){
  if(thirdTime[i]<span/5)w.populated=false;
  if(thirdTime[i])w.thirds[i]/=static_cast<double>(thirdTime[i]);
 }
 return w;
}
inline std::wstring coverage(const Window& w,std::uint64_t span){
 return L" ("+number(static_cast<double>(w.observed)/1000.0)+L" s observed of "+std::to_wstring(span/1000)+L" s)";
}
inline std::wstring folder(const std::wstring& path){const auto slash=path.find_last_of(L'\\');return slash==std::wstring::npos?path:path.substr(0,slash);}
// Use the first two folder names, without the executable or the drive of a drive-qualified path.
inline std::wstring pathLabel(const std::wstring& path){
 constexpr auto separators=L"\\/";
 const auto end=path.find_last_of(separators);
 if(end==std::wstring::npos||end+1==path.size())return {};
 const auto start=path.find_first_not_of(separators,path.size()>1&&path[1]==L':'?2:0);
 if(start>=end)return path.size()>1&&path[1]==L':'?path.substr(0,end+1):L"";
 const auto first=path.find_first_of(separators,start);
 if(first>=end)return path.substr(start,end-start);
 const auto second=path.find_first_not_of(separators,first);
 if(second>=end)return path.substr(start,first-start);
 const auto rest=path.find_first_of(separators,second);
 return path.substr(start,first-start)+L" › "+path.substr(second,(std::min)(end,rest)-second);
}
inline std::wstring oddPlace(const std::wstring& path){const auto p=lower(path);
 if(p.find(L"\\appdata\\local\\temp\\")!=std::wstring::npos||p.find(L"\\windows\\temp\\")!=std::wstring::npos)return L"Temp";
 if(p.find(L"\\downloads\\")!=std::wstring::npos)return L"Downloads";if(p.find(L"\\users\\public\\")!=std::wstring::npos)return L"Public";
 if(p.find(L"\\appdata\\")!=std::wstring::npos)return L"AppData";return {};}
inline std::size_t distance(const std::wstring& a,const std::wstring& b){std::vector<std::size_t> row(b.size()+1);for(std::size_t j=0;j<=b.size();++j)row[j]=j;
 for(std::size_t i=1;i<=a.size();++i){std::size_t diagonal=row[0];row[0]=i;for(std::size_t j=1;j<=b.size();++j){const auto up=row[j];row[j]=(std::min)({row[j]+1,row[j-1]+1,diagonal+(a[i-1]==b[j-1]?0u:1u)});diagonal=up;}}return row[b.size()];}
// Windows process names that malware copies, and where the real ones live.
struct SystemName {const wchar_t* name;bool windowsFolder;};
inline constexpr SystemName systemNames[]={{L"svchost.exe",false},{L"lsass.exe",false},{L"csrss.exe",false},{L"winlogon.exe",false},{L"services.exe",false},{L"smss.exe",false},{L"wininit.exe",false},{L"spoolsv.exe",false},{L"taskhostw.exe",false},{L"conhost.exe",false},{L"rundll32.exe",false},{L"dllhost.exe",false},{L"dwm.exe",false},{L"explorer.exe",true}};
inline bool systemFolder(const std::wstring& lowerPath,bool windowsFolder){
 const auto dir=folder(lowerPath);if(dir.size()>=19&&(dir.compare(dir.size()-17,17,L"\\windows\\system32")==0||dir.compare(dir.size()-17,17,L"\\windows\\syswow64")==0))return true;
 return windowsFolder&&dir.size()>=8&&dir.compare(dir.size()-8,8,L"\\windows")==0;}
// Short CPU bursts on a steady rhythm in the last 5 minutes: four or more bursts, each 20% CPU or more and three times the
// process's usual CPU, high for under a third of the time, with gaps within 10% (at least a second) of the typical gap of 3 s or
// more. Bursts like these cause brief stutter. period is in milliseconds; count 0 means no rhythm.
struct Rhythm {std::size_t count=0;std::uint64_t period=0;};
inline Rhythm rhythm(const Series& s,std::size_t first,std::size_t after){
 Rhythm result;
 if(after-first<20)return result;
 std::vector<float> values(s.cpu.begin()+static_cast<std::ptrdiff_t>(first),s.cpu.begin()+static_cast<std::ptrdiff_t>(after));
 auto median=values.begin()+static_cast<std::ptrdiff_t>(values.size()/2);
 std::nth_element(values.begin(),median,values.end());
 const double threshold=(std::max)(20.0,3.0*(*median));
 std::vector<std::uint64_t> starts;
 std::uint64_t high=0;bool inside=s.cpu[first]>=threshold;
 for(std::size_t i=first+1;i<after;++i){
  const bool up=s.cpu[i]>=threshold;
  if(up){high+=s.at[i]-s.at[i-1];if(!inside)starts.push_back(s.at[i]);}
  inside=up;
 }
 if(starts.size()<4||high*3>s.at[after-1]-s.at[first])return result;
 std::vector<std::uint64_t> gaps;for(std::size_t i=1;i<starts.size();++i)gaps.push_back(starts[i]-starts[i-1]);
 auto order=gaps;std::sort(order.begin(),order.end());const auto typical=order[order.size()/2];
 if(typical<3000)return result;
 const double slack=(std::max)(1000.0,typical*0.1);
 for(auto g:gaps)if(std::fabs(static_cast<double>(g)-static_cast<double>(typical))>slack)return result;
 return {starts.size(),typical};
}
inline Rhythm bursts(const Series& s,std::uint64_t cadence=1000){
 Rhythm result;
 if(s.at.size()<20||s.cpu.size()!=s.at.size())return result;
 const auto from=since(s.at,s.at.back(),5*Minute);
 auto first=from;const bool recorded=s.cadence.size()==s.at.size();
 for(std::size_t i=from;i<s.at.size();++i){
  const bool known=s.cpu[i]>=0.f;
  const bool gap=i>first&&(s.at[i]<=s.at[i-1]||s.at[i]-s.at[i-1]>gapLimit(recorded?s.cadence[i]:cadence));
  if(known&&!gap)continue;
  const auto candidate=rhythm(s,first,i);if(candidate.count>result.count)result=candidate;
  first=known?i:i+1;
 }
 const auto candidate=rhythm(s,first,s.at.size());
 return candidate.count>result.count?candidate:result;
}
// What the window knows beyond the history: the PC's CPU cores, how many times the program started in the last 10 minutes
// while none of it was running, its open and listening connections, and its GPU use over the last minute (-1: unknown).
// Not-responding spans of one process: the first and last sample at which Windows marked one of its visible windows hung
// (Windows does so after about 5 s without an answer). Samples further apart than `gap` start a new span; spans that ended
// more than 10 minutes ago are dropped.
struct Hangs {
 std::deque<std::pair<std::uint64_t,std::uint64_t>> spans;bool open=false;
 void add(std::uint64_t now,bool hung,std::uint64_t gap){
  if(hung){if(open&&now>=spans.back().second&&now-spans.back().second<=gap)spans.back().second=now;else{spans.push_back({now,now});open=true;}}else open=false;
  while(!spans.empty()&&now>spans.front().second&&now-spans.front().second>10*Minute)spans.pop_front();
 }
};
inline constexpr std::uint64_t HungAfter=5000; // Windows' own wait before it calls a window not responding
// Crash history from the Windows Application log over the last CrashDays days: crashes ("Application Error" 1000, with the
// module it crashed in most often) and closes after it stopped responding ("Application Hang" 1002).
inline constexpr int CrashDays=7;
// One program's line in the report's crash section, e.g. "2 crashes (most often in ntdll.dll), closed once after it stopped responding".
inline std::wstring crashSummary(int crashes,const std::wstring& module,int hangs){
 std::wstring parts=crashes?std::to_wstring(crashes)+(crashes==1?L" crash":L" crashes")+(module.empty()?std::wstring():(crashes==1?L" (in ":L" (most often in ")+module+L")"):std::wstring();
 if(hangs)parts+=(parts.empty()?L"closed ":L", closed ")+(hangs==1?std::wstring(L"once"):std::to_wstring(hangs)+L" times")+L" after it stopped responding";
 return parts;
}
struct Context {unsigned cores=0;std::size_t starts=0;int connections=-1,listening=0;double gpu=-1.0;std::uint64_t cadence=1000;Hangs hangs;int crashes=0,closedHung=0;std::wstring crashModule;std::uint32_t pid=0;};
// Growth that kept going across the window: enough coverage, a large enough rise (absolute and relative), rising most of the
// time and in each third.
inline bool growing(const Window& w,double minimum,double ratio){
 const double growth=w.last-w.first,step=growth*0.15;const auto& m=w.thirds;
 return w.covered>=0.8&&w.populated&&w.first>0.f&&growth>=minimum&&growth>=ratio*w.first&&w.rising>=0.7&&m[1]-m[0]>=step&&m[2]-m[1]>=step;
}
inline float latest(const std::deque<float>& values){return values.empty()?-1.f:values.back();}
inline std::vector<Finding> assess(const Series& s,const Trust& trust,const std::wstring& path,const std::wstring& name,const Context& context={}){
 std::vector<Finding> out;
 const auto cpu=window(s.at,s.cpu,5*Minute,context.cadence,&s.cadence);const double core=context.cores>=4?100.0/context.cores:0.0;
 if(core>0.0&&cpu.covered>=0.8&&cpu.mean>=0.8*core&&cpu.low>=0.5*core&&cpu.high<=1.3*core)
  out.push_back({2,L"One core equivalent",L"CPU use was equivalent to about one logical core during the observed intervals"+coverage(cpu,5*Minute)});
 else if(cpu.covered>=0.8&&cpu.mean>=25.0)
  out.push_back({cpu.mean>=60.0?3:2,L"High CPU",L"CPU averaged about "+number(cpu.mean)+L"% during the observed intervals"+coverage(cpu,5*Minute)});
 if(const auto r=bursts(s,context.cadence);r.count)
  out.push_back({2,L"CPU bursts",L"Observed CPU bursts about every "+number(static_cast<double>(r.period)/1000.0)+L" s ("+std::to_wstring(r.count)+L" in the last five minutes)"});
 if(context.starts>=3)out.push_back({2,L"Repeated starts",L"Observed "+std::to_wstring(context.starts)+L" starts in 10 minutes after no copy was seen running. The reason is unknown."});
 if(context.connections>=150)out.push_back({2,L"Many connections",L"Has "+std::to_wstring(context.connections)+L" recorded established TCP connections"});
 const auto memory=window(s.at,s.memory,10*Minute,context.cadence,&s.cadence);const double growth=memory.last-memory.first;
 const bool workingSetRose=memory.covered>=0.8&&memory.populated&&memory.first>0.f&&growth>=100.0&&growth>=0.25*memory.first;
 if(workingSetRose){
  const auto& m=memory.thirds;const double step=growth*0.15;
  if(memory.rising>=0.7&&m[1]-m[0]>=step&&m[2]-m[1]>=step)
   out.push_back({2,L"Memory growing",L"The working set grew by "+number(growth)+L" MB across the observation window"+coverage(memory,10*Minute)+L". Check for continued growth under the same workload."});
  else if(std::fabs(m[1]-memory.last)<=step&&std::fabs(m[2]-memory.last)<=step&&std::fabs(m[2]-m[1])<=step)
   out.push_back({2,L"Memory rose then levelled off",L"The working set rose by "+number(growth)+L" MB and levelled off during the observed window"+coverage(memory,10*Minute)});
 }
 // Leaks the working set hides: Windows trims the working set, so private bytes, handles and GDI/USER objects are watched too.
 if(const auto priv=window(s.at,s.privateMB,10*Minute,context.cadence,&s.cadence);!workingSetRose&&growing(priv,200.0,0.25))
  out.push_back({2,L"Private memory growing",L"Private memory grew by "+number(priv.last-priv.first)+L" MB"+coverage(priv,10*Minute)+L" while the working set did not: Windows is trimming it, so Task Manager's memory column hides the growth"});
 if(context.pid==4){
  if(latest(s.handles)>=200000.f){
   auto count=number(latest(s.handles));
   for(auto i=count.size();i>3;){i-=3;count.insert(i,1,L',');}
   out.push_back({3,L"Kernel handle count",
    L"Windows kernel holds "+count+L" handles. A driver is probably leaking handles. Restart Windows, and if it comes back, check recently installed drivers."});
  }
 }else if(latest(s.handles)>=50000.f)out.push_back({3,L"Very many handles",L"Holds "+number(latest(s.handles))+L" handles; programs this high usually leak them and slow Windows down"});
 else if(const auto handles=window(s.at,s.handles,10*Minute,context.cadence,&s.cadence);growing(handles,2000.0,0.5))
  out.push_back({2,L"Handles growing",L"Handles grew from "+number(handles.first)+L" to "+number(handles.last)+coverage(handles,10*Minute)+L", a likely handle leak"});
 const float gdiNow=latest(s.gdi),userNow=latest(s.user);
 if(gdiNow>=8000.f||userNow>=8000.f){const bool gdi=gdiNow>=userNow;
  out.push_back({3,gdi?L"Near the GDI limit":L"Near the USER limit",L"Uses "+number(gdi?gdiNow:userNow)+(gdi?L" GDI objects":L" USER objects")+L"; at Windows' limit of 10,000 its windows stop drawing or it crashes"});}
 else for(int kind=0;kind<2;++kind){const auto w=window(s.at,kind?s.user:s.gdi,10*Minute,context.cadence,&s.cadence);
  if(growing(w,500.0,0.25)){out.push_back({2,kind?L"USER objects growing":L"GDI objects growing",(kind?L"USER objects grew from ":L"GDI objects grew from ")+number(w.first)+L" to "+number(w.last)+coverage(w,10*Minute)+L"; at 10,000 its windows stop drawing"});break;}}
 // Not responding: Windows marks a window hung after about 5 s, so each span lasted at least that much longer than observed.
 if(!context.hangs.spans.empty()){
  const auto& h=context.hangs;std::uint64_t longest=0;for(const auto& span:h.spans)longest=(std::max)(longest,span.second-span.first+HungAfter);
  const bool now=h.open&&!s.at.empty()&&h.spans.back().second==s.at.back();
  if(now)out.push_back({3,L"Not responding",L"Its window has not responded for at least "+number(static_cast<double>(h.spans.back().second-h.spans.back().first+HungAfter)/1000.0)+L" s"});
  if(h.spans.size()>=2)out.push_back({2,L"Stopped responding",L"Stopped responding "+std::to_wstring(h.spans.size())+L" times in 10 minutes (longest at least "+number(static_cast<double>(longest)/1000.0)+L" s)"});
 }
 if(context.crashes>=2)out.push_back({context.crashes>=5?3:2,L"Crashed recently",L"Windows recorded "+std::to_wstring(context.crashes)+L" crashes of this program in the last "+std::to_wstring(CrashDays)+L" days"+(context.crashModule.empty()?std::wstring():L", most often in "+context.crashModule)});
 if(context.closedHung>=2)out.push_back({2,L"Closed while hung",L"Windows closed it "+std::to_wstring(context.closedHung)+L" times in the last "+std::to_wstring(CrashDays)+L" days after it stopped responding"});
 const auto io=window(s.at,s.io,10*Minute,context.cadence,&s.cadence);if(io.covered>=0.8&&io.mean>=5.0*1000000.0)
  out.push_back({2,L"Busy I/O",L"Disk and device I/O averaged about "+number(io.mean/1000000.0)+L" MB/s during the observed intervals"+coverage(io,10*Minute)});
 if(!path.empty()&&trust.state!=Signed::Waymark){
  const auto lowerPath=lower(path),lowerName=lower(name),place=oddPlace(path);
  if(trust.state==Signed::Invalid)out.push_back({3,L"Bad signature",L"The program's signature does not verify: "+path});
  else if(trust.state==Signed::Unsigned&&!place.empty())out.push_back({2,L"Unsigned · "+place,L"Unsigned program running from "+place+L": "+folder(path)});
  const bool untrusted=trust.state==Signed::Unsigned||trust.state==Signed::Invalid;
  if(untrusted&&context.listening>0)out.push_back({2,L"Unsigned · listening",L"Unsigned program waiting for incoming network connections ("+std::to_wstring(context.listening)+(context.listening==1?L" port)":L" ports)")});
  if(untrusted&&context.gpu>=50.0)out.push_back({3,L"Unsigned · GPU busy",L"Unsigned program averaged about "+number(context.gpu)+L"% GPU use during the observed intervals"});
  for(const auto& system:systemNames){const std::wstring real=system.name;
   if(lowerName==real){if(!systemFolder(lowerPath,system.windowsFolder))out.push_back({3,L"Look-alike",L"Named like the Windows process "+real+L" but runs from "+folder(path)});break;}
   if(trust.state!=Signed::Signed&&lowerName.size()>=5&&distance(lowerName,real)==1){out.push_back({3,L"Look-alike",L"Name looks like the Windows process "+real+L" ("+name+L")"});break;}}
 }
 std::stable_sort(out.begin(),out.end(),[](const Finding& a,const Finding& b){return a.level>b.level;});return out;
}
// The whole PC over the last two minutes: memory and commit in % of their totals, pages read from the pagefile per second,
// disk busy % and the average disk transfer in ms (-1 unread). `kind` says which programs to name: 1 memory, 2 disk.
struct Pc {std::deque<std::uint64_t> at,cadence;std::deque<float> memory,commit,pagesIn,diskBusy,diskMs;};
struct PcFinding {Finding finding;int kind=0;};
inline std::vector<PcFinding> assessPc(const Pc& pc,std::uint64_t cadence=1000){
 std::vector<PcFinding> out;constexpr auto span=2*Minute;
 const auto w=[&](const std::deque<float>& values){return window(pc.at,values,span,cadence,&pc.cadence);};
 const auto memory=w(pc.memory),commit=w(pc.commit),pages=w(pc.pagesIn),busy=w(pc.diskBusy),ms=w(pc.diskMs);
 const auto seen=[](const Window& v){return v.covered>=0.8;};
 if(seen(memory)&&seen(pages)&&memory.mean>=90.0&&pages.mean>=1000.0)
  out.push_back({{3,L"Short of memory",L"Memory averaged "+number(memory.mean)+L"% used and Windows read about "+number(pages.mean)+L" pages a second from the pagefile"+coverage(memory,span)+L", so programs wait for the disk"},1});
 if(seen(commit)&&commit.mean>=90.0)
  out.push_back({{3,L"Near the commit limit",L"Committed memory averaged "+number(commit.mean)+L"% of the limit"+coverage(commit,span)+L"; programs may fail to start or crash when it is reached"},1});
 if(seen(busy)&&seen(ms)&&busy.mean>=90.0&&ms.mean>=50.0)
  out.push_back({{3,L"Disk is the bottleneck",L"The disk was busy "+number(busy.mean)+L"% of the time with transfers taking about "+number(ms.mean)+L" ms"+coverage(busy,span)+L", so everything that reads or writes waits"},2});
 else if(seen(busy)&&busy.mean>=70.0)
  out.push_back({{2,L"Disk often busy",L"The disk was busy "+number(busy.mean)+L"% of the time"+coverage(busy,span)},2});
 std::stable_sort(out.begin(),out.end(),[](const PcFinding& a,const PcFinding& b){return a.finding.level>b.finding.level;});return out;
}
}
