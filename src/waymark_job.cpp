// Waymark Job: the WayLog (Windows errors and warnings), Preferences and About in the house style.
// Home opens it on a page with --page log|preferences|about. Nothing here repairs, installs or changes Windows.
#define UNICODE
#define _UNICODE
#include "native_ui.hpp"
#include "home_model.hpp"
#include "bench_log.hpp"
#include "job_events_tab.hpp"
#include "app_preferences.hpp"
#include "home_update_preferences.hpp"
#include "atomic_text_save.hpp"
#include "packed_runtime.hpp"
#include <commdlg.h>
#include <shobjidl.h>
#pragma comment(lib,"comdlg32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"user32.lib")
namespace job {
enum Page {InvalidPage=-1,LogPage=0,SettingsPage=1,AboutPage=2};
enum : int {StatusId=3,NavFirst=120,FolderEdit=401,FolderBrowse=402,PrefsSave=403,Notices=404,AboutText=405,CopyDetails=407};
HWND window,title,subtitle,status,nav[3],folderEdit,prefButtons[4],aboutText,folderLabel,aboutLabel;
Page page=LogPage;int scroll=0,content=0,viewH=0,glideTarget=0;bool gliding=false;home::Wheel wheel; // glideTarget: where the wheel glide is heading (DIP)
struct IO {
 bool real=false;
 std::function<std::wstring()> folder=[](){return std::wstring();};
 std::function<bench_log::FolderSave(const std::wstring&)> saveFolder;
 std::function<bool(const std::wstring&)> clipboard;
 std::function<DWORD(const std::wstring&)> attributes=[](const std::wstring&){return INVALID_FILE_ATTRIBUTES;};
 std::function<bool(const std::wstring&)> plain; // the activity log's own folder rule (no link, junction or redirected path); empty in tests
 std::function<int(const std::wstring&,const std::wstring&,std::wstring&)> pickSave; // dialog title, suggested name, chosen path: 1 chosen, 0 cancelled, -1 failed
 std::function<bool(const std::wstring&,const std::wstring&)> writeText; // path, text: runs on a worker thread, never the window's
 std::function<int()> closeMetadata;
 std::function<bool(HWND,const wchar_t*)> blockSessionEnd;
 std::function<bool(HWND)> clearSessionEndBlock;
} io;
bool metadataDirty=false,metadataUpdating=false,metadataUnverified=false,closePending=false;
std::wstring metadataBaselineFolder;

std::wstring text(HWND c){std::wstring s(size_t(GetWindowTextLengthW(c)),L'\0');if(!s.empty())GetWindowTextW(c,s.data(),int(s.size()+1));return s;}
enum View {EventsView,PrefsView,AboutView};
std::wstring viewMessages[3];
int currentView(){return page==LogPage?EventsView:page==SettingsPage?PrefsView:AboutView;}
void sayFor(int view,const std::wstring& s){viewMessages[view]=s;if(view==EventsView){job_events::setBanner(s);if(currentView()==view&&job_events::relayout)job_events::relayout();}if(currentView()==view)SetWindowTextW(status,s.c_str());}
void say(const std::wstring&s){sayFor(currentView(),s);}
std::wstring moduleDir(){wchar_t p[32768]{};GetModuleFileNameW(nullptr,p,32768);std::wstring s=p;return s.substr(0,s.find_last_of(L'\\')+1);}
bool rawClipboard(const std::wstring&s){bool ok=false;const SIZE_T bytes=(s.size()+1)*sizeof(wchar_t);HGLOBAL m=GlobalAlloc(GMEM_MOVEABLE,bytes);if(!m)return false;if(void*p=GlobalLock(m)){memcpy(p,s.c_str(),bytes);GlobalUnlock(m);
  if(OpenClipboard(window)){if(EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,m)){m=nullptr;ok=true;}CloseClipboard();}}if(m)GlobalFree(m);return ok;}
bool toClipboard(const std::wstring& s){return io.clipboard&&io.clipboard(s);}
void layout();
void enableProductionPreferences();
// Timer 17 runs only while something is pending (an event read, a preference or event save, a close waiting for them); idle, the window does no polling.
bool sessionEnding=false;
void armPolling(){if(window&&!sessionEnding)SetTimer(window,17,40,nullptr);}

// ---------- WayLog ----------
std::wstring fileDate(){SYSTEMTIME t{};GetLocalTime(&t);wchar_t b[16]{};swprintf_s(b,L"%04u-%02u-%02u",t.wYear,t.wMonth,t.wDay);return b;}
// One export at a time: the file is chosen on the window, then written by a worker; pollEventSave reports the result.
std::future<bool> eventWrite;bool eventsSaving=false;std::wstring eventSavePath;
void saveEvents(bool all){
 if(eventsSaving){sayFor(EventsView,L"The events are still being saved.");return;}
 std::size_t count=0;auto body=job_events::exportText(all,count);
 if(!count){sayFor(EventsView,all?L"There are no events to save.":L"Select the events to save.");return;}
 const std::wstring tab=job_events::app?L"app":L"system";
 const bool report=!all&&job_events::timelineSelection();
 const std::wstring scope=report?L"Save finding report":all?L"Save all "+tab+L" events ("+std::to_wstring(count)+L")":
  L"Save "+std::to_wstring(count)+L" selected "+tab+(count==1?L" event":L" events");
 std::wstring path;const int chosen=io.pickSave?io.pickSave(scope,(report?L"WayLog finding ":job_events::app?L"App events ":L"System events ")+fileDate()+L".txt",path):0;
 if(chosen<0){sayFor(EventsView,L"The events could not be saved. Choose another folder or file name.");return;}
 if(!chosen||!io.writeText)return;
 try{eventWrite=std::async(std::launch::async,[write=io.writeText,path,body=std::move(body)](){try{return write(path,body);}catch(...){return false;}});}
 catch(...){sayFor(EventsView,L"The events could not be saved. Try again.");return;}
 eventsSaving=true;eventSavePath=path;sayFor(EventsView,L"Saving the events...");armPolling();}
void pollEventSave(){if(!eventsSaving||eventWrite.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
 bool ok=false;try{ok=eventWrite.get();}catch(...){}eventsSaving=false;
 sayFor(EventsView,ok?job_events::summaryText+L"  Saved: "+eventSavePath.substr(eventSavePath.find_last_of(L'\\')+1):std::wstring(L"The events could not be saved. Choose another folder or file name."));}

// Yes / No (/ Cancel) as a house TaskDialog. IDCANCEL when it cannot be shown, which every caller treats as "keep things as they are".
int askYesNo(const wchar_t* instruction,const wchar_t* body,bool cancel){TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=window;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;c.dwCommonButtons=TDCBF_YES_BUTTON|TDCBF_NO_BUTTON|(cancel?TDCBF_CANCEL_BUTTON:0);c.nDefaultButton=cancel?IDCANCEL:IDNO;c.pszWindowTitle=L"Waymark Preferences";c.pszMainIcon=TD_INFORMATION_ICON;c.pszMainInstruction=instruction;if(body&&*body)c.pszContent=body;return ui::askConfig(c);}
// ---------- Preferences / About ----------
enum : int {PcRepair=630,PcRemove=631,DesktopMore=632,SharedRemove=633};
enum : int {PrefsApply=620,PrefsReload,PrefsIcons,PrefsPriority,PrefsPrompt,PrefsDesktop,PrefsUpdates,PrefsDesktopFirst=640,PrefsCleanerFirst=660};
HWND pcLabel,pcHelp,pcRepair,pcRemove,sharedRemove,sharedHelp,desktopMore;bool desktopOpen=false;
HWND prefsFooter,generalLabels[6],generalHelp[3],generalStatus,generalSave,generalReload,prefsIcons,prefsUpdates,prefsPriority,prefsPrompt,prefsDesktop,desktopHelp,desktopExtraLabel,desktopFields[13],cleanerFields[12];
// Display order is independent of the persisted bit identities (including schema1).
struct DesktopOption {std::uint32_t mask;const wchar_t* label;};
constexpr DesktopOption desktopOptions[]={
 {app_preferences::Windows,L"Windows version"},{app_preferences::ServicePack,L"Service pack"},
 {app_preferences::BootMode,L"System boot mode"},{app_preferences::RunningProcesses,L"Running processes"},
 {app_preferences::ComputerName,L"Computer name"},{app_preferences::Workgroup,L"Workgroup name"},
 {app_preferences::User,L"User name"},{app_preferences::Network,L"Network / IP addresses"},
 {app_preferences::IEProxyStatus,L"IE proxy status"},{app_preferences::CPU,L"Processor"},
 {app_preferences::Memory,L"System RAM"},{app_preferences::Storage,L"System-volume storage"},
 {app_preferences::ModelSerial,L"Model / serial (firmware)"}};
struct PreferenceHooks {
 std::function<DWORD(app_preferences::Snapshot&)> load;
 std::function<app_preferences::SaveResult(const app_preferences::Snapshot&,const app_preferences::Config&,app_preferences::Snapshot&)> save;
 std::function<DWORD(app_preferences::ProcessPriority)> priority;
 std::function<bool(const std::wstring&)> confirm;
 std::function<int()> closeChoice;
} preferenceHooks;
app_preferences::Snapshot preferencesSnapshot;
bool preferencesReady=false,preferencesHaveSnapshot=false,preferencesDirty=false,preferencesBusy=false;
struct PreferenceCompletion {app_preferences::SaveResult result;app_preferences::Snapshot snapshot;unsigned attempts=0;};
std::future<PreferenceCompletion> preferenceWork;
std::wstring preferenceMessage;
bool checked(HWND c){return SendMessageW(c,BM_GETCHECK,0,0)==BST_CHECKED;}
void checkControl(HWND c,bool on){SendMessageW(c,BM_SETCHECK,on?BST_CHECKED:BST_UNCHECKED,0);}
// The real program saves each change as it is made (0.9.2); the test fixture drives the save model step by step.
bool autoSavePreferences=false;
void preferencesSay(const std::wstring& message){preferenceMessage=message;SetWindowTextW(generalStatus,message.c_str());if(status&&page==SettingsPage)layout();}
app_preferences::Config preferencesFromControls(){auto c=preferencesSnapshot.config;c.largeWorkspaceIcons=checked(prefsIcons);c.processPriority=static_cast<app_preferences::ProcessPriority>(SendMessageW(prefsPriority,CB_GETCURSEL,0,0));
 // The unavailable process prompt remains the verified saved value.
 c.desktopOnStartup=checked(prefsDesktop);c.desktopFields=0;for(unsigned i=0;i<_countof(desktopOptions);++i)if(checked(desktopFields[i]))c.desktopFields|=desktopOptions[i].mask;return c;}
void preferencesEnable(){const bool ready=preferencesReady&&!preferencesBusy;for(auto c:{prefsIcons,prefsPriority,prefsDesktop,generalSave})EnableWindow(c,ready);EnableWindow(prefsPrompt,FALSE);for(auto c:desktopFields)EnableWindow(c,ready);for(auto c:cleanerFields)EnableWindow(c,ready);EnableWindow(generalReload,!preferencesBusy);}
void preferencesToControls(const app_preferences::Config& c){checkControl(prefsIcons,c.largeWorkspaceIcons);SendMessageW(prefsPriority,CB_SETCURSEL,WPARAM(c.processPriority),0);checkControl(prefsPrompt,c.promptBeforeEndingNoncritical);checkControl(prefsDesktop,c.desktopOnStartup);
 for(unsigned i=0;i<_countof(desktopOptions);++i)checkControl(desktopFields[i],(c.desktopFields&desktopOptions[i].mask)!=0);for(unsigned i=0;i<12;++i)checkControl(cleanerFields[i],(c.selectedCleanerLocationIDs&(1u<<i))!=0);}
void loadPreferences(bool discard=false){if(preferencesBusy)return;if(discard&&preferencesDirty&&(!preferenceHooks.confirm||!preferenceHooks.confirm(L"Discard the unsaved preference edits and load the saved values?")))return;
 app_preferences::Snapshot loaded;DWORD error=ERROR_NOT_SUPPORTED;try{if(preferenceHooks.load)error=preferenceHooks.load(loaded);}catch(...){error=ERROR_UNHANDLED_EXCEPTION;}
 if(error){preferencesReady=false;preferencesSay(L"Preferences could not be read (Windows error "+std::to_wstring(error)+L"). Saved data was preserved. Reload saved to retry.");preferencesEnable();return;}
 preferencesSnapshot=std::move(loaded);preferencesReady=true;preferencesHaveSnapshot=true;preferencesDirty=false;preferencesToControls(preferencesSnapshot.config);preferencesSay(L"Changes are saved as you make them.");preferencesEnable();}
template<class Attempt> void retryPreferenceSave(Attempt attempt){
 for(unsigned tries=1;tries<=3;++tries){
  if(!attempt(tries)||tries==3)return;
  Sleep(100*tries);
 }
}
bool savePreferences(){if(preferencesBusy||!preferencesReady||!preferenceHooks.save){preferencesSay(L"Preferences are unavailable or need Reload saved before another save.");return false;}
 auto proposed=preferencesFromControls();
 if(!app_preferences::valid(proposed)){preferencesSay(L"Choose at least one Desktop information field when startup display is enabled.");return false;}
 try{auto writer=preferenceHooks.save;auto expected=preferencesSnapshot;preferenceWork=std::async(std::launch::async,[writer,expected,proposed,retry=autoSavePreferences](){
  PreferenceCompletion done;
  try{
   retryPreferenceSave([&](unsigned tries){
    done.attempts=tries;
    done.result=writer(expected,proposed,done.snapshot);
    return retry&&done.result.error&&done.result.error!=ERROR_REVISION_MISMATCH&&
           done.result.state==app_preferences::WriteState::Unchanged;
   });
  }catch(...){done.result={ERROR_UNHANDLED_EXCEPTION,app_preferences::WriteState::Unknown};}return done;});preferencesBusy=true;preferencesSay(L"Saving preferences...");preferencesEnable();armPolling();return true;}
 catch(...){preferencesSay(L"Cannot start saving preferences. Your edits are retained; retry.");return false;}}
void pollPreferences(){if(!preferencesBusy)return;PreferenceCompletion done;
 try{if(preferenceWork.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;done=preferenceWork.get();}catch(...){done.result={ERROR_UNHANDLED_EXCEPTION,app_preferences::WriteState::Unknown};}preferencesBusy=false;
 if(done.result.error){const bool uncertain=done.result.state==app_preferences::WriteState::Committed||done.result.state==app_preferences::WriteState::Unknown||done.result.error==ERROR_REVISION_MISMATCH;if(uncertain)preferencesReady=false;
  if(uncertain&&autoSavePreferences){loadPreferences();if(preferencesReady)preferencesSay(L"Preferences changed somewhere else and were reloaded (Windows error "+std::to_wstring(done.result.error)+L"). Make the change again.");}else if(autoSavePreferences)preferencesSay(L"That change was not saved"+(done.attempts==3?std::wstring(L" after 3 attempts"):std::wstring())+L" (Windows error "+std::to_wstring(done.result.error)+L"). Try it again.");
  else preferencesSay(L"Preferences were not fully saved (Windows error "+std::to_wstring(done.result.error)+L"). Your edits are retained. "+(uncertain?std::wstring(L"Saved values may have changed; Reload saved before retrying."):std::wstring(L"Retry Save preferences.")));closePending=false;
 }else{preferencesSnapshot=std::move(done.snapshot);preferencesToControls(preferencesSnapshot.config);preferencesDirty=app_preferences::encode(preferencesFromControls())!=preferencesSnapshot.rawBytes;
  DWORD applyError=0;try{applyError=preferenceHooks.priority?preferenceHooks.priority(preferencesSnapshot.config.processPriority):ERROR_NOT_SUPPORTED;}catch(...){applyError=ERROR_UNHANDLED_EXCEPTION;}
  if(applyError){preferencesSay(L"Preferences saved. Workspace CPU priority could not be applied (Windows error "+std::to_wstring(applyError)+L"). Other saved choices remain available.");closePending=false;}
  else preferencesSay(L"Saved."+(preferencesDirty?std::wstring(L" Other preference edits remain unsaved."):std::wstring()));
 }
 preferencesEnable();}
void enableProductionPreferences(){autoSavePreferences=true;preferenceHooks.load=app_preferences::load;preferenceHooks.save=app_preferences::save;
 preferenceHooks.priority=[](app_preferences::ProcessPriority p){const DWORD priorities[]={IDLE_PRIORITY_CLASS,NORMAL_PRIORITY_CLASS,HIGH_PRIORITY_CLASS};const auto i=static_cast<unsigned>(p);if(i>=3)return DWORD(ERROR_INVALID_DATA);return SetPriorityClass(GetCurrentProcess(),priorities[i])?DWORD(0):GetLastError();};
 preferenceHooks.confirm=[](const std::wstring& question){return askYesNo(question.c_str(),nullptr,false)==IDYES;};
 preferenceHooks.closeChoice=[](){return askYesNo(L"Save the unsaved preferences before closing?",L"Yes saves them, No discards them, Cancel keeps this window open.",true);};}
void createPreferences(HWND w){auto box=[&](const wchar_t* label,int id){auto c=CreateWindowExW(0,L"BUTTON",label,WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX|BS_NOTIFY|BS_MULTILINE,0,0,1,1,w,(HMENU)INT_PTR(id),nullptr,nullptr);ui::toggle(c);return c;}; // every Preferences choice is a house switch, like Larger Home icons
 const wchar_t* sections[]={L"General",L"Workspace CPU priority",L"WayClean locations",L"Desktop information",L"Reports",L"Information fields"};for(unsigned i=0;i<6;++i)if(i!=1)generalLabels[i]=ui::text(w,sections[i],0,i==5?ui::strong:ui::section);
 const wchar_t* help[]={L"High priority can slow other work. Applies only to this workspace when you save.",L"Current user only. Browser selections clean cache; cookies and history stay untouched.",L"Process controls are unavailable in this build. Confirmation remains required."};for(unsigned i=0;i<3;++i){generalHelp[i]=ui::text(w,help[i],0);ui::secondary(generalHelp[i]);}
 desktopHelp=ui::text(w,L"In Waymark Home, open the More menu (the dots at the top right) and choose Desktop Information to show or hide the read-only panel. Refresh updates selected fields; some values may require permission or be unavailable.",0);ui::secondary(desktopHelp);desktopExtraLabel=ui::text(w,L"This PC",0,ui::strong);
 generalSave=ui::button(w,L"Save preferences",PrefsApply,true);generalReload=ui::button(w,L"Reload saved",PrefsReload);generalStatus=ui::text(w,L"",0,ui::captionFont,SS_OWNERDRAW);prefsFooter=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)406,nullptr,nullptr);
 prefsIcons=box(L"Larger Home icons",PrefsIcons);ui::toggle(prefsIcons);
 prefsUpdates=box(L"Check for updates automatically",PrefsUpdates);
 home_updates::Preferences updates;
 const bool updatesLoaded=!autoSavePreferences||home_updates::readPreferences(waymark_local::settingsFile(),updates);
 checkControl(prefsUpdates,updates.automatic);EnableWindow(prefsUpdates,updatesLoaded);
 generalLabels[1]=ui::text(w,L"Workspace CPU priority",0,ui::strong);
 prefsPriority=CreateWindowExW(0,L"COMBOBOX",L"",WS_CHILD|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,0,0,1,1,w,(HMENU)PrefsPriority,nullptr,nullptr);ui::dropdown(prefsPriority);for(auto name:{L"Idle",L"Normal",L"High"})SendMessageW(prefsPriority,CB_ADDSTRING,0,LPARAM(name));
 prefsPrompt=box(L"Ask before ending a noncritical process",PrefsPrompt);
 const wchar_t* locations[]={L"User Temp",L"Windows Temp",L"Chrome cache",L"Edge cache",L"Firefox cache",L"Windows Update downloads",L"Thumbnail cache",L"Recycle Bin",L"Error reports",L"Office web cache",L"Office file cache (may contain pending uploads)",L"Java cache"};for(unsigned i=0;i<12;++i)cleanerFields[i]=box(locations[i],PrefsCleanerFirst+int(i));
 sharedHelp=ui::text(w,L"Shared WayNet drivers stay on this PC after Waymark cleanup. Removal affects all technicians and requires administrator permission.",0);
 sharedRemove=ui::button(w,L"Remove shared driver pack",SharedRemove);
 pcLabel=ui::text(w,L"Waymark on this PC",0,ui::section);pcHelp=ui::text(w,L"The portable edition unpacks its tools to this PC once. Repair checks them against the package; Remove deletes Waymark's copy and settings from this PC (your reports and images stay).",0);pcRepair=ui::button(w,L"Repair Waymark files",PcRepair);pcRemove=ui::button(w,L"Remove from this PC",PcRemove);
 desktopMore=ui::button(w,L"Show options",DesktopMore);prefsDesktop=box(L"Display when Waymark Home starts",PrefsDesktop);ui::toggle(prefsDesktop);for(unsigned i=0;i<_countof(desktopOptions);++i)desktopFields[i]=box(desktopOptions[i].label,PrefsDesktopFirst+int(i));preferencesToControls(app_preferences::Config{});loadPreferences();}
std::wstring runtimeRoot(){return moduleDir()+L"..\\..\\..\\";}
// These buttons open the relevant tool for a technician to review.
void openEventTool(win_events::Action action,const win_events::Event* event){
 if(!io.real)return;
 using tool_links::Kind;
 const wchar_t* group=L"Support";
 const wchar_t* name=nullptr;
 std::wstring args;
 switch(action){
 case win_events::Action::DriveHealth:{
  name=L"WaymarkDiskImageClone.exe";
  const auto volume=event?tool_links::volume(win_events::storageTarget(event->message).label):0;
  args=volume?tool_links::encode(Kind::Volume,volume):L"--drive-health";break;
 }
 case win_events::Action::Recovery:name=L"WaymarkWindowsRecovery.exe";break;
 case win_events::Action::BlueScreens:
  name=L"WaymarkWayBSOD.exe";
  if(event)args=tool_links::encode(Kind::Dump,tool_links::identity(event->dumpName));
  break;
 case win_events::Action::Fix:
  name=L"WaymarkWayFix.exe";
  if(event){
   const auto repair=win_events::failedUpdate(*event)?9002u:
       win_events::has(event->provider,L"DNS Client")?9015u:
       win_events::has(event->provider,L"Service Control Manager")?3391u:0u;
   const auto* entry=win_events::knowledgeEntry(*event);
   // The run links back to the selected WayLog finding (findings board).
   args=tool_links::withFrom(tool_links::encode(Kind::Repair,entry&&entry->repair?entry->repair:repair),job_events::selectedFindingId());
  }
  break;
 case win_events::Action::Diagnostics:group=L"Legacy";name=L"WaymarkWdiag.exe";break;
 case win_events::Action::Network:name=L"WaymarkNetworkRescue.exe";break;
 default:return;
 }
 tool_links::open(window,tool_links::path(group,name),args,std::wstring(job_events::actionLabel(action)).substr(5));
}

bool pickFolder(std::wstring&out){if(!io.real)return false;IFileOpenDialog*d=nullptr;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&d))))return false;DWORD o=0;d->GetOptions(&o);d->SetOptions(o|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);d->SetTitle(L"Choose the folder for reports");bool ok=false;
 if(SUCCEEDED(d->Show(window))){IShellItem*i=nullptr;if(SUCCEEDED(d->GetResult(&i))){PWSTR p=nullptr;if(SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH,&p))){out=p;CoTaskMemFree(p);ok=true;}i->Release();}}d->Release();return ok;}
void showMetadata(const std::wstring& folder){metadataUpdating=true;SetWindowTextW(folderEdit,folder.c_str());metadataUpdating=false;}
void loadMetadata(){if(metadataDirty)return;const auto folder=io.folder();showMetadata(folder);metadataBaselineFolder=folder;}
void discardMetadataDraft(){showMetadata(metadataBaselineFolder);metadataDirty=false;metadataUnverified=false;}
bool savePrefs(){const auto folder=text(folderEdit);const DWORD a=folder.empty()?FILE_ATTRIBUTE_DIRECTORY:io.attributes(folder);
 if(a==INVALID_FILE_ATTRIBUTES||!(a&FILE_ATTRIBUTE_DIRECTORY)){metadataDirty=true;say(L"The report folder does not exist. Choose an existing folder.");return false;}
 if(!folder.empty()&&io.plain&&!io.plain(folder)){metadataDirty=true;say(L"This folder is a link or a redirected path, where the activity log is not written. Choose the real folder.");return false;}
 auto result=bench_log::FolderSave::Unchanged;
 retryPreferenceSave([&](unsigned tries){
  if(!io.saveFolder)return false;
  result=io.saveFolder(folder);
  if(result!=bench_log::FolderSave::Unchanged)return false;
  if(tries<3){say(L"Could not save the report folder. Retrying...");UpdateWindow(status);}
  return true;
 });
 if(result!=bench_log::FolderSave::Saved){
  metadataDirty=true;
  metadataUnverified=metadataUnverified||result==bench_log::FolderSave::Unverified;
  say(metadataUnverified?L"The report folder was not fully saved. The saved value was not verified. Review and retry.":
                           L"The report folder was not fully saved. Try choosing or clearing it again.");
  return false;
 }
 metadataBaselineFolder=folder;metadataDirty=false;metadataUnverified=false;const auto used=io.folder();say(L"Saved. New reports go to "+(used.empty()?std::wstring(L"the folder each tool asks for"):used)+L".");return true;}

void enableProduction(){enableProductionPreferences();io.real=true;io.folder=bench_log::lastFolder;io.saveFolder=bench_log::writeFolder;io.plain=bench_log::plainFolder;io.clipboard=rawClipboard;io.attributes=[](const std::wstring& s){return GetFileAttributesW(s.c_str());};
 io.pickSave=[](const std::wstring& scope,const std::wstring& name,std::wstring& path){wchar_t file[32768]{};wcsncpy_s(file,name.c_str(),_TRUNCATE);OPENFILENAMEW o{sizeof(o)};o.hwndOwner=window;o.lpstrFile=file;o.nMaxFile=32768;o.lpstrFilter=L"Text file\0*.txt\0\0";o.lpstrDefExt=L"txt";o.lpstrTitle=scope.c_str();o.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_OVERWRITEPROMPT;
  if(!GetSaveFileNameW(&o))return CommDlgExtendedError()?-1:0;path=file;return 1;};
 io.writeText=[](const std::wstring& path,const std::wstring& body){return atomic_text_save::save(path,L"\xFEFF"+body);};
 io.closeMetadata=[](){return askYesNo(metadataUnverified?L"The last report folder save was not verified.":L"Save the unsaved report folder before closing?",metadataUnverified?L"The saved folder may already have changed. Yes retries saving the shown folder, No discards the edits without undoing earlier writes, Cancel keeps this window open.":L"Yes saves the folder, No discards the edit, Cancel keeps this window open.",true);};
 io.blockSessionEnd=[](HWND w,const wchar_t* reason){return ShutdownBlockReasonCreate(w,reason)!=FALSE;};
 io.clearSessionEndBlock=[](HWND w){return ShutdownBlockReasonDestroy(w)!=FALSE;};}

// ---------- window ----------
void show(HWND c,bool on){ShowWindow(c,on?SW_SHOWNA:SW_HIDE);}
int wrappedHeight(HWND control,int width,int minimum,int maximum){HDC dc=GetDC(control);if(!dc)return maximum;const auto font=reinterpret_cast<HFONT>(SendMessageW(control,WM_GETFONT,0,0));const auto old=SelectObject(dc,font?font:ui::body);RECT bounds{0,0,ui::d(width),0};const auto message=text(control);DrawTextW(dc,message.c_str(),int(message.size()),&bounds,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);SelectObject(dc,old);ReleaseDC(control,dc);return std::clamp(MulDiv(bounds.bottom,96,int(ui::dpi)),minimum,maximum);}
void layout(){RECT r{};GetClientRect(window,&r);const int w=MulDiv(r.right,96,int(ui::dpi)),h=MulDiv(r.bottom,96,int(ui::dpi));ui::clearCards(window);auto at=[](HWND c,int x,int y,int cw,int ch){if(c==aboutText)ui::placePx(c,ui::d(x+9),ui::d(y-scroll+8),ui::d(std::max(1,cw-18)),ui::d(std::max(1,ch-16)));else ui::place(c,x,y-scroll,cw,ch);};
 at(ui::brandControl,24,16,40,40);at(title,80,12,w-(page==LogPage?260:104),34);at(subtitle,80,48,w-(page==LogPage?260:104),23);
 const bool eventsPage=page==LogPage,prefsPage=page==SettingsPage,aboutPage=page==AboutPage;int y=84;
 job_events::narrow=w<880;job_events::show(eventsPage);show(status,!eventsPage);{const bool portable=prefsPage&&PortableEdition();for(auto c:{pcLabel,pcHelp})show(c,portable);
  for(auto c:{sharedHelp,sharedRemove})show(c,prefsPage);
  for(auto c:{pcRepair,pcRemove})show(c,prefsPage&&PackedMaintenance());
  if(PlainEdition())SetWindowTextW(pcHelp,L"Re-extract the complete package to replace its files. To remove the portable tools, delete the folder you extracted.");}
 for(auto c:generalLabels)show(c,prefsPage);show(generalLabels[1],false);show(generalLabels[2],false);for(int i:{0,1})show(generalHelp[i],false);show(generalHelp[2],false);show(prefsPrompt,false);const bool options=prefsPage&&desktopOpen;show(desktopMore,prefsPage);show(generalLabels[5],options);for(unsigned i=0;i<_countof(desktopOptions);++i)show(desktopFields[i],options&&desktopOptions[i].mask!=app_preferences::ServicePack&&desktopOptions[i].mask!=app_preferences::IEProxyStatus);for(auto c:cleanerFields)show(c,false);for(auto c:{generalSave,prefsPriority,prefsFooter})show(c,false);show(generalReload,prefsPage&&!preferencesReady);/* the way out after a failed read */for(auto c:{generalStatus,prefsIcons,prefsUpdates})show(c,prefsPage);for(auto c:{prefsDesktop,desktopHelp})show(c,options);show(desktopExtraLabel,false);
 for(auto c:{folderEdit,folderLabel})show(c,prefsPage);for(auto c:{aboutText,aboutLabel,prefButtons[2],prefButtons[3]})show(c,aboutPage);show(prefButtons[0],prefsPage);show(prefButtons[1],prefsPage);
 if(eventsPage){
  using namespace job_events;
  at(buttons[0],w-158,22,134,34);
  at(views[0],24,y,152,34);at(views[1],184,y,174,34);
  at(pane,w-184,y,160,34);y+=46;
  if(GetWindowLongW(banner,GWL_STYLE)&WS_VISIBLE){
   const int bh=bannerText.find(L'\n')==bannerText.npos?38:w<900?70:54;
   at(banner,24,y,w-48,bh);y+=bh+10;
  }
  if(browsing&&listVisible()){
   at(tabs[0],24,y,175,34);at(tabs[1],207,y,166,34);
   at(query,389,y+2,w-413,30);y+=46;
  }
  const int top=y;
  const bool singlePane=narrow&&(browsing||reading);
  const int listW=singlePane?w-48:(w-60)*(browsing?56:39)/100;
  const int cardX=singlePane?24:36+listW,cardW=w-24-cardX;
  const int ix=cardX+18,iw=cardW-36;
  const bool compact=narrow&&!singlePane;
  int dy=top+(compact?8:16);
  const bool showDetails=detailsVisible()&&(browsing||timelineSelection());
  if(showDetails){
   const auto block=[&](HWND c,int minimum,int after){
    const int height=wrappedHeight(c,iw,minimum,2000)+2;
    at(c,ix,dy,iw,height);dy+=height+after;
   };
   block(detailTitle,26,6);
   at(detailChips,ix,dy,iw,24);dy+=compact?25:narrow?32:40;
   if(explained){
    block(meaningTitle,20,3);block(detailMeaning,18,compact?3:narrow?8:16);
    block(adviceTitle,20,3);block(detailAdvice,18,compact?3:narrow?8:16);
   }
   if(compact){
    at(evidence,ix,dy,iw/2-4,34);at(related,ix+iw/2+4,dy,iw/2-4,34);dy+=40;
   }
   at(detailAction,ix,dy,std::min(iw,240),34);at(searchButton,ix,dy,std::min(iw,240),34);
   if(actionRow)dy+=46;
   if(browsing){at(messageTitle,ix,dy,iw,22);dy+=26;}
   else{
    if(!compact){at(evidence,ix,dy,iw/2-4,34);at(related,ix+iw/2+4,dy,iw/2-4,34);dy+=44;}
    if(evidenceOpen){at(reveal,ix,dy,200,32);dy+=40;}
   }
  }
  const bool message=showDetails&&(browsing||evidenceOpen||relatedOpen);
  const int bottom=std::max({top+140,h-64,dy+(message?108:16)}),paneH=bottom-top;
  if(listVisible()){
   if(browsing)at(list,24,top,listW,paneH);
   else if(findings.empty()){
    ui::card(window,24,top-scroll,w-48,paneH);
    at(findingsTitle,44,top+24,w-88,60);
   }else{
    at(findingsList,24,top,listW,paneH);
    RECT rc{};GetClientRect(findingsList,&rc);
    ListView_SetColumnWidth(findingsList,0,std::max(1,int(rc.right)-1));
   }
  }
  if(showDetails){
   ui::card(window,cardX,top-scroll,cardW,paneH);
   if(message)at(detail,ix,dy,iw,bottom-16-dy);
  }
  y=bottom+12;
  int x=24;
  for(HWND button:{buttons[2],buttons[1],buttons[3]}){
   const int width=std::max(120,ui::fitButton(button));at(button,x,y,width,34);x+=width+8;
  }
  at(closeLog,w-124,y,100,34);y+=50;
  RECT inside{};GetClientRect(job_events::list,&inside);const int cw=inside.right-ui::scrollbarWidth(job_events::list),lv=ui::fitColumn(job_events::list,L"Level",{L"Warning",L"Information"}),tm=ui::fitColumn(job_events::list,L"Count",{L"999"}),ls=ui::fitColumn(job_events::list,L"Last seen",{L"Wed 30 Nov 23:59",L"Yesterday 23:59"}),src=cw*18/100;const int widths[]={std::max(ui::d(120),cw-lv-tm-ls-src),lv,tm,ls,src};for(int c=0;c<5;++c)ListView_SetColumnWidth(job_events::list,c,widths[c]);}
 else if(prefsPage){int top=y; // the report folder comes first
  y+=18;at(generalLabels[4],40,y,w-80,28);y+=36;{const int choose=std::max(128,ui::fitButton(prefButtons[0])),clear=std::max(128,ui::fitButton(prefButtons[1]));at(folderLabel,40,y+6,180,22);at(folderEdit,230,y,std::max(160,w-270-choose-12),30);at(prefButtons[0],w-40-choose,y,choose,34);y+=48;at(prefButtons[1],w-40-clear,y,clear,36);y+=52;}ui::card(window,24,top-scroll,w-48,y-top);y+=14;
  top=y;y+=18;at(generalLabels[0],40,y,180,28);y+=34;
  at(prefsIcons,40,y,w-80,32);y+=38;at(prefsUpdates,40,y,w-80,32);y+=38;{const int sh=wrappedHeight(generalStatus,w-80,22,40);at(generalStatus,40,y,w-80,sh);y+=sh+10;if(!preferencesReady){at(generalReload,40,y,170,32);y+=42;}}ui::card(window,24,top-scroll,w-48,y-top);y+=14;const int column=(w-96)/2;
  top=y;y+=18;at(generalLabels[3],40,y,w-232,28);at(desktopMore,w-40-144,y-4,144,34);y+=34;if(desktopOpen){const int helpHeight=wrappedHeight(desktopHelp,w-80,36,96);at(desktopHelp,40,y,w-80,helpHeight);y+=helpHeight+8;at(prefsDesktop,40,y,w-80,32);y+=40;at(generalLabels[5],40,y,w-80,24);y+=28;int slot=0;for(unsigned i=0;i<_countof(desktopOptions);++i){if(desktopOptions[i].mask==app_preferences::ServicePack||desktopOptions[i].mask==app_preferences::IEProxyStatus)continue; /* retired: still saved, no longer shown */at(desktopFields[i],40+(slot%2)*(column+16),y+(slot/2)*34,column,30);++slot;}y+=(slot+1)/2*34+8;}y+=12;ui::card(window,24,top-scroll,w-48,y-top);y+=14;
  top=y;y+=16;const int sharedHeight=wrappedHeight(sharedHelp,w-80,24,92);
  at(sharedHelp,40,y,w-80,sharedHeight);y+=sharedHeight+10;
  at(sharedRemove,40,y,std::max(240,ui::fitButton(sharedRemove)),34);y+=50;
  ui::card(window,24,top-scroll,w-48,y-top);y+=10;
  if(PortableEdition()){y+=4;top=y;y+=18;at(pcLabel,40,y,w-80,28);y+=34;const int ph=wrappedHeight(pcHelp,w-80,22,80);at(pcHelp,40,y,w-80,ph);y+=ph+10;if(PackedMaintenance()){at(pcRepair,40,y,200,34);at(pcRemove,248,y,200,34);y+=50;}ui::card(window,24,top-scroll,w-48,y-top);y+=10;}}
 else if(aboutPage){const int about=y;y+=18;at(aboutLabel,40,y,w-80,26);y+=34;const int aboutH=wrappedHeight(aboutText,w-106,60,360)+16;ui::card(window,40,y-scroll,w-80,aboutH);at(aboutText,40,y,w-80,aboutH);y+=aboutH+12;at(prefButtons[2],40,y,190,34);at(prefButtons[3],238,y,150,34);y+=50;ui::card(window,24,about-scroll,w-48,y-about);y+=10;}
 if(!eventsPage)at(status,24,y,w-48,40);content=y+(eventsPage?0:48);const int view=h;viewH=view;const int clamped=std::clamp(scroll,0,std::max(0,content-view));if(scroll!=clamped){scroll=clamped;layout();return;}SCROLLINFO si{sizeof(si),SIF_RANGE|SIF_PAGE|SIF_POS,0,content-1,UINT(std::max(1,view)),scroll,0};SetScrollInfo(window,SB_VERT,&si,TRUE);ui::laidOut(window);}
// Moves the page without a layout pass (ui::scrollBy); layout() still places everything at y-scroll on size, DPI and content changes.
bool pinnedPrefs(HWND c){return c==prefsFooter||c==generalSave;} /* Reload saved sits in the General card and scrolls with it */
void scrollTo(int next){next=std::clamp(next,0,std::max(0,content-viewH));if(next==scroll)return;const int from=scroll;scroll=next;ui::scrollPage(window,from,next,pinnedPrefs);SCROLLINFO si{sizeof(si),SIF_POS};si.nPos=scroll;SetScrollInfo(window,SB_VERT,&si,TRUE);}
void windowIcon(){const int id=page==LogPage?123:page==SettingsPage?112:101;SendMessageW(window,WM_SETICON,ICON_BIG,(LPARAM)ui::icon(id,32));SendMessageW(window,WM_SETICON,ICON_SMALL,(LPARAM)ui::icon(id,16));} // the taskbar tells the three pages apart
void setPage(Page p){page=p;windowIcon();ui::composite(window,p!=LogPage);SetPropW(ui::brandControl,L"WaymarkIconId",(HANDLE)(INT_PTR)(p==LogPage?123:p==SettingsPage?112:101)); /* About keeps the Waymark mark; the program's own icon is the WayLog's */ui::symbolSize(ui::brandControl,40); // the page's own header icon, as on its Home card
 const auto heading=p==LogPage?L"WayLog":p==SettingsPage?L"Preferences":L"About Waymark";SetWindowTextW(title,heading);SetWindowTextW(subtitle,p==LogPage?L"Windows errors and warnings from the last 7 days.":p==SettingsPage?L"Where reports are saved, and how Home looks.":L"Version details and third-party notices.");SetWindowTextW(window,(std::wstring(L"Waymark - ")+heading).c_str());for(int i=0;i<3;++i){if(i==int(p))SetPropW(nav[i],L"WaymarkPrimary",(HANDLE)1);else RemovePropW(nav[i],L"WaymarkPrimary");InvalidateRect(nav[i],nullptr,FALSE);}
 ui::choose(job_events::tabs,2,job_events::app?1:0);
 scroll=0;gliding=false;KillTimer(window,18);if(p==LogPage&&!job_events::loaded){job_events::load([](const std::wstring& s){sayFor(EventsView,s);});armPolling();}if(p==SettingsPage){loadMetadata();if(viewMessages[PrefsView].empty())say(L"Save report in WayLate and WayMon, and the activity log, use this folder.");}SetWindowTextW(status,viewMessages[currentView()].c_str());layout();}
void fonts(){SendMessageW(sharedHelp,WM_SETFONT,WPARAM(ui::body),TRUE);SendMessageW(pcLabel,WM_SETFONT,WPARAM(ui::section),TRUE);SendMessageW(pcHelp,WM_SETFONT,WPARAM(ui::body),TRUE);for(HWND c:{subtitle,status})SendMessageW(c,WM_SETFONT,WPARAM(c==status?ui::captionFont:ui::body),TRUE);SendMessageW(title,WM_SETFONT,WPARAM(ui::title),TRUE);
 for(HWND c:{folderEdit,aboutText})SendMessageW(c,WM_SETFONT,WPARAM(ui::body),TRUE);SendMessageW(folderLabel,WM_SETFONT,WPARAM(ui::strong),TRUE);SendMessageW(aboutLabel,WM_SETFONT,WPARAM(ui::section),TRUE);
 for(auto c:nav)SendMessageW(c,WM_SETFONT,WPARAM(ui::body),TRUE);job_events::fonts();
 for(auto c:generalLabels)SendMessageW(c,WM_SETFONT,WPARAM(ui::section),TRUE);for(auto c:generalHelp)SendMessageW(c,WM_SETFONT,WPARAM(ui::body),TRUE);SendMessageW(desktopHelp,WM_SETFONT,WPARAM(ui::body),TRUE);SendMessageW(desktopExtraLabel,WM_SETFONT,WPARAM(ui::strong),TRUE);for(auto c:desktopFields)SendMessageW(c,WM_SETFONT,WPARAM(ui::body),TRUE);for(auto c:cleanerFields)SendMessageW(c,WM_SETFONT,WPARAM(ui::body),TRUE);for(auto c:{prefsIcons,prefsUpdates,prefsPriority,prefsPrompt,prefsDesktop})SendMessageW(c,WM_SETFONT,WPARAM(ui::body),TRUE);SendMessageW(generalStatus,WM_SETFONT,WPARAM(ui::captionFont),TRUE);
}
LRESULT CALLBACK inertEditClipboard(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR){
 if(!io.real){if(m==WM_COPY||m==WM_CUT||m==WM_PASTE)return 0;
 if(m==WM_KEYDOWN&&(((GetKeyState(VK_CONTROL)&0x8000)&&(a=='C'||a=='X'||a=='V'||a==VK_INSERT))||((GetKeyState(VK_SHIFT)&0x8000)&&(a==VK_INSERT||a==VK_DELETE))))return 0;}
 if(m==WM_NCDESTROY)RemoveWindowSubclass(w,inertEditClipboard,92);return DefSubclassProc(w,m,a,b);
}
std::wstring windowsLine(){auto value=[](const wchar_t* name){wchar_t b[256]{};DWORD n=sizeof(b);return RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",name,RRF_RT_REG_SZ,nullptr,b,&n)==ERROR_SUCCESS?std::wstring(b):std::wstring();};
 auto product=value(L"ProductName");const auto build=value(L"CurrentBuild"),display=value(L"DisplayVersion");if(_wtoi(build.c_str())>=22000&&product.rfind(L"Windows 10",0)==0)product.replace(8,2,L"11"); // Windows 11 still reports "Windows 10" here
 return L"Windows: "+(product.empty()?std::wstring(L"unknown"):product)+(display.empty()?L"":L" "+display)+(build.empty()?L"":L" (build "+build+L")");}
void create(HWND w){window=w;ui::init(w);ui::surface(w);title=ui::text(w,L"WayLog",1,ui::title);subtitle=ui::text(w,L"Windows errors and warnings from the last 7 days.",2);ui::secondary(subtitle);for(HWND c:{title,subtitle})SetPropW(c,L"WaymarkCanvas",(HANDLE)1);
 job_events::create(w);job_events::clipboard=toClipboard;job_events::relayout=[]{if(page==LogPage)layout();};const wchar_t*names[]={L"WayLog",L"Preferences",L"About"};for(int i=0;i<3;++i){nav[i]=ui::button(w,names[i],NavFirst+i,i==0);SetPropW(nav[i],L"WaymarkNav",(HANDLE)1);ShowWindow(nav[i],SW_HIDE);}
 createPreferences(w);
 // The folder is shown read-only and saved as soon as it is chosen or cleared, like every other preference (one save model).
 folderLabel=ui::text(w,L"Report folder",0,ui::strong);folderEdit=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL|ES_READONLY,0,0,1,1,w,(HMENU)FolderEdit,nullptr,nullptr);ui::field(folderEdit);
 const wchar_t*prefActions[]={L"Choose folder...",L"Clear folder",L"Third-party notices"};for(int i=0;i<3;++i)prefButtons[i]=ui::button(w,prefActions[i],FolderBrowse+i,i==0);prefButtons[3]=ui::button(w,L"Copy details",CopyDetails);
#if defined(_M_ARM64)
 const wchar_t* architecture=L"64-bit (ARM64)";
#elif defined(_WIN64)
 const wchar_t* architecture=L"64-bit (x64)";
#else
 const wchar_t* architecture=L"32-bit (x86)";
#endif
 aboutLabel=ui::text(w,L"About Waymark",0,ui::section);const std::wstring about=L"Version: Waymark " WAYMARK_VERSION_TEXT L", "+std::wstring(architecture)+L"\r\n"+windowsLine()+L"\r\nLocation: "+moduleDir()+L"\r\n\r\nTechnician toolkit for PC, laptop and system repair, in Windows and Waymark PE."; /* one labelled fact per line */aboutText=CreateWindowExW(0,L"EDIT",about.c_str(),WS_CHILD|WS_TABSTOP|ES_READONLY|ES_MULTILINE|ES_AUTOVSCROLL,0,0,1,1,w,(HMENU)AboutText,nullptr,nullptr);ui::plain(aboutText);ui::autoScroll(aboutText);
 status=ui::text(w,L"",StatusId,ui::captionFont);ui::secondary(status);fonts();
 for(HWND c:{folderEdit,aboutText})SetWindowSubclass(c,inertEditClipboard,92,0);
}
void revealControl(HWND c){if(!c||page==AboutPage)return;RECT r{},client{};GetWindowRect(c,&r);MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&r),2);GetClientRect(window,&client);int delta=0;if(r.top<ui::d(8))delta=MulDiv(r.top-ui::d(8),96,int(ui::dpi));else if(r.bottom>client.bottom-ui::d(8))delta=MulDiv(r.bottom-client.bottom+ui::d(8),96,int(ui::dpi));if(delta){scroll+=delta;layout();}}
bool sessionReasonNeedsClear=false,sessionReasonRegistered=false;
bool sessionEndBlocked() noexcept{return preferencesDirty||metadataDirty||metadataUnverified||preferencesBusy||eventsSaving;}
void clearSessionReason(HWND w) noexcept{
 if(!sessionReasonNeedsClear)return;
 try{if(io.clearSessionEndBlock&&io.clearSessionEndBlock(w)){sessionReasonNeedsClear=false;sessionReasonRegistered=false;}}catch(...){/* Keep cleanup pending; a later cancelled/clean query or destroy can retry. */}
}
LRESULT queryEndSession(HWND w) noexcept{
 if(!sessionEndBlocked()){clearSessionReason(w);return TRUE;}
 if(!sessionReasonRegistered&&io.blockSessionEnd){sessionReasonNeedsClear=true;
  try{sessionReasonRegistered=io.blockSessionEnd(w,L"Waymark has unsaved edits or settings still being saved.");}catch(...){sessionReasonRegistered=false;}}
 // The reason API is explanatory. Failure cannot turn unsaved work into clean
 // work. No saving, waiting, dialogs or cancellation occurs during this query.
 return FALSE;
}
void endSession(HWND w,bool ending) noexcept{
 clearSessionReason(w);
 if(!ending){if(sessionEnding){sessionEnding=false;armPolling();}return;}
 sessionEnding=true;KillTimer(w,17);
 // Do not start writes. Windows may force exit; this guard cannot guarantee data preservation during a forced shutdown.
}
void requestClose(){
 if(preferencesBusy||eventsSaving){closePending=true;armPolling();return;}
 if(preferencesDirty){const int choice=preferenceHooks.closeChoice?preferenceHooks.closeChoice():IDCANCEL;if(choice==IDYES){if(savePreferences()){closePending=true;}else closePending=false;return;}if(choice!=IDNO){closePending=false;return;}preferencesToControls(preferencesSnapshot.config);preferencesDirty=false;preferencesSay(preferencesReady?L"Unsaved preference edits discarded.":L"Unsaved preference edits discarded. Reload saved before editing.");}
 if(metadataDirty){const int choice=io.closeMetadata?io.closeMetadata():IDCANCEL;if(choice==IDYES){if(!savePrefs()){closePending=false;return;}}else if(choice==IDNO){const bool uncertain=metadataUnverified;discardMetadataDraft();sayFor(PrefsView,uncertain?L"Edits discarded. Earlier shared-setting writes were not rolled back; saved values may have changed. Open Preferences again to refresh.":L"Report folder edit discarded. Open Preferences again to refresh saved values.");}else{closePending=false;return;}}
 closePending=false;DestroyWindow(window);
}
LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){if(LRESULT painted=0;ui::paintSurface(w,m,painted))return painted;
 switch(m){case WM_CREATE:create(w);return 0;
 case WM_SIZE:if(window)layout();return 0;
 case WM_QUERYENDSESSION:return queryEndSession(w);
 case WM_ENDSESSION:endSession(w,a!=FALSE);return 0;
 case WM_TIMER:if(a==18){const int before=scroll;scrollTo(ui::glideStep(scroll,glideTarget));if(scroll==glideTarget||scroll==before){KillTimer(w,18);gliding=false;}return 0;}if(sessionEnding)return 0;if(a==17){job_events::poll([](const std::wstring& s){sayFor(EventsView,s);});pollPreferences();pollEventSave();if(!sessionEndBlocked())clearSessionReason(w);if(closePending&&!preferencesBusy&&!eventsSaving)requestClose();
   if(IsWindow(w)&&!job_events::busy&&!preferencesBusy&&!eventsSaving&&!closePending)KillTimer(w,17);}return 0;
 case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(b)->ptMinTrackSize={ui::d(720),ui::d(480)};return 0;
 case WM_DPICHANGED:{ui::init(w,HIWORD(a));windowIcon();fonts();job_events::groupIcons();ui::symbolSize(ui::brandControl,40);auto r=reinterpret_cast<RECT*>(b);SetWindowPos(w,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);layout();return 0;}
 case WM_SETTINGCHANGE:case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:if(m==WM_SETTINGCHANGE&&!ui::settingsChanged(a,b))return 0;ui::init(w,ui::dpi);windowIcon();fonts();layout();RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);return 0;
 case WM_VSCROLL:{SCROLLINFO si{sizeof(si),SIF_ALL};GetScrollInfo(w,SB_VERT,&si);int next=scroll;switch(LOWORD(a)){case SB_LINEUP:next-=28;break;case SB_LINEDOWN:next+=28;break;case SB_PAGEUP:next-=int(si.nPage);break;case SB_PAGEDOWN:next+=int(si.nPage);break;case SB_THUMBTRACK:next=si.nTrackPos;break;case SB_TOP:next=0;break;case SB_BOTTOM:next=content;break;}KillTimer(w,18);gliding=false;scrollTo(next);return 0;}
 case WM_MOUSEWHEEL:{if(page==LogPage&&content<=viewH)return ui::forwardWheel(!job_events::listVisible()?job_events::detail:job_events::browsing?job_events::list:job_events::findingsList,m,a,b);
 UINT lines=3;SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);RECT r{};GetClientRect(w,&r);glideTarget=std::clamp((gliding?glideTarget:scroll)-wheel.distance(GET_WHEEL_DELTA_WPARAM(a),lines,MulDiv(r.bottom,96,int(ui::dpi))),0,std::max(0,content-viewH));if(GET_WHEEL_DELTA_WPARAM(a)%WHEEL_DELTA==0&&ui::glideOn()){gliding=true;SetTimer(w,18,15,nullptr);}else scrollTo(glideTarget);return 0;}
 case WM_CTLCOLORLISTBOX:case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
 case WM_DRAWITEM:if(auto p=reinterpret_cast<DRAWITEMSTRUCT*>(b);p->hwndItem==prefsFooter||p->hwndItem==generalStatus){const bool bar=p->hwndItem==prefsFooter;ui::buffered(p,[bar](DRAWITEMSTRUCT*d){RECT r=d->rcItem;HBRUSH back=CreateSolidBrush(ui::highContrast?GetSysColor(COLOR_WINDOW):bar?ui::ground:ui::white);FillRect(d->hDC,&r,back);DeleteObject(back);if(bar){RECT line{r.left,r.top,r.right,r.top+1};HBRUSH h=CreateSolidBrush(ui::hairline());FillRect(d->hDC,&line,h);DeleteObject(h);return;}wchar_t t[512]{};GetWindowTextW(d->hwndItem,t,512);auto old=SelectObject(d->hDC,ui::captionFont);SetBkMode(d->hDC,TRANSPARENT);SetTextColor(d->hDC,ui::muted);DrawTextW(d->hDC,t,-1,&r,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX);SelectObject(d->hDC,old);});return TRUE;}if(job_events::draw(b))return TRUE;if(ui::drawButton(b))return TRUE;break;
 case WM_NOTIFY:{if(LRESULT drawn=0;job_events::notify(b,drawn))return drawn;if(LRESULT drawn=0;ui::customDraw(b,drawn))return drawn;break;}
 case WM_COMMAND:{const int id=LOWORD(a),event=HIWORD(a);
  if(sessionEnding)return 0;
  if(event==EN_SETFOCUS||event==BN_SETFOCUS||(id==job_events::FindingsList&&event==LBN_SETFOCUS)||(id==PrefsPriority&&event==CBN_SETFOCUS))revealControl(reinterpret_cast<HWND>(b));
  if(id==FolderEdit&&event==EN_CHANGE){if(!metadataUpdating){metadataDirty=metadataUnverified||text(folderEdit)!=metadataBaselineFolder;sayFor(PrefsView,metadataUnverified?L"The previous report folder save was not verified. The saved folder may already have changed; retry Save folder or explicitly discard the edit.":metadataDirty?L"The report folder is not saved yet. Choose the folder again to retry.":L"No unsaved folder edit.");}return 0;}
  if(id==PrefsUpdates&&event==BN_CLICKED){
   const bool enabled=checked(prefsUpdates);
   if(autoSavePreferences&&!home_updates::setAutomatic(enabled)){
    checkControl(prefsUpdates,!enabled);preferencesSay(L"Could not save the automatic update setting. Try again.");
   }else preferencesSay(L"Saved.");
   return 0;
  }
  if((id==PrefsPriority&&event==CBN_SELCHANGE)||((id==PrefsIcons||id==PrefsPrompt||id==PrefsDesktop||(id>=PrefsDesktopFirst&&id<PrefsDesktopFirst+13)||(id>=PrefsCleanerFirst&&id<PrefsCleanerFirst+12))&&event==BN_CLICKED)){preferencesDirty=app_preferences::encode(preferencesFromControls())!=app_preferences::encode(preferencesSnapshot.config);if(preferencesDirty&&autoSavePreferences)savePreferences();return 0;}
  if(id==job_events::Query&&event==EN_CHANGE){
   const auto value=text(job_events::query);
   if(value!=job_events::filter){job_events::filter=value;job_events::rebuild();job_events::fill();job_events::selectFirst();}
   return 0;
  }
  if(event!=BN_CLICKED)return 0;
  if(page==LogPage){
   using namespace job_events;
   if(id==FindingsTab||id==AllTab||id==Reveal){
    scrollTo(0);switchView(id!=FindingsTab,id==Reveal);
    SetFocus(browsing?list:findings.empty()?views[0]:findingsList);return 0;
   }
   if(id==Pane){
    reading=!reading;scrollTo(0);layout();
    SetFocus(reading?pane:browsing?list:findingsList);return 0;
   }
   if(id==Evidence||id==Related){
    evidenceOpen=id==Evidence&&!evidenceOpen;relatedOpen=id==Related&&!relatedOpen;
    showSelection();layout();if(evidenceOpen||relatedOpen)revealControl(detail);return 0;
   }
   if(id==CloseLog){requestClose();return 0;}
  }
  if(id==DesktopMore){desktopOpen=!desktopOpen;SetWindowTextW(desktopMore,desktopOpen?L"Hide options":L"Show options");layout();InvalidateRect(window,nullptr,TRUE);return 0;}
  if(id==SharedRemove&&page==SettingsPage){
   if(!io.real)return 0;
   std::vector<secure_launch::Pin> held;std::wstring image;
   if(!checked_tools::pin(checked_tools::root(),tool_links::path(L"Support",L"WaymarkNetworkRescue.exe"),held,image)){
    say(checked_tools::blocked(L"WayNet"));return 0;
   }
   SHELLEXECUTEINFOW request{sizeof(request)};
   request.hwnd=w;request.fMask=SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
   request.lpVerb=L"open";request.lpFile=image.c_str();request.lpParameters=L"--remove-shared-pack";request.nShow=SW_SHOWNORMAL;
   if(!ShellExecuteExW(&request))say(GetLastError()==ERROR_CANCELLED?L"Removal cancelled.":L"Could not open WayNet to remove the shared pack.");

   return 0;
  }
  if(id==PcRepair||id==PcRemove){wchar_t self[32768]{};const DWORD n=GetModuleFileNameW(nullptr,self,32768);std::wstring dir(self,n);dir.erase(dir.find_last_of(L'\\')+1);
#ifdef _WIN64
   const std::wstring support=dir+L"..\\..\\Support\\X64\\WaymarkSupport.exe";
#else
   const std::wstring support=dir+L"..\\..\\Support\\X86\\WaymarkSupport.exe";
#endif
   if(n&&n<32768&&PackedMaintenance())
    tool_links::open(w,support,id==PcRepair?L"--repair":L"--remove-from-pc",L"Waymark Support"); /* this window stays open: Remove confirms first, then asks for every Waymark window to be closed */
   else preferencesSay(L"Waymark Support could not be started (Windows error "+std::to_wstring(GetLastError())+L").");return 0;}
  if(id==PrefsApply){savePreferences();return 0;}
  if(id==PrefsReload){loadPreferences(true);return 0;}
  if(id==job_events::SystemTab||id==job_events::AppTab){job_events::pick(id==job_events::AppTab);return 0;}
  if(id==job_events::Refresh){job_events::load([](const std::wstring& s){sayFor(EventsView,s);});armPolling();layout();return 0;}
  if(id==job_events::Copy){
   std::size_t count=0;const auto body=job_events::exportText(false,count);
   if(count)sayFor(EventsView,toClipboard(body)?job_events::summaryText+(count>1?L"  Copied "+std::to_wstring(count)+L" events.":std::wstring(L"  Copied.")):L"The events could not be copied. Try again.");
   return 0;
  }
  if(id==job_events::Save||id==job_events::SaveTab){saveEvents(id==job_events::SaveTab);return 0;}
  if(id==job_events::DetailAction){openEventTool(job_events::actionForSelection(),job_events::actionEvent());return 0;}
  if(id==job_events::SearchOnline){job_events::openSearch(w);return 0;}
  if(id>=NavFirst&&id<NavFirst+3){setPage(Page(id-NavFirst));return 0;}
  switch(id){
case FolderBrowse:{std::wstring f;if(pickFolder(f)){SetWindowTextW(folderEdit,f.c_str());savePrefs();}break;}
   case PrefsSave:SetWindowTextW(folderEdit,L"");savePrefs();break; /* Clear folder: tools ask for a folder again */
   case CopyDetails:say(toClipboard(text(aboutText))?L"Details copied.":L"The details could not be copied. Try again.");break;
   case Notices:{if(!io.real)break;const auto p=runtimeRoot()+L"THIRD-PARTY-NOTICES.txt";if(GetFileAttributesW(p.c_str())==INVALID_FILE_ATTRIBUTES||INT_PTR(ShellExecuteW(w,L"open",p.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)say(L"The notices file is not in this Waymark folder.");break;}}
  return 0;}
 case WM_CLOSE:if(sessionEnding)DestroyWindow(w);else requestClose();return 0;
 case WM_DESTROY:clearSessionReason(w);KillTimer(w,17);ui::cleanup();PostQuitMessage(0);return 0;}
 return DefWindowProcW(w,m,a,b);}
Page pageFrom(const wchar_t*line){int n=0;Page p=InvalidPage;if(auto args=CommandLineToArgvW(line,&n)){if(n==1||(n>=2&&wcsncmp(args[1],L"--route-",8)==0))p=LogPage;else if(n==3&&!_wcsicmp(args[1],L"--page")){p=!_wcsicmp(args[2],L"log")?LogPage:!_wcsicmp(args[2],L"preferences")?SettingsPage:!_wcsicmp(args[2],L"about")?AboutPage:InvalidPage;}LocalFree(args);}return p;}
}
#ifndef WAYMARK_JOB_TEST
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show){const auto page=job::pageFrom(GetCommandLineW());if(page==job::InvalidPage){ui::notify(nullptr,L"Waymark",L"Unknown or incomplete page.",L"Use --page log, preferences or about.",TD_ERROR_ICON);return ERROR_INVALID_PARAMETER;}job::enableProduction();job_events::enableProduction();job_events::programFilter=tool_links::route(tool_links::Kind::Program);ui::awareness();CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);INITCOMMONCONTROLSEX c{sizeof(c),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES};InitCommonControlsEx(&c);
 WNDCLASSW wc{};wc.hInstance=instance;wc.lpfnWndProc=job::proc;wc.lpszClassName=L"WaymarkJob";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hbrBackground=HBRUSH(COLOR_WINDOW+1);wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));if(!RegisterClassW(&wc))return 1;
 HWND w=CreateWindowExW(WS_EX_COMPOSITED,wc.lpszClassName,L"Waymark - WayLog",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN|WS_VSCROLL,CW_USEDEFAULT,CW_USEDEFAULT,1000,780,nullptr,nullptr,instance,nullptr);if(!w)return 1;ui::initialSize(w,1000,780);job::setPage(page);ShowWindow(w,show);
 MSG m{};while(GetMessageW(&m,nullptr,0,0)>0){if(!IsDialogMessageW(w,&m)){TranslateMessage(&m);DispatchMessageW(&m);}}CoUninitialize();return int(m.wParam);}
#endif
