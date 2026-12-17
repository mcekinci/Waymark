// Hidden Job controls (WayLog, Preferences, About) with memory-only registry, clipboard and save boundaries; no dialogs.
#define FIXTURE_FAKE_SETTINGS_FILE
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
static bool shownFlag(HWND c){return (GetWindowLongW(c,GWL_STYLE)&WS_VISIBLE)!=0;}
static void finishRead(){
 for(int i=0;i<500&&!job_events::poll([](const std::wstring& s){sayFor(EventsView,s);});++i)Sleep(10);
 auto scan=[](const std::wstring& s){
  for(auto marker:{L"%1",L"%%",L"Microsoft-Windows-",L"/Operational",L"BugcheckCode",L"bla bla",L"debug:",L"placeholder",L"&lt;",L"the the"})
   assert(!win_events::has(s,marker));
  assert(s.find_first_of(L"{}<>")==s.npos);
 };
 for(const auto& f:job_events::findings){
  scan(job_events::cardCaption(f.label));scan(job_events::findingFacts(f));
  scan(f.meaning);scan(f.advice);scan(f.driveDetail);
  for(auto& line:f.lines)scan(line);
  for(auto& link:f.related)scan(link);
  for(auto i:f.members){
   auto& event=job_events::events[i];
   scan(win_events::eventLine(event));scan(win_events::help(event).meaning);scan(win_events::help(event).advice);
  }
 }
}
int wmain(int argc,wchar_t** argv){
 if(argc==2&&!wcscmp(argv[1],L"--fixture-drive-link")){
  io.real=true;
  win_events::Event event{};
  wchar_t system[MAX_PATH]{};
  if(!GetWindowsDirectoryW(system,_countof(system)))return 2;
  event.message=std::wstring(L"Delayed write failed on ")+system[0]+L":";
  openEventTool(win_events::Action::DriveHealth,&event);
  return 0;
 }
 _set_error_mode(_OUT_TO_STDERR);
 SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
 // Read only, never created; a folder the test saves goes to its own settings file, removed at exit.
 bench_log::key()=L"Software\\Waymark-JobTest-NotPresent-"+std::to_wstring(GetCurrentProcessId());
 bench_log::settingsFile()=(std::filesystem::temp_directory_path()/(L"waymark-jobtest-"+std::to_wstring(GetCurrentProcessId())+L".ini")).wstring();std::atexit([]{DeleteFileW(bench_log::settingsFile().c_str());});
 io.folder=bench_log::lastFolder;io.saveFolder=bench_log::writeFolder;io.clipboard=rawClipboard;io.attributes=[](const std::wstring& path){return path==L"C:\\"?DWORD(FILE_ATTRIBUTE_DIRECTORY):DWORD(INVALID_FILE_ATTRIBUTES);};
 ui::awareness();INITCOMMONCONTROLSEX c{sizeof(c),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES};InitCommonControlsEx(&c);
 WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=proc;wc.lpszClassName=L"WaymarkJobTest";assert(RegisterClassW(&wc));
 HWND w=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW|WS_VSCROLL,0,0,1000,780,nullptr,nullptr,wc.hInstance,nullptr);assert(w&&window==w);
 job_events::reader=[](std::vector<win_events::Event>&){return false;};setPage(LogPage);finishRead(); // no real log is read here
 assert(job_events::cardCaption(L"Likely drive loss while writing: E:")==L"Drive disconnected during writes — E:");
 assert(job_events::cardCaption(L"Windows reported file-system problems on E:")==L"File-system errors — E:");
 assert(job_events::cardCaption(L"Windows reported file-system problems on "+std::wstring(100,L'X')).size()>100);
 if(argc==2&&!wcscmp(argv[1],L"--fixture-preferences")){
  preferenceHooks.load=[](app_preferences::Snapshot&){return DWORD(ERROR_SUCCESS);};
  setPage(SettingsPage);loadPreferences();SetWindowTextW(w,L"Preferences — fixture preview");ui::initialSize(w,1000,780);ShowWindow(w,SW_SHOW);
  revealControl(sharedRemove);
  MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0)if(!IsDialogMessageW(w,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
  return 0;
 }
 {
  static std::vector<job_findings::Finding> savedEvents;
  const auto recorder=job_findings::recorder;
  job_findings::recorder=[](job_findings::Finding& f){savedEvents.push_back(f);return job_findings::Saved::Stored;};
  job_events::reader=[](std::vector<win_events::Event>& out){
   constexpr std::int64_t t=134090954400000000;
   for(int i=0;i<332;++i)out.push_back({t+i*1000000ll,2,50,L"System",L"Ntfs",LR"(Delayed Write Failed for "E:\fixture.txt")"});
   for(int i=0;i<12;++i)out.push_back({t+win_events::ticksPerMinute+i,2,140,L"System",L"Ntfs",L"Transaction log flush failed on E:."});
   out.push_back({t,2,41,L"System",L"Microsoft-Windows-Kernel-Power",L"Unexpected shutdown"});
   out.push_back({t,2,6008,L"System",L"EventLog",L"Unexpected shutdown"});
   out.push_back({t+1,2,1001,L"System",L"BugCheck",L"Blue screen"});
   out.push_back({t+win_events::ticksPerHour,2,41,L"System",L"Microsoft-Windows-Kernel-Power",L"Unexpected shutdown"});
   out.push_back({t,2,55,L"System",L"Ntfs",L"Corruption on D:.",76});
   out.push_back({t,3,1,L"Application",L"Fixture",L"Warning",596});
   for(int i=0;i<39;++i)out.push_back({t+i*win_events::ticksPerHour,3,6062,L"System",L"Netwtw14",L"Wi-Fi Driver Info"});
   out.push_back({t,4,1,L"System",L"Fixture",L"Context",416});
   drive_history::History history;
   history.partitionAvailable=true;
   drive_history::build(history,{
    drive_history::parse(1006,t-43*drive_history::minute,LR"(<Data Name="Model">Samsung T7</Data><Data Name="BusType">7</Data><Data Name="Capacity">1000000000000</Data><Data Name="DiskNumber">2</Data><Data Name="SerialNumber">PRIVATE1234</Data>)"),
    drive_history::parse(4,t-42*drive_history::minute,LR"(<Data Name="DeviceName">\Device\HarddiskVolume8</Data><Data Name="DeviceSerialNumber">PRIVATE1234</Data>)"),
    drive_history::parse(98,t-41*drive_history::minute,LR"(<Data Name="DeviceName">\Device\HarddiskVolume8</Data><Data Name="VolumeName">E:</Data>)"),
    drive_history::parse(157,t,LR"(<Data>\Device\Harddisk2\DR4</Data><Data>2</Data>)")});
   for(auto& event:out)drive_history::identify(event,history);
   return true;
  };
  SendMessageW(w,WM_COMMAND,job_events::Refresh,0);finishRead();
  job::layout();
  assert(job_events::timelineSelection()&&job_events::timelineSelection()->members.size()==344);
  job_findings::recorder=recorder;
  std::size_t n=0;
  for(auto value:{text(job_events::detailMeaning),job_events::exportText(false,n),job_findings::reportText({},savedEvents,{},L"test",0)}){
   assert(value.find(L"Samsung T7, USB, 1 TB, serial ...1234")!=value.npos);
   assert(value.find(L"PRIVATE")==value.npos&&value.find(L"Disconnected ")!=value.npos);
  }
  assert(job_events::findingFacts(*job_events::timelineSelection()).find(L"Samsung T7")!=std::wstring::npos);
  assert(!shownFlag(job_events::detail));
  {
   using namespace job_events;
   RECT original{};GetWindowRect(w,&original);
   SetWindowPos(w,nullptr,0,0,ui::d(720),ui::d(480),SWP_NOMOVE|SWP_NOZORDER);
   for(int i=int(findings.size())-1;i>=0;--i){
    ListView_SetItemState(findingsList,i,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    assert(narrow&&shownFlag(detailMeaning)&&shownFlag(detailAdvice)&&shownFlag(evidence));
    assert(text(detailTitle)==cardCaption(findings[i].label)&&!text(detailMeaning).empty()&&!text(detailAdvice).empty());
   }
   SendMessageW(findingsList,WM_KEYDOWN,VK_DOWN,0);
   assert(activeTimeline==1&&text(detailTitle)==cardCaption(findings[1].label));
   SendMessageW(findingsList,WM_KEYDOWN,VK_UP,0);
   assert(activeTimeline==0&&shownFlag(detailAdvice));
   ListView_SetItemState(findingsList,-1,0,LVIS_SELECTED);
   SendMessageW(w,WM_COMMAND,FindingsTab,0);
   assert(ListView_GetNextItem(findingsList,-1,LVNI_SELECTED)==0&&shownFlag(detailMeaning));
   SetWindowPos(w,nullptr,0,0,original.right-original.left,original.bottom-original.top,SWP_NOMOVE|SWP_NOZORDER);
  }
  int iconWidth=0,iconHeight=0;
  assert(ImageList_GetIconSize(ListView_GetImageList(job_events::findingsList,LVSIL_SMALL),&iconWidth,&iconHeight)&&iconHeight>=ui::d(78));
  if(argc==2&&!wcscmp(argv[1],L"--fixture-feedback")){
  SetWindowTextW(w,L"WayLog — fixture preview");ui::initialSize(w,1000,780);ShowWindow(w,SW_SHOW);
  MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0)if(!IsDialogMessageW(w,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
  return 0;
  }
  RECT original{};GetWindowRect(w,&original);
  SetWindowPos(w,nullptr,0,0,ui::d(720),ui::d(480),SWP_NOMOVE|SWP_NOZORDER);
  if(!job_events::detailsVisible())SendMessageW(w,WM_COMMAND,job_events::Pane,0);
  RECT viewport{},buttons{};GetClientRect(w,&viewport);GetWindowRect(job_events::related,&buttons);
  MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&buttons),2);
  assert(job_events::detailsVisible()&&buttons.bottom<=viewport.bottom);
  SetWindowPos(w,nullptr,0,0,original.right-original.left,original.bottom-original.top,SWP_NOMOVE|SWP_NOZORDER);
  SendMessageW(w,WM_COMMAND,job_events::Evidence,0);
  SendMessageW(w,WM_COMMAND,job_events::Reveal,0);
  assert(job_events::shown.size()<10&&ListView_GetSelectedCount(job_events::list)==1);
  assert(job_events::selected()->id==140||job_events::selected()->id==50);
  SendMessageW(w,WM_COMMAND,job_events::FindingsTab,0);
 }
 if(argc==2&&!wcscmp(argv[1],L"--fixture-knowledge")){
  job_events::reader=[](std::vector<win_events::Event>& out){
   win_events::Event event{};FILETIME now{};GetSystemTimeAsFileTime(&now);event.time=(std::int64_t(now.dwHighDateTime)<<32)|now.dwLowDateTime;event.level=3;event.id=10016;event.log=L"System";
   event.provider=L"Microsoft-Windows-DistributedCOM";
   event.message=L"The application-specific permission settings did not grant Local Activation permission.";
   out.push_back(std::move(event));return true;
  };
  SendMessageW(w,WM_COMMAND,job_events::Refresh,0);finishRead();
  SendMessageW(w,WM_COMMAND,job_events::AllTab,0);
  if(text(job_events::detailMeaning)!=L"A COM activation request lacked the specified permissions.")return 2;
  SetWindowTextW(w,L"WayLog - knowledge preview");ShowWindow(w,SW_SHOW);
  MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0)if(!IsDialogMessageW(w,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
  return 0;
 }
 assert(text(nav[0])==L"WayLog"&&text(nav[1])==L"Preferences");
 assert(pageFrom(L"x.exe --page notes")==InvalidPage&&pageFrom(L"x.exe")==LogPage);

 // Preferences: each failure below used to claim Saved or silently retain old settings.
 setPage(SettingsPage);assert(shownFlag(sharedRemove)&&text(sharedRemove)==L"Remove shared driver pack");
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
 assert(text(aboutText).find(L"Author: mcekinci")!=std::wstring::npos&&text(aboutText).find(L"https://github.com/mcekinci/Waymark")!=std::wstring::npos&&GetPropW(aboutLinks[0],L"WaymarkLink")&&GetPropW(aboutLinks[1],L"WaymarkLink"));
 assert(text(aboutText).find(L"GSL")==std::wstring::npos&&text(aboutText).find(L"journal")==std::wstring::npos);
 const auto aboutStyle=GetWindowLongW(aboutText,GWL_STYLE);assert((aboutStyle&(ES_MULTILINE|ES_READONLY|WS_TABSTOP|WS_VSCROLL))==(ES_MULTILINE|ES_READONLY|WS_TABSTOP)&&"About text is sized to its content, no scroll bar");assert(text(aboutText).find(L"Technician toolkit")!=std::wstring::npos&&text(aboutText).find(L"Windows:")!=std::wstring::npos&&text(aboutText).find(L"WayLog only reads")==std::wstring::npos);
 const auto savedAbout=text(aboutText);const std::wstring longAbout=L"Running from C:\\"+std::wstring(2000,L'x')+L"\r\nEND OF DETAILS";SetWindowTextW(aboutText,longAbout.c_str());assert(text(aboutText)==longAbout);SendMessageW(aboutText,EM_SETSEL,longAbout.size(),longAbout.size());SetWindowTextW(aboutText,savedAbout.c_str());
 assert(pageFrom(L"x.exe --page about")==AboutPage);setPage(SettingsPage);assert(text(subtitle)==L"Where reports are saved, and how Home looks.");setPage(LogPage);assert(text(title)==L"WayLog"&&text(subtitle).find(L"Windows errors and warnings")==0);
 puts("PASS pages, titles, About text and responsive layouts");

 // WayLog: two tabs (System events, App events), groups by meaning, level text, the full text with its hint, Copy, Save events, a failed read.
 {win_events::Event a,b,d,e;a.log=L"System";a.provider=L"disk";a.id=7;a.level=2;a.time=3;a.message=L"The device has a bad block.\r\nMore detail.\r\nC:" L"\\Users\\WayLogFixture\\logs.txt";
  b.log=L"Application";b.provider=L"Vendor";b.id=1;b.level=3;b.time=2;b.message=L"Slow start";
  d.log=L"Application";d.provider=L"Application Error";d.id=1000;d.level=2;d.time=1;d.message=L"Faulting application name: demo.exe, version: 1";
  e=b;e.id=2;e.time=0;e.message=L"Third app event";
  job_events::reader=[=](std::vector<win_events::Event>& out){out={a,b,d,e};return true;};
  SendMessageW(w,WM_COMMAND,job_events::Refresh,0);assert(currentView()==EventsView&&job_events::busy);finishRead();assert(job_events::loaded&&!job_events::failed);
  assert(!job_events::browsing&&shownFlag(job_events::findingsList)&&!shownFlag(job_events::list));
  assert(job_events::actionForSelection()==win_events::Action::DriveHealth&&ListView_GetGroupCount(job_events::findingsList)==1);
  SendMessageW(w,WM_COMMAND,job_events::AllTab,0);
  assert(!job_events::app&&ListView_GetItemCount(job_events::list)==1&&ListView_GetGroupCount(job_events::list)==1&&"System events holds only the Windows events");
  wchar_t cell[128]{};ListView_GetItemText(job_events::list,0,0,cell,128);assert(!wcscmp(cell,L"The device has a bad block."));ListView_GetItemText(job_events::list,0,1,cell,128);assert(!wcscmp(cell,L"Error"));
  assert(viewMessages[EventsView].find(L"2 errors  ·  2 warnings\nLast 7 days")!=std::wstring::npos);
  assert(ListView_GetNextItem(job_events::list,-1,LVNI_SELECTED)==0&&IsWindowEnabled(job_events::buttons[1])&&IsWindowEnabled(job_events::buttons[2])&&job_events::bannerTone==2&&job_events::bannerText==viewMessages[EventsView]); // the first open row is selected and the result is a banner
  assert(text(job_events::detailAdvice).find(L"Back up")!=std::wstring::npos&&text(job_events::detail).find(L"More detail.")!=std::wstring::npos);
  assert(ListView_GetImageList(job_events::list,LVSIL_STATE));
  assert(ListView_GetItemState(job_events::list,0,LVIS_STATEIMAGEMASK)==INDEXTOSTATEIMAGEMASK(1));
  assert(text(job_events::detail).find(L"WayLogFixture")!=std::wstring::npos);
  SendMessageW(job_events::detail,EM_SETSEL,0,-1);SendMessageW(job_events::detail,WM_COPY,0,0);
  assert(fixture::clipboard.find(L"WayLogFixture")==std::wstring::npos&&fixture::clipboard.find(L"%USERPROFILE%")!=std::wstring::npos);
  SendMessageW(w,WM_COMMAND,job_events::Copy,0);
  assert(fixture::clipboard.find(L"WayLogFixture")==std::wstring::npos&&fixture::clipboard.find(L"%USERPROFILE%")!=std::wstring::npos);
  job::layout();assert(tidy());
  SendMessageW(w,WM_COMMAND,job_events::AppTab,0);assert(job_events::app&&ListView_GetItemCount(job_events::list)==3&&"App events hold program crashes and apps");
  ListView_GetItemText(job_events::list,0,0,cell,128);assert(!wcscmp(cell,L"demo.exe crashed")||!wcscmp(cell,L"Slow start"));
  // Copy keeps working; Save events writes the shown events (one selected row = one event) through the save boundary.
  SendMessageW(w,WM_COMMAND,job_events::Copy,0);assert(fixture::clipboard.find(L"demo.exe")!=std::wstring::npos||fixture::clipboard.find(L"Slow start")!=std::wstring::npos);assert(viewMessages[EventsView]==job_events::summaryText+L"  Copied.");assert(text(job_events::tabs[0])==L"System events (1)"&&text(job_events::tabs[1])==L"App events (3)");
  SetWindowTextW(job_events::query,L"third app");
  assert(job_events::shown.size()==1&&job_events::selected()->id==2);
  size_t matches=0;
  job_events::exportText(false,matches);assert(matches==1);
  job_events::exportText(true,matches);assert(matches==3);
  SetWindowTextW(job_events::query,L"");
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
  assert(body.find(L"WayLogFixture")==std::wstring::npos&&body.find(L"%USERPROFILE%")!=std::wstring::npos);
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
  assert(job_events::groupHeader(win_events::Crashes,8,8).find(L"8 entries  \x00B7  all errors")!=std::wstring::npos);
  assert(job_events::groupHeader(win_events::Crashes,181,1).find(L"181 entries  \x00B7  1 error")!=std::wstring::npos);}
 {
  constexpr std::int64_t start=134080704000000000;
  win_events::Event update{start,2,20,L"System",L"Microsoft-Windows-WindowsUpdateClient"};
  const std::wstring lead=L"Installation Failure: Windows failed to install the following update with error 0x80073D02: ";
  job_events::reader=[=](std::vector<win_events::Event>& out) mutable {
   update.message=lead+L"AppUp.IntelArcSoftware.";out.push_back(update);
   ++update.time;update.message=lead+L"OpenAI.Codex.";out.push_back(update);
   for(int i=0;i<6;++i){
    const auto time=start+i*2*win_events::ticksPerHour;
    out.push_back({time,3,6062,L"System",L"Netwtw14",L"Wi-Fi Driver Info"});
    out.push_back({time,3,1,L"Application",L"Demo Updater",L"Update check skipped"});
    out.push_back({time,2,1000,L"Application",L"Application Error",L"Faulting application name: demo.exe, version: 1"});
   }
   return true;
  };
  SendMessageW(w,WM_COMMAND,job_events::Refresh,0);finishRead();
  const auto list=job_events::list;
  const auto groupAt=[&](int at){
   LVITEMW item{};item.mask=LVIF_GROUPID;item.iItem=at;
   assert(ListView_GetItem(list,&item));
   return item.iGroupId;
  };
  assert(ListView_GetGroupCount(list)==2&&grouped::collapsed(list,job_events::repeatingGroup));
  assert(ListView_GetItemCount(list)==2&&groupAt(1)==job_events::repeatingGroup&&groupAt(0)==win_events::Updates);
  assert(ListView_GetNextItem(list,-1,LVNI_SELECTED)==0);
  job_events::toggleRow(0);
  assert(ListView_GetItemCount(list)==4&&text(job_events::detailTitle)==L"Windows Update: 2 apps failed to install (0x80073D02)");
  const auto detail=text(job_events::detail);
  assert(detail==L"AppUp.IntelArcSoftware\r\nOpenAI.Codex");
  assert(text(job_events::detailMeaning).find(L"Windows Update reported a failure")==0);
  assert(text(job_events::detailMeaning).find(L"This time the app was in use while Windows tried to update it.")!=std::wstring::npos&&"the update error code is explained");
  ListView_SetGroupState(list,job_events::repeatingGroup,LVGS_COLLAPSED,0);
  wchar_t cell[160]{};ListView_GetItemText(list,3,0,cell,160);
  assert(std::wstring(cell).find(L"about every 2 h since")!=std::wstring::npos);
  assert(job_events::bannerText.find(L"8 errors  ·  2 warnings\nLast 7 days  ·  10 repeats grouped")!=std::wstring::npos);
  SendMessageW(w,WM_COMMAND,job_events::AppTab,0);
  assert(ListView_GetGroupCount(list)==2&&grouped::collapsed(list,job_events::repeatingGroup));
  assert(groupAt(0)==win_events::ProgramCrashes&&groupAt(1)==job_events::repeatingGroup);
  ListView_GetItemText(list,0,0,cell,160);
  assert(std::wstring(cell).find(L"demo.exe crashed \x00B7 about every 2 h")!=std::wstring::npos);
  assert(std::any_of(job_events::findings.begin(),job_events::findings.end(),[](const auto& f){return f.label.find(L"demo.exe")!=std::wstring::npos;}));
  SendMessageW(w,WM_COMMAND,job_events::SystemTab,0);
  assert(!grouped::collapsed(list,job_events::repeatingGroup));
 }
 {
  constexpr std::int64_t start=134090954400000000;
  job_events::reader=[start](std::vector<win_events::Event>& out){
   for(int i=0;i<14;++i)out.push_back({start+i*10000000ll,2,50,L"System",L"Ntfs",
    LR"(Delayed Write Failed for "E:)" LR"(\Users\WayLogFixture\part.txt")"});
   out.push_back({start+win_events::ticksPerMinute,2,140,L"System",L"Ntfs",L"Transaction log flush failed on E:."});
   for(int i=0;i<4;++i)out.push_back({start+3*win_events::ticksPerHour+i*10000000ll,2,55,L"System",L"Ntfs",L"Corruption on D:."});
   for(int i=0;i<6;++i)out.push_back({start+i*2*win_events::ticksPerHour,3,129,L"System",L"storport",
    L"Storage reset.\r\nThe full Windows message ends here."});
   out.push_back({start+4*win_events::ticksPerMinute,1,41,L"System",L"Microsoft-Windows-Kernel-Power",L"Unexpected shutdown"});
   out.push_back({start+2*win_events::ticksPerHour+4*win_events::ticksPerMinute,2,6008,L"System",L"EventLog",L"Unexpected shutdown"});
   return true;
  };
  SendMessageW(w,WM_COMMAND,job_events::Refresh,0);finishRead();
  SendMessageW(w,WM_COMMAND,job_events::FindingsTab,0);
  assert(job_events::timelineSelection()&&job_events::timelineSelection()->members.size()==19);
  assert(!shownFlag(job_events::detail)&&shownFlag(job_events::evidence));
  SendMessageW(w,WM_COMMAND,job_events::Related,0);
  assert(text(job_events::detail).find(L"File-system")!=std::wstring::npos);
  SendMessageW(w,WM_COMMAND,job_events::Evidence,0);
  assert(shownFlag(job_events::detail)&&shownFlag(job_events::reveal)&&!job_events::relatedOpen);
  assert(ListView_GetItemCount(job_events::list)<19);
  const auto evidenceText=text(job_events::detail);
  assert(std::count(evidenceText.begin(),evidenceText.end(),L'\n')==19);
  assert(job_events::actionRow&&text(job_events::detailAction)==L"Open Drive Health"&&(GetWindowLongW(job_events::detailAction,GWL_STYLE)&WS_VISIBLE)
         &&job_events::actionEvent()==&job_events::events[job_events::timelineSelection()->members.front()]&&"a finding's detail card links its tool");
  std::size_t count=0;
  const auto copied=job_events::exportText(false,count);
  assert(copied.find(L"Related findings\r\nFile-system errors")!=std::wstring::npos);
  assert(count==19&&copied.find(L"WayLogFixture")==std::wstring::npos&&copied.find(L"%USERPROFILE%")!=std::wstring::npos);
  SendMessageW(w,WM_COMMAND,job_events::Copy,0);assert(fixture::clipboard==copied);
  std::wstring savedTimeline;
  io.pickSave=[](const std::wstring&,const std::wstring&,std::wstring& path){path=L"C:\\fixture\\timeline.txt";return 1;};
  io.writeText=[&](const std::wstring&,const std::wstring& body){savedTimeline=body;return true;};
  SendMessageW(w,WM_COMMAND,job_events::Save,0);
  for(int i=0;i<500&&eventsSaving;++i){Sleep(5);pollEventSave();}
  assert(!eventsSaving&&savedTimeline==copied);
  io.pickSave=nullptr;io.writeText=nullptr;
  SendMessageW(w,WM_COMMAND,job_events::Reveal,0);
  assert(ListView_GetSelectedCount(job_events::list)==1);
  SendMessageW(w,WM_COMMAND,job_events::AppTab,0);
  assert(!job_events::timelineSelection()&&job_events::exportText(false,count).empty()&&count==0);
  const auto reset=std::find_if(job_events::findings.begin(),job_events::findings.end(),[](const auto& f){return f.label==L"Disk resets before crashes";});
  assert(reset!=job_events::findings.end());
  SendMessageW(w,WM_COMMAND,job_events::FindingsTab,0);
  ListView_SetItemState(job_events::findingsList,int(reset-job_events::findings.begin()),LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
  assert(job_events::timelineSelection()==&*reset);
  SendMessageW(w,WM_COMMAND,job_events::AllTab,0);
  SendMessageW(w,WM_COMMAND,job_events::FindingsTab,0);
  assert(job_events::timelineSelection()==&*reset);
  const auto id=job_events::selectedFindingId();
  SendMessageW(w,WM_COMMAND,job_events::Refresh,0);finishRead();
  assert(job_events::timelineSelection()->label==L"Disk resets before crashes"&&job_events::selectedFindingId()==id);
  SendMessageW(w,WM_COMMAND,job_events::Reveal,0);
  assert(ListView_GetSelectedCount(job_events::list)==1&&!job_events::repeatingPresent);
  int repeater=-1;
  for(std::size_t i=0;i<job_events::shown.size();++i){
   const auto row=job_events::shown[i];
   if(row.event==job_events::wholeRow&&job_events::eventFor(row).id==129)repeater=int(i);
  }
  assert(repeater>=0);
  ListView_SetItemState(job_events::list,-1,0,LVIS_SELECTED);
  ListView_SetItemState(job_events::list,repeater,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
  assert(!job_events::timelineSelection()&&text(job_events::detail)==L"Storage reset.\r\nThe full Windows message ends here.");
  assert(text(job_events::detailChips).find(L"about every 2 h")!=std::wstring::npos);
  {
   const UINT original=ui::dpi;
   RECT scaledWindow{0,0,1080,720};
   SendMessageW(w,WM_DPICHANGED,MAKELONG(144,144),LPARAM(&scaledWindow));
   assert(tidy()&&job_events::narrow&&!shownFlag(job_events::detail));
   SendMessageW(w,WM_COMMAND,job_events::Pane,0);assert(tidy()&&shownFlag(job_events::detail)&&!shownFlag(job_events::list));
   SendMessageW(w,WM_COMMAND,job_events::Refresh,0);finishRead();
   assert(job_events::reading&&shownFlag(job_events::detail)&&job_events::selected()->id==129);
   SendMessageW(w,WM_COMMAND,job_events::Pane,0);
   SendMessageW(w,WM_DPICHANGED,MAKELONG(original,original),LPARAM(&scaledWindow));
  }
  // Finding cards: count and last occurrence on the card, severity from the worst event, and a tidy two-pane layout.
  assert(job_events::findingFacts(job_events::findings[job_events::activeTimeline]).find(L"4 entries")==0&&job_events::findingTone(job_events::findings[job_events::activeTimeline])>=2);
  for(int width:{720,1000}){RECT outer{0,0,ui::d(width),ui::d(640)};AdjustWindowRect(&outer,WS_OVERLAPPEDWINDOW|WS_VSCROLL,FALSE);
   SetWindowPos(w,nullptr,0,0,outer.right-outer.left,outer.bottom-outer.top,SWP_NOMOVE|SWP_NOZORDER);job::layout();
   if(!tidy()){printf("FAIL WayLog two panes at %d DIP\n",width);return 1;}
   RECT a{},b{};GetWindowRect(job_events::list,&a);GetWindowRect(job_events::detail,&b);assert(width<880?!shownFlag(job_events::detail):b.left>a.right);}
 }
 {
  job_events::reader=[](std::vector<win_events::Event>& out){
   job_events::truncated=true;job_events::readError=ERROR_TIMEOUT;
   out.push_back({1,2,7,L"System",L"disk",L"Read failure."});return true;
  };
  SendMessageW(w,WM_COMMAND,job_events::Refresh,0);finishRead();
  assert(job_events::bannerText.find(L"\nPartial log read.  Newest 1,000")!=std::wstring::npos);
  assert(text(job_events::banner)==job_events::bannerText);
  RECT notice{};GetClientRect(job_events::banner,&notice);
  assert(shownFlag(job_events::banner)&&notice.bottom>=ui::d(54));
  job_events::truncated=false;job_events::readError=0;
  // No filler: an event the knowledge base does not explain shows its facts and an online search, not generic sentences.
  win_events::Event unknown{};unknown.log=L"System";unknown.provider=L"Vendor-Helper";unknown.id=4242;unknown.level=2;unknown.time=5;unknown.message=L"Vendor service hiccup.";
  win_events::Event policy=unknown;policy.provider=L"Microsoft-Windows-GroupPolicy";policy.id=1129;policy.level=2;policy.time=4;policy.message=L"The processing of Group Policy failed because of lack of network connectivity to a domain controller.";
  win_events::Event wlan=unknown;wlan.provider=L"Microsoft-Windows-WLAN-AutoConfig";wlan.id=4001;
  job_events::reader=[=](std::vector<win_events::Event>& out){out={unknown,policy,wlan};return true;};
  SendMessageW(w,WM_COMMAND,job_events::Refresh,0);finishRead();SendMessageW(w,WM_COMMAND,job_events::SystemTab,0);
  const auto pickId=[w](unsigned id){for(int tab:{job_events::SystemTab,job_events::AppTab}){SendMessageW(w,WM_COMMAND,tab,0);
   for(std::size_t i=0;i<job_events::shown.size();++i)if(job_events::eventFor(job_events::shown[i]).id==id){
    ListView_SetItemState(job_events::list,-1,0,LVIS_SELECTED);ListView_SetItemState(job_events::list,int(i),LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);return true;}}return false;};
  const bool picked=pickId(4242);
  if(!picked||job_events::explained||!job_events::searchable()||!job_events::actionRow){printf("FAIL search state: picked %d app %d shown %zu explained %d searchable %d row %d\n",picked,job_events::app,job_events::shown.size(),job_events::explained,job_events::searchable(),job_events::actionRow);return 1;}
  assert(shownFlag(job_events::searchButton)&&!shownFlag(job_events::detailMeaning)&&!shownFlag(job_events::adviceTitle));
  assert(text(job_events::detailMeaning).empty()&&text(job_events::detailAdvice).empty()&&text(job_events::detail)==L"Vendor service hiccup.");
  assert(job_events::searchUrl(unknown)==L"https://learn.microsoft.com/en-us/search/?terms=Vendor-Helper%20event%204242");
  assert(tidy());
  assert(pickId(1129)&&job_events::explained&&!shownFlag(job_events::searchButton)&&shownFlag(job_events::detailMeaning));
  assert(text(job_events::detailAdvice).find(L"away from the company network")!=std::wstring::npos);
  assert(tidy());
  MINMAXINFO minimum{};SendMessageW(w,WM_GETMINMAXINFO,0,LPARAM(&minimum));
  SetWindowPos(w,nullptr,0,0,minimum.ptMinTrackSize.x,minimum.ptMinTrackSize.y,SWP_NOMOVE|SWP_NOZORDER);
  SendMessageW(w,WM_COMMAND,job_events::Pane,0);
  assert(pickId(wlan.id)&&job_events::explained&&job_events::actionRow&&shownFlag(job_events::detailAction));
  SendMessageW(w,WM_VSCROLL,SB_BOTTOM,0);
  RECT client{},message{},listPane{};
  GetClientRect(w,&client);
  GetWindowRect(job_events::detail,&message);MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&message),2);
  GetWindowRect(job_events::list,&listPane);MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&listPane),2);
  if(message.top<0||message.bottom>client.bottom||shownFlag(job_events::list)){
   puts("FAIL the explained WLAN message must fit in the pane at the bottom of the scroll range");return 1;
  }
  for(unsigned id:{4001u,11004u,10002u}){wlan.id=id;assert(win_events::help(wlan).action==win_events::Action::Network&&*win_events::help(wlan).meaning);}
  assert(knowledge::updateError(0x80070070)&&!knowledge::updateError(0x12345678)&&knowledge::valid());
 }
 SendMessageW(w,WM_COMMAND,job_events::FindingsTab,0);
 size_t hiddenCount=1;
 assert(job_events::findings.empty()&&job_events::exportText(false,hiddenCount).empty()&&!hiddenCount);
 job_events::reader=[](std::vector<win_events::Event>&){return true;};
 SendMessageW(w,WM_COMMAND,job_events::Refresh,0);
 assert(job_events::busy&&!shownFlag(job_events::findingsTitle)&&shownFlag(job_events::banner));
 finishRead();
 assert(!job_events::failed&&shownFlag(job_events::findingsTitle)&&text(job_events::findingsTitle).find(L"No events")==0);
 job_events::loaded=false;
 job_events::programFilter=tool_links::identity(L"demo.exe");
 job_events::reader=[](std::vector<win_events::Event>& out){
  out.push_back({3,2,1000,L"Application",L"Application Error",L"Faulting application name: demo.exe, version: 1"});
  out.push_back({1,2,7,L"System",L"disk",L"Read failure."});return true;
 };
 SendMessageW(w,WM_COMMAND,job_events::Refresh,0);finishRead();
 assert(job_events::browsing&&job_events::app&&job_events::events.size()==1&&job_events::selected()->id==1000);
 SendMessageW(w,WM_COMMAND,job_events::FindingsTab,0);
 assert(text(job_events::findingsTitle).find(L"1 error")!=std::wstring::npos);
 job_events::loaded=false;
 job_events::reader=[](std::vector<win_events::Event>& out){
  for(int i=1;i<=2;++i)out.push_back({i,2,1000,L"Application",L"Application Error",L"Faulting application name: demo.exe, version: 1"});
  return true;
 };
 SendMessageW(w,WM_COMMAND,job_events::Refresh,0);finishRead();
 assert(job_events::timelineSelection()&&shownFlag(job_events::detailMeaning)&&!text(job_events::detailAdvice).empty());
 puts("PASS WayLog: System / App tabs, groups, levels, hint text, Copy, Save events, failed read");
 io.closeMetadata=[](){return IDNO;};
 SendMessageW(w,WM_CLOSE,0,0);assert(!IsWindow(w));
 puts("PASS: WayLog keeps only Windows events; Preferences/About and responsive layouts retained");
 return 0;}
