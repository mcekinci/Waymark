// WayLate measures wake-up delays, driver DPC and ISR timings and round trips to the network gateway and past it to the internet.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include "waylate_trace.hpp"
#include "waylate_analysis.hpp"
#include "waylate_graph.hpp"
#include "native_ui.hpp"
#include "bench_log.hpp"
#include "atomic_text_save.hpp"
#include <cmath>
#include <memory>
#include <optional>
namespace {
using namespace waylate;
enum {idHeading=10,idSubtitle,idDuration,idStart,idSummary,idBanner,idGraph,idList,idAdvice,idSave,idStatus,idClose,idMark,idLoss,idEvidence,idFaults=idEvidence+3,idUnpin=idFaults+4};
enum Column {DriverColumn,DeviceColumn,HighestColumn,OverColumn,CountColumn,TotalColumn,ColumnCount};
// Where measurements come from: the PC itself, or (preview) a replay of typical data, so the screen can be checked unelevated.
struct Sources {bool wake=false,trace=false,ping=false;std::wstring gateway;bool internet=false,cpu=false,wifi=false;std::wstring wifiName;};
struct Engine {
 virtual ~Engine()=default;
 virtual Sources start(Feed&)=0;
 virtual void stop()=0;
 virtual bool wakeInterrupted()const=0;
 virtual TraceHealth traceHealth()=0;
 virtual const DriverInfo* resolve(std::uint64_t)=0;
 virtual std::vector<PingReply> takePings()=0;
 virtual std::wstring internetName(){return {};} // final once the first internet check has answered or failed
 virtual std::vector<CpuReading> takeCpu(){return {};}
 virtual std::vector<WifiReading> takeWifi(){return {};}
 virtual HardFaultSummary hardFaults(){return {};}
};
struct RealEngine:Engine {WakeProbe probe;KernelTrace kernel;DriverMap map;Pinger ping,web;CpuSpeed cpu;WifiSignal air;HANDLE owner=nullptr;
 // The trace session is machine-wide: a session of WayLate's name is a leftover only when no other WayLate window is open (it
 // would be that window's live run). The mutex is released when this process ends, killed or not.
 RealEngine(){owner=CreateMutexW(nullptr,FALSE,L"Global\\Waymark WayLate trace");if(owner&&GetLastError()!=ERROR_ALREADY_EXISTS)kernel.clearLeftover();}
 ~RealEngine()override{if(owner)CloseHandle(owner);}
 Sources start(Feed& feed)override{map.load();const bool wake=probe.start(feed);const bool trace=kernel.start(feed)==ERROR_SUCCESS;const bool pinging=ping.start();const auto gateway=ping.label();const bool internet=web.start(true);const bool speed=cpu.start();const bool wifi=air.start();return {wake,trace,pinging,gateway,internet,speed,wifi,air.label()};}
 void stop()override{probe.finish();kernel.stop();ping.finish();web.finish();cpu.finish();air.finish();}
 std::vector<CpuReading> takeCpu()override{return cpu.take();}
 std::vector<WifiReading> takeWifi()override{return air.take();}
 std::vector<PingReply> takePings()override{auto out=ping.take();for(const auto& r:web.take())out.push_back(r);return out;}
 std::wstring internetName()override{return web.label();}
 bool wakeInterrupted()const override{return probe.interrupted();}
 TraceHealth traceHealth()override{return kernel.health();}
 HardFaultSummary hardFaults()override{return kernel.hardFaults();}
 const DriverInfo* resolve(std::uint64_t a)override{return map.find(a);}
};
struct ReplayEngine:Engine {
 std::thread thread_;std::atomic<bool> stop_{false};std::mutex pingLock_;std::vector<PingReply> pings_;std::vector<CpuReading> cpu_;std::vector<WifiReading> wifi_;
 std::vector<DriverInfo> drivers_={{L"ndis.sys",L"Network Driver Interface Specification (NDIS)",L"Intel(R) Wi-Fi 6 AX201 160MHz"},{L"dxgkrnl.sys",L"DirectX Graphics Kernel",L""},{L"nvlddmkm.sys",L"NVIDIA Windows Kernel Mode Driver",L"NVIDIA GeForce RTX 3050 Laptop GPU"},{L"storport.sys",L"Microsoft Storage Port Driver",L""},{L"USBXHCI.SYS",L"USB XHCI Driver",L"Intel(R) USB 3.10 eXtensible Host Controller"},{L"tcpip.sys",L"TCP/IP Driver",L""},{L"HDAudBus.sys",L"High Definition Audio Bus Driver",L"High Definition Audio Controller"}};
 Sources start(Feed& feed)override{stop();stop_=false;thread_=std::thread([this,&feed]{const auto begin=now();const double f=frequency();unsigned tick=0,spiked=~0u;bool roamed=false;
  while(!stop_){Sleep(10);++tick;const auto t=now();const double second=static_cast<double>(t-begin)/f;const auto s=static_cast<unsigned>(second);const bool fresh=s!=spiked;spiked=s;
   for(int i=0;i<10;++i)feed.push({Kind::Wake,t,450.0+250.0*std::sin(tick*0.37+i)+(fresh&&s%41==33&&i==0?2200.0:0.0),0});
   const auto dpc=[&](std::uint64_t driver,double micros){feed.push({Kind::Dpc,t,micros,driver});};const auto isr=[&](std::uint64_t driver,double micros){feed.push({Kind::Isr,t,micros,driver});};
   dpc(2,60.0+50.0*std::sin(tick*0.11));dpc(4,45.0+30.0*std::sin(tick*0.07));if(tick%3==0)dpc(6,40.0+60.0*std::fabs(std::sin(tick*0.05)));dpc(1,30.0+25.0*std::sin(tick*0.13));
   if(fresh&&s%45==30)dpc(1,2100.0+120.0*std::sin(tick*1.0));if(fresh&&s%60==50)dpc(3,1350.0);
   isr(3,40.0+200.0*std::fabs(std::sin(tick*0.03)));if(tick%2==0)isr(5,20.0+30.0*std::fabs(std::sin(tick*0.2)));if(tick%5==0)isr(7,15.0+25.0*std::fabs(std::sin(tick*0.4)));
   // The Wi-Fi link drops for two seconds at 1:02 (below): the gateway and the internet are lost with it.
   const bool linkDown=s==62||s==63;
   if(tick%25==0){const double reply=linkDown||s%53==40?-1.0:s%37==20?120000.0:3500.0+2500.0*std::fabs(std::sin(tick*0.21));std::lock_guard<std::mutex> guard(pingLock_);pings_.push_back({t,reply});}
   // Internet replies: losses at 0:30 past the minute while the gateway answers (past the router), a spike at 0:10 of every 43 s.
   if(tick%50==0){const double reply=linkDown||s%61==30?-1.0:s%43==10?175000.0:18000.0+4000.0*std::fabs(std::sin(tick*0.17));std::lock_guard<std::mutex> guard(pingLock_);pings_.push_back({t,reply,true});}
   // CPU speed: held back by a power limit for four seconds of every 47 (seconds 5-8 of each cycle).
   if(tick%25==0){const bool held=s%47>=5&&s%47<9;std::lock_guard<std::mutex> guard(pingLock_);cpu_.push_back({t,held?55.0:96.0+6.0*std::sin(tick*0.09),held?60.0:100.0});}
   // Wi-Fi: the signal fades around the gateway losses (seconds 38-41 of every 53) and the PC changes access point at 1:20.
   if(tick%50==0){const bool faded=s%53>=38&&s%53<42;const double quality=faded?28.0:82.0+6.0*std::sin(tick*0.05);std::lock_guard<std::mutex> guard(pingLock_);const bool roam=s>=80&&!roamed;roamed=roamed||roam;if(linkDown)wifi_.push_back({t,0.0,0.0,-1.0,false});else wifi_.push_back({t,quality,quality/2.0-100.0,faded?72.0:866.0,roam});}}});
  return {true,true,true,L"192.168.1.1 (Wi-Fi)",true,true,true,L"Intel(R) Wi-Fi 6 AX201 160MHz · channel 44 · Wi-Fi 6"};}
 std::vector<CpuReading> takeCpu()override{std::vector<CpuReading> out;std::lock_guard<std::mutex> guard(pingLock_);out.swap(cpu_);return out;}
 std::vector<WifiReading> takeWifi()override{std::vector<WifiReading> out;std::lock_guard<std::mutex> guard(pingLock_);out.swap(wifi_);return out;}
 std::wstring internetName()override{return L"1.1.1.1 (Cloudflare)";}
 void stop()override{stop_=true;if(thread_.joinable())thread_.join();}
 bool wakeInterrupted()const override{return false;}
 TraceHealth traceHealth()override{return {true,false,0,0};}
 std::vector<PingReply> takePings()override{std::vector<PingReply> out;std::lock_guard<std::mutex> guard(pingLock_);out.swap(pings_);return out;}
 const DriverInfo* resolve(std::uint64_t a)override{return a>=1&&a<=drivers_.size()?&drivers_[static_cast<std::size_t>(a-1)]:nullptr;}
 HardFaultSummary hardFaults()override{
  return {{{{104,10004},L"Example app 5",87},{{106,10006},L"Example app 7",38},{{102,10002},L"Example app 3",13}},0};
 }
 ~ReplayEngine()override{stop();}
};
struct Evidence {Kind kind=Kind::Wake;Peak peak;bool symptom=false;};
bool sameEvidence(const Evidence& a,const Evidence& b){return a.kind==b.kind&&a.peak.at==b.peak.at&&a.symptom==b.symptom;}
struct Inspection {
 graph::Point point;
 std::size_t episode=graph::none,symptom=graph::none;
};
struct GraphHit {RECT box;POINT center;graph::Point point;std::size_t symptom;};
struct App {
 HWND window=nullptr,heading=nullptr,subtitle=nullptr,duration=nullptr,start=nullptr,summary=nullptr,banner=nullptr,unpin=nullptr,graph=nullptr,list=nullptr,advice=nullptr,save=nullptr,status=nullptr,close=nullptr,mark=nullptr,loss=nullptr;
 HIMAGELIST rows=nullptr;
 std::unique_ptr<Engine> engine;Feed feed;Stats stats;Run run;Verdict analysis;
 std::vector<const Driver*> table;bool preview=false,syncingSelection=false;std::int64_t began=0,ended=0;double length=300.0,wakeNow=-1.0;
 std::wstring message;ULONGLONG messageUntil=0,lastHealth=0;
 std::array<HWND,3> evidenceButtons{};
 HWND faultHeading=nullptr,faultProcesses=nullptr,faultLink=nullptr,driveLink=nullptr;
 HardFaultSummary faults;
 std::wstring wayMon;
 std::array<std::optional<Evidence>,3> evidence;
 std::optional<Evidence> selected;
 std::vector<GraphHit> hits;
 graph::Plot chart;int graphWidth=0;
 HBITMAP graphImage=nullptr;SIZE graphSize{};bool graphDirty=true;
 RECT plotOuter{};double plotCeiling=0.0;
 RECT plotHit{};double plotSpan=0.0;std::optional<Inspection> pinned;POINT hoverPoint{-1,-1},pinPoint{-1,-1};
 int scroll=0,adviceScroll=0,adviceMax=0;
 // The results: scorecard, fitness per use and ranked findings (one opened in the rail), and the last run on this PC.
 Scorecard card{};std::array<Fitness,UseCount> fit{};std::vector<Finding> found;std::size_t open=0;
 std::optional<Summary> previous;std::vector<std::pair<RECT,std::size_t>> findingHits;RECT backHit{};
} app;
const wchar_t* const Subtitle=L"Find delays behind dropouts, lag and micro-freezes.";
const double frequencyValue=frequency();
bool collecting(){return app.run.phase==RunPhase::Collecting;}
double elapsed(){return collecting()?static_cast<double>(now()-app.began)/frequencyValue:app.run.seconds;}
COLORREF slate(){return ui::tokenColor(RGB(96,114,132),COLOR_WINDOWTEXT);}
COLORREF strongTone(int level){COLORREF tint,strong;ui::tone(std::max(level,0),tint,strong);return level<0?ui::accent:strong;}
COLORREF tintTone(int level){COLORREF tint,strong;ui::tone(std::max(level,0),tint,strong);return level<0?ui::tintAccent():tint;}
int levelOf(double micros,Kind kind){const double good=kind==Kind::Wake?WakeGood:Good,bad=kind==Kind::Wake?WakeBad:Bad;return micros<good?-1:micros<bad?2:3;}
void words(HDC dc,const std::wstring& value,RECT r,HFONT font,COLORREF colour,UINT align){auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,colour);DrawTextW(dc,value.c_str(),-1,&r,align|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(dc,old);}
// A smooth ring gauge (GDI+ when present; plain GDI on WinPE without gdiplus.dll).
void ring(HDC dc,RECT b,double fraction,COLORREF colour){
 fraction=std::clamp(fraction,0.0,1.0);const int width=ui::d(5),side=std::min(b.right-b.left,b.bottom-b.top)-width;const float x=static_cast<float>(b.left)+width/2.f,y=static_cast<float>(b.top)+width/2.f;auto& g=ui::gdip();
 if(g.ok){void* graphics=nullptr;if(g.FromHDC(dc,&graphics)!=0)return;g.Smoothing(graphics,4);
  const auto stroke=[&](COLORREF c,float from,float sweep){void* path=nullptr;void* pen=nullptr;if(g.CreatePath(0,&path)!=0)return;g.AddArc(path,x,y,static_cast<float>(side),static_cast<float>(side),from,sweep);if(g.Pen(ui::argb(c),static_cast<float>(width),2,&pen)==0){g.DrawPath(graphics,pen,path);g.DeletePen(pen);}g.DeletePath(path);};
  stroke(ui::tintFill(),0.f,360.f);if(fraction>0.0)stroke(colour,-90.f,static_cast<float>(360.0*fraction));g.DeleteGraphics(graphics);return;}
 auto oldBrush=SelectObject(dc,GetStockObject(NULL_BRUSH));HPEN track=CreatePen(PS_SOLID,width,ui::tintFill());auto oldPen=SelectObject(dc,track);Ellipse(dc,static_cast<int>(x),static_cast<int>(y),static_cast<int>(x)+side,static_cast<int>(y)+side);SelectObject(dc,oldPen);SelectObject(dc,oldBrush);DeleteObject(track);
}
void meter(HDC dc,RECT r,double fraction,COLORREF fill){const int h=r.bottom-r.top;ui::roundRect(dc,r,h/2,ui::tintFill(),CLR_NONE);fraction=std::clamp(fraction,0.0,1.0);if(fraction<=0.0)return;RECT f=r;f.right=f.left+std::max(h,static_cast<int>((r.right-r.left)*fraction));ui::roundRect(dc,f,h/2,fill,CLR_NONE);}
std::wstring evidenceName(const Evidence& event){
 if(event.symptom)return elapsedText(event.peak.at)+L"  Symptom";
 return elapsedText(event.peak.at)+L"  "+(event.kind==Kind::Wake?L"Wake-up":(event.peak.file.empty()?L"Unknown driver":event.peak.file)+L" · "+(event.kind==Kind::Dpc?L"DPC":L"ISR"));
}
void drawSummary(HDC dc,RECT area){
 HBRUSH ground=CreateSolidBrush(ui::ground);FillRect(dc,&area,ground);DeleteObject(ground);
 const auto& s=app.stats;const double left=std::max(0.0,app.length-elapsed());
 struct Cell {double fraction;std::wstring value,label;int level;};
 const auto highest=[&](Kind kind,double bad,const wchar_t* label){
  return Cell{s.highest(kind)/bad,s.count(kind)?millis(s.highest(kind)):L"—",label,levelOf(s.highest(kind),kind)};
 };
 const int net=networkLevel(s),web=internetLevel(s);
 // One card for the network: the gateway, or the internet ping when that one is worse.
 const Cell gateway=web>net?Cell{s.internetDrops()?1.0:static_cast<double>(s.internetLost()+s.internetSpikes())/3.0,s.internetLost()?std::to_wstring(s.internetLost())+L" lost":millis(s.highestInternet()),
  s.internetLost()?L"internet replies lost":s.internetSpikes()?L"internet ping spiked":L"highest internet ping",web>=2?web:-1}:
  Cell{s.pingDrops()?1.0:s.highestPing()/PingBad,!s.pingReplies()?L"—":s.pingLost()?std::to_wstring(s.pingLost())+L" lost":millis(s.highestPing()),
  app.run.phase!=RunPhase::Ready&&!app.run.pingStarted?L"no gateway to ping":s.pingSent()&&!s.pingReplies()?L"gateway not answering":s.pingLost()?L"gateway replies lost":L"gateway peak",net>=2?net:-1};
 const Cell cells[]={
  {app.wakeNow>=0.0?app.wakeNow/WakeBad:0.0,app.wakeNow>=0.0?millis(app.wakeNow):L"—",L"wake-up delay now",levelOf(app.wakeNow,Kind::Wake)},
  highest(Kind::Wake,WakeBad,L"highest wake-up"),highest(Kind::Dpc,Bad,L"highest DPC"),highest(Kind::Isr,Bad,L"highest interrupt"),gateway,
  {1.0-left/app.length,collecting()?elapsedText(std::ceil(left)):runLabel(s,app.run),collecting()?L"left in this run":app.run.phase==RunPhase::Ready?L"choose Start":elapsedText(app.run.seconds)+L" captured",-1}};
 // Narrower windows drop the live wake-up card, then the time card (the graph heading also shows the time).
 const int room=MulDiv(area.right-area.left,96,static_cast<int>(ui::dpi)),count=room>=1020?6:room>=860?5:4,first=count==6?0:1,gap=ui::d(8),width=std::max(1,(static_cast<int>(area.right-area.left)-gap*(count-1))/count);
 for(int i=0;i<count;++i){const int slot=first+i;const auto& c=cells[slot];RECT t{area.left+i*(width+gap),area.top,i==count-1?area.right:area.left+i*(width+gap)+width,area.bottom};ui::roundRect(dc,t,ui::d(8),ui::white,ui::hairline());
  const COLORREF colour=c.level>=2?strongTone(c.level):(slot==5?ui::accent:slate());RECT visual{t.left+ui::d(10),t.top+ui::d(9),t.left+ui::d(42),t.top+ui::d(41)};
  ring(dc,visual,c.fraction,colour);
  words(dc,c.value,RECT{visual.right+ui::d(7),t.top+ui::d(6),t.right-ui::d(6),t.top+ui::d(27)},ui::strong,c.level>=2?colour:ui::ink,DT_LEFT|DT_BOTTOM);
  words(dc,c.label,RECT{visual.right+ui::d(7),t.top+ui::d(27),t.right-ui::d(6),t.bottom-ui::d(6)},ui::captionFont,ui::muted,DT_LEFT|DT_TOP);
 }
}
void drawBanner(HDC dc,RECT area){
 HBRUSH ground=CreateSolidBrush(ui::ground);FillRect(dc,&area,ground);DeleteObject(ground);const auto& v=app.analysis;
 ui::roundRect(dc,area,ui::d(8),tintTone(v.level),CLR_NONE);
 ui::roundRect(dc,RECT{area.left+ui::d(8),area.top+ui::d(10),area.left+ui::d(11),area.bottom-ui::d(10)},ui::d(2),strongTone(v.level),CLR_NONE);
 ui::glyph(dc,RECT{area.left+ui::d(18),area.top,area.left+ui::d(42),area.top+ui::d(30)},ui::toneGlyph(v.level),strongTone(v.level),16);
 LONG textRight=area.right-ui::d(12);
 if(app.run.phase!=RunPhase::Ready&&area.right-area.left>=ui::d(760)){
  RECT slot{area.left,area.top,area.right-ui::d(12),area.bottom};
  // White pills with the tone's text colour: a tinted chip would vanish into a banner of the same tone.
  for(std::size_t i=UseCount;i-->0;){const auto& f=app.fit[i];const auto label=std::wstring(useShort(f.use))+L" \u00B7 "+(f.grade==Grade::NotMeasured?L"\u2014":gradeName(f.grade));
   SIZE s{};const auto old=SelectObject(dc,ui::captionFont);GetTextExtentPoint32W(dc,label.c_str(),static_cast<int>(label.size()),&s);SelectObject(dc,old);
   const int h=ui::d(22),w=s.cx+ui::d(20),y=(area.top+area.bottom-h)/2;if(slot.right-w<area.left+ui::d(320))break;
   const RECT pill{slot.right-w,y,slot.right,y+h};ui::roundRect(dc,pill,h/2,ui::white,CLR_NONE);
   words(dc,label,pill,ui::captionFont,f.grade==Grade::NotMeasured?ui::muted:strongTone(toneOf(f.grade)),DT_CENTER|DT_VCENTER);slot.right=pill.left-ui::d(6);textRight=pill.left-ui::d(14);}
 }
 words(dc,v.headline,RECT{area.left+ui::d(50),area.top+ui::d(6),textRight,area.top+ui::d(28)},ui::strong,ui::ink,DT_LEFT|DT_VCENTER);
 RECT reason{area.left+ui::d(50),area.top+ui::d(26),textRight,area.bottom-ui::d(2)};
 const auto font=SelectObject(dc,ui::captionFont);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ui::muted);
 DrawTextW(dc,v.reason.c_str(),-1,&reason,DT_WORDBREAK|DT_EDITCONTROL|DT_END_ELLIPSIS|DT_NOPREFIX);
 SelectObject(dc,font);
}
struct TraceStyle {graph::Series series;const wchar_t* label;int pen;COLORREF colour;};
std::array<TraceStyle,graph::SeriesCount> chartStyles(){
 return {{{graph::Wake,L"Wake-up",PS_SOLID,ui::ruleStrong()},
          {graph::Dpc,L"DPC",PS_DASH,ui::tokenColor(RGB(151,119,93),COLOR_WINDOWTEXT)},
          {graph::Isr,L"Interrupt (ISR)",PS_DOT,ui::tokenColor(RGB(91,133,137),COLOR_WINDOWTEXT)},
          {graph::Gateway,L"Gateway",PS_DASH,ui::tokenColor(RGB(113,140,163),COLOR_WINDOWTEXT)},
          {graph::Internet,L"Internet",PS_DOT,ui::tokenColor(RGB(119,129,151),COLOR_WINDOWTEXT)},
          {graph::Wifi,L"Wi-Fi signal",PS_SOLID,ui::tokenColor(RGB(145,126,168),COLOR_WINDOWTEXT)}}};
}
COLORREF wakeColour(double micros){
 return micros>=WakeBad?strongTone(3):micros>=limit(Kind::Wake)?strongTone(2):ui::ruleStrong();
}
void fillGraphRect(HDC dc,RECT r,COLORREF colour){
 SetDCBrushColor(dc,colour);FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void refreshGraph(bool samplesChanged=false){
 RECT bounds{};GetClientRect(app.graph,&bounds);
 const int width=std::max(1,static_cast<int>(bounds.right)-ui::d(44)-ui::d(18));
 if(samplesChanged||width!=app.graphWidth){
  app.chart=graph::prepare(app.stats,static_cast<std::size_t>(width));
  app.graphWidth=width;app.graphDirty=true;
 }
}
std::optional<std::size_t> graphBucket(POINT p){
 if(p.y<app.plotHit.top-ui::d(7)||p.y>app.plotHit.bottom+ui::d(6)||p.x<app.plotHit.left||p.x>app.plotHit.right)return {};
 const auto width=app.plotHit.right-app.plotHit.left;
 if(width<=0||app.chart.buckets.empty())return {};
 // The painted centre of each bucket is its snap position. The two adjacent centres
 // are enough to decide the nearest bucket, even when a column spans uneven seconds.
 const auto t=app.plotSpan*(p.x-app.plotHit.left)/width;
 if(t>static_cast<double>(app.chart.seconds)+0.5)return {};
 const auto second=std::min(static_cast<std::size_t>(t),app.chart.seconds-1);
 auto best=app.chart.at(second);
 const auto distance=[&](std::size_t i){
  const auto& b=app.chart.buckets[i];
  return std::fabs(t-(static_cast<double>(b.first)+std::min(static_cast<double>(b.end),app.plotSpan))/2.0);
 };
 const auto containing=best;
 if(containing>0&&distance(containing-1)<distance(best))best=containing-1;
 if(containing+1<app.chart.buckets.size()&&distance(containing+1)<distance(best))best=containing+1;
 return best;
}
Inspection inspectGraph(POINT p){
 Inspection result;
 long distance=LONG_MAX;
 for(const auto& hit:app.hits){
  if(!PtInRect(&hit.box,p))continue;
  const LONG dx=p.x-hit.center.x,dy=p.y-hit.center.y;
  const LONG squared=dx*dx+dy*dy;
  if(squared<distance){
   distance=squared;result={hit.point,graph::none,hit.symptom};
  }
 }
 if(distance!=LONG_MAX)return result;
 const auto bucket=graphBucket(p);
 if(!bucket)return result;
 const auto& b=app.chart.buckets[*bucket];
 if(PtInRect(&app.plotHit,p)){
  const double time=app.plotSpan*(p.x-app.plotHit.left)/(app.plotHit.right-app.plotHit.left);
  const auto column=app.chart.at(static_cast<std::size_t>(time));
  if(column!=graph::none){
   const auto e=app.chart.buckets[column].episode;
   if(e!=graph::none){
    const auto& episode=app.chart.episodes[e];
    if(time>=static_cast<double>(episode.first)&&time<static_cast<double>(episode.end))
     return {{graph::Wake,episode.peak},e};
   }
  }
 }
 return {{graph::Wake,b.wake==graph::none?b.first:b.wake}};
}
struct GraphAxes {
 RECT inner;double span,ceiling;
 LONG x(double at)const{return inner.left+static_cast<LONG>(std::clamp(at/span,0.0,1.0)*(inner.right-inner.left));}
 LONG y(double reading,graph::Series series=graph::Wake)const{
  const double max=series==graph::Wifi?100.0:series>=graph::Gateway?PingBad:ceiling;
  return inner.bottom-static_cast<LONG>(std::clamp(reading/max,0.0,1.0)*(inner.bottom-inner.top));
 }
 LONG center(const graph::Bucket& b)const{return x((static_cast<double>(b.first)+std::min(span,static_cast<double>(b.end)))/2.0);}
 POINT point(graph::Point p)const{
  const auto& b=app.chart.buckets[app.chart.at(p.second)];
  return {center(b),y(graph::value(app.stats.seconds()[p.second],p.series),p.series)};
 }
};
void drawGraphBase(HDC dc,RECT area){
 fillGraphRect(dc,area,ui::white);
 const auto& stats=app.stats;const auto& samples=stats.seconds();const auto styles=chartStyles();app.hits.clear();
 const bool compact=area.bottom-area.top<ui::d(144);
 RECT head{area.left,area.top,area.right,area.top+ui::d(19)};
 words(dc,L"Highest delay per second",head,ui::strong,ui::ink,DT_LEFT|DT_VCENTER);
 const double seconds=elapsed(),span=app.run.phase==RunPhase::Ready?app.length:std::max(seconds,0.001);
 if(app.pinned){
  const auto& pin=*app.pinned;
  const double at=pin.symptom<stats.symptoms().size()?stats.symptoms()[pin.symptom]:static_cast<double>(pin.point.second);
  head.right-=ui::d(74);
  words(dc,L"Pinned at "+elapsedText(at),head,ui::captionFont,ui::muted,DT_RIGHT|DT_VCENTER);
 }else if(app.run.phase!=RunPhase::Ready)words(dc,collecting()?elapsedText(seconds)+L" of "+elapsedText(app.length):elapsedText(seconds,seconds<1.0)+L" captured",head,ui::captionFont,ui::muted,DT_RIGHT|DT_VCENTER);
 RECT legend{area.left,head.bottom,area.right,head.bottom+ui::d(19)};
 int next=legend.left+ui::d(4);
 const auto place=[&](int width){
  if(next+ui::d(width)>legend.right){next=legend.left+ui::d(4);legend.top=legend.bottom;legend.bottom+=ui::d(19);}
 };
 const auto label=[&](const wchar_t* name,int width){
  words(dc,name,RECT{next+ui::d(23),legend.top,legend.right,legend.bottom},ui::captionFont,ui::muted,DT_LEFT|DT_VCENTER);
  next+=ui::d(width);
 };
 for(const auto& style:styles){
  if((style.series==graph::Gateway&&!app.run.pingStarted)||(style.series==graph::Internet&&!app.run.internetStarted)||
     (style.series==graph::Wifi&&!app.run.wifiStarted))continue;
  const int widths[]={93,58,112,82,76,102};
  const int width=widths[style.series]-(compact?5:0);place(width);
  const LONG y=(legend.top+legend.bottom)/2;
  if(style.series==graph::Wake){
   for(int i=0;i<3;++i)fillGraphRect(dc,{next+ui::d(2+i*6),y+ui::d(4-i*4),next+ui::d(5+i*6),y+ui::d(6)},
    wakeColour(i==0?0.0:i==1?limit(Kind::Wake):WakeBad));
  }else{
   const auto pen=CreatePen(style.pen,1,style.colour);const auto old=SelectObject(dc,pen);
   MoveToEx(dc,next,y,nullptr);LineTo(dc,next+ui::d(19),y);SelectObject(dc,old);DeleteObject(pen);
  }
  label(style.label,width);
 }
 if(app.run.cpuStarted){
  place(108);const LONG y=(legend.top+legend.bottom)/2;
  fillGraphRect(dc,{next+ui::d(3),y-ui::d(2),next+ui::d(17),y+ui::d(2)},strongTone(2));
  label(L"CPU held back",108);
 }
 if(!compact){
 legend.top=legend.bottom;legend.bottom+=ui::d(18);
 words(dc,app.run.pingStarted||app.run.internetStarted||app.run.wifiStarted?
  L"Watch: wake-up 2 ms, drivers 1 ms · Ping 0–200 ms (lost / slow ticks) · Wi-Fi 0–100%":
  L"Watch / problem: drivers 1 / 2 ms · wake-up 2 / 4 ms",
  legend,ui::captionFont,ui::muted,DT_LEFT|DT_VCENTER);
 }
 RECT plot{area.left,legend.bottom+ui::d(2),area.right,area.bottom};ui::roundRect(dc,plot,ui::d(6),ui::tintSoft(),ui::hairline());
 RECT inner{plot.left+ui::d(44),plot.top+ui::d(10),plot.right-ui::d(18),plot.bottom-ui::d(23)};
 app.plotHit=inner;app.plotOuter=plot;app.plotSpan=span;
 if(inner.bottom<=inner.top||inner.right<=inner.left)return;
 const double peak=std::max({stats.highest(Kind::Dpc),stats.highest(Kind::Isr),stats.highest(Kind::Wake)});
 const double grid=std::max(1000.0,std::ceil(peak/4000.0)*1000.0);
 app.plotCeiling=grid*4.0;
 const GraphAxes axes{inner,span,app.plotCeiling};
 const auto& buckets=app.chart.buckets;
 for(std::size_t i=0;i<buckets.size();){
  const auto e=buckets[i].episode;const auto first=buckets[i++].first;
  if(e==graph::none)continue;
  while(i<buckets.size()&&buckets[i].episode==e)++i;
  const auto& episode=app.chart.episodes[e];
  const auto left=axes.x(static_cast<double>(std::max(first,episode.first)));
  const auto right=axes.x(static_cast<double>(std::min(buckets[i-1].end,episode.end)));
  const int tone=graph::value(samples[episode.peak],graph::Wake)>=WakeBad?3:2;
  const auto fill=tintTone(tone),base=ui::tintSoft();
  const COLORREF soft=ui::highContrast?fill:RGB((GetRValue(fill)+GetRValue(base))/2,(GetGValue(fill)+GetGValue(base))/2,(GetBValue(fill)+GetBValue(base))/2);
  fillGraphRect(dc,{left,inner.top,std::max(left+1,right),inner.bottom},soft);
 }
 for(int i=0;i<=4;++i){
  const double value=i*grid;const int y=axes.y(value);const bool threshold=value==Good||value==Bad||value==WakeBad;
  HPEN pen=CreatePen(threshold?PS_DOT:PS_SOLID,1,threshold?ui::muted:ui::hairline());const auto old=SelectObject(dc,pen);
  MoveToEx(dc,inner.left,y,nullptr);LineTo(dc,inner.right,y);SelectObject(dc,old);DeleteObject(pen);
  if(i!=0&&i!=4&&(inner.bottom-inner.top<ui::d(30)||(i%2&&inner.bottom-inner.top<ui::d(60))))continue;
  words(dc,i?std::to_wstring(static_cast<int>(value/1000.0))+L" ms":L"0",RECT{plot.left+ui::d(5),y-ui::d(7),inner.left-ui::d(5),y+ui::d(7)},ui::captionFont,ui::muted,DT_RIGHT|DT_VCENTER);
 }
 const int steps=span<4.0?1:4;
 for(int i=0;i<=steps;++i){
  const double t=i*span/steps;const auto x=axes.x(t);const bool precise=i>0&&span<1.0;
  const int labelWidth=ui::d(precise?56:40);
  words(dc,elapsedText(t,precise),RECT{std::min(x-labelWidth/2,plot.right-labelWidth),inner.bottom+ui::d(5),std::min(x+labelWidth/2,plot.right),plot.bottom},ui::captionFont,ui::muted,DT_CENTER|DT_TOP);
 }
 // Context lines use one min/max stroke per column and connect the closest
 // ends of neighbouring ranges. Missing seconds break the connecting line.
 for(const auto& style:styles){
  if(style.series==graph::Wake)continue;
  HPEN pen=CreatePen(style.pen,1,style.colour);const auto old=SelectObject(dc,pen);
  graph::Range prev;LONG lastX=0;
  for(const auto& b:buckets){
   const auto& r=b.ranges[style.series];const auto x=axes.center(b);
   if(r.measured()){
    const auto lo=axes.y(r.low,style.series),hi=axes.y(r.high,style.series);
    if(r.fromPrevious&&prev.measured()){
     const double end=std::clamp((prev.low+prev.high)/2.0,r.low,r.high);
     MoveToEx(dc,lastX,axes.y(std::clamp(end,prev.low,prev.high),style.series),nullptr);
     LineTo(dc,x,axes.y(end,style.series));
    }
    MoveToEx(dc,x,hi,nullptr);LineTo(dc,x,lo+1);
   }
   prev=r;lastX=x;
  }
  SelectObject(dc,old);DeleteObject(pen);
 }
 const auto airTone=ui::tokenColor(RGB(104,72,168),COLOR_HIGHLIGHT);
 const auto amber=strongTone(2),red=strongTone(3);
 for(const auto& b:buckets){
  const auto left=axes.x(static_cast<double>(b.first)),right=std::max(left+1,axes.x(static_cast<double>(b.end))),x=axes.center(b);
  if(b.wake!=graph::none){
   const auto reading=graph::value(samples[b.wake],graph::Wake);
   const LONG bar=std::min<LONG>(ui::d(4),std::max<LONG>(1,(right-left)/2));
   fillGraphRect(dc,{x-bar/2,std::min(axes.y(reading),inner.bottom-1),x-bar/2+bar,inner.bottom},wakeColour(reading));
  }
  if(b.cpu)fillGraphRect(dc,{left,inner.top-ui::d(6),right,inner.top-ui::d(2)},amber);
  if(b.weak)fillGraphRect(dc,{left,inner.bottom+ui::d(1),right,inner.bottom+ui::d(b.down?7:4)},airTone);
  if(b.roam)fillGraphRect(dc,{x,inner.bottom-ui::d(5),x+ui::d(2),inner.bottom+ui::d(4)},airTone);
  if(b.gateway)fillGraphRect(dc,{x-ui::d(1),inner.bottom-ui::d(7),x+ui::d(1)+1,inner.bottom},b.gateway==3?red:amber);
  if(b.internet)fillGraphRect(dc,{x-ui::d(1),inner.bottom-ui::d(15),x+ui::d(1)+1,inner.bottom-ui::d(9)},b.internet==3?red:amber);
 }
 const auto dot=[&](POINT p,COLORREF colour,int radius){
  ui::roundRect(dc,RECT{p.x-radius,p.y-radius,p.x+radius+1,p.y+radius+1},radius+1,colour,ui::white);
 };
 const auto addHit=[&](POINT p,graph::Point peakPoint,std::size_t symptom=graph::none){
  const LONG r=ui::d(8);
  app.hits.push_back({{p.x-r,p.y-r,p.x+r+1,p.y+r+1},p,peakPoint,symptom});
 };
 HPEN symptomPen=CreatePen(PS_DASHDOT,1,ui::accent);const auto old=SelectObject(dc,symptomPen);
 const auto mark=[&](double at,std::size_t symptom){
  const auto x=axes.x(at);POINT p{x,inner.top};
  MoveToEx(dc,x,inner.top,nullptr);LineTo(dc,x,inner.bottom);
  const LONG r=ui::d(4);
  const POINT flag[]={{x-r,inner.top},{x+r,inner.top},{x,inner.top+r+ui::d(2)}};
  auto brush=CreateSolidBrush(ui::accent);auto oldBrush=SelectObject(dc,brush);Polygon(dc,flag,3);SelectObject(dc,oldBrush);DeleteObject(brush);
  addHit(p,{graph::Wake,static_cast<std::size_t>(at)},symptom);
 };
 for(const auto& b:buckets)if(b.symptom!=graph::none)mark(stats.symptoms()[b.symptom],b.symptom);
 SelectObject(dc,old);DeleteObject(symptomPen);
 for(const auto& rank:app.chart.top){
  if(rank.second==graph::none)continue;
  const auto p=axes.point(rank);
  dot(p,rank.series==graph::Wake?wakeColour(graph::value(samples[rank.second],rank.series)):styles[rank.series].colour,ui::d(4));
  addHit(p,rank);
 }
 if(samples.empty())words(dc,collecting()?L"Waiting for timing samples…":app.run.phase==RunPhase::Ready?L"Select Start to measure":L"No timing samples captured",inner,ui::captionFont,ui::muted,DT_CENTER|DT_VCENTER);
}
void drawGraph(HDC dc,RECT area){
 const SIZE size{area.right-area.left,area.bottom-area.top};
 // Reuse the native plot as a bitmap during hover. New samples, a resize or a
 // theme change invalidate it, so draw and hit-test geometry update together.
 if(!app.graphImage||app.graphSize.cx!=size.cx||app.graphSize.cy!=size.cy){
  if(app.graphImage)DeleteObject(app.graphImage);
  app.graphImage=CreateCompatibleBitmap(dc,size.cx,size.cy);app.graphSize=size;app.graphDirty=true;
 }
 HDC layer=app.graphImage?CreateCompatibleDC(dc):nullptr;
 if(layer){
  const auto old=SelectObject(layer,app.graphImage);
  if(app.graphDirty){drawGraphBase(layer,area);app.graphDirty=false;}
  BitBlt(dc,area.left,area.top,size.cx,size.cy,layer,area.left,area.top,SRCCOPY);
  SelectObject(layer,old);DeleteDC(layer);
 }else drawGraphBase(dc,area);
 const auto inner=app.plotHit,plot=app.plotOuter;
 if(inner.bottom<=inner.top||inner.right<=inner.left)return;
 const double span=app.plotSpan;
 const GraphAxes axes{inner,span,app.plotCeiling};
 const auto& stats=app.stats;const auto& samples=stats.seconds();const auto& buckets=app.chart.buckets;
 if(app.selected&&app.selected->symptom){
  const auto x=axes.x(app.selected->peak.at);const auto r=ui::d(5);
  auto brush=CreateSolidBrush(ui::accent);const auto oldBrush=SelectObject(dc,brush);
  const auto oldPen=SelectObject(dc,GetStockObject(NULL_PEN));
  const POINT flag[]={{x-r,inner.top},{x+r,inner.top},{x,inner.top+r+ui::d(2)}};
  Polygon(dc,flag,3);SelectObject(dc,oldPen);SelectObject(dc,oldBrush);DeleteObject(brush);
 }
 const auto inspection=app.pinned?*app.pinned:inspectGraph(app.hoverPoint);
 const auto picked=inspection.point;
 const auto drawSelection=[&](graph::Point selected){
  if(selected.second>=samples.size()||graph::value(samples[selected.second],selected.series)<0.0)return;
  const auto p=axes.point(selected);const auto r=ui::d(5);
  ui::roundRect(dc,{p.x-r,p.y-r,p.x+r+1,p.y+r+1},r+1,ui::accent,ui::white);
 };
 if(picked.second<samples.size()&&inspection.symptom==graph::none&&(app.pinned||inspection.episode==graph::none))drawSelection(picked);
 else if(app.selected&&!app.selected->symptom)
  drawSelection({graph::series(app.selected->kind),static_cast<std::size_t>(app.selected->peak.at)});
 if(picked.second<samples.size()||inspection.symptom!=graph::none){
  std::vector<std::wstring> lines;
  auto mouse=app.pinned?app.pinPoint:app.hoverPoint;
  LONG anchor=mouse.x;
  if(inspection.symptom!=graph::none){
   anchor=axes.x(stats.symptoms()[inspection.symptom]);lines={elapsedText(stats.symptoms()[inspection.symptom],true),L"Symptom marked"};
  }else if(inspection.episode<app.chart.episodes.size()){
   const auto& ep=app.chart.episodes[inspection.episode];
   lines={elapsedText(static_cast<double>(ep.first))+L"–"+elapsedText(std::min(static_cast<double>(ep.end),span)),
    std::to_wstring(ep.count)+L" s at or over "+std::to_wstring(static_cast<int>(limit(Kind::Wake)/1000.0))+L" ms",
    L"Peak "+millis(graph::value(samples[ep.peak],graph::Wake))};
   if(app.pinned)anchor=axes.point(picked).x;
  }else{
   const auto& b=samples[picked.second];const auto details=secondDetails(b,picked.second);
   const auto& bucket=buckets[app.chart.at(picked.second)];anchor=axes.center(bucket);
   const double reading=graph::value(b,picked.series);
   const std::wstring time=bucket.end-bucket.first==1?details[0]:
    elapsedText(static_cast<double>(bucket.first))+L"–"+elapsedText(static_cast<double>(bucket.end));
   lines={time, picked.series==graph::Wake?details[1]:std::wstring(chartStyles()[picked.series].label)+L" "+
    (picked.series==graph::Wifi?percentText(reading):millis(reading))};
   const auto& driver=b.peak(topDriverKind(b));
   if(driver.micros>=Good&&(driver.file.empty()||details[5].find(driver.file)!=0))lines.push_back(details[2]);
   if(b.pingLost||b.internetLost||b.ping.micros>=PingGood)lines.push_back(details[3]);
   else if(b.wifiDown||b.roamed||(b.cpuLimit>=0.0&&b.cpuLimit<100.0))lines.push_back(details[4]);
   lines.push_back(details[5]);
  }
  if(app.pinned){
   lines[0]+=L" · Pinned";
   if(mouse.x<0)mouse=axes.point(picked);
  }
  HPEN guide=CreatePen(PS_DOT,1,ui::ruleStrong());const auto previous=SelectObject(dc,guide);
  const auto guideX=inspection.episode<app.chart.episodes.size()&&!app.pinned?mouse.x:anchor;
  if(inspection.symptom==graph::none){MoveToEx(dc,guideX,inner.top,nullptr);LineTo(dc,guideX,inner.bottom);}
  SelectObject(dc,previous);DeleteObject(guide);
  const int lineHeight=ui::d(15),boxHeight=ui::d(8)+static_cast<int>(lines.size())*lineHeight;
  const auto panel=graph::placeTooltip({plot.left,plot.top,plot.right,plot.bottom},
   std::min(anchor,mouse.x),std::max(anchor,mouse.x),mouse.y,ui::d(258),boxHeight,ui::d(12));
  if(panel.right>panel.left){
   const RECT box{panel.left,panel.top,panel.right,panel.bottom};ui::roundRect(dc,box,ui::d(7),ui::white,ui::hairline());
   RECT row{box.left+ui::d(9),box.top+ui::d(4),box.right-ui::d(9),box.top+ui::d(4)+lineHeight};
   for(std::size_t i=0;i<lines.size()&&row.bottom<=box.bottom;++i){
    words(dc,lines[i],row,i<2?ui::strong:ui::captionFont,ui::ink,DT_LEFT|DT_VCENTER);OffsetRect(&row,0,lineHeight);
   }
  }
 }
}
const Driver* selectedDriver(){
 const int row=ListView_GetNextItem(app.list,-1,LVNI_SELECTED);
 if(row>=0&&static_cast<std::size_t>(row)<app.table.size())return app.table[static_cast<std::size_t>(row)];
 return nullptr;
}
bool overview(){return app.run.phase!=RunPhase::Ready&&!app.selected&&!selectedDriver();}
// Findings first (the opened one with its evidence, cause and steps), then the scorecard, as far as the rail has room.
void drawOverview(HDC dc,RECT area){
 const int viewportBottom=area.bottom;
 int top=area.top-app.adviceScroll;
 const auto para=[&](const std::wstring& text,int,COLORREF colour,int indent){
  if(text.empty())return;
  RECT row{area.left+indent,top,area.right,top};
  SelectObject(dc,ui::captionFont);SetTextColor(dc,colour);RECT desired=row;DrawTextW(dc,text.c_str(),-1,&desired,DT_LEFT|DT_WORDBREAK|DT_CALCRECT|DT_NOPREFIX);
  DrawTextW(dc,text.c_str(),-1,&desired,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX);top=desired.bottom+ui::d(4);
 };
 const auto& found=app.found;
 words(dc,L"Findings",RECT{area.left,top,area.right,top+ui::d(22)},ui::section,ui::ink,DT_LEFT|DT_VCENTER);
 words(dc,found.empty()?L"":countText(found.size(),L"to look at",L"to look at"),RECT{area.left,top,area.right,top+ui::d(22)},ui::captionFont,ui::muted,DT_RIGHT|DT_VCENTER);top+=ui::d(26);
 if(found.empty())para(collecting()?L"Nothing over the limits so far.":L"Nothing over the limits in the measured areas.",2,ui::muted,0);
 for(std::size_t i=0;i<found.size();++i){
  const auto& f=found[i];const bool open=i==app.open;
  RECT title{area.left+ui::d(20),top+ui::d(3),area.right-ui::d(82),top+ui::d(3)};
  const auto old=SelectObject(dc,ui::strong);
  RECT measured=title;DrawTextW(dc,f.title.c_str(),-1,&measured,DT_WORDBREAK|DT_NOPREFIX|DT_CALCRECT);
  RECT row{area.left,top,area.right,top+std::clamp(measured.bottom-title.top+ui::d(6),LONG(ui::d(24)),LONG(ui::d(42)))};
  title.bottom=row.bottom;
  if(open){RECT band=row;ui::roundRect(dc,band,ui::d(4),ui::tintSoft(),CLR_NONE);}
  ui::glyph(dc,RECT{row.left,row.top,row.left+ui::d(18),row.bottom},static_cast<wchar_t>(open?0xE70D:0xE76C),ui::muted,9);
  ui::chip(dc,RECT{row.left,row.top,row.right-ui::d(4),row.top+ui::d(24)},gradeName(f.grade),toneOf(f.grade),false,true);
  SetTextColor(dc,ui::ink);DrawTextW(dc,f.title.c_str(),-1,&title,DT_WORDBREAK|DT_EDITCONTROL|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(dc,old);
  app.findingHits.push_back({row,i});top=row.bottom+ui::d(3);
  if(!open)continue;
  para(f.evidence,3,ui::ink,ui::d(20));
  para(std::wstring(confidenceName(f.confidence))+L" \u00B7 likely cause: "+f.cause,2,ui::muted,ui::d(20));
  for(const auto& step:f.steps)para(L"\u2022 "+step,2,ui::ink,ui::d(20));
  para(f.fixed,2,ui::muted,ui::d(20));top+=ui::d(4);
 }
 // The scorecard, compared with the last run on this PC.
 top+=ui::d(6);{RECT line{area.left,top,area.right,top+1};HBRUSH h=CreateSolidBrush(ui::hairline());FillRect(dc,&line,h);DeleteObject(h);}top+=ui::d(8);
 words(dc,L"Scorecard",RECT{area.left,top,area.right,top+ui::d(20)},ui::strong,ui::ink,DT_LEFT|DT_VCENTER);
 if(app.previous)words(dc,L"vs last run "+app.previous->when,RECT{area.left,top,area.right,top+ui::d(20)},ui::captionFont,ui::muted,DT_RIGHT|DT_VCENTER);top+=ui::d(22);
 for(const auto& a:app.card){
  RECT row{area.left,top,area.right,top+ui::d(22)};
  if(row.top<area.top||row.bottom>viewportBottom){top=row.bottom;continue;}
  const auto chip=ui::chip(dc,RECT{row.left,row.top,row.right-ui::d(4),row.bottom},gradeName(a.grade),toneOf(a.grade),false,true);LONG right=chip.right>chip.left?chip.left-ui::d(6):row.right;
  if(app.previous){const auto c=compare(app.previous->areas[static_cast<std::size_t>(a.id)].first,a.grade);
   if(c==Change::Better||c==Change::Worse){RECT mark{right-ui::d(54),row.top,right,row.bottom};words(dc,c==Change::Better?L"\u2191 better":L"\u2193 worse",mark,ui::captionFont,strongTone(c==Change::Better?1:3),DT_RIGHT|DT_VCENTER);right=mark.left-ui::d(4);}}
  words(dc,areaName(a.id),RECT{row.left,row.top,right,row.bottom},ui::captionFont,ui::ink,DT_LEFT|DT_VCENTER);top=row.bottom;
 }
 app.adviceMax=std::max(0,top+app.adviceScroll-viewportBottom);
 if(app.adviceScroll>app.adviceMax){app.adviceScroll=app.adviceMax;InvalidateRect(app.advice,nullptr,FALSE);}
}
std::wstring driverCheck(const Driver& driver){
 if(family(driver.file).name==family(L"ndis.sys").name)
  return L"To check "+driver.file+L", compare Wi-Fi with a run on wired Ethernet.";
 return L"Check for updates to the driver that provides "+driver.file+L", then repeat the measurement.";
}
void drawAdvice(HDC dc,RECT area){
 HBRUSH back=CreateSolidBrush(ui::white);FillRect(dc,&area,back);DeleteObject(back);
 app.findingHits.clear();app.backHit={};
 if(overview()){const auto old=SelectObject(dc,ui::body);SetBkMode(dc,TRANSPARENT);drawOverview(dc,area);SelectObject(dc,old);return;}
 app.adviceMax=0;app.adviceScroll=0;
 const auto& v=app.analysis;const auto* driver=selectedDriver();
 if(app.selected)driver=app.selected->peak.file.empty()?nullptr:app.stats.find(app.selected->peak.file);
 else if(!driver&&!v.focus.empty())driver=app.stats.find(v.focus);
 int top=area.top;const auto old=SelectObject(dc,ui::body);SetBkMode(dc,TRANSPARENT);
 const auto title=[&](const wchar_t* text,HFONT font){
  RECT row{area.left,top,area.right,top+ui::d(21)};
  words(dc,text,row,font,ui::ink,DT_LEFT|DT_VCENTER);top=row.bottom;
 };
 const auto para=[&](const std::wstring& text,int maxLines){
  if(text.empty())return;
  SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);
  RECT row{area.left,top,area.right,std::min(area.bottom,static_cast<LONG>(top+ui::d(16*maxLines)))};
  if(row.bottom-row.top<ui::d(16))return;
  RECT desired=row;DrawTextW(dc,text.c_str(),-1,&desired,DT_LEFT|DT_WORDBREAK|DT_CALCRECT|DT_NOPREFIX);
  DrawTextW(dc,text.c_str(),-1,&row,DT_LEFT|DT_WORDBREAK|DT_EDITCONTROL|DT_END_ELLIPSIS|DT_NOPREFIX);
  top=std::min(desired.bottom,row.bottom)+ui::d(6);
 };
 title(L"What to try",ui::section);
 if(app.run.phase!=RunPhase::Ready){app.backHit=RECT{area.left,area.top,area.right,area.top+ui::d(21)};words(dc,L"\u2039 All findings",app.backHit,ui::captionFont,ui::accent,DT_RIGHT|DT_VCENTER);}
 top+=ui::d(6);
 if(driver){
  para(driverCheck(*driver),3);
  para(driver->device.empty()?family(driver->file).name:driver->device,1);
 }
 const bool compact=area.bottom-area.top<ui::d(225);
 if(!v.observed.empty()||app.selected||driver){
  title(L"Observed",ui::strong);
  if(app.selected){
   const auto& e=*app.selected;
   para(e.symptom?L"Symptom marked at "+elapsedText(e.peak.at,true)+L". Compare nearby timing peaks.":
        elapsedText(e.peak.at,true)+L" · "+peakText(e.kind,e.peak),2);
  }else if(driver)para(L"Highest "+millis(driver->highest)+L" "+kindName(driver->worst)+L" · "+std::to_wstring(driver->count)+L" events",2);
  else para(v.observed,2);
 }
 if(!compact&&!v.related.empty()){title(L"Related activity",ui::strong);para(v.related,8);}
 if(!v.next.empty()&&!driver){
  title(L"Next check",ui::strong);
  para(v.next,3);
 }else if(app.run.phase==RunPhase::Ready)para(v.reason,3);
 // The usual fixes for this kind of driver, once it has crossed the 1 ms limit.
 if(driver&&driver->highest>=Good&&top<area.bottom-ui::d(40)){title(L"Fixes to try",ui::strong);for(const auto& step:family(driver->file).advice)para(L"• "+step,2);}
 SelectObject(dc,old);
}
// Driver rows drawn whole: file and description, device, a bar for the highest time with its value, count and total.
LRESULT drawRow(NMLVCUSTOMDRAW* c){
 if(c->nmcd.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW|CDRF_NOTIFYPOSTPAINT;if(c->nmcd.dwDrawStage==CDDS_ITEMPREPAINT)return CDRF_NOTIFYSUBITEMDRAW;
 if(c->nmcd.dwDrawStage==CDDS_POSTPAINT){RECT client{};GetClientRect(app.list,&client);RECT header{};GetWindowRect(ListView_GetHeader(app.list),&header);int top=header.bottom-header.top;const int count=ListView_GetItemCount(app.list);RECT last{};if(count>0&&ListView_GetItemRect(app.list,count-1,&last,LVIR_BOUNDS))top=std::max(top,static_cast<int>(last.bottom));if(top<client.bottom&&!ui::highContrast){RECT r{client.left,top,client.right,client.bottom};HBRUSH b=CreateSolidBrush(ui::white);FillRect(c->nmcd.hdc,&r,b);DeleteObject(b);}return CDRF_DODEFAULT;}
 if(c->nmcd.dwDrawStage!=(CDDS_ITEMPREPAINT|CDDS_SUBITEM)||ui::highContrast)return CDRF_DODEFAULT;
 const int row=static_cast<int>(c->nmcd.dwItemSpec),col=c->iSubItem;if(row<0||static_cast<std::size_t>(row)>=app.table.size())return CDRF_DODEFAULT;const auto& d=*app.table[static_cast<std::size_t>(row)];
 RECT r{};if(!ListView_GetSubItemRect(app.list,row,col,LVIR_BOUNDS,&r))return CDRF_DODEFAULT;const int span=ListView_GetColumnWidth(app.list,col);if(span<=0)return CDRF_SKIPDEFAULT;if(col==DriverColumn)r.right=r.left+span;
 HDC dc=c->nmcd.hdc;const bool selected=ListView_GetItemState(app.list,row,LVIS_SELECTED)!=0;HBRUSH back=CreateSolidBrush(selected?ui::tintAccent():ui::white);FillRect(dc,&r,back);DeleteObject(back);RECT t=r;t.left+=ui::d(8);t.right-=ui::d(8);
 const int level=levelOf(d.highest,d.worst);const COLORREF bar=level>=2?strongTone(level):selected?ui::accent:slate();
 switch(col){
  case DriverColumn:{RECT name=t;SIZE s{};auto old=SelectObject(dc,ui::body);GetTextExtentPoint32W(dc,d.file.c_str(),static_cast<int>(d.file.size()),&s);SelectObject(dc,old);name.right=std::min(t.right,t.left+s.cx+ui::d(2));words(dc,d.file,name,ui::body,ui::ink,DT_LEFT|DT_VCENTER);
   if(!d.description.empty())words(dc,d.description,RECT{name.right+ui::d(8),t.top,t.right,t.bottom},ui::captionFont,ui::muted,DT_LEFT|DT_VCENTER);break;}
  case DeviceColumn:words(dc,d.device.empty()?(lower(d.file).rfind(L"ntoskrnl",0)==0||lower(d.file).rfind(L"ntkrnl",0)==0?std::wstring(L"Windows kernel"):std::wstring(family(d.file).name)):d.device,t,ui::body,d.device.empty()?ui::muted:ui::ink,DT_LEFT|DT_VCENTER);break;
  case HighestColumn:{RECT value=t;value.left=t.right-ui::d(64);RECT track=t;track.right=value.left-ui::d(8);const int h=ui::d(6),mid=(t.top+t.bottom)/2;meter(dc,RECT{track.left,mid-h/2,track.right,mid-h/2+h},d.highest/std::max(Bad,app.table.front()->highest),bar);words(dc,millis(d.highest),value,ui::body,level>=2?strongTone(level):ui::ink,DT_RIGHT|DT_VCENTER);break;}
  case OverColumn:words(dc,std::to_wstring(d.over),t,d.over?ui::strong:ui::body,d.over?strongTone(std::max(level,2)):ui::muted,DT_RIGHT|DT_VCENTER);break;
  case CountColumn:words(dc,std::to_wstring(d.count),t,ui::body,ui::muted,DT_RIGHT|DT_VCENTER);break;
  default:words(dc,millis(d.total),t,ui::body,ui::muted,DT_RIGHT|DT_VCENTER);break;
 }
 return CDRF_SKIPDEFAULT;
}
void layout(){
 RECT c{};GetClientRect(app.window,&c);const int view=MulDiv(c.bottom,96,static_cast<int>(ui::dpi)),pad=16,gap=8;
 // Keep the driver list and advice in the page even when the window is short.
 const int width=MulDiv(c.right+((GetWindowLongW(app.window,GWL_STYLE)&WS_VSCROLL)?ui::scrollbarWidth(app.list):0),96,ui::dpi);
 const bool wide=width>=900;
 const int footer=width<1060?114:76;
 const int page=std::max(view,180+320+(wide?0:290)+10+footer);
 app.scroll=std::clamp(app.scroll,0,page-view);
 SCROLLINFO si{sizeof(si),SIF_RANGE|SIF_PAGE|SIF_POS,0,page-1,UINT(view),app.scroll,0};
 SetScrollInfo(app.window,SB_VERT,&si,TRUE);
 GetClientRect(app.window,&c);
 const int w=MulDiv(c.right,96,ui::dpi),y=-app.scroll,h=page+y;
 ui::place(ui::brandControl,16,y+11,28,28);ui::place(app.heading,52,y+10,96,30);ui::place(app.start,w-pad-120,y+10,120,30);ui::place(app.duration,w-pad-120-gap-130,y+10,130,240);
 // The subtitle shows only when it fits whole; a sentence cut off mid-word says less than none.
 const int subtitleRight=w-pad-120-gap-130-12;SIZE need{};{HDC dc=GetDC(app.subtitle);auto old=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(app.subtitle,WM_GETFONT,0,0)));GetTextExtentPoint32W(dc,Subtitle,static_cast<int>(wcslen(Subtitle)),&need);SelectObject(dc,old);ReleaseDC(app.subtitle,dc);}
 ShowWindow(app.subtitle,ui::d(subtitleRight-156)>=need.cx?SW_SHOWNA:SW_HIDE);ui::place(app.subtitle,156,y+10,std::max(1,subtitleRight-156),30);
 ui::place(app.summary,pad,y+48,w-2*pad,50);ui::place(app.banner,pad,y+106,w-2*pad,64);
 const int bar=h-footer,top=y+180,bottom=bar-10;
 ui::actionBar(app.window,bar);
 ui::place(app.save,pad,bar+13,112,32);ui::place(app.mark,pad+120,bar+13,158,32);ui::place(app.close,w-pad-90,bar+13,90,32);
 const bool stacked=footer>76;
 const int statusX=stacked?pad:pad+288,statusWidth=w-pad-statusX-(stacked?0:100);
 ui::place(app.status,statusX,stacked?bar+50:bar+6,statusWidth,36);
 ui::place(app.loss,statusX,stacked?bar+87:bar+45,statusWidth,22);
 const bool hasFaultSummary=app.run.phase!=RunPhase::Ready;
 const int faultHeight=hasFaultSummary?52:0;
 const int rail=wide?std::min(360,w*30/100):0,cardW=wide?w-2*pad-rail-10:w-2*pad;
 const int cardH=wide?bottom-top:std::min(bottom-top-290,(bottom-top-10)*62/100);
 ui::clearCards(app.window);ui::card(app.window,pad,top,cardW,cardH);
 const int graphH=std::max(96,std::min({220,std::max(140,cardH*50/100),cardH-faultHeight-142}));
 ui::place(app.unpin,pad+cardW-82,top+8,70,23);
 ui::place(app.graph,pad+12,top+10,cardW-24,graphH);
 refreshGraph();
 const int chipWidth=(cardW-40)/3;
 for(int i=0;i<3;++i)ui::place(app.evidenceButtons[static_cast<std::size_t>(i)],pad+12+i*(chipWidth+8),top+14+graphH,chipWidth,23);
 const int faultTop=top+cardH-8-faultHeight,linkWidth=118;
 const int listTop=graphH+(app.evidence[0]?42:14);
 ui::place(app.list,pad+8,top+listTop,cardW-16,std::max(1,cardH-listTop-12-faultHeight));
 RECT row{},client{};
 if(ListView_GetItemRect(app.list,0,&row,LVIR_BOUNDS)&&row.bottom>row.top){
  GetClientRect(app.list,&client);
  const int extra=(client.bottom-row.top)%(row.bottom-row.top);
  if(extra>0&&ListView_GetCountPerPage(app.list)>=2){
   RECT bounds{};GetWindowRect(app.list,&bounds);
   SetWindowPos(app.list,nullptr,0,0,bounds.right-bounds.left,bounds.bottom-bounds.top-extra,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
  }
 }
 ShowWindow(app.faultHeading,hasFaultSummary?SW_SHOWNA:SW_HIDE);
 ui::place(app.faultHeading,pad+12,faultTop,cardW-24,20);
 ui::place(app.faultProcesses,pad+12,faultTop+23,cardW-28-linkWidth,120);
 ui::place(app.faultLink,pad+cardW-linkWidth-8,faultTop+27,linkWidth,20);
 ShowWindow(app.driveLink,hasFaultSummary&&!app.preview?SW_SHOWNA:SW_HIDE);
 ui::place(app.driveLink,pad+cardW-linkWidth-8,faultTop+5,linkWidth,20);
 const int rx=wide?w-pad-rail:pad,ry=wide?top:top+cardH+10,rw=wide?rail:w-2*pad,rh=wide?bottom-top:bottom-(top+cardH+10);ui::card(app.window,rx,ry,rw,rh);ui::place(app.advice,rx+14,ry+12,rw-28,std::max(1,rh-24));
 const int room=cardW-16-MulDiv(ui::scrollbarWidth(app.list),96,static_cast<int>(ui::dpi))-6;int widths[ColumnCount]={0,room>=700?200:0,170,84,70,90};int used=0;for(int i:widths)used+=i;widths[DriverColumn]=std::max(150,room-used);
 for(int i=0;i<ColumnCount;++i)ListView_SetColumnWidth(app.list,i,ui::d(widths[i]));ui::laidOut(app.window);
}
void setLabel(HWND window,const std::wstring& value){
 wchar_t current[512]{};GetWindowTextW(window,current,512);
 if(value!=current)SetWindowTextW(window,value.c_str());
}
std::wstring faultLabel(const HardFaultRow& row){
 return (row.name.empty()?L"PID "+std::to_wstring(row.process.pid):row.name+L" (PID "+std::to_wstring(row.process.pid)+L")")+
        L": "+std::to_wstring(row.count);
}
const HardFaultRow* focusedFault(){
 const auto i=SendMessageW(app.faultProcesses,CB_GETCURSEL,0,0);
 return i>=0&&static_cast<std::size_t>(i)<app.faults.top.size()?&app.faults.top[static_cast<std::size_t>(i)]:nullptr;
}
void refreshFaultLink(){
 const auto* row=focusedFault();
 ShowWindow(app.faultLink,row&&row->process.created&&(app.preview||!app.wayMon.empty())?SW_SHOWNA:SW_HIDE);
}
void refreshFaults(){
 const auto count=app.faults.top.size();
 auto title=!app.run.traceStarted?std::wstring(L"Hard faults: trace unavailable"):
  count?std::wstring(L"Hard faults (top processes)"):std::wstring(L"Hard faults: none attributed");
 if(app.faults.unattributed)title+=L" ? "+std::to_wstring(app.faults.unattributed)+L" unattributed";
 setLabel(app.faultHeading,title);
 ShowWindow(app.faultProcesses,count?SW_SHOWNA:SW_HIDE);
 refreshFaultLink();
}
void updateFaults(HardFaultSummary fresh){
 const auto* previously=focusedFault();
 const auto retained=previously?previously->process:home::InspectedProcess{};
 const auto identity=[](const HardFaultRow& row,home::InspectedProcess process){
  return row.process.pid==process.pid&&row.process.created==process.created;
 };
 const auto same=[&](const HardFaultRow& a,const HardFaultRow& b){
  return identity(a,b.process)&&a.count==b.count&&a.name==b.name;
 };
 if(app.faults.top.size()!=fresh.top.size()||!std::equal(app.faults.top.begin(),app.faults.top.end(),fresh.top.begin(),same)){
  SendMessageW(app.faultProcesses,CB_RESETCONTENT,0,0);
  WPARAM selected=0;
  for(std::size_t i=0;i<fresh.top.size();++i){
   const auto label=faultLabel(fresh.top[i]);
   SendMessageW(app.faultProcesses,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
   if(identity(fresh.top[i],retained))selected=i;
  }
  if(!fresh.top.empty())SendMessageW(app.faultProcesses,CB_SETCURSEL,selected,0);
 }
 app.faults=std::move(fresh);
 refreshFaults();
}
void refreshChips(){
 const bool hadChips=app.evidence[0].has_value();
 std::vector<Evidence> candidates;
 for(const auto kind:Types){
  const Peak* biggest=nullptr;
  for(const auto& second:app.stats.seconds()){
   const auto& p=second.peak(kind);if(p.micros>=limit(kind)&&(!biggest||p.micros>biggest->micros))biggest=&p;
  }
  if(biggest)candidates.push_back({kind,*biggest});
 }
 if(candidates.size()<app.evidence.size()&&!app.stats.symptoms().empty())candidates.push_back({Kind::Wake,Peak{0.0,app.stats.symptoms().back(),{}},true});
 if(candidates.size()<app.evidence.size()){
  std::vector<Evidence> others;
  for(const auto& second:app.stats.seconds())for(const auto kind:Types){
   const auto& p=second.peak(kind);if(p.micros<limit(kind))continue;
   Evidence e{kind,p};if(std::none_of(candidates.begin(),candidates.end(),[&](const auto& current){return sameEvidence(e,current);}))others.push_back(std::move(e));
  }
  std::stable_sort(others.begin(),others.end(),[](const auto& a,const auto& b){return a.peak.micros/limit(a.kind)>b.peak.micros/limit(b.kind);});
  for(const auto& other:others){if(candidates.size()==app.evidence.size())break;candidates.push_back(other);}
 }
 std::stable_sort(candidates.begin(),candidates.end(),[](const auto& a,const auto& b){return a.peak.at<b.peak.at;});
 int selected=-1;
 for(std::size_t i=0;i<app.evidence.size();++i){
  const HWND button=app.evidenceButtons[i];
  if(i>=candidates.size()){app.evidence[i].reset();ShowWindow(button,SW_HIDE);continue;}
  app.evidence[i]=candidates[i];setLabel(button,evidenceName(candidates[i]));ShowWindow(button,SW_SHOWNA);
  if(app.selected&&sameEvidence(*app.selected,candidates[i]))selected=static_cast<int>(i);
 }
 if(hadChips!=app.evidence[0].has_value())layout();
 ui::choose(app.evidenceButtons.data(),static_cast<int>(app.evidenceButtons.size()),selected);
}
void selectDriver(const std::wstring& file){
 app.syncingSelection=true;
 ListView_SetItemState(app.list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
 if(!file.empty())for(std::size_t i=0;i<app.table.size();++i)if(lower(app.table[i]->file)==lower(file)){
  const auto row=static_cast<int>(i);ListView_SetItemState(app.list,row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
  ListView_EnsureVisible(app.list,row,FALSE);break;
 }
 app.syncingSelection=false;
}
void refreshAdviceLabel(){
 auto summary=app.analysis.observed;
 if(overview())summary=app.found.empty()?std::wstring(L"Findings: nothing over the limits"):L"Findings: "+app.found.front().title+L". "+app.found.front().evidence;
 if(app.selected)summary=app.selected->symptom?L"Symptom marked at "+elapsedText(app.selected->peak.at,true):elapsedText(app.selected->peak.at,true)+L". "+peakText(app.selected->kind,app.selected->peak);
 else if(const auto* driver=selectedDriver())summary=driver->file+L". Highest "+millis(driver->highest)+L" "+kindName(driver->worst);
 if(const auto* driver=selectedDriver())summary=driverCheck(*driver)+L" "+summary;
 setLabel(app.advice,summary+L". "+app.analysis.related+L" "+app.analysis.next);InvalidateRect(app.advice,nullptr,FALSE);
}
void refreshTable(bool samplesChanged=true){
 if(samplesChanged)refreshGraph(true);
 const auto* old=selectedDriver();const std::wstring keep=old?old->file:L"";
 const auto fresh=app.stats.drivers();
 if(app.table!=fresh){
  app.syncingSelection=true;app.table=fresh;
  ListView_SetItemCountEx(app.list,static_cast<int>(app.table.size()),LVSICF_NOSCROLL|LVSICF_NOINVALIDATEALL);
  app.syncingSelection=false;selectDriver(keep);
 }
 refreshChips();
 refreshFaults();
 app.analysis=judge(app.stats,app.run,&app.table); // app.table is this refresh's driver list
 if(app.run.phase!=RunPhase::Ready){app.card=scorecard(app.stats,app.run);app.fit=fitness(app.stats,app.run,app.card);app.found=findings(app.stats,app.run,app.card);}else app.found.clear();
 setLabel(app.banner,app.analysis.headline+L". "+app.analysis.reason);
 refreshAdviceLabel();
 for(HWND w:{app.list,app.summary,app.banner,app.graph})InvalidateRect(w,nullptr,FALSE);
}
void status(){
 std::wstring line,loss;
 if(app.run.phase==RunPhase::Ready)line=app.preview?L"Replay preview":L"Ready to measure";
 else {
  line=L"Wake: "+sampleLabel(app.stats,app.run,Kind::Wake)+L" · DPC: "+sampleLabel(app.stats,app.run,Kind::Dpc)+L" · ISR: "+sampleLabel(app.stats,app.run,Kind::Isr);
  if(app.run.pingStarted)line+=L" · Gateway: "+std::to_wstring(app.stats.pingSent())+L" pings, "+std::to_wstring(app.stats.pingLost())+L" lost";
  if(app.run.internetStarted)line+=L" · Internet: "+std::to_wstring(app.stats.internetSent())+L" pings, "+std::to_wstring(app.stats.internetLost())+L" lost";
  if(app.run.cpuStarted&&app.stats.cpuSpeedSamples())line+=L" · CPU: "+percentText(app.stats.averageSpeed())+L" of normal";
  if(app.run.wifiStarted&&app.stats.wifiSamples())line+=app.stats.drops()?L" · Wi-Fi: "+std::to_wstring(app.stats.drops())+(app.stats.drops()==1?L" drop":L" drops"):L" · Wi-Fi: lowest "+percentText(app.stats.lowestWifi());
  loss=app.preview?L"Replay data · "+lossLabel(app.run):lossLabel(app.run);
  if(app.run.wakeInterrupted)loss=L"Wake probe interrupted · "+loss;
  if(app.run.trace.interrupted)loss=L"Driver trace interrupted · "+loss;
 }
 if(GetTickCount64()<app.messageUntil)loss=app.message;
 setLabel(app.status,line);setLabel(app.loss,loss);
}
void drain(){
 double wake=-1.0;
 for(const auto& e:app.feed.take()){
  if(!collecting()||e.end<app.began||(app.ended&&e.end>app.ended))continue;
  const double at=static_cast<double>(e.end-app.began)/frequencyValue;
  if(e.kind==Kind::Wake){if(app.stats.add(Kind::Wake,at,e.micros))wake=std::max(wake,e.micros);continue;}
  if(const auto* driver=app.engine->resolve(e.routine))app.stats.add(e.kind,at,e.micros,driver->file,driver->description,driver->device);
  else app.stats.add(e.kind,at,e.micros,L"Unknown driver");
 }
 for(const auto& ping:app.engine->takePings()){
  if(!collecting()||ping.sent<app.began||(app.ended&&ping.sent>app.ended))continue;
  const double at=static_cast<double>(ping.sent-app.began)/frequencyValue;
  if(ping.internet)app.stats.addInternetPing(at,ping.micros);else app.stats.addPing(at,ping.micros);
 }
 if(app.run.internetStarted)app.run.internet=app.engine->internetName();
 for(const auto& r:app.engine->takeCpu()){
  if(!collecting()||r.at<app.began||(app.ended&&r.at>app.ended))continue;
  app.stats.addCpu(static_cast<double>(r.at-app.began)/frequencyValue,r.speed,r.allowed);
 }
 for(const auto& r:app.engine->takeWifi()){
  if(!collecting()||r.at<app.began||(app.ended&&r.at>app.ended))continue;
  app.stats.addWifi(static_cast<double>(r.at-app.began)/frequencyValue,r.quality,r.dbm,r.mbps,r.roamed);
 }
 if(wake>=0.0)app.wakeNow=wake;
 app.run.queueDrops=app.feed.drops();
}
void readHealth(){
 app.run.wakeInterrupted=app.engine->wakeInterrupted();
 if(app.run.traceStarted){
  app.run.trace=app.engine->traceHealth();
  if(!SendMessageW(app.faultProcesses,CB_GETDROPPEDSTATE,0,0)||!collecting()||app.ended)updateFaults(app.engine->hardFaults());
 }
 app.lastHealth=GetTickCount64();
}
std::wstring lastRunFile(){
 wchar_t local[MAX_PATH]{};const DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,MAX_PATH);if(!n||n>=MAX_PATH)return L"";
 const auto dir=std::wstring(local)+L"\\Waymark\\WayLate";CreateDirectoryW((std::wstring(local)+L"\\Waymark").c_str(),nullptr);CreateDirectoryW(dir.c_str(),nullptr);return dir+L"\\last-run.txt";
}
std::optional<Summary> readLastRun(){
 const auto path=lastRunFile();if(path.empty())return {};
 HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);if(f==INVALID_HANDLE_VALUE)return {};
 std::string bytes;LARGE_INTEGER size{};if(GetFileSizeEx(f,&size)&&size.QuadPart>0&&size.QuadPart<65536){bytes.resize(static_cast<std::size_t>(size.QuadPart));DWORD read=0;if(!ReadFile(f,bytes.data(),static_cast<DWORD>(bytes.size()),&read,nullptr))read=0;bytes.resize(read);}
 CloseHandle(f);if(bytes.empty())return {};
 std::wstring text(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8,0,bytes.data(),static_cast<int>(bytes.size()),nullptr,0)),L'\0');
 if(text.empty()||MultiByteToWideChar(CP_UTF8,0,bytes.data(),static_cast<int>(bytes.size()),text.data(),static_cast<int>(text.size()))!=static_cast<int>(text.size()))return {};
 return parse(text);
}
std::optional<Evidence> worstSpike(){
 std::optional<Evidence> worst;
 for(const auto& second:app.stats.seconds())for(const auto kind:Types){
  const auto& peak=second.peak(kind);
  if(peak.micros>=limit(kind)&&(!worst||peak.micros>worst->peak.micros))worst=Evidence{kind,peak};
 }
 return worst;
}
void stop(){
 if(!collecting())return;
 app.ended=now();app.run.seconds=static_cast<double>(app.ended-app.began)/frequencyValue;
 app.engine->stop();drain();readHealth();
 app.run.phase=app.run.seconds>=app.length?RunPhase::Finished:RunPhase::Stopped;
 layout();
 SetWindowTextW(app.start,L"Start");RemovePropW(app.start,L"WaymarkDanger");InvalidateRect(app.start,nullptr,FALSE);
 EnableWindow(app.duration,TRUE);SetWindowTextW(app.mark,L"Jump to worst spike");
 EnableWindow(app.mark,worstSpike().has_value());
 refreshTable();status();
 // Thirty seconds or more makes a fair baseline; a run stopped at once does not replace the last one.
 if(!app.preview&&app.run.seconds>=30.0){const auto path=lastRunFile();if(!path.empty())atomic_text_save::save(path,serialize(summarize(app.card,bench_log::now())));}
 if(!app.preview)bench_log::appendToLast({bench_log::now(),L"WayLate",L"Latency check",app.analysis.headline,L"",L"",runLabel(app.stats,app.run)+L" · "+elapsedText(app.run.seconds)});
}
void showPin(){
 app.graphDirty=true;
 if(!app.pinned&&GetFocus()==app.unpin)SetFocus(app.start);
 ShowWindow(app.unpin,app.pinned?SW_SHOWNA:SW_HIDE);
 InvalidateRect(app.graph,nullptr,FALSE);
}
void clearPin(){
 app.pinned.reset();app.hoverPoint={-1,-1};showPin();
}
void start(){
 if(collecting()){stop();return;}
 const double lengths[]={60.0,300.0,600.0};const auto pick=SendMessageW(app.duration,CB_GETCURSEL,0,0);app.length=lengths[pick>=0&&pick<3?pick:1];
 selectDriver(L"");app.table.clear();ListView_SetItemCountEx(app.list,0,LVSICF_NOSCROLL);
 clearPin();app.adviceScroll=0;
 app.stats.clear();app.feed.clear();updateFaults({});app.selected.reset();app.wakeNow=-1.0;app.run={};app.ended=0;app.messageUntil=0;app.open=0;
 if(!app.preview)app.previous=readLastRun();
 app.began=now();const auto sources=app.engine->start(app.feed);app.run.wakeStarted=sources.wake;app.run.traceStarted=sources.trace;app.run.pingStarted=sources.ping;app.run.gateway=sources.gateway;app.run.internetStarted=sources.internet;app.run.internet=app.engine->internetName();app.run.cpuStarted=sources.cpu;app.run.wifiStarted=sources.wifi;app.run.wifi=sources.wifiName;
 app.run.phase=RunPhase::Collecting;app.wayMon=home::availableConnectedTool(home::WayLateTool,home::WayMonTool);readHealth();layout();
 if(!app.preview&&sources.trace&&wow64()){app.run.driverNames=false;app.message=L"32-bit WayLate on 64-bit Windows cannot name drivers: run the 64-bit WayLate";app.messageUntil=GetTickCount64()+20000;}
 SetWindowTextW(app.start,L"Stop");SetPropW(app.start,L"WaymarkDanger",reinterpret_cast<HANDLE>(1));InvalidateRect(app.start,nullptr,FALSE);
 EnableWindow(app.duration,FALSE);SetWindowTextW(app.mark,L"Mark symptom");EnableWindow(app.mark,TRUE);EnableWindow(app.save,TRUE);
 refreshTable();status();
}
void chooseEvidence(const Evidence& evidence){
 app.selected=evidence;selectDriver(evidence.peak.file);refreshTable(false);
}
LRESULT CALLBACK inspectionProc(HWND w,UINT msg,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR){
 if(w==app.graph){
  if(msg==WM_MOUSEMOVE){
   if(app.hoverPoint.x<0){TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,w,0};TrackMouseEvent(&track);}
   const POINT mouse{static_cast<short>(LOWORD(b)),static_cast<short>(HIWORD(b))};
   if(!app.pinned&&(graphBucket(mouse)||graphBucket(app.hoverPoint)||PtInRect(&app.plotHit,mouse)))
    InvalidateRect(w,nullptr,FALSE);
   app.hoverPoint=mouse;
  }else if(msg==WM_MOUSELEAVE){app.hoverPoint={-1,-1};if(!app.pinned)InvalidateRect(w,nullptr,FALSE);}
 }else if(msg==WM_MOUSEWHEEL&&app.adviceMax>0){
  app.adviceScroll=std::clamp(app.adviceScroll-GET_WHEEL_DELTA_WPARAM(a)*ui::d(54)/WHEEL_DELTA,0,app.adviceMax);
  InvalidateRect(w,nullptr,FALSE);return 0;
 }
 return DefSubclassProc(w,msg,a,b);
}
void pickSpike(POINT p){
 const auto hit=inspectGraph(p);
 const auto point=hit.point;
 if(app.pinned&&app.pinned->point.second==point.second&&app.pinned->point.series==point.series&&
    app.pinned->episode==hit.episode&&app.pinned->symptom==hit.symptom){
  clearPin();return;
 }
 app.pinned.reset();app.pinPoint=p;
 if(hit.symptom!=graph::none){
  app.pinned=hit;
  chooseEvidence({Kind::Wake,Peak{0.0,app.stats.symptoms()[hit.symptom],{}},true});
 }else if(point.second<app.stats.seconds().size()){
  app.pinned=hit;
  const auto& second=app.stats.seconds()[point.second];
  const auto& wake=second.peak(Kind::Wake);
  const auto kind=topDriverKind(second);const auto& driver=second.peak(kind);
  if(hit.episode!=graph::none)chooseEvidence({Kind::Wake,wake});
  else if(point.series==graph::Dpc||point.series==graph::Isr){
   const auto picked=graph::kind(point.series);chooseEvidence({picked,second.peak(picked)});
  }else if(!driver.file.empty()&&driver.micros>=Good&&!driverTooShort(driver.micros,wake.micros))
   chooseEvidence({kind,driver});
  else if(point.series==graph::Wake&&wake.measured())chooseEvidence({Kind::Wake,wake});
  else if(point.series>=graph::Gateway){app.selected.reset();selectDriver(L"");refreshTable(false);}
 }
 showPin();
}
void pickFinding(){
 POINT p{};GetCursorPos(&p);ScreenToClient(app.advice,&p);
 if(PtInRect(&app.backHit,p)){app.selected.reset();selectDriver(L"");refreshAdviceLabel();return;}
 for(const auto& [hit,index]:app.findingHits)if(PtInRect(&hit,p)){app.open=app.open==index?SIZE_MAX:index;InvalidateRect(app.advice,nullptr,FALSE);return;}
}
void markSymptom(){
 if(!collecting())return;
 const double at=elapsed();app.stats.markSymptom(at);refreshGraph(true);
 chooseEvidence({Kind::Wake,Peak{0.0,at,{}},true});
 app.message=L"Symptom marked at "+elapsedText(at,true);app.messageUntil=GetTickCount64()+3000;status();
}
bool copyText(const std::wstring& text){if(!OpenClipboard(app.window))return false;EmptyClipboard();const auto bytes=(text.size()+1)*sizeof(wchar_t);HGLOBAL h=GlobalAlloc(GMEM_MOVEABLE,bytes);bool ok=false;if(h){if(void* p=GlobalLock(h)){memcpy(p,text.c_str(),bytes);GlobalUnlock(h);ok=SetClipboardData(CF_UNICODETEXT,h)!=nullptr;}if(!ok)GlobalFree(h);}CloseClipboard();return ok;}
void saveReport(){
 if(app.run.phase==RunPhase::Ready)return;
 if(collecting()){drain();readHealth();refreshTable();}
 auto snapshot=app.run;snapshot.seconds=elapsed();
 wchar_t computer[MAX_COMPUTERNAME_LENGTH+1]{};DWORD n=MAX_COMPUTERNAME_LENGTH+1;GetComputerNameW(computer,&n);auto text=fullReport(app.stats,snapshot,bench_log::now(),computer,app.preview,app.previous);
 text+=L"\r\nHard faults (page-fault I/O)\r\n";
 if(!snapshot.traceStarted)text+=L"Trace unavailable.\r\n";
 else {
  if(app.faults.top.empty())text+=L"No faults attributed to a process.\r\n";
  for(const auto& row:app.faults.top)text+=faultLabel(row)+L"\r\n";
  if(app.faults.unattributed)text+=std::to_wstring(app.faults.unattributed)+L" unattributed.\r\n";
 }
 const auto folder=bench_log::lastFolder();std::wstring outcome;
 if(!folder.empty()&&bench_log::plainFolder(folder)){std::wstring stamp=bench_log::now();for(auto& ch:stamp)if(ch==L':'||ch==L' ')ch=L'-';const auto path=folder+(folder.back()==L'\\'?L"":L"\\")+L"WayLate-report-"+stamp+L".txt";
  const bool ok=!text.empty()&&atomic_text_save::save(path,L"\xFEFF"+text,atomic_text_save::Mode::CreateOnly); // written beside, then moved into place: a failed save never leaves part of a report
  if(ok){if(!app.preview)bench_log::append(folder,{bench_log::now(),L"WayLate",L"Report",path,L"",L"",L"saved"});outcome=L"Report saved to "+path;}}
 if(outcome.empty())outcome=copyText(text)?L"Report copied to the clipboard":L"Could not save or copy the report";
 app.message=outcome;app.messageUntil=GetTickCount64()+8000;status();}
LRESULT CALLBACK windowProc(HWND w,UINT m,WPARAM a,LPARAM b){if(LRESULT painted=0;ui::paintSurface(w,m,painted))return painted;
 switch(m){
 case WM_CREATE:{app.window=w;SetPropW(w,L"WaymarkCanvas",(HANDLE)1);ui::init(w);ui::surface(w);ui::symbolSize(ui::brandControl,28);
  app.heading=ui::canvasText(w,L"WayLate",idHeading,ui::section);app.subtitle=ui::canvasText(w,Subtitle,idSubtitle,nullptr,SS_CENTERIMAGE|SS_ENDELLIPSIS);ui::secondary(app.subtitle);
  app.duration=CreateWindowExW(0,WC_COMBOBOXW,L"Run length",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)idDuration,nullptr,nullptr);SendMessageW(app.duration,WM_SETFONT,(WPARAM)ui::body,FALSE);
  for(auto item:{L"1 minute",L"5 minutes",L"10 minutes"})SendMessageW(app.duration,CB_ADDSTRING,0,(LPARAM)item);SendMessageW(app.duration,CB_SETCURSEL,1,0);ui::dropdown(app.duration);SendMessageW(app.duration,CB_SETITEMHEIGHT,WPARAM(-1),ui::d(22));
  app.start=ui::button(w,L"Start",idStart,true);
  app.unpin=ui::button(w,L"Unpin ×",idUnpin);
  SetPropW(app.unpin,L"WaymarkLink",reinterpret_cast<HANDLE>(1));ShowWindow(app.unpin,SW_HIDE);
  for(auto [slot,id]:{std::pair<HWND*,int>{&app.summary,idSummary},{&app.banner,idBanner},{&app.graph,idGraph},{&app.advice,idAdvice}})*slot=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS|SS_OWNERDRAW|(id==idGraph||id==idAdvice?SS_NOTIFY:0),0,0,1,1,w,(HMENU)(INT_PTR)id,nullptr,nullptr);
  SetWindowSubclass(app.graph,inspectionProc,1,0);SetWindowSubclass(app.advice,inspectionProc,1,0);
  app.list=CreateWindowExW(0,WC_LISTVIEWW,L"Drivers",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_OWNERDATA|LVS_SINGLESEL|LVS_SHOWSELALWAYS|LVS_SHAREIMAGELISTS,0,0,1,1,w,(HMENU)(INT_PTR)idList,nullptr,nullptr);SendMessageW(app.list,WM_SETFONT,(WPARAM)ui::body,FALSE);
  ListView_SetExtendedListViewStyle(app.list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);const wchar_t* heads[ColumnCount]={L"Driver",L"Device",L"Highest",L"Over 1 ms",L"Count",L"Total"};
  for(int i=0;i<ColumnCount;++i){LVCOLUMNW col{};col.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_FMT;col.fmt=i>=OverColumn?LVCFMT_RIGHT:LVCFMT_LEFT;col.pszText=const_cast<wchar_t*>(heads[i]);col.cx=100;ListView_InsertColumn(app.list,i,&col);}ui::modern(app.list);ui::polishList(app.list);
  app.rows=ImageList_Create(1,ui::d(26),ILC_COLOR32,1,0);ListView_SetImageList(app.list,app.rows,LVSIL_SMALL);
  for(std::size_t i=0;i<app.evidenceButtons.size();++i){
   auto& chip=app.evidenceButtons[i];chip=ui::button(w,L"",idEvidence+static_cast<int>(i));ShowWindow(chip,SW_HIDE);
  }
  app.faultHeading=ui::text(w,L"",idFaults,ui::strong,SS_CENTERIMAGE|SS_ENDELLIPSIS);
  app.faultProcesses=CreateWindowExW(0,WC_COMBOBOXW,L"Processes with hard faults",WS_CHILD|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,
   0,0,1,1,w,reinterpret_cast<HMENU>(static_cast<INT_PTR>(idFaults+1)),nullptr,nullptr);
  SendMessageW(app.faultProcesses,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),FALSE);
  ui::dropdown(app.faultProcesses);SendMessageW(app.faultProcesses,CB_SETITEMHEIGHT,WPARAM(-1),ui::d(22));
  app.faultLink=CreateWindowExW(0,WC_LINK,L"<a>Open in WayMon</a>",WS_CHILD|WS_TABSTOP|LWS_TRANSPARENT,
   0,0,1,1,w,nullptr,nullptr,nullptr);
  SendMessageW(app.faultLink,WM_SETFONT,reinterpret_cast<WPARAM>(ui::captionFont),FALSE);
  EnableWindow(app.faultLink,!app.preview);
  app.driveLink=CreateWindowExW(0,WC_LINK,L"<a>Drive Health</a>",WS_CHILD|WS_TABSTOP|LWS_TRANSPARENT,
       0,0,1,1,w,nullptr,GetModuleHandleW(nullptr),nullptr);
  SendMessageW(app.driveLink,WM_SETFONT,reinterpret_cast<WPARAM>(ui::captionFont),FALSE);
  app.save=ui::button(w,L"Save report",idSave);app.mark=ui::button(w,L"Mark symptom",idMark);app.close=ui::button(w,L"Close",idClose);
  for(auto [slot,id]:{std::pair<HWND*,int>{&app.status,idStatus},{&app.loss,idLoss}}){*slot=ui::text(w,L"",id,ui::captionFont,SS_LEFT|SS_NOPREFIX);ui::secondary(*slot);}
  EnableWindow(app.save,FALSE);EnableWindow(app.mark,FALSE);
  SetTimer(w,1,250,nullptr);layout();refreshTable();status();return 0;}
 case WM_SIZE:layout();return 0;
 case WM_DPICHANGED:app.graphDirty=true;ui::changeDpi(w,a,b);ui::symbolSize(ui::brandControl,28);layout();return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(a,b))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:app.graphDirty=true;ui::changeDpi(w,MAKELONG(ui::dpi,ui::dpi),0);layout();return 0;
 case WM_GETMINMAXINFO:{auto info=reinterpret_cast<MINMAXINFO*>(b);info->ptMinTrackSize={ui::d(700),ui::d(610)};return 0;}
 case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
 case WM_DRAWITEM:{auto item=reinterpret_cast<DRAWITEMSTRUCT*>(b);const auto id=static_cast<int>(item->CtlID);
  if(id==idSummary){ui::buffered(item,[](DRAWITEMSTRUCT* q){drawSummary(q->hDC,q->rcItem);});return TRUE;}if(id==idBanner){ui::buffered(item,[](DRAWITEMSTRUCT* q){drawBanner(q->hDC,q->rcItem);});return TRUE;}
  if(id==idGraph){ui::buffered(item,[](DRAWITEMSTRUCT* q){drawGraph(q->hDC,q->rcItem);});return TRUE;}if(id==idAdvice){ui::buffered(item,[](DRAWITEMSTRUCT* q){drawAdvice(q->hDC,q->rcItem);});return TRUE;}
  if(ui::drawButton(b))return TRUE;break;}
 case WM_NOTIFY:{auto header=reinterpret_cast<NMHDR*>(b);
  if(header->hwndFrom==app.driveLink&&(header->code==NM_CLICK||header->code==NM_RETURN)){
   if(!app.preview)tool_links::open(w,tool_links::path(L"Support",L"WaymarkDiskImageClone.exe"),L"--drive-health",L"Drive Health");
   return 0;
  }
  if(header->hwndFrom==app.faultLink&&(header->code==NM_CLICK||header->code==NM_RETURN)){
   if(const auto* row=focusedFault();!app.preview&&row&&row->process.created){
    const auto args=home::inspectArguments(row->process);
    if(!home::openConnectedTool(w,home::availableConnectedTool(home::WayLateTool,home::WayMonTool),args.c_str())){
     app.message=L"WayMon could not open.";app.messageUntil=GetTickCount64()+8000;status();
    }
   }
   return 0;
  }
  if(header->hwndFrom!=app.list)break;if(header->code==NM_CUSTOMDRAW)return drawRow(reinterpret_cast<NMLVCUSTOMDRAW*>(b));
  if(header->code==LVN_GETDISPINFOW){auto info=reinterpret_cast<NMLVDISPINFOW*>(b);const auto row=static_cast<std::size_t>(info->item.iItem);if(row<app.table.size()&&(info->item.mask&LVIF_TEXT)&&info->item.pszText){const auto& d=*app.table[row];const std::wstring v=info->item.iSubItem==DriverColumn?d.file:info->item.iSubItem==DeviceColumn?d.device:info->item.iSubItem==HighestColumn?millis(d.highest):info->item.iSubItem==OverColumn?std::to_wstring(d.over):info->item.iSubItem==CountColumn?std::to_wstring(d.count):millis(d.total);wcsncpy_s(info->item.pszText,static_cast<std::size_t>(info->item.cchTextMax),v.c_str(),_TRUNCATE);}return 0;}
  if(header->code==LVN_ITEMCHANGED){
   const auto* changed=reinterpret_cast<NMLISTVIEW*>(b);
   if(!app.syncingSelection&&(changed->uNewState&LVIS_SELECTED)&&!(changed->uOldState&LVIS_SELECTED)){
    app.selected.reset();refreshChips();refreshAdviceLabel();InvalidateRect(app.graph,nullptr,FALSE);
   }
   return 0;
  }break;}
 case WM_KEYDOWN:if(a==VK_ESCAPE&&app.pinned){clearPin();return 0;}break;
 case WM_COMMAND:{
  const int id=LOWORD(a);
  if(id==idFaults+1&&HIWORD(a)==CBN_SELCHANGE){refreshFaultLink();return 0;}
  if(HIWORD(a)!=BN_CLICKED)return 0;
  if(id==idUnpin||(id==IDCANCEL&&app.pinned))clearPin();else if(id==idStart)start();else if(id==idSave)saveReport();else if(id==idGraph){POINT p{};GetCursorPos(&p);ScreenToClient(app.graph,&p);pickSpike(p);}else if(id==idAdvice)pickFinding();else if(id==idMark){
   if(collecting())markSymptom();
   else if(const auto worst=worstSpike()){
    app.pinPoint={-1,-1};
    app.pinned=Inspection{{graph::series(worst->kind),static_cast<std::size_t>(worst->peak.at)}};
    chooseEvidence(*worst);showPin();
   }
  }
  else if(id==idClose)SendMessageW(w,WM_CLOSE,0,0);
  else if(id>=idEvidence&&id<idEvidence+static_cast<int>(app.evidence.size())){const auto& evidence=app.evidence[static_cast<std::size_t>(id-idEvidence)];if(evidence)chooseEvidence(*evidence);}
  return 0;
 }
 case WM_TIMER:if(a==1){
  if(collecting()&&elapsed()>=app.length)stop();
  if(collecting()){drain();if(GetTickCount64()-app.lastHealth>=1000)readHealth();refreshTable();}
  status();
 }return 0;
 case WM_VSCROLL:{
  SCROLLINFO si{sizeof(si),SIF_ALL};GetScrollInfo(w,SB_VERT,&si);
  switch(LOWORD(a)){
   case SB_TOP:app.scroll=0;break;
   case SB_BOTTOM:app.scroll=si.nMax;break;
   case SB_LINEUP:app.scroll-=32;break;
   case SB_LINEDOWN:app.scroll+=32;break;
   case SB_PAGEUP:app.scroll-=int(si.nPage);break;
   case SB_PAGEDOWN:app.scroll+=int(si.nPage);break;
   case SB_THUMBPOSITION:case SB_THUMBTRACK:app.scroll=si.nTrackPos;break;
   default:return 0;
  }
  layout();return 0;
 }
 case WM_MOUSEWHEEL:{
  RECT rail{};GetWindowRect(app.advice,&rail);
  const POINT cursor{static_cast<short>(LOWORD(b)),static_cast<short>(HIWORD(b))};
  if(app.adviceMax>0&&PtInRect(&rail,cursor))return ui::forwardWheel(app.advice,m,a,b);
  if(GetWindowLongW(w,GWL_STYLE)&WS_VSCROLL){app.scroll-=GET_WHEEL_DELTA_WPARAM(a)*64/WHEEL_DELTA;layout();return 0;}
  return DefWindowProcW(w,m,a,b);
 }
 case WM_CLOSE:stop();DestroyWindow(w);return 0;
 case WM_DESTROY:KillTimer(w,1);if(app.graphImage)DeleteObject(app.graphImage);app.graphImage=nullptr;if(app.rows)ImageList_Destroy(app.rows);ui::clearCards(w);PostQuitMessage(0);return 0;
 }
 return DefWindowProcW(w,m,a,b);}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){
 ui::awareness();INITCOMMONCONTROLSEX common{sizeof(common),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES|ICC_LINK_CLASS};InitCommonControlsEx(&common);
#ifdef WAYLATE_FORCE_PREVIEW
 app.preview=true;app.engine=std::make_unique<ReplayEngine>();
#else
 app.engine=std::make_unique<RealEngine>();
#endif
 WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=windowProc;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));cls.lpszClassName=L"Waymark.WayLate";RegisterClassW(&cls);
 HWND w=CreateWindowExW(WS_EX_CONTROLPARENT,cls.lpszClassName,app.preview?L"Waymark - WayLate (preview, replayed data)":L"Waymark - WayLate",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1100,760,nullptr,nullptr,instance,nullptr);
 if(!w)return 1;ui::initialSize(w,1100,760);ShowWindow(w,SW_SHOW);
#ifdef WAYLATE_FORCE_PREVIEW
 if(wcsstr(GetCommandLineW(),L"--fixture-pin")){
  start();Sleep(1250);
  app.feed.push({Kind::Dpc,now(),3200.0,1});stop();
  SendMessageW(w,WM_COMMAND,idMark,0);
 }
#endif
 MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){if(!IsDialogMessageW(w,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}}return 0;
}
