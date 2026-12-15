#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <string>
#include <vector>
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <set>
#include <map>
#include <commdlg.h>
#ifdef WINDOWS_FIXES_TEST
// The questions are answered by the fixture instead of being shown.
static int answer=IDCANCEL,questions=0,lastDefault=0;static std::wstring lastInstruction,lastContent,lastExpanded,lastYes,lastNo;static HANDLE testGate=nullptr;static LONG destroyWidth=0; // testGate holds the worker before its next fix; lastYes/lastNo: the two button labels
static bool failPost=false; // the worker's PostMessage of an outcome "fails"
static void (*duringAsk)()=nullptr; // runs while a question is "open" (a message arriving during the modal dialog)
static HRESULT WINAPI fixtureTaskDialog(const TASKDIALOGCONFIG*c,int*pressed,int*,BOOL*){++questions;if(duringAsk)duringAsk();lastDefault=c->nDefaultButton;lastYes=c->pButtons[0].pszButtonText;lastNo=c->pButtons[1].pszButtonText;lastInstruction=c->pszMainInstruction;lastContent=c->pszContent?c->pszContent:L"";lastExpanded=c->pszExpandedInformation?c->pszExpandedInformation:L"";if(pressed)*pressed=answer;return S_OK;}
#endif
#include "native_ui.hpp"
#include "tool_links.hpp"
#include "grouped_list.hpp"
#ifdef WINDOWS_FIXES_TEST
[[maybe_unused]] static const bool dialogSeam=(ui::taskDialog=fixtureTaskDialog,true);
#endif
#include "windows_fixes_core.hpp"
#include "knowledge_base.hpp"
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"comdlg32.lib")
namespace {
using fixes::Fix;
constexpr int idDisplayMore=60;
constexpr int idHead=1,idSub=2,idList=10,idOption=11,idOption2=17,idText=12,idReview=13,idRun=14,idUndo=15,idMonitor=16,idPreset=20,idKeep=24,idRevertBtn=25,idCard=26,idStatus=27,idCountdown=28,idDisplay=29,idFind=30,idFindLabel=31,idNote=32,idBanner=33,idDetail=35,idRecommend=36,idHistory=37,idOverview=38,idOverviewTitle=39,kStop=200,kApply=201,kUndoAll=202,kClose=203,kUndoEarlier=204,kCopyLog=205,kSaveLog=206,kUseMedia=207,kPickWindows=208,kOlderRuns=209,kNewerRuns=210,kRunRadio=300;
constexpr UINT msgFix=WM_APP+1,msgDone=WM_APP+2,msgCount=WM_APP+3,msgReview=WM_APP+4,msgCheck=WM_APP+5,msgUndoProgress=WM_APP+6,msgRepair=WM_APP+7,msgValidated=WM_APP+8;constexpr UINT_PTR timerCountdown=2,timerUndoExpiry=3;
constexpr ULONG_PTR kFixTag=0x57465831; // "WFX1": WM_COPYDATA from Home carrying "--fix <id>" (UTF-16) to a window that is already open
constexpr const wchar_t*optionText=L"Also unhide hidden items in user folders";
constexpr const wchar_t*previewStatus=L"Preview: no changes are made";
struct Options{unsigned fix=0;bool preview=false;UINT dpi=0;std::wstring from;}; // from: the WayLog finding that opened WayFix (--from), linked to each repair finding // dpi: only the inert preview build honours --dpi, for screenshots
Options opts;
struct Monitor{std::wstring device,label;};
struct App{
 HWND window=nullptr,head=nullptr,sub=nullptr,list=nullptr,option=nullptr,option2=nullptr,text=nullptr,review=nullptr,run=nullptr,undo=nullptr,displayTitle=nullptr,countdown=nullptr,monitor=nullptr,presets[4]{},keep=nullptr,revertBtn=nullptr,card=nullptr,status=nullptr,find=nullptr,findLabel=nullptr,note=nullptr;
 std::vector<const Fix*> all,rows;std::set<unsigned> ticked;std::vector<Monitor> monitors; // all: every listed fix, sorted; rows: those Find shows; ticked: ids ticked, whether or not Find shows them
 std::vector<Fix> plan;std::wstring reviewText;unsigned planOptions=0;bool counted=false,counting=false,reviewed=false,loading=false,running=false,closeAfterRun=false;int countSeq=0,reviewSeq=0; // countSeq/reviewSeq: a count or review result counts only while it matches
 struct SessionEntry{journal::Entry change;std::shared_ptr<wayfix_undo::Run> run;};
 std::vector<SessionEntry> session;std::vector<fixes::Outcome> outcomes,lost;HANDLE thread=nullptr; // lost: outcomes whose message could not be posted
 size_t undoTotal=0,undoDone=0; // undoTotal also identifies the operation while the worker owns the session
 // Saved Undo (0.9.9): each Apply is one run in the store; History lists them and undoes an earlier one through `earlier`.
 HWND history=nullptr;wayfix_undo::Store undoStore;std::shared_ptr<wayfix_undo::Run> current;std::vector<std::wstring> mine; // mine: the runs this window applied
 std::wstring jobId;
 std::vector<journal::Entry> earlier;bool undoingEarlier=false,saveFailed=false,undoHistoryFailed=false,undoRestored=false,undoRestart=false;
 std::shared_ptr<wayfix_undo::Run> earlierRun;
 std::wstring validationFailure;
 int repairPhase=-1,repairPermille=0; // System File Repair progress: phase 0 DISM, 1 SFC; -1 not started
 fixes::display::Revert revert;int preset=-1;
 std::map<unsigned,fixes::Check> health;bool checking=false,checked=false;
 HWND banner=nullptr,detail=nullptr,overview=nullptr,overviewTitle=nullptr,recommend=nullptr;size_t nProblem=0,nWarn=0,nOk=0;bool holdText=false;std::wstring bannerText;int bannerTone=0; // nProblem/nWarn/nOk: Check this PC totals; holdText: the right panel shows review or run text, not the selected fix
 // one status banner under the header, count first // Check this PC: read once when the window opens
} app;
std::atomic<bool> cancelRun{false},cancelChecks{false};std::atomic<int> counters{0};std::mutex lostLock,sessionLock; // counters: unhide counts and review builds still running; sessionLock: the worker adds to app.session while a run is open
int rowOf(unsigned id){for(size_t i=0;i<app.rows.size();++i)if(app.rows[i]->id==id)return int(i);return -1;}
std::wstring windowText(HWND c){wchar_t b[256]{};GetWindowTextW(c,b,256);return b;}
void setStatus(const std::wstring&m){SetWindowTextW(app.status,(opts.preview?previewStatus+(m.empty()?std::wstring():L" - "+m):m).c_str());}
std::vector<const Fix*> checked(){std::vector<const Fix*> v;for(auto*f:app.all)if(app.ticked.count(f->id))v.push_back(f);return v;} // includes rows Find hides
bool on3287(){return app.ticked.count(3287)!=0;}
// Bitmask of 3287's chosen options: bit 0 unhide, bit 1 remove the rogue .com files. Only counts while 3287 itself is ticked.
unsigned optionsChosen(){return !on3287()?0u:(SendMessageW(app.option,BM_GETCHECK,0,0)==BST_CHECKED?1u:0u)|(SendMessageW(app.option2,BM_GETCHECK,0,0)==BST_CHECKED?2u:0u);}
bool canRun(){return !app.running&&!opts.preview&&app.reviewed&&!app.plan.empty();}
int currentMonitor(){const int s=int(SendMessageW(app.monitor,CB_GETCURSEL,0,0));return s>=0&&size_t(s)<app.monitors.size()?s:-1;}
void layout();
HWND displayMore=nullptr;bool displayOpen=false; // Screen resolution is rare, so its card opens on request
void syncDisplay(){const bool active=app.revert.active();std::vector<DEVMODEW> modes;DEVMODEW now{};bool haveNow=false;if(const int s=currentMonitor();s>=0){modes=fixes::display::listModes(app.monitors[size_t(s)].device);haveNow=FIX_SYS_DISPLAY_ENUM(app.monitors[size_t(s)].device,ENUM_CURRENT_SETTINGS,now);}
 for(int i=0;i<4;++i){const auto m=fixes::display::preset(2961+unsigned(i));const bool cur=(haveNow&&now.dmPelsWidth==m.width&&now.dmPelsHeight==m.height)||i==app.preset; /* the chosen one is the current size, or the one Home pointed at */if(cur)SetPropW(app.presets[i],L"WaymarkSelected",(HANDLE)1);else RemovePropW(app.presets[i],L"WaymarkSelected");InvalidateRect(app.presets[i],nullptr,FALSE);ShowWindow(app.presets[i],active?SW_HIDE:SW_SHOWNA);}
 for(int i=0;i<4;++i)EnableWindow(app.presets[i],!opts.preview&&!active&&!app.running&&fixes::display::supported(fixes::display::preset(2961+unsigned(i)),modes));
 EnableWindow(app.monitor,!active&&!app.running);ShowWindow(app.monitor,active?SW_HIDE:SW_SHOWNA);for(HWND c:{app.keep,app.revertBtn,app.countdown})ShowWindow(c,active?SW_SHOWNA:SW_HIDE);
 if(active||app.preset>=0)displayOpen=true; // a change waiting for Keep, or one Home pointed at, is always in view
 if(!displayOpen){for(HWND c:app.presets)ShowWindow(c,SW_HIDE);ShowWindow(app.monitor,SW_HIDE);}
 ShowWindow(app.displayTitle,displayOpen?SW_SHOWNA:SW_HIDE);layout();} // while a change is pending the countdown text takes the dropdown's place
void setBanner(int tone,const std::wstring&text){app.bannerTone=tone;app.bannerText=text;if(app.banner)InvalidateRect(app.banner,nullptr,FALSE);}
std::vector<unsigned> problemIds(){std::vector<unsigned> v;for(auto*f:app.all){auto it=app.health.find(f->id);if(it!=app.health.end()&&it->second.health==fixes::Health::Problem)v.push_back(f->id);}return v;}
const Fix* selectedFix(){const int r=ListView_GetNextItem(app.list,-1,LVNI_SELECTED);return r>=0&&size_t(r)<app.rows.size()?app.rows[size_t(r)]:nullptr;}
// The right panel shows the selected fix until a review or a run owns it; a tick change gives it back.
bool overviewShown=false;
void refreshPane(){
 if(!app.overview)return;
 const bool details=!app.running&&!app.holdText&&selectedFix()!=nullptr;
 const bool overview=!app.running&&!app.holdText&&!details&&overviewShown;
 const bool overviewWasVisible=(GetWindowLongPtrW(app.overview,GWL_STYLE)&WS_VISIBLE)!=0;
 ShowWindow(app.detail,details?SW_SHOWNA:SW_HIDE);
 ShowWindow(app.overview,overview?SW_SHOWNA:SW_HIDE);
 ShowWindow(app.overviewTitle,overview?SW_SHOWNA:SW_HIDE);
 if(!app.running)ShowWindow(app.text,details||overview?SW_HIDE:SW_SHOWNA);
 if(details)InvalidateRect(app.detail,nullptr,FALSE);
 if(overview!=overviewWasVisible)layout();
}
struct OverviewEntry{const Fix& fix;const fixes::Check& check;};
std::vector<OverviewEntry> overviewEntries(){
 std::vector<OverviewEntry> entries;
 for(auto* fix:app.all){
  const auto it=app.health.find(fix->id);
  if(it==app.health.end())continue;
  const auto& check=it->second;
  if(check.health==fixes::Health::Problem||check.health==fixes::Health::Warning)entries.push_back({*fix,check});
 }
 return entries;
}
const wchar_t* overviewHint(bool any){
 return any?L"Select a fix to see what it changes and how to undo it.":
            L"Nothing needs a fix. Select a fix marked Run if needed to see what it changes.";
}
int drawOverview(HDC dc,int width,int offset,bool paint){
 const auto entries=overviewEntries();
 const int left=ui::d(2),indent=left+ui::d(30),right=std::max(indent+1,width-ui::d(2));
 int y=ui::d(10)-offset;
 const int saved=SaveDC(dc);
 SetBkMode(dc,TRANSPARENT);
 const auto block=[&](const wchar_t* text,int x,HFONT font,COLORREF color,int minimum=0){
  if(!*text)return;
  constexpr UINT format=DT_LEFT|DT_WORDBREAK|DT_EDITCONTROL|DT_NOPREFIX;
  SelectObject(dc,font);
  RECT bounds{x,y,right,y};
  DrawTextW(dc,text,-1,&bounds,format|DT_CALCRECT);
  if(paint){
   bounds.right=right;
   SetTextColor(dc,color);
   DrawTextW(dc,text,-1,&bounds,format);
  }
  y+=std::max(minimum,int(bounds.bottom-bounds.top));
 };
 for(const auto& entry:entries){
  if(paint){
   const int level=entry.check.health==fixes::Health::Problem?3:2;
   COLORREF tint,color;ui::tone(level,tint,color);
   ui::glyph(dc,RECT{left,y,left+ui::d(22),y+ui::d(22)},ui::toneGlyph(level),color,14);
  }
  block(entry.fix.name,indent,ui::strong,ui::ink,ui::d(22));
  block(entry.check.why.c_str(),indent,ui::captionFont,ui::muted);
  y+=ui::d(10);
 }
 if(!entries.empty())y+=ui::d(4);
 block(overviewHint(!entries.empty()),left,ui::body,ui::muted);
 RestoreDC(dc,saved);
 return y+offset+ui::d(4);
}
void sizeOverview(){
 RECT outer{},client{};
 GetWindowRect(app.overview,&outer);GetClientRect(app.overview,&client);
 HDC dc=GetDC(app.overview);
 const int width=outer.right-outer.left;
 int height=drawOverview(dc,width,0,false);
 if(height>client.bottom)height=drawOverview(dc,width-ui::scrollbarWidth(app.overview),0,false);
 ReleaseDC(app.overview,dc);
 SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE,0,height-1,UINT(client.bottom)};
 SetScrollInfo(app.overview,SB_VERT,&info,TRUE);
 InvalidateRect(app.overview,nullptr,FALSE);
}
LRESULT CALLBACK overviewProc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
 const auto paint=[&](HDC dc){
  DRAWITEMSTRUCT item{};item.hDC=dc;GetClientRect(w,&item.rcItem);
  ui::buffered(&item,[&](DRAWITEMSTRUCT* target){
   HDC surface=target->hDC;RECT rect=target->rcItem;
   FillRect(surface,&rect,ui::paper);
   drawOverview(surface,rect.right,GetScrollPos(w,SB_VERT),true);
   if(GetFocus()==w){SetTextColor(surface,ui::ink);SetBkColor(surface,ui::white);DrawFocusRect(surface,&rect);}
  });
 };
 switch(msg){
 case WM_PAINT:{PAINTSTRUCT ps{};HDC dc=BeginPaint(w,&ps);paint(dc);EndPaint(w,&ps);return 0;}
 case WM_PRINTCLIENT:paint(reinterpret_cast<HDC>(wp));return 0;
 case WM_ERASEBKGND:return 1;
 case WM_SETFOCUS:case WM_KILLFOCUS:InvalidateRect(w,nullptr,FALSE);break;
 case WM_LBUTTONDOWN:SetFocus(w);return 0;
 case WM_GETDLGCODE:return DLGC_WANTARROWS;
 case WM_KEYDOWN:{
  UINT command;
  switch(wp){
  case VK_UP:command=SB_LINEUP;break;
  case VK_DOWN:command=SB_LINEDOWN;break;
  case VK_PRIOR:command=SB_PAGEUP;break;
  case VK_NEXT:command=SB_PAGEDOWN;break;
  case VK_HOME:command=SB_TOP;break;
  case VK_END:command=SB_BOTTOM;break;
  default:return DefSubclassProc(w,msg,wp,lp);
  }
  return SendMessageW(w,WM_VSCROLL,command,0);
 }
 case WM_VSCROLL:case WM_MOUSEWHEEL:{
  SCROLLINFO info{sizeof(info),SIF_ALL};
  if(!GetScrollInfo(w,SB_VERT,&info))return 0;
  const int line=ui::d(18),page=std::max(line,int(info.nPage)-line);
  const int before=info.nPos;
  if(msg==WM_MOUSEWHEEL){
   UINT lines=3;SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);
   const int step=lines==WHEEL_PAGESCROLL?page:std::min<int>(lines,page/line)*line;
   info.nPos-=MulDiv(GET_WHEEL_DELTA_WPARAM(wp),step,WHEEL_DELTA);
  }else switch(LOWORD(wp)){
   case SB_LINEUP:info.nPos-=line;break;
   case SB_LINEDOWN:info.nPos+=line;break;
   case SB_PAGEUP:info.nPos-=page;break;
   case SB_PAGEDOWN:info.nPos+=page;break;
   case SB_TOP:info.nPos=info.nMin;break;
   case SB_BOTTOM:info.nPos=info.nMax;break;
   case SB_THUMBTRACK:case SB_THUMBPOSITION:info.nPos=info.nTrackPos;break;
   default:return 0;
  }
  info.fMask=SIF_POS;
  if(SetScrollInfo(w,SB_VERT,&info,TRUE)!=before)InvalidateRect(w,nullptr,FALSE);
  return 0;
 }
 case WM_NCDESTROY:RemoveWindowSubclass(w,overviewProc,1);break;
 }
 return DefSubclassProc(w,msg,wp,lp);
}
void updateOverview(){
 const auto entries=overviewEntries();
 std::wstring text;
 // The native static exposes the full explanation and the icon's meaning to accessibility clients.
 for(const auto& entry:entries){
  text+=std::wstring(entry.fix.name)+(entry.check.health==fixes::Health::Problem?L" (Problem found)":L" (Worth a look)")+
        L"\r\n"+entry.check.why+L"\r\n\r\n";
 }
 text+=overviewHint(!entries.empty());
 SetWindowTextW(app.overview,text.c_str());
 sizeOverview();
 SendMessageW(app.overview,WM_VSCROLL,SB_TOP,0);
}
bool sessionCanUndo(const App::SessionEntry& e,std::uint64_t now){
 return !e.change.undone&&e.change.kind!=journal::Permanent&&
  (!e.run||((app.running&&!app.undoTotal||fixes::offline::matches(*e.run))&&wayfix_undo::withinUndoLimit(*e.run,now)));
}
bool undoPending();
void syncUndo(){
 const bool enabled=!app.running&&!opts.preview&&undoPending();
 EnableWindow(app.undo,enabled);
 if(enabled)SetTimer(app.window,timerUndoExpiry,1000,nullptr);else KillTimer(app.window,timerUndoExpiry);
}
void sync(){const bool idle=!app.running;{const size_t n=problemIds().size();SetWindowTextW(app.recommend,n?(L"Fix recommended ("+std::to_wstring(n)+L")").c_str():L"Fix recommended");EnableWindow(app.recommend,idle&&app.checked&&n>0);if(n&&app.checked&&app.ticked.empty())SetPropW(app.recommend,L"WaymarkPrimary",(HANDLE)1);else RemovePropW(app.recommend,L"WaymarkPrimary");InvalidateRect(app.recommend,nullptr,FALSE);}{const size_t n=app.reviewed?app.plan.size():app.ticked.size();SetWindowTextW(app.run,n?(L"Run "+std::to_wstring(n)+(n==1?L" fix":L" fixes")).c_str():L"Run");}EnableWindow(app.review,idle);EnableWindow(app.run,canRun());
 {const bool runStep=app.running||canRun();const size_t n=app.ticked.size();const HWND leaving=runStep?app.review:app.run,arriving=runStep?app.run:app.review;const bool hadFocus=GetFocus()==leaving;ShowWindow(app.run,runStep?SW_SHOWNA:SW_HIDE);ShowWindow(app.review,runStep?SW_HIDE:SW_SHOWNA);if(hadFocus&&IsWindowEnabled(arriving))SetFocus(arriving); // a hidden button cannot keep the keyboard
  
  SetWindowTextW(app.review,n?(L"Review "+std::to_wstring(n)+(n==1?L" fix":L" fixes")).c_str():L"Review changes");
  if(n)SetPropW(app.review,L"WaymarkPrimary",(HANDLE)1);else RemovePropW(app.review,L"WaymarkPrimary");InvalidateRect(app.review,nullptr,FALSE);}syncUndo();EnableWindow(app.history,idle);EnableWindow(app.list,idle);
 for(HWND c:{app.option,app.option2})EnableWindow(c,idle&&on3287());}
// The Undo cell of 3287 follows the chosen options: only option 2 (remove the rogue .com files) makes it permanent.
void refreshUndoCell(){const int r=rowOf(3287);if(r>=0)ListView_SetItemText(app.list,r,2,const_cast<wchar_t*>(fixes::undoable(*app.rows[size_t(r)],optionsChosen())?L"Undo":L"No undo"));}
// Option 1 of 3287: how many files it would unhide. Counted on a worker thread on first selection (and after a run), never at window start.
void invalidateCount(){++app.countSeq;app.counted=app.counting=false;}
DWORD WINAPI counter(void*p){std::unique_ptr<std::pair<HWND,WPARAM>> job(static_cast<std::pair<HWND,WPARAM>*>(p));size_t n=0;
 for(auto&f:fixes::catalog())if(f.id==3287)for(auto&s:f.steps)if(s.kind==fixes::StepKind::FileAttributes&&s.option==1)n+=fixes::affectedCount(s);
 PostMessageW(job->first,msgCount,job->second,LPARAM(n));--counters;return 0;}
// Check this PC: reads every fix once, off the UI thread, and changes nothing.
DWORD WINAPI checker(void*p){auto*r=new std::map<unsigned,fixes::Check>;for(auto&f:fixes::catalog())if(!cancelChecks&&(!f.steps.empty()||fixes::scanned(f.id)))(*r)[f.id]=fixes::checkFix(f);
 if(cancelChecks||!PostMessageW(static_cast<HWND>(p),msgCheck,0,reinterpret_cast<LPARAM>(r)))delete r;--counters;return 0;}
bool autoCheck=true; // the UI fixture turns it off so other tests start from an unchecked list
void startCheck(){app.checking=true;++counters;HANDLE h=CreateThread(nullptr,0,checker,app.window,0,nullptr);if(h)CloseHandle(h);else{--counters;app.checking=false;}}
void countFiles(){invalidateCount();app.counting=true;SetWindowTextW(app.option,L"Counting files...");++counters;
 auto*job=new std::pair<HWND,WPARAM>(app.window,WPARAM(app.countSeq));HANDLE h=CreateThread(nullptr,0,counter,job,0,nullptr);
 if(h)CloseHandle(h);else{delete job;--counters;app.counting=false;SetWindowTextW(app.option,optionText);}}
void ensureCount(){if(!app.running&&on3287()&&!app.counted&&!app.counting)countFiles();}
void recount(){invalidateCount();if(on3287())countFiles();}
// Ignored while a run owns the plan; unticking 3287 clears its option boxes and drops any count still pending.
void layout();bool optionsShown=true;
const std::pair<wchar_t,COLORREF> catStyle[]={{wchar_t(0xE774),RGB(0,103,192)},{wchar_t(0xE895),RGB(196,89,17)},{wchar_t(0xE7E8),RGB(150,64,64)},{wchar_t(0xE8B7),RGB(0,128,128)},{wchar_t(0xE9F5),RGB(96,108,122)},{wchar_t(0xE749),RGB(46,125,50)},{wchar_t(0xE789),RGB(126,87,194)}}; /* one per Category, Ads included */
void groupIcons(){grouped::icons(app.list,{catStyle[0],catStyle[1],catStyle[2],catStyle[3],catStyle[4],catStyle[5],catStyle[6]});} // one per category, in the same order
void selectionChanged(){if(app.loading||app.running)return;
 ++app.reviewSeq; // a review still being built no longer applies
 if(!on3287()){for(HWND c:{app.option,app.option2}){SendMessageW(c,BM_SETCHECK,BST_UNCHECKED,0);InvalidateRect(c,nullptr,FALSE);}if(app.counted||app.counting){invalidateCount();SetWindowTextW(app.option,optionText);}}
 app.reviewed=false;app.holdText=false;app.plan.clear();overviewShown=false;SetWindowTextW(app.text,L"The selection changed. Choose Review to see exactly what will change.");refreshUndoCell();sync();refreshPane();layout();} // the two options take room only while the fix they belong to is ticked
void preselect(unsigned id);void fillList();
bool listed(unsigned id){for(auto*f:app.all)if(f->id==id)return true;return false;}
// Home's "--fix <id>" for a window that is already open: tick that fix as well (the old review no longer applies). Ignored while a run owns the plan.
bool selectFix(std::wstring t){while(!t.empty()&&!t.back())t.pop_back();
 if(app.running||t.size()<7||t.size()>12||t.compare(0,6,L"--fix ")!=0||t.find_first_not_of(L"0123456789",6)!=std::wstring::npos)return false;
 const unsigned id=wcstoul(t.c_str()+6,nullptr,10);if(!listed(id)&&!(id>=2961&&id<=2964))return false;
 preselect(id);if(listed(id)){selectionChanged();ensureCount();}return true;}
void selectPreset(int i){app.preset=i;for(int k=0;k<4;++k){if(k==i)SetPropW(app.presets[k],L"WaymarkSelected",(HANDLE)1);else RemovePropW(app.presets[k],L"WaymarkSelected");InvalidateRect(app.presets[k],nullptr,FALSE);}}
// A fix Find is hiding is shown again first, so Home's "--fix" always lands on a visible row.
void preselect(unsigned id){if(listed(id)){if(rowOf(id)<0){app.loading=true;SetWindowTextW(app.find,L"");app.loading=false;fillList();}
  const int r=rowOf(id);app.ticked.insert(id);app.loading=true;ListView_SetCheckState(app.list,r,TRUE);ListView_SetItemState(app.list,r,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);ListView_EnsureVisible(app.list,r,FALSE);app.loading=false;}
 else if(id>=2961&&id<=2964)selectPreset(int(id-2961));}
std::wstring lowered(std::wstring s){for(auto&c:s)c=wchar_t(towlower(c));return s;}
// Rows are sorted once (by category, then by name). A fix with no steps is a display preset with its own button, except 9006, whose steps come from a scan.
// Status column: what Check this PC found. Problems are suggested (ticked); warnings are worth a look; resets with nothing to read run only if needed.
inline const wchar_t* statusText(unsigned id){if(app.checking)return L"Checking...";auto it=app.health.find(id);if(!app.checked||it==app.health.end())return L"Not checked";
 switch(it->second.health){case fixes::Health::Problem:return L"Problem found";case fixes::Health::Warning:return L"Worth a look";case fixes::Health::Healthy:return L"OK";default:return it->second.why.rfind(L"Could not check",0)==0?L"Could not check":L"Run if needed";}}
inline int toneOf(unsigned id){auto it=app.health.find(id);if(!app.checked||it==app.health.end())return -1;switch(it->second.health){case fixes::Health::Problem:return 3;case fixes::Health::Warning:return 2;case fixes::Health::Healthy:return 1;default:return -2;}} // Run if needed: quiet, not a pill
inline int statusLevel(int row){return row<0||size_t(row)>=app.rows.size()?-1:toneOf(app.rows[size_t(row)]->id);}
// People find a fix by what it repairs: the category is the list group and sets the order.
enum Category{Network,Update,Startup,Files,Services,Printing,Ads,CategoryCount};
static_assert(sizeof(catStyle)/sizeof(catStyle[0])==CategoryCount,"one category icon per Category");
inline int category(unsigned id){switch(id){case 3393:case 9008:case 9014:case 9015:case 9016:case 9028:case 9029:case 9030:case 9031:case 9032:return Network;case 9001:case 9002:case 9003:case fixes::kSystemFileRepair:case 9024:case 9025:case fixes::kHijackFix:case fixes::kGroupPolicyFix:case 9045:return Update;case 9021:case fixes::kSafeModeFix:case fixes::kCheckDiskFix:case 9027:case fixes::kProfileFix:case fixes::kCrashDumpFix:case 9040:return Startup;case 3287:case 3289:case 9034:case 9035:case 9036:case 9037:return Files;case 9012:return Printing;case 9019:return Ads;default:return Services;}}
inline const wchar_t* categoryName(int c){static const wchar_t* n[]={L"Network",L"Windows Update and security",L"Startup and recovery",L"Files, apps and associations",L"Services and drivers",L"Printing",L"Ads and suggestions"};return n[std::clamp(c,0,CategoryCount-1)];}
void sortAll(){if(!app.all.empty())return;auto rank=[](const Fix&f){return category(f.id);};
 for(auto&f:fixes::catalog())if(fixes::offered(f))app.all.push_back(&f);
 std::stable_sort(app.all.begin(),app.all.end(),[&](const Fix*a,const Fix*b){return rank(*a)!=rank(*b)?rank(*a)<rank(*b):_wcsicmp(a->name,b->name)<0;});}
// Find matches the name or the summary, ignoring case. Ticks live in app.ticked, so rows Find hides stay ticked and Review still includes them.
// Rows are titled with the fix's own name; the problem it solves is shown under "Use it when" and is searchable. Empty when the name already says it.
const wchar_t* symptom(const Fix& f){switch(f.id){
 case 3289:return L"Programs won't open.";case 3287:return L"Files or folders are hidden.";case 3391:return L"Windows services won't start.";
 case 3393:return L"Network services won't start.";case 9001:return L"Websites or Windows Update show certificate errors.";case 9002:return L"Windows Update fails.";
 case 9003:return L"Windows Update still fails after the Windows Update Fix.";case 9006:return L"A drive or device is missing.";case 9008:return L"Some websites won't open.";
 case 9012:return L"Printing is stuck.";case 9014:case 9015:return L"There is no internet connection.";
 case 9016:return L"There is no internet connection, and resetting TCP/IP or Winsock alone did not help.";case 9017:return L"Programs won't install.";
 case 9021:return L"A problem comes back after Shut down, but Restart fixes it.";case fixes::kSafeModeFix:return L"Windows starts in Safe Mode every time.";
 case fixes::kCheckDiskFix:return L"Files on the Windows drive are damaged, or Windows reports file system errors.";case 9024:return L"Task Manager, Registry Editor or the Command Prompt says it was disabled by your administrator.";
 case 9025:return L"Microsoft Defender is off and its settings are greyed out.";case fixes::kHijackFix:return L"A program (often Task Manager or a security tool) won't open, or something else opens instead.";
 case 9027:return L"After sign-in the screen stays black, or something other than the desktop starts.";
 case 9028:return L"Websites won't open, or the browser says the proxy server isn't responding.";case 9029:return L"The network icon says No internet though websites open, or a moved website won't open.";
 case 9030:return L"Programs can't connect after firewall changes, or Windows Firewall is off.";case 9031:return L"Windows Update or Store downloads stay stuck at 0%.";
 case 9032:return L"Windows Update downloads fail, or Delivery Optimization fills the drive.";
 case 9033:return L"Programs or Windows tools report WMI errors, or System Information shows nothing.";case 9034:return L"The Microsoft Store won't open, or its downloads stall.";
 case 9035:return L"Start, Settings or built-in apps won't open, or close at once.";case 9036:return L"Windows search finds nothing, or misses files.";
 case 9037:return L"Icons or thumbnails are blank or wrong.";case fixes::kProfileFix:return L"Windows says you are signed in with a temporary profile.";
 case 9039:return L"The clock is wrong, or won't sync.";case fixes::kCrashDumpFix:return L"A blue screen leaves no crash dump to investigate.";
 case 9040:return L"Windows warns of low virtual memory, or crashes leave no memory dump.";
 case fixes::kGroupPolicyFix:return L"Settings say they are managed by your organization on a PC that isn't.";
 case fixes::kGhostFix:return L"A device or COM port number is taken by a device that is no longer connected, or Device Manager lists old devices.";
 case 9043:return L"Bluetooth won't turn on, or devices won't pair or connect.";case 9044:return L"There is no sound, or the sound icon shows a red cross.";
 case 9045:return L"The camera or microphone doesn't work in any app, or its settings are greyed out.";}
 return L"";}
void fillList(){sortAll();wchar_t q[257]{};GetWindowTextW(app.find,q,257);std::wstring needle=lowered(q);needle.erase(0,needle.find_first_not_of(L" \t"));needle.erase(needle.find_last_not_of(L" \t")+1);
 const unsigned keepId=selectedFix()?selectedFix()->id:0;app.loading=true;bool closed[CategoryCount]{};for(int c=0;c<CategoryCount;++c)closed[c]=grouped::collapsed(app.list,c);SendMessageW(app.list,WM_SETREDRAW,FALSE,0);ListView_DeleteAllItems(app.list);ListView_RemoveAllGroups(app.list);app.rows.clear();size_t hidden=0;size_t inCategory[CategoryCount]{},flagged[CategoryCount]{};
 for(auto*pf:app.all){auto&f=*pf;if(!needle.empty()&&lowered(f.name).find(needle)==std::wstring::npos&&lowered(symptom(f)).find(needle)==std::wstring::npos&&lowered(f.summary).find(needle)==std::wstring::npos){hidden+=app.ticked.count(f.id);continue;}
  const int cat=category(f.id);if(toneOf(f.id)>=2)++flagged[cat];if(!inCategory[cat]++)grouped::add(app.list,cat,categoryName(cat),closed[cat],cat);
  LVITEMW it{};it.mask=LVIF_TEXT|LVIF_GROUPID;it.iGroupId=cat;it.iItem=int(app.rows.size());it.pszText=const_cast<wchar_t*>(f.name);const int at=ListView_InsertItem(app.list,&it);app.rows.push_back(&f);
  ListView_SetItemText(app.list,at,1,const_cast<wchar_t*>(statusText(f.id)));ListView_SetItemText(app.list,at,2,const_cast<wchar_t*>(fixes::undoable(f)?L"Undo":L"No undo"));
  if(app.ticked.count(f.id))ListView_SetCheckState(app.list,at,TRUE);}
 for(int c=0;c<CategoryCount;++c)if(inCategory[c]){LVGROUP g{};g.cbSize=sizeof(g);g.mask=LVGF_HEADER;std::wstring h=grouped::header(categoryName(c),inCategory[c],flagged[c]);g.pszHeader=h.data();ListView_SetGroupInfo(app.list,c,&g);}
 app.loading=false;SendMessageW(app.list,WM_SETREDRAW,TRUE,0);if(keepId){const int r=rowOf(keepId);if(r>=0)ListView_SetItemState(app.list,r,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);} /* the selected fix stays selected across a refresh */InvalidateRect(app.list,nullptr,TRUE);refreshUndoCell();refreshPane();
 std::wstring n=app.rows.empty()?L"No fix matches. Clear Find to see the full list.":std::to_wstring(app.rows.size())+(app.rows.size()==1?L" fix shown.":L" fixes shown.");
 if(hidden)n+=L" "+std::to_wstring(hidden)+(hidden==1?L" ticked fix is hidden by Find and still counts in Review.":L" ticked fixes are hidden by Find and still count in Review.");SetWindowTextW(app.note,n.c_str());}
std::wstring monitorLabel(const std::wstring&device,size_t index,size_t total){DEVMODEW cur{};std::wstring label=L"Display "+std::to_wstring(total>1?index+1:1);if(FIX_SYS_DISPLAY_ENUM(device,ENUM_CURRENT_SETTINGS,cur))label+=L"  -  "+std::to_wstring(cur.dmPelsWidth)+L" x "+std::to_wstring(cur.dmPelsHeight);return label;}
void loadMonitors(){app.monitors.clear();SendMessageW(app.monitor,CB_RESETCONTENT,0,0);std::vector<std::wstring> names;
#ifdef WINDOWS_FIXES_INERT
 for(auto&m:fixes::fake::displayModes())names.push_back(m.first);
#else
 for(DWORD i=0;;++i){DISPLAY_DEVICEW d{};d.cb=sizeof(d);if(!EnumDisplayDevicesW(nullptr,i,&d,0))break;if(d.StateFlags&DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)names.push_back(d.DeviceName);}
#endif
 for(auto&n:names){app.monitors.push_back({n,monitorLabel(n,app.monitors.size(),names.size())});SendMessageW(app.monitor,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(app.monitors.back().label.c_str()));}
 SendMessageW(app.monitor,CB_SETCURSEL,app.monitors.empty()?-1:0,0);}
// The closed box names the current size; it is read again after a display change so it never shows the old one.
void relabelMonitors(){const int keep=currentMonitor();for(size_t i=0;i<app.monitors.size();++i){app.monitors[i].label=monitorLabel(app.monitors[i].device,i,app.monitors.size());SendMessageW(app.monitor,CB_DELETESTRING,i,0);SendMessageW(app.monitor,CB_INSERTSTRING,i,reinterpret_cast<LPARAM>(app.monitors[i].label.c_str()));}SendMessageW(app.monitor,CB_SETCURSEL,keep,0);}
// Every question is a TaskDialog; the safe choice (Cancel / Keep running) is the default and Esc.
int ask(const wchar_t*instruction,const wchar_t*content,const std::wstring&expanded,TASKDIALOG_BUTTON yes,const wchar_t*no){return ui::ask(app.window,L"WayFix",instruction,content,expanded,yes,no);}
size_t sessionUndoCount(){
 std::lock_guard<std::mutex> g(sessionLock);
 const auto now=job_findings::detail::nowMs();
 return size_t(std::count_if(app.session.begin(),app.session.end(),[now](const auto& e){return sessionCanUndo(e,now);}));
}
bool undoPending(){return sessionUndoCount()>0;}
// Closing loses Undo only when this window's run could not be saved (no usable Local AppData, or the save failed).
bool undoLostOnClose(){return app.undoStore.sessionOnly()||app.saveFailed;}
bool confirmClose(){std::wstring content=L"The fix that is running finishes first, later fixes do not start, and changes already made stay in place. Choose Keep running to let it finish and see the result.";
 if(undoPending())content+=undoLostOnClose()?L" Undo all is not possible after closing.":L" They can still be undone from History.";
 return ask(L"Stop WayFix and close?",content.c_str(),L"",{kStop,L"Stop after the current fix and close"},L"Keep running")==kStop;}

// The review text walks folders (the 3287 file listing), so a worker builds it from a copy of the plan and posts it back as a heap wstring
// that the window deletes; msgReview carries the reviewSeq it was asked for, and a stale result is dropped.
// 9006 has no fixed steps: the same worker scans the registry for it (never the UI thread) and hands the steps back with the text, so Run uses what Review showed.
struct ReviewJob{HWND window;WPARAM seq;std::vector<Fix> plan;std::vector<std::wstring> idle;unsigned options;std::vector<std::wstring> merged,ghosts;};
struct ReviewResult{std::wstring text;std::map<unsigned,std::vector<fixes::Step>> scans;}; // scans: the steps each scanned fix found
DWORD WINAPI reviewer(void*p){std::unique_ptr<ReviewJob> j(static_cast<ReviewJob*>(p));auto*r=new ReviewResult;
 for(auto&f:j->plan)if(!cancelChecks&&fixes::scanned(f.id)){
  f.steps=fixes::scan(f.id,&f.scanNotice,&j->ghosts);r->scans[f.id]=f.steps;}
 if(cancelChecks){delete r;--counters;return 0;}
 std::vector<const Fix*> chosen;for(auto&f:j->plan)chosen.push_back(&f);
 r->text=fixes::review(chosen,j->options);
 for(auto&n:j->idle)r->text+=n+L"\r\n  Nothing to change. Tick one of the options under the list to include it.\r\n\r\n";
 for(auto&n:j->merged)r->text+=n+L"\r\n";
 std::wstring restart;for(auto&f:j->plan)if(f.restartNeeded&&!f.steps.empty())restart+=(restart.empty()?L"":L", ")+std::wstring(f.name);
 if(!restart.empty())r->text+=L"Restart needed after: "+restart+L"\r\n";
 if(r->text.empty())r->text=L"Tick at least one fix, then choose Review.";
 if(cancelChecks||!PostMessageW(j->window,msgReview,j->seq,reinterpret_cast<LPARAM>(r)))delete r;--counters;return 0;}
// System File Repair runs on this Windows; in Waymark PE on an installed Windows the technician picks, always from Windows
// media. False when it cannot run (the status line says why, or the technician cancelled).
// Ghost Device Cleanup: the technician ticks which disconnected devices go; none is ticked at first.
// A test sets ghostPicker (the modal loop would block it).
static std::function<bool(const std::vector<fixes::Ghost>&,std::vector<std::wstring>&)> ghostPicker;
struct GhostDialog{const std::vector<fixes::Ghost>*all=nullptr;std::vector<std::wstring>*ids=nullptr;HWND list=nullptr,ok=nullptr,cancel=nullptr,text=nullptr;bool done=false,chosen=false;};
static GhostDialog ghostDialog;
LRESULT CALLBACK ghostProc(HWND w,UINT msg,WPARAM wp,LPARAM lp){if(LRESULT painted=0;ui::paintSurface(w,msg,painted))return painted;auto&g=ghostDialog;
 switch(msg){
 case WM_CREATE:{SetPropW(w,L"WaymarkCanvas",(HANDLE)1);ui::surface(w);
  g.text=ui::canvasText(w,L"Tick the devices to remove. Each was connected before and is not now; Windows adds it again when it is connected.",1);ui::secondary(g.text);
  g.list=CreateWindowExW(0,WC_LISTVIEWW,L"Devices",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_SHOWSELALWAYS|LVS_NOSORTHEADER,0,0,1,1,w,(HMENU)(INT_PTR)2,nullptr,nullptr);
  ListView_SetExtendedListViewStyle(g.list,LVS_EX_CHECKBOXES|LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);SendMessageW(g.list,WM_SETFONT,(WPARAM)ui::body,TRUE);
  const wchar_t*heads[]={L"Device",L"Type"};for(int i=0;i<2;++i){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH;c.pszText=const_cast<wchar_t*>(heads[i]);c.cx=ui::d(i?150:400);ListView_InsertColumn(g.list,i,&c);}
  for(size_t i=0;i<g.all->size();++i){const auto&d=(*g.all)[i];LVITEMW it{};it.mask=LVIF_TEXT;it.iItem=int(i);it.pszText=const_cast<wchar_t*>(d.name.c_str());ListView_InsertItem(g.list,&it);ListView_SetItemText(g.list,int(i),1,const_cast<wchar_t*>(d.cls.c_str()));}
  ui::polishList(g.list);g.ok=ui::button(w,L"Remove ticked",IDOK,true);g.cancel=ui::button(w,L"Cancel",IDCANCEL);return 0;}
 case WM_SIZE:{RECT r;GetClientRect(w,&r);const int m=ui::d(20),bh=ui::d(36),bw=ui::d(150),top=m+ui::d(52);
  MoveWindow(g.text,m,m,r.right-2*m,ui::d(44),TRUE);MoveWindow(g.list,m,top,r.right-2*m,std::max<int>(ui::d(60),r.bottom-top-bh-2*m),TRUE);
  MoveWindow(g.cancel,r.right-m-bw,r.bottom-m-bh,bw,bh,TRUE);MoveWindow(g.ok,r.right-m-2*bw-ui::d(10),r.bottom-m-bh,bw,bh,TRUE);return 0;}
 case WM_CTLCOLORSTATIC:return ui::color(reinterpret_cast<HDC>(wp),reinterpret_cast<HWND>(lp));
 case WM_DRAWITEM:if(ui::drawButton(lp))return TRUE;break;
 case WM_NOTIFY:{if(LRESULT drawn=0;ui::customDraw(lp,drawn))return drawn;break;}
 case WM_COMMAND:if(LOWORD(wp)==IDOK){g.ids->clear();for(int i=0;i<ListView_GetItemCount(g.list);++i)if(ListView_GetCheckState(g.list,i))g.ids->push_back((*g.all)[size_t(i)].id);g.chosen=true;g.done=true;}
  else if(LOWORD(wp)==IDCANCEL)g.done=true;return 0;
 case WM_CLOSE:g.done=true;return 0;}
 return DefWindowProcW(w,msg,wp,lp);}
static bool pickGhosts(const std::vector<fixes::Ghost>&all,std::vector<std::wstring>&ids){
 WNDCLASSW c{};c.hInstance=GetModuleHandleW(nullptr);c.lpfnWndProc=ghostProc;c.lpszClassName=L"WaymarkWayFixDevices";c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.hIcon=LoadIconW(c.hInstance,MAKEINTRESOURCEW(1));
 if(!RegisterClassW(&c)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
 ghostDialog=GhostDialog{};ghostDialog.all=&all;ghostDialog.ids=&ids;RECT p{};GetWindowRect(app.window,&p);const int W=ui::d(660),H=ui::d(520);
 HWND w=CreateWindowExW(WS_EX_DLGMODALFRAME,c.lpszClassName,L"WayFix - Ghost Device Cleanup",WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_CLIPCHILDREN,p.left+(p.right-p.left-W)/2,p.top+(p.bottom-p.top-H)/2,W,H,app.window,nullptr,c.hInstance,nullptr);
 if(!w)return false;EnableWindow(app.window,FALSE);ShowWindow(w,SW_SHOW);
 MSG m{};bool quit=false;while(!ghostDialog.done){if(GetMessageW(&m,nullptr,0,0)<=0){quit=true;break;}if(!IsDialogMessageW(w,&m)){TranslateMessage(&m);DispatchMessageW(&m);}}
 EnableWindow(app.window,TRUE);DestroyWindow(w);SetForegroundWindow(app.window);if(quit)PostQuitMessage(int(m.wParam));return ghostDialog.chosen&&!quit;}
bool prepareGhosts(){fixes::ghostPicks().clear();const auto all=checked();if(std::none_of(all.begin(),all.end(),[](const Fix*f){return f->id==fixes::kGhostFix;}))return true;
 auto found=FIX_SYS_GHOSTS();if(found.empty())return true; // Review then says nothing is ticked
 std::sort(found.begin(),found.end(),[](const fixes::Ghost&a,const fixes::Ghost&b){const int c=_wcsicmp(a.cls.c_str(),b.cls.c_str());return c?c<0:_wcsicmp(a.name.c_str(),b.name.c_str())<0;});
 std::vector<std::wstring> ids;if(!(ghostPicker?ghostPicker(found,ids):pickGhosts(found,ids)))return false;fixes::ghostPicks()=ids;return true;}
// Waymark PE: registry fixes repair an installed Windows through its hives. One found: it is used; several: the technician picks.
static std::wstring peSubtitle; // names the Windows being repaired, or why WayFix works on Waymark PE itself
void choosePeWindows(){if(!job_findings::detail::winPE())return;const auto found=FIX_SYS_INSTALLS();if(found.empty())return;size_t pick=0;
 if(found.size()>1){std::vector<TASKDIALOG_BUTTON> radios;for(size_t i=0;i<found.size();++i)radios.push_back({kRunRadio+int(i),found[i].c_str()});
  TASKDIALOG_BUTTON buttons[]={{kPickWindows,L"Repair this Windows"},{IDCANCEL,L"Not now"}};
  TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION;c.pszWindowTitle=L"WayFix";c.pszMainIcon=TD_INFORMATION_ICON;c.pszMainInstruction=L"Which Windows should WayFix repair?";
  c.pszContent=L"WayFix changes the registry of the Windows you choose. Fixes that need that Windows running are not offered here.";
  c.cButtons=2;c.pButtons=buttons;c.nDefaultButton=kPickWindows;c.cRadioButtons=UINT(radios.size());c.pRadioButtons=radios.data();c.nDefaultRadioButton=kRunRadio;
  int pressed=IDCANCEL,radio=kRunRadio;if(FAILED(ui::taskDialog(&c,&pressed,&radio,nullptr))||pressed!=kPickWindows)return;pick=size_t(radio-kRunRadio);if(pick>=found.size())return;}
 const DWORD e=fixes::offline::open(found[pick]);
 peSubtitle=e?L"The registry of "+found[pick]+L" could not be opened (Windows error "+std::to_wstring(e)+L"), so WayFix works on Waymark PE itself."
  :L"Repairs the Windows in "+found[pick]+L" from Waymark PE. Review each change first; Undo is available until Waymark PE restarts.";}
bool prepareRepair(){fixes::repair::target={};fixes::repair::useMedia=false;
 const auto all=checked();if(std::none_of(all.begin(),all.end(),[](const Fix*f){return f->id==fixes::kSystemFileRepair;})||!job_findings::detail::winPE())return true;
 const auto&chosen=fixes::offline::state();const auto found=chosen.on?std::vector<std::wstring>{chosen.windows}:FIX_SYS_INSTALLS(); // the Windows chosen at start is not asked again
 if(found.empty()){setStatus(L"System File Repair: no installed Windows was found on this PC's drives.");return false;}
 size_t pick=0;
 if(found.size()>1){
  std::vector<TASKDIALOG_BUTTON> radios;for(size_t i=0;i<found.size();++i)radios.push_back({kRunRadio+int(i),found[i].c_str()});
  TASKDIALOG_BUTTON buttons[]={{kPickWindows,L"Repair this Windows"},{IDCANCEL,L"Cancel"}};
  TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=app.window;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION;c.pszWindowTitle=L"WayFix";c.pszMainIcon=TD_INFORMATION_ICON;
  c.pszMainInstruction=L"Which Windows should be repaired?";c.pszContent=L"Waymark PE found more than one Windows. System File Repair works on the one you choose, with Windows media of the same version.";
  c.cButtons=2;c.pButtons=buttons;c.nDefaultButton=kPickWindows;c.cRadioButtons=UINT(radios.size());c.pRadioButtons=radios.data();c.nDefaultRadioButton=kRunRadio;
  int pressed=IDCANCEL,radio=kRunRadio;if(FAILED(ui::taskDialog(&c,&pressed,&radio,nullptr))||pressed!=kPickWindows)return false;
  pick=size_t(radio-kRunRadio);if(pick>=found.size())return false;}
 fixes::repair::target={true,found[pick].substr(0,3),found[pick]};fixes::repair::useMedia=true;return true;}
void showReview(){if(!prepareRepair()||!prepareGhosts())return;app.plan.clear();app.planOptions=optionsChosen();std::vector<std::wstring> idle,merged;
 // Reset network settings (9016) already runs every Reset TCP/IP only (9014) command: the two together run them once.
 const auto all=checked();const bool network=std::any_of(all.begin(),all.end(),[](const Fix*f){return f->id==9016;});
 const bool dumps=app.ticked.count(fixes::kCrashDumpFix)!=0;
 for(auto*f:all){
  if(dumps&&f->id==9040){merged.push_back(L"Page File Reset was left out. Review it separately to replace the current paging configuration.");continue;}
  if(network&&f->id==9014){merged.push_back(std::wstring(f->name)+L" is included in Reset network settings, so its commands run once.");continue;}Fix c=*f;c.steps.erase(std::remove_if(c.steps.begin(),c.steps.end(),[](const fixes::Step&s){return !fixes::runs(s,app.planOptions);}),c.steps.end());if(c.steps.empty()&&!fixes::scanned(c.id))idle.push_back(c.name);else app.plan.push_back(std::move(c));}
 app.reviewed=false;app.holdText=true;refreshPane();++app.reviewSeq;overviewShown=false;SetWindowTextW(app.text,L"Preparing the list...");sync();setStatus(L"Preparing the list...");
 auto*job=new ReviewJob{app.window,WPARAM(app.reviewSeq),app.plan,std::move(idle),app.planOptions,std::move(merged),fixes::ghostPicks()};++counters;
 HANDLE h=CreateThread(nullptr,0,reviewer,job,0,nullptr);if(h)CloseHandle(h);else{delete job;--counters;setStatus(L"Could not start Review. Try again.");}}
progress_card::Card runCard(){using namespace progress_card;Card c;
 if(app.undoTotal){
  c.title=L"Undoing changes";
  c.detail=std::to_wstring(app.undoDone)+L" of "+std::to_wstring(app.undoTotal)+L" entries processed";
  c.permille=int(app.undoDone*1000/app.undoTotal);
  return c;
 }
 const size_t total=app.plan.size(),done=app.outcomes.size();c.permille=total?int(done*1000/total):0;
 if(done<total)c.title=std::wstring(L"Applying ")+app.plan[done].name;c.detail=L"Fix "+std::to_wstring(std::min(done+1,total))+L" of "+std::to_wstring(total);
 if(done<total&&app.plan[done].id==fixes::kSystemFileRepair&&app.repairPhase>=0){ // DISM is the first half of the repair, SFC the second
  const int part=app.repairPhase*500+app.repairPermille/2;c.permille=int((done*1000+size_t(part))/total);
  c.detail=(app.repairPhase==0?L"DISM is repairing the component store: ":L"SFC is checking system files: ")+std::to_wstring(app.repairPermille/10)+L"%"+
   (app.repairPhase==0?L". Closing WayFix now stops before SFC.":L". WayFix waits for SFC to finish.");}
 for(size_t i=0;i<total;++i){Step s{app.plan[i].name,L"",i<done?(app.outcomes[i].ok?Done:Failed):i==done?Running:Queued};c.steps.push_back(s);}return c;}
void showCard(){SetWindowTextW(app.card,progress_card::summary(runCard()).c_str());InvalidateRect(app.card,nullptr,FALSE);}
// Hands one outcome to the window; if the message cannot be posted it is kept in app.lost for finishRun, so rows stay aligned.
void postOutcome(fixes::Outcome*o){const bool posted=
#ifdef WINDOWS_FIXES_TEST
  !failPost&&
#endif
  PostMessageW(app.window,msgFix,0,reinterpret_cast<LPARAM>(o))!=FALSE;
 if(!posted){{std::lock_guard<std::mutex> g(lostLock);app.lost.push_back(*o);}delete o;}}
DWORD WINAPI worker(void*){
 if(app.undoTotal){
  size_t completed=0,failed=0;
  for(size_t i=app.undoingEarlier?app.earlier.size():app.session.size();i-->0;){
   auto& entry=app.undoingEarlier?app.earlier[i]:app.session[i].change;
   if(entry.undone||entry.kind==journal::Permanent)continue;
   if(!app.undoingEarlier&&!sessionCanUndo(app.session[i],job_findings::detail::nowMs()))continue;
   const auto run=app.undoingEarlier?app.earlierRun:app.session[i].run;
   if(run)run->undoSaveFailed=false;
   failed=journal::undo(entry);
   if(!failed&&run)for(const auto& fix:run->fixes)if(fix.ran&&fix.id==fixes::kCrashDumpFix)app.undoRestart=true;
   app.undoRestored=app.undoRestored||!failed;
   app.undoHistoryFailed=run&&run->undoSaveFailed;
   PostMessageW(app.window,msgUndoProgress,++completed,0);
   // Earlier entries can touch the same setting. Retry this entry before changing older state.
   if(failed||app.undoHistoryFailed)break;
  }
  PostMessageW(app.window,msgDone,0,LPARAM(completed?failed:1));return 0;
 }
 // No additional checks are started while the operation owns the plan.
 // Wait for earlier readers before offline servicing can unload their hives.
 while(counters>0&&!cancelRun)Sleep(5);
 for(const auto& f:app.plan){
  if(cancelRun)break;
  if(!fixes::matchesReview(f)){
   app.validationFailure=std::wstring(f.name)+L": what Review found has changed. Choose Review changes again. Nothing was applied.";
   PostMessageW(app.window,msgDone,0,0);return 0;
  }
 }
 if(!cancelRun)PostMessageW(app.window,msgValidated,0,0);
 fixes::Saver saver{app.current,app.undoStore,app.jobId};saver.link=opts.fix;
 for(size_t i=0;i<app.plan.size();++i){
#ifdef WINDOWS_FIXES_TEST
  if(testGate)WaitForSingleObject(testGate,10000);
#endif
  if(cancelRun)break;std::vector<journal::Entry> done;auto*o=new fixes::Outcome(fixes::run(app.plan[i],done,app.planOptions,&saver));const bool ok=o->ok;
  {std::lock_guard<std::mutex> g(sessionLock);for(auto&e:done)app.session.push_back({std::move(e),app.current});} // the close question reads the session while this runs
  postOutcome(o);if(!ok)break;} // a failed fix stops the rest
 app.saveFailed=app.saveFailed||saver.failed; // read by finishRun after this thread ends
 PostMessageW(app.window,msgDone,0,0);return 0;}
void startOperation(){
 app.running=true;cancelRun=false;app.repairPhase=-1;app.validationFailure.clear();app.undoHistoryFailed=app.undoRestored=app.undoRestart=false;
 ShowWindow(app.text,SW_HIDE);refreshPane();ShowWindow(app.card,SW_SHOWNA);showCard();
 setStatus(app.undoTotal?L"Undoing changes. Please wait.":
  std::any_of(app.plan.begin(),app.plan.end(),[](const Fix& f){return fixes::scanned(f.id);})?
  L"Checking that the reviewed changes are still current...":L"Applying the fixes. Please wait.");
 sync();syncDisplay();
 app.thread=CreateThread(nullptr,0,worker,nullptr,0,nullptr);
 if(!app.thread){
  app.running=false;app.undoTotal=0;ShowWindow(app.card,SW_HIDE);refreshPane();
  setStatus(L"WayFix could not start. Try again.");sync();syncDisplay();
 }
}
void newRun();
void askRun(){if(!canRun())return;const size_t n=app.plan.size();const std::wstring head=L"Apply "+std::to_wstring(n)+(n==1?L" fix?":L" fixes?");
 const std::wstring content=std::wstring(L"Nothing changes until you choose Apply. Open the details to see every change.")+
  (job_findings::detail::winPE()?L" In Waymark PE, Undo works only until Windows restarts; the job log in History lists every change.":L"")+
  (std::any_of(app.plan.begin(),app.plan.end(),[](const Fix&f){return fixes::perAccount(f);})?(fixes::otherAccount().empty()?std::wstring():L" "+fixes::otherAccount()):std::wstring())+
  (std::any_of(app.plan.begin(),app.plan.end(),[](const Fix&f){return f.policy;})&&FIX_SYS_DOMAIN()?
   L" This PC is in a domain: its administrators may set these policies on purpose, and Group Policy can put them back.":L"")+
  (std::any_of(app.plan.begin(),app.plan.end(),[](const Fix&f){return f.id==fixes::kSystemFileRepair;})?
   L" System File Repair cannot be undone and takes 15 to 60 minutes. Closing WayFix while DISM runs stops before SFC starts; once SFC starts, WayFix waits for it."+
   (fixes::repair::target.offline?L" It repairs "+fixes::repair::target.windows+L" with Windows media.":std::wstring()):L"");
 if(ask(head.c_str(),content.c_str(),app.reviewText,{kApply,L"Apply"},L"Cancel")==kApply&&canRun()){
  app.outcomes.clear();newRun();startOperation();}} // the dialog is modal but messages still arrive: a WM_COPYDATA can have cleared the plan meanwhile
// Runs System File Repair again with DISM taking its files from a mounted Windows ISO or USB stick.
void offerWindowsMedia(){
 if(ask(L"Use Windows media?",L"DISM could not download repair files. Mount a Windows ISO or insert a Windows USB stick of the same version, then choose Use media. WayFix finds the matching image on it.",L"",{kUseMedia,L"Use media"},L"Not now")!=kUseMedia||app.running)return;
 const auto&all=fixes::catalog();const auto f=std::find_if(all.begin(),all.end(),[](const Fix&x){return x.id==fixes::kSystemFileRepair;});if(f==all.end())return;
 fixes::repair::useMedia=true;app.plan={*f};app.outcomes.clear();newRun();startOperation();}
void finishRun(size_t undoFailures){if(app.thread){WaitForSingleObject(app.thread,5000);CloseHandle(app.thread);app.thread=nullptr;}app.running=false;
 if(app.undoTotal){
  const bool earlier=app.undoingEarlier;app.undoingEarlier=false;app.earlier.clear();app.earlierRun.reset();
  app.undoTotal=0;ShowWindow(app.card,SW_HIDE);refreshPane();recount();sync();syncDisplay();
  if(app.undoRestart){
   app.health.erase(fixes::kCrashDumpFix);fillList();
   setBanner(2,L"Crash dump settings changed. Restart Windows and check again.");
  }
  const std::wstring retry=earlier?L" The job log in History says why.":L" Choose Undo all to retry.";
  if(app.undoHistoryFailed){
   setStatus(app.undoRestored?
    L"Changes were put back, but History could not be updated. Undo stopped. Check the job log before continuing.":
    L"Undo stopped because History could not be updated. Check the affected settings before continuing.");
  }else setStatus(undoFailures==0?(app.undoRestart?L"Changes were put back. Restart Windows to finish.":L"Everything that could be undone has been put back."):
   undoFailures==1?L"One change could not be put back."+retry:
   std::to_wstring(undoFailures)+L" changes could not be put back."+retry);
  progress_card::flashIfAway(app.window);
  return;
 }
 if(!app.validationFailure.empty()){
  app.reviewed=false;app.plan.clear();ShowWindow(app.card,SW_HIDE);refreshPane();sync();syncDisplay();
  setStatus(app.validationFailure);return;
 }
 {std::lock_guard<std::mutex> g(lostLock);if(!app.lost.empty()){ // put outcomes whose message never arrived back in plan order
   for(auto&o:app.lost)app.outcomes.push_back(o);app.lost.clear();
   auto at=[](const fixes::Outcome&o){size_t i=0;while(i<app.plan.size()&&app.plan[i].id!=o.id)++i;return i;};
   std::stable_sort(app.outcomes.begin(),app.outcomes.end(),[&](const fixes::Outcome&a,const fixes::Outcome&b){return at(a)<at(b);});}}
 std::wstring t;bool failed=false,restart=false;for(size_t i=0;i<app.outcomes.size();++i){auto&o=app.outcomes[i];const std::wstring name=app.plan[i].name;
  if(o.incomplete){failed=true;t+=name+L": "+fixes::resultText(app.plan[i],o)+L"\r\n";}
  else if(o.ok&&o.id==fixes::kCrashDumpFix){
   t+=name+L"\r\n"+o.detail+L"\r\n";
   app.health[o.id]={fixes::Health::Warning,o.detail};
   fillList();setBanner(2,L"Small memory dumps are enabled. Restart Windows to finish.");
  }
  else if(o.ok){const bool r=app.plan[i].restartNeeded;restart=restart||r;t+=name+L": done, "+std::to_wstring(o.stepsRun)+(o.stepsRun==1?L" step":L" steps")+(r?L". Restart needed":L"")+(o.detail.empty()?L"":L". "+o.detail)+L"\r\n";}else{failed=true;const auto* meaning=(o.detail.empty()||o.error==ERROR_FILE_TOO_LARGE)?knowledge::wayFixError(o.error):nullptr;t+=name+L": stopped at \""+o.failedStep+L"\" ("+(o.detail.empty()?L"Windows error "+std::to_wstring(o.error):o.detail)+L")."+(meaning?L" "+std::wstring(meaning->meaning):L"")+L" Later steps did not run."+(app.plan[i].restartNeeded?L" Restart needed":L"")+L"\r\n";restart=restart||app.plan[i].restartNeeded;}
  for(auto&n:o.notes)t+=L"  "+n+L"\r\n";}
 if(app.outcomes.size()<app.plan.size())t+=L"\r\n"+std::to_wstring(app.plan.size()-app.outcomes.size())+L" fix(es) did not run.\r\n";
 if(restart)t+=L"\r\nRestart needed. Restart Windows to finish the changes above.\r\n";
 // DISM could not download its repair files: offer Windows media (decision 4, 11 Dec). Read before the plan is cleared.
 const bool offerMedia=!fixes::repair::useMedia&&!app.closeAfterRun&&std::any_of(app.outcomes.begin(),app.outcomes.end(),[](const fixes::Outcome&o){return o.id==fixes::kSystemFileRepair&&!o.ok&&!o.incomplete&&sfr::needsMedia(o.error);});
 app.plan.clear();app.reviewed=false;app.holdText=true;ShowWindow(app.card,SW_HIDE);ShowWindow(app.detail,SW_HIDE);ShowWindow(app.text,SW_SHOWNA);overviewShown=false;SetWindowTextW(app.text,t.c_str());recount();sync();syncDisplay();
 const bool undo=undoPending();
 setStatus((failed?(undo?L"A fix stopped. Undo all puts back the changes that can be reversed.":L"A fix stopped. None of its changes can be undone."):undo?L"Done. Undo all puts these changes back.":L"Done.")+
  std::wstring(undo&&app.saveFailed&&!app.undoStore.sessionOnly()?L" Undo could not be saved for later, so it works only while WayFix is open.":L""));
 if(!app.closeAfterRun)progress_card::flashIfAway(app.window);
 if(offerMedia)offerWindowsMedia();}
void undoAll(){if(opts.preview||app.running)return;
 if(!undoPending()){sync();return;}
 if(ask(L"Undo all changes?",L"This puts back changes WayFix made in this window within the last 30 days, newest first.",L"",{kUndoAll,L"Undo all"},L"Cancel")!=kUndoAll||app.running)return;
 app.undoTotal=sessionUndoCount();app.undoDone=0;
 if(app.undoTotal)startOperation();else{setStatus(L"No changes are still available to undo.");sync();}
}
// ---- Saved runs: History, earlier Undo and the job log ----
// The run Apply starts: the fixes in plan order, each with what Check this PC said about it.
void newRun(){app.jobId=job_findings::currentJob();auto r=std::make_shared<wayfix_undo::Run>();r->id=job_findings::detail::newId();r->createdMs=job_findings::detail::nowMs();r->pe=job_findings::detail::winPE()||fixes::offline::state().on;r->from=opts.from;
 if(r->pe)r->hiveIdentity=fixes::repair::target.offline&&!fixes::offline::state().on&&
  app.plan.size()==1&&app.plan.front().id==fixes::kSystemFileRepair?
  fixes::offline::installationIdentity(fixes::repair::target.windows):fixes::offline::currentIdentity();
 for(auto&f:app.plan){wayfix_undo::FixRun x;x.id=f.id;x.name=f.name;auto it=app.health.find(f.id);
  if(it!=app.health.end()&&(it->second.health==fixes::Health::Problem||it->second.health==fixes::Health::Warning))
   x.check=(it->second.health==fixes::Health::Problem?L"Problem found. ":L"Worth a look. ")+
    (f.id==fixes::kProfileFix?wayfix_undo::profileCheckText:it->second.why);
  r->fixes.push_back(std::move(x));}
 app.current=r;if(!r->id.empty()){app.mine.push_back(r->id);fixes::track(r,app.undoStore);}else app.saveFailed=true;}
// The preview shows two believable runs; nothing in them can be undone.
std::vector<std::shared_ptr<wayfix_undo::Run>> sampleRuns(){std::vector<std::shared_ptr<wayfix_undo::Run>> v;const auto now=job_findings::detail::nowMs();
 auto make=[&](std::uint64_t age,unsigned id,const wchar_t*name,const wchar_t*result,std::initializer_list<const wchar_t*> steps){auto r=std::make_shared<wayfix_undo::Run>();r->id=std::wstring(32,L'0');r->createdMs=now-age;
  wayfix_undo::FixRun f;f.id=id;f.name=name;f.ran=f.ok=true;f.result=result;r->fixes.push_back(f);
  for(auto*s:steps){auto c=std::make_shared<wayfix_undo::Change>();c->fix=id;c->kind=wayfix_undo::Kind::Registry;c->what=s;r->changes.push_back(c);}v.push_back(r);};
 make(2*3600*1000ull,9008,L"Hosts File Reset",L"done, 2 steps",{L"Copy C:\\Windows\\System32\\drivers\\etc\\hosts to hosts.waymark-backup",L"Write file C:\\Windows\\System32\\drivers\\etc\\hosts"});
 make(3*86400*1000ull,9002,L"Windows Update Fix",L"done, 6 steps. Restart needed",{L"Service wuauserv: start type Disabled -> Manual",L"Rename C:\\Windows\\SoftwareDistribution to SoftwareDistribution.old"});
 return v;}
bool copyText(const std::wstring&t){if(!OpenClipboard(app.window))return false;EmptyClipboard();bool ok=false;
 if(HGLOBAL g=GlobalAlloc(GMEM_MOVEABLE,(t.size()+1)*sizeof(wchar_t))){if(void*p=GlobalLock(g)){memcpy(p,t.c_str(),(t.size()+1)*sizeof(wchar_t));GlobalUnlock(g);ok=SetClipboardData(CF_UNICODETEXT,g)!=nullptr;}if(!ok)GlobalFree(g);}
 CloseClipboard();return ok;}
void saveLog(const wayfix_undo::Run&r){if(opts.preview){setStatus(L"No job log was saved.");return;}
 wchar_t path[32768]{};wcscpy_s(path,wayfix_undo::logFileName(r).c_str());
 OPENFILENAMEW o{sizeof(o)};o.hwndOwner=app.window;o.lpstrFile=path;o.nMaxFile=32768;o.lpstrFilter=L"Text file (*.txt)\0*.txt\0\0";o.lpstrDefExt=L"txt";o.Flags=OFN_EXPLORER|OFN_PATHMUSTEXIST|OFN_OVERWRITEPROMPT|OFN_NOCHANGEDIR;
 if(!GetSaveFileNameW(&o))return;
 setStatus(atomic_text_save::save(path,wayfix_undo::logText(r,fixes::offline::matches(r)))?L"Job log saved.":L"The job log could not be saved (Windows error "+std::to_wstring(GetLastError())+L"). Choose another folder or drive.");}
bool canUndoRun(const wayfix_undo::Run&r){
 return !opts.preview&&fixes::historyUndoCount(r)>0;
}
std::wstring historyTitle(const wayfix_undo::Run& r){
 if(!canUndoRun(r))return wayfix_undo::title(r,false);
 auto available=r;
 auto& changes=available.changes;
 changes.erase(std::remove_if(changes.begin(),changes.end(),[](const auto& c){return !fixes::historyChangeAvailable(*c);}),changes.end());
 return wayfix_undo::title(available);
}
void undoRun(const std::shared_ptr<wayfix_undo::Run>&r){
 if(opts.preview){setStatus(L"Nothing was undone.");return;}
 if(r->damaged){setStatus(L"Part of this run's record could not be read, so it cannot be undone here. Its job log lists what it changed.");return;}
 if(!fixes::offline::matches(*r)){setStatus(L"Undo is unavailable for this Windows installation. You can still view the job log.");return;}
 if(!wayfix_undo::withinUndoLimit(*r)){setStatus(L"The 30-day Undo period has ended. You can still view the job log.");return;}
 if(std::find(app.mine.begin(),app.mine.end(),r->id)!=app.mine.end()&&undoPending()){setStatus(L"Changes made in this window are undone with Undo all.");return;}
 if(!canUndoRun(*r)){setStatus(L"Nothing is left to undo in this run.");return;}
 const std::wstring content=L"WayFix puts back what this run changed, newest first: "+historyTitle(*r)+L". A change that something else made since is left as it is.";
 if(ask(L"Undo this run?",content.c_str(),L"",{kUndoEarlier,L"Undo run"},L"Cancel")!=kUndoEarlier||app.running)return;
 app.earlier=fixes::entriesFor(r,app.undoStore);app.earlierRun=r;app.undoingEarlier=true;app.undoTotal=journal::undoable(app.earlier);app.undoDone=0;
 if(app.undoTotal)startOperation();else{app.undoingEarlier=false;app.earlier.clear();app.earlierRun.reset();setStatus(L"This run is no longer available to undo.");}}
constexpr int historyListId=220,historyPageId=221,historyHeadingId=222;
HWND historyWindow=nullptr;
struct HistoryDialog{
 const std::vector<std::shared_ptr<wayfix_undo::Run>>& runs;
 size_t unreadable=0,first=0,selected=0;
 HWND list=nullptr,page=nullptr,heading=nullptr;
 static constexpr size_t pageSize=10;
 size_t last()const{return (std::min)(runs.size(),first+pageSize);}
};
#ifdef WINDOWS_FIXES_TEST
static std::function<void(HWND)> driveHistory;
#endif
bool historyCanUndo(const wayfix_undo::Run& run){
 return canUndoRun(run)&&(!undoPending()||std::find(app.mine.begin(),app.mine.end(),run.id)==app.mine.end());
}
void historyActions(HWND w,const HistoryDialog& d){
 const int row=ListView_GetNextItem(d.list,-1,LVNI_SELECTED);
 const bool selected=row>=0&&d.first+size_t(row)<d.last();
 EnableWindow(GetDlgItem(w,kUndoEarlier),selected&&historyCanUndo(*d.runs[d.first+size_t(row)]));
 EnableWindow(GetDlgItem(w,kCopyLog),selected);EnableWindow(GetDlgItem(w,kSaveLog),selected);
}
void historyPage(HWND w,HistoryDialog& d){
 ListView_DeleteAllItems(d.list);
 for(size_t i=d.first;i<d.last();++i){
  const auto& run=*d.runs[i];
  std::wstring repair;bool incomplete=false;
  for(const auto& fix:run.fixes){
   incomplete|=!fix.ran||!fix.ok;
   if(fix.ran)repair+=(repair.empty()?L"":L", ")+fix.name;
  }
  const auto date=job_findings::when(run.createdMs);
  const bool interrupted=run.undoSaveFailed||std::any_of(run.changes.begin(),run.changes.end(),
   [](const auto& change){return change&&change->state==wayfix_undo::State::Undoing;});
  const wchar_t* status=run.damaged?L"Record damaged":interrupted?L"Check job log":
   repair.empty()?L"No repair ran":incomplete?L"Incomplete":L"Completed";
  if(repair.empty())repair=L"—";
  const wchar_t* undo=historyCanUndo(run)?L"Available":L"Unavailable";
  LVITEMW item{};item.mask=LVIF_TEXT;item.iItem=int(i-d.first);item.pszText=const_cast<wchar_t*>(date.c_str());
  if(ListView_InsertItem(d.list,&item)>=0){
   ListView_SetItemText(d.list,item.iItem,1,repair.data());
   ListView_SetItemText(d.list,item.iItem,2,const_cast<wchar_t*>(undo));
   ListView_SetItemText(d.list,item.iItem,3,const_cast<wchar_t*>(status));
  }
 }
 std::wstring info=L"Saved runs "+std::to_wstring(d.first+1)+L"–"+std::to_wstring(d.last())+L" of "+
  std::to_wstring(d.runs.size())+L", newest first. Undo is available for up to 30 days on the Windows installation that was repaired.";
 if(app.undoStore.sessionOnly()&&!opts.preview)info+=L" Only runs from this window are saved in this session.";
 else if(job_findings::detail::winPE())info+=L" In Waymark PE these runs are gone after a restart.";
 if(d.unreadable)info+=L" "+std::to_wstring(d.unreadable)+(d.unreadable==1?L" saved run could not be read.":L" saved runs could not be read.");
 SetWindowTextW(d.page,info.c_str());
 ListView_SetItemState(d.list,0,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
 ListView_EnsureVisible(d.list,0,FALSE);
 EnableWindow(GetDlgItem(w,kNewerRuns),d.first!=0);
 EnableWindow(GetDlgItem(w,kOlderRuns),d.last()<d.runs.size());
 historyActions(w,d);
}
void historyLayout(HWND w,const HistoryDialog& d){
 RECT r{};GetClientRect(w,&r);
 const int width=MulDiv(r.right,96,int(ui::dpi)),height=MulDiv(r.bottom,96,int(ui::dpi));
 const int footer=height-100,tableWidth=width-64;
 ui::clearCards(w);ui::card(w,24,108,width-48,footer-118);ui::actionBar(w,footer);
 ui::place(d.heading,24,12,width-48,30);ui::place(d.page,24,44,width-48,62);
 ui::place(d.list,32,116,tableWidth,footer-134);
 const int date=ui::fitColumn(d.list,L"Date",{L"2026-12-13 12:45"})+ui::d(22);
 const int undo=ui::fitColumn(d.list,L"Undo",{L"Unavailable"})+ui::d(22);
 const int status=ui::fitColumn(d.list,L"Status",{L"Record damaged",L"Check job log"})+ui::d(22);
 ListView_SetColumnWidth(d.list,0,date);
 ListView_SetColumnWidth(d.list,1,std::max(ui::d(100),ui::d(tableWidth)-date-undo-status-ui::scrollbarWidth(d.list)-4));
 ListView_SetColumnWidth(d.list,2,undo);ListView_SetColumnWidth(d.list,3,status);
 int x=24;
 for(int id:{kNewerRuns,kOlderRuns,kUndoEarlier,kCopyLog,kSaveLog}){
  if(id==kUndoEarlier)x=24;
  const HWND button=GetDlgItem(w,id);const int bw=ui::fitButton(button);
  ui::place(button,x,footer+(id==kNewerRuns||id==kOlderRuns?8:52),bw,36);x+=bw+8;
 }
 ui::place(GetDlgItem(w,IDCANCEL),width-124,footer+52,100,36);
 ui::laidOut(w);
}
INT_PTR CALLBACK historyProc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
 if(LRESULT painted=0;ui::paintSurface(w,msg,painted))return TRUE;
 auto* dialog=reinterpret_cast<HistoryDialog*>(GetWindowLongPtrW(w,DWLP_USER));
 switch(msg){
 case WM_INITDIALOG:{
  auto& d=*reinterpret_cast<HistoryDialog*>(lp);SetWindowLongPtrW(w,DWLP_USER,lp);historyWindow=w;
  SetWindowTextW(w,L"WayFix - History");ui::frame(w);ui::surface(w);
  d.heading=ui::canvasText(w,L"History",historyHeadingId,ui::title);
  d.page=ui::canvasText(w,L"",historyPageId);ui::secondary(d.page);
  d.list=CreateWindowW(WC_LISTVIEWW,L"Saved repairs",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|
   LVS_SINGLESEL|LVS_SHOWSELALWAYS|LVS_NOSORTHEADER,0,0,1,1,w,(HMENU)(INT_PTR)historyListId,nullptr,nullptr);
  SendMessageW(d.list,WM_SETFONT,(WPARAM)ui::body,TRUE);
  ListView_SetExtendedListViewStyle(d.list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
  const wchar_t* headings[]={L"Date",L"Repair",L"Undo",L"Status"};
  for(int i=0;i<4;++i){LVCOLUMNW col{};col.mask=LVCF_TEXT;col.pszText=const_cast<wchar_t*>(headings[i]);ListView_InsertColumn(d.list,i,&col);}
  ui::polishList(d.list);ui::modern(d.list);
  ui::button(w,L"Newer runs",kNewerRuns);ui::button(w,L"Older runs",kOlderRuns);
  ui::button(w,L"Undo this run",kUndoEarlier);ui::button(w,L"Copy job log",kCopyLog);ui::button(w,L"Save job log...",kSaveLog);
  const auto close=ui::button(w,L"Close",IDCANCEL,true);
  historyPage(w,d);ui::initialSize(w,790,510);historyLayout(w,d);
  SendMessageW(w,DM_SETDEFID,IDCANCEL,0);SetFocus(close);
#ifdef WINDOWS_FIXES_TEST
  if(driveHistory)driveHistory(w);else EndDialog(w,IDCANCEL);
#endif
  return FALSE;
 }
 case WM_GETMINMAXINFO:{
  RECT work{};ui::workArea(w,work);
  auto* m=reinterpret_cast<MINMAXINFO*>(lp);
  m->ptMinTrackSize={std::min<LONG>(ui::d(650),work.right-work.left),std::min<LONG>(ui::d(420),work.bottom-work.top)};
  return TRUE;
 }
 case WM_SIZE:if(dialog&&dialog->list)historyLayout(w,*dialog);return TRUE;
 case WM_CTLCOLORSTATIC:return ui::color(reinterpret_cast<HDC>(wp),reinterpret_cast<HWND>(lp));
 case WM_DRAWITEM:if(ui::drawButton(lp))return TRUE;break;
 case WM_NOTIFY:{
  LRESULT result=0;
  if(ui::customDraw(lp,result)){SetWindowLongPtrW(w,DWLP_MSGRESULT,result);return TRUE;}
  const auto* header=reinterpret_cast<NMHDR*>(lp);
  if(dialog&&header->hwndFrom==dialog->list&&header->code==LVN_ITEMCHANGED)historyActions(w,*dialog);
  break;
 }
 case WM_COMMAND:if(dialog&&HIWORD(wp)==BN_CLICKED){
  const int id=LOWORD(wp);
  if((id==kNewerRuns&&dialog->first)||(id==kOlderRuns&&dialog->last()<dialog->runs.size())){
   dialog->first=id==kNewerRuns?dialog->first-HistoryDialog::pageSize:dialog->last();
   historyPage(w,*dialog);
   SetFocus(dialog->list);
   return TRUE;
  }
  if(id==IDCANCEL||id==IDOK){EndDialog(w,IDCANCEL);return TRUE;}
  const int row=ListView_GetNextItem(dialog->list,-1,LVNI_SELECTED);
  if(row<0)break;
  dialog->selected=dialog->first+size_t(row);
  if(id==kCopyLog||id==kSaveLog||(id==kUndoEarlier&&historyCanUndo(*dialog->runs[dialog->selected]))){
   EndDialog(w,id);return TRUE;
  }
 }
 break;
 case WM_CLOSE:EndDialog(w,IDCANCEL);return TRUE;
 case WM_DESTROY:historyWindow=nullptr;ui::clearCards(w);ui::actionBar(w,-1);break;
 }
 return FALSE;
}
void refreshHistoryTheme(){
 if(!historyWindow)return;
 const auto& d=*reinterpret_cast<HistoryDialog*>(GetWindowLongPtrW(historyWindow,DWLP_USER));
 ui::frame(historyWindow);ui::surface(historyWindow);ui::reportListColors(d.list);
 for(HWND child=GetWindow(historyWindow,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
  SendMessageW(child,WM_SETFONT,(WPARAM)(child==d.heading?ui::title:ui::body),TRUE);
 historyLayout(historyWindow,d);
}
// History keeps recent job logs and may retain the newest log after its Undo period.
void showHistory(){
 if(app.running)return;
 size_t unreadable=0;
 auto runs=opts.preview?sampleRuns():fixes::savedRuns(app.undoStore,&unreadable);
 if(runs.empty()){ui::notify(app.window,L"WayFix",L"No saved runs yet",unreadable?L"Some saved runs could not be read.":L"When saved Undo is available, you can use it for up to 30 days after Apply.",TD_INFORMATION_ICON);return;}
 HistoryDialog dialog{runs,unreadable};
 struct {DLGTEMPLATE win;WORD menu,windowClass,title;} const frame{
  {WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_CLIPCHILDREN|DS_MODALFRAME,0,0,0,0,350,220},0,0,0};
 const INT_PTR pressed=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&frame.win,app.window,historyProc,reinterpret_cast<LPARAM>(&dialog));
 const auto& run=runs[dialog.selected];
 if(pressed==kCopyLog)setStatus(copyText(wayfix_undo::logText(*run,fixes::offline::matches(*run)))?L"Job log copied.":L"The clipboard is busy. Try again.");
 else if(pressed==kSaveLog)saveLog(*run);
 else if(pressed==kUndoEarlier)undoRun(run);
}
// Display countdown: the old mode comes back by itself unless Keep is chosen.
void giveBack(const wchar_t*message){const bool ok=fixes::display::restore(app.revert.device(),app.revert.previous());app.revert.keep();app.preset=-1;KillTimer(app.window,timerCountdown);relabelMonitors();syncDisplay();setStatus(ok?message:L"Windows did not accept the display change.");}
static ULONGLONG shownLeft=0; // the last second written: the text changes once a second, not at every 250 ms tick
void tickCountdown(ULONGLONG now){if(!app.revert.active())return;if(app.revert.due(now)){giveBack(L"The display went back to its previous setting.");return;}
 const ULONGLONG left=(fixes::display::Revert::timeoutMs-(now-app.revert.started())+999)/1000;if(left==shownLeft)return;shownLeft=left;SetWindowTextW(app.countdown,(L"Keep this display setting? It goes back in "+std::to_wstring(left)+L" s").c_str());}
void applyPreset(int i){const int s=currentMonitor();if(opts.preview||app.running||s<0||app.revert.active())return;selectPreset(i);const ULONGLONG now=GetTickCount64();
 if(!fixes::display::request(app.monitors[size_t(s)].device,fixes::display::preset(2961+unsigned(i)),app.revert,now)){app.preset=-1;syncDisplay();setStatus(L"Windows did not accept the display change.");return;}
 shownLeft=0;SetTimer(app.window,timerCountdown,250,nullptr);relabelMonitors();syncDisplay();tickCountdown(now);setStatus(L"The display changed. Choose Keep, or it goes back by itself.");}
void keepDisplay(){if(opts.preview||!app.revert.active())return;if(!fixes::display::commit(app.revert)){setStatus(L"Windows did not accept the display change.");return;}KillTimer(app.window,timerCountdown);syncDisplay();setStatus(L"Display setting kept.");}

void layout(){if(!app.status)return;RECT r{};GetClientRect(app.window,&r);const int W=MulDiv(r.right,96,int(ui::dpi)),H=MulDiv(r.bottom,96,int(ui::dpi));ui::clearCards(app.window);
 ui::place(ui::brandControl,24,16,40,40);ui::place(app.head,80,12,W-104,34);ui::place(app.sub,80,48,W-104,23);
 ui::place(app.banner,24,84,W-48,44);
 const int mainW=std::max({160,ui::fitButton(app.review),ui::fitButton(app.run)});
 const HWND actions[]{app.undo,app.history,displayMore};
 int actionWidths[3]{},statusX=24+mainW+16;
 for(int i=0;i<3;++i){actionWidths[i]=std::max(110,ui::fitButton(actions[i]));statusX+=actionWidths[i]+8;}
 const bool previewBelow=W-24-statusX<240||(opts.preview&&ui::d(W-24-statusX)<ui::textPx(app.status,ui::body,previewStatus));
 const int top=140,gap=16,displayH=56,opt=on3287(),optionsH=opt?76:0;
 const int rowH=std::max(previewBelow?180:200,H-top-gap-(opt?optionsH+gap:0)-(displayOpen?displayH+gap:0)-36-32-(previewBelow?26:0));
 const int columns=W-48-gap,listWidth=std::clamp(columns*(W<1100?70:63)/100,W<1100?500:468,820);
 const bool overviewVisible=(GetWindowLongPtrW(app.overview,GWL_STYLE)&WS_VISIBLE)!=0;
 const int lw=(overviewVisible||app.ticked.count(fixes::kCrashDumpFix))?std::min(listWidth,std::max(1,columns-(overviewVisible?246:236))):listWidth;
 const int rx=24+lw+gap,rw=columns-lw,tw=rw-24,oy=top+rowH+gap,yd=oy+(opt?optionsH+gap:0),y0=displayOpen?yd:yd-displayH-gap;
 optionsShown=opt;for(HWND c:{app.option,app.option2})ShowWindow(c,opt?SW_SHOWNA:SW_HIDE);
 ui::card(app.window,24,top,lw,rowH);ui::card(app.window,rx,top,rw,rowH);if(opt)ui::card(app.window,24,oy,W-48,optionsH);if(displayOpen)ui::card(app.window,24,y0,W-48,displayH);
 const int noteH=22,listTop=top+12+32+8;ui::place(app.findLabel,36,top+16,40,24);const int rb=std::clamp(ui::fitButton(app.recommend),120,230);ui::place(app.find,80,top+12,lw-24-44-rb-8,32);ui::place(app.recommend,lw+12-rb,top+12,rb,32);ui::place(app.list,36,listTop,lw-24,rowH-24-40-noteH-4);ui::place(app.note,36,top+rowH-12-noteH,lw-24,noteH);ui::place(app.option,40,(opt?oy:top)+8,W-48-32,30);ui::place(app.option2,40,(opt?oy:top)+38,W-48-32,30);
 const int vscroll=ui::scrollbarWidth(app.list);
 const int pad=ui::d(lw<460&&app.ticked.count(fixes::kCrashDumpFix)?4:W<1100?20:28),tableWidth=ui::d(lw-24)-vscroll-4,c1=ui::fitColumn(app.list,L"Status",{L"Not checked",L"Could not check",L"Problem found",L"OK"})+pad,c2=ui::fitColumn(app.list,L"Undo",{L"No undo"})+pad,c0=std::max<int>(ui::d(120),tableWidth-c1-c2); // the small columns are sized from their measured header and cells (text width does not scale evenly with DPI); the name takes the rest and ends in an ellipsis when it is too long
 ListView_SetColumnWidth(app.list,0,c0);ListView_SetColumnWidth(app.list,1,c1);ListView_SetColumnWidth(app.list,2,c2);ui::wholeRows(app.list,CategoryCount); // after the columns: a horizontal scroll bar takes height too
 const int textH=rowH-24;ui::place(app.text,rx+12,top+12,tw,textH);ui::place(app.card,rx+12,top+12,tw,textH);ui::place(app.detail,rx+12,top+12,tw,textH);
 ui::place(app.overviewTitle,rx+14,top+16,tw-2,28);ui::place(app.overview,rx+12,top+44,tw,textH-32);sizeOverview();
 const int ry=(displayOpen?y0+displayH:yd-gap)+24;ui::actionBar(app.window,ry-12);
 for(HWND b:{app.review,app.run})ui::place(b,24,ry,mainW,36);
 int ax=24+mainW+8;
 for(int i=0;i<3;++i){ui::place(actions[i],ax,ry,actionWidths[i],36);ax+=actionWidths[i]+8;}
 int pf=0;for(HWND p:app.presets)pf=std::max(pf,ui::fitButton(p)); // the resolution buttons are as wide as their text needs; the dropdown gives way first
 const int mw=std::max(100,std::min(W<1000?200:240,W-192-4*pf)),bw=std::max({96,ui::fitButton(app.keep),ui::fitButton(app.revertBtn)}),bx=W-24-16-2*bw-8,px=112+mw+16;ui::place(app.displayTitle,40,y0+16,70,24);ui::place(app.monitor,112,y0+12,mw,220);SendMessageW(app.monitor,CB_SETITEMHEIGHT,WPARAM(-1),ui::d(24));
 const int cx=app.revert.active()?112:px;ui::place(app.countdown,cx,y0+14,std::max(80,bx-cx-8),28);ui::place(app.keep,bx,y0+10,bw,36);ui::place(app.revertBtn,bx+bw+8,y0+10,bw,36);const int pw=std::max(84,std::min(std::max(pf,std::min(110,(W-px-64)/4)),(W-40-px-24)/4));for(int i=0;i<4;++i)ui::place(app.presets[i],px+i*(pw+8),y0+10,pw,36); // the presets never pass the card's right edge (narrow windows)
 if(previewBelow)ui::place(app.status,24,ry+40,W-48,22);
 else ui::place(app.status,statusX,ry+8,std::max(40,W-24-statusX),28);
 ui::laidOut(app.window);}
void recommendFixes(){if(app.running||!app.checked)return;const auto ids=problemIds();if(ids.empty())return;
 if(!windowText(app.find).empty()){app.loading=true;SetWindowTextW(app.find,L"");app.loading=false;}
 app.ticked.clear();for(auto id:ids)app.ticked.insert(id);fillList();selectionChanged();showReview();} // ticks only what Check this PC found to be a problem (earlier ticks are cleared, so an unrelated fix never rides along), then builds the review; Run stays a separate step
// Splits a title into lines no wider than width, breaking only after a space or a slash; past the last allowed line the rest joins it and is cut with an ellipsis when drawn.
std::vector<std::wstring> titleLines(HDC dc,const std::wstring& text,int width,size_t most){
 const auto fits=[&](const std::wstring& s){SIZE z{};GetTextExtentPoint32W(dc,s.c_str(),int(s.size()),&z);return z.cx<=width;};
 const auto trimmed=[](std::wstring s){while(!s.empty()&&s.back()==L' ')s.pop_back();return s;};
 std::vector<std::wstring> lines;std::wstring line;
 for(size_t i=0;i<text.size();){size_t end=text.find_first_of(L" /",i);end=end==std::wstring::npos?text.size():end+1;std::wstring piece=text.substr(i,end-i);i=end;
  if(line.empty()||fits(trimmed(line+piece))){line+=piece;continue;}
  lines.push_back(trimmed(line));line=piece;}
 if(!line.empty())lines.push_back(trimmed(line));
 if(lines.size()>most){for(size_t k=most;k<lines.size();++k)lines[most-1]+=(lines[most-1].empty()||lines[most-1].back()==L'/'?L"":L" ")+lines[k];lines.resize(most);}
 return lines;}
// The selected fix: icon, name and result, then what it does, what was found, how to undo it. Only what Check this PC read is reported.
void drawDetail(HDC dc,RECT r){const Fix* f=selectedFix();const COLORREF back=ui::highContrast?GetSysColor(COLOR_WINDOW):ui::white;HBRUSH bg=CreateSolidBrush(back);FillRect(dc,&r,bg);DeleteObject(bg);if(!f)return;
 const int x0=r.left+ui::d(2),right=r.right-ui::d(2);int y=r.top+ui::d(2);const int cat=category(f->id),lvl=toneOf(f->id);COLORREF tint,strongColor;ui::tone(0,tint,strongColor);
 RECT icon{x0,y,x0+ui::d(34),y+ui::d(34)};ui::roundRect(dc,icon,ui::d(8),tint,CLR_NONE);ui::glyph(dc,icon,catStyle[cat].first,ui::highContrast?strongColor:catStyle[cat].second,18);
 /* the fix name uses the full width and wraps between words, up to three lines; its status chip sits under it */
 auto old=SelectObject(dc,ui::section);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ui::ink);TEXTMETRICW titleMetrics{};GetTextMetricsW(dc,&titleMetrics);
 const int tx=x0+ui::d(44),lineHeight=std::max<int>(1,titleMetrics.tmHeight);int ty=y;
 for(auto&line:titleLines(dc,f->name,std::max(1,int(right)-tx),3)){RECT lr{tx,ty,right,ty+lineHeight};DrawTextW(dc,line.c_str(),-1,&lr,DT_LEFT|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);ty+=lineHeight;}
 SelectObject(dc,old);const RECT chipRow{tx,ty+ui::d(4),right,ty+ui::d(26)};ui::chip(dc,chipRow,statusText(f->id),std::max(lvl,0),true);y=std::max<int>(y+ui::d(34),chipRow.bottom)+ui::d(14);
 auto block=[&](wchar_t g,COLORREF c,const wchar_t*head,const std::wstring&text){{auto o=SelectObject(dc,ui::body);TEXTMETRICW bodyLine{};GetTextMetricsW(dc,&bodyLine);SelectObject(dc,o);if(y+ui::d(22)+bodyLine.tmHeight>r.bottom)return;} /* a section is shown only when its heading and a whole first line fit */ui::glyph(dc,RECT{x0,y,x0+ui::d(22),y+ui::d(22)},g,c,16);RECT h{x0+ui::d(32),y,right,y+ui::d(22)};auto o=SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);DrawTextW(dc,head,-1,&h,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);SelectObject(dc,o);y+=ui::d(22);
  RECT t{x0+ui::d(32),y,right,r.bottom};o=SelectObject(dc,ui::body);SetTextColor(dc,ui::muted);TEXTMETRICW tm{};GetTextMetricsW(dc,&tm);const int line=std::max<int>(1,tm.tmHeight),fit=std::max(line,(int(r.bottom)-y)/line*line);RECT m=t;DrawTextW(dc,text.c_str(),-1,&m,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX|DT_CALCRECT);t.bottom=std::min<LONG>(r.bottom,y+std::min<int>(fit,m.bottom-m.top)); /* whole lines only: the last visible line ends in an ellipsis */DrawTextW(dc,text.c_str(),-1,&t,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX|DT_END_ELLIPSIS);SelectObject(dc,o);y+=(t.bottom-t.top)+ui::d(10);};
 auto health=app.health.find(f->id);std::wstring found=app.checking?L"Check this PC is still running.":!app.checked||health==app.health.end()?L"Not checked.":health->second.health==fixes::Health::Healthy?L"Nothing wrong was found.":health->second.health==fixes::Health::Unknown&&health->second.why.empty()?L"Nothing to read for this fix. Run it only if you have this problem.":health->second.why;
 const int shown=std::max(lvl,0);COLORREF t2,s2;ui::tone(shown,t2,s2);
 if(*symptom(*f))block(0xE897,ui::highContrast?strongColor:ui::accent,L"Use it when",symptom(*f));
 block(0xE946,ui::highContrast?strongColor:ui::accent,L"What it does",f->summary);
 block(ui::toneGlyph(shown),s2,L"What was found",found);
 block(0xE7A7,ui::highContrast?strongColor:ui::accent,L"Undo",fixes::undoable(*f,f->id==3287?optionsChosen():~0u)?L"Undo all in this window puts it back.":L"This change cannot be undone.");
 if(f->restartNeeded)block(0xE777,ui::highContrast?strongColor:ui::accent,L"Restart",L"Windows needs a restart afterwards.");
}
LRESULT CALLBACK windowProc(HWND w,UINT msg,WPARAM wp,LPARAM lp){if(LRESULT painted=0;ui::paintSurface(w,msg,painted))return painted;
 switch(msg){
 case WM_CREATE:{app=App();app.window=w;SetPropW(w,L"WaymarkCanvas",(HANDLE)1);ui::init(w);ui::surface(w);
  app.head=ui::canvasText(app.window,L"WayFix",idHead,ui::title);app.sub=ui::canvasText(app.window,peSubtitle.empty()?L"Repair common Windows problems. Review each change first. Most can be undone here.":peSubtitle.c_str(),idSub);ui::secondary(app.sub);
  app.findLabel=ui::canvasText(app.window,L"Find",idFindLabel);app.find=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)idFind,nullptr,nullptr);ui::field(app.find);SendMessageW(app.find,EM_SETLIMITTEXT,256,0);SendMessageW(app.find,WM_SETFONT,(WPARAM)ui::body,TRUE);
  app.list=CreateWindowExW(0,WC_LISTVIEWW,L"WayFix",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS,0,0,1,1,w,(HMENU)(INT_PTR)idList,nullptr,nullptr);
  ListView_SetExtendedListViewStyle(app.list,LVS_EX_CHECKBOXES|LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);SendMessageW(app.list,WM_SETFONT,(WPARAM)ui::body,TRUE);ui::modern(app.list);
  grouped::enable(app.list);groupIcons();const wchar_t*heads[]={L"Fix",L"Status",L"Undo"};for(int i=0;i<3;++i){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH;c.pszText=const_cast<wchar_t*>(heads[i]);c.cx=120;ListView_InsertColumn(app.list,i,&c);}ui::polishList(app.list);
  app.recommend=ui::button(w,L"Fix recommended",idRecommend);app.detail=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)idDetail,nullptr,nullptr);
  app.option=CreateWindowW(L"BUTTON",optionText,WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)(INT_PTR)idOption,nullptr,nullptr);SendMessageW(app.option,WM_SETFONT,(WPARAM)ui::body,TRUE);ui::toggle(app.option);
  app.option2=CreateWindowW(L"BUTTON",L"Also remove the 8 known rogue .com files from the Windows folders (cannot be undone)",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)(INT_PTR)idOption2,nullptr,nullptr);SendMessageW(app.option2,WM_SETFONT,(WPARAM)ui::body,TRUE);ui::toggle(app.option2);
  app.text=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|ES_READONLY|WS_VSCROLL|ES_AUTOVSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)idText,nullptr,nullptr);SendMessageW(app.text,WM_SETFONT,(WPARAM)ui::captionFont,TRUE);ui::autoScroll(app.text);ui::modern(app.text);
  app.overviewTitle=ui::canvasText(w,L"On this PC",idOverviewTitle,ui::section);ShowWindow(app.overviewTitle,SW_HIDE);
  app.overview=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_TABSTOP|WS_VSCROLL|SS_NOTIFY,
   0,0,1,1,w,(HMENU)(INT_PTR)idOverview,nullptr,nullptr);
  SetWindowSubclass(app.overview,overviewProc,1,0);ui::modern(app.overview);
  app.banner=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)idBanner,nullptr,nullptr);app.bannerTone=0;app.bannerText=L"Tick the fixes you want, then choose Review.";
  app.review=ui::button(w,L"Review changes",idReview);app.run=ui::button(w,L"Run",idRun,true);app.undo=ui::glyphButton(w,L"Undo all",idUndo,0xE7A7);app.history=ui::glyphButton(w,L"History",idHistory,0xE81C);
  app.undoStore=opts.preview?wayfix_undo::Store{}:wayfix_undo::Store::open();app.undoStore.prune();
  app.displayTitle=ui::text(w,L"Display",idDisplay,ui::section);displayOpen=false;displayMore=ui::glyphButton(w,L"Screen resolution",idDisplayMore,0xE7F4);app.countdown=ui::text(w,L"",idCountdown,ui::strong);
  app.monitor=CreateWindowExW(0,WC_COMBOBOXW,L"Monitor",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)idMonitor,nullptr,nullptr);SendMessageW(app.monitor,WM_SETFONT,(WPARAM)ui::body,TRUE);ui::dropdown(app.monitor);
  for(int i=0;i<4;++i){std::wstring label=L"Display preset";for(auto&f:fixes::catalog())if(f.id==2961u+unsigned(i))label=f.name;app.presets[i]=ui::button(w,label.c_str(),idPreset+i);}
  app.keep=ui::button(w,L"Keep",idKeep,true);app.revertBtn=ui::button(w,L"Revert",idRevertBtn);
  app.card=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)idCard,nullptr,nullptr);app.status=ui::canvasText(app.window,L"",idStatus);ui::secondary(app.status);app.note=ui::canvasText(app.window,L"",idNote,ui::captionFont);ui::secondary(app.note);
  cancelChecks=false;fillList();loadMonitors();if(autoCheck){startCheck();setBanner(0,L"Checking this PC...");}SetWindowTextW(app.text,L"Tick the fixes you want, then choose Review to see exactly what will change.");if(opts.fix)preselect(opts.fix);refreshUndoCell();if(on3287())ensureCount();
  setStatus(L"");sync();syncDisplay();layout();return 0;}
 case WM_SIZE:layout();return 0;
 case WM_MOUSEWHEEL:{
  RECT pane{};GetWindowRect(app.overview,&pane);
  const POINT at{static_cast<short>(LOWORD(lp)),static_cast<short>(HIWORD(lp))};
  return ui::forwardWheel(IsWindowVisible(app.overview)&&PtInRect(&pane,at)?app.overview:app.list,msg,wp,lp);
 }
 case WM_GETMINMAXINFO:{auto m=reinterpret_cast<MINMAXINFO*>(lp);RECT work{};SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);m->ptMinTrackSize={std::min<LONG>(ui::d(720),work.right-work.left),std::min<LONG>(ui::d(640),work.bottom-work.top)};return 0;}
 case WM_DPICHANGED:ui::changeDpi(w,wp,lp);groupIcons();layout();refreshHistoryTheme();return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(wp,lp))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:ui::changeDpi(w,MAKELONG(ui::dpi,ui::dpi),0);layout();refreshHistoryTheme();return 0;
 case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:return ui::color(reinterpret_cast<HDC>(wp),reinterpret_cast<HWND>(lp));
 case WM_DRAWITEM:if(reinterpret_cast<DRAWITEMSTRUCT*>(lp)->CtlID==UINT(idDetail)){ui::buffered(reinterpret_cast<DRAWITEMSTRUCT*>(lp),[](DRAWITEMSTRUCT*d){drawDetail(d->hDC,d->rcItem);});return TRUE;}
  if(reinterpret_cast<DRAWITEMSTRUCT*>(lp)->CtlID==UINT(idBanner)){ui::buffered(reinterpret_cast<DRAWITEMSTRUCT*>(lp),[](DRAWITEMSTRUCT*d){ui::banner(d->hDC,d->rcItem,app.bannerTone,app.bannerText,ui::ground);});return TRUE;}
  if(reinterpret_cast<DRAWITEMSTRUCT*>(lp)->CtlID==UINT(idCard)){ui::buffered(reinterpret_cast<DRAWITEMSTRUCT*>(lp),[](DRAWITEMSTRUCT*d){progress_card::draw(d->hDC,d->rcItem,runCard(),ui::progressStyle());});return TRUE;}if(ui::drawButton(lp))return TRUE;break;
 case WM_NOTIFY:{if(LRESULT drawn=0;ui::customDraw(lp,drawn)||grouped::drawCells(lp,drawn,app.list,[](int row,int col){if(col==1)return statusLevel(row);if(col==2&&row>=0&&size_t(row)<app.rows.size()){wchar_t t[16]{};ListView_GetItemText(app.list,row,2,t,16);return !*t?-1:wcscmp(t,L"No undo")?1:2;} /* both answers are said: Undo (green) or No undo (amber) */return -1;}))return drawn;auto n=reinterpret_cast<NMLISTVIEW*>(lp);if(n->hdr.hwndFrom==app.list&&n->hdr.code==LVN_ITEMCHANGED&&(n->uChanged&LVIF_STATE)&&((n->uNewState^n->uOldState)&LVIS_STATEIMAGEMASK)){if(!app.loading&&n->iItem>=0&&size_t(n->iItem)<app.rows.size()){const unsigned id=app.rows[size_t(n->iItem)]->id;if(((n->uNewState&LVIS_STATEIMAGEMASK)>>12)==2)app.ticked.insert(id);else app.ticked.erase(id);}selectionChanged();}if(n->hdr.hwndFrom==app.list&&n->hdr.code==LVN_ITEMCHANGED&&!app.loading&&(n->uChanged&LVIF_STATE)&&(n->uNewState&(LVIS_SELECTED|LVIS_STATEIMAGEMASK))&&n->iItem>=0&&size_t(n->iItem)<app.rows.size()&&app.rows[size_t(n->iItem)]->id==3287)ensureCount();if(n->hdr.hwndFrom==app.list&&n->hdr.code==LVN_ITEMCHANGED&&!app.loading&&(n->uChanged&LVIF_STATE)&&((n->uNewState^n->uOldState)&LVIS_SELECTED))refreshPane();return 0;}
 case WM_COMMAND:{const int id=LOWORD(wp);
  if(id==idMonitor&&HIWORD(wp)==CBN_SELCHANGE){syncDisplay();return 0;}
  if(id==idFind){if(HIWORD(wp)==EN_CHANGE&&!app.loading)fillList();return 0;}
  if(HIWORD(wp)!=BN_CLICKED)return 0;
  if(id==idDisplayMore){displayOpen=!displayOpen||app.revert.active();if(!displayOpen)app.preset=-1;syncDisplay();InvalidateRect(app.window,nullptr,TRUE);}else if(id==idOption||id==idOption2)selectionChanged();else if(id==idReview&&!app.running)showReview();else if(id==idRun)askRun();else if(id==idUndo)undoAll();else if(id==idHistory)showHistory();else if(id==idRecommend)recommendFixes();
  else if(id>=idPreset&&id<idPreset+4)applyPreset(id-idPreset);else if(id==idKeep)keepDisplay();else if(id==idRevertBtn&&!opts.preview&&app.revert.active())giveBack(L"The display went back to its previous setting.");return 0;}
 case WM_TIMER:if(wp==timerCountdown)tickCountdown(GetTickCount64());else if(wp==timerUndoExpiry)syncUndo();return 0;
 case msgFix:{std::unique_ptr<fixes::Outcome> o(reinterpret_cast<fixes::Outcome*>(lp));app.outcomes.push_back(*o);showCard();return 0;}
 case msgCheck:{std::unique_ptr<std::map<unsigned,fixes::Check>> r(reinterpret_cast<std::map<unsigned,fixes::Check>*>(lp));if(!IsWindow(app.list))return 0;app.checking=false;app.checked=true;app.health=std::move(*r);
  size_t problems=0,warnings=0,incomplete=0;app.nOk=0;std::wstring found;const bool suggest=app.ticked.empty()&&!app.running;bool allTicked=true; // never overrides ticks the person already made
  for(auto*f:app.all){auto it=app.health.find(f->id);if(it==app.health.end())continue;if(it->second.health==fixes::Health::Healthy)++app.nOk;const bool bad=it->second.health==fixes::Health::Problem;if(!bad&&it->second.health!=fixes::Health::Warning){
    if(it->second.why.rfind(L"Could not check",0)==0){++incomplete;found+=L"\x2022 "+std::wstring(f->name)+L": "+it->second.why+L"\r\n";}
    continue;}
   (bad?problems:warnings)++;if(bad&&suggest)app.ticked.insert(f->id);if(bad&&!app.ticked.count(f->id))allTicked=false;found+=L"\x2022 "+std::wstring(f->name)+L": "+it->second.why+L"\r\n";}
  app.nProblem=problems;app.nWarn=warnings;fillList();if(suggest&&problems)selectionChanged();sync();layout();
  setBanner(problems?3:(warnings||incomplete)?2:1,problems?std::to_wstring(problems)+(problems==1?L" problem found on this PC. ":L" problems found on this PC. ")+(allTicked?(problems==1?L"Its fix is ticked below.":L"Their fixes are ticked below."):(problems==1?L"Fix recommended ticks its fix.":L"Fix recommended ticks their fixes.")):warnings?L"No problems found. "+std::to_wstring(warnings)+(warnings==1?L" item is":L" items are")+L" worth a look (marked below).":(incomplete?std::wstring(L"Some checks could not be completed."):std::wstring(L"No problems found on this PC.")));
  updateOverview();if(!app.reviewed&&!app.running){overviewShown=true;refreshPane();}
  if(!app.reviewed&&!app.running&&!app.holdText)SetWindowTextW(app.text,(found.empty()?std::wstring(L"Fixes marked Run if needed are resets you can still run. Tick one, then choose Review."):L"Why\r\n\r\n"+found+(problems?L"\r\nChoose Review to see exactly what will change.":L"")).c_str()); // the banner carries the count
  return 0;}
 case msgCount:if(int(wp)==app.countSeq&&app.counting){const size_t n=size_t(lp);app.counting=false;app.counted=true;SetWindowTextW(app.option,(L"Also unhide "+std::to_wstring(n)+(n==1?L" hidden item":L" hidden items")+L" in user folders").c_str());}return 0; // a stale result (selection changed) is dropped
 case msgReview:{std::unique_ptr<ReviewResult> res(reinterpret_cast<ReviewResult*>(lp));
  if(wp==WPARAM(app.reviewSeq)&&!app.running){const auto*text=&res->text;
   for(auto&f:app.plan){auto found=res->scans.find(f.id);if(found!=res->scans.end())f.steps=found->second;}
   app.plan.erase(std::remove_if(app.plan.begin(),app.plan.end(),[](const Fix&f){return fixes::scanned(f.id)&&f.steps.empty();}),app.plan.end()); // a scan that found nothing: nothing to run
   app.reviewText=*text;overviewShown=false;SetWindowTextW(app.text,app.reviewText.c_str());app.reviewed=true;sync();setStatus(app.plan.empty()?L"Nothing to apply for this selection.":L"Check the changes, then choose Run.");}return 0;} // a stale result (selection changed) is dropped
 case WM_COPYDATA:{auto*c=reinterpret_cast<COPYDATASTRUCT*>(lp); // the text must be whole wide characters, end in a NUL inside cbData, and be at most 64 bytes
  if(!c||c->dwData!=kFixTag||!c->lpData||c->cbData<sizeof(wchar_t)||c->cbData>64||c->cbData%sizeof(wchar_t)||static_cast<const wchar_t*>(c->lpData)[c->cbData/sizeof(wchar_t)-1])return FALSE;
  return selectFix(std::wstring(static_cast<const wchar_t*>(c->lpData),c->cbData/sizeof(wchar_t)));}
 case msgUndoProgress:if(app.undoTotal){app.undoDone=size_t(wp);showCard();}return 0;
 case msgRepair:if(app.running){app.repairPhase=int(wp);app.repairPermille=int(lp);showCard();}return 0;
 case msgValidated:if(app.running&&!app.closeAfterRun)setStatus(L"Applying the fixes. Please wait.");return 0;
 case msgDone:finishRun(size_t(lp));if(app.closeAfterRun)DestroyWindow(w);return 0;
 case WM_CLOSE:
  if(app.undoTotal){setStatus(L"Undoing changes. Close WayFix when Undo finishes.");return 0;}
  if(app.running){if(app.closeAfterRun||!confirmClose())return 0; /* already stopping, or Keep running */if(!app.running){DestroyWindow(w);return 0;} /* it finished while asking */}
  else if(undoPending()&&undoLostOnClose()&&ask(L"Close WayFix?",L"Undo all is not possible after closing.",L"",{kClose,L"Close"},L"Keep open")!=kClose)return 0;
  if(app.revert.active())giveBack(L""); // the old display mode comes back before the window goes
  if(app.running){app.closeAfterRun=true;cancelRun=true;EnableWindow(app.review,FALSE);setStatus(L"Stopping after the current step, then closing.");}else DestroyWindow(w);return 0;
 case WM_DESTROY:
  cancelChecks=true;
  while(counters>0)Sleep(5);
  // Release results posted just before cancellation while their destination still exists.
  {MSG result{};
   while(PeekMessageW(&result,w,msgReview,msgReview,PM_REMOVE))delete reinterpret_cast<ReviewResult*>(result.lParam);
   while(PeekMessageW(&result,w,msgCheck,msgCheck,PM_REMOVE))delete reinterpret_cast<std::map<unsigned,fixes::Check>*>(result.lParam);}
  if(const DWORD error=fixes::offline::close()){
   const auto message=L"Could not unload an offline registry hive (Windows error "+std::to_wstring(error)+L").";
   OutputDebugStringW(message.c_str());
   fixes::logLine({bench_log::now(),L"WayFix",L"Close offline registry",L"",L"",L"",message});
  }
#ifdef WINDOWS_FIXES_TEST
  {DEVMODEW d{};destroyWidth=app.monitors.empty()||!FIX_SYS_DISPLAY_ENUM(app.monitors[0].device,ENUM_CURRENT_SETTINGS,d)?0:LONG(d.dmPelsWidth);}
#endif
  if(app.revert.active())giveBack(L"");
  ui::cleanup();
#ifndef WINDOWS_FIXES_TEST
  PostQuitMessage(0);
#endif
  return 0;
 }
 return DefWindowProcW(w,msg,wp,lp);}
HWND createWindow(HINSTANCE instance){WNDCLASSW c{};c.hInstance=instance;c.lpfnWndProc=windowProc;c.lpszClassName=L"WaymarkWindowsFixes";c.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
 if(!RegisterClassW(&c)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return nullptr;
 fixes::repair::progress=[](int phase,int permille){PostMessageW(app.window,msgRepair,WPARAM(phase),LPARAM(permille));};
 fixes::repair::stop=[]{return cancelRun.load();};
 HWND w=CreateWindowExW(0,c.lpszClassName,opts.preview?L"Waymark - WayFix (preview)":L"Waymark - WayFix",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1000,700,nullptr,nullptr,instance,nullptr);
 if(w){
#ifdef WINDOWS_FIXES_INERT
  if(opts.dpi)ui::changeDpi(w,MAKELONG(opts.dpi,opts.dpi),0);
#endif
  ui::initialSize(w,1000,700);layout();}
 return w;}
}
#ifndef WINDOWS_FIXES_TEST
namespace {
void parse(int argc,wchar_t**argv){opts.fix=static_cast<unsigned>(tool_links::route(tool_links::Kind::Repair));opts.from=tool_links::from();for(int i=1;i<argc&&wcsncmp(argv[1],L"--route-",8);++i){if(!_wcsicmp(argv[i],L"--preview"))opts.preview=true;else if(!_wcsicmp(argv[i],L"--fix")&&i+1<argc)opts.fix=wcstoul(argv[++i],nullptr,10);
#ifdef WINDOWS_FIXES_INERT
  else if(!_wcsicmp(argv[i],L"--dpi")&&i+1<argc)opts.dpi=wcstoul(argv[++i],nullptr,10);
#endif
 }
#ifdef WINDOWS_FIXES_FORCE_PREVIEW
 opts.preview=true;
#endif
}
#ifdef WINDOWS_FIXES_INERT
// The inert preview build shows believable data from the in-memory fake; the real system is only read for the current display size.
void seedPreview(){DEVMODEW cur{};cur.dmSize=sizeof(cur);if(!EnumDisplaySettingsW(nullptr,ENUM_CURRENT_SETTINGS,&cur))return;auto mode=[&](DWORD w,DWORD h){DEVMODEW d=cur;d.dmPelsWidth=w;d.dmPelsHeight=h;return d;};
 const wchar_t*device=L"\\\\.\\DISPLAY1";fixes::fake::displayModes()[device]={cur,mode(1920,1080),mode(1280,1024),mode(1024,768),mode(800,600),mode(640,480)};fixes::fake::displayCurrent()[device]=cur;
 for(auto&s:fixes::serviceTable)fixes::fake::services()[s.name]=s.start==2?3:2;
 const auto desk=fixes::expand(L"%USERPROFILE%\\Desktop\\"),docs=fixes::expand(L"%USERPROFILE%\\Documents\\");for(int i=0;i<12;++i)fixes::fake::attrs()[(i<5?desk:docs)+L"file"+std::to_wstring(i)+L".txt"]=FILE_ATTRIBUTE_HIDDEN;}
#endif
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show){int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);if(argv){parse(argc,argv);LocalFree(argv);}
 ui::awareness();INITCOMMONCONTROLSEX common{sizeof(common),ICC_LISTVIEW_CLASSES|ICC_PROGRESS_CLASS|ICC_STANDARD_CLASSES};InitCommonControlsEx(&common);CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_USER_DIRS);
#ifdef WINDOWS_FIXES_INERT
 seedPreview();
#endif
 choosePeWindows();HWND w=createWindow(instance);if(!w)return 2;ShowWindow(w,show);MSG m{};while(GetMessageW(&m,nullptr,0,0)>0){if(!IsDialogMessageW(w,&m)){TranslateMessage(&m);DispatchMessageW(&m);}}return int(m.wParam);}
#endif
#ifdef WINDOWS_FIXES_TEST
#include <cstdio>
#include <thread>
// Hidden-window fixture over the in-memory fake core: no dialog is shown, no real registry, service, file or display is touched.
static int failures=0;
#define CHECK(c) do{if(!(c)){++failures;std::printf("FAIL line %d: %s\n",__LINE__,#c);}}while(0)
static void pump(){MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}}
template<class F> static bool until(F done,ULONGLONG ms=5000){const ULONGLONG t=GetTickCount64();while(GetTickCount64()-t<ms){pump();if(done())return true;Sleep(5);}return done();}
static void click(int id){SendMessageW(app.window,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),0);}
static void reviewNow(){click(idReview);until([]{return app.reviewed;});} // the review text is built on a worker: wait for it
static bool has(const std::wstring&t,const wchar_t*part){return t.find(part)!=std::wstring::npos;}
static std::wstring textOf(HWND c){wchar_t b[8192]{};GetWindowTextW(c,b,8192);return b;}
static const wchar_t*screen=L"\\\\.\\DISPLAY1";
static DEVMODEW mode(DWORD w,DWORD h){DEVMODEW d{};d.dmSize=sizeof(d);d.dmPelsWidth=w;d.dmPelsHeight=h;d.dmBitsPerPel=32;d.dmDisplayFrequency=60;return d;}
static void fresh(){fixes::fake::reset();autoCheck=false;fixes::logLine=[](std::initializer_list<std::wstring>){};answer=IDCANCEL;questions=0;lastDefault=0;failPost=false;duringAsk=nullptr;lastInstruction.clear();lastContent.clear();lastExpanded.clear();opts=Options{};
 fixes::fake::displayModes()[screen]={mode(1920,1080),mode(1280,1024),mode(1024,768),mode(800,600)};fixes::fake::displayCurrent()[screen]=mode(1920,1080);}
static HWND open(){HWND w=createWindow(GetModuleHandleW(nullptr));pump();return w;}
static void closeNow(HWND w){if(IsWindow(w)){answer=kClose;SendMessageW(w,WM_CLOSE,0,0);until([w]{return !IsWindow(w);});}}
static std::wstring backupDir(){wchar_t t[MAX_PATH]{};GetTempPathW(MAX_PATH,t);return std::wstring(t)+L"Waymark-Fixes-undo-"+std::to_wstring(GetCurrentProcessId());}
static DWORD currentWidth(){DEVMODEW d{};fixes::fake::displayEnum(screen,ENUM_CURRENT_SETTINGS,d);return d.dmPelsWidth;}

// Old versions kept undo backups in %TEMP%\Waymark-Fixes-undo-<pid> and cleared it on close. Nothing is kept there now: a junction planted at that name must never be followed.
static std::wstring victimDir(){wchar_t t[MAX_PATH]{};GetTempPathW(MAX_PATH,t);return std::wstring(t)+L"Waymark-Fixes-victim-"+std::to_wstring(GetCurrentProcessId());}
static void plantJunction(){const auto v=victimDir();CreateDirectoryW(v.c_str(),nullptr);HANDLE f=CreateFileW((v+L"\\keep.txt").c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(f!=INVALID_HANDLE_VALUE)CloseHandle(f);
 std::wstring cmd=L"cmd.exe /c mklink /J \""+backupDir()+L"\" \""+v+L"\" >nul";STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};if(CreateProcessW(nullptr,cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)){WaitForSingleObject(pi.hProcess,10000);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);}}
static bool victimIntact(){return GetFileAttributesW((victimDir()+L"\\keep.txt").c_str())!=INVALID_FILE_ATTRIBUTES;}
static bool junctionPlanted(){return (GetFileAttributesW(backupDir().c_str())&FILE_ATTRIBUTE_REPARSE_POINT)!=0&&GetFileAttributesW(backupDir().c_str())!=INVALID_FILE_ATTRIBUTES;}
static void removePlanted(){RemoveDirectoryW(backupDir().c_str());DeleteFileW((victimDir()+L"\\keep.txt").c_str());RemoveDirectoryW(victimDir().c_str());}

static void tabOrderAndLayout(){fresh();HWND w=open();
 const std::vector<HWND> expect={app.find,app.list,app.review,app.run,app.undo,app.monitor,app.presets[0],app.presets[1],app.presets[2],app.presets[3]};std::vector<HWND> seq;
 for(HWND c=GetWindow(w,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT))if(std::find(expect.begin(),expect.end(),c)!=expect.end())seq.push_back(c);
 CHECK(seq==expect);
 for(UINT dpi:{96u,120u}){ui::changeDpi(w,MAKELONG(dpi,dpi),0);SendMessageW(w,WM_SIZE,0,0); // text widths do not scale evenly with DPI: check each
 for(int width:{0,720,1000,1400}){ // 0 = the real minimum the window allows (its minimum includes the frame, so the client is narrower than 720 DIP)
  if(width){RECT r{0,0,ui::d(width),ui::d(640)};AdjustWindowRect(&r,(DWORD)GetWindowLongPtrW(w,GWL_STYLE),FALSE);SetWindowPos(w,nullptr,0,0,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOMOVE|SWP_NOACTIVATE);}
  else{MINMAXINFO mm{};SendMessageW(w,WM_GETMINMAXINFO,0,reinterpret_cast<LPARAM>(&mm));SetWindowPos(w,nullptr,0,0,mm.ptMinTrackSize.x,ui::d(640)+80,SWP_NOZORDER|SWP_NOMOVE|SWP_NOACTIVATE);}
  pump();
  RECT c{};GetClientRect(w,&c);if(width)CHECK(c.right==ui::d(width));else CHECK(c.right<ui::d(720)&&c.right>ui::d(640));int bad=0,n=0;
  for(HWND k=GetWindow(w,GW_CHILD);k;k=GetWindow(k,GW_HWNDNEXT)){RECT b{};GetWindowRect(k,&b);MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&b),2);++n;if(b.left<0||b.top<0||b.right>c.right||b.bottom>c.bottom||b.right<=b.left||b.bottom<=b.top)++bad;}
  if(bad)std::printf("%d of %d controls outside the client at %d DIP, %u dpi\n",bad,n,width,dpi);CHECK(bad==0);
  {RECT f{},l{},nt{};GetWindowRect(app.find,&f);GetWindowRect(app.list,&l);GetWindowRect(app.note,&nt);CHECK((GetWindowLongPtrW(app.find,GWL_STYLE)&WS_VISIBLE)&&(GetWindowLongPtrW(app.note,GWL_STYLE)&WS_VISIBLE)&&f.right-f.left>=ui::d(120)&&f.bottom<=l.top&&l.bottom<=nt.top);} // the Find box and the hidden-rows note sit around the list without overlapping it
  {RECT lc{},e{};GetClientRect(app.list,&lc);int cut=0;for(int i=0;i<ListView_GetItemCount(app.list);++i)if(ListView_GetItemRect(app.list,i,&e,LVIR_BOUNDS)&&e.top<lc.bottom&&e.bottom>lc.bottom)++cut;
   for(int g=0;g<CategoryCount;++g){e={};if(ListView_GetGroupRect(app.list,g,LVGGR_HEADER,&e)&&e.top<lc.bottom&&e.bottom>lc.bottom)++cut;}
   if(cut)std::printf("%d rows or group headers cut at the bottom at %d DIP, %u dpi\n",cut,width,dpi);CHECK(cut==0);} // the list ends on a whole row or group header
  {HDC dc=GetDC(w);for(HWND pb:app.presets){wchar_t t[64]{};GetWindowTextW(pb,t,64);HGDIOBJ old=SelectObject(dc,(HFONT)SendMessageW(pb,WM_GETFONT,0,0));SIZE s{};GetTextExtentPoint32W(dc,t,int(wcslen(t)),&s);SelectObject(dc,old);RECT pr{};GetWindowRect(pb,&pr);
    if(s.cx+ui::d(16)>pr.right-pr.left){std::printf("preset \"%ls\" is %ld px in %ld at %d DIP, %u dpi\n",t,s.cx,pr.right-pr.left,width,dpi);CHECK(false);}}ReleaseDC(w,dc);} // each resolution button is wide enough for its text
  {HWND hd=ListView_GetHeader(app.list);HDC dc=GetDC(hd);HGDIOBJ old=SelectObject(dc,ui::strong);for(int col=0;col<3;++col){wchar_t t[64]{};LVCOLUMNW lc{};lc.mask=LVCF_TEXT;lc.pszText=t;lc.cchTextMax=64;ListView_GetColumn(app.list,col,&lc);SIZE s{};GetTextExtentPoint32W(dc,t,int(wcslen(t)),&s);
   if(s.cx+ui::d(12)>ListView_GetColumnWidth(app.list,col)){std::printf("header \"%ls\" is %ld px in %d at %d DIP, %u dpi\n",t,s.cx,ListView_GetColumnWidth(app.list,col),width,dpi);CHECK(false);}}SelectObject(dc,old);ReleaseDC(hd,dc);} // every header text fits its column at every width
  {HDC dc=GetDC(w);const HWND bs[]={app.review,app.run,app.undo};RECT rr[3]{};for(int i=0;i<3;++i){wchar_t t[64]{};GetWindowTextW(bs[i],t,64);HGDIOBJ old=SelectObject(dc,(HFONT)SendMessageW(bs[i],WM_GETFONT,0,0));SIZE s{};GetTextExtentPoint32W(dc,t,int(wcslen(t)),&s);SelectObject(dc,old);
    GetWindowRect(bs[i],&rr[i]);if(s.cx+ui::d(24)>rr[i].right-rr[i].left){std::printf("button \"%ls\" is %ld px in %ld at %d DIP, %u dpi\n",t,s.cx,rr[i].right-rr[i].left,width,dpi);CHECK(false);}}ReleaseDC(w,dc);
   RECT x{};CHECK(!IntersectRect(&x,&rr[0],&rr[2])&&!IntersectRect(&x,&rr[1],&rr[2])&&((GetWindowLongPtrW(app.review,GWL_STYLE)&WS_VISIBLE)!=0)!=((GetWindowLongPtrW(app.run,GWL_STYLE)&WS_VISIBLE)!=0));} // every right-panel button fits its text and none overlap
  if(width<=720){ // text must fit at the narrowest size: the subtitle and every list cell
   wchar_t t[512]{};GetWindowTextW(app.sub,t,512);HDC dc=GetDC(app.sub);HGDIOBJ old=SelectObject(dc,(HFONT)SendMessageW(app.sub,WM_GETFONT,0,0));SIZE sz{};GetTextExtentPoint32W(dc,t,int(wcslen(t)),&sz);SelectObject(dc,old);ReleaseDC(app.sub,dc);
   RECT sr{};GetClientRect(app.sub,&sr);if(sz.cx>sr.right)std::printf("subtitle is %ld px wide in %ld\n",sz.cx,sr.right);CHECK(sz.cx<=sr.right);
   int stateW=ui::d(16);if(HIMAGELIST il=ListView_GetImageList(app.list,LVSIL_STATE)){int cx=0,cy=0;if(ImageList_GetIconSize(il,&cx,&cy)&&cx>0)stateW=cx;} // column 0 also holds the checkbox
   int clipped=0;for(int row=0;row<ListView_GetItemCount(app.list);++row)for(int col=0;col<3;++col){if(col==0&&!wcscmp(app.rows[size_t(row)]->group,L"FFS"))continue; /* long FFS names end in an ellipsis; the tooltip has the rest */wchar_t cell[128]{};ListView_GetItemText(app.list,row,col,cell,128);if(ListView_GetStringWidth(app.list,cell)+ui::d(12)+(col==0?stateW:0)>ListView_GetColumnWidth(app.list,col)){++clipped;std::printf("cell %d,%d \"%ls\" clips at %d DIP, %u dpi\n",row,col,cell,width,dpi);}}
   CHECK(clipped==0);}}}
 closeNow(w);}

static void gates(){fresh();HWND w=open();
 CHECK(!IsWindowEnabled(app.run)&&IsWindowEnabled(app.review));
 ListView_SetCheckState(app.list,rowOf(3393),TRUE);CHECK(!IsWindowEnabled(app.run));
 reviewNow();CHECK(IsWindowEnabled(app.run)&&has(textOf(app.text),L"Restore network services")&&has(textOf(app.text),L"Can be undone: yes")&&textOf(app.text).rfind(L"Applies to Windows account: ",0)==0);
 ListView_SetCheckState(app.list,rowOf(3289),TRUE);CHECK(!IsWindowEnabled(app.run));
 reviewNow();CHECK(IsWindowEnabled(app.run));
 answer=IDCANCEL;fixes::fake::calls()=0;click(idRun);CHECK(questions==1&&lastInstruction==L"Apply 2 fixes?"&&has(lastExpanded,L"File Association Fix")&&has(lastExpanded,L"Restore network services"));
 CHECK(!app.running&&app.session.empty()&&fixes::fake::calls()==0&&fixes::fake::keys().empty()&&fixes::fake::commands().empty());
 closeNow(w);}

static void runUndoAndBackup(){fresh();fixes::fake::services()[L"Dhcp"]=3;fixes::fake::services()[L"Spooler"]=2;plantJunction();CHECK(junctionPlanted());HWND w=open();
 ListView_SetCheckState(app.list,rowOf(3393),TRUE);reviewNow();answer=201;click(idRun);CHECK(app.running||!app.outcomes.empty());
 CHECK(until([]{return !app.running;})&&fixes::fake::services()[L"Dhcp"]==2&&fixes::fake::services()[L"Spooler"]==2&&!IsWindowEnabled(app.run)&&IsWindowEnabled(app.undo));
 answer=IDCANCEL;click(idUndo);CHECK(fixes::fake::services()[L"Dhcp"]==2); // Cancel leaves the change alone
 closeNow(w);CHECK(victimIntact()); // closing with something left to undo clears nothing in TEMP
 fixes::fake::services()[L"Dhcp"]=3;w=open();ListView_SetCheckState(app.list,rowOf(3393),TRUE);reviewNow();answer=201;click(idRun);until([]{return !app.running;});
 answer=202;click(idUndo);CHECK(until([]{return !app.running;})&&fixes::fake::services()[L"Dhcp"]==3&&!IsWindowEnabled(app.undo)&&victimIntact());
 closeNow(w);CHECK(victimIntact());removePlanted();
 fresh();opts.fix=0;w=open();closeNow(w);}

static void undoProgressAndFailure(){
 fresh();HWND w=open();HANDLE gate=CreateEventW(nullptr,FALSE,FALSE,nullptr);
 if(!gate){CHECK(gate);closeNow(w);return;}
 std::vector<int> order;bool refuse=true;
 for(int i:{1,2,3}){journal::Entry entry;entry.kind=journal::Files;entry.revert=[&,i]{
   if(refuse)WaitForSingleObject(gate,2500);
   order.push_back(i);return size_t(refuse&&i==2);
  };app.session.push_back({std::move(entry),nullptr});}
 sync();answer=kUndoAll;click(idUndo);
 CHECK(app.running&&(GetWindowLongW(app.card,GWL_STYLE)&WS_VISIBLE)&&!IsWindowEnabled(app.undo)&&!IsWindowEnabled(app.list));
 CHECK(has(textOf(app.card),L"0 of 3 entries processed")&&has(textOf(app.status),L"Undoing"));
 answer=IDCANCEL;SendMessageW(w,WM_CLOSE,0,0);CHECK(IsWindow(w)&&app.running);
 SetEvent(gate);CHECK(until([]{return has(textOf(app.card),L"1 of 3 entries processed");})&&app.running);
 SetEvent(gate);CHECK(until([]{return !app.running;}));CloseHandle(gate);
 CHECK((order==std::vector<int>{3,2})&&IsWindowEnabled(app.list)&&IsWindowEnabled(app.undo));
 CHECK(has(textOf(app.status),L"One change could not be put back"));
 refuse=false;answer=kUndoAll;click(idUndo);CHECK(until([]{return !app.running;}));
 CHECK((order==std::vector<int>{3,2,2,1})&&!IsWindowEnabled(app.undo));
 closeNow(w);
}

static void preselect(){fresh();opts.fix=3287;HWND w=open();int row=rowOf(3287);
 CHECK(row>=0&&ListView_GetCheckState(app.list,row)&&ListView_GetItemState(app.list,row,LVIS_SELECTED)&LVIS_SELECTED&&IsWindowEnabled(app.option));closeNow(w);
 fresh();opts.fix=2962;w=open();CHECK(app.preset==1&&GetPropW(app.presets[1],L"WaymarkSelected")&&!GetPropW(app.presets[0],L"WaymarkSelected")&&fixes::fake::displayApplies()==0);closeNow(w);}

static void optionalClearing(){fresh();const auto desk=fixes::expand(L"%USERPROFILE%\\Desktop\\"),docs=fixes::expand(L"%USERPROFILE%\\Documents\\"),rogue=fixes::windowsDir()+L"\\cmd.com";
 auto seed=[&]{fixes::fake::attrs()[desk+L"a.txt"]=FILE_ATTRIBUTE_HIDDEN;fixes::fake::attrs()[desk+L"desktop.ini"]=FILE_ATTRIBUTE_HIDDEN;fixes::fake::attrs()[docs+L"b.txt"]=FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM;fixes::fake::attrs()[docs+L"c.txt"]=FILE_ATTRIBUTE_NORMAL;fixes::fake::files()[rogue]="x";};
 auto hidden=[&](const std::wstring&p){return (fixes::fake::attrs()[p]&(FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM))!=0;};
 seed();HWND w=open();CHECK(textOf(app.option)==L"Also unhide hidden items in user folders"&&!app.counted); // nothing is counted at start
 ListView_SetCheckState(app.list,rowOf(3287),TRUE);CHECK(!app.counted&&textOf(app.option)==L"Counting files..."); // counted off the UI thread
 CHECK(until([]{return app.counted;})&&textOf(app.option)==L"Also unhide 2 hidden items in user folders"&&IsWindowEnabled(app.option)&&IsWindowEnabled(app.option2));
 reviewNow();CHECK(!IsWindowEnabled(app.run)&&!has(textOf(app.text),L"Attributes of")&&!has(textOf(app.text),L"Delete files")); // both off by default: nothing to apply
 SendMessageW(app.option,BM_SETCHECK,BST_CHECKED,0);click(idOption);CHECK(!IsWindowEnabled(app.run));reviewNow();
 CHECK(IsWindowEnabled(app.run)&&has(textOf(app.text),L"Attributes of")&&!has(textOf(app.text),L"Delete files")&&has(textOf(app.text),L"(1 item)")&&has(textOf(app.text),(desk+L"a.txt").c_str())&&has(textOf(app.text),(docs+L"b.txt").c_str())&&!has(textOf(app.text),L"desktop.ini")); // Review lists the files option 1 would change
 SendMessageW(app.option2,BM_SETCHECK,BST_CHECKED,0);click(idOption2);CHECK(!IsWindowEnabled(app.run)); // either box re-arms the Review gate
 SendMessageW(app.option,BM_SETCHECK,BST_UNCHECKED,0);click(idOption);reviewNow();CHECK(IsWindowEnabled(app.run)&&!has(textOf(app.text),L"Attributes of")&&has(textOf(app.text),L"Delete files")&&has(textOf(app.text),L"(cannot be undone)"));
 answer=201;click(idRun);until([]{return !app.running;});CHECK(!fixes::fake::files().count(rogue)&&hidden(desk+L"a.txt")&&hidden(docs+L"b.txt")); // option 2 alone: files removed, nothing unhidden
 closeNow(w);
 fresh();seed();w=open();ListView_SetCheckState(app.list,rowOf(3287),TRUE);SendMessageW(app.option,BM_SETCHECK,BST_CHECKED,0);click(idOption);reviewNow();answer=201;click(idRun);until([]{return !app.running;});
 CHECK(!hidden(desk+L"a.txt")&&!hidden(docs+L"b.txt")&&fixes::fake::files().count(rogue)==1&&until([]{return app.counted;})&&textOf(app.option)==L"Also unhide 0 hidden items in user folders"); // option 1 alone: unhidden, recounted: unhidden, the .com files stay
 closeNow(w);
 fresh();opts.fix=3287;seed();w=open();ListView_SetCheckState(app.list,rowOf(3393),TRUE);reviewNow();answer=201;click(idRun);until([]{return !app.running;});
 CHECK(hidden(desk+L"a.txt")&&fixes::fake::files().count(rogue)==1); // unticked: the optional steps never run, even with other fixes chosen
 closeNow(w);}

static void closeDuringRun(){fresh();fixes::fake::services()[L"Dhcp"]=3;HWND w=open();testGate=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 ListView_SetCheckState(app.list,rowOf(3393),TRUE);reviewNow();answer=201;click(idRun);CHECK(app.running);
 ListView_SetCheckState(app.list,rowOf(3289),TRUE);click(idOption);CHECK(app.running&&app.reviewed&&app.plan.size()==1); // selection changes during a run never touch the plan the worker reads
 answer=IDCANCEL;const int before=questions;SendMessageW(w,WM_CLOSE,0,0);CHECK(questions==before+1&&IsWindow(w)&&app.running&&lastDefault==IDCANCEL&&lastYes==L"Stop after the current fix and close"&&lastNo==L"Keep running");
 answer=200;SendMessageW(w,WM_CLOSE,0,0);SendMessageW(w,WM_CLOSE,0,0);CHECK(questions==before+2&&IsWindow(w));
 SetEvent(testGate);CHECK(until([w]{return !IsWindow(w);})&&fixes::fake::services()[L"Dhcp"]==3&&questions==before+2); // stopped before the first fix started
 CloseHandle(testGate);testGate=nullptr;}

static void closeDuringCountdown(){fresh();HWND w=open();
 CHECK(!IsWindowEnabled(app.presets[0])&&IsWindowEnabled(app.presets[2])); // 640 x 480 is not listed
 click(idPreset+2);CHECK(app.revert.active()&&currentWidth()==1024&&!IsWindowEnabled(app.presets[3])&&(GetWindowLongPtrW(app.keep,GWL_STYLE)&WS_VISIBLE));
 destroyWidth=0;SendMessageW(w,WM_CLOSE,0,0);CHECK(!IsWindow(w)&&destroyWidth==1920&&currentWidth()==1920&&fixes::fake::displayPersists()==0);
 fresh();w=open();click(idPreset+2);tickCountdown(app.revert.started()+14000);CHECK(app.revert.active()&&currentWidth()==1024);tickCountdown(app.revert.started()+15000);
 CHECK(!app.revert.active()&&currentWidth()==1920&&fixes::fake::displayPersists()==0&&IsWindowEnabled(app.presets[2]));
 click(idPreset+2);click(idKeep);CHECK(!app.revert.active()&&currentWidth()==1024&&fixes::fake::displayPersists()==1);
 click(idPreset+3);click(idRevertBtn);CHECK(!app.revert.active()&&currentWidth()==1024); // Revert goes back to the mode before that preset
 closeNow(w);
 fresh();fixes::fake::displayModes()[screen].pop_back();w=open();click(idPreset+1); // the monitor lists 1280 x 1024 but not 800 x 600
 CHECK(!IsWindowEnabled(app.presets[1])&&fixes::fake::displayApplies()==0);closeNow(w);}

static void closeWithUndoPending(){fresh();fixes::fake::services()[L"Dhcp"]=3;plantJunction();HWND w=open();
 ListView_SetCheckState(app.list,rowOf(3393),TRUE);reviewNow();answer=201;click(idRun);until([]{return !app.running;});CHECK(undoPending());
 answer=IDCANCEL;int q=questions;SendMessageW(w,WM_CLOSE,0,0); // Keep open is the default and the Esc answer
 CHECK(questions==q+1&&lastInstruction==L"Close WayFix?"&&lastYes==L"Close"&&lastNo==L"Keep open"&&lastDefault==IDCANCEL&&IsWindow(w)&&victimIntact()&&IsWindowEnabled(app.undo));
 answer=kClose;SendMessageW(w,WM_CLOSE,0,0);CHECK(questions==q+2&&!IsWindow(w)&&victimIntact());removePlanted();
 fresh();w=open();q=questions;SendMessageW(w,WM_CLOSE,0,0);CHECK(questions==q&&!IsWindow(w));} // nothing to undo: closes without asking

static void optionBoxesAndUndoColumn(){fresh();const auto desk=fixes::expand(L"%USERPROFILE%\\Desktop\\");fixes::fake::attrs()[desk+L"a.txt"]=FILE_ATTRIBUTE_HIDDEN;HWND w=open();const int row=rowOf(3287);
 auto cell=[&]{wchar_t b[32]{};ListView_GetItemText(app.list,row,2,b,32);return std::wstring(b);};auto boxes=[&](int a,int b){return SendMessageW(app.option,BM_GETCHECK,0,0)==a&&SendMessageW(app.option2,BM_GETCHECK,0,0)==b;};
 CHECK(cell()==L"Undo"); // nothing permanent is chosen
 ListView_SetCheckState(app.list,row,TRUE);SendMessageW(app.option,BM_SETCHECK,BST_CHECKED,0);click(idOption);CHECK(cell()==L"Undo");
 SendMessageW(app.option2,BM_SETCHECK,BST_CHECKED,0);click(idOption2);CHECK(cell()==L"No undo");
 SendMessageW(app.option2,BM_SETCHECK,BST_UNCHECKED,0);click(idOption2);CHECK(cell()==L"Undo");
 SendMessageW(app.option2,BM_SETCHECK,BST_CHECKED,0);click(idOption2);CHECK(cell()==L"No undo");
 ListView_SetCheckState(app.list,row,FALSE); // unticking clears both boxes and drops the count that is still pending
 CHECK(boxes(BST_UNCHECKED,BST_UNCHECKED)&&textOf(app.option)==L"Also unhide hidden items in user folders"&&!app.counted&&cell()==L"Undo");
 const ULONGLONG t=GetTickCount64();until([t]{return GetTickCount64()-t>150;}); // the late result must not show
 CHECK(!app.counted&&textOf(app.option)==L"Also unhide hidden items in user folders");
 ListView_SetCheckState(app.list,row,TRUE);CHECK(until([]{return app.counted;})&&textOf(app.option)==L"Also unhide 1 hidden item in user folders");
 closeNow(w);}

static void lostOutcomeStillReported(){fresh();fixes::fake::services()[L"Dhcp"]=3;HWND w=open();
 ListView_SetCheckState(app.list,rowOf(3393),TRUE);ListView_SetCheckState(app.list,rowOf(3289),TRUE);reviewNow();failPost=true;answer=201;click(idRun);
 CHECK(until([]{return !app.running;}));const auto t=textOf(app.text);const auto a=t.find(L"File Association Fix: done"),b=t.find(L"Restore network services: done");
 CHECK(a!=std::wstring::npos&&b!=std::wstring::npos&&b<a&&!has(t,L"did not run")); // both rows present and in list order (Network before Files) though no message arrived
 closeNow(w);}

// The review text (with the 3287 file listing) is built on a worker; the button returns at once and the text arrives through msgReview.
static void reviewListBuiltOffUiThread(){fresh();const auto desk=fixes::expand(L"%USERPROFILE%\\Desktop\\");fixes::fake::attrs()[desk+L"a.txt"]=FILE_ATTRIBUTE_HIDDEN;HWND w=open();
 ListView_SetCheckState(app.list,rowOf(3287),TRUE);CHECK(until([]{return app.counted;}));SendMessageW(app.option,BM_SETCHECK,BST_CHECKED,0);click(idOption);
 HANDLE gate=CreateEventW(nullptr,TRUE,FALSE,nullptr);fixes::fake::attrGate()=gate; // the folder walk now blocks
 const ULONGLONG t=GetTickCount64();click(idReview);
 CHECK(GetTickCount64()-t<1000&&textOf(app.text)==L"Preparing the list..."&&!app.reviewed&&!IsWindowEnabled(app.run)&&app.plan.size()==1);
 SetEvent(gate);CHECK(until([]{return app.reviewed;})&&IsWindowEnabled(app.run)&&has(textOf(app.text),(desk+L"a.txt").c_str())&&has(textOf(app.text),L"(1 item)"));
 ResetEvent(gate);click(idReview);CHECK(!app.reviewed&&textOf(app.text)==L"Preparing the list...");
 ListView_SetCheckState(app.list,rowOf(3393),TRUE); // the selection changed while the list was being built: its result must be dropped
 SetEvent(gate);CHECK(until([]{return counters==0;}));pump(); // the stale result is posted by now: dispatch it so a missing seq check would show
 CHECK(!app.reviewed&&!IsWindowEnabled(app.run)&&has(textOf(app.text),L"The selection changed"));
 fixes::fake::attrGate()=nullptr;CloseHandle(gate);closeNow(w);}

static LRESULT sendFix(HWND w,const std::wstring&payload,DWORD tag=0x57465831){COPYDATASTRUCT c{tag,DWORD((payload.size()+1)*sizeof(wchar_t)),const_cast<wchar_t*>(payload.c_str())};return SendMessageW(w,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&c));}
static bool ticked(unsigned id){return ListView_GetCheckState(app.list,rowOf(id))!=0;}
// Home sends "--fix <id>" to an open window instead of starting a second copy.
static void copyDataPreselectsFix(){
 fresh();opts.fix=fixes::kCrashDumpFix;
 fixes::fake::keys()[fixes::crashKey][L"CrashDumpEnabled"]=fixes::dwordVal(0);
 HWND w=open();
 CHECK(ticked(9046)&&!app.reviewed&&!IsWindowEnabled(app.run));
 SetWindowPos(w,nullptr,0,0,ui::d(720),ui::d(640),SWP_NOMOVE|SWP_NOZORDER);
 RECT pane{},statusRect{};GetClientRect(app.detail,&pane);GetClientRect(app.status,&statusRect);
 CHECK(pane.right>=ui::d(210)&&statusRect.right>=ui::d(300));
 CHECK(ListView_GetColumnWidth(app.list,0)>=ListView_GetStringWidth(app.list,L"Crash Dump Setup")+ui::d(28));
 ListView_SetCheckState(app.list,rowOf(9040),TRUE);reviewNow();
 CHECK(app.plan.size()==1&&app.plan.front().id==9046&&has(app.reviewText,L"Review it separately")&&has(app.reviewText,L"Small memory dump"));
 answer=IDCANCEL;click(idRun);CHECK(!app.running&&!fixes::fake::calls());
 CHECK(GetWindowLongPtrW(app.text,GWL_STYLE)&WS_TABSTOP);
 answer=kApply;click(idRun);CHECK(until([]{return !app.running;})&&has(textOf(app.text),L"Existing crashes")&&has(app.bannerText,L"Restart Windows"));
 answer=kUndoAll;click(idUndo);CHECK(until([]{return !app.running;})&&has(textOf(app.status),L"Restart Windows"));closeNow(w);
 fresh();w=open();CHECK(sendFix(w,L"--fix 9046")==TRUE&&ticked(9046)&&!IsWindowEnabled(app.run));closeNow(w);
 fresh();w=open();
 ListView_SetCheckState(app.list,rowOf(3393),TRUE);reviewNow();CHECK(until([]{return app.reviewed;}));
 CHECK(sendFix(w,L"--fix 3289")==TRUE&&ticked(3289)&&ticked(3393)&&(ListView_GetItemState(app.list,rowOf(3289),LVIS_SELECTED)&LVIS_SELECTED)&&!app.reviewed&&!IsWindowEnabled(app.run)); // added to the selection; the old review no longer applies
 CHECK(sendFix(w,L"--fix 3287",0x1234)==FALSE&&sendFix(w,L"--fix abc")==FALSE&&sendFix(w,L"--fix 99999")==FALSE&&sendFix(w,L"hello")==FALSE&&!ticked(3287)&&!ticked(3391)); // wrong tag, junk and unknown ids change nothing
 CHECK(sendFix(w,L"--fix 3287")==TRUE&&ticked(3287)&&until([]{return app.counted;}));
 CHECK(sendFix(w,L"--fix 2962")==TRUE&&app.preset==1&&fixes::fake::displayApplies()==0);
 closeNow(w);}

static LRESULT sendRaw(HWND w,const wchar_t*text,size_t wchars,DWORD bytes){COPYDATASTRUCT c{0x57465831,bytes,const_cast<wchar_t*>(text)};(void)wchars;return SendMessageW(w,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&c));}
// The text must end in a NUL inside cbData and be at most 64 bytes; anything else is refused without reading past cbData.
static void copyDataValidatesPayload(){fresh();HWND w=open();
 wchar_t unterminated[10]={L'-',L'-',L'f',L'i',L'x',L' ',L'3',L'2',L'8',L'9'}; // 10 wide characters, no NUL in the first 20 bytes (the buffer is followed by zeros, so only cbData tells)
 wchar_t padded[40]=L"--fix 3289"; // 80 bytes of text then NULs: valid text, too long
 wchar_t exact[32]=L"--fix 3289"; // 64 bytes: the cap itself is allowed
 CHECK(sendRaw(w,unterminated,10,20)==FALSE&&!ticked(3289));
 CHECK(sendRaw(w,padded,40,80)==FALSE&&!ticked(3289));
 CHECK(sendRaw(w,exact,32,63)==FALSE&&!ticked(3289)); // not whole wide characters
 CHECK(sendRaw(w,exact,32,64)==TRUE&&ticked(3289));
 closeNow(w);}
// The Apply question is modal but messages still arrive: if the plan was cleared meanwhile, Apply must not start a run.
static void applyAfterPlanClearedDoesNothing(){fresh();fixes::fake::services()[L"Dhcp"]=3;HWND w=open();
 ListView_SetCheckState(app.list,rowOf(3393),TRUE);reviewNow();CHECK(app.reviewed&&IsWindowEnabled(app.run));
 answer=kApply;duringAsk=[]{sendFix(app.window,L"--fix 3289");};click(idRun);
 CHECK(questions==1&&!app.running&&app.outcomes.empty()&&app.session.empty()&&fixes::fake::services()[L"Dhcp"]==3&&!IsWindowEnabled(app.run));
 pump();CHECK(!app.running&&app.outcomes.empty());closeNow(w);}

// The run-stop close question also warns when finished fixes can still be undone from this window.
static void stopAndCloseWarnsWhenUndoPending(){fresh();fixes::fake::services()[L"Dhcp"]=3;HWND w=open();testGate=CreateEventW(nullptr,FALSE,FALSE,nullptr); // auto-reset: each SetEvent lets one fix start
 ListView_SetCheckState(app.list,rowOf(3393),TRUE);ListView_SetCheckState(app.list,rowOf(3289),TRUE);reviewNow();CHECK(until([]{return app.reviewed;}));answer=201;click(idRun);
 SetEvent(testGate);CHECK(until([]{return app.outcomes.size()==1;})&&app.running); // 3289 is done and journaled; 3393 waits at the gate
 answer=IDCANCEL;int q=questions;SendMessageW(w,WM_CLOSE,0,0);
 CHECK(questions==q+1&&has(lastContent,L"Undo all is not possible after closing.")&&has(lastContent,L"finishes first")&&IsWindow(w)&&app.running);
 answer=kStop;SendMessageW(w,WM_CLOSE,0,0);SetEvent(testGate);CHECK(until([w]{return !IsWindow(w);}));
 fresh();w=open();ListView_SetCheckState(app.list,rowOf(3393),TRUE);reviewNow();CHECK(until([]{return app.reviewed;}));answer=201;click(idRun); // nothing finished yet: no warning
 answer=IDCANCEL;q=questions;SendMessageW(w,WM_CLOSE,0,0);CHECK(questions==q+1&&!has(lastContent,L"Undo all")&&has(lastContent,L"finishes first"));
 answer=kStop;SendMessageW(w,WM_CLOSE,0,0);SetEvent(testGate);CHECK(until([w]{return !IsWindow(w);}));
 CloseHandle(testGate);testGate=nullptr;}

// The larger list: Group column and order, Find (hidden ticked rows stay ticked), restart text, nothing selected without --fix.
// Check this PC: a disabled networking service and a changed .exe association are found, ticked and explained; a hosts file
// with one custom line is worth a look but not ticked; a reset with nothing to read says Run if needed; nothing is changed.
static void checkThisPc(){fresh();autoCheck=true;fixes::fake::services()[L"Dhcp"]=SERVICE_DISABLED;fixes::fake::services()[L"Dnscache"]=SERVICE_AUTO_START;
 fixes::fake::keys()[L"HKLM\\SOFTWARE\\Classes\\.exe"][L""]=fixes::szVal(L"txtfile");
 fixes::fake::files()[fixes::nativePath(fixes::expand(L"%SystemRoot%\\System32\\drivers\\etc\\hosts"),fixes::isWow64())]="# default\r\n127.0.0.1 localhost\r\n10.0.0.5 example.test\r\n";
 HWND w=open();CHECK(until([]{return app.checked;}));pump();
 auto status=[](unsigned id){wchar_t b[32]{};ListView_GetItemText(app.list,rowOf(id),1,b,32);return std::wstring(b);};
 CHECK(status(3393)==L"Problem found"&&status(3289)==L"Problem found"&&status(9008)==L"Worth a look"&&status(9014)==L"Run if needed");
 CHECK(app.ticked.count(3393)&&app.ticked.count(3289)&&!app.ticked.count(9008)&&!app.ticked.count(9014)&&statusLevel(rowOf(3393))==3&&statusLevel(rowOf(9008))==2);
 CHECK(app.bannerTone==3&&has(app.bannerText,L"problems found on this PC")&&textOf(app.run)==L"Run "+std::to_wstring(app.ticked.size())+L" fixes"&&statusLevel(rowOf(9014))==-2);
 const auto t=textOf(app.text);CHECK(has(t,L"Why")&&has(t,L"Dhcp is disabled")&&has(t,L"txtfile")&&has(t,L"1 custom entry"));
 CHECK(fixes::fake::keys()[L"HKLM\\SOFTWARE\\Classes\\.exe"][L""].bytes==fixes::szVal(L"txtfile").bytes&&fixes::fake::services()[L"Dhcp"]==SERVICE_DISABLED); // read only
 for(auto& f:fixes::catalog())if(f.id==3289)for(auto& st:f.steps)if(st.kind==fixes::StepKind::RegistrySet&&st.regType!=REG_MULTI_SZ){ // a value that differs only by letter case is not a problem
  auto want=fixes::valText(fixes::stepVal(st));fixes::fake::keys().clear();fixes::fake::keys()[st.target][st.value]=fixes::szVal(want);CHECK(fixes::checkFix(f).health==fixes::Health::Healthy);
  for(auto& c:want)c=wchar_t(towupper(c));fixes::fake::keys()[st.target][st.value]=fixes::szVal(want);CHECK(fixes::checkFix(f).health==fixes::Health::Healthy);break;}
 closeNow(w);
 // Opened for one fix (--fix): the problems found are not ticked, so the banner points to Fix recommended instead of "ticked below".
 fresh();autoCheck=true;fixes::fake::services()[L"Dhcp"]=SERVICE_DISABLED;fixes::fake::services()[L"Dnscache"]=SERVICE_AUTO_START;fixes::fake::keys()[L"HKLM\\SOFTWARE\\Classes\\.exe"][L""]=fixes::szVal(L"txtfile");
 opts.fix=3287;w=open();CHECK(until([]{return app.checked;}));pump();
 CHECK(app.ticked.size()==1&&app.ticked.count(3287)&&app.bannerTone==3&&has(app.bannerText,L"problems found on this PC. Fix recommended ticks their fixes.")&&!has(app.bannerText,L"ticked below"));
 closeNow(w);autoCheck=false;}

static void groupColumnAndFind(){fresh();HWND w=open();
 wchar_t h[32]{};LVCOLUMNW col{};col.mask=LVCF_TEXT;col.pszText=h;col.cchTextMax=32;CHECK(ListView_GetColumn(app.list,1,&col)&&std::wstring(h)==L"Status"&&Header_GetItemCount(ListView_GetHeader(app.list))==3);
 bool sorted=!app.rows.empty();
 for(size_t i=0;i<app.rows.size();++i){wchar_t g[32]{};ListView_GetItemText(app.list,int(i),1,g,32);LVITEMW gi{};gi.mask=LVIF_GROUPID;gi.iItem=int(i);sorted=sorted&&!wcscmp(g,L"Not checked")&&ListView_GetItem(app.list,&gi)&&gi.iGroupId==category(app.rows[i]->id);
  if(i){auto&a=*app.rows[i-1],&b=*app.rows[i];sorted=sorted&&(category(a.id)<category(b.id)||(category(a.id)==category(b.id)&&_wcsicmp(a.name,b.name)<=0));}}
 CHECK(sorted&&rowOf(9006)>=0&&rowOf(9017)>=0&&rowOf(3289)>=0&&rowOf(2961)<0&&category(app.rows.front()->id)==Network&&category(app.rows.back()->id)==Ads&&ListView_GetGroupCount(app.list)==CategoryCount);
 CHECK(app.ticked.empty()&&ListView_GetNextItem(app.list,-1,LVNI_SELECTED)==-1&&checked().empty()); // no --fix: the full list, nothing selected
 const size_t total=app.rows.size();ListView_SetCheckState(app.list,rowOf(3393),TRUE);reviewNow();
 SetWindowTextW(app.find,L"SPOOL");CHECK(app.rows.size()==1&&app.rows[0]->id==9012&&has(textOf(app.note),L"1 ticked fix is hidden")&&checked().size()==1&&checked()[0]->id==3393&&app.reviewed); // case ignored; the hidden tick stays and Review keeps it
 SetWindowTextW(app.find,L"catroot2");CHECK(app.rows.size()==1&&app.rows[0]->id==9001); // matches the summary too
 SetWindowTextW(app.find,L"some websites won't");{wchar_t title[64]{};ListView_GetItemText(app.list,0,0,title,64);CHECK(app.rows.size()==1&&app.rows[0]->id==9008&&!wcscmp(title,L"Hosts File Reset"));} /* rows carry the fix name; the problem it solves still finds it */
 SetWindowTextW(app.find,L"  ");CHECK(app.rows.size()==total&&ListView_GetCheckState(app.list,rowOf(3393))&&!has(textOf(app.note),L"hidden"));
 SetWindowTextW(app.find,L"zzz");CHECK(app.rows.empty()&&has(textOf(app.note),L"No fix matches"));
 SetWindowTextW(app.find,L"");closeNow(w);
 fresh();w=open();SetWindowTextW(app.find,L"spool");CHECK(sendFix(w,L"--fix 3289")==TRUE&&ticked(3289)&&app.rows.size()>1); // Home's fix is shown even if Find hid it
 closeNow(w);
 fresh();w=open();ListView_SetCheckState(app.list,rowOf(9015),TRUE);reviewNow();CHECK(has(textOf(app.text),L"Restart needed"));answer=201;click(idRun);until([]{return !app.running;});
 CHECK(has(textOf(app.text),L"Reset Winsock only: done, 1 step. Restart needed")&&has(textOf(app.text),L"Restart Windows")&&fixes::fake::commands().size()==1);closeNow(w);
 fresh();fixes::fake::services()[L"Dhcp"]=3;w=open();ListView_SetCheckState(app.list,rowOf(3393),TRUE);reviewNow();answer=201;click(idRun);until([]{return !app.running;});CHECK(!has(textOf(app.text),L"Restart needed"));closeNow(w);
 fresh();w=open();ListView_SetCheckState(app.list,rowOf(9014),TRUE);reviewNow();fixes::fake::failAt()=3;fixes::fake::runOutput()=L"Renewing failed.\r\nAn error occurred while renewing interface Ethernet.\r\n";answer=201;click(idRun);until([]{return !app.running;}); // the third command fails after the TCP/IP reset already ran: a restart is still needed
 CHECK(has(textOf(app.text),L"Reset TCP/IP only: stopped at")&&has(textOf(app.text),L"(exit code 5: An error occurred while renewing interface Ethernet.)")&&has(textOf(app.text),L"Later steps did not run. Restart needed")&&has(textOf(app.text),L"Restart needed. Restart Windows to finish the changes above.")&&fixes::fake::commands().size()==2);
 CHECK(!undoPending()&&!IsWindowEnabled(app.undo)); // commands cannot be undone, so the status does not promise it
 closeNow(w);
 // Reset network settings already runs the TCP/IP reset: ticking both runs it once, and Run counts the reviewed fixes.
 fresh();w=open();ListView_SetCheckState(app.list,rowOf(9014),TRUE);ListView_SetCheckState(app.list,rowOf(9016),TRUE);reviewNow();
 CHECK(app.plan.size()==1&&app.plan[0].id==9016&&has(textOf(app.text),L"is included in Reset network settings")&&textOf(app.run)==L"Run 1 fix");
 answer=201;click(idRun);until([]{return !app.running;});CHECK(fixes::fake::commands().size()==4);closeNow(w);}

// 9006: its scan reads the registry, so it runs on the review worker; the findings come back with the review.
static void filterScanOffUiThread(){fresh();fixes::fake::keys()[L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\volsnap"][L"Start"]=fixes::fake::dword(3);
 const std::wstring cls=L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Class\\{A}";fixes::fake::keys()[cls][L"UpperFilters"]=fixes::multiSzVal(std::vector<std::wstring>{L"volsnap",L"Gone"});
 HWND w=open();ListView_SetCheckState(app.list,rowOf(9006),TRUE);HANDLE gate=CreateEventW(nullptr,TRUE,FALSE,nullptr);fixes::fake::regGate()=gate;
 ULONGLONG t=GetTickCount64();click(idReview);CHECK(GetTickCount64()-t<1000&&!app.reviewed&&textOf(app.text)==L"Preparing the list...");
 ListView_SetCheckState(app.list,rowOf(3393),TRUE);SetEvent(gate); // the selection changed during the scan: its result is dropped
 CHECK(until([]{return counters==0;}));pump(); // the worker has posted its result by now; dispatch it so a missing seq check would show
 CHECK(!app.reviewed&&!IsWindowEnabled(app.run)&&has(textOf(app.text),L"The selection changed"));
 ListView_SetCheckState(app.list,rowOf(3393),FALSE);ResetEvent(gate);t=GetTickCount64();click(idReview);CHECK(GetTickCount64()-t<1000&&!app.reviewed);SetEvent(gate);
 CHECK(until([]{return app.reviewed;})&&IsWindowEnabled(app.run)&&app.plan.size()==1&&app.plan[0].steps.size()==1&&has(textOf(app.text),L"UpperFilters = volsnap (now: volsnap, Gone)"));
 answer=201;click(idRun);until([]{return !app.running;});CHECK(fixes::multiSzNames(fixes::fake::keys()[cls][L"UpperFilters"]).size()==1);
 fixes::fake::regGate()=nullptr;closeNow(w);CloseHandle(gate);
 fresh();fixes::fake::keys()[L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\volsnap"][L"Start"]=fixes::fake::dword(3);fixes::fake::keys()[cls][L"UpperFilters"]=fixes::multiSzVal(std::vector<std::wstring>{L"volsnap"});
 w=open();ListView_SetCheckState(app.list,rowOf(9006),TRUE);reviewNow();CHECK(has(textOf(app.text),L"All driver classes have valid")&&app.plan.empty()&&!IsWindowEnabled(app.run));closeNow(w);} // nothing to fix: nothing to run

// Long fix names wrap between words (after a space or a slash), never inside one, and stop at three lines.
static void titleWrap(){HDC dc=GetDC(nullptr);auto old=SelectObject(dc,ui::section);const std::wstring longName=L"Cryptographic Services/SSL/Windows Update Combination Fix";
 SIZE word{};GetTextExtentPoint32W(dc,L"Cryptographic Services/",23,&word);const auto lines=titleLines(dc,longName,word.cx+2,3);std::wstring joined;bool whole=true;
 for(size_t i=0;i<lines.size();++i){joined+=(i&&joined.back()!=L'/'?L" ":L"")+lines[i];whole=whole&&!lines[i].empty();}
 CHECK(lines.size()>=2&&lines.size()<=3&&whole&&lines[0]==L"Cryptographic Services/"&&joined==longName);
 CHECK(titleLines(dc,longName,word.cx/3,3).size()==3&&titleLines(dc,L"Hosts File Reset",10000,3).size()==1&&titleLines(dc,L"",100,3).empty());
 SelectObject(dc,old);ReleaseDC(nullptr,dc);}
static void historyChoose(int id){
 driveHistory=[id](HWND w){
  CHECK(HIWORD(SendMessageW(w,DM_GETDEFID,0,0))==DC_HASDEFID&&
        LOWORD(SendMessageW(w,DM_GETDEFID,0,0))==IDCANCEL);
  const int action=IsWindowEnabled(GetDlgItem(w,id))?id:IDCANCEL;
  SendMessageW(w,WM_COMMAND,action,0);
 };
 click(idHistory);
 driveHistory=nullptr;
}
static void preview(){fresh();opts.preview=true;opts.fix=3393;HWND w=open();
 CHECK(has(textOf(app.status),L"Preview: no changes are made")&&!IsWindowEnabled(app.run)&&!IsWindowEnabled(app.undo)&&!IsWindowEnabled(app.presets[2]));
 reviewNow();CHECK(!IsWindowEnabled(app.run)&&has(textOf(app.status),L"Preview: no changes are made"));
 answer=201;click(idRun);click(idPreset+2);click(idUndo);click(idKeep);click(idRevertBtn);
 CHECK(questions==0&&!app.running&&fixes::fake::calls()==0&&fixes::fake::displayApplies()==0&&fixes::fake::displayPersists()==0&&currentWidth()==1920&&app.session.empty());
 driveHistory=[](HWND w){
  CHECK(ListView_GetItemCount(GetDlgItem(w,historyListId))==2);
  CHECK(!IsWindowEnabled(GetDlgItem(w,kUndoEarlier)));
  SendMessageW(w,WM_COMMAND,IDCANCEL,0);
 };
 click(idHistory);driveHistory=nullptr;
 CHECK(questions==0&&fixes::fake::calls()==0);
 closeNow(w);}
// A run from an earlier WayFix window, read back from the saved store, is undone from History; then nothing is left in it.
static void historyUndoesEarlierRun(){fresh();wayfix_undo::Store{}.clear();fixes::fake::services()[L"Dhcp"]=3;HWND w=open();
 {auto r=std::make_shared<wayfix_undo::Run>();r->id=job_findings::detail::newId();r->createdMs=job_findings::detail::nowMs()-60000;fixes::Saver sv{r,wayfix_undo::Store{}};
  const Fix f{9200,L"Earlier",L"",{{fixes::StepKind::ServiceStartType,L"Dhcp",L"",2}}};std::vector<journal::Entry> gone;CHECK(fixes::run(f,gone,0,&sv).ok&&fixes::fake::services()[L"Dhcp"]==2);}
 CHECK(IsWindowEnabled(app.history));
 historyChoose(IDCANCEL);CHECK(questions==0&&fixes::fake::services()[L"Dhcp"]==2);
 answer=kUndoEarlier;historyChoose(kUndoEarlier);CHECK(until([]{return !app.running;})&&fixes::fake::services()[L"Dhcp"]==3&&has(textOf(app.status),L"Everything that could be undone")&&app.earlier.empty());
 const int q=questions;historyChoose(kUndoEarlier);CHECK(questions==q&&fixes::fake::services()[L"Dhcp"]==3);
 closeNow(w);wayfix_undo::Store{}.clear();}
static void historySkipsUnavailableControlSet(){fresh();HWND w=open();
 const std::wstring windows=LR"(D:\Windows)",hive=windows+LR"(\System32\config\SYSTEM)";
 fixes::fake::keys()[hive+LR"(\Select)"][L"Current"]=fixes::fake::dword(1);
 fixes::fake::keys()[hive+LR"(\ControlSet001)"];
 CHECK(fixes::offline::open(windows)==0);
 auto r=std::make_shared<wayfix_undo::Run>();r->createdMs=job_findings::detail::nowMs();
 r->pe=true;r->hiveIdentity=fixes::offline::currentIdentity();
 auto change=std::make_shared<wayfix_undo::Change>();
 change->state=wayfix_undo::State::Done;change->kind=wayfix_undo::Kind::Registry;
 change->target=LR"(HKLM\SYSTEM\ControlSet003\Fixture)";r->changes.push_back(change);
 CHECK(!canUndoRun(*r)&&has(historyTitle(*r),L"job log only"));
 undoRun(r);
 CHECK(!questions&&!app.running&&app.earlier.empty());
 auto available=std::make_shared<wayfix_undo::Change>(*change);
 available->target=LR"(HKLM\SYSTEM\ControlSet001\Fixture)";r->changes.push_back(available);
 CHECK(canUndoRun(*r)&&has(historyTitle(*r),L"(1 change to undo)"));
 CHECK(fixes::offline::close()==0);closeNow(w);}
// The newest saved run is viewable after expiry, and expiry during confirmation still blocks Undo.
static void historyRespectsUndoLimit(){fresh();wayfix_undo::Store store;store.clear();fixes::fake::services()[L"Dhcp"]=3;HWND w=open();
 const auto now=job_findings::detail::nowMs();constexpr std::uint64_t day=86400000;
 auto r=std::make_shared<wayfix_undo::Run>();r->id=job_findings::detail::newId();r->createdMs=now-29*day;
 {fixes::Saver sv{r,store};const Fix f{9200,L"Earlier",L"",{{fixes::StepKind::ServiceStartType,L"Dhcp",L"",2}}};std::vector<journal::Entry> gone;
  CHECK(fixes::run(f,gone,0,&sv).ok);}
 CHECK(canUndoRun(*r));
 answer=kUndoEarlier;duringAsk=[]{
  if(questions==1){auto run=wayfix_undo::Store{}.runs().front();run->createdMs-=2*86400000ull;}
 };
 historyChoose(kUndoEarlier);duringAsk=nullptr;
 CHECK(questions==1&&!app.running&&fixes::fake::services()[L"Dhcp"]==2&&has(textOf(app.status),L"no longer available"));
 CHECK(!canUndoRun(*r)&&has(wayfix_undo::title(*r,false),L"job log only"));
 historyChoose(kUndoEarlier);
 CHECK(questions==1&&!app.running&&fixes::fake::services()[L"Dhcp"]==2);
 closeNow(w);store.clear();}
// A scanned fix (Image Hijack Removal): Apply runs what Review showed, and refuses when the scan finds something else by then.
static void scannedFixReviewThenApply(){fresh();HWND w=open();namespace fk=fixes::fake;
 const std::wstring ifeo=L"HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options";
 fk::keys()[ifeo+L"\\taskmgr.exe"][L"Debugger"]=fixes::stepVal({fixes::StepKind::RegistrySet,L"",L"",0,L"C:\\x.exe"});
 ListView_SetCheckState(app.list,rowOf(fixes::kHijackFix),TRUE);reviewNow();CHECK(has(app.reviewText,L"taskmgr.exe\\Debugger"));
 fk::keys()[ifeo+L"\\sethc.exe"][L"Debugger"]=fixes::stepVal({fixes::StepKind::RegistrySet,L"",L"",0,L"cmd.exe"}); // added after Review
 answer=kApply;click(idRun);CHECK(until([]{return !app.running;})&&has(textOf(app.status),L"what Review found has changed")&&fk::keys()[ifeo+L"\\taskmgr.exe"].count(L"Debugger"));
 reviewNow();answer=kApply;click(idRun);CHECK(until([]{return !app.running;})&&fk::keys()[ifeo+L"\\taskmgr.exe"].empty()&&fk::keys()[ifeo+L"\\sethc.exe"].empty());
 closeNow(w);}
// Ghost Device Cleanup: only the ticked device is removed; Cancel in the picker starts no review.
static void ghostDevicesOnlyTicked(){fresh();namespace fk=fixes::fake;fk::ghostList()={{L"USB\\VID_1&PID_2\\A1",L"Old stick",L"USB"},{L"HID\\X\\1",L"Old mouse",L"HIDClass"}};HWND w=open();
 ghostPicker=[](const std::vector<fixes::Ghost>&all,std::vector<std::wstring>&ids){CHECK(all.size()==2&&all[0].cls==L"HIDClass");ids={all[1].id};return true;};
 ListView_SetCheckState(app.list,rowOf(fixes::kGhostFix),TRUE);reviewNow();CHECK(has(app.reviewText,L"pnputil.exe\" /remove-device \"USB\\VID_1&PID_2\\A1\"")&&!has(app.reviewText,L"HID\\X\\1"));
 fk::commands().clear();answer=kApply;click(idRun);CHECK(until([]{return !app.running;})&&fk::commands().size()==1&&has(fk::commands()[0],L"USB\\VID_1&PID_2\\A1"));
 ghostPicker=[](const std::vector<fixes::Ghost>&,std::vector<std::wstring>&){return false;};app.reviewed=false;click(idReview);pump();CHECK(!app.reviewed);
 ghostPicker=nullptr;closeNow(w);}
// System File Repair: DISM cannot download, WayFix offers Windows media, and the second run uses the matching image.
static void systemFileRepairOffersMedia(){fresh();HWND w=open();namespace fk=fixes::fake;
 fk::outputs().push_back({L"/RestoreHealth /NoRestart",{{L"[==  40.0%  ]",L"Error: 0x800f081f"},0x800F081F,nullptr}});
 ListView_SetCheckState(app.list,rowOf(fixes::kSystemFileRepair),TRUE);reviewNow();CHECK(has(app.reviewText,L"DISM RestoreHealth, then SFC")&&has(app.reviewText,L"cannot be undone"));
 answer=kApply;duringAsk=[]{if(questions!=2)return;answer=kUseMedia; // the second question is the media offer: the ISO is mounted now
  fk::files()[L"E:\\sources\\install.wim"]="wim";
  fk::outputs().push_back({L"/Get-CurrentEdition",{{L"Image Version: 10.0.22631.1\r\nCurrent Edition : Professional\r\n"},0,nullptr}});
  fk::outputs().push_back({L"/Index:1",{{L"Edition : Professional\r\nVersion : 10.0.22631\r\n"},0,nullptr}});
  fk::outputs().push_back({L"/scannow",{{L"Verification 100% complete."},0,[]{fk::files()[L"C:\\Windows\\Logs\\CBS\\CBS.log"]="[SR] Verify complete\r\n";}}});};
 click(idRun);
 CHECK(until([]{return !app.running;})&&questions==2&&lastInstruction==L"Use Windows media?"&&lastYes==L"Use media");
 size_t withMedia=0;for(auto&c:fk::commands())if(c.find(L"/Source:WIM:E:\\sources\\install.wim:1 /LimitAccess")!=std::wstring::npos)++withMedia;
 CHECK(withMedia==1);CHECK(has(textOf(app.text),L"System File Repair: done, 1 step. No problems found."));CHECK(has(textOf(app.status),L"Done."));
 duringAsk=nullptr;closeNow(w);fixes::repair::useMedia=false;}
// Switching Home jobs while Apply is running must leave both findings with the original job.
static void findingsStayWithStartingJob(){fresh();job_findings::Store store;store.clear();
 wchar_t temp[MAX_PATH]{},previous[32768]{};
 const DWORD count=GetTempPathW(MAX_PATH,temp);
 CHECK(count&&count<MAX_PATH);if(!count||count>=MAX_PATH)return;
 const std::wstring local=std::wstring(temp)+L"WayFix-job-"+std::to_wstring(GetCurrentProcessId());
 const BOOL created=CreateDirectoryW(local.c_str(),nullptr);
 CHECK(created);if(!created)return;
 const DWORD previousSize=GetEnvironmentVariableW(L"LOCALAPPDATA",previous,DWORD(std::size(previous)));
 const BOOL isolated=previousSize<std::size(previous)&&SetEnvironmentVariableW(L"LOCALAPPDATA",local.c_str());
 CHECK(isolated);if(!isolated){RemoveDirectoryW(local.c_str());return;}

 const std::wstring jobA(32,L'a'),jobB(32,L'b');
 opts.fix=3393;opts.from=std::wstring(32,L'c');
 fixes::fake::services()[L"Dhcp"]=3;
 CHECK(job_findings::setCurrentJob(jobA)&&job_findings::currentJob()==jobA);
 HWND w=open();testGate=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 CHECK(testGate!=nullptr);
 if(testGate){
  ListView_SetCheckState(app.list,rowOf(3393),TRUE);ListView_SetCheckState(app.list,rowOf(3289),TRUE);
  reviewNow();answer=kApply;click(idRun);
  CHECK(app.running&&store.load(jobA).findings.empty());
  CHECK(job_findings::setCurrentJob(jobB)&&job_findings::currentJob()==jobB);
  SetEvent(testGate);
  CHECK(until([]{return !app.running;})&&app.outcomes.size()==2);
  const auto fromA=store.load(jobA).findings,fromB=store.load(jobB).findings;
  CHECK(fromA.size()==2&&fromB.empty());
  size_t linked=0;
  for(const auto& f:fromA){
   if(f.summary.find(L"Restore network services")==0){
    ++linked;CHECK(f.related==std::vector<std::wstring>{opts.from});
   }else CHECK(f.related.empty());
  }
  CHECK(linked==1);
  closeNow(w);CloseHandle(testGate);testGate=nullptr;
 }else closeNow(w);
 const auto settings=waymark_local::settingsFile();
 CHECK(SetEnvironmentVariableW(L"LOCALAPPDATA",previousSize?previous:nullptr));
 DeleteFileW(settings.c_str());RemoveDirectoryW((local+L"\\Waymark").c_str());RemoveDirectoryW(local.c_str());
 store.clear();wayfix_undo::Store{}.clear();
}
// A run applied in this window is saved too, but History leaves its Undo to Undo all.
static void historyLeavesOwnRunToUndoAll(){fresh();wayfix_undo::Store{}.clear();fixes::fake::services()[L"Dhcp"]=3;HWND w=open();
 ListView_SetCheckState(app.list,rowOf(3393),TRUE);reviewNow();answer=201;click(idRun);until([]{return !app.running;});
 CHECK(app.current&&!app.current->changes.empty()&&app.current->fixes.size()==1&&app.current->fixes[0].ran&&app.current->fixes[0].ok);
 answer=kUndoEarlier;const int before=questions;historyChoose(kUndoEarlier);CHECK(questions==before&&fixes::fake::services()[L"Dhcp"]==2);
 answer=kUndoAll;click(idUndo);CHECK(until([]{return !app.running;})&&fixes::fake::services()[L"Dhcp"]==3&&wayfix_undo::open(*app.current)==0);
 closeNow(w);wayfix_undo::Store{}.clear();}

static void cleanupRefusesRedirectedParent(){
 plantJunction();
 const auto ordinary=victimDir()+L"\\ordinary";
 const auto keep=ordinary+L"\\keep.txt";
 const bool directory=CreateDirectoryW(ordinary.c_str(),nullptr)!=FALSE;
 const auto file=directory?CreateFileW(keep.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr):INVALID_HANDLE_VALUE;
 if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
 CHECK(junctionPlanted()&&file!=INVALID_HANDLE_VALUE);
 if(junctionPlanted()&&file!=INVALID_HANDLE_VALUE){
  const DWORD error=fixes::sys::fileClear(backupDir()+L"\\ordinary");
  if(error!=ERROR_REPARSE_POINT_ENCOUNTERED)std::printf("redirected cleanup Windows error %lu\n",error);
  CHECK(error==ERROR_REPARSE_POINT_ENCOUNTERED);
  CHECK(GetFileAttributesW(keep.c_str())!=INVALID_FILE_ATTRIBUTES);
 }
 DeleteFileW(keep.c_str());RemoveDirectoryW(ordinary.c_str());removePlanted();
}
static void overviewExposesWholeExplanation(){
 fresh();opts.preview=true;HWND w=open();
 const auto* fix=app.all.front();
 std::wstring why;
 for(int i=0;i<90;++i)why+=L"Review this Windows setting. ";
 why+=L"The administrator may also have configured it.";
 std::map<unsigned,fixes::Check> checks;checks[fix->id]={fixes::Health::Warning,why};
 SendMessageW(w,msgCheck,0,reinterpret_cast<LPARAM>(new decltype(checks)(checks)));
 MINMAXINFO limits{};SendMessageW(w,WM_GETMINMAXINFO,0,reinterpret_cast<LPARAM>(&limits));
 SetWindowPos(w,nullptr,0,0,limits.ptMinTrackSize.x,limits.ptMinTrackSize.y,SWP_NOZORDER|SWP_NOMOVE);
 HWND overview=GetDlgItem(w,38);
 const LONG_PTR style=GetWindowLongPtrW(overview,GWL_STYLE);
 CHECK((style&(WS_VISIBLE|WS_TABSTOP|WS_VSCROLL))==(WS_VISIBLE|WS_TABSTOP|WS_VSCROLL));
 RECT pane{},footer{};
 GetClientRect(overview,&pane);GetClientRect(app.status,&footer);
 CHECK(pane.right-ui::d(34)>=ui::textPx(overview,ui::captionFont,L"Review this Windows setting."));
 CHECK(footer.right>=ui::textPx(app.status,ui::body,L"Preview: no changes are made"));
 const int length=GetWindowTextLengthW(overview);
 std::wstring text(size_t(length)+1,L'\0');GetWindowTextW(overview,text.data(),length+1);
 CHECK(text.find(why)!=text.npos);
 SCROLLINFO scroll{sizeof(scroll),SIF_RANGE|SIF_PAGE|SIF_POS};
 CHECK(GetScrollInfo(overview,SB_VERT,&scroll)&&scroll.nMin==0&&scroll.nPos==0&&scroll.nMax>=int(scroll.nPage));
 SendMessageW(overview,WM_KEYDOWN,VK_NEXT,0);
 CHECK(GetScrollInfo(overview,SB_VERT,&scroll)&&scroll.nPos>0);
 SendMessageW(overview,WM_KEYDOWN,VK_END,0);
 CHECK(GetScrollInfo(overview,SB_VERT,&scroll)&&scroll.nPos==scroll.nMax-int(scroll.nPage)+1);
 SendMessageW(overview,WM_KEYDOWN,VK_HOME,0);
 CHECK(GetScrollInfo(overview,SB_VERT,&scroll)&&scroll.nPos==0);
 closeNow(w);
}
static void historyReachesOlderRuns(){
 fresh();wayfix_undo::Store store;store.clear();
 for(size_t i=0;i<11;++i){
  auto run=std::make_shared<wayfix_undo::Run>();run->id=job_findings::detail::newId();
  run->createdMs=job_findings::detail::nowMs()-i*1000;
  wayfix_undo::FixRun fix;fix.name=L"Fixture repair";fix.ran=fix.ok=true;run->fixes.push_back(fix);store.save(run);
 }
 HWND w=open();bool shown=false;
 driveHistory=[&](HWND history){
  shown=true;
  HWND list=GetDlgItem(history,historyListId);
  CHECK(ListView_GetItemCount(list)==10&&Header_GetItemCount(ListView_GetHeader(list))==4);
  CHECK(ui::body==(HFONT)SendMessageW(list,WM_GETFONT,0,0));
  CHECK(GetWindowLongPtrW(list,GWL_STYLE)&WS_TABSTOP);
  const auto cell=[&](int col){wchar_t text[80]{};ListView_GetItemText(list,0,col,text,80);return std::wstring(text);};
  CHECK(!cell(0).empty()&&cell(1)==L"Fixture repair"&&cell(2)==L"Unavailable"&&cell(3)==L"Completed");
  CHECK(IsWindowEnabled(GetDlgItem(history,kOlderRuns))&&!IsWindowEnabled(GetDlgItem(history,kNewerRuns)));
  SendMessageW(history,WM_COMMAND,kOlderRuns,0);
  CHECK(ListView_GetItemCount(list)==1&&!IsWindowEnabled(GetDlgItem(history,kOlderRuns))&&IsWindowEnabled(GetDlgItem(history,kNewerRuns)));
  SendMessageW(history,WM_COMMAND,kNewerRuns,0);
  CHECK(ListView_GetItemCount(list)==10&&IsWindowEnabled(GetDlgItem(history,kOlderRuns)));
  const bool contrast=ui::highContrast;ui::highContrast=true;refreshHistoryTheme();
  CHECK(ListView_GetBkColor(list)==ui::white&&ListView_GetTextColor(list)==ui::ink);ui::highContrast=contrast;
  CHECK(LOWORD(SendMessageW(history,DM_GETDEFID,0,0))==IDCANCEL);
  SendMessageW(history,WM_COMMAND,IDCANCEL,0);
 };
 showHistory();driveHistory=nullptr;
 CHECK(shown);closeNow(w);store.clear();
}
static void validationRunsOffUiThread(){
 fresh();namespace fk=fixes::fake;
 HWND w=open();
 fk::outputs().push_back({L"/enum {current}",{{L"safeboot minimal\r\n"},0,{}}});
 ListView_SetCheckState(app.list,rowOf(fixes::kSafeModeFix),TRUE);reviewNow();
 auto entry=CreateEventW(nullptr,TRUE,FALSE,nullptr),release=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 std::atomic<DWORD> scanThread{0};
 fk::outputs().front().second.during=[&]{scanThread=GetCurrentThreadId();SetEvent(entry);WaitForSingleObject(release,1000);};
 answer=kApply;click(idRun);
 CHECK(WaitForSingleObject(entry,2000)==WAIT_OBJECT_0&&scanThread!=GetCurrentThreadId()&&app.running);
 CHECK(has(textOf(app.status),L"Checking that the reviewed changes"));
 SetEvent(release);CHECK(until([]{return !app.running;}));
 CloseHandle(release);CloseHandle(entry);closeNow(w);
}
static void closesAfterRegistryReader(){
 fresh();namespace fk=fixes::fake;
 CHECK(fixes::offline::open(L"D:\\Windows")==0);
 HWND w=open();
 auto release=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 auto entered=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 std::atomic<bool> drained{false};
 fk::outputs().push_back({L"/enum {current}",{{},0,[&]{SetEvent(entered);WaitForSingleObject(release,2000);drained=true;}}});
 startCheck();CHECK(WaitForSingleObject(entered,2000)==WAIT_OBJECT_0);
 std::thread unblock([&]{Sleep(60);SetEvent(release);});
 // The fake read is active when the close starts, and must finish before the hives go away.
 fk::beforeUnload()=[&]{CHECK(drained);};
 SendMessageW(w,WM_CLOSE,0,0);
 unblock.join();CHECK(drained&&!IsWindow(w)&&fk::hives().empty());
 fk::beforeUnload()={};CloseHandle(entered);CloseHandle(release);
}

int main(){ui::awareness();INITCOMMONCONTROLSEX icc{sizeof(icc),ICC_LISTVIEW_CLASSES|ICC_PROGRESS_CLASS|ICC_STANDARD_CLASSES};InitCommonControlsEx(&icc);CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
 cleanupRefusesRedirectedParent();overviewExposesWholeExplanation();historyReachesOlderRuns();validationRunsOffUiThread();closesAfterRegistryReader();
 tabOrderAndLayout();checkThisPc();historyUndoesEarlierRun();historySkipsUnavailableControlSet();historyRespectsUndoLimit();historyLeavesOwnRunToUndoAll();findingsStayWithStartingJob();systemFileRepairOffersMedia();scannedFixReviewThenApply();ghostDevicesOnlyTicked();gates();runUndoAndBackup();undoProgressAndFailure();preselect();optionalClearing();closeDuringRun();closeDuringCountdown();closeWithUndoPending();optionBoxesAndUndoColumn();lostOutcomeStillReported();reviewListBuiltOffUiThread();copyDataPreselectsFix();copyDataValidatesPayload();applyAfterPlanClearedDoesNothing();stopAndCloseWarnsWhenUndoPending();groupColumnAndFind();filterScanOffUiThread();titleWrap();preview();
 ui::cleanup();std::printf(failures?"FAIL: %d windows_fixes ui checks failed\n":"PASS: windows_fixes ui lifecycle (hidden window, fake core)\n",failures);return failures?1:0;}
#endif
