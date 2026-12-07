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
namespace {
using fixes::Fix;
constexpr int idDisplayMore=60;
constexpr int idHead=1,idSub=2,idList=10,idOption=11,idOption2=17,idText=12,idReview=13,idRun=14,idUndo=15,idMonitor=16,idPreset=20,idKeep=24,idRevertBtn=25,idCard=26,idStatus=27,idCountdown=28,idDisplay=29,idFind=30,idFindLabel=31,idNote=32,idBanner=33,idDetail=35,idRecommend=36,kFilterFix=9006,kStop=200,kApply=201,kUndoAll=202,kClose=203;
constexpr UINT msgFix=WM_APP+1,msgDone=WM_APP+2,msgCount=WM_APP+3,msgReview=WM_APP+4,msgCheck=WM_APP+5,msgUndoProgress=WM_APP+6;constexpr UINT_PTR timerCountdown=2;
constexpr ULONG_PTR kFixTag=0x57465831; // "WFX1": WM_COPYDATA from Home carrying "--fix <id>" (UTF-16) to a window that is already open
constexpr const wchar_t*optionText=L"Also unhide hidden items in user folders";
struct Options{unsigned fix=0;bool preview=false;UINT dpi=0;}; // dpi: only the inert preview build honours --dpi, for screenshots
Options opts;
struct Monitor{std::wstring device,label;};
struct App{
 HWND window=nullptr,head=nullptr,sub=nullptr,list=nullptr,option=nullptr,option2=nullptr,text=nullptr,review=nullptr,run=nullptr,undo=nullptr,displayTitle=nullptr,countdown=nullptr,monitor=nullptr,presets[4]{},keep=nullptr,revertBtn=nullptr,card=nullptr,status=nullptr,find=nullptr,findLabel=nullptr,note=nullptr;
 std::vector<const Fix*> all,rows;std::set<unsigned> ticked;std::vector<Monitor> monitors; // all: every listed fix, sorted; rows: those Find shows; ticked: ids ticked, whether or not Find shows them
 std::vector<Fix> plan;std::wstring reviewText;unsigned planOptions=0;bool counted=false,counting=false,reviewed=false,loading=false,running=false,closeAfterRun=false;int countSeq=0,reviewSeq=0; // countSeq/reviewSeq: a count or review result counts only while it matches
 std::vector<journal::Entry> session;std::vector<fixes::Outcome> outcomes,lost;HANDLE thread=nullptr; // lost: outcomes whose message could not be posted
 size_t undoTotal=0,undoDone=0; // undoTotal also identifies the operation while the worker owns the session
 fixes::display::Revert revert;int preset=-1;
 std::map<unsigned,fixes::Check> health;bool checking=false,checked=false;
 HWND banner=nullptr,detail=nullptr,recommend=nullptr;size_t nProblem=0,nWarn=0,nOk=0;bool holdText=false;std::wstring bannerText;int bannerTone=0; // nProblem/nWarn/nOk: Check this PC totals; holdText: the right panel shows review or run text, not the selected fix
 // one status banner under the header, count first // Check this PC: read once when the window opens
} app;
std::atomic<bool> cancelRun{false};std::atomic<int> counters{0};std::mutex lostLock,sessionLock; // counters: unhide counts and review builds still running; sessionLock: the worker adds to app.session while a run is open
int rowOf(unsigned id){for(size_t i=0;i<app.rows.size();++i)if(app.rows[i]->id==id)return int(i);return -1;}
std::wstring windowText(HWND c){wchar_t b[256]{};GetWindowTextW(c,b,256);return b;}
void setStatus(const std::wstring&m){SetWindowTextW(app.status,(opts.preview?L"Preview: no changes are made"+(m.empty()?std::wstring():L" - "+m):m).c_str());}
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
bool overviewShown=false; // the side panel holds Check this PC's findings, drawn as the On this PC card while no fix is selected
void refreshPane(){if(!app.detail)return;const bool d=!app.running&&!app.holdText&&(selectedFix()!=nullptr||overviewShown);ShowWindow(app.detail,d?SW_SHOWNA:SW_HIDE);if(!app.running)ShowWindow(app.text,d?SW_HIDE:SW_SHOWNA);if(d)InvalidateRect(app.detail,nullptr,FALSE);}
void sync(){const bool idle=!app.running;{const size_t n=problemIds().size();SetWindowTextW(app.recommend,n?(L"Fix recommended ("+std::to_wstring(n)+L")").c_str():L"Fix recommended");EnableWindow(app.recommend,idle&&app.checked&&n>0);if(n&&app.checked&&app.ticked.empty())SetPropW(app.recommend,L"WaymarkPrimary",(HANDLE)1);else RemovePropW(app.recommend,L"WaymarkPrimary");InvalidateRect(app.recommend,nullptr,FALSE);}{const size_t n=app.reviewed?app.plan.size():app.ticked.size();SetWindowTextW(app.run,n?(L"Run "+std::to_wstring(n)+(n==1?L" fix":L" fixes")).c_str():L"Run");}EnableWindow(app.review,idle);EnableWindow(app.run,canRun());
 {const bool runStep=app.running||canRun();const size_t n=app.ticked.size();const HWND leaving=runStep?app.review:app.run,arriving=runStep?app.run:app.review;const bool hadFocus=GetFocus()==leaving;ShowWindow(app.run,runStep?SW_SHOWNA:SW_HIDE);ShowWindow(app.review,runStep?SW_HIDE:SW_SHOWNA);if(hadFocus&&IsWindowEnabled(arriving))SetFocus(arriving); // a hidden button cannot keep the keyboard
  
  SetWindowTextW(app.review,n?(L"Review "+std::to_wstring(n)+(n==1?L" fix":L" fixes")).c_str():L"Review changes");
  if(n)SetPropW(app.review,L"WaymarkPrimary",(HANDLE)1);else RemovePropW(app.review,L"WaymarkPrimary");InvalidateRect(app.review,nullptr,FALSE);}EnableWindow(app.undo,idle&&!opts.preview&&journal::undoable(app.session)>0);EnableWindow(app.list,idle);
 for(HWND c:{app.option,app.option2})EnableWindow(c,idle&&on3287());}
// The Undo cell of 3287 follows the chosen options: only option 2 (remove the rogue .com files) makes it permanent.
void refreshUndoCell(){const int r=rowOf(3287);if(r>=0)ListView_SetItemText(app.list,r,2,const_cast<wchar_t*>(fixes::undoable(*app.rows[size_t(r)],optionsChosen())?L"Undo":L"No undo"));}
// Option 1 of 3287: how many files it would unhide. Counted on a worker thread on first selection (and after a run), never at window start.
void invalidateCount(){++app.countSeq;app.counted=app.counting=false;}
DWORD WINAPI counter(void*p){std::unique_ptr<std::pair<HWND,WPARAM>> job(static_cast<std::pair<HWND,WPARAM>*>(p));size_t n=0;
 for(auto&f:fixes::catalog())if(f.id==3287)for(auto&s:f.steps)if(s.kind==fixes::StepKind::FileAttributes&&s.option==1)n+=fixes::affectedCount(s);
 PostMessageW(job->first,msgCount,job->second,LPARAM(n));--counters;return 0;}
// Check this PC: reads every fix once, off the UI thread, and changes nothing.
DWORD WINAPI checker(void*p){auto*r=new std::map<unsigned,fixes::Check>;for(auto&f:fixes::catalog())if(!f.steps.empty()||f.id==kFilterFix)(*r)[f.id]=fixes::checkFix(f);
 if(!PostMessageW(static_cast<HWND>(p),msgCheck,0,reinterpret_cast<LPARAM>(r)))delete r;--counters;return 0;}
bool autoCheck=true; // the UI fixture turns it off so other tests start from an unchecked list
void startCheck(){app.checking=true;++counters;HANDLE h=CreateThread(nullptr,0,checker,app.window,0,nullptr);if(h)CloseHandle(h);else{--counters;app.checking=false;}}
void countFiles(){invalidateCount();app.counting=true;SetWindowTextW(app.option,L"Counting files...");++counters;
 auto*job=new std::pair<HWND,WPARAM>(app.window,WPARAM(app.countSeq));HANDLE h=CreateThread(nullptr,0,counter,job,0,nullptr);
 if(h)CloseHandle(h);else{delete job;--counters;app.counting=false;SetWindowTextW(app.option,optionText);}}
void ensureCount(){if(on3287()&&!app.counted&&!app.counting)countFiles();}
void recount(){invalidateCount();if(on3287())countFiles();}
// Ignored while a run owns the plan; unticking 3287 clears its option boxes and drops any count still pending.
void layout();bool optionsShown=true;
const std::pair<wchar_t,COLORREF> catStyle[]={{wchar_t(0xE774),RGB(0,103,192)},{wchar_t(0xE895),RGB(196,89,17)},{wchar_t(0xE8B7),RGB(0,128,128)},{wchar_t(0xE9F5),RGB(96,108,122)},{wchar_t(0xE749),RGB(46,125,50)},{wchar_t(0xE789),RGB(126,87,194)}}; /* one per Category, Ads included */
void groupIcons(){grouped::icons(app.list,{catStyle[0],catStyle[1],catStyle[2],catStyle[3],catStyle[4],catStyle[5]});} // one per category, in the same order
void selectionChanged(){if(app.loading||app.running)return;
 ++app.reviewSeq; // a review still being built no longer applies
 if(!on3287()){for(HWND c:{app.option,app.option2}){SendMessageW(c,BM_SETCHECK,BST_UNCHECKED,0);InvalidateRect(c,nullptr,FALSE);}if(app.counted||app.counting){invalidateCount();SetWindowTextW(app.option,optionText);}}
 app.reviewed=false;app.holdText=false;app.plan.clear();overviewShown=false;SetWindowTextW(app.text,L"The selection changed. Choose Review to see exactly what will change.");refreshUndoCell();sync();refreshPane();if(on3287()!=optionsShown)layout();} // the two options take room only while the fix they belong to is ticked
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
 switch(it->second.health){case fixes::Health::Problem:return L"Problem found";case fixes::Health::Warning:return L"Worth a look";case fixes::Health::Healthy:return L"OK";default:return L"Run if needed";}}
inline int toneOf(unsigned id){auto it=app.health.find(id);if(!app.checked||it==app.health.end())return -1;switch(it->second.health){case fixes::Health::Problem:return 3;case fixes::Health::Warning:return 2;case fixes::Health::Healthy:return 1;default:return -2;}} // Run if needed: quiet, not a pill
inline int statusLevel(int row){return row<0||size_t(row)>=app.rows.size()?-1:toneOf(app.rows[size_t(row)]->id);}
// People find a fix by what it repairs: the category is the list group and sets the order.
enum Category{Network,Update,Files,Services,Printing,Ads,CategoryCount};
static_assert(sizeof(catStyle)/sizeof(catStyle[0])==CategoryCount,"one category icon per Category");
inline int category(unsigned id){switch(id){case 3393:case 9008:case 9014:case 9015:case 9016:return Network;case 9001:case 9002:case 9003:return Update;case 3287:case 3289:return Files;case 9012:return Printing;case 9019:return Ads;default:return Services;}}
inline const wchar_t* categoryName(int c){static const wchar_t* n[]={L"Network",L"Windows Update and security",L"Files and associations",L"Services and drivers",L"Printing",L"Ads and suggestions"};return n[std::clamp(c,0,CategoryCount-1)];}
void sortAll(){if(!app.all.empty())return;auto rank=[](const Fix&f){return category(f.id);};
 for(auto&f:fixes::catalog())if(!f.steps.empty()||f.id==kFilterFix)app.all.push_back(&f);
 std::stable_sort(app.all.begin(),app.all.end(),[&](const Fix*a,const Fix*b){return rank(*a)!=rank(*b)?rank(*a)<rank(*b):_wcsicmp(a->name,b->name)<0;});}
// Find matches the name or the summary, ignoring case. Ticks live in app.ticked, so rows Find hides stay ticked and Review still includes them.
// Rows are titled with the fix's own name; the problem it solves is shown under "Use it when" and is searchable. Empty when the name already says it.
const wchar_t* symptom(const Fix& f){switch(f.id){
 case 3289:return L"Programs won't open.";case 3287:return L"Files or folders are hidden.";case 3391:return L"Windows services won't start.";
 case 3393:return L"Network services won't start.";case 9001:return L"Websites or Windows Update show certificate errors.";case 9002:return L"Windows Update fails.";
 case 9003:return L"Windows Update still fails after the Windows Update Fix.";case 9006:return L"A drive or device is missing.";case 9008:return L"Some websites won't open.";
 case 9012:return L"Printing is stuck.";case 9014:case 9015:return L"There is no internet connection.";
 case 9016:return L"There is no internet connection, and resetting TCP/IP or Winsock alone did not help.";case 9017:return L"Programs won't install.";}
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
bool undoPending(){std::lock_guard<std::mutex> g(sessionLock);return journal::undoable(app.session)>0;}
bool confirmClose(){std::wstring content=L"The fix that is running finishes first, later fixes do not start, and changes already made stay in place. Choose Keep running to let it finish and see the result.";
 if(undoPending())content+=L" Undo all is not possible after closing.";
 return ask(L"Stop WayFix and close?",content.c_str(),L"",{kStop,L"Stop after the current fix and close"},L"Keep running")==kStop;}

// The review text walks folders (the 3287 file listing), so a worker builds it from a copy of the plan and posts it back as a heap wstring
// that the window deletes; msgReview carries the reviewSeq it was asked for, and a stale result is dropped.
// 9006 has no fixed steps: the same worker scans the registry for it (never the UI thread) and hands the steps back with the text, so Run uses what Review showed.
struct ReviewJob{HWND window;WPARAM seq;std::vector<Fix> plan;std::vector<std::wstring> idle;unsigned options;std::vector<std::wstring> merged;};
struct ReviewResult{std::wstring text;bool scanned=false;std::vector<fixes::Step> filter;};
DWORD WINAPI reviewer(void*p){std::unique_ptr<ReviewJob> j(static_cast<ReviewJob*>(p));auto*r=new ReviewResult;
 for(auto&f:j->plan)if(f.id==kFilterFix){f.steps=fixes::filterSteps();r->filter=f.steps;r->scanned=true;}
 std::vector<const Fix*> chosen;for(auto&f:j->plan)chosen.push_back(&f);
 r->text=fixes::review(chosen,j->options);
 for(auto&n:j->idle)r->text+=n+L"\r\n  Nothing to change. Tick one of the options under the list to include it.\r\n\r\n";
 for(auto&n:j->merged)r->text+=n+L"\r\n";
 std::wstring restart;for(auto&f:j->plan)if(f.restartNeeded&&!f.steps.empty())restart+=(restart.empty()?L"":L", ")+std::wstring(f.name);
 if(!restart.empty())r->text+=L"Restart needed after: "+restart+L"\r\n";
 if(r->text.empty())r->text=L"Tick at least one fix, then choose Review.";
 if(!PostMessageW(j->window,msgReview,j->seq,reinterpret_cast<LPARAM>(r)))delete r;--counters;return 0;}
void showReview(){app.plan.clear();app.planOptions=optionsChosen();std::vector<std::wstring> idle,merged;
 // Reset network settings (9016) already runs every Reset TCP/IP only (9014) command: the two together run them once.
 const auto all=checked();const bool network=std::any_of(all.begin(),all.end(),[](const Fix*f){return f->id==9016;});
 for(auto*f:all){if(network&&f->id==9014){merged.push_back(std::wstring(f->name)+L" is included in Reset network settings, so its commands run once.");continue;}Fix c=*f;c.steps.erase(std::remove_if(c.steps.begin(),c.steps.end(),[](const fixes::Step&s){return !fixes::runs(s,app.planOptions);}),c.steps.end());if(c.steps.empty()&&c.id!=kFilterFix)idle.push_back(c.name);else app.plan.push_back(std::move(c));}
 app.reviewed=false;app.holdText=true;refreshPane();++app.reviewSeq;overviewShown=false;SetWindowTextW(app.text,L"Preparing the list...");sync();setStatus(L"Preparing the list...");
 auto*job=new ReviewJob{app.window,WPARAM(app.reviewSeq),app.plan,std::move(idle),app.planOptions,std::move(merged)};++counters;
 HANDLE h=CreateThread(nullptr,0,reviewer,job,0,nullptr);if(h)CloseHandle(h);else reviewer(job);} // no thread: build it here (the result still arrives as a message)
progress_card::Card runCard(){using namespace progress_card;Card c;
 if(app.undoTotal){
  c.title=L"Undoing changes";
  c.detail=std::to_wstring(app.undoDone)+L" of "+std::to_wstring(app.undoTotal)+L" entries processed";
  c.permille=int(app.undoDone*1000/app.undoTotal);
  return c;
 }
 const size_t total=app.plan.size(),done=app.outcomes.size();c.permille=total?int(done*1000/total):0;
 if(done<total)c.title=std::wstring(L"Applying ")+app.plan[done].name;c.detail=L"Fix "+std::to_wstring(std::min(done+1,total))+L" of "+std::to_wstring(total);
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
  for(size_t i=app.session.size();i-->0;){
   auto& entry=app.session[i];
   if(entry.undone||entry.kind==journal::Permanent)continue;
   failed=journal::undo(entry);
   PostMessageW(app.window,msgUndoProgress,++completed,0);
   // Earlier entries can touch the same setting. Retry this entry before changing older state.
   if(failed)break;
  }
  PostMessageW(app.window,msgDone,0,LPARAM(failed));return 0;
 }
 for(size_t i=0;i<app.plan.size();++i){
#ifdef WINDOWS_FIXES_TEST
  if(testGate)WaitForSingleObject(testGate,10000);
#endif
  if(cancelRun)break;std::vector<journal::Entry> done;auto*o=new fixes::Outcome(fixes::run(app.plan[i],done,app.planOptions));const bool ok=o->ok;
  {std::lock_guard<std::mutex> g(sessionLock);for(auto&e:done)app.session.push_back(std::move(e));} // the close question reads the session while this runs
  postOutcome(o);if(!ok)break;} // a failed fix stops the rest
 PostMessageW(app.window,msgDone,0,0);return 0;}
void startOperation(){
 app.running=true;cancelRun=false;
 ShowWindow(app.text,SW_HIDE);ShowWindow(app.detail,SW_HIDE);ShowWindow(app.card,SW_SHOWNA);showCard();
 setStatus(app.undoTotal?L"Undoing changes. Please wait.":L"Applying the fixes. Please wait.");
 sync();syncDisplay();
 app.thread=CreateThread(nullptr,0,worker,nullptr,0,nullptr);
 if(!app.thread){
  app.running=false;app.undoTotal=0;ShowWindow(app.card,SW_HIDE);refreshPane();
  setStatus(L"WayFix could not start. Try again.");sync();syncDisplay();
 }
}
void askRun(){if(!canRun())return;const size_t n=app.plan.size();const std::wstring head=L"Apply "+std::to_wstring(n)+(n==1?L" fix?":L" fixes?");
 if(ask(head.c_str(),L"Nothing changes until you choose Apply. Open the details to see every change.",app.reviewText,{kApply,L"Apply"},L"Cancel")==kApply&&canRun()){
  // The filter repair rewrites whole UpperFilters/LowerFilters lists as they were at review time: if a driver installer has
  // changed a list since, applying the reviewed list would drop its new entry. Rescan and ask for a fresh review instead.
  for(auto&f:app.plan)if(f.id==kFilterFix){const auto now=fixes::filterSteps();const bool same=now.size()==f.steps.size()&&std::equal(now.begin(),now.end(),f.steps.begin(),[](const auto&a,const auto&b){return a.target==b.target&&a.value==b.value&&a.extra==b.extra;});
   if(!same){app.reviewed=false;sync();setStatus(L"The driver filter lists changed since the review. Choose Review changes again; nothing was applied.");return;}}
  app.outcomes.clear();startOperation();}} // the dialog is modal but messages still arrive: a WM_COPYDATA can have cleared the plan meanwhile
void finishRun(size_t undoFailures){if(app.thread){WaitForSingleObject(app.thread,5000);CloseHandle(app.thread);app.thread=nullptr;}app.running=false;
 if(app.undoTotal){
  app.undoTotal=0;ShowWindow(app.card,SW_HIDE);refreshPane();recount();sync();syncDisplay();
  setStatus(undoFailures==0?L"Everything that could be undone has been put back.":
   undoFailures==1?L"One change could not be put back. Choose Undo all to retry.":
   std::to_wstring(undoFailures)+L" changes could not be put back. Choose Undo all to retry.");
  progress_card::flashIfAway(app.window);
  return;
 }
 {std::lock_guard<std::mutex> g(lostLock);if(!app.lost.empty()){ // put outcomes whose message never arrived back in plan order
   for(auto&o:app.lost)app.outcomes.push_back(o);app.lost.clear();
   auto at=[](const fixes::Outcome&o){size_t i=0;while(i<app.plan.size()&&app.plan[i].id!=o.id)++i;return i;};
   std::stable_sort(app.outcomes.begin(),app.outcomes.end(),[&](const fixes::Outcome&a,const fixes::Outcome&b){return at(a)<at(b);});}}
 std::wstring t;bool failed=false,restart=false;for(size_t i=0;i<app.outcomes.size();++i){auto&o=app.outcomes[i];const std::wstring name=app.plan[i].name;
  if(o.ok){const bool r=app.plan[i].restartNeeded;restart=restart||r;t+=name+L": done, "+std::to_wstring(o.stepsRun)+(o.stepsRun==1?L" step":L" steps")+(r?L". Restart needed":L"")+L"\r\n";}else{failed=true;const auto* meaning=(o.detail.empty()||o.error==ERROR_FILE_TOO_LARGE)?knowledge::wayFixError(o.error):nullptr;t+=name+L": stopped at \""+o.failedStep+L"\" ("+(o.detail.empty()?L"Windows error "+std::to_wstring(o.error):o.detail)+L")."+(meaning?L" "+std::wstring(meaning->meaning):L"")+L" Later steps did not run."+(app.plan[i].restartNeeded?L" Restart needed":L"")+L"\r\n";restart=restart||app.plan[i].restartNeeded;}
  for(auto&n:o.notes)t+=L"  "+n+L"\r\n";}
 if(app.outcomes.size()<app.plan.size())t+=L"\r\n"+std::to_wstring(app.plan.size()-app.outcomes.size())+L" fix(es) did not run.\r\n";
 if(restart)t+=L"\r\nRestart needed. Restart Windows to finish the changes above.\r\n";
 app.plan.clear();app.reviewed=false;app.holdText=true;ShowWindow(app.card,SW_HIDE);ShowWindow(app.detail,SW_HIDE);ShowWindow(app.text,SW_SHOWNA);overviewShown=false;SetWindowTextW(app.text,t.c_str());recount();sync();syncDisplay();
 const bool undo=journal::undoable(app.session)>0;
 setStatus(failed?(undo?L"A fix stopped. Undo all puts back the changes that can be reversed.":L"A fix stopped. None of its changes can be undone."):undo?L"Done. Undo all puts these changes back.":L"Done.");
 if(!app.closeAfterRun)progress_card::flashIfAway(app.window);}
void undoAll(){if(opts.preview||app.running||!journal::undoable(app.session))return;
 if(ask(L"Undo all changes?",L"This puts back every change WayFix made in this window, newest first. Changes that cannot be undone stay as they are.",L"",{kUndoAll,L"Undo all"},L"Cancel")!=kUndoAll||app.running)return;
 app.undoTotal=journal::undoable(app.session);app.undoDone=0;
 if(app.undoTotal)startOperation();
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
 const int top=140,gap=16,displayH=56,opt=on3287(),optionsH=opt?76:0,rowH=std::max(200,H-top-gap-(opt?optionsH+gap:0)-(displayOpen?displayH+gap:0)-36-32),lw=std::clamp((W-48-gap)*(W<1100?70:63)/100,W<1100?500:468,820),rx=24+lw+gap,rw=std::max(120,W-48-gap-lw),tw=rw-24,oy=top+rowH+gap,yd=oy+(opt?optionsH+gap:0),y0=displayOpen?yd:yd-displayH-gap;
 optionsShown=opt;for(HWND c:{app.option,app.option2})ShowWindow(c,opt?SW_SHOWNA:SW_HIDE);
 ui::card(app.window,24,top,lw,rowH);ui::card(app.window,rx,top,rw,rowH);if(opt)ui::card(app.window,24,oy,W-48,optionsH);if(displayOpen)ui::card(app.window,24,y0,W-48,displayH);
 const int noteH=22,listTop=top+12+32+8;ui::place(app.findLabel,36,top+16,40,24);const int rb=std::clamp(ui::fitButton(app.recommend),120,230);ui::place(app.find,80,top+12,lw-24-44-rb-8,32);ui::place(app.recommend,lw+12-rb,top+12,rb,32);ui::place(app.list,36,listTop,lw-24,rowH-24-40-noteH-4);ui::place(app.note,36,top+rowH-12-noteH,lw-24,noteH);ui::place(app.option,40,(opt?oy:top)+8,W-48-32,30);ui::place(app.option2,40,(opt?oy:top)+38,W-48-32,30);
 const int vscroll=ui::scrollbarWidth(app.list);
 const int pad=ui::d(W<1100?20:28),tableWidth=ui::d(lw-24)-vscroll-4,c1=ui::fitColumn(app.list,L"Status",{L"Not checked",L"Problem found",L"OK"})+pad,c2=ui::fitColumn(app.list,L"Undo",{L"No undo"})+pad,c0=std::max<int>(ui::d(120),tableWidth-c1-c2); // the small columns are sized from their measured header and cells (text width does not scale evenly with DPI); the name takes the rest and ends in an ellipsis when it is too long
 ListView_SetColumnWidth(app.list,0,c0);ListView_SetColumnWidth(app.list,1,c1);ListView_SetColumnWidth(app.list,2,c2);ui::wholeRows(app.list,CategoryCount); // after the columns: a horizontal scroll bar takes height too
 const int textH=rowH-24;ui::place(app.text,rx+12,top+12,tw,textH);ui::place(app.card,rx+12,top+12,tw,textH);ui::place(app.detail,rx+12,top+12,tw,textH);
 const int ry=(displayOpen?y0+displayH:yd-gap)+24;ui::actionBar(app.window,ry-12);const int mainW=std::max({160,ui::fitButton(app.review),ui::fitButton(app.run)});for(HWND b:{app.review,app.run})ui::place(b,24,ry,mainW,36);int ax=24+mainW+8;for(HWND b:{app.undo,displayMore}){const int bw=std::max(110,ui::fitButton(b));ui::place(b,ax,ry,bw,36);ax+=bw+8;} // the actions on the bottom row, in workflow order; Run is wide enough for "Run 14 fixes"
 int pf=0;for(HWND p:app.presets)pf=std::max(pf,ui::fitButton(p)); // the resolution buttons are as wide as their text needs; the dropdown gives way first
 const int mw=std::max(100,std::min(W<1000?200:240,W-192-4*pf)),bw=std::max({96,ui::fitButton(app.keep),ui::fitButton(app.revertBtn)}),bx=W-24-16-2*bw-8,px=112+mw+16;ui::place(app.displayTitle,40,y0+16,70,24);ui::place(app.monitor,112,y0+12,mw,220);SendMessageW(app.monitor,CB_SETITEMHEIGHT,WPARAM(-1),ui::d(24));
 const int cx=app.revert.active()?112:px;ui::place(app.countdown,cx,y0+14,std::max(80,bx-cx-8),28);ui::place(app.keep,bx,y0+10,bw,36);ui::place(app.revertBtn,bx+bw+8,y0+10,bw,36);const int pw=std::max(84,std::min(std::max(pf,std::min(110,(W-px-64)/4)),(W-40-px-24)/4));for(int i=0;i<4;++i)ui::place(app.presets[i],px+i*(pw+8),y0+10,pw,36); // the presets never pass the card's right edge (narrow windows)
 ui::place(app.status,ax+8,ry+8,std::max(40,W-24-ax-8),28);ui::laidOut(app.window);}
void recommendFixes(){if(app.running||!app.checked)return;const auto ids=problemIds();if(ids.empty())return;
 if(!windowText(app.find).empty()){app.loading=true;SetWindowTextW(app.find,L"");app.loading=false;}
 app.ticked.clear();for(auto id:ids)app.ticked.insert(id);fillList();selectionChanged();showReview();} // ticks only what Check this PC found to be a problem (earlier ticks are cleared, so an unrelated fix never rides along), then builds the review; Run stays a separate step
// Three figures from Check this PC, each on its own small card.
// No fix selected: "On this PC" with the counts, then each flagged fix (its status chip, name and the reason), then how to go on.
void drawOverview(HDC dc,RECT r){const int x0=r.left+ui::d(2),right=r.right-ui::d(2);int y=r.top+ui::d(2);SetBkMode(dc,TRANSPARENT);
 auto old=SelectObject(dc,ui::section);SetTextColor(dc,ui::ink);RECT head{x0,y,right,y+ui::d(28)};DrawTextW(dc,L"On this PC",-1,&head,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);y+=ui::d(32);
 y+=ui::d(8);
 bool any=false;for(auto*f:app.all){auto it=app.health.find(f->id);if(it==app.health.end()||(it->second.health!=fixes::Health::Problem&&it->second.health!=fixes::Health::Warning))continue;if(y+ui::d(40)>r.bottom)break;any=true;
  const int lvl=it->second.health==fixes::Health::Problem?3:2;COLORREF tint,strongColor;ui::tone(lvl,tint,strongColor);RECT mark{x0,y,x0+ui::d(22),y+ui::d(22)};ui::glyph(dc,mark,ui::toneGlyph(lvl),strongColor,14);
  RECT name{x0+ui::d(30),y,right,y+ui::d(22)};SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);DrawTextW(dc,f->name,-1,&name,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);y+=ui::d(22);
  RECT why{x0+ui::d(30),y,right,std::min<LONG>(r.bottom,y+ui::d(52))};SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);DrawTextW(dc,it->second.why.c_str(),-1,&why,DT_LEFT|DT_WORDBREAK|DT_EDITCONTROL|DT_END_ELLIPSIS|DT_NOPREFIX);y=why.bottom+ui::d(10);}
 if(y+ui::d(44)<=r.bottom){SelectObject(dc,ui::body);SetTextColor(dc,ui::muted);RECT hint{x0,y+(any?ui::d(4):0),right,r.bottom};DrawTextW(dc,any?L"Select a fix to see what it changes and how to undo it.":L"Nothing needs a fix. Fixes marked Run if needed are resets you can still run: select one to see what it changes.",-1,&hint,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX|DT_END_ELLIPSIS);}
 SelectObject(dc,old);}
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
void drawDetail(HDC dc,RECT r){const Fix* f=selectedFix();const COLORREF back=ui::highContrast?GetSysColor(COLOR_WINDOW):ui::white;HBRUSH bg=CreateSolidBrush(back);FillRect(dc,&r,bg);DeleteObject(bg);if(!f){if(app.checked)drawOverview(dc,r);return;}
 const int x0=r.left+ui::d(2),right=r.right-ui::d(2);int y=r.top+ui::d(2);const int cat=category(f->id),lvl=toneOf(f->id);COLORREF tint,strongColor;ui::tone(0,tint,strongColor);
 RECT icon{x0,y,x0+ui::d(34),y+ui::d(34)};ui::roundRect(dc,icon,ui::d(8),tint,CLR_NONE);ui::glyph(dc,icon,catStyle[cat].first,ui::highContrast?strongColor:catStyle[cat].second,18);
 /* the fix name uses the full width and wraps between words, up to three lines; its status chip sits under it */
 auto old=SelectObject(dc,ui::section);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ui::ink);TEXTMETRICW titleMetrics{};GetTextMetricsW(dc,&titleMetrics);
 const int tx=x0+ui::d(44),lineHeight=std::max<int>(1,titleMetrics.tmHeight);int ty=y;
 for(auto&line:titleLines(dc,f->name,std::max(1,int(right)-tx),3)){RECT lr{tx,ty,right,ty+lineHeight};DrawTextW(dc,line.c_str(),-1,&lr,DT_LEFT|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);ty+=lineHeight;}
 SelectObject(dc,old);const RECT chipRow{tx,ty+ui::d(4),right,ty+ui::d(26)};ui::chip(dc,chipRow,statusText(f->id),std::max(lvl,0),true);y=std::max<int>(y+ui::d(34),chipRow.bottom)+ui::d(14);
 auto block=[&](wchar_t g,COLORREF c,const wchar_t*head,const std::wstring&text){{auto o=SelectObject(dc,ui::body);TEXTMETRICW bodyLine{};GetTextMetricsW(dc,&bodyLine);SelectObject(dc,o);if(y+ui::d(22)+bodyLine.tmHeight>r.bottom)return;} /* a section is shown only when its heading and a whole first line fit */ui::glyph(dc,RECT{x0,y,x0+ui::d(22),y+ui::d(22)},g,c,16);RECT h{x0+ui::d(32),y,right,y+ui::d(22)};auto o=SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);DrawTextW(dc,head,-1,&h,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);SelectObject(dc,o);y+=ui::d(22);
  RECT t{x0+ui::d(32),y,right,r.bottom};o=SelectObject(dc,ui::body);SetTextColor(dc,ui::muted);TEXTMETRICW tm{};GetTextMetricsW(dc,&tm);const int line=std::max<int>(1,tm.tmHeight),fit=std::max(line,(int(r.bottom)-y)/line*line);RECT m=t;DrawTextW(dc,text.c_str(),-1,&m,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX|DT_CALCRECT);t.bottom=std::min<LONG>(r.bottom,y+std::min<int>(fit,m.bottom-m.top)); /* whole lines only: the last visible line ends in an ellipsis */DrawTextW(dc,text.c_str(),-1,&t,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX|DT_END_ELLIPSIS);SelectObject(dc,o);y+=(t.bottom-t.top)+ui::d(10);};
 auto health=app.health.find(f->id);std::wstring found=app.checking?L"Check this PC is still running.":!app.checked||health==app.health.end()?L"Not checked.":health->second.health==fixes::Health::Healthy?L"Nothing wrong was found.":health->second.health==fixes::Health::Unknown?L"Nothing to read for this fix. Run it only if you have this problem.":health->second.why;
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
  app.head=ui::canvasText(app.window,L"WayFix",idHead,ui::title);app.sub=ui::canvasText(app.window,L"Repair common Windows problems. Review each change first. Most can be undone here.",idSub);ui::secondary(app.sub);
  app.findLabel=ui::canvasText(app.window,L"Find",idFindLabel);app.find=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)idFind,nullptr,nullptr);ui::field(app.find);SendMessageW(app.find,EM_SETLIMITTEXT,256,0);SendMessageW(app.find,WM_SETFONT,(WPARAM)ui::body,TRUE);
  app.list=CreateWindowExW(0,WC_LISTVIEWW,L"WayFix",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS,0,0,1,1,w,(HMENU)(INT_PTR)idList,nullptr,nullptr);
  ListView_SetExtendedListViewStyle(app.list,LVS_EX_CHECKBOXES|LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);SendMessageW(app.list,WM_SETFONT,(WPARAM)ui::body,TRUE);ui::modern(app.list);
  grouped::enable(app.list);groupIcons();const wchar_t*heads[]={L"Fix",L"Status",L"Undo"};for(int i=0;i<3;++i){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH;c.pszText=const_cast<wchar_t*>(heads[i]);c.cx=120;ListView_InsertColumn(app.list,i,&c);}ui::polishList(app.list);
  app.recommend=ui::button(w,L"Fix recommended",idRecommend);app.detail=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)idDetail,nullptr,nullptr);
  app.option=CreateWindowW(L"BUTTON",optionText,WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)(INT_PTR)idOption,nullptr,nullptr);SendMessageW(app.option,WM_SETFONT,(WPARAM)ui::body,TRUE);ui::toggle(app.option);
  app.option2=CreateWindowW(L"BUTTON",L"Also remove the 8 known rogue .com files from the Windows folders (cannot be undone)",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)(INT_PTR)idOption2,nullptr,nullptr);SendMessageW(app.option2,WM_SETFONT,(WPARAM)ui::body,TRUE);ui::toggle(app.option2);
  app.text=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|ES_READONLY|WS_VSCROLL|ES_AUTOVSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)idText,nullptr,nullptr);SendMessageW(app.text,WM_SETFONT,(WPARAM)ui::captionFont,TRUE);ui::autoScroll(app.text);ui::modern(app.text);
  app.banner=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)idBanner,nullptr,nullptr);app.bannerTone=0;app.bannerText=L"Tick the fixes you want, then choose Review.";
  app.review=ui::button(w,L"Review changes",idReview);app.run=ui::button(w,L"Run",idRun,true);app.undo=ui::glyphButton(w,L"Undo all",idUndo,0xE7A7);
  app.displayTitle=ui::text(w,L"Display",idDisplay,ui::section);displayOpen=false;displayMore=ui::glyphButton(w,L"Screen resolution",idDisplayMore,0xE7F4);app.countdown=ui::text(w,L"",idCountdown,ui::strong);
  app.monitor=CreateWindowExW(0,WC_COMBOBOXW,L"Monitor",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)idMonitor,nullptr,nullptr);SendMessageW(app.monitor,WM_SETFONT,(WPARAM)ui::body,TRUE);ui::dropdown(app.monitor);
  for(int i=0;i<4;++i){std::wstring label=L"Display preset";for(auto&f:fixes::catalog())if(f.id==2961u+unsigned(i))label=f.name;app.presets[i]=ui::button(w,label.c_str(),idPreset+i);}
  app.keep=ui::button(w,L"Keep",idKeep,true);app.revertBtn=ui::button(w,L"Revert",idRevertBtn);
  app.card=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)idCard,nullptr,nullptr);app.status=ui::canvasText(app.window,L"",idStatus);ui::secondary(app.status);app.note=ui::canvasText(app.window,L"",idNote,ui::captionFont);ui::secondary(app.note);
  fillList();loadMonitors();if(autoCheck){startCheck();setBanner(0,L"Checking this PC...");}SetWindowTextW(app.text,L"Tick the fixes you want, then choose Review to see exactly what will change.");if(opts.fix)preselect(opts.fix);refreshUndoCell();if(on3287())ensureCount();
  setStatus(L"");sync();syncDisplay();layout();return 0;}
 case WM_SIZE:layout();return 0;
 case WM_MOUSEWHEEL:return ui::forwardWheel(app.list,msg,wp,lp); // the list scrolls wherever the pointer is
 case WM_GETMINMAXINFO:{auto m=reinterpret_cast<MINMAXINFO*>(lp);RECT work{};SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);m->ptMinTrackSize={std::min<LONG>(ui::d(720),work.right-work.left),std::min<LONG>(ui::d(640),work.bottom-work.top)};return 0;}
 case WM_DPICHANGED:ui::changeDpi(w,wp,lp);groupIcons();layout();return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(wp,lp))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:ui::changeDpi(w,MAKELONG(ui::dpi,ui::dpi),0);layout();return 0;
 case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:return ui::color(reinterpret_cast<HDC>(wp),reinterpret_cast<HWND>(lp));
 case WM_DRAWITEM:if(reinterpret_cast<DRAWITEMSTRUCT*>(lp)->CtlID==UINT(idDetail)){ui::buffered(reinterpret_cast<DRAWITEMSTRUCT*>(lp),[](DRAWITEMSTRUCT*d){drawDetail(d->hDC,d->rcItem);});return TRUE;}
  if(reinterpret_cast<DRAWITEMSTRUCT*>(lp)->CtlID==UINT(idBanner)){ui::buffered(reinterpret_cast<DRAWITEMSTRUCT*>(lp),[](DRAWITEMSTRUCT*d){ui::banner(d->hDC,d->rcItem,app.bannerTone,app.bannerText,ui::ground);});return TRUE;}
  if(reinterpret_cast<DRAWITEMSTRUCT*>(lp)->CtlID==UINT(idCard)){ui::buffered(reinterpret_cast<DRAWITEMSTRUCT*>(lp),[](DRAWITEMSTRUCT*d){progress_card::draw(d->hDC,d->rcItem,runCard(),ui::progressStyle());});return TRUE;}if(ui::drawButton(lp))return TRUE;break;
 case WM_NOTIFY:{if(LRESULT drawn=0;ui::customDraw(lp,drawn)||grouped::drawCells(lp,drawn,app.list,[](int row,int col){if(col==1)return statusLevel(row);if(col==2&&row>=0&&size_t(row)<app.rows.size()){wchar_t t[16]{};ListView_GetItemText(app.list,row,2,t,16);return !*t?-1:wcscmp(t,L"No undo")?1:2;} /* both answers are said: Undo (green) or No undo (amber) */return -1;}))return drawn;auto n=reinterpret_cast<NMLISTVIEW*>(lp);if(n->hdr.hwndFrom==app.list&&n->hdr.code==LVN_ITEMCHANGED&&(n->uChanged&LVIF_STATE)&&((n->uNewState^n->uOldState)&LVIS_STATEIMAGEMASK)){if(!app.loading&&n->iItem>=0&&size_t(n->iItem)<app.rows.size()){const unsigned id=app.rows[size_t(n->iItem)]->id;if(((n->uNewState&LVIS_STATEIMAGEMASK)>>12)==2)app.ticked.insert(id);else app.ticked.erase(id);}selectionChanged();}if(n->hdr.hwndFrom==app.list&&n->hdr.code==LVN_ITEMCHANGED&&!app.loading&&(n->uChanged&LVIF_STATE)&&(n->uNewState&(LVIS_SELECTED|LVIS_STATEIMAGEMASK))&&n->iItem>=0&&size_t(n->iItem)<app.rows.size()&&app.rows[size_t(n->iItem)]->id==3287)ensureCount();if(n->hdr.hwndFrom==app.list&&n->hdr.code==LVN_ITEMCHANGED&&!app.loading&&(n->uChanged&LVIF_STATE)&&((n->uNewState^n->uOldState)&LVIS_SELECTED))refreshPane();return 0;}
 case WM_COMMAND:{const int id=LOWORD(wp);
  if(id==idMonitor&&HIWORD(wp)==CBN_SELCHANGE){syncDisplay();return 0;}
  if(id==idFind){if(HIWORD(wp)==EN_CHANGE&&!app.loading)fillList();return 0;}
  if(HIWORD(wp)!=BN_CLICKED)return 0;
  if(id==idDisplayMore){displayOpen=!displayOpen||app.revert.active();if(!displayOpen)app.preset=-1;syncDisplay();InvalidateRect(app.window,nullptr,TRUE);}else if(id==idOption||id==idOption2)selectionChanged();else if(id==idReview&&!app.running)showReview();else if(id==idRun)askRun();else if(id==idUndo)undoAll();else if(id==idRecommend)recommendFixes();
  else if(id>=idPreset&&id<idPreset+4)applyPreset(id-idPreset);else if(id==idKeep)keepDisplay();else if(id==idRevertBtn&&!opts.preview&&app.revert.active())giveBack(L"The display went back to its previous setting.");return 0;}
 case WM_TIMER:if(wp==timerCountdown)tickCountdown(GetTickCount64());return 0;
 case msgFix:{std::unique_ptr<fixes::Outcome> o(reinterpret_cast<fixes::Outcome*>(lp));app.outcomes.push_back(*o);showCard();return 0;}
 case msgCheck:{std::unique_ptr<std::map<unsigned,fixes::Check>> r(reinterpret_cast<std::map<unsigned,fixes::Check>*>(lp));if(!IsWindow(app.list))return 0;app.checking=false;app.checked=true;app.health=std::move(*r);
  size_t problems=0,warnings=0;app.nOk=0;std::wstring found;const bool suggest=app.ticked.empty()&&!app.running;bool allTicked=true; // never overrides ticks the person already made
  for(auto*f:app.all){auto it=app.health.find(f->id);if(it==app.health.end())continue;if(it->second.health==fixes::Health::Healthy)++app.nOk;const bool bad=it->second.health==fixes::Health::Problem;if(!bad&&it->second.health!=fixes::Health::Warning)continue;
   (bad?problems:warnings)++;if(bad&&suggest)app.ticked.insert(f->id);if(bad&&!app.ticked.count(f->id))allTicked=false;found+=L"\x2022 "+std::wstring(f->name)+L": "+it->second.why+L"\r\n";}
  app.nProblem=problems;app.nWarn=warnings;fillList();if(suggest&&problems)selectionChanged();sync();layout();
  setBanner(problems?3:warnings?2:1,problems?std::to_wstring(problems)+(problems==1?L" problem found on this PC. ":L" problems found on this PC. ")+(allTicked?(problems==1?L"Its fix is ticked below.":L"Their fixes are ticked below."):(problems==1?L"Fix recommended ticks its fix.":L"Fix recommended ticks their fixes.")):warnings?L"No problems found. "+std::to_wstring(warnings)+(warnings==1?L" item is":L" items are")+L" worth a look (marked below).":std::wstring(L"No problems found on this PC."));
  if(!app.reviewed&&!app.running){overviewShown=true;refreshPane();}
  if(!app.reviewed&&!app.running)SetWindowTextW(app.text,(found.empty()?std::wstring(L"Fixes marked Run if needed are resets you can still run. Tick one, then choose Review."):L"Why\r\n\r\n"+found+(problems?L"\r\nChoose Review to see exactly what will change.":L"")).c_str()); // the banner carries the count
  return 0;}
 case msgCount:if(int(wp)==app.countSeq&&app.counting){const size_t n=size_t(lp);app.counting=false;app.counted=true;SetWindowTextW(app.option,(L"Also unhide "+std::to_wstring(n)+(n==1?L" hidden item":L" hidden items")+L" in user folders").c_str());}return 0; // a stale result (selection changed) is dropped
 case msgReview:{std::unique_ptr<ReviewResult> res(reinterpret_cast<ReviewResult*>(lp));
  if(wp==WPARAM(app.reviewSeq)&&!app.running){const auto*text=&res->text;
   if(res->scanned){for(auto&f:app.plan)if(f.id==kFilterFix)f.steps=res->filter;app.plan.erase(std::remove_if(app.plan.begin(),app.plan.end(),[](const Fix&f){return f.id==kFilterFix&&f.steps.empty();}),app.plan.end());} // nothing invalid found: nothing to run
   app.reviewText=*text;overviewShown=false;SetWindowTextW(app.text,app.reviewText.c_str());app.reviewed=true;sync();setStatus(app.plan.empty()?L"Nothing to apply for this selection.":L"Check the changes, then choose Run.");}return 0;} // a stale result (selection changed) is dropped
 case WM_COPYDATA:{auto*c=reinterpret_cast<COPYDATASTRUCT*>(lp); // the text must be whole wide characters, end in a NUL inside cbData, and be at most 64 bytes
  if(!c||c->dwData!=kFixTag||!c->lpData||c->cbData<sizeof(wchar_t)||c->cbData>64||c->cbData%sizeof(wchar_t)||static_cast<const wchar_t*>(c->lpData)[c->cbData/sizeof(wchar_t)-1])return FALSE;
  return selectFix(std::wstring(static_cast<const wchar_t*>(c->lpData),c->cbData/sizeof(wchar_t)));}
 case msgUndoProgress:if(app.undoTotal){app.undoDone=size_t(wp);showCard();}return 0;
 case msgDone:finishRun(size_t(lp));if(app.closeAfterRun)DestroyWindow(w);return 0;
 case WM_CLOSE:
  if(app.undoTotal){setStatus(L"Undoing changes. Close WayFix when Undo finishes.");return 0;}
  if(app.running){if(app.closeAfterRun||!confirmClose())return 0; /* already stopping, or Keep running */if(!app.running){DestroyWindow(w);return 0;} /* it finished while asking */}
  else if(journal::undoable(app.session)>0&&ask(L"Close WayFix?",L"Undo all is not possible after closing.",L"",{kClose,L"Close"},L"Keep open")!=kClose)return 0;
  if(app.revert.active())giveBack(L""); // the old display mode comes back before the window goes
  if(app.running){app.closeAfterRun=true;cancelRun=true;EnableWindow(app.review,FALSE);setStatus(L"Stopping after the current step, then closing.");}else DestroyWindow(w);return 0;
 case WM_DESTROY:
#ifdef WINDOWS_FIXES_TEST
  {DEVMODEW d{};destroyWidth=app.monitors.empty()||!FIX_SYS_DISPLAY_ENUM(app.monitors[0].device,ENUM_CURRENT_SETTINGS,d)?0:LONG(d.dmPelsWidth);}
#endif
  if(app.revert.active())giveBack(L"");
#ifdef WINDOWS_FIXES_TEST
  while(counters>0)Sleep(5); // the fixture's fake must not change under a running count
#endif
  ui::cleanup();
#ifndef WINDOWS_FIXES_TEST
  PostQuitMessage(0);
#endif
  return 0;
 }
 return DefWindowProcW(w,msg,wp,lp);}
HWND createWindow(HINSTANCE instance){WNDCLASSW c{};c.hInstance=instance;c.lpfnWndProc=windowProc;c.lpszClassName=L"WaymarkWindowsFixes";c.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
 if(!RegisterClassW(&c)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return nullptr;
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
void parse(int argc,wchar_t**argv){opts.fix=static_cast<unsigned>(tool_links::route(tool_links::Kind::Repair));for(int i=1;i<argc&&wcsncmp(argv[1],L"--route-",8);++i){if(!_wcsicmp(argv[i],L"--preview"))opts.preview=true;else if(!_wcsicmp(argv[i],L"--fix")&&i+1<argc)opts.fix=wcstoul(argv[++i],nullptr,10);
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
 HWND w=createWindow(instance);if(!w)return 2;ShowWindow(w,show);MSG m{};while(GetMessageW(&m,nullptr,0,0)>0){if(!IsDialogMessageW(w,&m)){TranslateMessage(&m);DispatchMessageW(&m);}}return int(m.wParam);}
#endif
#ifdef WINDOWS_FIXES_TEST
#include <cstdio>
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
  };app.session.push_back(std::move(entry));}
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
 ListView_SetCheckState(app.list,rowOf(3393),TRUE);reviewNow();answer=201;click(idRun);until([]{return !app.running;});CHECK(journal::undoable(app.session)>0);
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
static void copyDataPreselectsFix(){fresh();HWND w=open();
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
 SetWindowTextW(app.find,L"websites won't");{wchar_t title[64]{};ListView_GetItemText(app.list,0,0,title,64);CHECK(app.rows.size()==1&&app.rows[0]->id==9008&&!wcscmp(title,L"Hosts File Reset"));} /* rows carry the fix name; the problem it solves still finds it */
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
 CHECK(journal::undoable(app.session)==0&&!IsWindowEnabled(app.undo)); // commands cannot be undone, so the status does not promise it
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
static void preview(){fresh();opts.preview=true;opts.fix=3393;HWND w=open();
 CHECK(has(textOf(app.status),L"Preview: no changes are made")&&!IsWindowEnabled(app.run)&&!IsWindowEnabled(app.undo)&&!IsWindowEnabled(app.presets[2]));
 reviewNow();CHECK(!IsWindowEnabled(app.run)&&has(textOf(app.status),L"Preview: no changes are made"));
 answer=201;click(idRun);click(idPreset+2);click(idUndo);click(idKeep);click(idRevertBtn);
 CHECK(questions==0&&!app.running&&fixes::fake::calls()==0&&fixes::fake::displayApplies()==0&&fixes::fake::displayPersists()==0&&currentWidth()==1920&&app.session.empty());closeNow(w);}

int main(){ui::awareness();INITCOMMONCONTROLSEX icc{sizeof(icc),ICC_LISTVIEW_CLASSES|ICC_PROGRESS_CLASS|ICC_STANDARD_CLASSES};InitCommonControlsEx(&icc);CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
 tabOrderAndLayout();checkThisPc();gates();runUndoAndBackup();undoProgressAndFailure();preselect();optionalClearing();closeDuringRun();closeDuringCountdown();closeWithUndoPending();optionBoxesAndUndoColumn();lostOutcomeStillReported();reviewListBuiltOffUiThread();copyDataPreselectsFix();copyDataValidatesPayload();applyAfterPlanClearedDoesNothing();stopAndCloseWarnsWhenUndoPending();groupColumnAndFind();filterScanOffUiThread();titleWrap();preview();
 ui::cleanup();std::printf(failures?"FAIL: %d windows_fixes ui checks failed\n":"PASS: windows_fixes ui lifecycle (hidden window, fake core)\n",failures);return failures?1:0;}
#endif
