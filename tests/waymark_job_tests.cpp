// Hidden Job controls (Event Log, Preferences, About) with memory-only registry, clipboard and save boundaries; no dialogs.
#include "bench_state_fixture.hpp"
#define WAYMARK_JOB_TEST
#include "../src/waymark_job.cpp"
#include <cassert>
#include <cstdio>
using namespace job;
// Every visible control lies inside the client area and no two visible controls overlap (cards are painted, not windows).
static bool tidy(){RECT client;GetClientRect(window,&client);std::vector<RECT> seen;
 for(HWND c=GetWindow(window,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT)){if(!(GetWindowLongW(c,GWL_STYLE)&WS_VISIBLE)||pinnedPrefs(c))continue;RECT r;GetWindowRect(c,&r);MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&r),2);
  wchar_t cls[32]{};GetClassNameW(c,cls,32);if(!wcscmp(cls,L"ComboBox")){COMBOBOXINFO i{sizeof(i)};GetComboBoxInfo(c,&i);r.bottom=r.top+(i.rcButton.bottom-i.rcButton.top)+2;} // the drop-down list height is not on screen
  if(r.left<0||r.right>client.right+1||r.top<0&&r.bottom>0)return false;RECT x;for(auto&o:seen)if(IntersectRect(&x,&r,&o))return false;seen.push_back(r);}return true;}
static void finishRead(){for(int i=0;i<500&&!job_events::poll([](const std::wstring& s){sayFor(EventsView,s);});++i)Sleep(10);}
int main(){
 SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
 bench_log::key()=L"Software\\Waymark-JobTest-NotPresent-"+std::to_wstring(GetCurrentProcessId()); // read only, never created
 io.folder=bench_log::lastFolder;io.saveFolder=bench_log::writeFolder;io.clipboard=rawClipboard;io.attributes=[](const std::wstring& path){return path==L"C:\\"?DWORD(FILE_ATTRIBUTE_DIRECTORY):DWORD(INVALID_FILE_ATTRIBUTES);};
 ui::awareness();INITCOMMONCONTROLSEX c{sizeof(c),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES};InitCommonControlsEx(&c);
 WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=proc;wc.lpszClassName=L"WaymarkJobTest";assert(RegisterClassW(&wc));
 HWND w=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW|WS_VSCROLL,0,0,1000,780,nullptr,nullptr,wc.hInstance,nullptr);assert(w&&window==w);
 job_events::reader=[](std::vector<win_events::Event>&){return false;};setPage(LogPage);finishRead(); // no real log is read here
 assert(text(nav[0])==L"Event Log"&&text(nav[1])==L"Preferences");
 assert(pageFrom(L"x.exe --page notes")==InvalidPage&&pageFrom(L"x.exe")==LogPage);

 // Preferences: each failure below used to claim Saved or silently retain old settings.
 setPage(SettingsPage);
 for(HWND child=GetWindow(window,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))assert(text(child)!=L"Job number"&&"Preferences asks for no job number");
 SetWindowTextW(folderEdit,L"C:\\");savePrefs();
 assert(bench_log::lastFolder()==L"C:\\"&&"drive root survives save/reload");
 SetWindowTextW(folderEdit,L"");savePrefs();setPage(SettingsPage);
 assert(text(folderEdit).empty()&&bench_log::lastFolder().empty()&&"blank explicitly clears the folder");
 fixture::fail=L"Folder";SetWindowTextW(folderEdit,L"C:\\");savePrefs();
 assert(text(status).find(L"Saved.")!=0&&bench_log::lastFolder().empty()&&"a denied write keeps the saved folder and never claims success");
 fixture::fail=L"*";savePrefs();assert(text(status).find(L"Saved.")!=0&&"denied writes never claim success");
 fixture::fail.clear();fixture::drop=L"Folder";savePrefs();assert(text(status).find(L"Saved.")!=0&&"readback detects write without persistence");fixture::drop.clear();
 savePrefs();assert(text(status).find(L"Saved.")==0&&bench_log::lastFolder()==L"C:\\"&&"retry succeeds");
 SetWindowTextW(folderEdit,L"?:\\not-a-real-folder");savePrefs();assert(bench_log::lastFolder()==L"C:\\"&&"an invalid folder cannot change the saved one");
 fixture::readFail=L"Folder";SetWindowTextW(folderEdit,L"");savePrefs();assert(text(status).find(L"Saved.")!=0&&"blank clear also requires successful readback");fixture::readFail.clear();
 assert(bench_log::rememberFolder(L"C:\\reports\\")&&bench_log::lastFolder()==L"C:\\reports");
 assert(bench_log::rememberFolder(L"\\\\server\\share\\")&&bench_log::lastFolder()==L"\\\\server\\share"&&"existing UNC storage representation retained");
 assert((GetWindowLongW(folderEdit,GWL_STYLE)&ES_READONLY)&&text(prefButtons[1])==L"Clear folder"&&"the folder is chosen or cleared, never typed into a draft");
 unsigned attempts=0;
 const auto writer=io.saveFolder;
 io.saveFolder=[&](const std::wstring& value){
  if(++attempts==1)return bench_log::FolderSave::Unchanged;
  assert(text(status).find(L"Retrying")!=std::wstring::npos);
  return attempts==2?bench_log::FolderSave::Unchanged:writer(value);
 };
 SendMessageW(w,WM_COMMAND,MAKEWPARAM(PrefsSave,BN_CLICKED),0);
 assert(attempts==3&&bench_log::lastFolder().empty()&&text(folderEdit).empty()&&text(status).find(L"Saved.")==0&&!metadataDirty);
 io.saveFolder=writer;
 discardMetadataDraft();
 puts("PASS inert preferences save/clear/root/partial/denied/readback/retry");

 assert(pageFrom(L"x.exe --page invalid --page log")==InvalidPage&&pageFrom(L"x.exe --wrong")==InvalidPage);
 assert(pageFrom(L"x.exe --page log")==LogPage&&pageFrom(L"x.exe --page preferences")==SettingsPage&&pageFrom(L"x.exe --page")==InvalidPage);
 for(int width:{720,1000})for(Page p:{LogPage,SettingsPage,AboutPage}){RECT outer{0,0,ui::d(width),ui::d(600)};AdjustWindowRect(&outer,WS_OVERLAPPEDWINDOW|WS_VSCROLL,FALSE);SetWindowPos(w,nullptr,0,0,outer.right-outer.left,outer.bottom-outer.top,SWP_NOMOVE|SWP_NOZORDER);
  setPage(p);if(!tidy()){printf("FAIL page %d at %d DIP\n",int(p),width);return 1;}}
 assert(text(title)==L"About Waymark");assert(text(subtitle)==L"Version details and third-party notices.");
 RECT aboutBounds{};GetClientRect(aboutText,&aboutBounds);assert(aboutBounds.bottom>=ui::d(60)&&aboutBounds.bottom<=ui::d(360));
 assert(text(aboutText).find(L"GSL")==std::wstring::npos&&text(aboutText).find(L"journal")==std::wstring::npos);
 const auto aboutStyle=GetWindowLongW(aboutText,GWL_STYLE);assert((aboutStyle&(ES_MULTILINE|ES_READONLY|WS_TABSTOP|WS_VSCROLL))==(ES_MULTILINE|ES_READONLY|WS_TABSTOP)&&"About text is sized to its content, no scroll bar");assert(text(aboutText).find(L"Technician toolkit")!=std::wstring::npos&&text(aboutText).find(L"Windows:")!=std::wstring::npos&&text(aboutText).find(L"Event Log only reads")==std::wstring::npos);
 const auto savedAbout=text(aboutText);const std::wstring longAbout=L"Running from C:\\"+std::wstring(2000,L'x')+L"\r\nEND OF DETAILS";SetWindowTextW(aboutText,longAbout.c_str());assert(text(aboutText)==longAbout);SendMessageW(aboutText,EM_SETSEL,longAbout.size(),longAbout.size());SetWindowTextW(aboutText,savedAbout.c_str());
 assert(pageFrom(L"x.exe --page about")==AboutPage);setPage(SettingsPage);assert(text(subtitle)==L"Where reports are saved, and how Home looks.");setPage(LogPage);assert(text(title)==L"Event Log"&&text(subtitle).find(L"Windows errors and warnings")==0);
 puts("PASS pages, titles, About text and responsive layouts");

 // Event Log: two tabs (System events, App events), groups by meaning, level text, the full text with its hint, Copy, Save events, a failed read.
 {win_events::Event a,b,d,e;a.log=L"System";a.provider=L"disk";a.id=7;a.level=2;a.time=3;a.message=L"The device has a bad block.\r\nMore detail.";
  b.log=L"Application";b.provider=L"Vendor";b.id=1;b.level=3;b.time=2;b.message=L"Slow start";
  d.log=L"Application";d.provider=L"Application Error";d.id=1000;d.level=2;d.time=1;d.message=L"Faulting application name: demo.exe, version: 1";
  e=b;e.id=2;e.time=0;e.message=L"Third app event";
  job_events::reader=[=](std::vector<win_events::Event>& out){out={a,b,d,e};return true;};
  SendMessageW(w,WM_COMMAND,job_events::Refresh,0);assert(currentView()==EventsView&&job_events::busy);finishRead();assert(job_events::loaded&&!job_events::failed);
  assert(!job_events::app&&ListView_GetItemCount(job_events::list)==1&&ListView_GetGroupCount(job_events::list)==1&&"System events holds only the Windows events");
  wchar_t cell[128]{};ListView_GetItemText(job_events::list,0,0,cell,128);assert(!wcscmp(cell,L"The device has a bad block."));ListView_GetItemText(job_events::list,0,1,cell,128);assert(!wcscmp(cell,L"Error"));
  assert(viewMessages[EventsView].find(L"2 errors and 2 warnings in the last 7 days")!=std::wstring::npos);
  assert(ListView_GetNextItem(job_events::list,-1,LVNI_SELECTED)==0&&IsWindowEnabled(job_events::buttons[1])&&IsWindowEnabled(job_events::buttons[2])&&job_events::bannerTone==2&&job_events::bannerText==viewMessages[EventsView]); // the first open row is selected and the result is a banner
  assert(text(job_events::detail).find(L"Back up")!=std::wstring::npos&&text(job_events::detail).find(L"More detail.")!=std::wstring::npos);
  job::layout();assert(tidy());
  SendMessageW(w,WM_COMMAND,job_events::AppTab,0);assert(job_events::app&&ListView_GetItemCount(job_events::list)==3&&"App events hold program crashes and apps");
  ListView_GetItemText(job_events::list,0,0,cell,128);assert(!wcscmp(cell,L"demo.exe crashed")||!wcscmp(cell,L"Slow start"));
  // Copy keeps working; Save events writes the shown events (one selected row = one event) through the save boundary.
  SendMessageW(w,WM_COMMAND,job_events::Copy,0);assert(fixture::clipboard.find(L"demo.exe")!=std::wstring::npos||fixture::clipboard.find(L"Slow start")!=std::wstring::npos);assert(viewMessages[EventsView]==job_events::summaryText+L"  Copied.");assert(text(job_events::tabs[0])==L"System events (1)"&&text(job_events::tabs[1])==L"App events (3)");
  ListView_SetItemState(job_events::list,-1,0,LVIS_SELECTED);
  ListView_SetItemState(job_events::list,0,LVIS_SELECTED,LVIS_SELECTED);
  std::wstring scope,suggested,body;int answer=1;bool writeOk=true;
  io.pickSave=[&](const std::wstring& title,const std::wstring& name,std::wstring& path){scope=title;suggested=name;path=L"C:\\fixture\\events.txt";return answer;};
  io.writeText=[&](const std::wstring&,const std::wstring& text){body=text;return writeOk;}; // runs on the writer thread; saved() waits for it
  const auto saved=[&]{for(int i=0;i<500&&eventsSaving;++i){Sleep(5);pollEventSave();}assert(!eventsSaving);};
  SendMessageW(w,WM_COMMAND,job_events::Save,0);saved();assert(scope==L"Save 1 selected app event"&&suggested.find(L"App events ")==0&&suggested.find(L".txt")!=std::wstring::npos&&body.find(L"1 event\r\n")!=std::wstring::npos&&body.find(L"Slow start")!=std::wstring::npos&&body.find(L"demo.exe")==std::wstring::npos&&body.find(L"bad block")==std::wstring::npos);
  assert(viewMessages[EventsView]==job_events::summaryText+L"  Saved: events.txt"&&job_events::summaryText.find(L"2 errors")==0&&"the summary stays");const auto savedMessage=viewMessages[EventsView];answer=0;SendMessageW(w,WM_COMMAND,job_events::Save,0);assert(viewMessages[EventsView]==savedMessage&&"cancelling the dialog changes nothing");
  answer=-1;SendMessageW(w,WM_COMMAND,job_events::Save,0);assert(viewMessages[EventsView].find(L"could not be saved")!=std::wstring::npos);
  answer=1;writeOk=false;SendMessageW(w,WM_COMMAND,job_events::Save,0);assert(eventsSaving&&viewMessages[EventsView]==L"Saving the events...");saved();assert(viewMessages[EventsView].find(L"could not be saved")!=std::wstring::npos&&"a failed write is reported after the worker ends");writeOk=true;
  ListView_SetItemState(job_events::list,0,LVIS_SELECTED,LVIS_SELECTED);ListView_SetItemState(job_events::list,1,LVIS_SELECTED,LVIS_SELECTED);answer=1;SendMessageW(w,WM_COMMAND,job_events::Save,0);saved();assert(scope==L"Save 2 selected app events"&&body.find(L"2 events")!=std::wstring::npos&&body.find(L"Third app event")==std::wstring::npos&&body.find(L"bad block")==std::wstring::npos);
  SendMessageW(w,WM_COMMAND,job_events::SaveTab,0);saved();assert(scope==L"Save all app events (3)"&&body.find(L"3 events")!=std::wstring::npos&&body.find(L"Third app event")!=std::wstring::npos&&body.find(L"bad block")==std::wstring::npos);
  ListView_SetItemState(job_events::list,-1,0,LVIS_SELECTED);
  assert(!IsWindowEnabled(job_events::buttons[2])&&IsWindowEnabled(job_events::buttons[3]));
  SendMessageW(w,WM_COMMAND,job_events::SystemTab,0);assert(!job_events::app&&ListView_GetItemCount(job_events::list)==1);
  SendMessageW(w,WM_COMMAND,job_events::SaveTab,0);saved();
  assert(scope==L"Save all system events (1)"&&body.find(L"bad block")!=std::wstring::npos&&body.find(L"Slow start")==std::wstring::npos);
  job_events::reader=[](std::vector<win_events::Event>&){return false;};SendMessageW(w,WM_COMMAND,job_events::Refresh,0);finishRead();
  assert(job_events::failed&&ListView_GetItemCount(job_events::list)==0&&viewMessages[EventsView].find(L"could not be read")!=std::wstring::npos&&!IsWindowEnabled(job_events::buttons[2])&&!IsWindowEnabled(job_events::buttons[3]));
  {NMLVEMPTYMARKUP m{};m.hdr.hwndFrom=job_events::list;m.hdr.code=LVN_GETEMPTYMARKUP;LRESULT r=0;assert(job_events::notify(reinterpret_cast<LPARAM>(&m),r)&&std::wstring(m.szMarkup).find(L"could not be read")!=std::wstring::npos&&std::wstring(m.szMarkup).find(L"No system events")==std::wstring::npos&&"a failed read never reads as a clean PC");}
  SendMessageW(w,WM_TIMER,17,0);assert(!KillTimer(w,17)&&"with nothing pending the window stops polling");
  SendMessageW(w,WM_COMMAND,job_events::Refresh,0);assert(KillTimer(w,17)&&"Refresh starts polling for its read");finishRead();
  io.pickSave=nullptr;io.writeText=nullptr;}
 {win_events::Event u{};u.message=L"Installation Failure: Windows failed to install the following update with error 0x80073D02: 9MZ95KL8MR0L-Microsoft.ScreenSketch.";
  assert(win_events::title(u)==L"Microsoft.ScreenSketch update failed (0x80073D02)"&&"a failed update leads with its own name and code");
  u.message=L"Installation Failure: Windows failed to install the following update with error 0x8024200B: Intel System Driver Update (2.4.10400.27).";
  assert(win_events::title(u)==L"Intel System Driver Update (2.4.10400.27) failed (0x8024200B)"&&"an update name that says Update is not doubled");
  assert(job_events::groupHeader(win_events::Crashes,4,8,4).find(L"4 events, 8 times  \x00B7  all errors")!=std::wstring::npos&&job_events::groupHeader(win_events::Crashes,3,181,1).find(L"3 events, 181 times  \x00B7  1 error")!=std::wstring::npos&&"group headers tell events from occurrences");}
 puts("PASS Event Log: System / App tabs, groups, levels, hint text, Copy, Save events, failed read");
 io.closeMetadata=[](){return IDNO;};
 SendMessageW(w,WM_CLOSE,0,0);assert(!IsWindow(w));
 puts("PASS: Event Log keeps only Windows events; Preferences/About and responsive layouts retained");
 return 0;}
