#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <memory>
#include <thread>
#include <future>
#include <atomic>
#include <algorithm>
#ifdef FACE_DIAGNOSTICS_UI_TEST
static int closeAnswer=IDCANCEL,closeQuestions=0; // the close question, answered by the fixture
static HRESULT WINAPI fixtureTaskDialog(const TASKDIALOGCONFIG*,int* pressed,int*,BOOL*){++closeQuestions;if(pressed)*pressed=closeAnswer;return S_OK;}
static int restartRequests=0;
static std::atomic<bool> fixtureGeneralHeat{false};
extern HANDLE fixtureInventoryGate;
static BOOL fixtureShellExecute(SHELLEXECUTEINFOW*){++restartRequests;return FALSE;}
#define ShellExecuteExW fixtureShellExecute
#endif
#include "native_ui.hpp"
#include "grouped_list.hpp"
#include "wdiag_estimate.hpp"
#include "wdiag_live_view.hpp"
#include "wdiag_burnin.hpp"
#include "wdiag_temps.hpp"
#include "tool_links.hpp"
#include "atomic_text_save.hpp"
#include "home_model.hpp"
#include "job_findings.hpp"
#include <set>
#ifdef FACE_DIAGNOSTICS_UI_TEST
#undef ShellExecuteExW
#endif
#include "wdiag_results.hpp"
#include "wdiag_verdict.hpp"
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"comdlg32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"advapi32.lib")
namespace {
using namespace face;
// Original FACE flow: choose a check (Quick, Full, Thermal, Stability or Custom), see its tests, run them as one automation.
constexpr int presetId=301,componentId=311,startId=202,stopId=203,copyId=204,saveId=205,restartId=206,newCheckId=207,findingDetailsId=208,temperaturesId=209,memoryCheckId=210,graphId=27,profilePillId=321;
constexpr int roomId=331,beforeId=332,afterId=333;
constexpr UINT progressMessage=WM_APP+40,batchMessage=WM_APP+41,doneMessage=WM_APP+42,cleanupMessage=WM_APP+43;
const wchar_t* const components[]={L"CPU",L"Memory",L"Storage",L"Battery",L"Burn-in"};
constexpr int componentCount=5,presetCount=5;
constexpr UINT_PTR inventoryTimer=2;
struct Preset {const wchar_t* name;const wchar_t* note;ProfileId ids[componentCount];bool use[componentCount];}; // Battery is opt-in: no preset selects it; choose Battery health in its batch on laptops
const Preset presets[]={
 {L"Quick check",L"CPU, memory and every disk, for intake. Disk tests need administrator rights.",{ProfileId::CpuQuick,ProfileId::RamQuick,ProfileId::HddQuick,ProfileId::BatteryCheck,ProfileId::BurnThermal},{true,true,true,false,false}},
 {L"Full check",L"CPU stress, half of free memory, drive self-tests and a read of every sector. Can take hours on large hard drives.",{ProfileId::CpuThorough,ProfileId::RamThorough,ProfileId::HddThorough,ProfileId::BatteryCheck,ProfileId::BurnThermal},{true,true,true,false,false}},
 {L"Thermal check",L"15 minutes of constant load, compared with this PC's earlier runs. Run it before and after thermal paste work.",{ProfileId::CpuQuick,ProfileId::RamQuick,ProfileId::HddQuick,ProfileId::BatteryCheck,ProfileId::BurnThermal},{false,false,false,false,true}},
 {L"Stability",L"For crashes under heat or load: processor and memory together for 1, 4 or 8 hours, every result checked.",{ProfileId::CpuQuick,ProfileId::RamQuick,ProfileId::HddQuick,ProfileId::BatteryCheck,ProfileId::BurnHour},{false,false,false,false,true}}};
constexpr int thermalTask=2,stabilityTask=3,custom=4;
struct Batch {Profile profile;RunOutput run;Findings findings;};
struct Job {std::vector<Profile> plan;HWND target;HANDLE cancel;bool installPawn=false,keepPawn=false;std::optional<double> roomC;};
struct App {
 HWND window=nullptr,heading=nullptr,intro=nullptr,step1=nullptr,presetNote=nullptr,step2=nullptr,planNote=nullptr,banner=nullptr,start=nullptr,stop=nullptr,stage=nullptr,card=nullptr,live=nullptr,crash=nullptr,step3=nullptr,list=nullptr,details=nullptr,copy=nullptr,save=nullptr,restart=nullptr;
 HWND coverageTitle=nullptr,runPill=nullptr,profileNote=nullptr,newCheck=nullptr,findingDetails=nullptr,profilePills[componentCount]{};
 HWND roomLabel=nullptr,roomEdit=nullptr,beforeLabel=nullptr,beforeRun=nullptr,afterLabel=nullptr,afterRun=nullptr,comparison=nullptr,graph=nullptr,memoryCheck=nullptr;
 std::vector<Point> timeline;std::wstring verdict; // the last Burn-in's samples; the one-line verdict of the finished run
 std::vector<burnin::Summary> thermalRuns;burnin::RunPair thermalPair;
 int selectedProfile=-1;
 bool findingOpen=false,updatingList=false;
 HWND presetButtons[presetCount]{},labels[componentCount]{},combos[componentCount]{};std::vector<int> options[componentCount];std::wstring lastBurn;
 std::vector<Profile> choices,plan;std::vector<Batch> results;std::wstring report,blocked,jobId;int preset=0;
 int scroll=0,content=800,view=0;home::Wheel wheel;
 pawnio::Gate pawnGate; // The window thread holds it from the temperature question until the worker is done.
 HANDLE thread=nullptr,cancel=nullptr;bool running=false,finished=false,closeAfterRun=false,ran=false,stopped=false,cleaning=false,closing=false;ULONGLONG started=0,ended=0;
 wdiag::Facts facts=wdiag::readFacts();
 std::future<std::vector<wdiag::DiskFacts>> inventory;
 bool haveDiskFacts=false;
 double expected=0; // seconds the whole plan should take
 int heatChoice=-1; // 0: the technician chose to go without PawnIO this session
 wdiag_view::View monitor;
 int testIndex=0,testCount=0,outcomeTone=0;std::wstring now,outcome; // the running test ("Memory test 4 of 11: ...") and the final summary
} app;
// Height in layout units that the control's current text needs at this width.
int measure(HWND c,int width){int n=GetWindowTextLengthW(c);std::wstring text(size_t(n)+1,L'\0');GetWindowTextW(c,text.data(),n+1);HDC dc=GetDC(c);auto old=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(c,WM_GETFONT,0,0)));RECT r{0,0,ui::d(width),0};DrawTextW(dc,text.c_str(),-1,&r,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);SelectObject(dc,old);ReleaseDC(c,dc);return MulDiv(r.bottom,96,int(ui::dpi))+2;}
std::wstring clockText(ULONGLONG ms){const ULONGLONG s=ms/1000;return s>=3600?std::to_wstring(s/3600)+L" h "+std::to_wstring(s/60%60)+L" min":s>=60?std::to_wstring(s/60)+L" min "+std::to_wstring(s%60)+L" s":std::to_wstring(s)+L" s";}
size_t queuedTests();
const wchar_t* runName(){return app.preset<custom?presets[app.preset].name:L"Custom check";}
std::wstring profileNote(const Profile& profile){
 if(profile.id==ProfileId::BurnThermal)return profile.description+L" Checks verified processor work, hardware error events, the Windows processor speed limit, and available processor, drive and graphics temperatures.";
 return profile.description+L" "+profile.coverage;
}
void showFindingDetails();
bool thermalSelected(){
 return std::any_of(app.plan.begin(),app.plan.end(),[](const Profile& p){return p.id==ProfileId::BurnThermal;});
}
void updateComparison(){
 if(!app.thermalPair.ready()){
  SetWindowTextW(app.comparison,app.thermalRuns.size()<2?L"Complete two Thermal checks to compare them.":L"Choose two different saved runs.");
  return;
 }
 const auto run=[](ULONGLONG when){return std::find_if(app.thermalRuns.begin(),app.thermalRuns.end(),[&](const burnin::Summary& saved){return saved.when==when;});};
 const auto before=run(app.thermalPair.before),after=run(app.thermalPair.after);
 if(before==app.thermalRuns.end()||after==app.thermalRuns.end())return;
 const auto result=burnin::compare(*before,*after,"Before",true);
 const int size=MultiByteToWideChar(CP_UTF8,0,result.c_str(),-1,nullptr,0);
 if(size<=0)return;
 std::wstring display(size_t(size),L'\0');
 if(MultiByteToWideChar(CP_UTF8,0,result.c_str(),-1,display.data(),size))SetWindowTextW(app.comparison,display.c_str());
}
void populateThermalRuns(){
 app.thermalPair.refresh(app.thermalRuns);
 const auto populate=[](HWND combo,ULONGLONG selected){
  SendMessageW(combo,CB_RESETCONTENT,0,0);
  SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Choose a run"));
  LRESULT row=0;
  for(const auto& run:app.thermalRuns){
   const auto date=burnin::runDate(run.when);
   const std::wstring stamp(date.begin(),date.end());
   const auto index=SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(stamp.c_str()));
   if(index>=0&&run.when==selected)row=index;
  }
  SendMessageW(combo,CB_SETCURSEL,WPARAM(row),0);
 };
 populate(app.beforeRun,app.thermalPair.before);
 populate(app.afterRun,app.thermalPair.after);
 updateComparison();
}
void reloadThermalRuns(){
#ifndef FACE_DIAGNOSTICS_UI_TEST
 app.thermalRuns=burnin::savedRuns(burnin::folder());
#endif
 populateThermalRuns();
}

// How far the running test is, when it runs for a set time; 0..999, or -1.
int testShare(){auto& s=wdiag_live::live;const ULONGLONG budget=s.budget.load(),began=s.began.load(),now=GetTickCount64();
 return s.kind.load()==wdiag_live::Kind::None||!budget||now<began?-1:int((std::min<ULONGLONG>)(999,(now-began)*1000/budget));}
struct OutcomeCounts {size_t tests=0;int failed=0,warned=0,timedOut=0,incomplete=0,stopped=0;};
bool incompleteBatch(const Batch& batch){return batch.run.state!=RunState::Completed||!batch.findings.complete;}
OutcomeCounts countOutcomes(){
 OutcomeCounts count;
 for(const auto& batch:app.results){
  if(batch.run.state==RunState::TimedOut)++count.timedOut;
  else if(batch.run.state==RunState::Canceled)++count.stopped;
  else if(incompleteBatch(batch))++count.incomplete;
  for(const auto& test:batch.findings.tests){
   count.tests+=!wdiag::optionalTemperature(batch.profile,test);
   count.failed+=test.state==TestState::Failed;count.warned+=test.state==TestState::Warning;
  }
 }
 if(app.stopped&&!count.stopped)++count.stopped;
 return count;
}
// The run on the shared progress card: the running test, elapsed time, tests done, problems so far and one pill per batch.
progress_card::Card faceCard(){using namespace progress_card;Card c;const size_t total=app.plan.size(),done=std::min(app.results.size(),total);
 auto count=countOutcomes();
 if(!app.running&&!count.stopped)count.incomplete+=int(total-done);
 const size_t current=app.running&&app.testCount?size_t(std::max(0,app.testIndex-1)):0;
 if(app.running){const int share=testShare();c.itemPermille=(std::max)(share,0);c.permille=total?int((done*1000+(app.testCount?(current*1000+size_t((std::max)(share,0)))/size_t(app.testCount):size_t((std::max)(share,0))))/total):0;const auto split=app.now.find(L": ");
  c.title=app.now.empty()?L"Starting batch "+std::to_wstring(std::min(done+1,total)):app.now.substr(0,split);
  c.detail=(split==std::wstring::npos?L"":app.now.substr(split+2)+L" \u00b7 ")+L"batch "+std::to_wstring(std::min(done+1,total))+L" of "+std::to_wstring(total);}
 else{c.permille=total?int(done*1000/total):0;c.title=app.outcome;c.detail=L"Review each result in the list below.";c.tone=app.outcomeTone;}
 std::vector<std::wstring> problems;
 const auto addProblem=[&](int n,const wchar_t* label){if(n)problems.push_back(std::to_wstring(n)+L" "+label);};
 addProblem(count.failed,L"failed");addProblem(count.warned,count.warned==1?L"warning":L"warnings");
 addProblem(count.timedOut,L"timed out");addProblem(count.incomplete,L"incomplete");addProblem(count.stopped,L"stopped");
 if(problems.size()>1){
  std::wstring summary=problems.front();
  for(size_t i=1;i<problems.size();++i)summary+=L", "+problems[i];
  c.detail=app.running?summary+L" \u00b7 "+c.detail:summary;
 }
 if(!app.running&&!app.verdict.empty())c.detail=app.verdict;
 c.figures={{L"Elapsed",clockText((app.running?GetTickCount64():app.ended)-app.started)},{L"Tests done",std::to_wstring(count.tests+current)+L" of "+std::to_wstring(queuedTests())},
  {app.running?L"Problems so far":L"Problems",problems.empty()?L"None":problems.front(),count.failed?Bad:problems.empty()?Good:Warn}};
 if(app.running&&app.expected>0){const double left=app.expected-double(GetTickCount64()-app.started)/1000;c.figures.push_back({L"Time left",left>=60?L"About "+std::to_wstring(int(left/60+.5))+L" min":left>=1?L"Under a minute":L"Finishing"});}
 for(size_t b=0;b<total;++b){Step step{app.plan[b].expectedComponent,L"queued",Queued};
  if(b<done){const auto& r=app.results[b];int f=0,w=0;for(auto& t:r.findings.tests){f+=t.state==TestState::Failed;w+=t.state==TestState::Warning;}
   if(r.run.state==RunState::Canceled){step.state=Warned;step.note=L"stopped";}
   else if(f){step.state=Failed;step.note=std::to_wstring(f)+L" failed";}
   else if(r.run.state==RunState::TimedOut){step.state=Warned;step.note=L"timed out";}
   else if(incompleteBatch(r)){step.state=Warned;step.note=L"incomplete";}
   else if(w){step.state=Warned;step.note=std::to_wstring(w)+(w==1?L" warning":L" warnings");}
   else{step.state=Done;step.note=L"passed";}}
  else if(app.running&&b==done){step.state=Running;step.note=app.testCount?std::to_wstring(app.testIndex)+L" of "+std::to_wstring(app.testCount):L"running";}
  else if(!app.running){step.state=Skipped;step.note=L"not run";}
  c.steps.push_back(step);}
 return c;}
void showCard(){const auto c=faceCard();SetWindowTextW(app.card,progress_card::summary(c).c_str());InvalidateRect(app.card,nullptr,FALSE);if(app.running)progress_card::taskbarProgress(app.window,ULONGLONG(std::max(0,c.permille)),1000,TBPF_NORMAL);}
bool ranMemory(){for(auto& b:app.results)for(auto& t:b.findings.tests)if(t.name==L"Windows Memory Diagnostic")return true;return false;}
// The Burn-in over time: processor temperature, clock and package power, each on its own scale; slowed moments shaded.
void strokeLine(HDC dc,const std::vector<POINT>& points,COLORREF colour,DWORD style){
 if(points.size()<2)return;
 const LOGBRUSH brush{BS_SOLID,colour,0};
 const DWORD dash[]={DWORD(ui::d(7)),DWORD(ui::d(4))},dot[]={DWORD(ui::d(2)),DWORD(ui::d(4))};
 const DWORD* pattern=style==PS_DASH?dash:style==PS_DOT?dot:nullptr;
 HPEN pen=ExtCreatePen(PS_GEOMETRIC|PS_ENDCAP_FLAT|PS_JOIN_ROUND|(pattern?PS_USERSTYLE:PS_SOLID),
  DWORD(std::max(1,ui::d(1))),&brush,pattern?2:0,pattern);
 if(!pen)return;
 auto old=SelectObject(dc,pen);Polyline(dc,points.data(),int(points.size()));SelectObject(dc,old);DeleteObject(pen);
}
void drawTimeline(DRAWITEMSTRUCT* d){
 HDC dc=d->hDC;RECT r=d->rcItem;HBRUSH paper=CreateSolidBrush(ui::white);FillRect(dc,&r,paper);DeleteObject(paper);
 const auto& t=app.timeline;if(t.size()<2)return;
 RECT plot{r.left+ui::d(2),r.top+ui::d(26),r.right-ui::d(2),r.bottom-ui::d(2)};if(plot.right-plot.left<ui::d(40)||plot.bottom-plot.top<ui::d(40))return;
 const float first=t.front().second,span=(std::max)(1.f,t.back().second-first);
 const auto xAt=[&](float s){return plot.left+LONG(double(plot.right-plot.left)*double(s-first)/double(span));};
 HBRUSH shade=CreateSolidBrush(ui::highContrast?GetSysColor(COLOR_BTNFACE):RGB(252,231,226));
 for(size_t i=0;i+1<t.size();){if(!(t[i].held&&t[i].loaded)){++i;continue;}size_t end=i+1;while(end+1<t.size()&&t[end].held&&t[end].loaded)++end; // one band per slowed stretch
  RECT band{xAt(t[i].second),plot.top,(std::max)(xAt(t[end].second),xAt(t[i].second)+1),plot.bottom};FillRect(dc,&band,shade);i=end;}
 DeleteObject(shade);
 HPEN axis=CreatePen(PS_SOLID,1,RGB(222,228,234));auto oldPen=SelectObject(dc,axis);MoveToEx(dc,plot.left,plot.bottom-1,nullptr);LineTo(dc,plot.right,plot.bottom-1);SelectObject(dc,oldPen);DeleteObject(axis);
 struct Line {const wchar_t* name;COLORREF colour;float Point::* field;float scale;DWORD style;const wchar_t* format;};
 const Line lines[]={{L"Processor",RGB(178,74,32),&Point::cpu,1.f,PS_SOLID,L"%s %.0f–%.0f °C"},{L"Clock",RGB(37,92,170),&Point::mhz,1000.f,PS_DASH,L"%s %.2f–%.2f GHz"},{L"Package",RGB(22,122,110),&Point::watts,1.f,PS_DOT,L"%s %.0f–%.0f W"}};
 auto oldFont=SelectObject(dc,ui::captionFont?ui::captionFont:ui::body);SetBkMode(dc,TRANSPARENT);int left=r.left+ui::d(2);
 const size_t step=(std::max<size_t>)(1,t.size()/size_t((std::max)(LONG(1),plot.right-plot.left)));
 for(const auto& line:lines){
  float lo=1e9f,hi=-1e9f;for(const auto& p:t)if(p.*line.field>0){lo=(std::min)(lo,p.*line.field);hi=(std::max)(hi,p.*line.field);}
  if(hi<lo)continue;
  const float low=hi-lo<1?lo-1:lo,high=hi-lo<1?hi+1:hi;
  std::vector<POINT> points;
  for(size_t i=0;i<t.size();i+=step)if(t[i].*line.field>0)points.push_back({xAt(t[i].second),plot.bottom-1-LONG(double(plot.bottom-plot.top-2)*double(t[i].*line.field-low)/double(high-low))});
  const COLORREF colour=ui::highContrast?GetSysColor(COLOR_WINDOWTEXT):line.colour;strokeLine(dc,points,colour,line.style);
  wchar_t text[96];swprintf_s(text,line.format,line.name,double(lo/line.scale),double(hi/line.scale));
  const LONG mid=r.top+ui::d(9);
  strokeLine(dc,{{left,mid},{left+ui::d(24),mid}},colour,line.style);left+=ui::d(28);
  SetTextColor(dc,ui::ink);RECT label{left,r.top,r.right,r.top+ui::d(20)};DrawTextW(dc,text,-1,&label,DT_SINGLELINE|DT_VCENTER|DT_CALCRECT);label.bottom=r.top+ui::d(20);DrawTextW(dc,text,-1,&label,DT_SINGLELINE|DT_VCENTER);left=label.right+ui::d(18);}
 SetTextColor(dc,ui::muted);RECT note{left,r.top,r.right,r.top+ui::d(20)};DrawTextW(dc,L"Shaded: slowed by heat or Windows' speed limit",-1,&note,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
 SelectObject(dc,oldFont);}
// Two white cards on the light ground: the plan (presets, batches) and the results (list, details).
void layout(){RECT rect{};GetClientRect(app.window,&rect);const int w=MulDiv(rect.right,96,int(ui::dpi)),viewport=MulDiv(rect.bottom,96,int(ui::dpi)),inner=w-48,x=44,in=inner-40;ui::clearCards(app.window);
 auto place=[](HWND c,int x,int y,int w,int h){ui::place(c,x,y-app.scroll,w,h);};
 auto card=[](HWND c,int x,int y,int w,int h){ui::card(c,x,y-app.scroll,w,h);};
 place(ui::brandControl,24,16,40,40);place(app.heading,80,12,w-308,34);place(app.intro,80,48,w-104,measure(app.intro,w-104));
 const bool results=app.finished&&!app.running;
 const bool configuring=!app.running&&!results;
 const bool thermal=thermalSelected();
 for(HWND c:{app.roomLabel,app.roomEdit})ShowWindow(c,thermal&&configuring?SW_SHOWNA:SW_HIDE);
 for(HWND c:{app.beforeLabel,app.beforeRun,app.afterLabel,app.afterRun,app.comparison})ShowWindow(c,thermal&&!app.running?SW_SHOWNA:SW_HIDE);
 if(HWND temperatures=GetDlgItem(app.window,temperaturesId)){
  ShowWindow(temperatures,configuring?SW_SHOWNA:SW_HIDE);
  if(configuring)place(temperatures,w-24-220,12,220,34);
 }
 const bool warn=configuring&&(GetWindowLongPtrW(app.restart,GWL_STYLE)&WS_VISIBLE)!=0; /* the administrator warning is the banner under the header, with its restart button */
 if(!configuring)ShowWindow(app.restart,SW_HIDE);
 const bool graph=results&&app.timeline.size()>1;ShowWindow(app.graph,graph?SW_SHOWNA:SW_HIDE);ShowWindow(app.memoryCheck,results&&ranMemory()?SW_SHOWNA:SW_HIDE);
 ShowWindow(app.banner,warn?SW_SHOWNA:SW_HIDE);if(warn){place(app.banner,24,84,w-48-220,44);place(app.restart,w-24-212,88,212,36);}
 int y=warn?140:84;
 const bool crashed=!app.lastBurn.empty()&&configuring;ShowWindow(app.crash,crashed?SW_SHOWNA:SW_HIDE);if(crashed){place(app.crash,24,y,inner,44);y+=56;}
 int top=y;
 for(HWND c:{app.presetNote,app.step2,app.planNote,app.start})ShowWindow(c,configuring?SW_SHOWNA:SW_HIDE);
 for(HWND c:app.presetButtons)ShowWindow(c,configuring?SW_SHOWNA:SW_HIDE);
 for(int i=0;i<componentCount;++i)for(HWND c:{app.labels[i],app.combos[i]})ShowWindow(c,configuring?SW_SHOWNA:SW_HIDE);
 ShowWindow(app.step1,results?SW_HIDE:SW_SHOWNA);
 ShowWindow(app.stop,results?SW_HIDE:SW_SHOWNA);
 ShowWindow(app.newCheck,results?SW_SHOWNA:SW_HIDE);
 ShowWindow(app.findingDetails,results?SW_SHOWNA:SW_HIDE);
 ShowWindow(app.details,(!results||app.findingOpen)?SW_SHOWNA:SW_HIDE);
 const int displayed=results?int((std::min)(app.results.size(),size_t(componentCount))):0;
 for(HWND c:{app.coverageTitle,app.runPill})ShowWindow(c,displayed?SW_SHOWNA:SW_HIDE);
 ShowWindow(app.profileNote,displayed&&app.selectedProfile>=0?SW_SHOWNA:SW_HIDE);
 for(int i=0;i<componentCount;++i)ShowWindow(app.profilePills[i],i<displayed?SW_SHOWNA:SW_HIDE);
 ShowWindow(app.live,app.running?SW_SHOWNA:SW_HIDE);
 const bool pickAll=app.preset==custom,pickLength=app.preset==stabilityTask;
 if(!pickAll){ShowWindow(app.step2,configuring&&pickLength?SW_SHOWNA:SW_HIDE);
  for(int i=0;i<componentCount;++i){const bool on=configuring&&pickLength&&i==4;ShowWindow(app.combos[i],on?SW_SHOWNA:SW_HIDE);ShowWindow(app.labels[i],SW_HIDE);}}
 const auto placeComparison=[&](){
  const int half=(in-16)/2;
  place(app.beforeLabel,x,y,half,20);place(app.afterLabel,x+half+16,y,half,20);y+=22;
  place(app.beforeRun,x,y,half,220);place(app.afterRun,x+half+16,y,half,220);y+=34;
  const int height=measure(app.comparison,in);place(app.comparison,x,y,in,height);y+=height+12;
 };
 if(app.running){ // one line of setup, then the test itself
  const int bw=std::max(96,ui::fitButton(app.stop));place(app.step1,x,y+18,in-bw-12,24);place(app.stop,x+in-bw,y+12,bw,36);place(app.stage,x,y+50,in,22);card(app.window,24,y,inner,80);y+=94;
  const int h=progress_card::height(faceCard(),in);card(app.window,24,y,inner,h+wdiag_view::Height+50);place(app.card,x,y+16,in,h);place(app.live,x,y+h+34,in,wdiag_view::Height);y+=h+wdiag_view::Height+64;
 }else if(results){
  const int ph=progress_card::height(faceCard(),in);
  card(app.window,24,y,inner,ph+32);place(app.card,x,y+16,in,ph);y+=ph+46;
  if(displayed){
   const int coverageTop=y;
   place(app.coverageTitle,x,y+12,in,23);y+=42;
   int left=x;
   for(int i=-1;i<displayed;++i){
    HWND pill=i<0?app.runPill:app.profilePills[i];
    const int pw=(std::min)(in,ui::fitButton(pill));
    if(left!=x&&left+pw>x+in){left=x;y+=36;}
    place(pill,left,y+(i<0?0:2),pw,i<0?32:28);left+=pw+8;
   }
   y+=41;
   if(app.selectedProfile>=0){const int note=measure(app.profileNote,in);place(app.profileNote,x,y,in,note);y+=note+10;}
   card(app.window,24,coverageTop,inner,y-coverageTop+4);y+=18;
  }
  if(thermal){const int comparisonTop=y;y+=12;placeComparison();card(app.window,24,comparisonTop,inner,y-comparisonTop);y+=14;}
  if(graph){const int graphTop=y;y+=12;place(app.graph,x,y,in,196);y+=208;card(app.window,24,graphTop,inner,y-graphTop);y+=14;}
 }else{
 y+=16;place(app.step1,x,y,in,24);y+=30;
 const int presetWidth=(in-(presetCount-1)*12)/presetCount;for(int i=0;i<presetCount;++i)place(app.presetButtons[i],x+i*(presetWidth+12),y,presetWidth,112);y+=124;
 int note=measure(app.presetNote,in);place(app.presetNote,x,y,in,note);y+=note+18;
 place(app.step2,x,y,in,24);if(pickAll||pickLength)y+=30;
 const int column=(in-(componentCount-1)*12)/componentCount;for(int i=0;i<componentCount;++i){place(app.labels[i],x+i*(column+12),y,column,20);place(app.combos[i],x+i*(column+12),y+22,column,220);}if(pickLength){place(app.combos[4],x,y,(std::max)(column,220),220);y+=44;}else if(pickAll)y+=60;
 if(thermal){
  place(app.roomLabel,x,y+5,236,23);place(app.roomEdit,x+240,y,90,28);y+=38;
  placeComparison();
 }
 note=measure(app.planNote,in);place(app.planNote,x,y,in,note);y+=note+14;card(app.window,24,top,inner,y-top);y+=14;
 int bx=24;for(HWND b:{app.start,app.stop}){const int bw=std::max(96,ui::fitButton(b));place(b,bx,y,bw,36);bx+=bw+12;} // workflow order: restart as administrator, Start, Stop
 place(app.stage,bx+4,y+7,std::max(40,w-24-bx-4),22);y+=48;
 if(app.ran){const int h=progress_card::height(faceCard(),inner-40);card(app.window,24,y,inner,h+32);place(app.card,44,y+16,inner-40,h);y+=h+46;}
 }
 top=y;y+=14;
 place(app.step3,x,y+3,in-300,24);
 if(results){
  const int detailWidth=ui::fitButton(app.findingDetails);
  place(app.findingDetails,x+in-detailWidth,y,detailWidth,30);
 }else{place(app.copy,x+in-288,y,132,30);place(app.save,x+in-144,y,144,30);}
 y+=40;
 const int detailMin=results?(app.findingOpen?142:0):64;
 app.content=y+182+detailMin+(results?92:26);
 const int h=std::max(viewport,app.content);
 const int bottom=h-(results?77:34);
 const int detailHeight=results?detailMin:std::clamp(std::min((bottom-y)/4,bottom-y-160),48,140);
 const int detailTop=bottom-detailHeight;
 place(app.list,x-8,y,in+16,std::max(60,detailTop-y-10));
 if(detailHeight)place(app.details,x,detailTop,in,detailHeight);
 card(app.window,24,top,inner,bottom-top+6);
 if(results){
  const int saveWidth=ui::fitButton(app.save),copyWidth=ui::fitButton(app.copy),newWidth=ui::fitButton(app.newCheck);
  place(app.save,x,bottom+16,saveWidth,32);place(app.copy,x+saveWidth+8,bottom+16,copyWidth,32);
  place(app.memoryCheck,x+saveWidth+copyWidth+16,bottom+16,ui::fitButton(app.memoryCheck),32);
  place(app.newCheck,x+in-newWidth,bottom+16,newWidth,32);
  place(app.stage,x,bottom+52,in,20);
 }
 RECT listBox{};GetClientRect(app.list,&listBox);const int total=std::max(ui::d(480),int(listBox.right)-ui::scrollbarWidth(app.list)),result=ui::fitColumn(app.list,L"Result",{L"Not applicable",L"In progress",L"Unavailable"}),time=ui::fitColumn(app.list,L"Time",{L"123456 ms"}),rest=std::max(ui::d(160),total-result-time);
 ListView_SetColumnWidth(app.list,0,rest*58/100);ListView_SetColumnWidth(app.list,1,result);ListView_SetColumnWidth(app.list,2,time);ListView_SetColumnWidth(app.list,3,rest-rest*58/100);
 app.view=viewport;const int previous=app.scroll;app.scroll=std::clamp(app.scroll,0,std::max(0,app.content-viewport));SCROLLINFO si{sizeof(si),SIF_RANGE|SIF_PAGE|SIF_POS,0,app.content-1,UINT(std::max(1,viewport)),app.scroll,0};SetScrollInfo(app.window,SB_VERT,&si,TRUE);if(previous!=app.scroll){layout();return;}
 ui::laidOut(app.window);
}
// Wheel, scrollbar and focus move the page with ui::scrollBy (no relayout per step); layout() still places everything at y-scroll on size, DPI and content changes.
void scrollTo(int next){next=std::clamp(next,0,std::max(0,app.content-app.view));if(next==app.scroll)return;const int from=app.scroll;app.scroll=next;ui::scrollPage(app.window,from,next);SCROLLINFO si{sizeof(si),SIF_POS};si.nPos=app.scroll;SetScrollInfo(app.window,SB_VERT,&si,TRUE);}
void showFocus(){HWND focus=GetFocus();if(!focus||!IsChild(app.window,focus))return;RECT r{},view{};GetWindowRect(focus,&r);MapWindowPoints(nullptr,app.window,reinterpret_cast<POINT*>(&r),2);GetClientRect(app.window,&view);int next=app.scroll;if(r.top<0)next+=MulDiv(r.top-8,96,int(ui::dpi));else if(r.bottom>view.bottom)next+=MulDiv(r.bottom-view.bottom+8,96,int(ui::dpi));scrollTo(next);}
void addRow(int row,int group,const std::wstring& test,const std::wstring& result,const std::wstring& time,const std::wstring& error){
 LVITEMW item{};item.mask=LVIF_TEXT|LVIF_GROUPID;item.iItem=row;item.iGroupId=group;item.pszText=const_cast<wchar_t*>(test.c_str());ListView_InsertItem(app.list,&item);
 const std::wstring* values[]={&result,&time,&error};for(int column=1;column<4;++column)ListView_SetItemText(app.list,row,column,const_cast<wchar_t*>(values[column-1]->c_str()));}
// Finished batches show their findings; the rest show the tests they will run.
bool estimateElevated(){
#ifdef FACE_DIAGNOSTICS_UI_TEST
 if(fixtureInventoryGate)return true;
#endif
 return ui::elevated();
}
double estimateSeconds(ProfileId id){
 const bool elevated=estimateElevated();
 if(elevated&&(id==ProfileId::HddQuick||id==ProfileId::HddThorough)&&!app.haveDiskFacts)return -1;
 return wdiag::planSeconds(id,app.facts,elevated);
}
std::wstring estimateText(double seconds){
 return seconds>=0?wdiag::text(seconds):app.inventory.valid()?L"estimating...":L"estimate unavailable";
}
double planEstimate(){
 double total=0;
 for(const auto& p:app.plan){const double seconds=estimateSeconds(p.id);if(seconds<0)return -1;total+=seconds;}
 return total;
}
void updateStartEstimate(){
 SetWindowTextW(app.start,app.plan.empty()?L"Start diagnostics":(L"Start diagnostics  \x00B7  "+estimateText(planEstimate())).c_str());
}
void startInventory(HWND window){
 if(!estimateElevated()||!SetTimer(window,inventoryTimer,200,nullptr))return;
 try{
  // A packaged task's future can be dropped when the window closes, even if a disk request stalls.
  std::packaged_task<std::vector<wdiag::DiskFacts>()> task(wdiag::readDisks);
  auto inventory=task.get_future();
  std::thread(std::move(task)).detach();
  app.inventory=std::move(inventory);
 }catch(const std::exception&){KillTimer(window,inventoryTimer);}
}
struct FindingKey {int group=-1;std::wstring name;};
FindingKey findingKey(int row){FindingKey key;if(row<0)return key;wchar_t name[1024]{};LVITEMW item{};item.mask=LVIF_GROUPID|LVIF_TEXT;item.iItem=row;item.pszText=name;item.cchTextMax=1024;if(ListView_GetItem(app.list,&item)){key.group=item.iGroupId;key.name=name;}return key;}
const TestFinding* selectedFinding(){
 const auto key=findingKey(ListView_GetNextItem(app.list,-1,LVNI_SELECTED));
 if(key.group<0||size_t(key.group)>=app.results.size())return nullptr;
 for(const auto& finding:app.results[size_t(key.group)].findings.tests)if(finding.name==key.name)return &finding;
 return nullptr;
}
void showFindingDetails(){
 const auto finding=selectedFinding();
 EnableWindow(app.findingDetails,finding!=nullptr);
 SetWindowTextW(app.findingDetails,app.findingOpen?L"Hide details":L"Show details");
 if(!app.findingOpen)return;
 std::wstring rendered;
 if(finding){
  rendered=finding->name+L" · "+StateLabel(finding->state)+L"\r\n";
  if(!finding->errorCode.empty())rendered+=L"Error: "+finding->errorCode+L"\r\n";
  for(size_t i=0;i<finding->detail.size();++i){
   if(finding->detail[i]==L'\n'&&(i==0||finding->detail[i-1]!=L'\r'))rendered+=L'\r';
   rendered+=finding->detail[i];
  }
 }
 SetWindowTextW(app.details,rendered.c_str());
}
int findingOrder(const TestFinding& finding){
 return finding.state==TestState::Failed||finding.state==TestState::TimedOut?0:finding.state==TestState::Warning?1:2;
}
void fillList(bool preserve=true){
 const auto selected=findingKey(preserve?ListView_GetNextItem(app.list,-1,LVNI_SELECTED):-1),focused=findingKey(preserve?ListView_GetNextItem(app.list,-1,LVNI_FOCUSED):-1),top=findingKey(preserve?ListView_GetTopIndex(app.list):-1);
 std::vector<bool> collapsed(app.plan.size(),false);if(preserve)for(size_t b=0;b<collapsed.size();++b)collapsed[b]=ListView_GetGroupState(app.list,int(b),LVGS_COLLAPSED)==LVGS_COLLAPSED;
 app.updatingList=true;SendMessageW(app.list,WM_SETREDRAW,FALSE,0);ListView_DeleteAllItems(app.list);ListView_RemoveAllGroups(app.list);int row=0;
 std::vector<size_t> batches;
 for(size_t b=0;b<app.plan.size();++b)batches.push_back(b);
 if(app.finished){
  const auto urgency=[](size_t b){
   if(b>=app.results.size())return 3;
   int order=2;
   for(const auto& finding:app.results[b].findings.tests)order=(std::min)(order,findingOrder(finding));
   return order;
  };
  std::stable_sort(batches.begin(),batches.end(),[&](size_t a,size_t b){return urgency(a)<urgency(b);});
 }
 for(const auto b:batches){const int batch=int(b);
  std::wstring header=L"Batch "+std::to_wstring(b+1)+L" - "+app.plan[b].title+L" ("+std::to_wstring(app.plan[b].expectedNativeNames.size())+L" tests)  \x00B7  "+(wdiag::skipped(app.plan[b].id,estimateElevated())?std::wstring(L"skipped without administrator"):estimateText(estimateSeconds(app.plan[b].id)));
  LVGROUP group{};group.cbSize=sizeof(group);group.mask=LVGF_HEADER|LVGF_GROUPID|LVGF_STATE;group.pszHeader=header.data();group.iGroupId=batch;group.stateMask=LVGS_COLLAPSIBLE|LVGS_COLLAPSED;group.state=LVGS_COLLAPSIBLE|(collapsed[b]?LVGS_COLLAPSED:0);ListView_InsertGroup(app.list,-1,&group);
  if(b<app.results.size()){auto& r=app.results[b];
   if(r.findings.tests.empty())addRow(row++,batch,L"No test findings returned",StateLabel(r.run.state==RunState::Canceled?TestState::Canceled:r.run.state==RunState::TimedOut?TestState::TimedOut:TestState::Unavailable),L"",r.findings.error);
   std::vector<const TestFinding*> ordered;
   for(const auto& finding:r.findings.tests)ordered.push_back(&finding);
   if(app.finished)std::stable_sort(ordered.begin(),ordered.end(),[](const TestFinding* a,const TestFinding* b){return findingOrder(*a)<findingOrder(*b);});
   for(const auto t:ordered){const auto end=t->detail.find_first_of(L"\r\n");addRow(row++,batch,t->name,StateLabel(t->state),t->elapsedRaw,t->errorCode.empty()?t->detail.substr(0,end):t->errorCode);}}
  else{const bool current=app.running&&b==app.results.size();const size_t at=app.testCount?size_t(std::max(0,app.testIndex-1)):0;size_t k=0;
    for(auto& name:app.plan[b].expectedNativeNames){addRow(row++,batch,name,current?(k<at?L"Done":k==at?L"Running":L"Queued"):app.running?L"Queued":app.finished?L"Not run":L"Queued",L"",L"");++k;}}}
 int anchor=-1;for(int i=0;i<row;++i){const auto key=findingKey(i);if(key.group==selected.group&&key.name==selected.name)ListView_SetItemState(app.list,i,LVIS_SELECTED,LVIS_SELECTED);if(key.group==focused.group&&key.name==focused.name)ListView_SetItemState(app.list,i,LVIS_FOCUSED,LVIS_FOCUSED);if(key.group==top.group&&key.name==top.name)anchor=i;}
 if(anchor>=0&&!collapsed[size_t(top.group)])ListView_EnsureVisible(app.list,anchor,FALSE);
 SendMessageW(app.list,WM_SETREDRAW,TRUE,0);InvalidateRect(app.list,nullptr,FALSE);
 app.updatingList=false;if(app.finished)showFindingDetails();
}
size_t queuedTests(){size_t n=0;for(auto& p:app.plan)n+=p.expectedNativeNames.size();return n;}
void rebuildPlan(){if(app.running)return;SetWindowTextW(app.intro,L"Choose a check and start. Nothing on this PC is repaired or changed.");app.plan.clear();app.blocked.clear();app.results.clear();app.report.clear();EnableWindow(app.copy,FALSE);EnableWindow(app.save,FALSE);app.finished=false;app.ran=false;app.stopped=false;if(!app.cleaning)SetWindowTextW(app.stage,L"Ready.");app.findingOpen=false;app.selectedProfile=-1;app.outcome.clear();app.scroll=0;if(app.card)ShowWindow(app.card,SW_HIDE);bool disks=false;
 for(int c=0;c<componentCount;++c){int index=int(SendMessageW(app.combos[c],CB_GETCURSEL,0,0));if(index<=0||size_t(index)>=app.options[c].size()+1)continue;auto& p=app.choices[size_t(app.options[c][size_t(index-1)])];
  if(!p.available){app.blocked+=p.title+L" is unavailable: "+p.unavailableReason+L" ";continue;}app.plan.push_back(p);disks|=c==2;}
 std::wstring note=app.plan.empty()?std::wstring(L"Nothing is selected. Choose a check, or at least one test under Custom."):std::to_wstring(queuedTests())+L" tests, run in order. The list below shows each one before you start.";
 updateStartEstimate();
 if(!app.blocked.empty())note+=L" "+app.blocked;
  if(app.restart)ShowWindow(app.restart,disks&&!ui::elevated()&&!app.running?SW_SHOWNA:SW_HIDE);SetWindowTextW(app.planNote,note.c_str());EnableWindow(app.start,!app.cleaning&&!app.plan.empty()&&app.blocked.empty());
 std::wstring review;for(size_t b=0;b<app.plan.size();++b)review+=L"Batch "+std::to_wstring(b+1)+L" - "+app.plan[b].title+L"\r\n"+app.plan[b].description+L"\r\nCoverage: "+app.plan[b].coverage+L"\r\n\r\n";
 SetWindowTextW(app.details,review.empty()?L"Choose a check to see what it tests.":(review+L"No repairs or malware scans are part of these tests.").c_str());
 SetWindowTextW(app.step3,L"Tests to run");fillList(false);if(app.list)layout();}
// The five checks as cards: an icon, the name, what it is for and how long it takes on this PC.
struct CardFace {wchar_t glyph;const wchar_t* purpose;};
const CardFace cardFaces[presetCount]={{0xE945,L"CPU, memory and disks"},{0xE9D9,L"Every test, more thorough"},{0xE9CA,L"Cooling and paste"},{0xE9D2,L"Crashes under load"},{0xE713,L"Pick each test yourself"}};
std::wstring cardTime(int index){
 if(index==stabilityTask)return L"1, 4 or 8 h";if(index==custom)return L"You choose";
 double total=0;size_t tests=0;for(int c=0;c<componentCount;++c)if(presets[index].use[c])for(auto& p:app.choices)if(p.id==presets[index].ids[c]&&p.available){const double seconds=estimateSeconds(p.id);total=seconds<0||total<0?-1:total+seconds;tests+=p.expectedNativeNames.size();}
 return estimateText(total)+(tests&&index!=thermalTask?L"  \u00b7  "+std::to_wstring(tests)+L" tests":std::wstring());}
void drawCard(DRAWITEMSTRUCT* d,int index){HDC dc=d->hDC;RECT r=d->rcItem;const bool chosen=GetPropW(d->hwndItem,L"WaymarkSelected")!=nullptr,focus=(d->itemState&ODS_FOCUS)!=0,off=(d->itemState&ODS_DISABLED)!=0;
 HBRUSH ground=CreateSolidBrush(ui::tokenColor(ui::white,COLOR_WINDOW));FillRect(dc,&r,ground);DeleteObject(ground);
 RECT box=r;InflateRect(&box,-1,-1);ui::roundRect(dc,box,ui::d(8),chosen?ui::tintAccent():ui::tokenColor(ui::white,COLOR_WINDOW),chosen||focus?ui::accent:ui::hairline(),chosen?2.f:1.f);
 const COLORREF ink=off?ui::muted:ui::ink;SetBkMode(dc,TRANSPARENT);
 RECT icon{r.left+ui::d(12),r.top+ui::d(10),r.left+ui::d(40),r.top+ui::d(38)};ui::glyph(dc,icon,cardFaces[index].glyph,off?ui::muted:ui::accent,20);
 auto write=[&](const std::wstring& s,RECT at,HFONT f,COLORREF c){auto old=SelectObject(dc,f);SetTextColor(dc,c);DrawTextW(dc,s.c_str(),-1,&at,DT_LEFT|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(dc,old);};
 write(index<custom?presets[index].name:L"Custom",RECT{r.left+ui::d(12),r.top+ui::d(44),r.right-ui::d(8),r.top+ui::d(66)},ui::strong,ink);
 write(cardFaces[index].purpose,RECT{r.left+ui::d(12),r.top+ui::d(66),r.right-ui::d(8),r.top+ui::d(86)},ui::captionFont,ui::muted);
 write(cardTime(index),RECT{r.left+ui::d(12),r.top+ui::d(86),r.right-ui::d(8),r.top+ui::d(106)},ui::captionFont,chosen?ui::accent:ink);}
void choosePreset(int index){app.preset=index;for(int i=0;i<presetCount;++i){if(i==index)SetPropW(app.presetButtons[i],L"WaymarkSelected",(HANDLE)1);else RemovePropW(app.presetButtons[i],L"WaymarkSelected");InvalidateRect(app.presetButtons[i],nullptr,FALSE);}
 if(index<custom){SetWindowTextW(app.presetNote,presets[index].note);
  for(int c=0;c<componentCount;++c){int select=0;if(presets[index].use[c])for(size_t o=0;o<app.options[c].size();++o){auto& p=app.choices[size_t(app.options[c][o])];if(p.id==presets[index].ids[c]&&p.available)select=int(o)+1;}SendMessageW(app.combos[c],CB_SETCURSEL,select,0);}}
 else SetWindowTextW(app.presetNote,L"Pick each test yourself. Skip leaves it out.");
 SetWindowTextW(app.step2,index==stabilityTask?L"How long?":L"Choose the tests");rebuildPlan();}
void loadProfiles(){app.choices=GetProfiles();
 for(int c=0;c<componentCount;++c){app.options[c].clear();SendMessageW(app.combos[c],CB_RESETCONTENT,0,0);SendMessageW(app.combos[c],CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Skip"));
  for(size_t i=0;i<app.choices.size();++i)if(app.choices[i].expectedComponent==components[c]){app.options[c].push_back(int(i));auto title=app.choices[i].title+(app.choices[i].available?L"":L" (unavailable)");SendMessageW(app.combos[c],CB_ADDSTRING,0,reinterpret_cast<LPARAM>(title.c_str()));}
  EnableWindow(app.combos[c],!app.options[c].empty());}
 choosePreset(app.preset);}
void setRunning(bool on){app.running=on;EnableWindow(app.restart,!on&&!app.cleaning);EnableWindow(app.start,!on&&!app.cleaning&&!app.plan.empty()&&app.blocked.empty());EnableWindow(app.stop,on);for(auto b:app.presetButtons)EnableWindow(b,!on);for(auto c:app.combos)EnableWindow(c,!on&&SendMessageW(c,CB_GETCOUNT,0,0)>1);EnableWindow(app.copy,!on&&!app.results.empty());EnableWindow(app.save,!on&&!app.results.empty());
 if(on){for(auto& p:app.plan)if(p.expectedComponent==L"Burn-in")app.lastBurn.clear();app.monitor.reset();app.ran=true;app.scroll=0;ShowWindow(app.card,SW_SHOWNA);app.expected=planEstimate();}
 SetWindowTextW(app.step1,on?((app.preset<custom?std::wstring(presets[app.preset].name):std::wstring(L"Custom"))+L"  \u00b7  "+std::to_wstring(queuedTests())+L" tests").c_str():L"What do you want to check?");
 if(on)SetFocus(app.stop); // Start is hidden while running
 layout();}
// General live temperature reader. Pause it before Burn-in, which publishes its own samples.
struct Heat {
 std::thread thread;
 std::atomic<bool> stopped{false};
 ~Heat(){set(false);}
 void set(bool enabled){
  if(!enabled){stopped=true;if(thread.joinable())thread.join();return;}
  if(thread.joinable())return;
  stopped=false;
  try{thread=std::thread([this]{
#ifndef FACE_DIAGNOSTICS_UI_TEST
   std::unique_ptr<temps::Processor> processor;
   const auto targets=temps::processors();
   std::vector<int> cores;int cpu=-1,gpu=-1,disk=-1;
   for(unsigned tick=0;!stopped;++tick){auto& s=wdiag_live::live;
    if(!processor&&tick%5==0){auto fresh=std::make_unique<temps::Processor>();if(fresh->start())processor=std::move(fresh);}
    if(processor){bool hot=false;if(!processor->read(cpu,hot))cpu=-1;
     if(tick%2==0&&s.kind.load()==wdiag_live::Kind::Cpu){processor->cores(cores,targets,s.lanes.load());s.coreTemperatures(cores);}}
    if(tick%5==0)gpu=temps::graphics();if(tick%15==0)disk=temps::drives();s.temperatures(cpu,gpu,disk);
    for(int i=0;i<10&&!stopped;++i)Sleep(100);
   }
#endif
  });}catch(const std::system_error&){/* The live temperature display is optional. */}
 }
};
DWORD WINAPI worker(void* context){std::unique_ptr<Job> job(static_cast<Job*>(context));
 if(job->installPawn){auto* text=new std::wstring(L"Setup: Installing PawnIO for the processor temperature");if(!PostMessageW(job->target,progressMessage,0,reinterpret_cast<LPARAM>(text)))delete text;
  std::wstring why;temps::note(pawnio::install(job->keepPawn,why)?L"":L"PawnIO could not be installed: "+why);}
 Heat heat;bool stopped=false;
 for(size_t b=0;b<job->plan.size();++b){
  if(WaitForSingleObject(job->cancel,0)==WAIT_OBJECT_0){stopped=true;break;}auto batch=std::make_unique<Batch>();batch->profile=job->plan[b];
  const std::wstring prefix=L"Batch "+std::to_wstring(b+1)+L" of "+std::to_wstring(job->plan.size())+L": ";HWND target=job->target;
  heat.set(batch->profile.expectedComponent!=L"Burn-in");
#ifdef FACE_DIAGNOSTICS_UI_TEST
  fixtureGeneralHeat=heat.thread.joinable();
#endif
  if(WaitForSingleObject(job->cancel,0)==WAIT_OBJECT_0){stopped=true;break;}
  try{batch->run=RunProfile(batch->profile.id,job->cancel,[target,prefix](const std::wstring& update){auto* text=new std::wstring((prefix+update).substr(0,2048));if(!PostMessageW(target,progressMessage,0,reinterpret_cast<LPARAM>(text)))delete text;},job->roomC);
   if(!batch->run.rawXml.empty())batch->findings=ParseNativeResults(batch->run.rawXml,batch->profile,batch->run.processExit);else batch->findings.error=batch->run.detail.empty()?L"No diagnostic result document was returned.":batch->run.detail;
  }catch(...){batch->run.state=RunState::Failed;batch->run.detail=L"The diagnostic batch could not finish. You can retry it.";batch->findings.error=batch->run.detail;}
  stopped=batch->run.state==RunState::Canceled;if(PostMessageW(job->target,batchMessage,0,reinterpret_cast<LPARAM>(batch.get())))batch.release();if(stopped)break;}
 heat.set(false);
 PostMessageW(job->target,doneMessage,stopped,0);return 0;}
// Before a Burn-in: PawnIO gives the processor temperature. When it is missing, the technician decides; WDIAG installs it
// on the worker and removes it when it closes, unless "keep" is ticked.
bool askHeat(bool& install,bool& keep){install=keep=false;
#ifdef FACE_DIAGNOSTICS_UI_TEST
 return true;
#else
 const bool hasPlan=!app.plan.empty();
#ifdef _WIN64
 if(!hasPlan||app.heatChoice==0)return true;
 temps::note(L"");if(pawnio::present())return true;
 if(!ui::elevated()){temps::note(L"WDIAG is not running as administrator");return true;}
 if(!pawnio::shipped()){temps::note(L"the PawnIO files are not beside WDIAG");return true;}
 TASKDIALOG_BUTTON buttons[]={{401,L"Install PawnIO and show processor temperature\nA signed driver, installed in a few seconds. It can also read processor package power. WDIAG removes it when it closes unless you keep it."},{402,L"Continue without processor temperature\nDrive and graphics temperatures are still shown when they report one."}};
 TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=app.window;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_USE_COMMAND_LINKS|TDF_SIZE_TO_CONTENT;c.pszWindowTitle=L"WDIAG";c.pszMainIcon=TD_INFORMATION_ICON;
 c.pszMainInstruction=L"Show the processor temperature?";c.pszContent=L"Windows does not report it without a driver. PawnIO is the free, signed driver that LibreHardwareMonitor also uses; WDIAG reads processor temperatures and available package power through it.";
 c.pszVerificationText=L"Keep PawnIO installed on this PC";c.cButtons=2;c.pButtons=buttons;c.nDefaultButton=401;
 int pressed=IDCANCEL;BOOL kept=FALSE;if(FAILED(ui::taskDialog(&c,&pressed,nullptr,&kept)))pressed=402;
 if(pressed==IDCANCEL)return false;
 if(pressed==402){app.heatChoice=0;temps::note(L"you chose to continue without PawnIO");return true;}
 install=true;keep=kept!=FALSE;
#else
 if(hasPlan)temps::note(L"processor temperature needs the 64-bit edition");
#endif
#endif
 return true;}
#ifdef FACE_DIAGNOSTICS_UI_TEST
void (*fixtureCleanup)()=nullptr;
#endif
DWORD WINAPI cleanupWorker(void* target){
#ifdef FACE_DIAGNOSTICS_UI_TEST
 if(fixtureCleanup)fixtureCleanup();
#else
 pawnio::removeIfOurs();
#endif
 PostMessageW(static_cast<HWND>(target),cleanupMessage,0,0);return 0;
}
bool startCleanup(){
 if(app.cleaning)return true;
#ifdef FACE_DIAGNOSTICS_UI_TEST
 if(!fixtureCleanup)return false;
#endif
 HANDLE thread=CreateThread(nullptr,0,cleanupWorker,app.window,0,nullptr);
 if(!thread)return false;
 CloseHandle(thread);app.cleaning=true;
 EnableWindow(app.start,FALSE);EnableWindow(app.restart,FALSE);
 SetWindowTextW(app.stage,L"Removing temporary PawnIO if present...");
 return true;
}
void closeWindow(){
 app.closing=true;
 if(startCleanup())ShowWindow(app.window,SW_HIDE);
 else DestroyWindow(app.window);
}
// The repaste sequence: a job's first Thermal check is its Before run; the one after the paste work is compared with it.
bool askThermalRole(){
#ifdef FACE_DIAGNOSTICS_UI_TEST
 return true;
#else
 const auto folder=burnin::folder();if(folder.empty())return true;const std::filesystem::path first=std::filesystem::path(folder)/L"first.txt";burnin::Summary before;if(!burnin::readRun(first,before))return true;
 const auto date=burnin::runDate(before.when);const std::wstring after=L"After the paste work\nCompare with the Before run of "+std::wstring(date.begin(),date.end())+L".";
 TASKDIALOG_BUTTON buttons[]={{1001,after.c_str()},{1002,L"A new job\nThis run becomes the Before run. The old one stays in the saved runs."}};
 TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=app.window;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_USE_COMMAND_LINKS;c.pszWindowTitle=L"WDIAG";c.pszMainIcon=TD_INFORMATION_ICON;
 c.pszMainInstruction=L"Which Thermal check is this?";c.cButtons=2;c.pButtons=buttons;c.nDefaultButton=1001;c.dwCommonButtons=TDCBF_CANCEL_BUTTON;
 const int pressed=ui::askConfig(c);if(pressed!=1001&&pressed!=1002)return false;
 if(pressed==1002){const auto kept=burnin::archivePath(folder,before.when);burnin::Summary saved;
  if(!burnin::readRun(kept,saved)&&!burnin::saveText(kept.wstring(),burnin::encode(before))){SetWindowTextW(app.stage,L"The old Before run could not be kept, so it was not replaced.");return false;}
  std::error_code e;std::filesystem::remove(first,e);if(e){SetWindowTextW(app.stage,L"The old Before run could not be replaced.");return false;}}
 return true;
#endif
}
void start(){if(app.running||app.cleaning||app.closing||app.pawnGate.held()||app.plan.empty()||!app.blocked.empty())return;
 std::optional<double> room;
 if(thermalSelected()){
  wchar_t entry[32]{};GetWindowTextW(app.roomEdit,entry,int(_countof(entry)));
  if(std::wstring(entry).find_first_not_of(L" \t")!=std::wstring::npos){
   room=burnin::parseRoom(entry);
   if(!room){SetWindowTextW(app.stage,L"Enter room temperature in degrees Celsius, or leave it blank.");SetFocus(app.roomEdit);return;}
  }
 }
 if(thermalSelected()&&!askThermalRole())return;
 const DWORD access=app.pawnGate.acquire(0);
 if(access!=WAIT_OBJECT_0){
  SetWindowTextW(app.stage,access==WAIT_TIMEOUT?L"PawnIO cleanup or diagnostics in progress. Retry Start.":L"Could not reserve PawnIO. Retry Start.");return;}
 bool installPawn=false,keepPawn=false;if(!askHeat(installPawn,keepPawn)){app.pawnGate.release();return;}
 app.cancel=CreateEventW(nullptr,TRUE,FALSE,nullptr);if(!app.cancel){app.pawnGate.release();SetWindowTextW(app.stage,L"Could not create the cancellation event. Retry.");return;}
 app.jobId=job_findings::currentJob();
 app.results.clear();app.timeline.clear();app.verdict.clear();app.finished=false;app.stopped=false;wdiag_live::live.temperatures(-1,-1,-1);app.report.clear();app.started=GetTickCount64();app.ended=0;app.testIndex=app.testCount=0;app.now.clear();auto* job=new Job{app.plan,app.window,app.cancel,installPawn,keepPawn,room};
 setRunning(true);SetWindowTextW(app.step3,L"Findings");SetWindowTextW(app.stage,L"Stop ends the current test; finished batches keep their findings.");SetWindowTextW(app.details,L"Diagnostics are running. Findings appear batch by batch.");fillList(false);
 app.thread=CreateThread(nullptr,0,worker,job,0,nullptr);if(!app.thread){delete job;app.pawnGate.release();CloseHandle(app.cancel);app.cancel=nullptr;setRunning(false);rebuildPlan();SetWindowTextW(app.stage,L"Could not start the diagnostic worker. Retry.");return;}
 SetThreadExecutionState(ES_CONTINUOUS|ES_SYSTEM_REQUIRED);SetTimer(app.window,1,500,nullptr);showCard();} // long Thorough runs must not be cut by sleep
void finish(bool stopped){app.pawnGate.release();app.stopped=stopped;if(app.thread){CloseHandle(app.thread);app.thread=nullptr;}if(app.cancel){CloseHandle(app.cancel);app.cancel=nullptr;}KillTimer(app.window,1);SetThreadExecutionState(ES_CONTINUOUS);app.ended=GetTickCount64();app.finished=true;app.scroll=0;
 const auto count=countOutcomes();const bool incomplete=count.incomplete||app.results.size()<app.plan.size();
 app.outcome=count.stopped?L"Stopped. Unfinished batches have no result.":count.failed?L"Finished: a test failed":count.timedOut?L"Finished: a batch timed out":incomplete?L"Finished with incomplete coverage":count.warned?L"Finished with warnings":L"All batches passed";
  app.outcomeTone=count.failed?progress_card::Bad:count.stopped||count.timedOut||incomplete||count.warned?progress_card::Warn:progress_card::Good;SetWindowTextW(app.stage,L"");
  // The findings board: the run's verdict, one finding per run.
  job_findings::recordForJob(app.jobId,L"WDIAG",L"diagnostic-run",job_findings::severityOf(count.failed?2:app.outcomeTone==progress_card::Warn?1:0),
                       count.stopped?L"stopped":count.failed?L"failed":count.timedOut?L"timed out":incomplete?L"incomplete":count.warned?L"warnings":L"passed",
                       std::wstring(runName())+L": "+app.outcome+L" ("+std::to_wstring(count.tests)+L" tests, "+std::to_wstring(count.failed)+L" failed, "+
                       std::to_wstring(count.warned)+L" with warnings)");
  progress_card::taskbarProgress(app.window,0,0,count.failed?TBPF_ERROR:TBPF_NOPROGRESS);progress_card::flashIfAway(app.window);
  SetWindowTextW(app.intro,(std::wstring(runName())+L" results").c_str());
  SetWindowTextW(app.runPill,runName());
  for(size_t i=0;i<app.results.size()&&i<size_t(componentCount);++i){
   const auto& p=app.results[i].profile;
   SetWindowTextW(app.profilePills[i],p.id==ProfileId::BurnThermal?L"Burn-in":p.title.c_str());
  }
  ui::choose(app.profilePills,componentCount,-1);
  if(thermalSelected())reloadThermalRuns();
  {wdiag_verdict::Verdict verdict;for(auto& b:app.results)for(auto& t:b.findings.tests)verdict.add(t);
   if(verdict.any()){verdict.when=burnin::wallClock();app.verdict=verdict.line();std::wstring previous;
    const auto folder=burnin::folder();
    if(!folder.empty()){
     std::set<std::wstring> keys;
     for(const auto& profile:app.plan)keys.insert(profile.key);
     auto file=folder+L"\\verdict";
     for(const auto& key:keys)file+=L"+"+key;
     file+=L".txt";
     wdiag_verdict::Verdict last;
     const bool sameProfiles=wdiag_verdict::decode(burnin::readText(file),last);
     if(sameProfiles||wdiag_verdict::decode(burnin::readText(folder+L"\\verdict.txt"),last)){
      const auto date=burnin::runDate(last.when);
      previous=(sameProfiles?L"Previous run on this PC (":L"Earlier run on this PC (")+
       std::wstring(date.begin(),date.end())+(sameProfiles?L"): ":L", profile set unknown): ")+last.line();
     }
     if(!count.stopped&&!count.timedOut&&!incomplete){
      std::error_code e;std::filesystem::create_directories(folder,e);
      burnin::saveText(file,wdiag_verdict::encode(verdict));
     }
    }
    app.report=L"Verdict: "+app.verdict+(previous.empty()?L"":L"\r\n"+previous)+L"\r\n\r\n"+app.report;}}
 setRunning(false);fillList(false);
  for(int row=0,count=ListView_GetItemCount(app.list);row<count;++row){
   ListView_SetItemState(app.list,row,LVIS_SELECTED,LVIS_SELECTED);
   if(selectedFinding())break;
  }
  showFindingDetails();layout();showCard();SetFocus(app.results.empty()?app.list:app.profilePills[0]);
#ifndef FACE_DIAGNOSTICS_UI_TEST
 for(auto& b:app.results)for(auto& t:b.findings.tests)if(t.name==L"Temperature"&&t.detail.find(L"Saved as the Before run")!=std::wstring::npos){
  TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=app.window;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION;c.pszWindowTitle=L"WDIAG";c.pszMainIcon=TD_INFORMATION_ICON;c.dwCommonButtons=TDCBF_OK_BUTTON;
  c.pszMainInstruction=L"Before run saved";
  c.pszContent=L"Next: shut down the PC, clean off the old paste and apply new paste. Start Windows, let it idle for 10 minutes, then run Thermal check again on the same power source and at the same room temperature. WDIAG compares the two runs.";
  ui::askConfig(c);return;}
#endif
}
void copy(){if(app.report.empty())return;auto& text=app.report;bool ok=false;SIZE_T bytes=(text.size()+1)*sizeof(wchar_t);HGLOBAL memory=GlobalAlloc(GMEM_MOVEABLE,bytes);if(memory){void* buffer=GlobalLock(memory);if(buffer){CopyMemory(buffer,text.c_str(),bytes);GlobalUnlock(memory);if(OpenClipboard(app.window)){if(EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,memory)){memory=nullptr;ok=true;}CloseClipboard();}}if(memory)GlobalFree(memory);}SetWindowTextW(app.stage,ok?L"Report copied.":L"The report could not be copied. Retry, or save it to a file.");}
// A Thorough run can take hours and closing ends it with its findings, so a stray close asks first.
bool confirmClose(){return ui::ask(app.window,L"WDIAG",L"Stop diagnostics and close?",L"The running test stops and this window closes, so the findings of finished batches are not kept. To keep them, choose Keep running and save the report when the run ends.",L"",{200,L"Stop and close"},L"Keep running")==200;}
void save(){if(app.report.empty())return;wchar_t path[32768]=L"WDIAG findings.txt";OPENFILENAMEW dialog{sizeof(dialog)};dialog.hwndOwner=app.window;dialog.lpstrFilter=L"Text report (*.txt)\0*.txt\0\0";dialog.lpstrFile=path;dialog.nMaxFile=32768;dialog.lpstrDefExt=L"txt";dialog.Flags=OFN_OVERWRITEPROMPT|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;if(!GetSaveFileNameW(&dialog))return;
 if(!atomic_text_save::save(path,app.report)){TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=app.window;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;c.pszWindowTitle=L"WDIAG";c.pszMainIcon=TD_ERROR_ICON;c.dwCommonButtons=TDCBF_OK_BUTTON;c.pszMainInstruction=L"The report could not be saved";c.pszContent=L"The previous file and the findings in this window are unchanged. Try another folder, or copy the report instead.";ui::askConfig(c);}
}
LRESULT CALLBACK windowProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam){if(LRESULT painted=0;ui::paintSurface(window,message,painted))return painted;
 switch(message){
 case WM_CREATE:{app.window=window;SetPropW(window,L"WaymarkCanvas",(HANDLE)1);ui::init(window);ui::surface(window);app.heading=ui::canvasText(window,L"WDIAG",1,ui::title);app.intro=ui::canvasText(window,L"Choose a check and start. Nothing on this PC is repaired or changed.",2);ui::secondary(app.intro);
  ui::button(window,L"Open WaySense temperatures",temperaturesId);
  app.step1=ui::canvasText(window,L"What do you want to check?",3,ui::section);for(int i=0;i<presetCount;++i)app.presetButtons[i]=ui::button(window,i<custom?presets[i].name:L"Custom",presetId+i);app.presetNote=ui::canvasText(window,L"",4);
  app.step2=ui::canvasText(window,L"Choose the tests",5,ui::section);for(int c=0;c<componentCount;++c){app.labels[c]=ui::canvasText(window,components[c],20+c);ui::secondary(app.labels[c]);
   app.combos[c]=CreateWindowExW(0,WC_COMBOBOXW,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,0,0,1,1,window,reinterpret_cast<HMENU>(INT_PTR(componentId+c)),GetModuleHandleW(nullptr),nullptr);SendMessageW(app.combos[c],WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);ui::dropdown(app.combos[c]);}
  app.roomLabel=ui::canvasText(window,L"Room temperature (optional, \u00b0C)",330);
  app.roomEdit=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,0,0,1,1,window,reinterpret_cast<HMENU>(INT_PTR(roomId)),nullptr,nullptr);
  SendMessageW(app.roomEdit,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);
  SendMessageW(app.roomEdit,EM_SETLIMITTEXT,16,0);ui::modern(app.roomEdit);
  app.beforeLabel=ui::canvasText(window,L"Before",334);
  app.afterLabel=ui::canvasText(window,L"After",335);
  const auto runCombo=[&](int id){
   HWND combo=CreateWindowExW(0,WC_COMBOBOXW,L"",WS_CHILD|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,
    0,0,1,1,window,reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
   SendMessageW(combo,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);ui::dropdown(combo);return combo;
  };
  app.beforeRun=runCombo(beforeId);app.afterRun=runCombo(afterId);
  app.comparison=ui::canvasText(window,L"",336);ui::secondary(app.comparison);
  reloadThermalRuns();
  app.planNote=ui::canvasText(window,L"",6);ui::secondary(app.planNote);app.start=ui::button(window,L"Start diagnostics",startId,true);app.stop=ui::button(window,L"Stop",stopId);app.restart=ui::button(window,L"Restart as administrator",restartId);ShowWindow(app.restart,SW_HIDE);app.banner=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,window,reinterpret_cast<HMENU>(14),GetModuleHandleW(nullptr),nullptr);
  app.stage=ui::canvasText(window,L"Ready.",7,nullptr,SS_ENDELLIPSIS);
  app.card=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,window,reinterpret_cast<HMENU>(13),GetModuleHandleW(nullptr),nullptr);app.live=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,window,reinterpret_cast<HMENU>(16),GetModuleHandleW(nullptr),nullptr);app.step3=ui::canvasText(window,L"Tests to run",9,ui::section);
  app.list=CreateWindowExW(0,WC_LISTVIEWW,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS,0,0,1,1,window,reinterpret_cast<HMENU>(10),GetModuleHandleW(nullptr),nullptr);ListView_SetExtendedListViewStyle(app.list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);SendMessageW(app.list,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);ui::modern(app.list);
  ListView_EnableGroupView(app.list,TRUE);const wchar_t* columns[]={L"Test",L"Result",L"Time",L"Finding / error"};for(int i=0;i<4;++i){LVCOLUMNW column{};column.mask=LVCF_TEXT|LVCF_WIDTH;column.pszText=const_cast<wchar_t*>(columns[i]);column.cx=100;ListView_InsertColumn(app.list,i,&column);}
  app.details=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL,0,0,1,1,window,reinterpret_cast<HMENU>(12),GetModuleHandleW(nullptr),nullptr);ui::autoScroll(app.details);ui::polishList(app.list);SendMessageW(app.details,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);SendMessageW(app.details,EM_SETLIMITTEXT,4*1024*1024,0);ui::modern(app.details);
  app.copy=ui::button(window,L"Copy report",copyId);app.save=ui::button(window,L"Save report...",saveId);EnableWindow(app.stop,FALSE);EnableWindow(app.copy,FALSE);EnableWindow(app.save,FALSE);
  app.coverageTitle=ui::canvasText(window,L"Test types run",18,ui::section);
  app.runPill=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,window,(HMENU)19,nullptr,nullptr);
  app.profileNote=ui::canvasText(window,L"",25);ui::secondary(app.profileNote);
  for(int i=0;i<componentCount;++i)app.profilePills[i]=ui::button(window,L"",profilePillId+i);
  app.newCheck=ui::button(window,L"Start a new check",newCheckId);
  app.memoryCheck=ui::button(window,L"Schedule Windows Memory Diagnostic",memoryCheckId);
  app.graph=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(graphId)),GetModuleHandleW(nullptr),nullptr);
  app.findingDetails=ui::button(window,L"Show details",findingDetailsId);
  app.crash=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,window,reinterpret_cast<HMENU>(17),GetModuleHandleW(nullptr),nullptr);
#ifndef FACE_DIAGNOSTICS_UI_TEST
  if(const auto folder=burnin::folder();!folder.empty())app.lastBurn=burnin::interrupted(folder+L"\\running.txt");
#endif
  SetWindowTextW(app.crash,app.lastBurn.c_str());startInventory(window);loadProfiles();layout();return 0;}
 case WM_NOTIFY:
  if(app.finished&&!app.updatingList&&reinterpret_cast<NMHDR*>(lParam)->hwndFrom==app.list){
   const auto code=reinterpret_cast<NMHDR*>(lParam)->code;
   if(code==LVN_ITEMCHANGED)showFindingDetails();
   if((code==NM_DBLCLK||code==NM_RETURN)&&selectedFinding()){
    app.findingOpen=!app.findingOpen;showFindingDetails();layout();return 0;
   }
  }
  if(LRESULT drawn=0;grouped::drawStatus(lParam,drawn,app.list,1,[](int row){wchar_t t[32]{};ListView_GetItemText(app.list,row,1,t,32);const std::wstring s=t;return s==L"Passed"||s==L"Done"?1:s==L"Failed"||s==L"Timed out"||s==L"Unavailable"?3:s==L"Warning"||s==L"Canceled"?2:s==L"Running"||s==L"In progress"?0:s.empty()?-1:-2;}))return drawn;break;case WM_SIZE:if(app.list)layout();return 0;
 case WM_GETMINMAXINFO:{auto info=reinterpret_cast<MINMAXINFO*>(lParam);MONITORINFO monitor{sizeof(monitor)};RECT work{};if(GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor))work=monitor.rcWork;else SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);info->ptMinTrackSize={std::min<LONG>(ui::d(680),work.right-work.left),std::min<LONG>(ui::d(320),work.bottom-work.top)};return 0;}
 case WM_VSCROLL:{SCROLLINFO si{sizeof(si),SIF_ALL};GetScrollInfo(window,SB_VERT,&si);int next=app.scroll;switch(LOWORD(wParam)){case SB_LINEUP:next-=28;break;case SB_LINEDOWN:next+=28;break;case SB_PAGEUP:next-=int(si.nPage);break;case SB_PAGEDOWN:next+=int(si.nPage);break;case SB_THUMBTRACK:next=si.nTrackPos;break;case SB_TOP:next=0;break;case SB_BOTTOM:next=app.content;break;}scrollTo(next);return 0;}
 case WM_MOUSEWHEEL:{UINT lines=3;SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);scrollTo(app.scroll-app.wheel.distance(GET_WHEEL_DELTA_WPARAM(wParam),lines,app.view));return 0;}
 case WM_DPICHANGED:ui::changeDpi(window,wParam,lParam);layout();return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(wParam,lParam))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:ui::changeDpi(window,MAKELONG(ui::dpi,ui::dpi),0);layout();return 0;
 case WM_DRAWITEM:if(reinterpret_cast<DRAWITEMSTRUCT*>(lParam)->CtlID==UINT(graphId)){ui::buffered(reinterpret_cast<DRAWITEMSTRUCT*>(lParam),[](DRAWITEMSTRUCT* d){drawTimeline(d);});return TRUE;}
  if(auto item=reinterpret_cast<DRAWITEMSTRUCT*>(lParam);item->CtlID>=UINT(presetId)&&item->CtlID<UINT(presetId+presetCount)){ui::buffered(item,[](DRAWITEMSTRUCT* d){drawCard(d,int(d->CtlID)-presetId);});return TRUE;}else if(item->CtlID==14){ui::buffered(item,[](DRAWITEMSTRUCT* d){ui::banner(d->hDC,d->rcItem,2,L"Not running as administrator: the disk tests will report Skipped.",ui::ground);});return TRUE;}else if(item->CtlID==13){ui::buffered(item,[](DRAWITEMSTRUCT* d){progress_card::draw(d->hDC,d->rcItem,faceCard(),ui::progressStyle());});return TRUE;}else if(item->CtlID==16){ui::buffered(item,[](DRAWITEMSTRUCT* d){app.monitor.paint(d->hDC,d->rcItem,wdiag_live::live,GetTickCount64());});return TRUE;}else if(item->CtlID==17){ui::buffered(item,[](DRAWITEMSTRUCT* d){ui::banner(d->hDC,d->rcItem,2,app.lastBurn.c_str(),ui::ground);});return TRUE;}else if(item->CtlID==19){ui::buffered(item,[](DRAWITEMSTRUCT* d){
  RECT r=d->rcItem;FillRect(d->hDC,&r,GetSysColorBrush(COLOR_WINDOW));
  ui::roundRect(d->hDC,r,ui::d(7),ui::tokenColor(ui::accent,COLOR_HIGHLIGHT),CLR_NONE);
  wchar_t label[64]{};GetWindowTextW(d->hwndItem,label,64);
  auto old=SelectObject(d->hDC,ui::strong);SetBkMode(d->hDC,TRANSPARENT);
  SetTextColor(d->hDC,ui::tokenColor(ui::white,COLOR_HIGHLIGHTTEXT));
  DrawTextW(d->hDC,label,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);SelectObject(d->hDC,old);
 });return TRUE;}if(ui::drawButton(lParam))return TRUE;break;
 case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:return ui::color(reinterpret_cast<HDC>(wParam),reinterpret_cast<HWND>(lParam));
 case WM_COMMAND:{const int id=LOWORD(wParam);
  if(id==beforeId||id==afterId){
   if(HIWORD(wParam)==CBN_SELCHANGE&&!app.running&&thermalSelected()){
    const auto row=SendMessageW(id==beforeId?app.beforeRun:app.afterRun,CB_GETCURSEL,0,0);
    const auto when=row>0&&size_t(row)<=app.thermalRuns.size()?app.thermalRuns[size_t(row-1)].when:0;
    app.thermalPair.select(id==afterId,when);
    updateComparison();layout();
   }
   return 0;
  }
  if(id>=componentId&&id<componentId+componentCount){if(HIWORD(wParam)==CBN_SELCHANGE){
    const int c=id-componentId,at=int(SendMessageW(app.combos[c],CB_GETCURSEL,0,0));
    if(c==4&&app.preset==stabilityTask&&at>0&&size_t(at)<=app.options[c].size()&&app.choices[size_t(app.options[c][size_t(at-1)])].id!=ProfileId::BurnThermal)rebuildPlan(); // a length keeps Stability
    else choosePreset(custom);}
   return 0;}
  if(HIWORD(wParam)!=BN_CLICKED)return 0;
  if(app.finished&&id>=profilePillId&&id<profilePillId+componentCount&&size_t(id-profilePillId)<app.results.size()){
   const int selected=id-profilePillId;
   app.selectedProfile=app.selectedProfile==selected?-1:selected;
   ui::choose(app.profilePills,componentCount,app.selectedProfile);
   SetWindowTextW(app.profileNote,app.selectedProfile<0?L"":profileNote(app.results[size_t(app.selectedProfile)].profile).c_str());
   layout();return 0;
  }
  if(id==findingDetailsId&&app.finished&&selectedFinding()){app.findingOpen=!app.findingOpen;showFindingDetails();layout();return 0;}
  if(id==newCheckId&&app.finished){rebuildPlan();SetFocus(app.presetButtons[app.preset]);return 0;}
  if(id>=presetId&&id<presetId+presetCount)choosePreset(id-presetId);
  else if(id==startId)start();else if(id==stopId&&app.running){SetEvent(app.cancel);EnableWindow(app.stop,FALSE);SetWindowTextW(app.stage,L"Stopping diagnostics...");}
  else if(id==temperaturesId){
#ifndef FACE_DIAGNOSTICS_UI_TEST
   if(!app.running)tool_links::open(window,tool_links::path(L"Support",L"WaymarkWaySense.exe"),
        tool_links::encode(tool_links::Kind::Temperatures,1),L"WaySense");
#endif
  }
  else if(id==memoryCheckId){
#ifndef FACE_DIAGNOSTICS_UI_TEST
   wchar_t windows[MAX_PATH]{};BOOL wow=FALSE;IsWow64Process(GetCurrentProcess(),&wow);
   if(GetSystemWindowsDirectoryW(windows,MAX_PATH)){const std::wstring exe=std::wstring(windows)+(wow?L"\\Sysnative":L"\\System32")+L"\\mdsched.exe";
    if(reinterpret_cast<INT_PTR>(ShellExecuteW(window,nullptr,exe.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)SetWindowTextW(app.stage,L"Windows Memory Diagnostic could not be started.");}
#endif
  }
  else if(id==restartId){if(!app.running&&!app.cleaning&&!app.closing&&!app.pawnGate.held()&&ui::restartElevated())closeWindow();}else if(id==copyId)copy();else if(id==saveId)save();return 0;}
 case WM_TIMER:
  if(wParam==inventoryTimer){
   if(!app.inventory.valid()||app.inventory.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return 0;
   KillTimer(window,inventoryTimer);
   try{app.facts.disks=app.inventory.get();app.haveDiskFacts=true;}catch(const std::exception&){}
   updateStartEstimate();fillList();
   for(auto button:app.presetButtons)InvalidateRect(button,nullptr,FALSE);
   if(app.running){app.expected=planEstimate();showCard();}
   return 0;
  }
  if(app.running){const ULONGLONG now=GetTickCount64();app.monitor.sample(wdiag_live::live,now);SetWindowTextW(app.live,app.monitor.summary(wdiag_live::live,now).c_str());InvalidateRect(app.live,nullptr,FALSE);showCard();}return 0;
 case progressMessage:{std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lParam));if(!app.running||app.closeAfterRun)return 0;
   const auto colon=text->find(L": ");app.now=colon==std::wstring::npos?*text:text->substr(colon+2); // drop the "Batch b of B: " prefix
   int i=0,n=0;const int before=app.testIndex;if(progress_card::findCount(app.now,0,i,n)){app.testIndex=i;app.testCount=n;}if(app.testIndex!=before)fillList();showCard();return 0;}
 case batchMessage:{std::unique_ptr<Batch> batch(reinterpret_cast<Batch*>(lParam));app.report+=FormatReport(batch->profile,batch->run,batch->findings)+L"\r\n";if(batch->run.timeline.size()>1)app.timeline=batch->run.timeline;app.results.push_back(std::move(*batch));app.testIndex=app.testCount=0;app.now.clear();fillList();showCard();return 0;}
 case doneMessage:finish(wParam!=0);if(app.closeAfterRun)closeWindow();return 0;
 case cleanupMessage:
  app.cleaning=false;
  if(app.closing){DestroyWindow(window);return 0;}
  EnableWindow(app.start,!app.plan.empty()&&app.blocked.empty());EnableWindow(app.restart,TRUE);
  SetWindowTextW(app.stage,L"Ready.");return 0;
 case WM_CLOSE:if(app.closing||(!app.running&&app.pawnGate.held()))return 0;if(app.running){if(app.closeAfterRun||!confirmClose())return 0; /* already stopping, or Keep running */if(!app.running){closeWindow();return 0;} /* it finished while asking */app.closeAfterRun=true;SetEvent(app.cancel);EnableWindow(app.stop,FALSE);SetWindowTextW(app.stage,L"Stopping diagnostics before closing...");}else closeWindow();return 0;
 case WM_DESTROY:
#ifndef FACE_DIAGNOSTICS_UI_TEST
  PostQuitMessage(0);
#endif
  return 0;
 }
 return DefWindowProcW(window,message,wParam,lParam);
}
HWND createWindow(HINSTANCE instance){WNDCLASSW klass{};klass.hInstance=instance;klass.lpfnWndProc=windowProc;klass.lpszClassName=L"WaymarkFaceDiagnostics";klass.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));klass.hCursor=LoadCursorW(nullptr,IDC_ARROW);klass.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);if(!RegisterClassW(&klass)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return nullptr;return CreateWindowExW(0,klass.lpszClassName,L"Waymark - WDIAG",WS_OVERLAPPEDWINDOW|WS_VSCROLL|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1020,860,nullptr,nullptr,instance,nullptr);}
}
#ifndef FACE_DIAGNOSTICS_UI_TEST
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show){ui::awareness();CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE); /* taskbar progress */INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&controls);HWND window=createWindow(instance);if(!window)return 2;ui::initialSize(window,1020,860);ShowWindow(window,show);startCleanup();MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){const HWND previousFocus=GetFocus();if(!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}if(GetFocus()!=previousFocus)showFocus();}ui::cleanup();return 0;}
#else
#include <cstdio>
namespace face {extern RunState fixtureBatchState;extern bool fixtureStopBetweenBatches;}
static HANDLE fixtureCleanupGate=nullptr;
static void pumpUntil(bool close=false,bool cleanup=false){ULONGLONG start=GetTickCount64();while(GetTickCount64()-start<5000){MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}if(close?!IsWindow(app.window):cleanup?!app.cleaning:!app.running)return;Sleep(5);}}
// No two placed controls may overlap, and no wrapped text may be cut off.
static bool clean(){std::vector<HWND> placed={ui::brandControl,app.heading,app.intro,app.step1,app.presetNote,app.step2,app.planNote,app.start,app.stop,app.stage,app.card,app.step3,app.list,app.details,app.copy,app.save,app.coverageTitle,app.runPill,app.profileNote,app.newCheck,app.findingDetails,app.roomLabel,app.roomEdit,app.beforeLabel,app.beforeRun,app.afterLabel,app.afterRun,app.comparison};for(auto c:app.profilePills)placed.push_back(c);if(GetWindowLongPtrW(app.restart,GWL_STYLE)&WS_VISIBLE)placed.push_back(app.banner);
 if(GetWindowLongPtrW(app.restart,GWL_STYLE)&WS_VISIBLE)placed.push_back(app.restart);for(auto b:app.presetButtons)placed.push_back(b);for(int c=0;c<componentCount;++c){placed.push_back(app.labels[c]);placed.push_back(app.combos[c]);}
 placed.push_back(app.live);placed.push_back(app.crash);placed.erase(std::remove_if(placed.begin(),placed.end(),[](HWND c){return !(GetWindowLongPtrW(c,GWL_STYLE)&WS_VISIBLE);}),placed.end());
 for(size_t i=0;i<placed.size();++i)for(size_t j=i+1;j<placed.size();++j){RECT a{},b{},both{};GetWindowRect(placed[i],&a);GetWindowRect(placed[j],&b);if(IntersectRect(&both,&a,&b)){std::printf("overlap between controls %zu and %zu\n",i,j);return false;}}
 for(auto c:{app.intro,app.presetNote,app.planNote}){if(!(GetWindowLongPtrW(c,GWL_STYLE)&WS_VISIBLE))continue;RECT r{};GetClientRect(c,&r);if(ui::d(measure(c,MulDiv(r.right,96,int(ui::dpi))))>r.bottom+ui::d(2)){std::printf("clipped text\n");return false;}}return true;}
int main(){
 const auto local=std::filesystem::absolute(L"build")/
  (L"WdiagReview-"+std::to_wstring(GetCurrentProcessId()));
 std::filesystem::create_directory(local);
 SetEnvironmentVariableW(L"LOCALAPPDATA",local.c_str());
 ui::awareness();INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&controls);ui::taskDialog=fixtureTaskDialog;fixtureInventoryGate=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 const auto inventoryBegan=GetTickCount64();auto window=createWindow(GetModuleHandleW(nullptr));if(!window)return 1;int failures=0;auto check=[&](bool value,const char* label){if(!value){std::printf("FAIL %s\n",label);++failures;}};
 const auto startText=[](){wchar_t text[128]{};GetWindowTextW(app.start,text,128);return std::wstring(text);};
 check(GetTickCount64()-inventoryBegan<3000&&startText().find(L"estimating")!=std::wstring::npos,
  "window opens and shows a pending estimate while disk inventory waits");
 SendMessageW(app.combos[2],CB_SETCURSEL,0,0);
 SendMessageW(window,WM_COMMAND,MAKEWPARAM(componentId+2,CBN_SELCHANGE),reinterpret_cast<LPARAM>(app.combos[2]));
 check(app.plan.size()==1&&IsWindowEnabled(app.start)&&startText().find(L"estimating")==std::wstring::npos,
  "CPU Quick is available with its own estimate while disk inventory waits");
 choosePreset(0);SetEvent(fixtureInventoryGate);
 for(int i=0;i<300&&startText().find(L"about")==std::wstring::npos;++i){pumpUntil();Sleep(10);}
 check(startText().find(L"about")!=std::wstring::npos,"disk estimate refreshes when inventory returns");
 CloseHandle(fixtureInventoryGate);fixtureInventoryGate=nullptr;loadProfiles();
 fixtureCleanupGate=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 fixtureCleanup=[](){WaitForSingleObject(fixtureCleanupGate,4000);};
 const auto cleanupBegan=GetTickCount64();
 check(startCleanup()&&app.cleaning&&IsWindow(window)&&!IsWindowEnabled(app.start)&&GetTickCount64()-cleanupBegan<1000,"startup cleanup returns while the mock uninstaller waits");
 SendMessageW(window,WM_COMMAND,startId,0);check(!app.running,"Start waits for startup cleanup");
 SetEvent(fixtureCleanupGate);pumpUntil(false,true);
 check(!app.cleaning&&IsWindowEnabled(app.start),"cleanup completion restores Start");
 fixtureCleanup=nullptr;
 {
  HANDLE gate=CreateMutexW(nullptr,FALSE,pawnio::gateName());
  HANDLE held=CreateEventW(nullptr,TRUE,FALSE,nullptr),release=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  if(gate&&held&&release){
   std::thread removal([&]{if(WaitForSingleObject(gate,0)==WAIT_OBJECT_0){SetEvent(held);WaitForSingleObject(release,4000);ReleaseMutex(gate);}});
   check(WaitForSingleObject(held,1000)==WAIT_OBJECT_0,"mock removal owns the named gate");
   const auto began=GetTickCount64();SendMessageW(window,WM_COMMAND,startId,0);
   wchar_t status[128]{};GetWindowTextW(app.stage,status,128);
   check(!app.running&&IsWindowEnabled(app.start)&&GetTickCount64()-began<1000&&std::wstring(status).find(L"PawnIO cleanup")!=std::wstring::npos,
    "Start stays responsive and shows a retry message while another owner holds the PawnIO gate");
   SetEvent(release);removal.join();
   if(app.running)pumpUntil();
   start();
   DWORD contender=WAIT_FAILED;
   std::thread cleanup([&]{contender=WaitForSingleObject(gate,0);if(contender==WAIT_OBJECT_0)ReleaseMutex(gate);});cleanup.join();
   check(app.running&&contender==WAIT_TIMEOUT,"diagnostics hold the named gate until the worker finishes");
   pumpUntil();
   contender=WaitForSingleObject(gate,0);
   check(!app.running&&contender==WAIT_OBJECT_0,"the named gate is available after diagnostics finish");
   if(contender==WAIT_OBJECT_0)ReleaseMutex(gate);
   rebuildPlan();
  }else check(false,"create the named gate and mock removal events");
  if(release)CloseHandle(release);if(held)CloseHandle(held);if(gate)CloseHandle(gate);
 }
 SendMessageW(app.combos[3],CB_SETCURSEL,1,0);SendMessageW(window,WM_COMMAND,MAKEWPARAM(componentId+3,CBN_SELCHANGE),reinterpret_cast<LPARAM>(app.combos[3]));check(app.preset==custom&&app.plan.size()==2&&app.plan.back().expectedComponent==L"Battery","Battery change updates Custom plan");choosePreset(0);
 check(app.preset==0&&app.plan.size()==1&&IsWindowEnabled(app.start),"Quick check queues available batches and skips unavailable ones");check(ListView_GetItemCount(app.list)==2,"queued tests listed before start");
 SetWindowPos(window,nullptr,0,0,ui::d(780),ui::d(530),SWP_NOZORDER|SWP_NOMOVE);
 {UINT lines=3;SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);
  home::Wheel wheel;const int expected=std::clamp(-wheel.distance(-120,lines,app.view),0,std::max(0,app.content-app.view));
  SendMessageW(window,WM_MOUSEWHEEL,MAKEWPARAM(0,WORD(-120)),0);
  check(app.scroll==expected,"wheel applies the configured displacement in one scroll step");
  SendMessageW(window,WM_VSCROLL,SB_TOP,0);}
 choosePreset(thermalTask);check(app.preset==thermalTask&&app.plan.size()==1&&app.plan[0].id==ProfileId::BurnThermal,"Thermal check queues only itself");
 check((GetWindowLongPtrW(app.roomEdit,GWL_STYLE)&WS_VISIBLE)!=0&&clean(),"Thermal check shows its room and comparison controls without overlap");
 SetWindowTextW(app.roomEdit,L"invalid");start();
 check(!app.running,"invalid optional room input keeps the run from starting");
 SetWindowTextW(app.roomEdit,L"");
 for(unsigned i=0;i<3;++i){
  burnin::Summary run;run.valid=true;run.when=132000000000000000ull+i*10000000ull;
  run.cpuSteady=run.pairedCPU=80.0-i*5;run.packageWatts=50;run.roomC=20;app.thermalRuns.push_back(run);
 }
 populateThermalRuns();
 auto pick=[&](HWND combo,int id,int row){SendMessageW(combo,CB_SETCURSEL,row,0);SendMessageW(window,WM_COMMAND,MAKEWPARAM(id,CBN_SELCHANGE),reinterpret_cast<LPARAM>(combo));};
 check(app.thermalPair.ready(),"fixture starts with the oldest and newest runs selected");
 pick(app.beforeRun,beforeId,3);check(!app.thermalPair.ready(),"the same run selected on both sides prompts for a different run");
 pick(app.afterRun,afterId,2);
 wchar_t comparison[512]{};GetWindowTextW(app.comparison,comparison,int(_countof(comparison)));
 check(app.thermalPair.before==app.thermalRuns[2].when&&app.thermalPair.after==app.thermalRuns[1].when&&
       std::wstring(comparison).find(L"thermal resistance 1.00 to 1.10")!=std::wstring::npos,"the controls accept any distinct pair and show its resistance");
 check(!(GetWindowLongPtrW(app.combos[0],GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(app.combos[4],GWL_STYLE)&WS_VISIBLE),"a task shows no dropdowns");
 choosePreset(stabilityTask);check(app.plan.size()==1&&app.plan[0].id==ProfileId::BurnHour&&(GetWindowLongPtrW(app.combos[4],GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(app.combos[0],GWL_STYLE)&WS_VISIBLE),"Stability asks only how long");
 SendMessageW(app.combos[4],CB_SETCURSEL,2,0);SendMessageW(window,WM_COMMAND,MAKEWPARAM(componentId+4,CBN_SELCHANGE),reinterpret_cast<LPARAM>(app.combos[4]));check(app.preset==stabilityTask&&app.plan[0].id==ProfileId::BurnHour,"choosing a length stays in Stability");
 SendMessageW(app.combos[4],CB_SETCURSEL,3,0);SendMessageW(window,WM_COMMAND,MAKEWPARAM(componentId+4,CBN_SELCHANGE),reinterpret_cast<LPARAM>(app.combos[4]));
 start();pumpUntil();
 check(app.finished&&app.results.size()==1&&app.results[0].findings.complete&&!fixtureGeneralHeat.load(),"Burn-in owns temperature polling and completes with its optional warning");
 {const auto c=faceCard();check(c.figures[1].value==L"1 of 1"&&c.figures.back().value==L"1 warning","optional temperature appears as a warning without increasing planned counts");}
 SendMessageW(window,WM_COMMAND,newCheckId,0);
 check(!app.finished&&app.plan.size()==1&&app.plan[0].id==ProfileId::Burn4Hours,"Start a new check keeps the selected Stability duration");
 choosePreset(custom);check((GetWindowLongPtrW(app.combos[0],GWL_STYLE)&WS_VISIBLE)!=0,"Custom shows every dropdown");choosePreset(thermalTask);
 SendMessageW(app.combos[4],CB_SETCURSEL,2,0);SendMessageW(window,WM_COMMAND,MAKEWPARAM(componentId+4,CBN_SELCHANGE),reinterpret_cast<LPARAM>(app.combos[4]));check(app.preset==custom&&app.plan.size()==1&&app.plan[0].id==ProfileId::BurnHour,"a stability length can be chosen");
 choosePreset(0);check(app.plan.size()==1&&app.plan[0].id==ProfileId::CpuQuick,"other tasks never include Burn-in");
 app.lastBurn=L"The last Burn-in stopped at minute 37 of 60: the PC restarted before it finished.";
 ShowWindow(app.restart,SW_SHOWNA);for(SIZE size:{SIZE{780,720},SIZE{1020,860},SIZE{1600,1000}}){SetWindowPos(window,nullptr,0,0,ui::d(size.cx),ui::d(size.cy),SWP_NOZORDER|SWP_NOMOVE);check(clean(),"no overlap or clipped text at this size");}
 start();
 check((GetWindowLongPtrW(app.live,GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(app.presetButtons[0],GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(app.start,GWL_STYLE)&WS_VISIBLE),"a run shows the live view instead of the setup");
 for(SIZE size:{SIZE{780,720},SIZE{1600,1000}}){SetWindowPos(window,nullptr,0,0,ui::d(size.cx),ui::d(size.cy),SWP_NOZORDER|SWP_NOMOVE);check(clean(),"no overlap while running");}
 {auto& s=wdiag_live::live;HDC screen=GetDC(nullptr),dc=CreateCompatibleDC(screen);HBITMAP image=CreateCompatibleBitmap(screen,900,200);auto old=SelectObject(dc,image);
  for(size_t n:{size_t(1),size_t(16),size_t(128),size_t(1000)})for(auto kind:{wdiag_live::Kind::Cpu,wdiag_live::Kind::Memory,wdiag_live::Kind::Storage}){s.begin(kind,n,1000);s.set(0,wdiag_live::Active);s.verified(0);s.scanned(0,0,1000,4096,false);app.monitor.sample(s,GetTickCount64()+1000);app.monitor.paint(dc,RECT{0,0,900,200},s,GetTickCount64());}
  s.begin(wdiag_live::Kind::Cpu,2);s.set(1,wdiag_live::NotLoaded);int tone=0;check(app.monitor.headline(s,GetTickCount64(),tone)==L"1 processor could not be loaded"&&tone==2,"the live view names a processor that was not loaded");
  app.monitor.reset();s.begin(wdiag_live::Kind::Cpu,4,1000);s.cpu=56;
  app.monitor.sample(s,s.began.load()+500);app.monitor.paint(dc,RECT{0,0,900,200},s,s.began.load()+500);
  check(GetPixel(dc,897,200-ui::d(2)-LONG(0.4*(ui::d(38)-ui::d(2))))!=ui::tokenColor(ui::white,COLOR_WINDOW),"first idle temperature paints a marker before any work");
  app.monitor.reset();s.begin(wdiag_live::Kind::Cpu,4,1000);s.cpu=-1;s.verified(0);
  app.monitor.sample(s,s.began.load()+500);app.monitor.paint(dc,RECT{0,0,900,200},s,s.began.load()+500);
  const int chartBottom=200-ui::d(2),chartHeight=ui::d(38)-ui::d(2);
  check(GetPixel(dc,897,chartBottom-1-LONG(chartHeight/1.15))!=ui::tokenColor(ui::white,COLOR_WINDOW),"the first positive work sample paints a visible point");
  app.monitor.reset();
  s.begin(wdiag_live::Kind::Cpu,4,1000);s.mhz=3100;s.cpu=56;s.gpu=48;s.heat[0]=55;s.set(0,wdiag_live::Active);s.verified(0);app.monitor.sample(s,GetTickCount64()+3000);app.monitor.paint(dc,RECT{0,0,900,200},s,GetTickCount64());
  {const auto line=app.monitor.measured(s);check(line.find(L"CPU 56 \u00b0C")!=std::wstring::npos&&line.find(L"GPU 48 \u00b0C")!=std::wstring::npos&&line.find(L"drive")==std::wstring::npos&&line.find(L"3.10 GHz")!=std::wstring::npos,"the live view shows the temperatures that were read, and only those");}
  s.bytes=4000000000ull;
  check(app.monitor.measured(s).find(L"memory 4 GB")!=std::wstring::npos,"live memory work stays visible with temperatures and clock");
  s.mhz=0;check(app.monitor.measured(s).find(L"memory 4 GB")!=std::wstring::npos,"live memory work stays visible without a clock");
  {
   RECT plot{0,0,800,140};
   DRAWITEMSTRUCT graph{};graph.hDC=dc;graph.rcItem=plot;
   const bool contrast=ui::highContrast;ui::highContrast=true;
   app.timeline={{0,50,1000,10},{1,50,1000,10}};
   // The legend and trace must retain their individual line patterns with one foreground colour.
   drawTimeline(&graph);
   const auto ink=GetSysColor(COLOR_WINDOWTEXT);
   const auto gaps=[&](int x,int y,int width){
    int n=0;for(int i=0;i<width;++i)n+=GetPixel(dc,x+i,y)!=ink;return n;
   };
   const int y=ui::d(9);
   check(gaps(ui::d(2),y,ui::d(12))==0,"solid legend sample");
   const int clockStart=ui::d(2+28+18)+ui::textPx(window,ui::captionFont,L"Processor 50–50 °C");
   const int packageStart=clockStart+ui::d(28+18)+ui::textPx(window,ui::captionFont,L"Clock 1.00–1.00 GHz");
   const int dash=gaps(clockStart,y,ui::d(24)),dot=gaps(packageStart,y,ui::d(24));
   check(dash>0&&dot>dash&&dot<ui::d(24),"dashed and dotted legend samples remain distinguishable in High Contrast");
   app.timeline.clear();ui::highContrast=contrast;
  }
  {wdiag_view::FillBrushes fills;auto first=fills.get(RGB(1,2,3)),second=fills.get(RGB(4,5,6));
   for(int bar=0;bar<wdiag_view::TileSamples;++bar)check(fills.get(RGB(1,2,3))==first&&fills.get(RGB(4,5,6))==second,"chart bars reuse their fill brushes");
   check(first&&second&&first!=second&&fills.entries.size()==2,"the chart allocates one brush per color");}
  s.end();SelectObject(dc,old);DeleteObject(image);DeleteDC(dc);ReleaseDC(nullptr,screen);}
  auto cell=[](int row){wchar_t text[64]{};ListView_GetItemText(app.list,row,1,text,64);return std::wstring(text);};
  SendMessageW(window,progressMessage,0,reinterpret_cast<LPARAM>(new std::wstring(L"Batch 1 of 1: CPU test 2 of 2: SSE2 Test")));
  check(cell(0)==L"Done"&&cell(1)==L"Running","only the test that is running says Running");
  {const auto c=faceCard();check(c.permille==500&&c.title==L"CPU test 2 of 2"&&c.steps.size()==1&&c.steps[0].state==progress_card::Running&&c.steps[0].note==L"2 of 2","the card shows the running test, its share of the run and the batch pill");}
  pumpUntil();
  {const auto c=faceCard();check(c.permille==1000&&c.tone==progress_card::Good&&c.steps[0].state==progress_card::Done&&c.steps[0].note==L"passed","the finished card sums up the run");}RECT progress{},coverage{};GetWindowRect(app.card,&progress);GetWindowRect(app.coverageTitle,&coverage);check(progress.bottom<=coverage.top,"the progress card stays above the results coverage");check(!(GetWindowLongPtrW(app.live,GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(app.presetButtons[0],GWL_STYLE)&WS_VISIBLE)&&(GetWindowLongPtrW(app.newCheck,GWL_STYLE)&WS_VISIBLE),"results stay visible when the run ends");check(!app.running&&app.results.size()==1&&app.results[0].findings.complete,"preset batch runs to findings");check(ListView_GetItemCount(app.list)==2&&IsWindowEnabled(app.copy)&&!app.report.empty(),"findings rows and report export");
 check((GetWindowLongPtrW(app.runPill,GWL_STYLE)&WS_VISIBLE)&&(GetWindowLongPtrW(app.profilePills[0],GWL_STYLE)&WS_VISIBLE),"the run and completed profile pills are visible");
 SendMessageW(window,WM_COMMAND,profilePillId,0);check(app.selectedProfile==0&&(GetWindowLongPtrW(app.profileNote,GWL_STYLE)&WS_VISIBLE),"a profile pill opens coverage");
 SendMessageW(window,WM_COMMAND,findingDetailsId,0);check(app.findingOpen&&(GetWindowLongPtrW(app.details,GWL_STYLE)&WS_VISIBLE),"the selected finding opens its details");check(clean(),"result controls and expanded details do not overlap");
 SendMessageW(window,WM_COMMAND,newCheckId,0);check(!app.finished&&!(GetWindowLongPtrW(app.runPill,GWL_STYLE)&WS_VISIBLE),"new check returns to setup");
 for(auto state:{RunState::TimedOut,RunState::Unavailable}){
  face::fixtureBatchState=state;start();pumpUntil();
  const auto c=faceCard();const std::wstring expected=state==RunState::TimedOut?L"1 timed out":L"1 incomplete";
  check(app.results.size()==1&&app.results[0].findings.tests.empty(),"fixture returns an incomplete batch without test rows");
  check(c.figures.back().value==expected&&c.figures.back().tone==progress_card::Warn,"batch problems appear without adding test failures");
  check(c.title.find(state==RunState::TimedOut?L"timed out":L"incomplete")!=std::wstring::npos,"finished headline names the incomplete outcome");
  SendMessageW(window,WM_COMMAND,newCheckId,0);
 }
 {
  const std::wstring jobA(32,L'a'),jobB(32,L'b');
  const auto priorRecorder=job_findings::recorder;
  job_findings::recorder=[](job_findings::Finding& f){return job_findings::Store{}.save(f);};
  job_findings::Store{}.clear();
  job_findings::Store fixtureStore;
  const auto runFull=[&](bool stop){
   choosePreset(1);
   auto cpu=app.choices.front(),memory=cpu;
   cpu.id=ProfileId::CpuThorough;cpu.key=L"cpu-thorough";cpu.expectedNativeNames={L"Register Test"};
   memory.id=ProfileId::RamThorough;memory.key=L"ram-thorough";memory.expectedComponent=L"Memory";
   memory.expectedNativeNames={L"RAM pattern write/read"};
   app.plan={cpu,memory};app.blocked.clear();
   face::fixtureStopBetweenBatches=stop;
   start();
   job_findings::setCurrentJob(jobB);
   pumpUntil();
   face::fixtureStopBetweenBatches=false;
  };
  face::fixtureBatchState=RunState::Completed;
  check(job_findings::setCurrentJob(jobA),"fixture selects job A");
  const auto oldVerdict=burnin::folder()+L"\\verdict.txt";
  std::filesystem::create_directories(burnin::folder());
  check(burnin::saveText(oldVerdict,"verdict 1 133444736000000000 -1 -1 -1 3 -1 end\r\n"),
        "upgrade fixture seeds the legacy verdict");
  runFull(false);
  check(app.report.find(L"Earlier run on this PC")!=app.report.npos&&
        app.report.find(L"profile set unknown")!=app.report.npos&&
        app.report.find(L"Disks failed")!=app.report.npos&&
        app.report.find(L"Previous run on this PC")==app.report.npos,
        "an upgraded run shows the legacy verdict without treating it as a profile match");
  check(app.results.size()==2&&app.verdict.find(L"Memory passed")!=app.verdict.npos,"Full fixture completes both profiles");
  check(fixtureStore.load(jobA).findings.size()==1&&fixtureStore.load(jobB).findings.empty(),
        "changing Home's job while Full runs keeps its finding in job A");
  const auto previousFull=[]{
   const auto at=app.report.find(L"Previous run on this PC");
   const auto end=app.report.find(L"\r\n",at);
   return at!=app.report.npos&&app.report.substr(at,end-at).find(L"Memory passed")!=app.report.npos;
  };
  runFull(true);
  check(app.stopped&&app.results.size()==1,"Full stops after the first completed profile");
  runFull(false);
  check(previousFull(),"Full after stopped Full still compares with completed Full");
  choosePreset(thermalTask);start();pumpUntil();
  check(app.results.size()==1&&app.results[0].findings.complete&&!previousFull(),
        "Thermal completes with its own profile baseline");
  runFull(false);
  check(previousFull(),"Full after Thermal still compares with Full");
  fixtureStore.clear();
  job_findings::recorder=priorRecorder;
 }
 face::fixtureBatchState=RunState::Completed;
 choosePreset(0);SendMessageW(app.combos[3],CB_SETCURSEL,1,0);SendMessageW(window,WM_COMMAND,MAKEWPARAM(componentId+3,CBN_SELCHANGE),reinterpret_cast<LPARAM>(app.combos[3]));
 face::fixtureStopBetweenBatches=true;start();pumpUntil();face::fixtureStopBetweenBatches=false;
 check(app.finished&&app.results.size()==1&&app.results[0].findings.complete&&app.outcome.find(L"Stopped")==0&&!app.report.empty(),"Stop between batches retains completed findings and reports Stopped");
 SendMessageW(window,WM_COMMAND,newCheckId,0);
 SendMessageW(app.combos[1],CB_SETCURSEL,1,0);SendMessageW(window,WM_COMMAND,MAKEWPARAM(componentId+1,CBN_SELCHANGE),reinterpret_cast<LPARAM>(app.combos[1]));check(app.report.empty()&&!IsWindowEnabled(app.copy)&&!IsWindowEnabled(app.save),"changing the plan clears stale report exports");check(!app.ran&&!(GetWindowLongPtrW(app.card,GWL_STYLE)&WS_VISIBLE),"changing the plan hides the finished run card");check(app.preset==custom&&!IsWindowEnabled(app.start),"choosing an unavailable batch switches to Custom and disables Start");
 choosePreset(0);check(IsWindowEnabled(app.start),"Quick check skips the unavailable batch again");{bool only=GetPropW(app.start,L"WaymarkPrimary")!=nullptr,selected=GetPropW(app.presetButtons[0],L"WaymarkSelected")!=nullptr;for(int i=0;i<presetCount;++i){only=only&&!GetPropW(app.presetButtons[i],L"WaymarkPrimary");selected=selected&&(i==0||!GetPropW(app.presetButtons[i],L"WaymarkSelected"));}check(only&&selected,"the chosen preset uses the selected style and only Start is primary");}
 start();check(!IsWindowEnabled(app.restart),"restart is disabled while running");SendMessageW(window,WM_COMMAND,restartId,0);check(IsWindow(window)&&app.running&&restartRequests==0,"injected restart command is ignored while running");closeAnswer=IDCANCEL;SendMessageW(window,WM_CLOSE,0,0);check(closeQuestions==1&&IsWindow(window)&&app.running&&!app.closeAfterRun,"closing during a run asks first; Keep running keeps the run and the window");
 closeAnswer=200;SendMessageW(window,WM_CLOSE,0,0);SendMessageW(window,WM_CLOSE,0,0);check(closeQuestions==2&&IsWindow(window),"closing again while the run stops neither asks again nor closes under the worker");ResetEvent(fixtureCleanupGate);fixtureCleanup=[](){WaitForSingleObject(fixtureCleanupGate,4000);};
 pumpUntil();
 check(closeQuestions==2&&IsWindow(window)&&!app.running&&app.cleaning&&app.closing,"Stop and close leaves the message loop responsive during removal");
 SetEvent(fixtureCleanupGate);pumpUntil(true);
 check(!IsWindow(window)&&!app.cleaning,"cleanup completion finishes closing the window");
 CloseHandle(fixtureCleanupGate);std::filesystem::remove_all(local);
 ui::cleanup();std::printf("WDIAG UI lifecycle: %d failures; hidden mock fixture only\n",failures);return failures?1:0;}
#endif
#include "../resources/build_version.hpp"






