#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../process-provider/process_provider.hpp"
#include "../ui/controller.hpp"
#include "process_search.hpp"
#include "process_extras.hpp"
#include "process_groups.hpp"
#include <deque>
#include <set>
#include <unordered_map>
#include <tuple>
namespace processes_ui {
using Identity=process_core::Identity;using Knowledge=process_core::Knowledge;using Operation=startup_ui::Operation;
template<class T> using Value=process_provider::Value<T>;
enum class Pane {Details,Statistics,Threads,Modules,Services,Tcp,Handles,Environment};
inline Pane searchPane(SearchScope scope){
 return scope==SearchScope::Modules?Pane::Modules:scope==SearchScope::Services?Pane::Services:Pane::Handles;
}
inline const wchar_t* paneName(Pane p){static const wchar_t* names[]={L"Details",L"Statistics",L"Threads",L"Modules",L"Services",L"TCP/IP",L"Handles",L"Environment"};return names[static_cast<unsigned>(p)];}
enum class Type {Unknown,User,Service};
struct Meta {Value<std::wstring> user,signer;Type type=Type::Unknown;process_core::Safety safety;};
struct System {Value<double> cpu;Value<std::uint64_t> physicalUsed,physicalTotal,commitUsed,commitLimit,threads,handles,services,uptimeMs;extras::NetworkCounters network;};
struct Sample {process_provider::Frame frame;System system;std::map<Identity,Meta> metadata;std::uint64_t nowMs=0,topology=0;std::uint32_t processors=0;bool wholeMachine=false;};
struct Cell {std::wstring text;Knowledge state=Knowledge::Pending;DWORD error=0;bool sensitive=false;};
struct PaneRow {std::vector<Cell> cells;std::optional<process_core::ThreadIdentity> thread;};
struct PaneData {Identity target;Pane pane=Pane::Details;Knowledge state=Knowledge::Pending;DWORD error=0;std::uint64_t sampledMs=0;std::wstring source,limit;std::vector<std::wstring> columns;std::vector<PaneRow> rows;};
enum class EndState {ObservedExit,AlreadyExited,AcceptedExitUnconfirmed,Refused,Conflict,Denied,Failed,TreeComplete,TreePartial};
struct EndResult {Identity target;EndState state=EndState::Failed;std::wstring detail;bool requestIssued=false;std::wstring report;};
struct EndTarget {Identity identity;std::wstring path;};
using EndPlan=std::vector<EndTarget>;
inline constexpr std::size_t maxEndTree=64;
struct Hooks {std::function<Sample(const std::shared_ptr<Operation>&)> sample;std::function<PaneData(Identity,Pane,const std::shared_ptr<Operation>&)> details;std::function<EndResult(Identity,const std::wstring&,const std::shared_ptr<Operation>&)> end;
 std::function<EndResult(const EndPlan&,const std::shared_ptr<Operation>&)> endTree;
 std::function<SearchResult(const std::vector<process_provider::Entry>&,bool,SearchScope,const std::wstring&,
     const std::shared_ptr<Operation>&)> search;
 std::function<bool(const std::wstring&)> confirm,confirmTree,confirmClose,clipboard;};
enum class Rate {Paused=0,Fast=500,Normal=1000,Slow=5000};
struct GraphPoint {std::uint64_t at=0;std::optional<double> selectedCpu,systemCpu,selectedMemory,systemMemory,read,write,networkRx,networkTx;};
struct Display {process_provider::Entry entry;Meta meta;std::optional<double> cpu;bool stale=false,exited=false;std::uint64_t observed=0,firstSeen=0;};
enum class Sort {Name,Pid,Cpu,Memory};
// One line of the grouped list: a section header (no process), a program (alone, or folding several processes of the
// same program, with their sums) or, under an open fold, one of its processes.
struct Line {const Display* d=nullptr;int group=-1,depth=0;std::vector<const Display*> members;std::optional<double> cpu;std::optional<std::uint64_t> memory;bool open=true;std::wstring key;};
class Controller {
 enum class Kind {Sample,Details,End,Search};struct Completion {std::optional<Sample> sample;std::optional<PaneData> pane;std::optional<EndResult> end;std::optional<SearchResult> search;bool failed=false;};
 Hooks hooks_;std::future<Completion> work_;std::shared_ptr<Operation> operation_;Kind kind_=Kind::Sample;std::optional<std::pair<Identity,Pane>> queuedPane_;bool queuedSample_=false,closing_=false,showExited_=false,reveal_=false;Rate rate_=Rate::Normal;std::uint64_t countdown_=1000,now_=0,difference_=1500,detailGeneration_=0,workerGeneration_=0;std::wstring filter_,sampleMessage_,actionMessage_,actionNote_;Type type_=Type::Unknown;Sort sort_=Sort::Name;bool ascending_=true;std::function<double(const Display&)> rank_;std::function<bool(const Display&)> include_;std::uint64_t cadence_=1000;
 std::function<sections::Facts(const Display&)> facts_;std::vector<Line> lines_;std::set<int> closedGroups_;std::set<std::wstring> openFolds_;std::optional<int> header_;
 Sample last_;std::map<Identity,Display> rows_;std::vector<Display> unknown_;std::vector<const Display*> visible_;std::optional<Identity> selected_;std::optional<std::size_t> unknownSelected_;std::array<PaneData,8> panes_;Pane pane_=Pane::Details;process_core::History history_;std::map<Identity,process_core::CpuSample> baselines_;std::deque<GraphPoint> graphs_;std::optional<EndResult> lastEnd_;
 static std::wstring knowledge(Knowledge k){switch(k){case Knowledge::Known:return L"Available";case Knowledge::Pending:return L"Not read";case Knowledge::Denied:return L"Access denied";case Knowledge::Unsupported:return L"Not available";case Knowledge::Stale:return L"Out of date";default:return L"Could not read";}}
 static std::wstring plain(Knowledge k,DWORD error){if(k==Knowledge::Failed&&error&&error!=ERROR_UNHANDLED_EXCEPTION)return knowledge(k)+L" (Windows error "+std::to_wstring(error)+L")";return knowledge(k);}
 static std::wstring size(std::uint64_t b){wchar_t t[32];if(b>=1073741824ull)swprintf_s(t,L"%.1f GB",double(b)/1073741824.0);else if(b>=1048576ull)swprintf_s(t,L"%.1f MB",double(b)/1048576.0);else swprintf_s(t,L"%.0f KB",double(b)/1024.0);return t;}
 static std::wstring seconds(std::uint64_t ticks){wchar_t t[32];swprintf_s(t,L"%.2f s",double(ticks)/10000000.0);return t;}
 std::optional<SearchResult> searchResult_;
 template<class T> static std::wstring number(const Value<T>& v){return v.state==Knowledge::Known&&v.value?std::to_wstring(*v.value):knowledge(v.state);}
 template<class T> static std::wstring percent(const Value<T>& v){if(v.state!=Knowledge::Known||!v.value)return knowledge(v.state);wchar_t t[32];swprintf_s(t,L"%.1f%%",double(*v.value));return t;}
 template<class T> static std::wstring bytes(const Value<T>& v){if(v.state!=Knowledge::Known||!v.value)return knowledge(v.state);wchar_t t[32];const double b=double(*v.value);if(b>=1073741824.0)swprintf_s(t,L"%.1f GB",b/1073741824.0);else swprintf_s(t,L"%.0f MB",b/1048576.0);return t;}
 template<class T> static std::wstring uptime(const Value<T>& v){if(v.state!=Knowledge::Known||!v.value)return knowledge(v.state);const auto m=(unsigned long long)(*v.value)/60000ull;wchar_t t[48];swprintf_s(t,L"%llu d %llu h %llu min",m/1440ull,m/60ull%24ull,m%60ull);return t;}
 static std::wstring string(const Value<std::wstring>& v){return v.state==Knowledge::Known&&v.value?*v.value:knowledge(v.state);}
 const Display* chosen()const{if(selected_){const auto found=rows_.find(*selected_);return found==rows_.end()?nullptr:&found->second;}return unknownSelected_&&*unknownSelected_<unknown_.size()?&unknown_[*unknownSelected_]:nullptr;}
 void rebuild(){std::vector<const Display*> next;const auto add=[&](const Display& d){if((d.exited&&!showExited_)||(type_!=Type::Unknown&&d.meta.type!=type_)||(include_&&!include_(d)))return;const auto text=d.entry.snapshotName+L" "+std::to_wstring(d.entry.pid)+L" "+string(d.entry.image)+L" "+string(d.meta.user)+L" "+string(d.meta.signer);if(filter_.empty()||searchMatch(text,filter_))next.push_back(&d);};for(const auto& pair:rows_)add(pair.second);for(const auto& d:unknown_)add(d);
  std::unordered_map<const Display*,double> ranks;if(rank_){ranks.reserve(next.size());for(const auto* d:next)ranks.emplace(d,rank_(*d));} // one rank per row per sort
  const auto before=[&](const Display* a,const Display* b){if(rank_){const double x=ranks.at(a),y=ranks.at(b);if(x!=y)return x>y;}int cmp=0;if(sort_==Sort::Pid)cmp=a->entry.pid<b->entry.pid?-1:a->entry.pid>b->entry.pid?1:0;else if(sort_==Sort::Cpu){if(bool(a->cpu)!=bool(b->cpu))return bool(a->cpu);if(a->cpu)cmp=*a->cpu<*b->cpu?-1:*a->cpu>*b->cpu?1:0;}else if(sort_==Sort::Memory){const bool x=a->entry.memory.state==Knowledge::Known&&a->entry.memory.value,y=b->entry.memory.state==Knowledge::Known&&b->entry.memory.value;if(x!=y)return x;if(x)cmp=a->entry.memory.value->workingSet<b->entry.memory.value->workingSet?-1:a->entry.memory.value->workingSet>b->entry.memory.value->workingSet?1:0;}else{cmp=_wcsicmp(a->entry.snapshotName.c_str(),b->entry.snapshotName.c_str());if(!cmp)cmp=a->entry.snapshotName.compare(b->entry.snapshotName);}if(cmp)return ascending_?cmp<0:cmp>0;if(a->entry.pid!=b->entry.pid)return a->entry.pid<b->entry.pid;return a->entry.identity.value&&b->entry.identity.value?*a->entry.identity.value<*b->entry.identity.value:bool(a->entry.identity.value);};
  std::stable_sort(next.begin(),next.end(),before);visible_.swap(next);
  lines_.clear();if(grouped())lay(before);
 }
 static std::optional<std::uint64_t> workingSet(const Display& d){if(d.entry.memory.state==Knowledge::Known&&d.entry.memory.value)return d.entry.memory.value->workingSet;return {};}
 static void add(Line& l,const Display& d){l.members.push_back(&d);if(d.exited)return;/* an exited process keeps its last reading; it is not running, so it is not in the sums */if(d.cpu)l.cpu=l.cpu.value_or(0.0)+*d.cpu;if(const auto m=workingSet(d))l.memory=l.memory.value_or(0)+*m;}
 // The program's first process: the one whose parent is not another of them, else the oldest.
 static const Display* root(const std::vector<const Display*>& members){
  std::set<DWORD> pids;for(const auto* d:members)pids.insert(d->entry.pid);const Display* best=nullptr;
  const auto created=[](const Display* d){return d->entry.identity.value?d->entry.identity.value->creation:~0ull;};
  for(const auto* d:members){const bool top=!pids.count(d->entry.parentPidUnverified)||d->entry.parentPidUnverified==d->entry.pid;
   if(!best){best=d;continue;}const bool bestTop=!pids.count(best->entry.parentPidUnverified)||best->entry.parentPidUnverified==best->entry.pid;
   if(top!=bestTop){if(top)best=d;continue;}if(created(d)<created(best))best=d;}
  return best;
 }
 // Sections in a fixed order; inside each, programs in the chosen sort (CPU and memory by their sums). A search opens
 // every section and fold so each match shows.
 template<class Before> void lay(const Before& before){
  const bool searching=!filter_.empty();std::array<std::vector<std::pair<const Display*,std::wstring>>,sections::count> bins;
  // A program with a window is an app with all its processes (a browser's helpers have no window of their own).
  std::vector<std::tuple<const Display*,sections::Group,std::wstring>> sorted;std::set<std::wstring> apps;
  for(const auto* d:visible_){const auto f=facts_(*d);const auto g=sections::classify(f);auto key=sections::foldKey(f);if(g==sections::Group::Apps)apps.insert(key);sorted.emplace_back(d,g,std::move(key));}
  for(auto& [d,g,key]:sorted){const auto at=g!=sections::Group::System&&apps.count(key)?sections::Group::Apps:g;bins[static_cast<std::size_t>(at)].push_back({d,std::move(key)});}
  for(int g=0;g<sections::count;++g){const auto& bin=bins[static_cast<std::size_t>(g)];if(bin.empty())continue;
   Line header;header.group=g;for(const auto& item:bin)add(header,*item.first);header.open=searching||!closedGroups_.count(g);lines_.push_back(std::move(header));
   if(!lines_.back().open)continue;
   std::vector<Line> programs;std::map<std::wstring,std::size_t> index;
   for(const auto& [d,key]:bin){const auto found=index.find(key);if(found==index.end()){index.emplace(key,programs.size());Line l;l.group=g;l.key=std::to_wstring(g)+L"|"+key;programs.push_back(std::move(l));}add(programs[index[key]],*d);}
   for(auto& l:programs){l.d=l.members.size()>1?root(l.members):l.members.front();l.open=searching||openFolds_.count(l.key);}
   if(sort_==Sort::Cpu||sort_==Sort::Memory)std::stable_sort(programs.begin(),programs.end(),[&](const Line& a,const Line& b){
    /* one rule for single processes and folded programs: their running sums, then the list's own order */
    const auto x=sort_==Sort::Cpu?a.cpu:a.memory?std::optional<double>(double(*a.memory)):std::nullopt,y=sort_==Sort::Cpu?b.cpu:b.memory?std::optional<double>(double(*b.memory)):std::nullopt;
    if(bool(x)!=bool(y))return bool(x);if(x&&*x!=*y)return ascending_?*x<*y:*x>*y;return before(a.d,b.d);});
   for(auto& l:programs){const bool fold=l.members.size()>1&&l.open;std::vector<const Display*> rest;if(fold)for(const auto* d:l.members)if(d!=l.d)rest.push_back(d);
    lines_.push_back(std::move(l));for(const auto* d:rest){Line m;m.d=d;m.group=g;m.depth=1;add(m,*d);lines_.push_back(std::move(m));}}
  }
 }
 bool grouped()const{return facts_&&!rank_&&!include_;}
 const Display* at(std::size_t n)const{if(grouped())return n<lines_.size()?lines_[n].d:nullptr;return n<visible_.size()?visible_[n]:nullptr;}
 template<class F> bool start(Kind kind,F task)noexcept{try{auto control=std::make_shared<Operation>();auto pending=std::async(std::launch::async,[control,task=std::move(task)]{try{return task(control);}catch(...){Completion c;c.failed=true;return c;}});kind_=kind;operation_=std::move(control);workerGeneration_=detailGeneration_;work_=std::move(pending);return true;}catch(...){sampleMessage_=L"Worker could not start. Existing observations retained.";return false;}}
 bool startSample()noexcept{try{if(!hooks_.sample){sampleMessage_=L"Sampler not connected. No processes queried.";return false;}auto fn=hooks_.sample;return start(Kind::Sample,[fn=std::move(fn)](const std::shared_ptr<Operation>& op){Completion c;c.sample=fn(op);return c;});}catch(...){sampleMessage_=L"Sampler hook copy failed. Retry.";return false;}}
 PaneData builtin(Identity id,Pane pane)const{
  PaneData out;out.target=id;out.pane=pane;out.columns={L"Field",L"Value"};
  const auto found=rows_.find(id);if(found==rows_.end()){out.state=Knowledge::Stale;out.limit=L"This process is no longer running.";return out;}
  const auto& display=found->second;const auto& e=display.entry;out.state=display.stale?Knowledge::Stale:Knowledge::Known;out.sampledMs=display.observed;
  if(display.stale)out.limit=L"These values are out of date. Refresh to read them again.";
  const auto add=[&](std::wstring name,std::wstring value,Knowledge state=Knowledge::Known,DWORD error=0){out.rows.push_back({{{std::move(name),Knowledge::Known,0,false},{std::move(value),state,error,false}}, {}});};
  if(pane==Pane::Details){add(L"Name",e.snapshotName);add(L"PID",std::to_wstring(id.pid));add(L"Path",string(e.image),e.image.state,e.image.error);{std::wstring parent=L"PID "+std::to_wstring(e.parentPidUnverified)+L" (not running now)";for(const auto& pair:rows_)if(!pair.second.exited&&pair.second.entry.pid==e.parentPidUnverified){parent=pair.second.entry.snapshotName+L" (PID "+std::to_wstring(e.parentPidUnverified)+L")";break;}add(L"Parent",parent);}add(L"Session",number(e.session),e.session.state,e.session.error);}
  else{
   if(e.times.state==Knowledge::Known&&e.times.value){add(L"Kernel CPU time",seconds(e.times.value->kernel100ns));add(L"User CPU time",seconds(e.times.value->user100ns));}else add(L"CPU time",knowledge(e.times.state),e.times.state,e.times.error);
   if(e.memory.state==Knowledge::Known&&e.memory.value){add(L"Memory in use",size(e.memory.value->workingSet));add(L"Peak memory in use",size(e.memory.value->peakWorkingSet));add(L"Private memory",size(e.memory.value->privateCommitted));add(L"Page faults",std::to_wstring(e.memory.value->pageFaults));}else add(L"Memory",knowledge(e.memory.state),e.memory.state,e.memory.error);
   if(e.io.state==Knowledge::Known&&e.io.value){add(L"Disk and device I/O (read / write / other)",size(e.io.value->readBytes)+L" / "+size(e.io.value->writeBytes)+L" / "+size(e.io.value->otherBytes));add(L"I/O operations (read / write / other)",std::to_wstring(e.io.value->readOperations)+L" / "+std::to_wstring(e.io.value->writeOperations)+L" / "+std::to_wstring(e.io.value->otherOperations));}else add(L"Disk and device I/O",knowledge(e.io.state),e.io.state,e.io.error);
   add(L"Handles",number(e.handles),e.handles.state,e.handles.error);
  }return out;
 }
 bool requestDetails(Identity id,Pane pane)noexcept{try{if(pane==Pane::Details||pane==Pane::Statistics){panes_[static_cast<unsigned>(pane)]=builtin(id,pane);return false;}if(!hooks_.details){panes_[static_cast<unsigned>(pane)]=PaneData{id,pane,Knowledge::Unsupported,ERROR_NOT_SUPPORTED,0,L"",L"This view is not available here.",{}, {}};return false;}auto fn=hooks_.details;return start(Kind::Details,[fn=std::move(fn),id,pane](const std::shared_ptr<Operation>& op){Completion c;c.pane=fn(id,pane,op);return c;});}catch(...){panes_[static_cast<unsigned>(pane)].state=Knowledge::Failed;return false;}}
 void ingest(Sample sample){if(sample.frame.state==process_provider::State::Failed||sample.frame.state==process_provider::State::Denied||sample.frame.state==process_provider::State::Canceled){for(auto& pair:rows_)pair.second.stale=true;last_.system.network={};sampleMessage_=L"Process sample failed or was refused (Windows error "+std::to_wstring(sample.frame.error)+L"). Existing observations are stale; retry.";return;}if(sample.frame.rows.size()>100000||sample.nowMs<now_)throw std::runtime_error("invalid sample");auto history=history_;std::vector<Identity> ids;std::map<Identity,Display> next=rows_;std::vector<Display> unknown;auto baselines=baselines_;for(auto& pair:next)if(!pair.second.exited)pair.second.stale=true;
  for(const auto& e:sample.frame.rows){Display d;d.entry=e;d.observed=sample.nowMs;if(e.identity.state!=Knowledge::Known||!e.identity.value){unknown.push_back(std::move(d));continue;}const auto id=*e.identity.value;d.firstSeen=sample.nowMs;const auto oldRow=rows_.find(id);if(oldRow!=rows_.end())d.firstSeen=oldRow->second.firstSeen;if(id.pid!=e.pid)throw std::runtime_error("PID mismatch");ids.push_back(id);const auto meta=sample.metadata.find(id);if(meta!=sample.metadata.end())d.meta=meta->second;if(e.safety.assessment!=Knowledge::Pending)d.meta.safety=e.safety;if(e.times.state==Knowledge::Known&&e.times.value){const auto& t=*e.times.value;process_core::CpuSample value{id,t.monotonic100ns,t.kernel100ns,t.user100ns,sample.topology,sample.processors,sample.wholeMachine};const auto previous=baselines.find(id);if(previous!=baselines.end())d.cpu=process_core::cpu(previous->second,value).percent;baselines[id]=value;}next[id]=std::move(d);}
  const auto update=history.update(ids,sample.nowMs,sample.frame.enumerationComplete&&sample.frame.identitiesComplete);if(!update.accepted)throw std::runtime_error("contradictory identity");for(const auto& id:update.exited){const auto found=next.find(id);if(found!=next.end()){found->second.exited=true;found->second.stale=true;found->second.observed=sample.nowMs;}baselines.erase(id);}std::set<Identity> retained(history.current().begin(),history.current().end());for(const auto& e:history.exited())retained.insert(e.id);for(auto i=next.begin();i!=next.end();)if(!retained.count(i->first))i=next.erase(i);else ++i;
  GraphPoint point;point.at=sample.nowMs;if(sample.system.cpu.state==Knowledge::Known)point.systemCpu=sample.system.cpu.value;if(sample.system.physicalUsed.state==Knowledge::Known&&sample.system.physicalUsed.value)point.systemMemory=static_cast<double>(*sample.system.physicalUsed.value)/1048576.0;if(selected_){const auto i=next.find(*selected_);if(i!=next.end()&&!i->second.exited&&!i->second.stale){point.selectedCpu=i->second.cpu;if(i->second.entry.memory.value&&i->second.entry.memory.state==Knowledge::Known)point.selectedMemory=static_cast<double>(i->second.entry.memory.value->workingSet)/1048576.0;const auto old=rows_.find(*selected_);if(old!=rows_.end()&&!old->second.stale&&old->second.observed==now_&&old->second.entry.io.state==Knowledge::Known&&i->second.entry.io.state==Knowledge::Known&&old->second.entry.io.value&&i->second.entry.io.value&&sample.nowMs>now_){const auto r=process_core::delta(old->second.entry.io.value->readBytes,i->second.entry.io.value->readBytes),w=process_core::delta(old->second.entry.io.value->writeBytes,i->second.entry.io.value->writeBytes);if(r)point.read=static_cast<double>(*r)*1000.0/static_cast<double>(sample.nowMs-now_);if(w)point.write=static_cast<double>(*w)*1000.0/static_cast<double>(sample.nowMs-now_);}}}
  if(const auto rate=extras::networkRate(last_.system.network,sample.system.network,verdicts::gapLimit(cadence_))){
   point.networkRx=rate->first;point.networkTx=rate->second;
  }
  auto graphs=graphs_;graphs.push_back(point);while(graphs.size()>2)graphs.pop_front(); /* the window keeps its own chart history; only the newest points are read */history_=std::move(history);rows_.swap(next);unknown_.swap(unknown);baselines_.swap(baselines);graphs_.swap(graphs);now_=sample.nowMs;last_=std::move(sample);unknownSelected_.reset();sampleMessage_.clear();visible_.clear();rebuild();if(selected_&&(pane_==Pane::Details||pane_==Pane::Statistics))panes_[static_cast<unsigned>(pane_)]=builtin(*selected_,pane_);
 }
public:
 explicit Controller(Hooks h={}):hooks_(std::move(h)){}~Controller(){if(busy())std::terminate();}
 bool busy()const{return work_.valid();}bool issued()const{return operation_&&operation_->phase.load()==startup_ui::Phase::Committing;}bool canCancel()const{return busy()&&(!issued()||(kind_==Kind::End&&!operation_->stopWaiting.load()));}bool closing()const{return closing_;}
 bool refresh(bool manual=true)noexcept{if(closing_)return false;if(busy()){queuedSample_=true;if(manual&&kind_==Kind::Sample)operation_->cancel();return true;}return startSample();}
 void rate(Rate r){if(rate_==Rate::Paused&&r!=Rate::Paused)baselines_.clear();rate_=r;countdown_=static_cast<unsigned>(r);if(r==Rate::Paused){baselines_.clear();last_.system.network={};}else cadence_=countdown_;}Rate rate()const{return rate_;}std::uint64_t cadence()const{return cadence_;}
 void tick(std::uint64_t elapsed){if(rate_==Rate::Paused||closing_)return;if(elapsed>=countdown_){countdown_=static_cast<unsigned>(rate_);refresh(false);}else countdown_-=elapsed;}
 bool poll()noexcept{if(!busy())return false;Completion done;const auto kind=kind_;const auto generation=workerGeneration_;const bool cancelled=operation_->cancelled();try{if(work_.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return false;done=work_.get();if(done.failed)throw std::runtime_error("worker");if(kind==Kind::Sample){if(!cancelled&&done.sample)ingest(std::move(*done.sample));}else if(kind==Kind::Details){if(done.pane&&selected_&&generation==detailGeneration_&&done.pane->target==*selected_&&done.pane->pane==pane_){if(done.pane->rows.size()>100000||done.pane->columns.size()>16)throw std::runtime_error("pane bounds");panes_[static_cast<unsigned>(pane_)]=std::move(*done.pane);}}else if(kind==Kind::Search){if(done.search&&generation==detailGeneration_){searchResult_=std::move(done.search);actionNote_=actionMessage_=L"Find results are in Details.";}}else if(done.end){lastEnd_=done.end;if(done.end->requestIssued||done.end->state==EndState::AlreadyExited)queuedSample_=true;actionNote_=actionMessage_=done.end->detail;if(done.end->report.empty())actionMessage_+=std::wstring(L" ")+(done.end->state==EndState::ObservedExit?L"Exit observed.":done.end->state==EndState::AcceptedExitUnconfirmed?L"Request accepted; exit is unconfirmed.":done.end->state==EndState::AlreadyExited?L"Already exited; no new termination.":L"No verified new exit. Inspect outcome.");}}
  catch(...){if(kind==Kind::Details){auto& p=panes_[static_cast<unsigned>(pane_)];p.state=Knowledge::Failed;p.error=ERROR_UNHANDLED_EXCEPTION;}else if(kind==Kind::Search)actionNote_=actionMessage_=L"Find could not complete.";else if(kind==Kind::End)actionNote_=actionMessage_=issued()?L"End request may have been issued; exit unconfirmed. Refresh to inspect.":L"End operation failed before a verified request.";else {for(auto& pair:rows_)pair.second.stale=true;last_.system.network={};sampleMessage_=L"Sample failed. Previous data is stale; retry.";}}
  operation_.reset();if(!closing_){if(queuedPane_){const auto request=*queuedPane_;queuedPane_.reset();if(selected_&&request.first==*selected_)requestDetails(request.first,request.second);}else if(queuedSample_){queuedSample_=false;startSample();}}return true;}
 bool cancel()noexcept{queuedPane_.reset();queuedSample_=false;if(!busy())return false;if(kind_==Kind::Details)++detailGeneration_;if(operation_->cancel())return true;return kind_==Kind::End&&issued()&&!operation_->stopWaiting.exchange(true);}
 bool requestClose()noexcept{if(!busy())return true;if(closing_)return false;try{if(!hooks_.confirmClose||!hooks_.confirmClose(issued()?L"Stop waiting and close? The End request is already in progress.":L"Cancel the read/pre-request work and close after it drains?"))return false;closing_=true;cancel();}catch(...){sampleMessage_=L"Close confirmation failed; work retained.";}return false;}
 bool readyToDestroy()const{return !busy();}
 void filter(const std::wstring& text){filter_=text;rebuild();}void type(Type t){type_=t;rebuild();}void sort(Sort s){rank_=nullptr;ascending_=sort_==s?!ascending_:true;sort_=s;rebuild();}void view(std::function<double(const Display&)> by,std::function<bool(const Display&)> include={}){
  rank_=std::move(by);include_=std::move(include);updateView();
 }
 void updateView(){
  rebuild();
  if(!include_)return;
  const auto* d=chosen();if(d&&include_(*d))return;
  if(!selected_&&!unknownSelected_)return;
  selected_.reset();unknownSelected_.reset();reveal_=false;queuedPane_.reset();++detailGeneration_;
  if(busy()&&kind_==Kind::Details)operation_->cancel();
 }void showExited(bool b){showExited_=b;rebuild();}void difference(std::uint64_t ms){difference_=ms;}std::uint64_t difference()const{return difference_;}
 const Display* row(std::size_t n)const{return at(n);}
 // Number of list lines: processes, plus section headers and folded programs when grouped. count() stays the number of processes.
 std::size_t lines()const{return grouped()?lines_.size():visible_.size();}const Line* line(std::size_t n)const{return grouped()&&n<lines_.size()?&lines_[n]:nullptr;}
 // Sections and folding for All processes: facts says what WayMon knows of a process (window, service, path).
 void group(std::function<sections::Facts(const Display&)> facts){if(!facts_&&facts)for(int g=0;g<sections::count;++g)if(sections::startsClosed(static_cast<sections::Group>(g)))closedGroups_.insert(g);facts_=std::move(facts);rebuild();}
 // Opens or closes a section header or a folded program; false for a plain process line.
 bool toggle(std::size_t n){const auto* l=line(n);if(!l)return false;if(!l->d){if(!closedGroups_.erase(l->group))closedGroups_.insert(l->group);}else if(l->members.size()>1&&l->depth==0){if(!openFolds_.erase(l->key))openFolds_.insert(l->key);}else return false;rebuild();return true;}
 bool open(std::size_t n)const{const auto* l=line(n);return l&&l->open;}const Display* current()const{return chosen();}const System& system()const{return last_.system;}
 bool isNew(const Display& d)const{return difference_&&now_>=d.firstSeen&&now_-d.firstSeen<difference_;}
 std::uint64_t sampledAt()const{return now_;}
 template<class F> void eachVisible(F visit)const{for(const auto* d:visible_)visit(*d);}
 template<class F> void eachRow(F visit)const{for(const auto& pair:rows_)visit(pair.second);for(const auto& d:unknown_)visit(d);}
 std::size_t running()const{std::size_t n=unknown_.size();for(const auto& pair:rows_)if(!pair.second.exited)++n;return n;}
 std::size_t attention()const{std::size_t n=unknown_.size();for(const auto& pair:rows_){const auto s=pair.second.entry.image.state;if(!pair.second.exited&&(s==Knowledge::Denied||s==Knowledge::Failed))++n;}return n;}
 std::size_t count()const{return visible_.size();}const std::deque<GraphPoint>& graphs()const{return graphs_;}const std::deque<process_core::Exit>& history()const{return history_.exited();}
 void select(std::size_t n){if(const auto* l=line(n);l&&!l->d){if(header_==l->group&&!selected_&&!unknownSelected_)return;header_=l->group;selected_.reset();unknownSelected_.reset();graphs_.clear();reveal_=false;++detailGeneration_;for(auto& p:panes_)p={};if(busy()&&(kind_==Kind::Details||kind_==Kind::Search))operation_->cancel();return;}
  const auto* d=at(n);if(!d)return;header_.reset();const auto id=d->entry.identity.state==Knowledge::Known?d->entry.identity.value:std::optional<Identity>{};if(id==selected_&&id)return;selected_=id;graphs_.clear();unknownSelected_.reset();if(!id)for(std::size_t i=0;i<unknown_.size();++i)if(&unknown_[i]==d)unknownSelected_=i;reveal_=false;++detailGeneration_;for(auto& p:panes_)p={};if(busy()&&(kind_==Kind::Details||kind_==Kind::Search))operation_->cancel();requestPane(pane_);}
 bool selectIdentity(Identity id){
  const auto found=rows_.find(id);
  if(found==rows_.end()||found->second.stale||found->second.exited)return false;
  const auto* wanted=&found->second;
  // Make a hidden section and, if necessary, its folded program visible before selecting the exact row.
  for(unsigned pass=0;pass<3;++pass){
   bool opened=false;
   for(std::size_t i=0;i<lines();++i){
    if(at(i)==wanted){select(i);return true;}
    const auto* l=line(i);
    if(l&&!l->open&&std::find(l->members.begin(),l->members.end(),wanted)!=l->members.end()){
     opened=toggle(i);break;
    }
   }
   if(!opened)break;
  }
  return false;
 }
 std::optional<Identity> selected()const{return selected_;}
 std::optional<std::size_t> selectedRow()const{const auto total=lines();for(std::size_t n=0;n<total;++n){if(grouped()&&header_&&!selected_&&!lines_[n].d&&lines_[n].group==*header_)return n;const auto* d=at(n);if(selected_&&d&&d->entry.identity.value&&*d->entry.identity.value==*selected_)return n;}return {};}
 void requestPane(Pane p){if(static_cast<unsigned>(p)>7)return;pane_=p;reveal_=false;searchResult_.reset();++detailGeneration_;if(!selected_){auto& data=panes_[static_cast<unsigned>(p)];data.state=Knowledge::Unsupported;data.limit=L"Windows did not identify this process clearly, so its details cannot be shown.";return;}if(busy()){queuedPane_={{*selected_,p}};if(kind_==Kind::Details||kind_==Kind::Search)operation_->cancel();}else requestDetails(*selected_,p);}
 Pane pane()const{return pane_;}const PaneData& paneData()const{return panes_[static_cast<unsigned>(pane_)];}void reveal(bool b){reveal_=b;}bool revealed()const{return reveal_;}
 std::wstring cell(std::size_t row,unsigned col)const{const auto* found=at(row);if(!found)return {};const auto& d=*found;switch(col){case 0:return startup_ui::safeText(d.entry.snapshotName+(d.exited?L" (exited)":d.stale?L" (out of date)":difference_&&now_-d.firstSeen<difference_?L" (new)":L""));case 1:return std::to_wstring(d.entry.pid);case 2:{if(!d.cpu)return L"Unknown";wchar_t value[32]{};swprintf_s(value,L"%.1f",*d.cpu);return value;}case 3:return d.entry.memory.value&&d.entry.memory.state==Knowledge::Known?std::to_wstring(d.entry.memory.value->workingSet/1024):L"Unknown";case 4:return startup_ui::safeText(string(d.entry.image));case 5:return startup_ui::safeText(string(d.meta.signer));default:return startup_ui::safeText(string(d.meta.user));}}
 std::wstring paneCell(std::size_t row,std::size_t col,bool full=false)const{const auto& p=paneData();if(row>=p.rows.size()||col>=p.rows[row].cells.size())return {};const auto& c=p.rows[row].cells[col];if(c.sensitive&&!reveal_&&!full)return L"Hidden — choose Reveal to show";if(c.state==Knowledge::Known)return startup_ui::safeText(c.text);return startup_ui::safeText(c.text.empty()||c.text==knowledge(c.state)?plain(c.state,c.error):c.text+L" — "+plain(c.state,c.error));}
 std::wstring details(bool full=false)const{
  if(searchResult_){
   const auto& found=*searchResult_;
   auto text=std::wstring(L"Find — ")+searchName(found.scope)+L"\r\n"+
    std::to_wstring(found.hits.size())+L" matches · "+std::to_wstring(found.examined)+L" examined · "+
    std::to_wstring(found.denied)+L" denied · "+std::to_wstring(found.incomplete)+L" incomplete";
   if(found.cancelled)text+=L" · Cancelled";
   else if(found.limited)text+=L" · Coverage limited";
   for(const auto& hit:found.hits)
    text+=L"\r\n"+hit.process+L" (PID "+std::to_wstring(hit.pid)+L") · "+hit.field+L" · "+
      (hit.sensitive&&!reveal_&&!full?L"Hidden — choose Reveal to show":hit.value);
   return startup_ui::safeText(text);
  }
  std::wstring out;const auto& p=paneData();if(!selected_&&p.state==Knowledge::Pending&&p.limit.empty())return L"Select a process to see its details.";if(p.state==Knowledge::Pending)out+=L"Reading…\r\n";else if(p.state!=Knowledge::Known)out+=plain(p.state,p.error)+L".\r\n";{auto note=p.limit;note.erase(0,note.find_first_not_of(L" \r\n"));if(!note.empty())out+=note+L"\r\n";}const bool pairs=p.columns.size()==2&&p.columns[0]==L"Field"&&p.columns[1]==L"Value";for(std::size_t r=0;r<p.rows.size();++r){if(!out.empty())out+=L"\r\n";if(pairs&&p.rows[r].cells.size()==2){out+=paneCell(r,0,full)+L":\t"+paneCell(r,1,full);continue;}for(std::size_t c=0;c<p.rows[r].cells.size();++c){if(c)out+=L" · ";if(c<p.columns.size())out+=p.columns[c]+L": ";out+=paneCell(r,c,full);}}if(lastEnd_&&!lastEnd_->report.empty())out+=L"\r\n\r\nLast tree result\r\n"+lastEnd_->report;return startup_ui::safeText(out);}
 bool hasClipboard()const{return static_cast<bool>(hooks_.clipboard);}
 bool showingSearch()const{return searchResult_.has_value();}
 void clearSearch(){searchResult_.reset();reveal_=false;if(busy()&&kind_==Kind::Search){++detailGeneration_;operation_->cancel();}}
 bool canSearch()const{return !busy()&&!closing_&&hooks_.search&&!last_.frame.rows.empty();}
 bool find(SearchScope scope,std::wstring query)noexcept{
  try{
   if(!canSearch()||query.empty()||query.size()>maxSearchQuery||static_cast<unsigned>(scope)>4)return false;
   const auto count=(std::min)(last_.frame.rows.size(),maxSearchTargets);
   std::vector<process_provider::Entry> targets(last_.frame.rows.begin(),last_.frame.rows.begin()+count);
   const bool limited=!last_.frame.enumerationComplete||count!=last_.frame.rows.size();
   auto search=hooks_.search;
   searchResult_.reset();reveal_=false;
   return start(Kind::Search,[targets=std::move(targets),limited,scope,query=std::move(query),search=std::move(search)](const auto& op){
    op->deadline=GetTickCount64()+5000;
    Completion done;done.search=search(targets,limited,scope,query,op);return done;
   });
  }catch(...){actionNote_=actionMessage_=L"Could not start Find.";return false;}
 }
 bool copy()noexcept{try{const bool copied=hooks_.clipboard&&hooks_.clipboard(details(true));actionNote_=actionMessage_=copied?L"Details copied.":L"Copy did not complete. Retry or select visible text.";return copied;}catch(...){actionNote_=actionMessage_=L"Copy did not complete.";return false;}}
 bool canEnd()const{
  const auto* d=chosen();
  return !busy()&&!closing_&&!searchResult_&&selected_&&selectedRow()&&d&&!d->stale&&!d->exited&&
    d->entry.image.state==Knowledge::Known&&d->entry.image.value&&!d->entry.image.value->empty()&&
    hooks_.end&&process_core::endPolicy(d->meta.safety,false)==process_core::ActionDecision::NeedsConfirmation;
 }
 bool canEndTree()const{
  return canEnd()&&hooks_.endTree&&hooks_.confirmTree&&last_.frame.enumerationComplete;
 }
 bool endTree()noexcept{
  try{
   if(!canEndTree())return false;
   const auto root=*selected_;
   std::map<DWORD,std::vector<const process_provider::Entry*>> children;
   const process_provider::Entry* selected=nullptr;
   for(const auto& row:last_.frame.rows){
    if(row.identity.value&&*row.identity.value==root)selected=&row;
    children[row.parentPidUnverified].push_back(&row);
   }
   EndPlan plan;
   std::set<DWORD> visited;
   const auto visit=[&](const auto& descend,const process_provider::Entry& row)->bool{
    if(row.identity.state!=Knowledge::Known||!row.identity.value||row.pid!=row.identity.value->pid||
        !row.pid||!row.identity.value->creation||row.image.state!=Knowledge::Known||!row.image.value||
        row.image.value->empty()||process_core::endPolicy(row.safety,false)!=process_core::ActionDecision::NeedsConfirmation||
        visited.size()>=maxEndTree||!visited.insert(row.pid).second)return false;
    const auto found=children.find(row.pid);
    if(found!=children.end())for(const auto* child:found->second){
     if(child->identity.state==Knowledge::Known&&child->identity.value&&
         child->identity.value->creation<row.identity.value->creation)continue;
     if(!child->identity.value||child->identity.value->creation==row.identity.value->creation||!descend(descend,*child))
      return false;
    }
    plan.push_back({*row.identity.value,*row.image.value});
    return true;
   };
   if(!selected||!visit(visit,*selected)){
    actionNote_=actionMessage_=L"Tree review stopped. A descendant is protected, ambiguous, unavailable, or exceeds the 64-process review limit.";
    return false;
   }
   if(plan.size()==1){actionNote_=actionMessage_=L"The current sample shows no descendants. Use End process for the selected process.";return false;}
   std::wstring review=L"Review "+std::to_wstring(plan.size())+L" processes in child-to-parent order. Unsaved work may be lost.\r\n";
   for(const auto& item:plan)
    review+=L"\r\nPID "+std::to_wstring(item.identity.pid)+L" / creation "+std::to_wstring(item.identity.creation)+L"\r\n"+item.path+L"\r\n";
   if(review.size()>512*1024){actionNote_=actionMessage_=L"The complete tree review exceeds the display limit.";return false;}
   if(!hooks_.confirmTree(startup_ui::safeText(review))||closing_)return false;
   if(busy()){actionNote_=actionMessage_=L"WayMon was still reading when End tree was confirmed, so nothing was sent. Try End tree again.";return false;}
   auto action=hooks_.endTree;
   return start(Kind::End,[root,plan=std::move(plan),action=std::move(action)](const std::shared_ptr<Operation>& op){
    Completion result;result.end=action(plan,op);
    if(!(result.end->target==root))result.end=EndResult{root,EndState::Conflict,L"Action target identity mismatch",false};
    return result;
   });
  }catch(...){actionNote_=actionMessage_=L"Could not prepare the process tree review.";return false;}
 }
 // The newest action outcome, once: the window shows it on the status line, which stays visible while a process is selected.
 std::wstring takeActionNote(){std::wstring note;note.swap(actionNote_);return note;}
 bool end()noexcept{
  try{
   if(!canEnd())return false;
   const auto target=*selected_;
   const auto path=*chosen()->entry.image.value;
   const auto prompt=startup_ui::safeText(L"End this process? Unsaved work may be lost.\r\n"+chosen()->entry.snapshotName+
       L"\r\nPID "+std::to_wstring(target.pid)+L" / creation "+std::to_wstring(target.creation)+L"\r\n"+path);
   if(!hooks_.confirm||!hooks_.confirm(prompt)||closing_)return false;
   // A refresh can start while the confirmation is open; say so rather than drop the confirmed request without a word.
   if(busy()){actionNote_=actionMessage_=L"WayMon was still reading when End was confirmed, so nothing was sent. Try End process again.";return false;}
   auto action=hooks_.end;
   return start(Kind::End,[target,path,action=std::move(action)](const std::shared_ptr<Operation>& op){
    Completion result;result.end=action(target,path,op);
    if(!(result.end->target==target))result.end=EndResult{target,EndState::Conflict,L"Action target identity mismatch",false};
    return result;
   });
  }catch(...){actionNote_=actionMessage_=L"End confirmation/setup failed; no verified request.";return false;}
 }
 void resetCounters(){baselines_.clear();graphs_.clear();last_.system.network={};for(auto& pair:rows_)pair.second.cpu.reset();}void clearHistory(){history_=process_core::History{};std::vector<Identity> ids;for(auto i=rows_.begin();i!=rows_.end();)if(i->second.exited)i=rows_.erase(i);else{ids.push_back(i->first);++i;}history_.update(ids,now_,true);rebuild();}
 template<class T> static bool known(const Value<T>& v){return v.state==Knowledge::Known&&v.value.has_value();}
 std::wstring status()const{const auto& s=last_.system;std::wstring out,line;const auto part=[&](bool shown,const std::wstring& text){if(!shown)return;if(!line.empty())line+=L" · ";line+=text;};const auto end=[&]{if(line.empty())return;if(!out.empty())out+=L"\r\n";out+=line;line.clear();};
  part(known(s.cpu),L"CPU "+percent(s.cpu));part(known(s.physicalUsed)&&known(s.physicalTotal),L"Memory "+bytes(s.physicalUsed)+L" of "+bytes(s.physicalTotal));part(known(s.commitUsed)&&known(s.commitLimit),L"Committed "+bytes(s.commitUsed)+L" of "+bytes(s.commitLimit));end();
  part(known(s.threads),L"Threads "+number(s.threads));part(known(s.handles),L"Handles "+number(s.handles));part(known(s.services),L"Services "+number(s.services));part(known(s.uptimeMs),L"Up "+uptime(s.uptimeMs));end();
  if(out.empty())out=L"Not read yet.";if(!unknown_.empty())out+=L"\r\n"+std::to_wstring(unknown_.size())+(unknown_.size()==1?L" process could not be identified clearly; it is shown read only.":L" processes could not be identified clearly; they are shown read only.");if(!sampleMessage_.empty())out+=L"\r\n"+sampleMessage_;if(!actionMessage_.empty())out+=L"\r\n"+actionMessage_;return startup_ui::safeText(out);}
};
}
