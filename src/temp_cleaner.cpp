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
#include <condition_variable>
#include <thread>
#ifdef TEMP_CLEANER_TEST
// The questions are answered by the fixture instead of being shown.
static int answer=IDCANCEL,questions=0,lastDefault=0;static std::wstring lastInstruction,lastContent,lastExpanded,lastYes,lastNo;static HANDLE testGate=nullptr; // testGate holds the worker before its next location
static HRESULT WINAPI fixtureTaskDialog(const TASKDIALOGCONFIG*c,int*pressed,int*,BOOL*){++questions;lastDefault=c->nDefaultButton;lastYes=c->pButtons[0].pszButtonText;lastNo=c->pButtons[1].pszButtonText;lastInstruction=c->pszMainInstruction;lastContent=c->pszContent?c->pszContent:L"";lastExpanded=c->pszExpandedInformation?c->pszExpandedInformation:L"";if(pressed)*pressed=answer;return S_OK;}
#endif
#include "native_ui.hpp"
#include "grouped_list.hpp"
#ifdef TEMP_CLEANER_TEST
[[maybe_unused]] static const bool dialogSeam=(ui::taskDialog=fixtureTaskDialog,true);
#endif
#ifdef TEMP_CLEANER_TEST
#define APP_PREFERENCES_TEST // No real registry provider in the inert UI fixtures.
#endif
#include "app_preferences.hpp"
#ifdef TEMP_CLEANER_TEST
// The inert fixture has no settings store: the shared settings lock always refuses, so nothing is written.
namespace app_preferences::backend { DWORD lock(HANDLE& h){h=nullptr;return ERROR_ACCESS_DENIED;} void unlock(HANDLE){} }
#endif
#include "temp_cleaner_core.hpp"
#include "offline_windows.hpp" // sizeText: the suite's byte-size formatter
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"advapi32.lib")
namespace {
using tempclean::Location;
constexpr int idHead=1,idSub=2,idList=10,idText=12,idScan=13,idShow=14,idClean=15,idOpen=16,idCard=26,idStatus=27,idBanner=28,kClean=200,kStop=201;
constexpr UINT msgScan=WM_APP+1,msgClean=WM_APP+2,msgDone=WM_APP+3; // WPARAM = the seq the work was started with; msgScan/msgClean carry a heap message the window deletes
constexpr size_t kShowCap=500;
int minHeightDip=640; // the fixture lowers it to test a small screen
constexpr const wchar_t*officeNote=L"May hold files waiting to upload"; // ruling R1
struct Options{bool preview=false;std::uint32_t selectedLocations=app_preferences::Config{}.selectedCleanerLocationIDs;DWORD preferencesError=0;};
Options opts;
void applySavedDefaults(const app_preferences::Snapshot& saved,DWORD error){opts.selectedLocations=app_preferences::Config{}.selectedCleanerLocationIDs;opts.preferencesError=opts.preview?0:error;
 if(!opts.preview&&!error&&saved.exists){if(app_preferences::valid(saved.config))opts.selectedLocations=saved.config.selectedCleanerLocationIDs;else opts.preferencesError=ERROR_INVALID_DATA;}}
struct Row{Location loc;tempclean::Scan scan{};bool scanned=false;};
struct App{
 HWND window=nullptr,head=nullptr,sub=nullptr,list=nullptr,text=nullptr,scan=nullptr,show=nullptr,clean=nullptr,open=nullptr,card=nullptr,status=nullptr;
 std::vector<Row> rows;std::vector<size_t> job;std::vector<tempclean::Result> results; // job: the rows the running scan or clean covers; results: finished locations of a clean
 size_t done=0,tallyFiles=0,tallyInUse=0;ULONGLONG tallyBytes=0,tallyFreed=0;
 bool running=false,cleaning=false,closeAfter=false,loading=false;int seq=0;HANDLE thread=nullptr; // seq: a scan or clean result counts only while it matches
 bool plainScan=false; // the card text is only the scan summary, which repeats the table: the card then stays hidden
 HWND banner=nullptr;std::wstring cleaned; // cleaned: the last clean's result line, shown in the banner until the selection changes
} app;
std::atomic<bool> stopWork{false};std::atomic<int> workers{0};
// Seams the fixture replaces: the account being cleaned, whether this run is elevated, and how a folder is opened.
std::wstring realAccount(){wchar_t b[257]{};DWORD n=257;return GetUserNameW(b,&n)?std::wstring(b):std::wstring(L"(unknown)");}
std::wstring (*accountName)()=realAccount;
bool (*isAdmin)()=ui::elevated;
// The folder (or shell:RecycleBinFolder) is the file of an explicit "open" verb: no command line is built from it. A folder that does not exist yet opens its nearest parent.
// Only a directory is ever handed to the shell: a file (or anything else) on the way up is skipped, so a TEMP that names a program can never be run (and elevated) by Open folder. Empty = nothing to open.
std::wstring folderToOpen(std::wstring p){if(p.compare(0,6,L"shell:")==0)return p;
 for(;;){const DWORD a=GetFileAttributesW(p.c_str());if(a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_DIRECTORY)&&!(a&FILE_ATTRIBUTE_REPARSE_POINT))return p; /* a junction may point at a file, so open its parent instead */const auto cut=p.rfind(L'\\');if(cut==std::wstring::npos)return L"";if(cut<=2){if(p.size()==3)return L"";p.resize(3);continue;}p.resize(cut);}}
bool realOpen(const std::wstring&target){const std::wstring p=folderToOpen(target);if(p.empty())return false; // shortcut: the folder could be swapped for a file between this check and ShellExecuteExW; the paths come from trusted anchors, so upgrade only if Open folder ever takes user-chosen paths

 SHELLEXECUTEINFOW e{sizeof(e)};e.fMask=SEE_MASK_NOASYNC;e.lpVerb=L"open";e.lpFile=p.c_str();e.nShow=SW_SHOWNORMAL;return ShellExecuteExW(&e)!=FALSE;}
bool (*openFolder)(const std::wstring&)=realOpen;

std::wstring separated(size_t n){wchar_t out[48]{};NUMBERFMTW f{0,1,3,const_cast<wchar_t*>(L"."),const_cast<wchar_t*>(L","),1};const std::wstring in=std::to_wstring(n);return GetNumberFormatEx(LOCALE_NAME_USER_DEFAULT,0,in.c_str(),&f,out,48)?out:in;} // 25797 -> 25,797 (the user's own separator)
std::wstring sizeOf(ULONGLONG b){return offline_windows::sizeText(b);}
// Locations are grouped by what they belong to; Review first holds the ones that can hold things people still want.
enum Group{WindowsGroup,BrowserGroup,AppGroup,ReviewGroup,GroupCount};
inline int groupOf(unsigned id){switch(id){case 3:case 4:case 5:return BrowserGroup;case 10:case 12:return AppGroup;case 8:case 11:return ReviewGroup;default:return WindowsGroup;}}
inline const wchar_t* groupName(int g){static const wchar_t* n[]={L"Windows",L"Browsers",L"Apps",L"Review first"};return n[std::clamp(g,0,GroupCount-1)];}
// Group headers carry the row count and, after a scan, what the ticked rows would free: "Browsers  ·  3, 412 MB ticked".
// One segment, so the total is not drawn in the attention colour the third segment gets; unticked rows are not counted, as in the banner.
void refreshGroups(){size_t count[GroupCount]{};ULONGLONG bytes[GroupCount]{};bool scanned[GroupCount]{};for(size_t i=0;i<app.rows.size();++i){auto&r=app.rows[i];const int g=groupOf(r.loc.id);++count[g];if(r.scanned){scanned[g]=true;if(!app.list||ListView_GetCheckState(app.list,int(i)))bytes[g]+=r.scan.bytes;}}
 for(int g=0;g<GroupCount;++g)if(count[g]){std::wstring h=grouped::header(groupName(g),count[g]);if(scanned[g])h+=L", "+sizeOf(bytes[g])+L" ticked";LVGROUP lg{};lg.cbSize=sizeof(lg);lg.mask=LVGF_HEADER;lg.pszHeader=h.data();ListView_SetGroupInfo(app.list,g,&lg);}}
bool isTicked(size_t i){return ListView_GetCheckState(app.list,int(i))==1;}
std::vector<size_t> tickedRows(){std::vector<size_t> v;for(size_t i=0;i<app.rows.size();++i)if(isTicked(i))v.push_back(i);return v;}
int selectedRow(){const int s=ListView_GetNextItem(app.list,-1,LVNI_SELECTED);return s>=0&&size_t(s)<app.rows.size()?s:-1;}
void setStatus(const std::wstring&m){SetWindowTextW(app.status,(opts.preview?L"Preview: no files are deleted"+(m.empty()?std::wstring():L" - "+m):m).c_str());}
// ---- what the rows say ----
// Error 5 (access denied) on part of a location is the normal unelevated case, not a failure.
std::wstring errorText(const tempclean::Scan&s){if(!s.error||s.error==ERROR_REPARSE_POINT_ENCOUNTERED)return L""; // the redirect case is explained by the scan's own notes
 if(s.error==ERROR_ACCESS_DENIED)return isAdmin()?L"Some folders could not be read":L"Needs administrator rights";
 return L"Some folders could not be read";} // short for the Note column; errorDetail has the Windows error for the details pane
std::wstring errorDetail(const tempclean::Scan&s){return s.error&&s.error!=ERROR_REPARSE_POINT_ENCOUNTERED?L" (Windows error "+std::to_wstring(s.error)+L")":L"";}
std::wstring noteOf(const Row&r){std::wstring n;auto add=[&](const std::wstring&t){if(!t.empty()){if(!n.empty())n+=L"; ";n+=t;}};
 if(r.loc.id==11)add(officeNote);
 if(r.scanned){for(auto&x:r.scan.notes)add(x);add(errorText(r.scan));}else add(r.loc.note);return n;}
std::wstring detailOf(const Row&r){return noteOf(r)+(r.scanned?errorDetail(r.scan):std::wstring());} // the details pane adds the Windows error the row's short note leaves out
// A row's note follows its name in the Location column (most rows have none, so a Note column was mostly empty); the label tip shows a long one in full.
constexpr const wchar_t*noteSeparator=L"  ·  ";
void fillRow(size_t i){const Row&r=app.rows[i];const std::wstring files=r.scanned?separated(r.scan.count):L"",size=r.scanned?sizeOf(r.scan.bytes):L"",note=noteOf(r),name=std::wstring(r.loc.name)+(note.empty()?L"":noteSeparator+note);
 ListView_SetItemText(app.list,int(i),0,const_cast<wchar_t*>(name.c_str()));ListView_SetItemText(app.list,int(i),1,const_cast<wchar_t*>(files.c_str()));ListView_SetItemText(app.list,int(i),2,const_cast<wchar_t*>(size.c_str()));refreshGroups();}
// Clean needs a finished scan of every ticked location (the scans stay when the selection changes) and something to delete.
std::vector<size_t> cleanRows(){std::vector<size_t> v;for(auto i:tickedRows())if(app.rows[i].scanned&&app.rows[i].scan.count)v.push_back(i);return v;}
bool cleanable(){const auto t=tickedRows();for(auto i:t)if(!app.rows[i].scanned)return false;return !cleanRows().empty();} // a finished scan found something; the preview build finds it too
bool canClean(){return !app.running&&!opts.preview&&cleanable();}
// What Open folder opens: the first part of the location; the Recycle Bin opens its shell folder; a pattern location (thumbcache_*.db) opens the folder it lists.
std::wstring openTarget(const Row&r){if(r.loc.recycleBin)return L"shell:RecycleBinFolder";const auto p=tempclean::parts(r.loc.path);if(p.empty())return L"";std::wstring base,pat;tempclean::splitPart(p[0],base,pat);return base;}
void layout();bool summaryShown=false;bool summaryWanted();
void sync(){const bool idle=!app.running;const int s=selectedRow();
 EnableWindow(app.scan,idle&&!tickedRows().empty());EnableWindow(app.show,idle&&s>=0&&app.rows[size_t(s)].scanned);EnableWindow(app.clean,canClean());EnableWindow(app.open,idle&&s>=0&&!openTarget(app.rows[size_t(s)]).empty());EnableWindow(app.list,!(app.running&&app.cleaning));
 // The main action follows the step: Scan until a scan of every ticked location is in, then a red "Clean 1.2 GB".
 const bool ready=canClean();ULONGLONG total=0;size_t files=0;for(auto i:cleanRows()){total+=app.rows[i].scan.bytes;files+=app.rows[i].scan.count;}
 auto lead=[](HWND b,bool on,bool danger){if(on)SetPropW(b,L"WaymarkPrimary",(HANDLE)1);else RemovePropW(b,L"WaymarkPrimary");if(on&&danger)SetPropW(b,L"WaymarkDanger",(HANDLE)1);else RemovePropW(b,L"WaymarkDanger");InvalidateRect(b,nullptr,FALSE);};
 lead(app.scan,!ready,false);lead(app.clean,ready,true);SetWindowTextW(app.clean,ready?(L"Clean "+sizeOf(total)).c_str():L"Clean");
 if(app.banner)InvalidateRect(app.banner,nullptr,FALSE);if(app.banner&&summaryWanted()!=summaryShown)layout();}
// After a scan (and until a clean or a new run), the banner is a summary card instead of one line.
bool summaryWanted(){return !app.running&&app.cleaned.empty()&&cleanable();}
COLORREF groupColor(int g){if(ui::highContrast)return GetSysColor(COLOR_HIGHLIGHT);static const COLORREF c[]={RGB(27,79,124),RGB(22,122,115),RGB(201,138,18),RGB(91,75,176)};return c[std::clamp(g,0,GroupCount-1)];}
void drawSummary(HDC dc,RECT r){HBRUSH g=CreateSolidBrush(ui::highContrast?GetSysColor(COLOR_WINDOW):ui::ground);FillRect(dc,&r,g);DeleteObject(g);
 ui::roundRect(dc,r,ui::d(8),ui::tokenColor(ui::white,COLOR_WINDOW),ui::hairline());SetBkMode(dc,TRANSPARENT);
 ULONGLONG bytes[GroupCount]{},total=0;size_t files=0;for(auto i:cleanRows()){bytes[groupOf(app.rows[i].loc.id)]+=app.rows[i].scan.bytes;total+=app.rows[i].scan.bytes;files+=app.rows[i].scan.count;}
 const int pad=ui::d(18),split=r.left+pad+ui::d(210);
 auto write=[&](const std::wstring& s,RECT at,HFONT f,COLORREF c,UINT align){auto old=SelectObject(dc,f);SetTextColor(dc,c);DrawTextW(dc,s.c_str(),-1,&at,align|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(dc,old);};
 write(sizeOf(total),RECT{r.left+pad,r.top+ui::d(10),split-ui::d(8),r.top+ui::d(48)},ui::title,ui::ink,DT_LEFT|DT_VCENTER);
 write((opts.preview?L"found in ":L"can be freed, ")+separated(files)+L" files",RECT{r.left+pad,r.top+ui::d(48),split-ui::d(8),r.top+ui::d(70)},ui::captionFont,ui::muted,DT_LEFT|DT_VCENTER);
 // One bar split by group, each group in its colour, then the groups by name and size.
 RECT bar{split,r.top+ui::d(20),r.right-pad,r.top+ui::d(34)};ui::roundRect(dc,bar,ui::d(7),ui::tintFill(),CLR_NONE);
 // Each group keeps a width you can see (like the WayDisk map); the largest give up room, so 787 KB beside 100 GB still shows.
 int shown=0;for(int k=0;k<GroupCount;++k)shown+=bytes[k]>0;const int gap=ui::d(2),room=std::max(1,int(bar.right-bar.left)-gap*std::max(0,shown-1)),least=std::min<int>(ui::d(40),room/std::max(shown,1));
 int widths[GroupCount]{};bool pinned[GroupCount]{};
 for(int round=0;round<GroupCount;++round){int free=room;ULONGLONG rest=0;for(int k=0;k<GroupCount;++k)if(bytes[k]){if(pinned[k])free-=least;else rest+=bytes[k];}bool again=false;
  for(int k=0;k<GroupCount;++k)if(bytes[k]&&!pinned[k]){widths[k]=int(double(std::max(free,0))*double(bytes[k])/double(std::max<ULONGLONG>(rest,1)));if(widths[k]<least){widths[k]=least;pinned[k]=true;again=true;}}
  if(!again)break;}
 int x=bar.left;for(int k=0,left=shown;k<GroupCount;++k)if(bytes[k]){--left;RECT part{x,bar.top,left?x+widths[k]:int(bar.right),bar.bottom};
  if(part.right>part.left)ui::roundRect(dc,part,ui::d(7),groupColor(k),CLR_NONE);x=part.right+gap;}
 int at=split;for(int k=0;k<GroupCount;++k)if(bytes[k]){const std::wstring label=std::wstring(groupName(k))+L"  "+sizeOf(bytes[k]);SIZE z{};auto old=SelectObject(dc,ui::captionFont);GetTextExtentPoint32W(dc,label.c_str(),int(label.size()),&z);SelectObject(dc,old);
  if(at+ui::d(14)+z.cx>r.right-pad)break;RECT dot{at,r.top+ui::d(50),at+ui::d(9),r.top+ui::d(59)};ui::roundRect(dc,dot,ui::d(2),groupColor(k),CLR_NONE);
  write(label,RECT{at+ui::d(14),r.top+ui::d(44),at+ui::d(14)+z.cx,r.top+ui::d(66)},ui::captionFont,ui::muted,DT_LEFT|DT_VCENTER);at+=ui::d(14)+z.cx+ui::d(18);}}
// The banner under the header: what is happening now, or what the last scan or clean found. Count first.
int bannerTone(){if(app.running||!app.cleaned.empty())return app.running?0:1;return 0;} // what can be freed is information, not a warning
bool nothingFound=false; // the last scan found no files at all (its empty locations were unticked)
std::uint32_t sessionOff=0; // locations a scan unticked because they were empty: for this window only, never saved as unticked
std::wstring bannerText(){if(app.running)return app.cleaning?L"Cleaning the ticked locations...":L"Scanning the ticked locations...";if(!app.cleaned.empty())return app.cleaned;
 if(nothingFound)return L"Nothing to clean. The scanned locations are empty.";
 if(cleanable()){ULONGLONG total=0;size_t files=0;for(auto i:cleanRows()){total+=app.rows[i].scan.bytes;files+=app.rows[i].scan.count;}return sizeOf(total)+(opts.preview?L" found in ":L" can be freed in ")+separated(files)+(files==1?L" file.":L" files.");}
 for(auto i:tickedRows())if(app.rows[i].scanned)return L"Nothing to clean in the ticked locations.";
 return L"Scanning the ticked locations. Nothing is deleted until you choose Clean.";}
// ---- text ----
std::wstring scanText(){size_t files=0;ULONGLONG bytes=0;std::wstring lines;
 for(auto i:app.job){const Row&r=app.rows[i];if(!r.scanned)continue;files+=r.scan.count;bytes+=r.scan.bytes;const auto n=detailOf(r);if(!n.empty())lines+=std::wstring(r.loc.name)+L": "+separated(r.scan.count)+(r.scan.count==1?L" file, ":L" files, ")+sizeOf(r.scan.bytes)+L"\r\n    "+n+L"\r\n";}
 return L"Scan finished. "+separated(files)+(files==1?L" file, ":L" files, ")+sizeOf(bytes)+L" in "+std::to_wstring(app.job.size())+(app.job.size()==1?L" location":L" locations")+L".\r\n\r\n"+lines+L"\r\n"
  +(opts.preview?L"Preview: no files are deleted. This build only shows what a clean would remove.":L"Choose Clean to delete the ticked locations. You are asked to confirm first.");}
std::wstring cleanText(){std::wstring lines;size_t deleted=0,inUse=0,refused=0,changed=0;ULONGLONG freed=0;
 for(auto&r:app.results){deleted+=r.deleted;inUse+=r.inUse;refused+=r.refused;changed+=r.changed;freed+=r.freed;for(auto&row:app.rows)if(row.loc.id==r.location){lines+=std::wstring(row.loc.name)+L": deleted "+std::to_wstring(r.deleted)+L", "+std::to_wstring(r.inUse)+L" in use, "+std::to_wstring(r.refused)+L" refused"+(r.changed?L", "+std::to_wstring(r.changed)+L" changed or unverified":L"")+L", freed "+sizeOf(r.freed)+L"\r\n";const auto n=detailOf(row);if(!n.empty())lines+=L"    "+n+L"\r\n";}}
 std::wstring t=L"Deleted "+std::to_wstring(deleted)+(deleted==1?L" item":L" items")+L", freed "+sizeOf(freed)+L".\r\n";
 if(changed)t+=std::to_wstring(changed)+L" skipped: changed since Scan or identity could not be verified.\r\n";
 if(inUse)t+=std::to_wstring(inUse)+L" in use (skipped).\r\n";if(refused)t+=std::to_wstring(refused)+L" refused (outside the folder or could not be removed).\r\n";
 return t+L"\r\n"+lines+L"\r\nScan again to see what is left.";}
// At most kShowCap lines are built, so this is small enough for the UI thread.
std::wstring filesText(const Row&r){if(!r.scanned)return L"Scan first, then choose Show files.";
 std::wstring t=L"Files in "+std::wstring(r.loc.name)+L" ("+std::to_wstring(r.scan.count)+L" "+(r.scan.count==1?L"item":L"items")+L", "+sizeOf(r.scan.bytes)+L")\r\n\r\n";
 if(r.scan.files.empty())return t+L"Nothing found.";
 const size_t n=std::min(r.scan.files.size(),kShowCap);
 for(size_t i=0;i<n;++i){auto&f=r.scan.files[i];t+=r.loc.recycleBin?f.path+L"  -  "+std::to_wstring(f.items)+L" items, "+sizeOf(f.bytes)+L"\r\n":f.path+L"  ("+sizeOf(f.bytes)+L")\r\n";}
 if(r.scan.files.size()>n)t+=L"... and "+std::to_wstring(r.scan.files.size()-n)+L" more\r\n";return t;}
// ---- questions ----
// Every question is a TaskDialog; the safe choice (Cancel / Keep running) is the default and Esc.
int ask(const wchar_t*instruction,const wchar_t*content,const std::wstring&expanded,TASKDIALOG_BUTTON yes,const wchar_t*no){return ui::ask(app.window,L"WayClean",instruction,content,expanded,yes,no);}
bool confirmClose(){const wchar_t*content=app.cleaning?L"The location being cleaned finishes first, later locations do not start, and files already deleted cannot be restored. Choose Keep running to let it finish and see the result.":L"The scan stops after the current location. Nothing is deleted.";
 return ask(L"Stop WayClean and close?",content,L"",{kStop,L"Stop after the current location and close"},L"Keep running")==kStop;}
// ---- work (scan and clean run on one worker; results come back as posted messages) ----
struct Job{HWND window;WPARAM seq;bool clean;std::vector<Location> locs;std::vector<tempclean::Scan> scans;}; // a clean gets each location's own Scan (with its pinned roots), never a new one
struct ScanMsg{size_t index;tempclean::Scan scan;};
struct CleanMsg{tempclean::Result result;};
DWORD WINAPI worker(void*p){std::unique_ptr<Job> j(static_cast<Job*>(p));std::vector<tempclean::Result> rs;
#ifndef TEMP_CLEANER_INERT
 const bool com=j->clean&&SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)); // SHEmptyRecycleBinW needs COM on this thread (the fake does not)
#endif
 for(size_t i=0;i<j->locs.size();++i){
#ifdef TEMP_CLEANER_TEST
  if(testGate)WaitForSingleObject(testGate,10000);
#endif
  if(stopWork)break;
  if(j->clean){auto*m=new CleanMsg{tempclean::clean(j->locs[i],j->scans[i])};rs.push_back(m->result);if(!PostMessageW(j->window,msgClean,j->seq,reinterpret_cast<LPARAM>(m)))delete m;}
  else{auto*m=new ScanMsg{i,tempclean::scan(j->locs[i])};if(!PostMessageW(j->window,msgScan,j->seq,reinterpret_cast<LPARAM>(m)))delete m;}}
 if(j->clean&&!rs.empty())tempclean::logRun(j->locs,rs); // one bench-log row per Clean (also for a stopped one)
#ifndef TEMP_CLEANER_INERT
 if(com)CoUninitialize();
#endif
 PostMessageW(j->window,msgDone,j->seq,0);--workers;return 0;}
progress_card::Card workCard(){using namespace progress_card;Card c;const size_t total=app.job.size();c.permille=total?int(app.done*1000/total):0;
 c.title=app.done<total?std::wstring(app.cleaning?L"Cleaning ":L"Scanning ")+app.rows[app.job[app.done]].loc.name:std::wstring(L"Finishing");c.detail=L"Location "+std::to_wstring(std::min(app.done+1,total))+L" of "+std::to_wstring(total);
 if(app.cleaning){c.figures.push_back({L"Freed",sizeOf(app.tallyFreed),-1});c.figures.push_back({L"In use",std::to_wstring(app.tallyInUse),-1});}else{c.figures.push_back({L"Files",std::to_wstring(app.tallyFiles),-1});c.figures.push_back({L"Size",sizeOf(app.tallyBytes),-1});}
 for(size_t i=0;i<total;++i){const bool skipped=app.cleaning&&i<app.results.size()&&(app.results[i].inUse||app.results[i].refused||app.results[i].changed);Step s{app.rows[app.job[i]].loc.name,L"",i<app.done?(skipped?Warned:Done):i==app.done?Running:Queued};c.steps.push_back(s);}return c;}
void showCard(){SetWindowTextW(app.card,progress_card::summary(workCard()).c_str());InvalidateRect(app.card,nullptr,FALSE);}
void groupIcons(){grouped::icons(app.list,{{0xE713,RGB(0,103,192)},{0xE774,RGB(110,70,170)},{0xE71D,RGB(46,125,50)},{0xE7BA,RGB(196,89,17)}});} // Windows, Browsers, Apps, Review first
void layout();
void startWork(bool clean){if(clean&&opts.preview)return; // second guard, where the delete starts
 const auto idx=clean?cleanRows():tickedRows();if(idx.empty()||app.running)return;
 ++app.seq;stopWork=false;nothingFound=false;app.job=idx;app.done=0;app.results.clear();app.tallyFiles=app.tallyInUse=0;app.tallyBytes=app.tallyFreed=0;app.cleaning=clean;app.running=true;if(!clean)app.cleaned.clear(); /* a new scan replaces the last clean result in the banner */
 auto*j=new Job{app.window,WPARAM(app.seq),clean,{},{}};for(auto i:idx){j->locs.push_back(app.rows[i].loc);if(clean)j->scans.push_back(app.rows[i].scan);else{app.rows[i].scanned=false;app.rows[i].scan=tempclean::Scan{};fillRow(i);}}
 ShowWindow(app.card,SW_SHOWNA);showCard();layout();setStatus(clean?L"Cleaning. Please wait.":opts.preview?L"Scanning.":L"Scanning. Nothing is deleted.");sync();
 ++workers;app.thread=CreateThread(nullptr,0,worker,j,0,nullptr);
 if(!app.thread){--workers;delete j;app.running=false;ShowWindow(app.card,SW_HIDE);layout();setStatus(L"WayClean could not start the work. Try again.");sync();}}
void askClean(){if(!canClean())return;const auto idx=cleanRows();std::wstring names,detail;ULONGLONG bytes=0;bool bin=false,office=false;
 for(auto i:idx){const Row&r=app.rows[i];names+=(names.empty()?L"":L", ")+std::wstring(r.loc.name);bytes+=r.scan.bytes;bin=bin||r.loc.recycleBin;office=office||r.loc.id==11;detail+=std::wstring(r.loc.name)+L": "+std::to_wstring(r.scan.count)+L" "+(r.scan.count==1?L"item, ":L"items, ")+sizeOf(r.scan.bytes)+L"\r\n";}
 const std::wstring head=L"Clean "+std::to_wstring(idx.size())+(idx.size()==1?L" location?":L" locations?");
 const std::wstring content=names+L"\n\nAbout "+sizeOf(bytes)+L" will be deleted.\n\nFiles are deleted straight away, not moved to the Recycle Bin, and cannot be restored."+(bin?L" The Recycle Bin on each scanned drive is emptied completely, including anything recycled after the scan, and cannot be brought back.":L"")+L" Files that are in use are skipped."+(office?L"\n\nOffice file cache may hold files waiting to upload.":L"");
 if(ask(head.c_str(),content.c_str(),detail,{kClean,L"Clean"},L"Cancel")==kClean)startWork(true);}
void showText(const std::wstring& t,bool plainScan=false){SetWindowTextW(app.text,t.c_str());app.plainScan=plainScan;}
bool scanHasNotes(){for(auto i:app.job)if(app.rows[i].scanned&&!detailOf(app.rows[i]).empty())return true;return false;}
void finishWork(bool current){if(app.thread){WaitForSingleObject(app.thread,5000);CloseHandle(app.thread);app.thread=nullptr;}app.running=false;ShowWindow(app.card,SW_HIDE);
 if(!current){showText(L"The selection changed. Choose Scan to check the ticked locations.");setStatus(L"");}
 else if(app.cleaning){const auto done=cleanText();showText(done);app.cleaned=done.substr(0,done.find_first_of(L"\r\n"));for(auto&r:app.results)for(size_t i=0;i<app.rows.size();++i)if(app.rows[i].loc.id==r.location){app.rows[i].scanned=false;app.rows[i].scan=tempclean::Scan{};fillRow(i);} // the old scan is spent
  setStatus(L"Done. Scan again to see what is left.");progress_card::flashIfAway(app.window);}
 else{ // a location the scan read in full and found empty is unticked, so the list shows what Clean would act on
  size_t found=0;app.loading=true;for(auto i:app.job){auto&r=app.rows[i];if(!r.scanned)continue;found+=r.scan.count;
   if(!r.scan.count&&!r.scan.error&&r.scan.notes.empty()&&r.loc.note.empty()&&ListView_GetCheckState(app.list,int(i))){ListView_SetCheckState(app.list,int(i),FALSE);sessionOff|=tempclean::locationBit(r.loc.id);}}
  app.loading=false;nothingFound=!found;refreshGroups();
  showText(scanText(),!scanHasNotes());setStatus(canClean()?L"Scan finished. Choose Clean to delete.":opts.preview?L"":L"Scan finished.");progress_card::flashIfAway(app.window);}
 layout();sync();}
// Ticking or unticking: the scans stay, but Clean needs every ticked location scanned. A scan still running no longer applies (its late results are dropped by seq).
// WayClean remembers which locations are ticked (0.9.2; Preferences no longer lists them). Another program saving in
// between reloads the saved values first, so nothing else in the preferences is overwritten.
static app_preferences::Snapshot savedChoice;static bool choiceLoaded=false;
// The mask a tick produces: the ticked rows, plus the ones a scan unticked for being empty (they stay chosen).
[[maybe_unused]] static std::uint32_t tickedMask(){std::uint32_t mask=sessionOff;for(size_t i=0;i<app.rows.size();++i)if(ListView_GetCheckState(app.list,int(i))==1)mask|=tempclean::locationBit(app.rows[i].loc.id);return mask;}
#ifdef TEMP_CLEANER_INERT
static void rememberTicks(){} // the test build has no preferences store
static void finishTicks(){}
#else
// One writer thread saves the latest mask; the registry flush and the preferences lock (up to 10 s) never hold up the window.
// After the window it owns savedChoice. finishTicks, on close, lets it write the last mask and waits for it.
static std::mutex tickLock;static std::condition_variable tickWake;static std::thread tickWriter;static bool tickPending=false,tickStop=false;static std::uint32_t tickNext=0;
static void writeTicks(std::uint32_t mask){if(mask==savedChoice.config.selectedCleanerLocationIDs)return;
 for(int attempt=0;attempt<2;++attempt){auto proposed=savedChoice.config;proposed.selectedCleanerLocationIDs=mask;app_preferences::Snapshot next;
  if(!app_preferences::save(savedChoice,proposed,next).error){savedChoice=std::move(next);return;}app_preferences::Snapshot fresh;if(app_preferences::load(fresh))return;savedChoice=std::move(fresh);}}
static void rememberTicks(){if(opts.preview||!choiceLoaded)return;{std::lock_guard<std::mutex> g(tickLock);tickNext=tickedMask();tickPending=true;}
 if(!tickWriter.joinable())try{tickWriter=std::thread([]{std::unique_lock<std::mutex> l(tickLock);for(;;){tickWake.wait(l,[]{return tickPending||tickStop;});
  if(tickPending){const auto mask=tickNext;tickPending=false;l.unlock();writeTicks(mask);l.lock();continue;}return;}});}catch(...){std::lock_guard<std::mutex> g(tickLock);tickPending=false;writeTicks(tickNext);return;}
 tickWake.notify_one();}
static void finishTicks(){if(!tickWriter.joinable())return;{std::lock_guard<std::mutex> g(tickLock);tickStop=true;}tickWake.notify_one();tickWriter.join();}
#endif
void selectionChanged(){if(app.loading||(app.running&&app.cleaning))return;app.cleaned.clear();nothingFound=false;if(app.running){++app.seq;stopWork=true;}refreshGroups();sync();if(!app.running)setStatus(canClean()?L"Ready. Choose Clean to delete the scanned files.":L"Choose Scan to check the ticked locations.");}

void layout(){if(!app.status)return;RECT r{};GetClientRect(app.window,&r);const int W=MulDiv(r.right,96,int(ui::dpi)),H=MulDiv(r.bottom,96,int(ui::dpi));ui::clearCards(app.window);
 ui::place(ui::brandControl,24,16,40,40);ui::place(app.head,80,12,W-104,34);ui::place(app.sub,80,48,W-104,23);
 const bool roomy=H>=480; // the banner only where it does not push the actions off a small screen; the status line says the same
 summaryShown=summaryWanted();const int bannerH=summaryShown?80:44;ShowWindow(app.banner,roomy?SW_SHOWNA:SW_HIDE);ui::place(app.banner,24,84,W-48,bannerH);
 const bool result=app.running||(GetWindowTextLengthW(app.text)>0&&!app.plainScan); // before the first scan the list takes the whole height: the banner already says what to do
 // While work runs the area under the list holds the progress card, as tall as the card needs; otherwise the result text.
 const int resultH=app.running?std::max(88,progress_card::height(workCard(),W-72)+24):88;
 const int top=roomy?96+bannerH:88,gap=16,btnH=36,avail=H-top-gap-gap-btnH-24,listH=result?std::max(100,avail-resultH):avail+gap,resH=result?resultH:0,ry=top+listH+gap,by=(result?ry+resH+gap:top+listH+gap)+12;
 ui::card(app.window,24,top,W-48,listH);if(result)ui::card(app.window,24,ry,W-48,resH);ShowWindow(app.text,result&&!app.running?SW_SHOWNA:SW_HIDE);ui::place(app.list,30,top+12,W-60,listH-24);
 const int vscroll=ui::scrollbarWidth(app.list);
 int names=ui::textPx(app.window,ui::strong,L"Location");for(auto&row:app.rows)names=std::max(names,ui::textPx(app.window,ui::body,row.loc.name));names+=ui::d(40); // names plus the check box; small columns are sized from measured text (it does not scale evenly with DPI)
 const int tableWidth=ui::d(W-60)-vscroll-4,c1=ui::fitColumn(app.list,L"Files",{L"1,234,567"}),c2=ui::fitColumn(app.list,L"Size",{L"9999.9 GB"}),c0=std::max<int>(names,tableWidth-c1-c2); // Location (with its note) takes the rest
 ListView_SetColumnWidth(app.list,0,c0);ListView_SetColumnWidth(app.list,1,c1);ListView_SetColumnWidth(app.list,2,c2);ui::wholeRows(app.list,GroupCount); // after the columns: a horizontal scroll bar takes height too
 ui::place(app.text,36,ry+12,W-72,resH-24);ui::place(app.card,36,ry+12,W-72,resH-24);
 ui::actionBar(app.window,by-12);int x=24;for(HWND b:{app.scan,app.show,app.open,app.clean}){const int w=ui::fitButton(b);ui::place(b,x,by,w,btnH);x+=w+8;}
 ui::place(app.status,x+8,by+8,std::max(40,W-24-x-8),28);ui::laidOut(app.window);} // the status follows the buttons on their row
LRESULT CALLBACK windowProc(HWND w,UINT msg,WPARAM wp,LPARAM lp){if(LRESULT painted=0;ui::paintSurface(w,msg,painted))return painted;
 switch(msg){
 case WM_CREATE:{app=App();app.window=w;SetPropW(w,L"WaymarkCanvas",(HANDLE)1);ui::init(w);ui::surface(w);
  app.head=ui::canvasText(app.window,L"WayClean",idHead,ui::title);app.sub=ui::canvasText(app.window,(L"Cleans temporary files for Windows account: "+accountName()).c_str(),idSub,nullptr,SS_ENDELLIPSIS);ui::secondary(app.sub);
  app.list=CreateWindowExW(0,WC_LISTVIEWW,L"Locations",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS,0,0,1,1,w,(HMENU)(INT_PTR)idList,nullptr,nullptr);
  ListView_SetExtendedListViewStyle(app.list,LVS_EX_CHECKBOXES|LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);SendMessageW(app.list,WM_SETFONT,(WPARAM)ui::body,TRUE);ui::modern(app.list);
  grouped::enable(app.list);groupIcons();const wchar_t*heads[]={L"Location",L"Files",L"Size"};for(int i=0;i<3;++i){LVCOLUMNW c{};c.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_FMT;c.fmt=i==1||i==2?LVCFMT_RIGHT:LVCFMT_LEFT;c.pszText=const_cast<wchar_t*>(heads[i]);c.cx=120;ListView_InsertColumn(app.list,i,&c);}ui::polishList(app.list);
  app.text=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|ES_READONLY|WS_VSCROLL|ES_AUTOVSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)idText,nullptr,nullptr);SendMessageW(app.text,WM_SETFONT,(WPARAM)ui::captionFont,TRUE);SendMessageW(app.text,EM_LIMITTEXT,4000000,0);ui::autoScroll(app.text);ui::modern(app.text);
  app.banner=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)idBanner,nullptr,nullptr);
  app.scan=ui::button(w,L"Scan",idScan);app.show=ui::glyphButton(w,L"Show files",idShow,0xE721);app.open=ui::glyphButton(w,L"Open folder",idOpen,0xE838);app.clean=ui::button(w,L"Clean",idClean,true); // workflow order; the main action ends the row
  app.card=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)idCard,nullptr,nullptr);app.status=ui::canvasText(app.window,L"",idStatus,nullptr,SS_ENDELLIPSIS);ui::secondary(app.status);
  app.loading=true;for(auto&l:tempclean::locations())app.rows.push_back({l});
  for(int g=0;g<GroupCount;++g)grouped::add(app.list,g,groupName(g),false,g);
  for(size_t i=0;i<app.rows.size();++i){LVITEMW it{};it.mask=LVIF_TEXT|LVIF_GROUPID;it.iGroupId=groupOf(app.rows[i].loc.id);it.iItem=int(i);it.pszText=const_cast<wchar_t*>(app.rows[i].loc.name);ListView_InsertItem(app.list,&it);ListView_SetCheckState(app.list,int(i),(opts.selectedLocations&tempclean::locationBit(app.rows[i].loc.id))?TRUE:FALSE);fillRow(i);}
  app.loading=false; // no row is selected until the technician picks one (no stock highlight band at open)
  std::wstring instruction; // the banner and the status line already say what to do; the result area stays empty until there is a result
  if(opts.preferencesError)instruction=L"Saved settings could not be loaded (Windows error "+std::to_wstring(opts.preferencesError)+L"). Safe default locations are selected.";
  showText(instruction);setStatus(opts.preferencesError?L"Saved settings unavailable; safe defaults selected.":L"");sync();layout();return 0;}
 case WM_SIZE:layout();return 0;
 case WM_MOUSEWHEEL:return ui::forwardWheel(app.list,msg,wp,lp); // the list scrolls wherever the pointer is
 case WM_GETMINMAXINFO:{auto m=reinterpret_cast<MINMAXINFO*>(lp);RECT work{};SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);m->ptMinTrackSize={std::min<LONG>(ui::d(720),work.right-work.left),std::min<LONG>(ui::d(minHeightDip),work.bottom-work.top)};return 0;}
 case WM_DPICHANGED:ui::changeDpi(w,wp,lp);groupIcons();layout();return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(wp,lp))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:ui::changeDpi(w,MAKELONG(ui::dpi,ui::dpi),0);layout();return 0;
 case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:return ui::color(reinterpret_cast<HDC>(wp),reinterpret_cast<HWND>(lp));
 case WM_DRAWITEM:if(reinterpret_cast<DRAWITEMSTRUCT*>(lp)->CtlID==UINT(idBanner)){ui::buffered(reinterpret_cast<DRAWITEMSTRUCT*>(lp),[](DRAWITEMSTRUCT*d){if(summaryShown)drawSummary(d->hDC,d->rcItem);else ui::banner(d->hDC,d->rcItem,bannerTone(),bannerText(),ui::ground);});return TRUE;}
  if(reinterpret_cast<DRAWITEMSTRUCT*>(lp)->CtlID==UINT(idCard)){ui::buffered(reinterpret_cast<DRAWITEMSTRUCT*>(lp),[](DRAWITEMSTRUCT*d){progress_card::draw(d->hDC,d->rcItem,workCard(),ui::progressStyle());});return TRUE;}if(ui::drawButton(lp))return TRUE;break;
 case WM_NOTIFY:{if(LRESULT drawn=0;grouped::drawHeader(lp,drawn,app.list))return drawn;auto n=reinterpret_cast<NMLISTVIEW*>(lp);if(n->hdr.hwndFrom==app.list&&n->hdr.code==LVN_ITEMCHANGED&&!app.loading&&(n->uChanged&LVIF_STATE)){if((n->uNewState^n->uOldState)&LVIS_STATEIMAGEMASK){if(n->iItem>=0&&size_t(n->iItem)<app.rows.size())sessionOff&=~tempclean::locationBit(app.rows[size_t(n->iItem)].loc.id); /* a row the technician ticks or unticks is theirs again */selectionChanged();rememberTicks();}else if((n->uNewState^n->uOldState)&LVIS_SELECTED)sync();}return 0;}
 case WM_COMMAND:{if(HIWORD(wp)!=BN_CLICKED)return 0;const int id=LOWORD(wp);
  if(id==idScan){if(!app.running)startWork(false);}
  else if(id==idShow){const int s=selectedRow();if(!app.running&&s>=0){showText(filesText(app.rows[size_t(s)]));layout();setStatus(L"Showing files in "+std::wstring(app.rows[size_t(s)].loc.name)+L".");}}
  else if(id==idClean)askClean();
  else if(id==idOpen){const int s=selectedRow();if(!app.running&&s>=0){const auto t=openTarget(app.rows[size_t(s)]);if(!t.empty())openFolder(t);}}
  return 0;}
 case msgScan:{std::unique_ptr<ScanMsg> m(reinterpret_cast<ScanMsg*>(lp));
  if(wp==WPARAM(app.seq)&&app.running&&!app.cleaning&&m->index<app.job.size()){const size_t i=app.job[m->index];auto&r=app.rows[i];r.scan=std::move(m->scan);r.scanned=true;fillRow(i);++app.done;app.tallyFiles+=r.scan.count;app.tallyBytes+=r.scan.bytes;showCard();}return 0;} // a stale result (selection changed, rescan started) is dropped
 case msgClean:{std::unique_ptr<CleanMsg> m(reinterpret_cast<CleanMsg*>(lp));
  if(wp==WPARAM(app.seq)&&app.running&&app.cleaning){app.results.push_back(m->result);++app.done;app.tallyFreed+=m->result.freed;app.tallyInUse+=m->result.inUse;showCard();}return 0;}
 case msgDone:finishWork(wp==WPARAM(app.seq)&&!app.closeAfter);if(app.closeAfter)DestroyWindow(w);return 0;
 case WM_CLOSE:
  if(app.running){if(app.closeAfter||!confirmClose())return 0; /* already stopping, or Keep running */if(!app.running){DestroyWindow(w);return 0;} /* it finished while asking */
   app.closeAfter=true;stopWork=true;EnableWindow(app.list,FALSE);setStatus(L"Stopping after the current location, then closing.");return 0;}
  DestroyWindow(w);return 0;
 case WM_DESTROY:
  stopWork=true;while(workers>0)Sleep(5); // the worker only touches its own copies; wait so the fixture's fake never changes under it
  finishTicks(); // the last tick is saved before the program ends (the window is already gone)
  ui::cleanup();
#ifndef TEMP_CLEANER_TEST
  PostQuitMessage(0);
#endif
  return 0;
 }
 return DefWindowProcW(w,msg,wp,lp);}
HWND createWindow(HINSTANCE instance){WNDCLASSW c{};c.hInstance=instance;c.lpfnWndProc=windowProc;c.lpszClassName=L"WaymarkTempCleaner";c.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
 if(!RegisterClassW(&c)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return nullptr;
 HWND w=CreateWindowExW(0,c.lpszClassName,opts.preview?L"Waymark - WayClean (preview)":L"Waymark - WayClean",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1000,700,nullptr,nullptr,instance,nullptr);
 if(w){ui::initialSize(w,1000,700);layout();}
 return w;}
}
#ifndef TEMP_CLEANER_TEST
namespace {
void parse(int argc,wchar_t**argv){for(int i=1;i<argc;++i)if(!_wcsicmp(argv[i],L"--preview"))opts.preview=true;
#ifdef TEMP_CLEANER_FORCE_PREVIEW
 opts.preview=true;
#endif
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show){int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);if(argv){parse(argc,argv);LocalFree(argv);}else opts.preview=true;
 if(!opts.preview){app_preferences::Snapshot saved;const DWORD error=app_preferences::load(saved);applySavedDefaults(saved,error);choiceLoaded=!error;if(!error)savedChoice=saved;}
 ui::awareness();INITCOMMONCONTROLSEX common{sizeof(common),ICC_LISTVIEW_CLASSES|ICC_PROGRESS_CLASS|ICC_STANDARD_CLASSES};InitCommonControlsEx(&common);CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_USER_DIRS);
 HWND w=createWindow(instance);if(!w)return 2;ShowWindow(w,show);
 PostMessageW(w,WM_COMMAND,MAKEWPARAM(idScan,BN_CLICKED),0); /* scanning only reads, so it starts at once: sizes are there when the window opens */
 MSG m{};while(GetMessageW(&m,nullptr,0,0)>0){if(m.message==WM_KEYDOWN&&m.wParam==VK_F5){if(IsWindowEnabled(app.scan))SendMessageW(w,WM_COMMAND,MAKEWPARAM(idScan,BN_CLICKED),0);continue;}if(!IsDialogMessageW(w,&m)){TranslateMessage(&m);DispatchMessageW(&m);}}return int(m.wParam);}
#endif
#ifdef TEMP_CLEANER_TEST
#include <cstdio>
// Hidden-window fixture over the in-memory fake core (TEMP_CLEANER_INERT): no dialog is shown and no real file, folder, link or Recycle Bin is touched.
namespace tc=tempclean;
static int failures=0,logCalls=0;
#define CHECK(c) do{if(!(c)){++failures;std::printf("FAIL line %d: %s\n",__LINE__,#c);}}while(0)
static void pump(){MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}}
template<class F> static bool until(F done,ULONGLONG ms=5000){const ULONGLONG t=GetTickCount64();while(GetTickCount64()-t<ms){pump();if(done())return true;Sleep(5);}return done();}
static void click(int id){SendMessageW(app.window,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),0);}
static bool has(const std::wstring&t,const wchar_t*part){return t.find(part)!=std::wstring::npos;}
static std::wstring textOf(HWND c){std::wstring b(300000,L'\0');b.resize(size_t(GetWindowTextW(c,b.data(),int(b.size()))));return b;}
static std::wstring cellOf(int row,int col){wchar_t b[512]{};ListView_GetItemText(app.list,row,col,b,512);return b;}
static std::wstring nameCell(int row){const auto c=cellOf(row,0);const auto at=c.find(noteSeparator);return at==std::wstring::npos?c:c.substr(0,at);} // the location name
static std::wstring noteCell(int row){const auto c=cellOf(row,0);const auto at=c.find(noteSeparator);return at==std::wstring::npos?std::wstring():c.substr(at+wcslen(noteSeparator));} // the note after it
static const std::wstring U=L"C:\\Profiles\\T",LA=U+L"\\AppData\\Local";
static std::vector<std::wstring> opened;static std::wstring lastLogRow;
static void captureLog(std::initializer_list<std::wstring> f){++logCalls;lastLogRow=bench_log::line(f);}
static bool recordOpen(const std::wstring&t){opened.push_back(t);return true;}
static bool notElevated(){return false;}
static bool elevatedYes(){return true;}
static std::wstring testAccount(){return L"Technician.Account01";}
static void dirs(std::initializer_list<std::wstring> v){for(auto&d:v)tc::fake::addDir(d);}
// A believable profile: User Temp with a file in use, Windows Temp, Chrome cache, Office file cache, thumbnail cache and a Recycle Bin on C:.
static void seedFs(){tc::fake::anchors()={U,LA,L"C:\\Windows",L"C:\\ProgramData"};dirs({U,U+L"\\AppData",LA,L"C:\\Windows",L"C:\\ProgramData"});
 tc::fake::env()[L"TEMP"]=LA+L"\\Temp";tc::fake::drives()={L"C:\\",L"D:\\"};tc::fake::bins()[L"C:\\"]={999000000000ull,1234567};
 dirs({LA+L"\\Temp",LA+L"\\Temp\\sub"});tc::fake::addFile(LA+L"\\Temp\\a.tmp",1000);tc::fake::addFile(LA+L"\\Temp\\sub\\b.tmp",2000);tc::fake::addFile(LA+L"\\Temp\\busy.tmp",300);tc::fake::nodes()[LA+L"\\Temp\\busy.tmp"].inUse=true;
 dirs({L"C:\\Windows\\Temp"});tc::fake::addFile(L"C:\\Windows\\Temp\\w.tmp",500);
 dirs({LA+L"\\Google",LA+L"\\Google\\Chrome",LA+L"\\Google\\Chrome\\User Data",LA+L"\\Google\\Chrome\\User Data\\Default",LA+L"\\Google\\Chrome\\User Data\\Default\\Cache"});tc::fake::addFile(LA+L"\\Google\\Chrome\\User Data\\Default\\Cache\\data_0",4096);
 dirs({LA+L"\\Microsoft",LA+L"\\Microsoft\\Office",LA+L"\\Microsoft\\Office\\16.0",LA+L"\\Microsoft\\Office\\16.0\\OfficeFileCache"});tc::fake::addFile(LA+L"\\Microsoft\\Office\\16.0\\OfficeFileCache\\f.dat",8000);
 dirs({LA+L"\\Microsoft\\Windows",LA+L"\\Microsoft\\Windows\\Explorer"});tc::fake::addFile(LA+L"\\Microsoft\\Windows\\Explorer\\thumbcache_32.db",100);tc::fake::addFile(LA+L"\\Microsoft\\Windows\\Explorer\\thumbcache_96.db",200);}
static void fresh(){tc::fake::reset();tc::logLine=captureLog;logCalls=0;lastLogRow.clear();opened.clear();answer=IDCANCEL;questions=0;lastDefault=0;lastInstruction.clear();lastContent.clear();lastExpanded.clear();opts=Options{};
 accountName=testAccount;isAdmin=notElevated;openFolder=recordOpen;seedFs();}
static HWND open(){HWND w=createWindow(GetModuleHandleW(nullptr));pump();return w;}
static void closeNow(HWND w){if(IsWindow(w)){SendMessageW(w,WM_CLOSE,0,0);until([w]{return !IsWindow(w);});}}
static int rowOfId(unsigned id){for(size_t i=0;i<app.rows.size();++i)if(app.rows[i].loc.id==id)return int(i);return -1;}
static bool ticked(unsigned id){return ListView_GetCheckState(app.list,rowOfId(id))==1;}
static void tick(unsigned id,bool on){ListView_SetCheckState(app.list,rowOfId(id),on?TRUE:FALSE);}
static void scanNow(){click(idScan);until([]{return !app.running;});}
static void select(unsigned id){const int r=rowOfId(id);ListView_SetItemState(app.list,r,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);pump();}
static ULONGLONG tickedBytes(){ULONGLONG b=0;for(size_t i=0;i<app.rows.size();++i)if(ticked(app.rows[i].loc.id))b+=app.rows[i].scan.bytes;return b;}

static void tabOrderAndLayout(){fresh();HWND w=open();
 const std::vector<HWND> expect={app.list,app.text,app.scan,app.show,app.open,app.clean};std::vector<HWND> seq;
 for(HWND c=GetWindow(w,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT))if(std::find(expect.begin(),expect.end(),c)!=expect.end())seq.push_back(c);
 CHECK(seq==expect);
 tick(8,true);scanNow();app.rows[1].scan.error=ERROR_ACCESS_DENIED;app.rows[rowOfId(8)].scan.bytes=9999000000000ull;minHeightDip=420; // Recycle Bin is off by default; tick it for the widest size cell // widest cells: 1234567 items, 9999.0 GB (sizeText has no TB step), the longest fixed notes
 for(bool adm:{false,true})for(UINT dpi:{96u,120u}){isAdmin=adm?elevatedYes:notElevated;fillRow(1);fillRow(size_t(rowOfId(8)));ui::changeDpi(w,MAKELONG(dpi,dpi),0);SendMessageW(w,WM_SIZE,0,0);
 for(int tall:{640,394})for(int width:{0,720,1000,1400}){ // 0 = the real minimum the window allows (its minimum includes the frame, so the client is narrower than 720 DIP); 394 DIP = a small screen
  if(width){RECT r{0,0,ui::d(width),ui::d(tall)};AdjustWindowRect(&r,(DWORD)GetWindowLongPtrW(w,GWL_STYLE),FALSE);SetWindowPos(w,nullptr,0,0,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOMOVE|SWP_NOACTIVATE);}
  else{MINMAXINFO mm{};SendMessageW(w,WM_GETMINMAXINFO,0,reinterpret_cast<LPARAM>(&mm));SetWindowPos(w,nullptr,0,0,mm.ptMinTrackSize.x,ui::d(tall)+80,SWP_NOZORDER|SWP_NOMOVE|SWP_NOACTIVATE);}
  pump();
  RECT c{};GetClientRect(w,&c);if(width)CHECK(c.right==ui::d(width));else CHECK(c.right<ui::d(720)&&c.right>ui::d(640));int bad=0,n=0;
  for(HWND k=GetWindow(w,GW_CHILD);k;k=GetWindow(k,GW_HWNDNEXT)){RECT b{};GetWindowRect(k,&b);MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&b),2);++n;if(b.left<0||b.top<0||b.right>c.right||b.bottom>c.bottom||b.right<=b.left||b.bottom<=b.top)++bad;}
  if(bad)std::printf("%d of %d controls outside the client at %d DIP, %u dpi\n",bad,n,width,dpi);CHECK(bad==0);
  {HWND hd=ListView_GetHeader(app.list);HDC dc=GetDC(hd);HGDIOBJ old=SelectObject(dc,ui::strong);for(int col=0;col<3;++col){wchar_t t[64]{};LVCOLUMNW lc{};lc.mask=LVCF_TEXT;lc.pszText=t;lc.cchTextMax=64;ListView_GetColumn(app.list,col,&lc);SIZE s{};GetTextExtentPoint32W(dc,t,int(wcslen(t)),&s);
   if(s.cx+ui::d(12)>ListView_GetColumnWidth(app.list,col)){std::printf("header \"%ls\" is %ld px in %d at %d DIP, %u dpi\n",t,s.cx,ListView_GetColumnWidth(app.list,col),width,dpi);CHECK(false);}}SelectObject(dc,old);ReleaseDC(hd,dc);} // every header fits its column
  {int clipped=0;for(int row=0;row<ListView_GetItemCount(app.list);++row)for(int col=0;col<3;++col){const std::wstring cell=col==0?nameCell(row):cellOf(row,col); /* a note after the name may end in an ellipsis; the label tip and the details have the rest */
    const int pad=ui::d(col==0?36:12); // the real ListView pads subitems by 12 px at 96 dpi (measured)
    if(ListView_GetStringWidth(app.list,cell.c_str())+pad>ListView_GetColumnWidth(app.list,col)){++clipped;std::printf("cell %d,%d \"%ls\" needs %d px in %d at %d DIP, %u dpi\n",row,col,cell.c_str(),ListView_GetStringWidth(app.list,cell.c_str())+pad,ListView_GetColumnWidth(app.list,col),width,dpi);}}
   CHECK(clipped==0);CHECK(noteCell(rowOfId(11))==officeNote&&noteCell(1)==(adm?L"Some folders could not be read":L"Needs administrator rights")&&cellOf(rowOfId(8),2)==L"9999.0 GB");}
  {HDC dc=GetDC(w);HWND bs[]={app.scan,app.show,app.clean,app.open};RECT rr[4]{};for(int i=0;i<4;++i){wchar_t t[64]{};GetWindowTextW(bs[i],t,64);HGDIOBJ old=SelectObject(dc,(HFONT)SendMessageW(bs[i],WM_GETFONT,0,0));SIZE s{};GetTextExtentPoint32W(dc,t,int(wcslen(t)),&s);SelectObject(dc,old);
    GetWindowRect(bs[i],&rr[i]);if(s.cx+ui::d(24)>rr[i].right-rr[i].left){std::printf("button \"%ls\" is %ld px in %ld at %d DIP, %u dpi\n",t,s.cx,rr[i].right-rr[i].left,width,dpi);CHECK(false);}}ReleaseDC(w,dc);
   RECT x{};bool overlap=false;for(int i=0;i<4;++i)for(int j=i+1;j<4;++j)overlap=overlap||IntersectRect(&x,&rr[i],&rr[j]);CHECK(!overlap);} // every button fits its text and none overlap
  {const std::wstring t=textOf(app.sub);HDC dc=GetDC(app.sub);HGDIOBJ old=SelectObject(dc,(HFONT)SendMessageW(app.sub,WM_GETFONT,0,0));SIZE sz{};GetTextExtentPoint32W(dc,t.c_str(),int(t.size()),&sz);SelectObject(dc,old);ReleaseDC(app.sub,dc);
   RECT sr{};GetClientRect(app.sub,&sr);if(sz.cx>sr.right)std::printf("account header is %ld px wide in %ld at %d DIP, %u dpi\n",sz.cx,sr.right,width,dpi);CHECK(sz.cx<=sr.right&&has(t,L"Technician.Account01"));} // the header names the account and fits
  {RECT lc{},e{};GetClientRect(app.list,&lc);int cut=0;for(int i=0;i<ListView_GetItemCount(app.list);++i)if(ListView_GetItemRect(app.list,i,&e,LVIR_BOUNDS)&&e.top<lc.bottom&&e.bottom>lc.bottom)++cut;
   for(int g=0;g<GroupCount;++g){e={};if(ListView_GetGroupRect(app.list,g,LVGGR_HEADER,&e)&&e.top<lc.bottom&&e.bottom>lc.bottom)++cut;}
   if(cut)std::printf("%d rows or group headers cut at the bottom, client %ld width %d tall %d dpi %u\n",cut,lc.bottom,width,tall,dpi);
   CHECK(cut==0); // the list shows whole rows and group headers: nothing is cut in half at its bottom edge
   RECT a[4]{};HWND order[]={app.scan,app.show,app.open,app.clean};for(int i=0;i<4;++i)GetWindowRect(order[i],&a[i]);CHECK(a[0].left<a[1].left&&a[1].left<a[2].left&&a[2].left<a[3].left&&GetPropW(app.clean,L"WaymarkPrimary")==GetPropW(app.clean,L"WaymarkDanger")&&!GetPropW(app.open,L"WaymarkPrimary")&&(GetPropW(app.scan,L"WaymarkPrimary")==nullptr)==(GetPropW(app.clean,L"WaymarkPrimary")!=nullptr));} // Scan, Show files, Open folder, Clean last; exactly one of Scan / red Clean leads
  {RECT t{},l{};GetWindowRect(app.text,&t);GetWindowRect(app.list,&l);CHECK(t.top>=l.bottom&&(app.plainScan||t.bottom-t.top>=ui::d(60)));}}} // the details sit under the list, not on it, and keep three readable lines (it scrolls for more)
 minHeightDip=640;closeNow(w);}

static void defaultsAndNotes(){fresh();HWND w=open();
 CHECK(app.rows.size()==12&&ListView_GetItemCount(app.list)==12&&ListView_GetNextItem(app.list,-1,LVNI_SELECTED)==-1&&ListView_GetNextItem(app.list,-1,LVNI_FOCUSED)==-1); // nothing is selected or focused at open
 for(auto&r:app.rows)CHECK(ticked(r.loc.id)==(r.loc.id!=11&&r.loc.id!=8)); // Office file cache (id 11) is off by default, the web service cache stays on
 CHECK(!ticked(11)&&ticked(10)&&noteCell(rowOfId(11))==L"May hold files waiting to upload"&&noteCell(rowOfId(10)).empty()&&nameCell(rowOfId(10))==app.rows[size_t(rowOfId(10))].loc.name&&cellOf(0,1).empty()&&cellOf(0,2).empty());
 CHECK(!IsWindowEnabled(app.clean)&&IsWindowEnabled(app.scan)&&!IsWindowEnabled(app.show)&&has(textOf(app.sub),L"Technician.Account01"));
 scanNow();CHECK(!app.rows[rowOfId(11)].scanned&&!has(textOf(app.text),L"Office file cache")&&tc::fake::changes()==0); // an unticked location is not scanned
 tick(11,true);CHECK(!IsWindowEnabled(app.clean)); // the new tick has no scan yet
 closeNow(w);}

static void savedCleanerDefaults(){
 for(const std::uint32_t mask:{(1u<<0)|(1u<<10)|(1u<<11),0u}){fresh();app_preferences::Snapshot saved;saved.exists=true;saved.config.selectedCleanerLocationIDs=mask;applySavedDefaults(saved,0);HWND w=open();
  for(const auto& row:app.rows){CHECK(ticked(row.loc.id)==((mask&(1u<<(row.loc.id-1)))!=0));CHECK(!row.scanned);}CHECK(!app.running&&workers==0&&app.job.empty()&&app.results.empty()&&tc::fake::changes()==0&&tc::fake::emptyCalls()==0&&logCalls==0&&questions==0&&!IsWindowEnabled(app.clean));CHECK(bool(IsWindowEnabled(app.scan))==(mask!=0));closeNow(w);}
 for(const DWORD error:{DWORD(ERROR_INVALID_DATA),DWORD(ERROR_ACCESS_DENIED)}){fresh();app_preferences::Snapshot saved;saved.exists=true;saved.config.selectedCleanerLocationIDs=0;applySavedDefaults(saved,error);HWND w=open();
  for(const auto& row:app.rows){CHECK(ticked(row.loc.id)==(row.loc.id!=11&&row.loc.id!=8));CHECK(!row.scanned);}CHECK(has(textOf(app.text),L"Saved settings could not be loaded")&&has(textOf(app.text),std::to_wstring(error).c_str())&&has(textOf(app.status),L"safe defaults selected"));CHECK(!app.running&&workers==0&&app.job.empty()&&tc::fake::changes()==0&&logCalls==0&&questions==0&&!IsWindowEnabled(app.clean));closeNow(w);}
 fresh();app_preferences::Snapshot missing;applySavedDefaults(missing,0);HWND w=open();for(const auto& row:app.rows)CHECK(ticked(row.loc.id)==(row.loc.id!=11&&row.loc.id!=8));CHECK(!has(textOf(app.text),L"Saved settings")&&!app.running&&tc::fake::changes()==0);closeNow(w);
 fresh();opts.preview=true;app_preferences::Snapshot ignored;ignored.exists=true;ignored.config.selectedCleanerLocationIDs=0;applySavedDefaults(ignored,ERROR_ACCESS_DENIED);w=open();for(const auto& row:app.rows)CHECK(ticked(row.loc.id)==(row.loc.id!=11&&row.loc.id!=8));CHECK(!opts.preferencesError&&has(textOf(app.status),L"Preview")&&!has(textOf(app.text),L"Saved settings")&&!app.running&&tc::fake::changes()==0);closeNow(w);
}

static void gatesAndCancel(){fresh();HWND w=open();
 CHECK(!IsWindowEnabled(app.clean));click(idClean);CHECK(questions==0&&!app.running); // nothing scanned: Clean does nothing
 tick(8,true);scanNow();CHECK(!app.running&&IsWindowEnabled(app.clean)&&has(textOf(app.text),L"Scan finished")); // Recycle Bin is off by default; this test covers it
 CHECK(app.rows[0].scan.count==3&&cellOf(0,1)==L"3");CHECK(cellOf(0,2)==L"4 KB");CHECK(cellOf(rowOfId(8),2)==L"999.0 GB"&&cellOf(rowOfId(8),1)==separated(1234567));
 const size_t nodes=tc::fake::nodes().size();answer=IDCANCEL;click(idClean);
 CHECK(questions==1&&lastDefault==IDCANCEL&&has(lastContent,L"Files are deleted straight away, not moved to the Recycle Bin, and cannot be restored.")&&has(lastContent,L"User Temp")&&has(lastContent,L"Windows Temp")&&has(lastContent,offline_windows::sizeText(tickedBytes()).c_str())&&!has(lastContent,L"Office file cache"));
 CHECK(tc::fake::changes()==0&&tc::fake::nodes().size()==nodes&&!app.running&&logCalls==0); // Cancel deletes nothing
 tick(3,false);CHECK(IsWindowEnabled(app.clean)&&app.rows[rowOfId(3)].scanned); // unticking keeps the scan and Clean stays available
 tick(11,true);CHECK(!IsWindowEnabled(app.clean)&&app.rows[0].scanned&&cellOf(0,1)==L"3"); // a new tick keeps the old scans but must be scanned first
 scanNow();CHECK(GetPropW(app.clean,L"WaymarkPrimary")&&GetPropW(app.clean,L"WaymarkDanger")&&!GetPropW(app.scan,L"WaymarkPrimary")&&has(textOf(app.clean),L"Clean ")&&bannerTone()==0&&has(bannerText(),L"can be freed")); // after a scan the red Clean leads and carries the size
 {LVITEMW gi{};gi.mask=LVIF_GROUPID;gi.iItem=rowOfId(8);CHECK(ListView_GetGroupCount(app.list)==GroupCount&&ListView_GetItem(app.list,&gi)&&gi.iGroupId==ReviewGroup&&groupOf(3)==BrowserGroup);}
 CHECK(IsWindowEnabled(app.clean)&&app.rows[rowOfId(11)].scanned&&cellOf(rowOfId(11),1)==L"1"&&app.rows[rowOfId(11)].loc.defaultOn==false);
 click(idClean);CHECK(has(lastContent,L"Office file cache may hold files waiting to upload.")&&has(lastContent,L"cannot be restored")&&tc::fake::changes()==0); // R1 is repeated where the delete is confirmed
 closeNow(w);}

static void cleanUsesItsOwnScan(){fresh();HWND w=open();tick(8,true);scanNow();
 tc::fake::addFile(LA+L"\\Temp\\sub\\b.tmp",2000); // same path and size, different file
 tc::fake::addFile(LA+L"\\Temp\\late.tmp",50); // appeared after the scan: not in the pinned scan, so it must survive
 answer=kClean;click(idClean);CHECK(questions==1&&app.running&&app.cleaning);CHECK(until([]{return !app.running;}));
 const auto&n=tc::fake::nodes();
 CHECK(!n.count(LA+L"\\Temp\\a.tmp")&&n.count(LA+L"\\Temp\\sub\\b.tmp")&&!n.count(L"C:\\Windows\\Temp\\w.tmp")&&n.count(LA+L"\\Temp\\late.tmp")&&n.count(LA+L"\\Temp\\busy.tmp")&&n.count(LA+L"\\Temp")); // deleted, kept, in use kept, root kept
 CHECK(n.count(LA+L"\\Microsoft\\Office\\16.0\\OfficeFileCache\\f.dat")&&tc::fake::bins()[L"C:\\"].second==0&&tc::fake::emptyCalls()==1);
 const auto t=textOf(app.text);CHECK(has(t,L"1 in use (skipped)"));CHECK(has(t,L"User Temp: deleted 1, 1 in use")&&has(t,L"1 skipped: changed since Scan"));CHECK(has(t,L"Deleted ")&&(GetWindowLongPtrW(app.text,GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(app.card,GWL_STYLE)&WS_VISIBLE));
 CHECK(logCalls==1&&has(lastLogRow,L"WayClean")&&has(lastLogRow,L"User Temp")&&has(lastLogRow,L"freed")); // one bench-log row per Clean
 CHECK(!IsWindowEnabled(app.clean)&&!app.rows[0].scanned&&cellOf(0,1).empty()); // the old scan is spent: scan again
 scanNow();CHECK(IsWindowEnabled(app.clean)&&app.rows[0].scan.count==3); // the replacement, late.tmp and busy.tmp remain
 closeNow(w);}

static void closeDuringClean(){fresh();HWND w=open();scanNow();testGate=CreateEventW(nullptr,TRUE,FALSE,nullptr);answer=kClean;click(idClean);CHECK(app.running);
 answer=IDCANCEL;int q=questions;SendMessageW(w,WM_CLOSE,0,0);
 CHECK(questions==q+1&&IsWindow(w)&&app.running&&lastDefault==IDCANCEL&&lastYes==L"Stop after the current location and close"&&lastNo==L"Keep running");
 answer=kStop;SendMessageW(w,WM_CLOSE,0,0);SendMessageW(w,WM_CLOSE,0,0);CHECK(questions==q+2&&IsWindow(w)); // asked once for the stop; a second Close while stopping does not ask again
 SetEvent(testGate);CHECK(until([w]{return !IsWindow(w);})&&tc::fake::changes()==0&&logCalls==0&&questions==q+2); // stopped before the first location started: nothing deleted, nothing logged
 CloseHandle(testGate);testGate=nullptr;
 fresh();w=open();scanNow();testGate=CreateEventW(nullptr,FALSE,FALSE,nullptr);answer=kClean;click(idClean);SetEvent(testGate); // auto-reset: one location at a time
 CHECK(until([]{return app.done>=1;}));answer=kStop;SendMessageW(w,WM_CLOSE,0,0);SetEvent(testGate);
 CHECK(until([w]{return !IsWindow(w);})&&!tc::fake::nodes().count(LA+L"\\Temp\\a.tmp")&&tc::fake::nodes().count(L"C:\\Windows\\Temp\\w.tmp")&&logCalls==1&&has(lastLogRow,L"User Temp")&&!has(lastLogRow,L"Windows Temp")); // the current location finished, the next did not start
 CloseHandle(testGate);testGate=nullptr;
 fresh();w=open();int q2=questions;SendMessageW(w,WM_CLOSE,0,0);CHECK(questions==q2&&!IsWindow(w));} // idle: closes without asking

static void previewNeverCleans(){fresh();opts.preview=true;HWND w=open();
 CHECK(has(textOf(app.status),L"Preview: no files are deleted")&&!(GetWindowLongPtrW(app.text,GWL_STYLE)&WS_VISIBLE)); // no empty result card before the first scan
 scanNow();CHECK(app.plainScan&&!(GetWindowLongPtrW(app.text,GWL_STYLE)&WS_VISIBLE)&&has(textOf(app.text),L"Scan finished")); // a scan summary that only repeats the table leaves the list its full height
 CHECK(app.rows[0].scanned&&!IsWindowEnabled(app.clean)&&has(textOf(app.status),L"Preview: no files are deleted")&&has(textOf(app.text),L"Preview: no files are deleted"));
 CHECK(has(bannerText(),L" found in ")&&!has(bannerText(),L"Nothing to clean")); // the preview cannot clean, but the banner still reports what the scan found
 answer=kClean;click(idClean);CHECK(questions==0&&!app.running&&tc::fake::changes()==0&&tc::fake::emptyCalls()==0&&logCalls==0&&tc::fake::nodes().count(LA+L"\\Temp\\a.tmp"));
 startWork(true);CHECK(!app.running&&tc::fake::changes()==0&&logCalls==0); // even called directly, the delete never starts in preview
 closeNow(w);}

static void staleScanResultsAreDropped(){fresh();HWND w=open();testGate=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 click(idScan);CHECK(app.running&&!app.cleaning);const int oldSeq=app.seq;
 tick(3,false);CHECK(app.seq==oldSeq+1&&app.running&&!IsWindowEnabled(app.scan)); // the selection changed during the scan: its results no longer count
 tc::Scan s{};s.location=1;s.count=99;s.bytes=99;PostMessageW(w,msgScan,WPARAM(oldSeq),reinterpret_cast<LPARAM>(new ScanMsg{0,s})); // a result of the old scan arrives late
 SetEvent(testGate);CHECK(until([]{return workers==0;}));pump(); // everything the worker posted is dispatched now
 CHECK(!app.running&&!app.rows[0].scanned&&app.rows[0].scan.count==0&&cellOf(0,1).empty()&&has(textOf(app.text),L"selection changed")&&!IsWindowEnabled(app.clean)&&IsWindowEnabled(app.scan));
 closeNow(w);CloseHandle(testGate);testGate=nullptr;
 fresh();w=open();scanNow();CHECK(app.rows[0].scan.count==3); // a rescan started: a result of the first scan is dropped
 testGate=CreateEventW(nullptr,TRUE,FALSE,nullptr);const int first=app.seq;click(idScan);CHECK(app.seq==first+1);
 PostMessageW(w,msgScan,WPARAM(first),reinterpret_cast<LPARAM>(new ScanMsg{0,s}));SetEvent(testGate);CHECK(until([]{return workers==0;}));pump();
 CHECK(!app.running&&app.rows[0].scan.count==3&&app.rows[0].scanned);
 CHECK(app.done==app.job.size()); // the stale result was not counted as a finished location
 { size_t real=0;for(auto i:app.job)real+=app.rows[i].scan.count;CHECK(app.tallyFiles==real);} // nor added to the tally
 closeNow(w);CloseHandle(testGate);testGate=nullptr;}

static void adminRightsAndRedirectNotes(){fresh();HWND w=open();scanNow();
 app.rows[1].scan.error=ERROR_ACCESS_DENIED;fillRow(1); // Windows Temp, unelevated: part of it cannot be read
 CHECK(noteCell(1)==L"Needs administrator rights"&&!has(noteCell(1),L"fail")&&!has(noteCell(1),L"error"));
 CHECK(has(scanText(),L"(Windows error 5)")); // the details pane carries the full error that the Note column leaves out
 CHECK(!has(scanText(),(std::wstring(app.rows[0].loc.name)+L": ").c_str())); // a location with no note is not repeated in the details pane
 isAdmin=elevatedYes;fillRow(1);CHECK(noteCell(1)==L"Some folders could not be read"&&!has(noteCell(1),L"Windows error"));isAdmin=notElevated;
 app.rows[4].scanned=true;app.rows[4].scan.error=ERROR_REPARSE_POINT_ENCOUNTERED;app.rows[4].scan.notes={L"skipped: folder path is redirected: C:\\Redirected\\cache2"};fillRow(4);
 CHECK(has(noteCell(4),L"skipped: folder path is redirected")&&!has(noteCell(4),L"administrator"));
 app.rows[3].loc.note=L"skipped: the Local AppData folder is redirected or unsafe";app.rows[3].scanned=false;fillRow(3);tick(app.rows[3].loc.id,true); /* the first scan unticked the empty Edge cache */CHECK(has(noteCell(3),L"Local AppData folder is redirected")); // a location note shows before any scan
 scanNow();CHECK(has(textOf(app.text),L"Edge cache")&&has(textOf(app.text),L"redirected or unsafe")&&!app.plainScan&&(GetWindowLongPtrW(app.text,GWL_STYLE)&WS_VISIBLE)); // the details carry the full notes
 closeNow(w);}

static void showFilesCapsAt500(){fresh();dirs({LA+L"\\Temp\\big"});const std::wstring name=L"a-rather-long-file-name-to-fill-the-text-box-quickly-";
 for(int i=0;i<600;++i){wchar_t n[16];swprintf_s(n,L"%03d.tmp",i);tc::fake::addFile(LA+L"\\Temp\\big\\"+name+n,1);}
 HWND w=open();tick(8,true);select(1);CHECK(!IsWindowEnabled(app.show));scanNow();select(1);CHECK(IsWindowEnabled(app.show));click(idShow);
 const auto t=textOf(app.text);size_t shown=0;for(size_t at=0;(at=t.find(L".tmp  (",at))!=std::wstring::npos;++at)++shown;
 CHECK(shown==500);CHECK(has(t,L"... and 103 more"));CHECK(has(t,L"User Temp")&&tc::fake::changes()==0); // 603 files: 500 listed, then "... and 103 more"
 select(8);click(idShow);CHECK(has(textOf(app.text),L"C:\\")&&has(textOf(app.text),L"1234567 items")&&!has(textOf(app.text),L"more")); // Recycle Bin: one line per drive
 select(11);click(idShow);CHECK(has(textOf(app.text),L"Scan first"));closeNow(w);}

// A scan that reads a location in full and finds it empty unticks it for this window; the saved choice keeps it, and ticking it again makes it the technician's own.
static void emptyLocationsUntick(){fresh();tc::fake::nodes().erase(L"C:\\Windows\\Temp\\w.tmp");HWND w=open();
 for(auto&r:app.rows)tick(r.loc.id,r.loc.id==2);scanNow();
 CHECK(app.rows[size_t(rowOfId(2))].scanned&&app.rows[size_t(rowOfId(2))].scan.count==0&&!ticked(2)&&(sessionOff&tc::locationBit(2))&&(tickedMask()&tc::locationBit(2)));
 CHECK(nothingFound&&has(bannerText(),L"Nothing to clean")&&!IsWindowEnabled(app.clean));
 tick(2,true);CHECK(!(sessionOff&tc::locationBit(2))&&!nothingFound);closeNow(w);
 fresh();w=open();scanNow();CHECK(ticked(1)&&app.rows[0].scan.count==3&&!nothingFound);closeNow(w);} // a location with files stays ticked
static void openFolderIsSafe(){fresh();HWND w=open();
 select(3);click(idOpen);CHECK(opened.size()==1&&opened[0]==LA+L"\\Google\\Chrome\\User Data\\Default\\Cache"); // the first part only
 select(8);click(idOpen);CHECK(opened.size()==2&&opened[1]==L"shell:RecycleBinFolder");
 select(7);click(idOpen);CHECK(opened.size()==3&&opened[2]==LA+L"\\Microsoft\\Windows\\Explorer"); // a thumbcache pattern opens its folder
 select(2);click(idOpen);CHECK(opened.size()==4&&opened[3]==L"C:\\Windows\\Temp");
 select(5);CHECK(!IsWindowEnabled(app.open));click(idOpen);CHECK(opened.size()==4); // Firefox has no profile here: nothing to open
 for(auto&o:opened)CHECK(o.find_first_of(L"|*?\"<>")==std::wstring::npos);
 // only a directory is ever handed to the shell: a planted file (a TEMP that names a program) falls back to its parent folder
 wchar_t tmp[MAX_PATH]{};GetTempPathW(MAX_PATH,tmp);const std::wstring dir=std::wstring(tmp)+L"WM-TC-UI-"+std::to_wstring(GetCurrentProcessId());CreateDirectoryW(dir.c_str(),nullptr);
 const std::wstring exe=dir+L"\\payload.exe",plain=dir+L"\\payload";for(auto&f:{exe,plain}){HANDLE h=CreateFileW(f.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
 CHECK(folderToOpen(exe)==dir&&folderToOpen(plain)==dir&&folderToOpen(dir)==dir&&folderToOpen(dir+L"\\no\\such\\folder")==dir&&folderToOpen(exe+L"\\child")==dir);
 CHECK(folderToOpen(L"shell:RecycleBinFolder")==L"shell:RecycleBinFolder"&&folderToOpen(L"Z:\\no\\such\\drive\\folder").empty());
 DeleteFileW(exe.c_str());DeleteFileW(plain.c_str());RemoveDirectoryW(dir.c_str());CHECK(GetFileAttributesW(dir.c_str())==INVALID_FILE_ATTRIBUTES);
 closeNow(w);}

int main(){ui::awareness();INITCOMMONCONTROLSEX icc{sizeof(icc),ICC_LISTVIEW_CLASSES|ICC_PROGRESS_CLASS|ICC_STANDARD_CLASSES};InitCommonControlsEx(&icc);CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
 tabOrderAndLayout();defaultsAndNotes();savedCleanerDefaults();gatesAndCancel();cleanUsesItsOwnScan();closeDuringClean();previewNeverCleans();staleScanResultsAreDropped();adminRightsAndRedirectNotes();showFilesCapsAt500();emptyLocationsUntick();openFolderIsSafe();
 ui::cleanup();std::printf(failures?"FAIL: %d temp_cleaner ui checks failed\n":"PASS: temp_cleaner ui lifecycle (hidden window, fake core)\n",failures);return failures?1:0;}
#endif
