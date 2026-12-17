#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include "native_ui.hpp"
#include <cmath>
#include "controller.hpp"
#include "layout.hpp"
#include "process_extras.hpp"
#include "process_groups.hpp"
#include "bench_log.hpp"
#include "atomic_text_save.hpp"
#include "report_privacy.hpp"
#include "home_tool_route.hpp"
#include <condition_variable>
#include <mutex>
#include <set>
#include <thread>
namespace processes_ui {
// Optional readers: GPU and network per process, and the trust of a program file. They run on a worker thread.
struct Environment {std::function<bool()> highContrast;std::function<UINT_PTR(HWND)> armTimer;std::function<extras::Reading()> extras;std::function<verdicts::Trust(const std::wstring&)> trust;bool preview=false;};
inline int memoryBarTone(double share){return share>=0.25?3:share>=0.10?2:0;}
enum RowStatus : unsigned {StatusSuspended=1,StatusUnsigned=2,StatusAttention=4,StatusStale=8,StatusExited=16};
inline std::wstring statusLetters(unsigned flags){
 std::wstring result;
 constexpr wchar_t letters[]=L"SUAOE";
 for(unsigned i=0;i<5;++i)if(flags&(1u<<i)){
  if(!result.empty())result+=L' ';
  result+=letters[i];
 }
 return result;
}
// The Crash history panel: the selected program first when it crashed, then the most often (at most 15 lines).
inline std::wstring crashHistoryText(const std::map<std::wstring,extras::Crashes>& crashes,const std::wstring& selected){
 std::vector<std::pair<int,std::wstring>> order;for(const auto& [program,c]:crashes)order.push_back({c.crashes+c.hangs,program});
 std::stable_sort(order.begin(),order.end(),[&](const auto& a,const auto& b){const bool x=a.second==selected,y=b.second==selected;return x!=y?x:a.first>b.first;});
 std::wstring out;std::size_t shown=0;
 for(const auto& [total,program]:order){
  if(shown++==15){out+=L"And "+std::to_wstring(order.size()-15)+L" more programs. Save report lists them all.\n";break;}
  const auto& c=crashes.at(program);out+=program+L": "+verdicts::crashSummary(c.crashes,c.module,c.hangs)+L"\n";
 }
 return out;
}
// The Status column's legend: each letter as the same chip the list draws, with its meaning when the row is wide enough.
// Returns true when the meanings were drawn.
inline bool statusLegend(HDC dc,RECT area,bool focus){
 HBRUSH back=CreateSolidBrush(ui::white);FillRect(dc,&area,back);DeleteObject(back);
 struct Item{const wchar_t* letter;const wchar_t* meaning;int level;};
 constexpr Item items[]={{L"U",L"Unsigned",2},{L"S",L"Suspended",1},{L"O",L"Out of date",2},{L"A",L"Needs attention",3},{L"E",L"Exited",0}};
 const auto old=SelectObject(dc,ui::captionFont);
 const auto measure=[&](const wchar_t* s){SIZE z{};GetTextExtentPoint32W(dc,s,int(wcslen(s)),&z);return int(z.cx);};
 const int gap=ui::d(5),space=ui::d(14);int full=0;
 for(const auto& i:items)full+=measure(i.letter)+ui::d(22)+gap+measure(i.meaning)+space;
 const bool labels=full-space<=area.right-area.left;
 int x=area.left;SetBkMode(dc,TRANSPARENT);
 for(const auto& i:items){
  const RECT chip=ui::chip(dc,RECT{x,area.top,area.right,area.bottom},i.letter,i.level,true);
  x=chip.right+(labels?gap:ui::d(4));if(!labels)continue;
  SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::highContrast?GetSysColor(COLOR_WINDOWTEXT):ui::muted);
  RECT t{x,area.top,area.right,area.bottom};DrawTextW(dc,i.meaning,-1,&t,DT_SINGLELINE|DT_VCENTER|DT_LEFT|DT_NOPREFIX);
  x+=measure(i.meaning)+space;
 }
 if(focus){RECT f{area.left,area.top,(std::min)(LONG(x),area.right),area.bottom};DrawFocusRect(dc,&f);}
 SelectObject(dc,old);return labels;
}
inline std::wstring statusKey(unsigned flags){
 constexpr const wchar_t* meanings[]={L"S · Suspended",L"U · Unsigned",L"A · Needs attention",L"O · Out of date",L"E · Exited"};
 std::wstring result;
 for(unsigned i=0;i<5;++i)if(flags&(1u<<i)){
  if(!result.empty())result+=L"   ";
  result+=meanings[i];
 }
 return result;
}
inline bool followSelection(bool read,int before,int after,int top,int page){
 return read&&after>=0&&before!=after&&before>=top&&before<top+page;
}
inline bool compactRateCard(Control id,bool narrow){
 return narrow&&(id==TabDisk||id==TabNetwork);
}
class Window {
 // Up to 15 minutes of each process (the findings read it; the screen draws the last minute), one point per sample;
 // -1 marks a sample that could not be read. The PC series keep the last minute.
 struct Trace {verdicts::Series series;std::deque<float> gpu;std::uint64_t ioBytes=0,ioAt=0,seen=0;float rate=-1.f;int connections=-1,listening=0;std::vector<unsigned short> ports;std::wstring name,path;bool trusted=false,suspended=false;verdicts::Trust trust;std::vector<verdicts::Finding> findings;verdicts::Hangs hangs;};
 HWND window_=nullptr;std::array<HWND,ControlCount> controls_{};std::unique_ptr<Controller> controller_;Environment environment_;std::function<bool(const std::wstring&)> clipboard_;
 bool updating_=false,contrast_=false;ULONGLONG lastTick_=0;DWORD error_=0;HIMAGELIST rows_=nullptr;HFONT digits_=nullptr;std::map<std::wstring,HICON> icons_;
 Trace kernel_;
 std::optional<Identity> inspect_;
 std::wstring wayLate_;
 HWND cellTip_=nullptr;std::wstring tipText_;
 std::map<Identity,Trace> traces_;std::deque<std::uint64_t> pcAt_,pcNetAt_;std::deque<float> pcCpu_,pcMemory_,pcIo_,pcNet_,pcGpu_;bool gpuRead_=false;int tab_=0;std::vector<std::wstring> actions_;std::wstring message_;ULONGLONG messageUntil_=0;
 std::thread worker_;std::mutex lock_;std::condition_variable wake_;bool stop_=false,readingArrived_=false;extras::Reading reading_;std::map<std::wstring,verdicts::Trust> trusts_;std::vector<std::wstring> pending_;std::set<std::wstring> asked_;std::uint64_t lastSample_=0;double largestIo_=1.0;
 // Programs (by lower-case path) running at the last sample, and when each started while none of it was running (last 10 minutes).
 std::set<std::wstring> alive_;std::map<std::wstring,std::deque<std::uint64_t>> starts_;const unsigned cores_=std::thread::hardware_concurrency();
 // The whole PC over the last few minutes for memory and disk pressure, and what it found (with the programs named).
 verdicts::Pc pc_;std::vector<verdicts::PcFinding> pcFindings_;bool pressureRead_=false;
 // The Application log's crash history by program file name, for the findings and the report.
 bool crashesRead_=false,extrasArrived_=false;std::map<std::wstring,extras::Crashes> crashes_;
 // What the sections of All processes are built from: processes with a visible window, and the services each process hosts.
 std::set<DWORD> windowed_;std::map<DWORD,std::wstring> services_;
 static constexpr int Base=200;static constexpr UINT Timer=1;
 // List columns as shown, and the controller column each one reads (-1: drawn here from the traces or the status).
 static constexpr int source[ColumnCount]={0,1,2,3,-1,-1,-1,4,6};
 struct Look {std::wstring label;int level;unsigned flags;};
 SearchScope findScope()const{
  const auto selected=SendMessageW(controls_[FindScope],CB_GETCURSEL,0,0);
  return selected>=0&&selected<5?static_cast<SearchScope>(selected):SearchScope::Processes;
 }
 void queryChanged(){
  controller_->clearSearch();
  controller_->filter(findScope()==SearchScope::Processes?text(controls_[Filter]):L"");
 }
 static std::wstring text(HWND w){const int n=GetWindowTextLengthW(w);std::wstring out(static_cast<std::size_t>(n)+1,L'\0');GetWindowTextW(w,out.data(),n+1);out.resize(static_cast<std::size_t>(n));return out;}
 static std::wstring size(double bytes){return verdicts::memoryLabel(bytes);}
 static std::wstring rate(double bytes){
  static constexpr const wchar_t* units[]={L"KB/s",L"MB/s",L"GB/s",L"TB/s",L"PB/s",L"EB/s"};
  std::size_t unit=0;double value=bytes/1000.0;
  while(value>=999.95&&unit+1<std::size(units)){value/=1000.0;++unit;}
  wchar_t text[32];swprintf_s(text,L"%.1f %s",value,units[unit]);return text;
 }
 static std::wstring percent(double value){wchar_t t[16];swprintf_s(t,L"%.1f%%",value);return t;}
 static int cpuLevel(double value){return value>=85.0?3:value>=50.0?2:-1;}
 static std::optional<std::uint64_t> memory(const Display& d){if(d.entry.memory.state==Knowledge::Known&&d.entry.memory.value)return d.entry.memory.value->workingSet;return {};}
 template<class... Values> static void trim(std::deque<std::uint64_t>& at,std::uint64_t span,Values&... values){
  while(at.size()>1&&at.back()-at.front()>span){at.pop_front();(values.pop_front(),...);}
 }
 std::uint64_t gap()const{return verdicts::gapLimit(controller_->cadence());}
 double peak(const std::deque<std::uint64_t>& at,const std::deque<float>& q,double floor)const{
  return at.empty()?floor:verdicts::peak(at,q,std::max(lastSample_,at.back()),floor);
 }
 sections::Facts facts(const Display& d)const{sections::Facts f;f.pid=d.entry.pid;f.name=d.entry.snapshotName;if(d.entry.image.state==Knowledge::Known&&d.entry.image.value)f.path=*d.entry.image.value;f.window=windowed_.count(f.pid)>0;f.service=services_.count(f.pid)>0;
  if(const auto* t=trace(d);t&&t->trusted&&t->path==f.path&&t->trust.state==verdicts::Signed::Signed){
   const auto publisher=verdicts::lower(t->trust.publisher);
   f.microsoft=publisher==L"microsoft corporation"||publisher==L"microsoft windows"||publisher==L"microsoft windows publisher"||publisher==L"microsoft";
  }
  return f;}
 // A folded program: the first line of several processes of one program; it shows their sums.
 static bool folded(const Line* l){return l&&l->d&&l->depth==0&&l->members.size()>1;}
 std::wstring groupSummary(const Line& l)const{
  const auto attention=std::count_if(l.members.begin(),l.members.end(),[this](const Display* member){return needsAttention(*member);});
  return verdicts::groupSummary(sections::name(static_cast<sections::Group>(l.group)),l.members.size(),l.memory,static_cast<std::size_t>(attention));
 }
 std::optional<double> ioSum(const Line& l)const{std::optional<double> sum;for(const auto* d:l.members)if(const auto* t=trace(*d);t&&t->rate>=0.f)sum=sum.value_or(0.0)+t->rate;return sum;}
 bool needsAttention(const Display& d)const{  const auto* t=trace(d);return t&&!d.exited&&!d.stale&&!t->findings.empty();
 }
 const Trace* trace(const Display& d)const{if(d.entry.pid==4&&(d.entry.identity.state!=Knowledge::Known||!d.entry.identity.value))return &kernel_;if(d.entry.identity.state!=Knowledge::Known||!d.entry.identity.value)return nullptr;const auto found=traces_.find(*d.entry.identity.value);return found==traces_.end()?nullptr:&found->second;}
 void addStatus(verdicts::StatusChip& chip,unsigned& flags,const Display& d)const{
  if(d.exited)flags|=StatusExited;
  if(d.stale)flags|=StatusStale;
  if(d.exited||d.stale)return;
  if(const auto* t=trace(d)){
   if(t->trust.state==verdicts::Signed::Unsigned)flags|=StatusUnsigned;
   if(t->suspended){flags|=StatusSuspended;chip.add({2,L"Suspended",L""});}
   if(!t->findings.empty())flags|=StatusAttention;
   for(const auto& finding:t->findings)chip.add(finding);
  }
 }
 Look rowLook(const Display& d,const Line* line=nullptr)const{
  verdicts::StatusChip chip;
  unsigned flags=0;
  if(folded(line))for(const auto* member:line->members)addStatus(chip,flags,*member);
  else addStatus(chip,flags,d);
  std::wstring label=chip.label();
  const auto add=[&](const wchar_t* name){if(!label.empty())label+=L" · ";label+=name;};
  if(flags&StatusSuspended&&chip.tag!=L"Suspended")add(L"Suspended");
  if(flags&StatusUnsigned&&chip.tag.rfind(L"Unsigned",0)!=0)add(L"Unsigned");
  if(flags&StatusAttention)add(L"Needs attention");
  if(flags&StatusStale)add(L"Out of date");
  if(flags&StatusExited)add(L"Exited");
  return {label,(std::max)(chip.level,(flags&StatusStale)?2:0),flags};
 }
 void work(){
  ULONGLONG last=0;std::unique_lock<std::mutex> guard(lock_);
  while(!stop_){std::vector<std::wstring> paths;paths.swap(pending_);guard.unlock();extras::Reading reading;bool fresh=false;std::vector<std::pair<std::wstring,verdicts::Trust>> done;
   try{if(environment_.extras&&GetTickCount64()-last>=900){reading=environment_.extras();fresh=true;last=GetTickCount64();}}catch(...){}
   for(const auto& p:paths){
    if(stopping())break;
    verdicts::Trust trust;
    try{trust=environment_.trust(p);}catch(...){}
    done.emplace_back(verdicts::lower(p),std::move(trust));
   }
   guard.lock();if(fresh){reading_=std::move(reading);readingArrived_=true;}for(auto& d:done)trusts_[d.first]=d.second;wake_.wait_for(guard,std::chrono::milliseconds(1000),[&]{return stop_||!pending_.empty();});}
 }
 bool stopping(){std::lock_guard<std::mutex> guard(lock_);return stop_;}
 void signalStop(){{std::lock_guard<std::mutex> guard(lock_);stop_=true;}wake_.notify_all();} // later signature lookups do not start; the one in progress finishes
 void stopWorker(){signalStop();if(worker_.joinable())worker_.join();}
 // One point per new sample for every process and for the PC; rates come from the difference between samples.
 bool record(){
  const auto now=controller_->sampledAt();if(!now||now==lastSample_)return false;
  const bool contiguous=lastSample_&&now-lastSample_<=gap();lastSample_=now;double total=0.0;bool any=false;
  // A program counts a start when it runs now but did not at the last sample; the first sample only sets the baseline.
  // Programs in the Windows folder are left out: its helpers (conhost, rundll32, WerFault) start and end all day by design.
  {std::set<std::wstring> alive;controller_->eachRow([&](const Display& d){if(!d.exited&&!d.stale&&d.entry.image.state==Knowledge::Known&&d.entry.image.value&&!d.entry.image.value->empty())alive.insert(verdicts::lower(*d.entry.image.value));});
   if(contiguous)for(const auto& p:alive)if(!alive_.count(p)&&p.find(L":\\windows\\")==std::wstring::npos)starts_[p].push_back(now);
   for(auto i=starts_.begin();i!=starts_.end();){while(!i->second.empty()&&now-i->second.front()>10*verdicts::Minute)i->second.pop_front();if(i->second.empty())i=starts_.erase(i);else ++i;}alive_.swap(alive);}
  extras::Reading reading;std::map<std::wstring,verdicts::Trust> trusts;{std::lock_guard<std::mutex> guard(lock_);reading=reading_;trusts=trusts_;extrasArrived_=readingArrived_;}gpuRead_=reading.gpuRead;bool asked=false;
  if(reading.windowsRead){windowed_.clear();for(const auto& pair:reading.windows)windowed_.insert(pair.first);}if(reading.servicesRead)services_=reading.services;
 
  kernel_.name=L"System";kernel_.findings.clear();
  if(const auto count=reading.counts.find(4);count!=reading.counts.end()){
   verdicts::Series sample;sample.handles={static_cast<float>(count->second.handles)};
   verdicts::Context context;context.pid=4;
   kernel_.findings=verdicts::assess(sample,{},L"",L"System",context);
  }
  double gpu3d=0.0,gpuVideo=0.0,gpuCopy=0.0,gpuOther=0.0;for(const auto& pair:reading.gpu){gpu3d+=pair.second.engine3d;gpuVideo+=pair.second.video;gpuCopy+=pair.second.copy;gpuOther+=pair.second.other;}
  controller_->eachRow([&](const Display& d){
   if(d.exited||d.stale||d.entry.identity.state!=Knowledge::Known||!d.entry.identity.value)return;auto& t=traces_[*d.entry.identity.value];auto& s=t.series;
   s.at.push_back(now);s.cadence.push_back(controller_->cadence());s.cpu.push_back(d.cpu&&contiguous?static_cast<float>(*d.cpu):-1.f);const auto m=memory(d);s.memory.push_back(m?static_cast<float>(static_cast<double>(*m)/1048576.0):-1.f);
   float value=-1.f;if(d.entry.io.state==Knowledge::Known&&d.entry.io.value){const auto bytes=d.entry.io.value->readBytes+d.entry.io.value->writeBytes;if(t.ioAt&&now>t.ioAt&&now-t.ioAt<=gap()&&bytes>=t.ioBytes){value=static_cast<float>(static_cast<double>(bytes-t.ioBytes)*1000.0/static_cast<double>(now-t.ioAt));total+=value;any=true;}t.ioBytes=bytes;t.ioAt=now;}else t.ioAt=0;
   t.rate=value;s.io.push_back(value);const auto g=reading.gpu.find(d.entry.pid);t.gpu.push_back(reading.gpuRead?static_cast<float>(g==reading.gpu.end()?0.0:std::min(100.0,g->second.busiest())):-1.f);
   const auto c=reading.counts.find(d.entry.pid);const extras::Counts counts=c==reading.counts.end()?extras::Counts{}:c->second;
   s.handles.push_back(static_cast<float>(counts.handles));s.gdi.push_back(static_cast<float>(counts.gdi));s.user.push_back(static_cast<float>(counts.user));s.privateMB.push_back(static_cast<float>(counts.privateMB));
   const auto shown=reading.windows.find(d.entry.pid);t.hangs.add(now,reading.windowsRead&&shown!=reading.windows.end()&&shown->second,gap());
   const auto n=reading.net.find(d.entry.pid);t.connections=reading.netRead?(n==reading.net.end()?0:n->second.established):-1;t.listening=n==reading.net.end()?0:n->second.listening;t.ports=n==reading.net.end()?std::vector<unsigned short>{}:n->second.ports;
   trim(s.at,15*verdicts::Minute,s.cadence,s.cpu,s.memory,s.io,t.gpu,s.handles,s.gdi,s.user,s.privateMB);
   t.name=d.entry.snapshotName;t.suspended=reading.suspended.count(d.entry.pid)!=0;
   const auto path=d.entry.image.state==Knowledge::Known&&d.entry.image.value?*d.entry.image.value:std::wstring();
   if(t.path!=path){t.path=path;t.trusted=false;t.trust={};}
   if(!t.path.empty()&&!t.trusted){
    const auto key=verdicts::lower(t.path);const auto found=trusts.find(key);
    if(found!=trusts.end()){t.trust=found->second;t.trusted=true;}
    else if(environment_.trust&&asked_.insert(key).second){std::lock_guard<std::mutex> guard(lock_);pending_.push_back(t.path);asked=true;}
   }
   verdicts::Context context{cores_,0,t.connections,t.listening,-1.0,controller_->cadence()};if(!t.path.empty()){const auto found=starts_.find(verdicts::lower(t.path));if(found!=starts_.end())context.starts=found->second.size();}
   const auto gpu=verdicts::window(s.at,t.gpu,verdicts::Minute,context.cadence,&s.cadence);if(gpu.covered>=0.8)context.gpu=gpu.mean;context.hangs=t.hangs;context.pid=d.entry.pid;
   if(const auto crashed=reading.crashes.find(verdicts::lower(t.path.empty()?t.name:t.path.substr(t.path.find_last_of(L"\\/")+1)));crashed!=reading.crashes.end()){context.crashes=crashed->second.crashes;context.closedHung=crashed->second.hangs;context.crashModule=crashed->second.module;}
   t.findings=verdicts::assess(s,t.trust,t.trusted?t.path:std::wstring(),t.name,context);t.seen=now;});
  if(asked)wake_.notify_one();
  for(auto i=traces_.begin();i!=traces_.end();)if(now-i->second.seen>120000)i=traces_.erase(i);else ++i;
  pcAt_.push_back(now);
  pcGpu_.push_back(reading.gpuRead?static_cast<float>(std::min(100.0,std::max({gpu3d,gpuVideo,gpuCopy,gpuOther}))):-1.f);
  const auto& system=controller_->system();pcCpu_.push_back(contiguous&&Controller::known(system.cpu)?static_cast<float>(*system.cpu.value):-1.f);
  const bool memoryKnown=Controller::known(system.physicalUsed)&&Controller::known(system.physicalTotal)&&*system.physicalTotal.value>0;
  pcMemory_.push_back(memoryKnown?static_cast<float>(100.0*static_cast<double>(*system.physicalUsed.value)/static_cast<double>(*system.physicalTotal.value)):-1.f);
  pcIo_.push_back(any?static_cast<float>(total):-1.f);trim(pcAt_,verdicts::Minute,pcCpu_,pcMemory_,pcIo_,pcGpu_);
  const bool commitKnown=Controller::known(system.commitUsed)&&Controller::known(system.commitLimit)&&*system.commitLimit.value>0;
  pc_.at.push_back(now);pc_.cadence.push_back(controller_->cadence());pc_.memory.push_back(pcMemory_.back());
  pc_.commit.push_back(commitKnown?static_cast<float>(100.0*static_cast<double>(*system.commitUsed.value)/static_cast<double>(*system.commitLimit.value)):-1.f);
  pc_.pagesIn.push_back(static_cast<float>(reading.pressure.pagesIn));pc_.diskBusy.push_back(static_cast<float>(reading.pressure.diskBusy));pc_.diskMs.push_back(static_cast<float>(reading.pressure.diskMs));
  trim(pc_.at,3*verdicts::Minute,pc_.cadence,pc_.memory,pc_.commit,pc_.pagesIn,pc_.diskBusy,pc_.diskMs);
  pressureRead_=reading.pressure.pagesIn>=0.0||reading.pressure.diskBusy>=0.0;crashesRead_=reading.crashesRead;crashes_=std::move(reading.crashes);pcFindings_=verdicts::assessPc(pc_,controller_->cadence());
  // Name the three programs using the most private memory (memory findings) or the most disk I/O now (disk findings).
  for(auto& f:pcFindings_){std::vector<std::pair<double,std::wstring>> top;
   for(const auto& [id,t]:traces_){if(t.seen!=now)continue;const double v=f.kind==1?static_cast<double>(verdicts::latest(t.series.privateMB)):static_cast<double>(t.rate);if(v>0.0)top.push_back({v,t.name});}
   std::sort(top.begin(),top.end(),[](const auto& a,const auto& b){return a.first>b.first;});
   for(std::size_t i=0;i<top.size()&&i<3;++i)f.finding.reason+=(i?L", ":L". Most: ")+top[i].second+L" ("+(f.kind==1?verdicts::number(top[i].first)+L" MB":rate(top[i].first))+L")";}
  const auto& graphs=controller_->graphs();const auto* point=graphs.empty()?nullptr:&graphs.back();
  const float network=point&&point->at==now&&point->networkRx&&point->networkTx?static_cast<float>(*point->networkRx+*point->networkTx):-1.f;
  const auto netAt=std::max(now,system.network.at);
  if(pcNetAt_.empty()||netAt>pcNetAt_.back()){pcNetAt_.push_back(netAt);pcNet_.push_back(network);trim(pcNetAt_,verdicts::Minute,pcNet_);}
  return true;
 }
 HICON icon(const Display& d){
  if(d.entry.image.state!=Knowledge::Known||!d.entry.image.value||d.entry.image.value->empty())return nullptr;
  const auto& path=*d.entry.image.value;const auto found=icons_.find(path);if(found!=icons_.end())return found->second;if(icons_.size()>=4096)return nullptr;
  SHFILEINFOW info{};HICON h=SHGetFileInfoW(path.c_str(),0,&info,sizeof(info),SHGFI_ICON|SHGFI_LARGEICON)?info.hIcon:nullptr;icons_[path]=h;return h;
 }
 // The process icon, or an app glyph on a soft tile when Windows gives none (no path, access denied, preview data).
 void drawIcon(HDC dc,RECT box,const Display* d,int glyphSize){
  if(HICON h=d?icon(*d):nullptr){const int s=std::min(box.right-box.left,box.bottom-box.top);DrawIconEx(dc,box.left+(box.right-box.left-s)/2,box.top+(box.bottom-box.top-s)/2,h,s,s,0,nullptr,DI_NORMAL);return;}
  ui::roundRect(dc,box,ui::d(glyphSize>14?8:4),ui::tintAccent(),CLR_NONE);ui::glyph(dc,box,0xECAA,ui::accent,glyphSize);
 }
 static void meter(HDC dc,RECT r,double fraction,COLORREF fill,int minimum=0,COLORREF track=CLR_INVALID){
  if(r.right<=r.left||r.bottom<=r.top)return;
  const LONG h=r.bottom-r.top;
  ui::roundRect(dc,r,h/2,track==CLR_INVALID?ui::tintFill():track,CLR_NONE);
  if(fraction<=0.0)return;
  RECT f=r;f.right=f.left+std::min(r.right-r.left,std::max(std::max(h,static_cast<LONG>(minimum)),static_cast<LONG>((r.right-r.left)*std::min(fraction,1.0))));
  ui::roundRect(dc,f,h/2,fill,CLR_NONE);
 }
 static COLORREF strongTone(int level){COLORREF tint,strong;ui::tone(std::max(level,0),tint,strong);return level<0?ui::accent:strong;}
 static COLORREF tintTone(int level){COLORREF tint,strong;ui::tone(std::max(level,0),tint,strong);return level<0?ui::tintAccent():tint;}
 // A smooth ring gauge (GDI+ when present; a plain GDI arc on WinPE without gdiplus.dll).
 static void ring(HDC dc,RECT b,double fraction,COLORREF colour){
  fraction=std::clamp(fraction,0.0,1.0);const int width=ui::d(5),side=std::min(b.right-b.left,b.bottom-b.top)-width;const float x=static_cast<float>(b.left)+width/2.f,y=static_cast<float>(b.top)+width/2.f;auto& g=ui::gdip();
  if(g.ok){void* graphics=nullptr;if(g.FromHDC(dc,&graphics)!=0)return;g.Smoothing(graphics,4);
   const auto stroke=[&](COLORREF c,float start,float sweep){void* path=nullptr;void* pen=nullptr;if(g.CreatePath(0,&path)!=0)return;g.AddArc(path,x,y,static_cast<float>(side),static_cast<float>(side),start,sweep);if(g.Pen(ui::argb(c),static_cast<float>(width),2,&pen)==0){g.DrawPath(graphics,pen,path);g.DeletePen(pen);}g.DeletePath(path);};
   stroke(ui::tintFill(),0.f,360.f);if(fraction>0.0)stroke(colour,-90.f,static_cast<float>(360.0*fraction));g.DeleteGraphics(graphics);return;}
  const int l=static_cast<int>(x),t=static_cast<int>(y),r=l+side,bottom=t+side,cx=(l+r)/2,cy=(t+bottom)/2;auto oldBrush=SelectObject(dc,GetStockObject(NULL_BRUSH));
  HPEN track=CreatePen(PS_SOLID,width,ui::tintFill());auto oldPen=SelectObject(dc,track);Ellipse(dc,l,t,r,bottom);
  if(fraction>0.0){HPEN value=CreatePen(PS_SOLID,width,colour);SelectObject(dc,value);const double end=-1.5707963267948966+fraction*6.283185307179586;SetArcDirection(dc,AD_CLOCKWISE);Arc(dc,l,t,r,bottom,cx,t,cx+static_cast<int>(side*std::cos(end)),cy+static_cast<int>(side*std::sin(end)));SelectObject(dc,track);DeleteObject(value);}
  SelectObject(dc,oldPen);SelectObject(dc,oldBrush);DeleteObject(track);
 }
 // A line over the last minute; unread points break the line. With a fill colour the area under it is tinted.
 void spark(HDC dc,RECT r,const std::deque<std::uint64_t>& at,const std::deque<float>& q,double top,COLORREF colour,COLORREF fill=CLR_INVALID,bool fitHistory=false){
  if(q.empty()||q.size()!=at.size()||top<=0.0||r.right<=r.left||r.bottom<=r.top)return;
  if(peak(at,q,0.0)==0.0)return;
  const auto end=std::max(lastSample_,at.back()),limit=gap();
 const int width=std::max(1,static_cast<int>(r.right-r.left)-1),height=std::max(1,static_cast<int>(r.bottom-r.top)-2),stroke=std::max(1,ui::d(1)+ui::d(1)/2);
  // Anti-aliased through GDI+ when it is present; plain GDI lines on WinPE without gdiplus.dll.
  auto& g=ui::gdip();void* graphics=nullptr;const bool smooth=g.ok&&g.DrawLinesI&&g.FillPolygonI&&g.FromHDC(dc,&graphics)==0;void* gpen=nullptr;void* gbrush=nullptr;
  if(smooth){g.Smoothing(graphics,4);g.Pen(ui::argb(colour),static_cast<float>(stroke),2,&gpen);if(fill!=CLR_INVALID)g.SolidFill(ui::argb(fill),&gbrush);}
  const auto duration=fitHistory?std::clamp(end-at.front(),std::uint64_t(1),verdicts::Minute):verdicts::Minute;
  const auto first=verdicts::since(at,end,duration);std::vector<POINT> run;HPEN pen=smooth?nullptr:CreatePen(PS_SOLID,stroke,colour);HBRUSH brush=smooth||fill==CLR_INVALID?nullptr:CreateSolidBrush(fill);HGDIOBJ oldPen=pen?SelectObject(dc,pen):nullptr;
  const auto flush=[&]{if(run.size()>=2){std::vector<POINT> area=run;area.push_back({run.back().x,r.bottom-1});area.push_back({run.front().x,r.bottom-1});
    if(smooth){if(gbrush)g.FillPolygonI(graphics,gbrush,area.data(),static_cast<int>(area.size()),0);if(gpen)g.DrawLinesI(graphics,gpen,run.data(),static_cast<int>(run.size()));}
    else{if(brush){auto oldBrush=SelectObject(dc,brush);SelectObject(dc,GetStockObject(NULL_PEN));Polygon(dc,area.data(),static_cast<int>(area.size()));SelectObject(dc,pen);SelectObject(dc,oldBrush);}Polyline(dc,run.data(),static_cast<int>(run.size()));}}
   else if(!run.empty())SetPixelV(dc,run.front().x,run.front().y,colour);
   run.clear();};
  for(std::size_t i=first;i<q.size();++i){
   if(i>first&&at[i]-at[i-1]>limit)flush();
   if(q[i]<0.f){flush();continue;}
   const auto x=r.left+width-static_cast<int>((end-at[i])*static_cast<std::uint64_t>(width)/duration);
   run.push_back({x,r.top+1+height-static_cast<int>(std::clamp(q[i]/top,0.0,1.0)*height)});
  }
  flush();if(smooth){if(gpen)g.DeletePen(gpen);if(gbrush)g.DeleteBrush(gbrush);g.DeleteGraphics(graphics);}else{SelectObject(dc,oldPen);DeleteObject(pen);if(brush)DeleteObject(brush);}
 }
 static std::optional<float> latest(const std::deque<float>& q){if(q.empty()||q.back()<0.f)return {};return q.back();}
 HMENU id(Control c)const{return reinterpret_cast<HMENU>(static_cast<INT_PTR>(Base+c));}
 HWND keep(Control c,HWND w){if(!w)throw std::bad_alloc{};controls_[c]=w;return w;}
 HWND child(Control c,const wchar_t* type,const wchar_t* label,DWORD style){
  auto w=keep(c,CreateWindowExW(0,type,label,WS_CHILD|WS_VISIBLE|style,0,0,1,1,window_,id(c),GetModuleHandleW(nullptr),nullptr));
  SendMessageW(w,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),FALSE);return w;
 }
 HWND label(Control c,const wchar_t* value,HFONT font=nullptr){return keep(c,ui::text(window_,value,Base+c,font,SS_CENTERIMAGE|SS_ENDELLIPSIS));}
 HWND button(Control c,const wchar_t* value){return keep(c,ui::button(window_,value,Base+c));}
 HWND dropdown(Control c,const wchar_t* name,std::initializer_list<const wchar_t*> items){
  auto w=child(c,WC_COMBOBOXW,name,WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL);
  for(auto item:items)SendMessageW(w,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(item));
  SendMessageW(w,CB_SETCURSEL,0,0);ui::dropdown(w);return w;
 }
 // High contrast comes from the system unless a test injects it; native_ui then draws the system colours.
 void contrast(){contrast_=environment_.highContrast?environment_.highContrast():ui::highContrast;
  if(contrast_&&!ui::highContrast){ui::highContrast=true;ui::ink=ui::muted=GetSysColor(COLOR_WINDOWTEXT);ui::accent=GetSysColor(COLOR_HIGHLIGHT);ui::ground=ui::white=GetSysColor(COLOR_WINDOW);}
  if(IsWindow(ui::brandControl))ui::symbolSize(ui::brandControl,28);
  for(auto c:{RateCombo,PaneCombo,FindScope})SendMessageW(controls_[c],CB_SETITEMHEIGHT,WPARAM(-1),ui::d(22));
  if(digits_)DeleteObject(digits_);
  digits_=CreateFontW(-ui::d(12),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,FIXED_PITCH,L"Consolas");
  ListView_SetBkColor(controls_[Entries],ui::white);ListView_SetTextBkColor(controls_[Entries],ui::white);ListView_SetTextColor(controls_[Entries],ui::ink);
  auto rows=ImageList_Create(1,ui::d(24),ILC_COLOR32,1,0);ListView_SetImageList(controls_[Entries],rows,LVSIL_SMALL);if(rows_)ImageList_Destroy(rows_);rows_=rows;
 }
 void layout(){
  RECT r{};GetClientRect(window_,&r);const int dpi=static_cast<int>(ui::dpi);
  const auto width=[&](const wchar_t* caption){return MulDiv(ui::textPx(window_,ui::body,caption),96,dpi)+24;};
  const auto s=surface(MulDiv(r.right,96,dpi),MulDiv(r.bottom,96,dpi),
   width(wayLate_.empty()&&!environment_.preview?L"WayLate unavailable":L"Measure latency"),width(L"Crash history"));
  for(int i=0;i<ControlCount;++i){const auto& b=s.boxes[static_cast<std::size_t>(i)];ShowWindow(controls_[i],b.shown?SW_SHOWNA:SW_HIDE);
   if(b.shown||i==Details)ui::place(controls_[i],b.x,b.y,b.w,i==RateCombo||i==PaneCombo||i==FindScope?240:b.h);}
  const auto& identity=s.boxes[Selected];
  if(identity.shown)ui::place(controls_[Selected],identity.x,identity.y,identity.w,identity.h+4);
  const auto& pane=s.boxes[PaneCombo];
  const auto& detail=s.boxes[Details];
  const int button=ui::d(34),gap=ui::d(6),left=ui::d(pane.x),right=ui::d(detail.x)+ui::d(detail.w);
  const int buttonStart=right-2*button-gap,top=ui::d(pane.y),height=ui::d(pane.h);
  ui::placePx(controls_[PaneCombo],left,top,std::min(ui::d(150),buttonStart-left-gap),ui::d(240));
  ui::placePx(controls_[Reveal],buttonStart,top,button,height);
  ui::placePx(controls_[Copy],right-button,top,button,height);
  if(IsWindow(ui::brandControl)){ShowWindow(ui::brandControl,SW_SHOWNA);ui::place(ui::brandControl,16,11,28,28);}
  ui::clearCards(window_);ui::card(window_,s.listCard.x,s.listCard.y,s.listCard.w,s.listCard.h);ui::card(window_,s.railCard.x,s.railCard.y,s.railCard.w,s.railCard.h);ui::actionBar(window_,s.bar);
  const auto list=controls_[Entries];
  RECT bounds{};GetWindowRect(list,&bounds);
  const int room=bounds.right-bounds.left-ui::scrollbarWidth(list)-2;
  const bool path=SendMessageW(controls_[ShowPath],BM_GETCHECK,0,0)==BST_CHECKED;
  const int chipWidth=ui::textPx(list,ui::captionFont,L"S U A O E")+ui::d(22)+4;
  const int ioWidth=(std::max)(ui::textPx(list,digits_?digits_:ui::body,ioWidthSample),ui::textPx(list,ui::body,L"Connections"));
  const auto widths=processColumns(room,dpi,chipWidth,ioWidth,path);
  for(int i=0;i<ColumnCount;++i)ListView_SetColumnWidth(list,i,widths[i]);
  ui::laidOut(window_);
 }
 void render(){if(!window_)return;updating_=true;struct Guard{bool& flag;~Guard(){flag=false;}} guard{updating_};
  const bool read=record();if(read||tab_==6)controller_->updateView();
  const bool inspect=read&&inspect_.has_value();
  const bool selectedProcess=inspect&&controller_->selectIdentity(*inspect_);
  if(inspect)inspect_.reset();
  largestIo_=1.0;
  for(std::size_t i=0;i<controller_->lines();++i)if(const auto* l=controller_->line(i);folded(l)){if(const auto io=ioSum(*l))largestIo_=std::max(largestIo_,*io);}
  else if(const auto* d=controller_->row(i)){if(const auto* t=trace(*d))largestIo_=std::max(largestIo_,static_cast<double>(t->rate));}
  const auto list=controls_[Entries];const auto count=static_cast<int>(controller_->lines());
  const int before=ListView_GetNextItem(list,-1,LVNI_SELECTED);
  const int first=ListView_GetTopIndex(list),page=ListView_GetCountPerPage(list);
  if(ListView_GetItemCount(list)!=count)ListView_SetItemCountEx(list,count,LVSICF_NOSCROLL|LVSICF_NOINVALIDATEALL);
  const auto selection=controller_->selectedRow();const auto selected=selection?static_cast<int>(*selection):-1;
  if(ListView_GetNextItem(list,-1,LVNI_SELECTED)!=selected||ListView_GetNextItem(list,-1,LVNI_FOCUSED)!=selected){
   ListView_SetItemState(list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
   if(selected>=0)ListView_SetItemState(list,selected,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
  }
  if((selectedProcess&&selected>=0)||followSelection(read,before,selected,first,page))ListView_EnsureVisible(list,selected,FALSE);
  std::wstring prefix;if(!controller_->showingSearch())if(const auto* d=controller_->current())if(const auto* t=trace(*d);t&&needsAttention(*d)){prefix=L"Needs attention\r\n";for(const auto& finding:t->findings)prefix+=L"•  "+finding.reason+L"\r\n";prefix+=L"\r\n";}
  if(!controller_->showingSearch()){
   if(const auto* d=controller_->current()){
    const auto selectedRow=controller_->selectedRow();
    const auto look=rowLook(*d,selectedRow?controller_->line(*selectedRow):nullptr);
    if(look.flags)prefix=statusKey(look.flags)+L"\r\n\r\n"+prefix;
    else if(!look.label.empty())prefix=L"Status: "+look.label+L"\r\n\r\n"+prefix;
   }
   if(const auto* path=selectedPath();path&&(!controller_->selected()||controller_->pane()!=Pane::Details))prefix+=L"Path: "+*path+L"\r\n\r\n";
   if(!controller_->current()&&!pcFindings_.empty()){
    prefix+=L"This PC\r\n";
    for(const auto& finding:pcFindings_)prefix+=L"•  "+finding.finding.reason+L"\r\n";
    prefix+=L"\r\n";
   }
  }
  if(inspect&&!selectedProcess)prefix=L"The process from WayLate is no longer visible with the same identity.\r\n\r\n"+prefix;
  const auto detail=prefix+(controller_->selected()||controller_->showingSearch()?controller_->details():controller_->status());if(text(controls_[Details])!=detail)SetWindowTextW(controls_[Details],detail.c_str());
  const auto exits=controller_->history().size();const auto pace=controller_->rate();
  const auto status=std::to_wstring(controller_->count())+(controller_->count()==1?L" process · ":L" processes · ")+(controller_->closing()?L"closing when the current read finishes · ":controller_->busy()?L"reading… · ":pace==Rate::Paused?L"paused, F5 refreshes once · ":L"")+std::to_wstring(exits)+L" ended this session"; /* the refresh rate is shown in its own box beside Show exited */
  if(auto note=controller_->takeActionNote();!note.empty()){message_=std::move(note);messageUntil_=GetTickCount64()+8000;}
  const auto line=GetTickCount64()<messageUntil_?message_:status;if(text(controls_[Status])!=line)SetWindowTextW(controls_[Status],line.c_str());
  const bool exists=fileExists();EnableWindow(controls_[OpenFolder],exists);EnableWindow(controls_[Properties],exists);EnableWindow(controls_[SaveReport],!controller_->closing());
  EnableWindow(controls_[End],controller_->canEnd());EnableWindow(controls_[EndTree],controller_->canEndTree());EnableWindow(controls_[FindRun],controller_->canSearch()&&!text(controls_[Filter]).empty());EnableWindow(controls_[Cancel],controller_->canCancel()&&!controller_->closing());for(auto c:{Filter,RateCombo,Refresh,ShowExited,Reset,ClearHistory,PaneCombo,Reveal})EnableWindow(controls_[c],!controller_->closing());EnableWindow(controls_[Copy],controller_->hasClipboard()&&(controller_->selected().has_value()||controller_->showingSearch())&&!controller_->closing());
  const wchar_t* reveal=controller_->revealed()?L"Hide values":L"Reveal";if(text(controls_[Reveal])!=reveal){SetWindowTextW(controls_[Reveal],reveal);SetPropW(controls_[Reveal],L"WaymarkGlyph",reinterpret_cast<HANDLE>(INT_PTR(controller_->revealed()?0xED1A:0xE890)));InvalidateRect(controls_[Reveal],nullptr,FALSE);}
  const auto attention=attentionCount();const auto notice=verdicts::attentionLabel(attention);
  EnableWindow(controls_[ShowAttention],attention!=0&&tab_!=6&&!controller_->closing());
  if(text(controls_[Notice])!=notice)SetWindowTextW(controls_[Notice],notice.c_str());
  for(auto c:{Entries,Chart,Selected,Notice})InvalidateRect(controls_[c],nullptr,FALSE);
  for(auto c:resourceCards){EnableWindow(controls_[c],!controller_->closing());InvalidateRect(controls_[c],nullptr,FALSE);}
 }
 void controls(){
  keep(Heading,ui::canvasText(window_,L"WayMon",Base+Heading,ui::section));keep(Subtitle,ui::canvasText(window_,L"",Base+Subtitle));
  label(SearchLabel,L"Find");auto filter=child(Filter,L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL);ui::field(filter);ui::cue(filter,L"Find a process, PID or path");/* the native sampler does not read the user, so a user search would find nothing */SendMessageW(filter,EM_SETLIMITTEXT,maxSearchQuery,0);
  auto scopes=child(FindScope,WC_COMBOBOXW,L"Find in",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL);for(unsigned i=0;i<5;++i)SendMessageW(scopes,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(searchName(static_cast<SearchScope>(i))));SendMessageW(scopes,CB_SETCURSEL,0,0);ui::dropdown(scopes);
  button(FindRun,L"Find now");button(Refresh,L"Refresh");
  button(TabCpu,L"CPU");button(TabMemory,L"Memory");button(TabDisk,L"Disk I/O");button(TabGpu,L"GPU");
  button(TabNetwork,L"Network");button(AttentionCard,L"Needs attention");
  child(Notice,L"STATIC",L"Attention",SS_OWNERDRAW);button(ShowAttention,L"Show");
  wayLate_=environment_.preview?std::wstring{}:home::availableConnectedTool(home::WayMonTool,home::WayLateTool);
  if(!wayLate_.empty()||environment_.preview){
   SetPropW(button(MeasureLatency,L"Measure latency"),L"WaymarkLink",(HANDLE)1);
  }else ui::secondary(label(MeasureLatency,L"WayLate unavailable",ui::captionFont));
  SetPropW(button(CrashHistory,L"Crash history"),L"WaymarkLink",(HANDLE)1);
  child(StatusLegend,L"BUTTON",L"Status key",WS_TABSTOP|BS_OWNERDRAW);
  label(ViewTitle,L"All processes",ui::strong);ui::secondary(label(ViewHint,L""));
  button(TabAll,L"All processes");
  auto exited=child(ShowExited,L"BUTTON",L"Show exited",WS_TABSTOP|BS_AUTOCHECKBOX);ui::toggle(exited);
  auto path=child(ShowPath,L"BUTTON",L"Show path",WS_TABSTOP|BS_AUTOCHECKBOX);ui::toggle(path);
  label(RateLabel,L"Rate");dropdown(RateCombo,L"Refresh rate",{L"Every 0.5 s",L"Every 1 s",L"Every 5 s",L"Paused"});SendMessageW(controls_[RateCombo],CB_SETCURSEL,1,0);
  button(Reset,L"Reset counters");button(ClearHistory,L"Clear history");
  auto list=child(Entries,WC_LISTVIEWW,L"Processes",WS_TABSTOP|LVS_REPORT|LVS_OWNERDATA|LVS_SINGLESEL|LVS_SHOWSELALWAYS|LVS_SHAREIMAGELISTS);ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
  const wchar_t* columns[ColumnCount]={L"Process",L"PID",L"CPU",L"Memory",L"I/O now",L"Status",L"Publisher",L"Path",L"User"};for(int i=0;i<ColumnCount;++i){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_FMT;c.fmt=i==StatusColumn?LVCFMT_CENTER:i>=PidColumn&&i<=IoColumn?LVCFMT_RIGHT:LVCFMT_LEFT;c.pszText=const_cast<wchar_t*>(columns[i]);c.cx=100;ListView_InsertColumn(list,i,&c);}ui::modern(list);ui::polishList(list);
  cellTip_=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_NOPREFIX|TTS_ALWAYSTIP,0,0,0,0,window_,nullptr,GetModuleHandleW(nullptr),nullptr);
  if(cellTip_){
   TOOLINFOW tip{};tip.cbSize=sizeof(tip);tip.hwnd=list;tip.uId=1;tip.uFlags=TTF_TRACK|TTF_ABSOLUTE;tip.lpszText=const_cast<wchar_t*>(L"");
   SendMessageW(cellTip_,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tip));SendMessageW(cellTip_,TTM_SETMAXTIPWIDTH,0,ui::d(480));
   SetWindowSubclass(list,cellHover,32,reinterpret_cast<DWORD_PTR>(this));
   SetWindowSubclass(ListView_GetHeader(list),cellHover,32,reinterpret_cast<DWORD_PTR>(this));
  }
  child(Selected,L"STATIC",L"Selected process",SS_OWNERDRAW);child(Chart,L"STATIC",L"History of the selected process",SS_OWNERDRAW);
  label(PaneLabel,L"View");auto panes=child(PaneCombo,WC_COMBOBOXW,L"Detail view",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL);for(unsigned i=0;i<8;++i)SendMessageW(panes,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(paneName(static_cast<Pane>(i))));SendMessageW(panes,CB_SETCURSEL,0,0);ui::dropdown(panes);
  keep(Reveal,ui::glyphButton(window_,L"Reveal",Base+Reveal,0xE890,ui::accent,true));
  keep(Copy,ui::glyphButton(window_,L"Copy details",Base+Copy,0xE8C8,ui::accent,true));
  if(cellTip_)for(const auto c:{Reveal,Copy}){
   TOOLINFOW tip{};tip.cbSize=sizeof(tip);tip.hwnd=window_;
   tip.uId=reinterpret_cast<UINT_PTR>(controls_[c]);tip.uFlags=TTF_IDISHWND|TTF_SUBCLASS;
   tip.lpszText=const_cast<wchar_t*>(c==Reveal?L"Reveal or hide sensitive values":L"Copy details");
   SendMessageW(cellTip_,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tip));
  }
  auto details=child(Details,L"EDIT",L"Select a process to see its details.",WS_TABSTOP|ES_READONLY|ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL);SendMessageW(details,WM_SETFONT,reinterpret_cast<WPARAM>(ui::captionFont),FALSE);UINT stop=64;SendMessageW(details,EM_SETTABSTOPS,1,reinterpret_cast<LPARAM>(&stop));ui::modern(details);ui::autoScroll(details);
  button(End,L"End process…");button(EndTree,L"End tree…");button(OpenFolder,L"Open folder");button(Properties,L"Properties");button(SaveReport,L"Save report");keep(Status,ui::text(window_,L"",Base+Status,nullptr,SS_CENTERIMAGE|SS_ENDELLIPSIS));ui::secondary(controls_[Status]);button(Cancel,L"Cancel");button(Close,L"Close");
 }
 void copySelection(){if(!clipboard_)return;DWORD first=0,last=0;SendMessageW(controls_[Details],EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));const auto value=text(controls_[Details]);const auto a=std::min<std::size_t>(first,value.size()),b=std::min<std::size_t>(last,value.size());if(b>a)clipboard_(value.substr(a,b-a));}
 static LRESULT CALLBACK editGuard(HWND w,UINT message,WPARAM a,LPARAM b,UINT_PTR id,DWORD_PTR data){auto self=reinterpret_cast<Window*>(data);try{if(message==WM_COPY){self->copySelection();return 0;}if(message==WM_CUT||message==WM_PASTE||message==WM_CLEAR||message==WM_CONTEXTMENU)return 0;if(message==WM_KEYDOWN&&(GetKeyState(VK_CONTROL)&0x8000)&&(a=='C'||a==VK_INSERT)){self->copySelection();return 0;}if(message==WM_CHAR&&(a==3||a==22||a==24))return 0;if(message==WM_NCDESTROY)RemoveWindowSubclass(w,editGuard,id);}catch(...){return 0;}return DefSubclassProc(w,message,a,b);}
 static void words(HDC dc,const std::wstring& value,RECT r,HFONT font,COLORREF colour,UINT align,bool ellipsize=true){auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,colour);DrawTextW(dc,value.c_str(),-1,&r,align|DT_SINGLELINE|((ellipsize&&!(align&DT_PATH_ELLIPSIS))?static_cast<UINT>(DT_END_ELLIPSIS):0u)|DT_NOPREFIX);SelectObject(dc,old);}
 // Neutral data ink: accent blue stays reserved for the selected process, amber and red for warnings.
 static COLORREF slate(){return ui::tokenColor(RGB(96,114,132),COLOR_WINDOWTEXT);}
 static int cardView(Control c){return c==AttentionCard?6:c-TabAll;}
 void resourceCard(HDC dc,RECT r,Control id,UINT state){
  const auto& system=controller_->system();const bool memoryKnown=Controller::known(system.physicalUsed)&&Controller::known(system.physicalTotal)&&*system.physicalTotal.value>0;
  const double used=memoryKnown?static_cast<double>(*system.physicalUsed.value):0.0,total=memoryKnown?static_cast<double>(*system.physicalTotal.value):1.0;
  const auto cpu=latest(pcCpu_),io=latest(pcIo_),net=latest(pcNet_),gpu=latest(pcGpu_);
  const auto attention=id==AttentionCard?attentionCount():0;const bool chosen=tab_==cardView(id);
  const bool narrow=r.right-r.left<ui::d(142),shortCard=r.bottom-r.top<ui::d(46);
  COLORREF ink=ui::ink,muted=ui::muted,fill=chosen||GetPropW(controls_[id],L"WaymarkHover")?ui::tintAccent():ui::white;
  COLORREF tone=chosen?ui::accent:slate();const auto edge=chosen?ui::accent:ui::hairline();
  if(ui::highContrast&&chosen){fill=GetSysColor(COLOR_HIGHLIGHT);ink=muted=tone=GetSysColor(COLOR_HIGHLIGHTTEXT);}
  HBRUSH ground=CreateSolidBrush(ui::ground);FillRect(dc,&r,ground);DeleteObject(ground);
  ui::roundRect(dc,r,ui::d(8),fill,edge);
  std::wstring value,label;double fraction=0.0,top=0.0;wchar_t glyph=0;
  const std::deque<float>* line=nullptr;const auto* at=&pcAt_;
  switch(id){
  case TabAll: value=L"All";label=std::to_wstring(controller_->running())+L" processes";glyph=0xE8A9;break;
  case TabCpu: label=L"CPU";value=cpu?percent(*cpu):L"—";fraction=cpu?*cpu/100.0:0.0;line=&pcCpu_;top=(std::max)(10.0,peak(pcAt_,pcCpu_,0.0)*1.25);break;
  case TabMemory: label=narrow||!memoryKnown?L"Memory":L"of "+size(total);value=memoryKnown?size(used):L"—";fraction=used/total;line=&pcMemory_;top=100.0;if(!chosen)tone=strongTone(1);break;
  case TabDisk: label=L"Disk I/O";value=io?rate(*io):L"—";glyph=0xEDA2;line=&pcIo_;top=peak(pcAt_,pcIo_,65536.0)*1.25;break;
  case TabGpu: label=L"GPU";value=gpu?percent(*gpu):L"—";fraction=gpu?*gpu/100.0:0.0;if(gpuRead_){line=&pcGpu_;top=(std::max)(10.0,peak(pcAt_,pcGpu_,0.0)*1.25);}break;
  case TabNetwork: label=L"Network";value=net?rate(*net):L"—";glyph=0xE968;line=&pcNet_;at=&pcNetAt_;top=peak(pcNetAt_,pcNet_,32768.0)*1.25;break;
  case AttentionCard: label=narrow?L"Attention":L"need attention";value=std::to_wstring(attention)+(narrow?L"":attention==1?L" process":L" processes");glyph=0xE71D;if(attention&&!chosen)tone=strongTone(2);ink=tone;break;
  default:return;
  }
  if(chosen&&!ui::highContrast){RECT edgeLine{r.left+ui::d(2),r.top+ui::d(7),r.left+ui::d(4),r.bottom-ui::d(7)};ui::roundRect(dc,edgeLine,1,ui::accent,CLR_NONE);}
  const int mid=(r.top+r.bottom)/2,visualSide=ui::d(shortCard?27:30),left=r.left+ui::d(8);
  if(!narrow){RECT visual{left,mid-visualSide/2,left+visualSide,mid-visualSide/2+visualSide};
   if(!glyph)ring(dc,visual,fraction,tone);
   else{ui::roundRect(dc,visual,visualSide/2,chosen?fill:ui::tintFill(),CLR_NONE);ui::glyph(dc,visual,glyph,tone,14);}
  }
  const int x=narrow?left:left+visualSide+ui::d(7),right=r.right-ui::d(8);
  const bool compactRate=compactRateCard(id,narrow);
  words(dc,value,RECT{x,r.top+ui::d(2),compactRate?right:right-ui::d(12),mid+ui::d(1)},compactRate?ui::captionFont:ui::strong,ink,DT_LEFT|DT_BOTTOM);
  auto caption=RECT{x,mid+ui::d(1),right,r.bottom-ui::d(3)};
  if(line&&!shortCard){
   const int lineWidth=std::min(ui::d(52),static_cast<int>(caption.right-caption.left)-ui::d(60));
   if(lineWidth>=ui::d(18)){caption.right-=lineWidth+ui::d(6);
    if(at->size()>=8)spark(dc,RECT{right-lineWidth,mid+ui::d(4),right,r.bottom-ui::d(6)},*at,*line,top,tone);} /* no stray dash before there is a trend */
  }
  words(dc,label,caption,ui::captionFont,muted,DT_LEFT|DT_TOP);
  if(!compactRate)ui::glyph(dc,RECT{right-ui::d(12),r.top+ui::d(4),right,r.top+ui::d(17)},chosen?0xE73E:0xE76C,tone,10);
  if(state&ODS_FOCUS){InflateRect(&r,-ui::d(4),-ui::d(4));DrawFocusRect(dc,&r);}
 }
 std::size_t visibleAttentionCount()const{std::size_t n=0;controller_->eachVisible([&](const Display& d){if(needsAttention(d))++n;});return n;}
 void notice(HDC dc,RECT area){
  HBRUSH back=CreateSolidBrush(ui::white);FillRect(dc,&area,back);DeleteObject(back);
  const auto count=attentionCount();const int level=count?2:1;
  ui::roundRect(dc,area,ui::d(6),tintTone(level),CLR_NONE);
  RECT glyph{area.left+ui::d(6),area.top,area.left+ui::d(28),area.bottom};
  ui::glyph(dc,glyph,ui::toneGlyph(level),strongTone(level),12);
  words(dc,verdicts::attentionLabel(count),RECT{glyph.right+ui::d(4),area.top,area.right-ui::d(8),area.bottom},ui::strong,strongTone(level),DT_LEFT|DT_VCENTER);
 }
 static std::wstring signer(const Trace* t){if(!t||t->path.empty())return L"";if(!t->trusted)return L"Checking signature";switch(t->trust.state){case verdicts::Signed::Waymark:return L"Verified Waymark runtime";case verdicts::Signed::Signed:return t->trust.publisher.empty()?L"Signed":L"Signed by "+t->trust.publisher;case verdicts::Signed::Unsigned:return L"Unsigned";case verdicts::Signed::Invalid:return L"Signature does not verify";default:return L"Signature not readable";}}
 // The top of the rail: the selected process (icon, name, a chip only for a non-default state, publisher, PID and path), or This PC.
 void identity(HDC dc,RECT area){
  HBRUSH back=CreateSolidBrush(ui::white);FillRect(dc,&area,back);DeleteObject(back);const auto* d=controller_->current();
  RECT box{area.left,area.top+ui::d(5),area.left+ui::d(36),area.top+ui::d(41)};
  RECT name{box.right+ui::d(10),area.top+ui::d(2),area.right,area.top+ui::d(24)},sub{name.left,name.bottom,area.right,area.bottom};
  if(!d){ui::roundRect(dc,box,ui::d(8),ui::tintFill(),CLR_NONE);ui::glyph(dc,box,0xE7F4,slate(),18);words(dc,L"This PC",name,ui::section,ui::ink,DT_LEFT|DT_VCENTER);
   const auto line=std::to_wstring(controller_->running())+L" processes. Select one for history.";
   sub.top=area.top+ui::d(19);
   const auto old=SelectObject(dc,ui::captionFont);
   SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ui::muted);
   DrawTextW(dc,line.c_str(),-1,&sub,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX);
   SelectObject(dc,old);return;}
  drawIcon(dc,box,d,18);const auto state=rowLook(*d);if(!state.label.empty())name.right=ui::chip(dc,name,state.label,state.level).left-ui::d(8);words(dc,d->entry.snapshotName,name,ui::section,ui::ink,DT_LEFT|DT_VCENTER);
  const auto path=d->entry.image.state==Knowledge::Known&&d->entry.image.value?*d->entry.image.value:std::wstring(L"Path cannot be read");const auto who=signer(trace(*d));
  auto old=SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);const auto line=(who.empty()?std::wstring():who+L"  ·  ")+L"PID "+std::to_wstring(d->entry.pid)+(who.empty()?L"  ·  "+path:std::wstring());DrawTextW(dc,line.c_str(),-1,&sub,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(dc,old);
 }
 // The last minute as three graphs: CPU, memory, and the resource of the chosen tab (disk I/O by default, GPU, or connections),
 // for the selected process in the selection colour or for the whole PC in neutral ink. Each plot states its scale.
 void history(HDC dc,RECT area){
  HBRUSH back=CreateSolidBrush(ui::white);FillRect(dc,&area,back);DeleteObject(back);const auto* d=controller_->current();const Trace* t=d?trace(*d):nullptr;
  const bool across=(area.right-area.left)>(area.bottom-area.top)*12/5;const int gap=ui::d(8),cells=3;
  const int along=across?(area.right-area.left-2*gap)/cells:(area.bottom-area.top-2*gap)/cells;
  const auto draw=[&](int index,wchar_t glyph,const wchar_t* title,const std::deque<std::uint64_t>& at,const std::deque<float>* q,double top,const std::wstring& value,const std::wstring& scale,COLORREF colour,COLORREF tint,const wchar_t* empty=L"Not readable on this PC"){
   RECT r=across?RECT{area.left+index*(along+gap),area.top,index==cells-1?area.right:area.left+index*(along+gap)+along,area.bottom}:RECT{area.left,area.top+index*(along+gap),area.right,index==cells-1?area.bottom:area.top+index*(along+gap)+along};
   RECT head{r.left,r.top,r.right,r.top+ui::d(20)};ui::glyph(dc,RECT{head.left,head.top,head.left+ui::d(18),head.bottom},glyph,colour,12);
   words(dc,title,RECT{head.left+ui::d(22),head.top,head.right-ui::d(70),head.bottom},ui::strong,ui::ink,DT_LEFT|DT_VCENTER);words(dc,value,head,ui::strong,colour,DT_RIGHT|DT_VCENTER);
   RECT plot{r.left,head.bottom+ui::d(3),r.right,r.bottom};ui::roundRect(dc,plot,ui::d(5),ui::tintSoft(),ui::hairline());
   if(!q||peak(at,*q,-1.0)<0.0){words(dc,q?L"No recent readings":empty,plot,ui::captionFont,ui::muted,DT_CENTER|DT_VCENTER);return;}
   RECT inner=plot;InflateRect(&inner,-ui::d(2),-ui::d(3));inner.top+=ui::d(15);spark(dc,inner,at,*q,top,colour,tint);
   words(dc,scale,RECT{plot.left+ui::d(6),plot.top+ui::d(2),plot.right-ui::d(6),plot.top+ui::d(17)},ui::captionFont,ui::muted,DT_LEFT|DT_TOP);};
  const bool gpuView=tab_==5,networkView=tab_==4;
  if(t){const auto& s=t->series;const auto cpu=latest(s.cpu),mem=latest(s.memory),io=latest(s.io),gpu=latest(t->gpu);
   const double cpuTop=peak(s.at,s.cpu,5.0)*1.25,memTop=peak(s.at,s.memory,16.0)*1.5,ioTop=peak(s.at,s.io,65536.0)*1.25,gpuTop=peak(s.at,t->gpu,5.0)*1.25;
   draw(0,0xE9D9,L"CPU",s.at,&s.cpu,cpuTop,cpu?percent(*cpu):L"—",L"0–"+percent(cpuTop),ui::accent,ui::tintAccent());
   draw(1,0xE964,L"Memory",s.at,&s.memory,memTop,mem?size(static_cast<double>(*mem)*1048576.0):L"—",L"0–"+size(memTop*1048576.0),ui::accent,ui::tintAccent());
   if(gpuView)draw(2,0xE7F4,L"GPU",s.at,gpuRead_?&t->gpu:nullptr,gpuTop,gpu?percent(*gpu):L"—",L"0–"+percent(gpuTop),ui::accent,ui::tintAccent());
   else if(networkView)draw(2,0xE968,L"Connections",s.at,nullptr,0.0,t->connections>=0?std::to_wstring(t->connections):L"—",L"",ui::accent,ui::tintAccent(),t->connections>=0?L"Established TCP connections observed":L"Connection count unavailable");
   else draw(2,0xEDA2,L"Disk I/O",s.at,&s.io,ioTop,io?rate(*io):L"—",L"0–"+rate(ioTop),ui::accent,ui::tintAccent());
   return;
  }
  const auto cpu=latest(pcCpu_),mem=latest(pcMemory_),io=latest(pcIo_),gpu=latest(pcGpu_),net=latest(pcNet_);
  const double ioTop=peak(pcAt_,pcIo_,1048576.0)*1.25,netTop=peak(pcNetAt_,pcNet_,32768.0)*1.25;
  draw(0,0xE9D9,L"PC CPU",pcAt_,&pcCpu_,100.0,cpu?percent(*cpu):L"—",L"0–100%",slate(),ui::tintFill());
  draw(1,0xE964,L"PC memory",pcAt_,&pcMemory_,100.0,mem?percent(*mem)+L" used":L"—",L"0–100%",strongTone(1),tintTone(1));
  if(gpuView)draw(2,0xE7F4,L"PC GPU",pcAt_,gpuRead_?&pcGpu_:nullptr,100.0,gpu?percent(*gpu):L"—",L"0–100%",slate(),ui::tintFill());
  else if(networkView)draw(2,0xE968,L"PC network",pcNetAt_,&pcNet_,netTop,net?rate(*net):L"—",L"Send + receive · 0–"+rate(netTop),slate(),ui::tintFill());
  else draw(2,0xEDA2,L"PC disk I/O",pcAt_,&pcIo_,ioTop,io?rate(*io):L"—",L"0–"+rate(ioTop),slate(),ui::tintFill());
 }
 // CPU, I/O and GPU retain spikes by their timestamp. Memory and connections use their latest reading.
 double rankOf(const Display& d,int view)const{
  const Trace* t=trace(d);if(!t||d.exited||d.stale)return -2.0;
  switch(view){
  case 1:return peak(t->series.at,t->series.cpu,-1.0);
  case 2:{const auto m=memory(d);return m?static_cast<double>(*m):-1.0;}
  case 3:return peak(t->series.at,t->series.io,-1.0);
  case 4:return t->connections;
  case 5:return peak(t->series.at,t->gpu,-1.0);
  default:return 0.0;
  }
 }
 void setTab(int view){
  tab_=std::clamp(view,0,6);
  if(tab_==6)controller_->view(nullptr,[this](const Display& d){return needsAttention(d);});
  else if(tab_==0)controller_->view(nullptr);
  else controller_->view([this](const Display& d){return rankOf(d,tab_);});
  static const wchar_t* titles[]={L"All processes",L"CPU view",L"Memory view",L"Disk view",L"Network view",L"GPU view",L"Needs attention"};
  static const wchar_t* hints[]={L"By kind · click a section or a program's arrow to open it",L"Ranked by peak CPU in the last minute",L"Ranked by current working set",
   L"Ranked by peak process disk and device I/O in the last minute",L"Ranked by recorded established TCP connections",
   L"Ranked by peak GPU in the last minute",L"Processes with a recorded finding"};
  SetWindowTextW(controls_[ViewTitle],titles[tab_]);SetWindowTextW(controls_[ViewHint],hints[tab_]);
  const wchar_t* header=tab_==4?L"Connections":tab_==5?L"GPU now":L"I/O now";
  LVCOLUMNW c{};c.mask=LVCF_TEXT;c.pszText=const_cast<wchar_t*>(header);ListView_SetColumn(controls_[Entries],IoColumn,&c);render();
 }
 // Always answers: the programs that crashed or hung, or why there is nothing to show; WayLog opens from here.
 void showCrashHistory(){
  const auto days=std::to_wstring(verdicts::CrashDays);
  if(!extrasArrived_&&environment_.extras){ui::notify(window_,L"WayMon",L"Crash history is still loading",L"WayMon is reading the Windows Application log. Try again in a moment.",TD_INFORMATION_ICON);return;}
  if(!crashesRead_){ui::notify(window_,L"WayMon",L"Crash history could not be read",L"Windows did not let WayMon read the Application log.",TD_WARNING_ICON);return;}
  std::wstring program;
  if(const auto* d=controller_->current()){
   const auto* path=selectedPath();program=verdicts::lower(path?*path:d->entry.snapshotName);
   if(const auto slash=program.find_last_of(L"\\/");slash!=program.npos)program.erase(0,slash+1);
  }
  const bool selectedCrashed=crashes_.count(program)!=0;
  const auto instruction=crashes_.empty()?std::wstring(L"No program crashes recorded"):
   std::to_wstring(crashes_.size())+(crashes_.size()==1?L" program crashed or stopped responding":L" programs crashed or stopped responding");
  const auto content=(crashes_.empty()?std::wstring(L"The Windows Application log has no program crashes or hangs."):crashHistoryText(crashes_,program))+
   L"\nLast "+days+L" days, from the Windows Application log.";
  TASKDIALOG_BUTTON buttons[]={{100,selectedCrashed?L"Open in WayLog":L"Open WayLog"},{IDCANCEL,L"Close"}};
  TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=window_;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;
  c.pszWindowTitle=L"WayMon";c.pszMainIcon=TD_INFORMATION_ICON;c.pszMainInstruction=instruction.c_str();c.pszContent=content.c_str();
  c.cButtons=2;c.pButtons=buttons;c.nDefaultButton=IDCANCEL;
  if(ui::askConfig(c)!=100||environment_.preview)return;
  tool_links::open(window_,tool_links::path(L"Workspace",L"WaymarkJob.exe"),
                   selectedCrashed?tool_links::encode(tool_links::Kind::Program,tool_links::identity(program)):std::wstring(L"--page log"),L"WayLog");
 }
 const std::wstring* selectedPath()const{const auto* d=controller_->current();return d&&d->entry.image.state==Knowledge::Known&&d->entry.image.value&&!d->entry.image.value->empty()?&*d->entry.image.value:nullptr;}
 bool fileExists()const{const auto* p=selectedPath();if(!p)return false;const auto a=GetFileAttributesW(p->c_str());return a!=INVALID_FILE_ATTRIBUTES&&!(a&FILE_ATTRIBUTE_DIRECTORY);}
 void openFolder(){if(!fileExists())return;const auto argument=L"/select,\""+*selectedPath()+L"\"";ShellExecuteW(window_,nullptr,L"explorer.exe",argument.c_str(),nullptr,SW_SHOWNORMAL);}
 void properties(){if(!fileExists())return;SHELLEXECUTEINFOW e{sizeof(e)};e.fMask=SEE_MASK_INVOKEIDLIST;e.hwnd=window_;e.lpVerb=L"properties";e.lpFile=selectedPath()->c_str();e.nShow=SW_SHOW;ShellExecuteExW(&e);}
 // A plain-text report for the job: the PC, what needs attention and why, and what the technician did in WayMon.
 std::wstring report()const{
  wchar_t computer[MAX_COMPUTERNAME_LENGTH+1]{};DWORD n=MAX_COMPUTERNAME_LENGTH+1;GetComputerNameW(computer,&n);
  const auto network=latest(pcNet_);const auto counted=controller_->system().network.source;
  std::wstring out=L"WayMon report\r\n"+bench_log::now()+L" · "+computer+L"\r\n\r\nThis PC\r\n"+controller_->status()+
   L"\r\nNetwork send + receive"+(counted==extras::NetworkSource::PhysicalAdapters?std::wstring(L" on active physical adapters"):L"")+
   L": "+(network?rate(*network):L"Unavailable")+L"\r\n";
  if(!pressureRead_)out+=L"Memory and disk pressure: not readable on this PC\r\n";else if(pcFindings_.empty())out+=pc_.at.size()<2||pc_.at.back()-pc_.at.front()<2*verdicts::Minute?L"Memory and disk pressure: still collecting (WayMon needs two minutes of readings)\r\n":L"Memory and disk pressure: none in the last two minutes\r\n";
  for(const auto& f:pcFindings_)out+=L"  - "+f.finding.tag+L": "+f.finding.reason+L"\r\n";
  // Crash history for every program in the log, running or not, most often first (at most 15).
  const auto days=std::to_wstring(verdicts::CrashDays);
  if(!crashesRead_)out+=L"Crashes in the last "+days+L" days: the Application log could not be read\r\n";
  else if(crashes_.empty())out+=L"Crashes in the last "+days+L" days: none recorded in the Application log\r\n";
  else{std::vector<std::pair<int,std::wstring>> order;for(const auto& [program,c]:crashes_)order.push_back({c.crashes+c.hangs,program});
   std::stable_sort(order.begin(),order.end(),[](const auto& a,const auto& b){return a.first>b.first;});
   out+=L"Crashes in the last "+days+L" days (Windows Application log)\r\n";std::size_t shown=0;
   for(const auto& [total,program]:order){if(shown++==15){out+=L"  - and "+std::to_wstring(order.size()-15)+L" more programs\r\n";break;}const auto& c=crashes_.at(program);
    out+=L"  - "+program+L": "+verdicts::crashSummary(c.crashes,c.module,c.hangs)+L"\r\n";}}
  out+=L"\r\nNeeds attention\r\n";bool any=false;
  controller_->eachRow([&](const Display& d){if(!needsAttention(d))return;const auto& t=*trace(d);any=true;out+=t.name+L" (PID "+std::to_wstring(d.entry.pid)+L")"+(t.path.empty()?L"":L" · "+t.path)+(t.trusted?L" · "+signer(&t):L"")+L"\r\n";for(const auto& f:t.findings)out+=L"  - "+f.reason+L"\r\n";});
  if(!any)out+=L"Nothing was flagged.\r\n";out+=L"\r\nWhat was done in WayMon\r\n";if(actions_.empty())out+=L"Nothing was changed.\r\n";for(const auto& a:actions_)out+=a+L"\r\n";return out;}
 void saveReport(){
  const auto text=report();const auto folder=environment_.preview?std::wstring{}:bench_log::lastFolder();std::wstring outcome;
  if(!folder.empty()&&bench_log::plainFolder(folder)){std::wstring stamp=bench_log::now();for(auto& c:stamp)if(c==L':'||c==L' ')c=L'-';const auto path=folder+(folder.back()==L'\\'?L"":L"\\")+L"WayMon-report-"+stamp+L".txt";
   const bool ok=atomic_text_save::save(path,L"\xFEFF"+report_privacy::forDestination(path,text),atomic_text_save::Mode::CreateOnly);
   if(ok){bench_log::append(folder,{bench_log::now(),L"WayMon",L"Report",report_privacy::forDestination(path,path),L"",L"",L"saved"});outcome=L"Report saved to "+path;}else outcome=L"The report could not be saved in the report folder";}
  if(outcome.empty()||outcome.compare(0,6,L"Report")!=0){const bool copied=clipboard_&&clipboard_(report_privacy::redact(text));outcome=(outcome.empty()?L"No report folder is set":outcome)+(copied?L"; the report was copied to the clipboard":L"");}
  message_=outcome;messageUntil_=GetTickCount64()+8000;render();}
 void act(const wchar_t* what){const auto* d=controller_->current();if(!d)return;const auto target=d->entry.snapshotName+L" (PID "+std::to_wstring(d->entry.pid)+L")";actions_.push_back(bench_log::now()+L" · "+what+L" requested: "+target);bench_log::appendToLast({bench_log::now(),L"WayMon",what,target,L"",L"",L"requested"});}
 // Rows drawn whole at 24 px: icon and name, PID, CPU trace with value, memory and I/O bars, status chip, path and user.
 LRESULT listDraw(NMLVCUSTOMDRAW* c){
  if(c->nmcd.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW|CDRF_NOTIFYPOSTPAINT;
  if(c->nmcd.dwDrawStage==CDDS_POSTPAINT){blank(c->nmcd.hdc);return CDRF_DODEFAULT;}
  if(c->nmcd.dwDrawStage==CDDS_ITEMPREPAINT){if(!ui::highContrast)if(const auto* l=controller_->line(static_cast<std::size_t>(c->nmcd.dwItemSpec));l&&!l->d){section(c->nmcd.hdc,static_cast<int>(c->nmcd.dwItemSpec),*l);return CDRF_SKIPDEFAULT;}return CDRF_NOTIFYSUBITEMDRAW;}
  if(c->nmcd.dwDrawStage!=(CDDS_ITEMPREPAINT|CDDS_SUBITEM)||ui::highContrast)return CDRF_DODEFAULT;
  const int row=static_cast<int>(c->nmcd.dwItemSpec),col=c->iSubItem;const auto* d=controller_->row(static_cast<std::size_t>(row));HWND list=controls_[Entries];RECT r{};
  if(!d||col<0||col>=ColumnCount||!ListView_GetSubItemRect(list,row,col,LVIR_BOUNDS,&r))return CDRF_DODEFAULT;
  const int span=ListView_GetColumnWidth(list,col);if(span<=0)return CDRF_SKIPDEFAULT;if(col==NameColumn)r.right=r.left+span;
  HDC dc=c->nmcd.hdc;const bool selected=ListView_GetItemState(list,row,LVIS_SELECTED)!=0;HBRUSH back=CreateSolidBrush(selected?ui::tintAccent():ui::white);FillRect(dc,&r,back);DeleteObject(back);
  const RECT divider{r.right-1,r.top,r.right,r.bottom};
  auto rule=CreateSolidBrush(ui::hairline());FillRect(dc,&divider,rule);DeleteObject(rule);
  RECT t=r;t.left+=ui::d(columnPadding);t.right-=ui::d(columnPadding);const Trace* past=trace(*d);
  const auto group=sections::classify(facts(*d));
  const COLORREF quiet=d->exited||group==sections::Group::Windows||group==sections::Group::Services||group==sections::Group::System?ui::muted:ui::ink;
  const HFONT digits=digits_?digits_:ui::body;
  const Line* l=controller_->line(static_cast<std::size_t>(row));const bool fold=folded(l);
  const auto bar=[&](RECT q,double fraction,COLORREF fill){const int h=ui::d(4),mid=(q.top+q.bottom)/2;meter(dc,RECT{q.left,mid-h/2,q.right,mid-h/2+h},fraction,fill);};
  switch(col){
   case NameColumn:{if(l){t.left+=ui::d(16)*l->depth;if(fold)ui::glyph(dc,RECT{t.left-ui::d(4),t.top,t.left+ui::d(14),t.bottom},l->open?0xE70D:0xE76C,ui::muted,9);t.left+=ui::d(16);}
    if(fold){const auto badge=ui::chip(dc,t,std::to_wstring(l->members.size()),0);t.right=badge.left-ui::d(6);}
    RECT box{t.left,(t.top+t.bottom)/2-ui::d(8),t.left+ui::d(16),(t.top+t.bottom)/2+ui::d(8)};drawIcon(dc,box,d,10);t.left=box.right+ui::d(8);words(dc,controller_->cell(static_cast<std::size_t>(row),0),t,ui::body,quiet,DT_LEFT|DT_VCENTER);break;}
   case PidColumn:t.left=r.left+ui::d(3);t.right=r.right-ui::d(4);words(dc,std::to_wstring(d->entry.pid),t,digits,quiet,DT_RIGHT|DT_VCENTER);break;
   case CpuColumn:{
    RECT value=t;value.left=t.right-ui::d(cpuValueWidth);
    RECT track=t;track.right=value.left-ui::d(cpuGap);
    const auto cpu=fold?l->cpu:d->cpu;
    if(cpu){
     const auto tone=*cpu>=85.0?strongTone(3):*cpu>=50.0?strongTone(2):slate();
     const bool trend=!fold&&past&&past->series.at.size()>=8&&peak(past->series.at,past->series.cpu,0.0)>0.0;
     if(trend){
      RECT line=track;line.top+=ui::d(2);line.bottom-=ui::d(2);
      spark(dc,line,past->series.at,past->series.cpu,peak(past->series.at,past->series.cpu,1.0),ui::accent,ui::tintAccent(),true);
     }else bar(track,*cpu/100.0,tone);
    }
    words(dc,cpu?percent(*cpu):L"—",value,digits,quiet,DT_RIGHT|DT_VCENTER);break;}
   case MemoryColumn:{
    RECT value=t;value.left=std::max(t.left,t.right-ui::d(46));
    RECT track=t;track.right=value.left-ui::d(5);
    const auto used=fold?l->memory:memory(*d);
    const auto& total=controller_->system().physicalTotal;
    if(used&&Controller::known(total)&&*total.value>0){
     const auto share=static_cast<double>(*used)/static_cast<double>(*total.value);
     const int tone=memoryBarTone(share);
     const int mid=(track.top+track.bottom)/2;
     const int half=ui::d(3);
     meter(dc,RECT{track.left,mid-half,track.right,mid+half},share,
           tone?strongTone(tone):slate(),ui::d(9),ui::tokenColor(RGB(218,227,236),COLOR_BTNFACE));
    }
    words(dc,used?size(static_cast<double>(*used)):L"—",value,digits,quiet,DT_RIGHT|DT_VCENTER);break;}
   case IoColumn:{
    if(tab_==4){
     std::wstring connections=L"—";
     if(past&&past->connections>=0){
      connections=std::to_wstring(past->connections);
      if(past->listening)connections+=L" · "+std::to_wstring(past->listening)+L" listening";
     }
     words(dc,connections,t,digits,quiet,DT_RIGHT|DT_VCENTER);
    }
    else if(tab_==5){
     const auto g=past?latest(past->gpu):std::optional<float>{};
     RECT track=t;track.right-=ui::d(50);
     if(g)bar(track,*g/100.0,slate());
     words(dc,g?percent(*g):L"—",t,digits,quiet,DT_RIGHT|DT_VCENTER);
    }
    else{
     const auto io=fold?ioSum(*l):past&&past->rate>=0.f?std::optional<double>(past->rate):std::nullopt;
     if(io)meter(dc,RECT{t.left,t.bottom-ui::d(3),t.right,t.bottom-ui::d(1)},*io/largestIo_,slate());
     t.bottom-=ui::d(2);
     words(dc,io?rate(*io):L"—",t,digits,quiet,DT_RIGHT|DT_VCENTER,false);
    }
    break;}
   case StatusColumn:{
    const auto state=rowLook(*d,l);
    if(state.flags){
     const auto letters=statusLetters(state.flags);
     const int chipWidth=ui::textPx(list,ui::captionFont,letters.c_str())+ui::d(22);
     t.left=r.left+((r.right-r.left-chipWidth)/2);
     t.right=r.right-ui::d(2);
     ui::chip(dc,t,letters,state.level,true,true);
    }
    break;}
   case PublisherColumn:case PathColumn:words(dc,cellText(static_cast<std::size_t>(row),col),t,ui::body,quiet,DT_LEFT|DT_VCENTER);break;
   default:words(dc,controller_->cell(static_cast<std::size_t>(row),static_cast<unsigned>(source[col])),t,ui::body,ui::muted,DT_LEFT|DT_VCENTER|DT_PATH_ELLIPSIS);break;
  }
  return CDRF_SKIPDEFAULT;
 }
 // Section totals share one line across the list.
 void section(HDC dc,int row,const Line& l){
  HWND list=controls_[Entries];RECT r{},client{};if(!ListView_GetItemRect(list,row,&r,LVIR_BOUNDS))return;GetClientRect(list,&client);r.right=std::max(r.right,client.right);
  const bool selected=ListView_GetItemState(list,row,LVIS_SELECTED)!=0;HBRUSH back=CreateSolidBrush(selected?ui::tintAccent():ui::tintSoft());FillRect(dc,&r,back);DeleteObject(back);
  if(row>0){HBRUSH line=CreateSolidBrush(ui::hairline());RECT top{r.left,r.top,r.right,r.top+std::max<LONG>(1,ui::d(1))};FillRect(dc,&top,line);DeleteObject(line);}
  RECT t=r;t.left+=ui::d(8);ui::glyph(dc,RECT{t.left,t.top,t.left+ui::d(16),t.bottom},l.open?0xE70D:0xE76C,ui::muted,9);t.left+=ui::d(22);
  words(dc,groupSummary(l),t,ui::strong,ui::ink,DT_LEFT|DT_VCENTER);
 }
 // The theme draws column dividers below the last row; the empty part of the list stays plain white.
 void blank(HDC dc){HWND list=controls_[Entries];RECT client{};GetClientRect(list,&client);RECT header{};GetWindowRect(ListView_GetHeader(list),&header);int top=header.bottom-header.top;const int count=ListView_GetItemCount(list);RECT last{};if(count>0&&ListView_GetItemRect(list,count-1,&last,LVIR_BOUNDS))top=std::max(top,static_cast<int>(last.bottom));if(top>=client.bottom||ui::highContrast)return;RECT r{client.left,top,client.right,client.bottom};HBRUSH back=CreateSolidBrush(ui::white);FillRect(dc,&r,back);DeleteObject(back);}
 std::wstring cellText(std::size_t row,int column,bool compactStatus=false)const{const auto* d=controller_->row(row);
  if(!d){const auto* l=controller_->line(row);return l&&column==NameColumn?std::wstring(l->open?L"▾ ":L"▸ ")+groupSummary(*l):std::wstring();}
  if(column<0||column>=ColumnCount)return {};if(column==PathColumn)return verdicts::pathLabel(controller_->cell(row,4));
  if(column==PublisherColumn){const auto* t=trace(*d);return t&&t->trusted?verdicts::publisherLabel(t->trust):L"—";}if(source[column]>=0)return controller_->cell(row,static_cast<unsigned>(source[column]));if(column==StatusColumn){const auto state=rowLook(*d,controller_->line(row));return compactStatus?statusLetters(state.flags):state.flags?statusKey(state.flags):state.label;}const Trace* t=trace(*d);if(tab_==4)return t&&t->connections>=0?std::to_wstring(t->connections)+L" connections"+(t->listening?L" · "+std::to_wstring(t->listening)+L" listening":L""):L"—";if(tab_==5){const auto g=t?latest(t->gpu):std::optional<float>{};return g?percent(*g):L"—";}return t&&t->rate>=0.f?rate(t->rate):L"—";}
 LRESULT message(UINT m,WPARAM a,LPARAM b){if(LRESULT painted=0;ui::paintSurface(window_,m,painted))return painted;switch(m){
  case WM_CREATE:SetPropW(window_,L"WaymarkCanvas",(HANDLE)1);ui::init(window_);ui::surface(window_);controls();if(!SetWindowSubclass(controls_[Details],editGuard,31,reinterpret_cast<DWORD_PTR>(this)))throw std::bad_alloc{};contrast();layout();lastTick_=GetTickCount64();if(!(environment_.armTimer?environment_.armTimer(window_):SetTimer(window_,Timer,50,nullptr))){error_=ERROR_NOT_ENOUGH_MEMORY;return -1;}render();return 0;
  case WM_SIZE:layout();return 0;
  case WM_DPICHANGED:ui::changeDpi(window_,a,b);contrast();layout();return 0;
  case WM_SETTINGCHANGE:if(!ui::settingsChanged(a,b))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:ui::changeDpi(window_,MAKELONG(ui::dpi,ui::dpi),0);contrast();layout();return 0;
  case WM_GETMINMAXINFO:{auto info=reinterpret_cast<MINMAXINFO*>(b);info->ptMinTrackSize={ui::d(640),ui::d(400)};RECT work{};if(ui::workArea(window_,work)){info->ptMinTrackSize.x=std::min(info->ptMinTrackSize.x,work.right-work.left);info->ptMinTrackSize.y=std::min(info->ptMinTrackSize.y,work.bottom-work.top);}return 0;}
  case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
  case WM_DRAWITEM:{auto item=reinterpret_cast<DRAWITEMSTRUCT*>(b);const auto owner=static_cast<int>(item->CtlID)-Base;
   if(owner==Chart){ui::buffered(item,[this](DRAWITEMSTRUCT* q){history(q->hDC,q->rcItem);});return TRUE;}
   for(auto id:resourceCards)if(owner==id){ui::buffered(item,[this,id](DRAWITEMSTRUCT* q){resourceCard(q->hDC,q->rcItem,id,q->itemState);});return TRUE;}
   if(owner==Selected){ui::buffered(item,[this](DRAWITEMSTRUCT* q){identity(q->hDC,q->rcItem);});return TRUE;}
   if(owner==Notice){ui::buffered(item,[this](DRAWITEMSTRUCT* q){notice(q->hDC,q->rcItem);});return TRUE;}
   if(owner==StatusLegend){ui::buffered(item,[](DRAWITEMSTRUCT* q){statusLegend(q->hDC,q->rcItem,(q->itemState&ODS_FOCUS)!=0);});return TRUE;}
   if(ui::drawButton(b))return TRUE;break;}
  case WM_NOTIFY:{if(LRESULT drawn=0;ui::customDraw(b,drawn))return drawn;auto header=reinterpret_cast<NMHDR*>(b);
   if(header->hwndFrom!=controls_[Entries])break;if(header->code==NM_CUSTOMDRAW)return listDraw(reinterpret_cast<NMLVCUSTOMDRAW*>(b));if(header->code==LVN_GETDISPINFOW){auto info=reinterpret_cast<NMLVDISPINFOW*>(b);if(info->item.iItem>=0&&(info->item.mask&LVIF_TEXT)){const auto value=cellText(static_cast<std::size_t>(info->item.iItem),info->item.iSubItem,ui::highContrast);if(info->item.pszText&&info->item.cchTextMax>0)wcsncpy_s(info->item.pszText,static_cast<std::size_t>(info->item.cchTextMax),value.c_str(),_TRUNCATE);}return 0;}if(!updating_&&header->code==LVN_ITEMCHANGED){const int row=ListView_GetNextItem(controls_[Entries],-1,LVNI_SELECTED);if(row>=0){controller_->select(static_cast<std::size_t>(row));render();}return 0;}if(header->code==NM_CLICK||header->code==NM_DBLCLK){const auto item=reinterpret_cast<NMITEMACTIVATE*>(b);if(item->iItem>=0)if(const auto* l=controller_->line(static_cast<std::size_t>(item->iItem))){bool hit=!l->d||(folded(l)&&header->code==NM_DBLCLK);
   if(!hit&&folded(l)){RECT name{};ListView_GetSubItemRect(controls_[Entries],item->iItem,NameColumn,LVIR_BOUNDS,&name);hit=item->ptAction.x<name.left+ui::d(8+16);}
   if(hit&&controller_->toggle(static_cast<std::size_t>(item->iItem)))render();}return 0;}
  if(header->code==LVN_KEYDOWN){const auto key=reinterpret_cast<NMLVKEYDOWN*>(b)->wVKey;const int row=ListView_GetNextItem(controls_[Entries],-1,LVNI_FOCUSED);
   if(row>=0&&(key==VK_LEFT||key==VK_RIGHT||key==VK_SPACE))if(const auto* l=controller_->line(static_cast<std::size_t>(row));l&&(!l->d||folded(l))&&(key==VK_SPACE||(key==VK_RIGHT)!=l->open)&&controller_->toggle(static_cast<std::size_t>(row)))render();return 0;}
  if(header->code==LVN_COLUMNCLICK){const auto info=reinterpret_cast<NMLISTVIEW*>(b);if(info->iSubItem>=0&&info->iSubItem<ColumnCount&&source[info->iSubItem]>=0&&source[info->iSubItem]<4){if(tab_)setTab(0);controller_->sort(static_cast<Sort>(source[info->iSubItem]));render();}return 0;}break;}
  case WM_COMMAND:{if(updating_)return 0;const int id=LOWORD(a)-Base,event=HIWORD(a);if((id==Filter&&event==EN_CHANGE)||(id==FindScope&&event==CBN_SELCHANGE)){queryChanged();render();return 0;}if(id==RateCombo&&event==CBN_SELCHANGE){const Rate rates[]={Rate::Fast,Rate::Normal,Rate::Slow,Rate::Paused};const auto index=SendMessageW(controls_[RateCombo],CB_GETCURSEL,0,0);if(index>=0&&index<4)controller_->rate(rates[index]);render();return 0;}if(id==PaneCombo&&event==CBN_SELCHANGE){const auto index=SendMessageW(controls_[PaneCombo],CB_GETCURSEL,0,0);if(index>=0&&index<8)controller_->requestPane(static_cast<Pane>(index));render();return 0;}if(event!=BN_CLICKED)return 0;switch(id){case StatusLegend:ui::notify(window_,L"WayMon",L"Process status key",L"U   Unsigned\nS   Suspended\nO   Out of date\nA   Needs attention\nE   Exited",TD_INFORMATION_ICON);return 0;case CrashHistory:showCrashHistory();return 0;case MeasureLatency:if(!environment_.preview&&!home::openConnectedTool(window_,home::availableConnectedTool(home::WayMonTool,home::WayLateTool)))ui::notify(window_,L"WayMon",L"WayLate could not open",L"Check that WayLate is available in this Waymark installation.",TD_ERROR_ICON);return 0;case ShowPath:layout();break;case ShowAttention:setTab(6);return 0;case Refresh:controller_->refresh();break;case FindRun:controller_->find(findScope(),text(controls_[Filter]));break;case ShowExited:controller_->showExited(SendMessageW(controls_[ShowExited],BM_GETCHECK,0,0)==BST_CHECKED);break;case Reset:controller_->resetCounters();pcNetAt_.clear();pcNet_.clear();for(auto& pair:traces_)pair.second.ioAt=0;break;case ClearHistory:controller_->clearHistory();break;case Reveal:controller_->reveal(!controller_->revealed());break;case Copy:controller_->copy();break;case End:if(controller_->end())act(L"End process");break;case EndTree:if(controller_->endTree())act(L"End tree");break;case OpenFolder:openFolder();break;case Properties:properties();break;case SaveReport:saveReport();break;case AttentionCard:case TabAll:case TabCpu:case TabMemory:case TabDisk:case TabNetwork:case TabGpu:{const int view=cardView(static_cast<Control>(id));setTab(view==tab_?0:view);return 0;}case Cancel:controller_->cancel();break;case Close:SendMessageW(window_,WM_CLOSE,0,0);return 0;}render();return 0;}
  case WM_TIMER:if(a==Timer){const auto now=GetTickCount64();const auto elapsed=now-lastTick_;lastTick_=now;pulse();if(window_&&!controller_->closing())controller_->tick(elapsed);return 0;}break;
  case WM_CLOSE:pulse();if(window_){if(controller_->requestClose()){signalStop();DestroyWindow(window_);}else render();}return 0;
  case WM_NCDESTROY:{auto w=window_;KillTimer(w,Timer);ui::clearCards(w);ui::actionBar(w,-1);window_=nullptr;return DefWindowProcW(w,m,a,b);}
 }return DefWindowProcW(window_,m,a,b);}
 void showCellTip(HWND target,POINT p,bool inside){
  const auto list=controls_[Entries];
  TOOLINFOW tip{};tip.cbSize=sizeof(tip);tip.hwnd=list;tip.uId=1;
  std::wstring value;
  if(inside&&target==ListView_GetHeader(list)){
   HDHITTESTINFO hit{};hit.pt=p;
   if(SendMessageW(target,HDM_HITTEST,0,reinterpret_cast<LPARAM>(&hit))==MemoryColumn)
    value=L"Working set as a share of this PC's total physical RAM. Amber from 10%, red from 25%.";
  }else if(inside){
   LVHITTESTINFO hit{};hit.pt=p;ListView_SubItemHitTest(list,&hit);
   if(hit.iItem>=0&&hit.iSubItem>=0&&hit.iSubItem<ColumnCount){
    const auto row=static_cast<std::size_t>(hit.iItem);const auto col=hit.iSubItem;
    const auto* line=controller_->line(row);
    auto label=cellText(row,col);
    if((col==NameColumn||col==PublisherColumn||col==PathColumn)&&line&&line->d){
     const auto& image=line->d->entry.image;
     if(image.state==Knowledge::Known&&image.value&&!image.value->empty()){
      value=col==PathColumn||label.empty()?*image.value:label+L"\r\n"+*image.value;
     }
    }
    if(col==StatusColumn)value=label;
    if(value.empty()&&!label.empty()){
     HDC dc=GetDC(list);SIZE measure{};
     auto old=SelectObject(dc,col==StatusColumn?ui::captionFont:ui::body);
     GetTextExtentPoint32W(dc,label.c_str(),static_cast<int>(label.size()),&measure);
     SelectObject(dc,old);ReleaseDC(list,dc);
     const int padding=col==NameColumn?40+(line?16*line->depth+(folded(line)?38:0):0):
      col==StatusColumn?38:16;
     if((col==IoColumn&&tab_==4)||measure.cx+ui::d(padding)>ListView_GetColumnWidth(list,col))value=std::move(label);
    }
   }
  }
  if(value==tipText_)return;
  SendMessageW(cellTip_,TTM_TRACKACTIVATE,FALSE,reinterpret_cast<LPARAM>(&tip));
  tipText_=std::move(value);if(tipText_.empty())return;
  tip.lpszText=tipText_.data();
  SendMessageW(cellTip_,TTM_UPDATETIPTEXTW,0,reinterpret_cast<LPARAM>(&tip));
  ClientToScreen(target,&p);SendMessageW(cellTip_,TTM_TRACKPOSITION,0,MAKELPARAM(p.x,p.y+ui::d(22)));
  SendMessageW(cellTip_,TTM_TRACKACTIVATE,TRUE,reinterpret_cast<LPARAM>(&tip));
 }
 static LRESULT CALLBACK cellHover(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR data){
  auto& self=*reinterpret_cast<Window*>(data);
  if(w==self.controls_[Entries]&&(m==WM_SETFOCUS||m==WM_KEYUP)){
   const auto result=DefSubclassProc(w,m,a,b);
   const int row=ListView_GetNextItem(w,-1,LVNI_FOCUSED);
   RECT r{};
   if(row>=0&&(m==WM_SETFOCUS||a!=VK_ESCAPE)&&
      !self.cellText(static_cast<std::size_t>(row),StatusColumn,true).empty()&&
      ListView_GetSubItemRect(w,row,StatusColumn,LVIR_BOUNDS,&r))
    self.showCellTip(w,{(r.left+r.right)/2,(r.top+r.bottom)/2},true);
   else self.showCellTip(w,{},false);
   return result;
  }
  if(m==WM_MOUSEMOVE){
   TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};TrackMouseEvent(&track);
   self.showCellTip(w,{static_cast<short>(LOWORD(b)),static_cast<short>(HIWORD(b))},true);
  }else if(m==WM_KILLFOCUS||m==WM_KEYDOWN||m==WM_MOUSELEAVE||m==WM_MOUSEWHEEL||m==WM_VSCROLL||m==WM_LBUTTONDOWN)self.showCellTip(w,{},false);
  return DefSubclassProc(w,m,a,b);
 }
 static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){auto self=reinterpret_cast<Window*>(GetWindowLongPtrW(w,GWLP_USERDATA));if(m==WM_NCCREATE){self=reinterpret_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams);self->window_=w;SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}if(!self)return DefWindowProcW(w,m,a,b);try{return self->message(m,a,b);}catch(...){if(self->controls_[Status])SetWindowTextW(self->controls_[Status],L"The view could not be updated. Readings so far are kept; choose Refresh or Close.");return m==WM_CREATE?-1:m==WM_NCCREATE?FALSE:0;}}
public:
 std::size_t attentionCount()const{return visibleAttentionCount();}
 Window()=default;Window(const Window&)=delete;Window& operator=(const Window&)=delete;
 ~Window(){stopWorker();if(controller_&&controller_->busy())std::terminate();if(window_)DestroyWindow(window_);if(rows_)ImageList_Destroy(rows_);if(digits_)DeleteObject(digits_);for(auto& pair:icons_)if(pair.second)DestroyIcon(pair.second);}
 bool create(const Hooks& hooks={},const Environment& environment={},HWND owner=nullptr)noexcept{try{if(window_)return true;controller_=std::make_unique<Controller>(hooks);controller_->group([this](const Display& d){return facts(d);});environment_=environment;clipboard_=hooks.clipboard;INITCOMMONCONTROLSEX common{sizeof(common),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES|ICC_LINK_CLASS};InitCommonControlsEx(&common);WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=proc;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.hIcon=LoadIconW(cls.hInstance,MAKEINTRESOURCEW(1));cls.lpszClassName=L"Waymark.Processes.Native";if(!RegisterClassW(&cls)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS){error_=GetLastError();return false;}if(!CreateWindowExW(WS_EX_CONTROLPARENT,cls.lpszClassName,L"Waymark - WayMon",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1000,700,owner,nullptr,cls.hInstance,this)){if(!error_)error_=GetLastError();return false;}ui::initialSize(window_,1180,780);if(environment_.extras||environment_.trust)worker_=std::thread([this]{work();});return true;}catch(...){error_=ERROR_UNHANDLED_EXCEPTION;return false;}}
 HWND hwnd()const{return window_;}HWND control(Control id)const{return controls_[id];}Controller& controller(){return *controller_;}UINT dpi()const{return ui::dpi;}DWORD createError()const{return error_;}bool highContrast()const{return contrast_;}bool clipboardGuardInstalled()const{DWORD_PTR data=0;return controls_[Details]&&GetWindowSubclass(controls_[Details],editGuard,31,&data);}
 void inspectProcess(Identity identity){inspect_=identity;}
 void show(){if(window_)ShowWindow(window_,SW_SHOW);}void refresh(){controller_->refresh();render();}
 void pulse(){if(!window_)return;const bool changed=controller_->poll();if(controller_->closing()&&controller_->readyToDestroy()){DestroyWindow(window_);return;}if(changed)render();}
 bool translate(MSG* msg){if(!window_)return false;if(msg->message==WM_KEYDOWN&&(msg->hwnd==window_||IsChild(window_,msg->hwnd))){if(msg->wParam==VK_F5){SendMessageW(window_,WM_COMMAND,MAKEWPARAM(Base+Refresh,BN_CLICKED),0);return true;}if(msg->wParam==VK_ESCAPE){for(auto id:{RateCombo,FindScope,PaneCombo})if(SendMessageW(controls_[id],CB_GETDROPPEDSTATE,0,0))return false;if(controller_->busy()){controller_->cancel();render();}else SendMessageW(window_,WM_CLOSE,0,0);return true;}}return IsDialogMessageW(window_,msg)!=FALSE;}
};
}
