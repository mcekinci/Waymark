// Actual hidden controls; all preferences IO is in memory.
#include "bench_state_fixture.hpp"
#define WAYMARK_JOB_TEST
#include "../src/waymark_job.cpp"
#include <cassert>
#include <cstdio>
#include <atomic>
using namespace job;
static void finishPreferences(){assert(preferencesBusy);preferenceWork.wait();SendMessageW(window,WM_TIMER,17,0);assert(!preferencesBusy);}
static void click(HWND c,int id){SendMessageW(window,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),LPARAM(c));}
static bool tidy(bool allowVerticalClip=false){RECT client{};GetClientRect(window,&client);std::vector<RECT> seen;for(HWND c=GetWindow(window,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT)){if(!(GetWindowLongW(c,GWL_STYLE)&WS_VISIBLE)||pinnedPrefs(c))continue;RECT r{};GetWindowRect(c,&r);MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&r),2);if(c==prefsPriority){COMBOBOXINFO info{sizeof(info)};GetComboBoxInfo(c,&info);r.bottom=r.top+info.rcButton.bottom-info.rcButton.top+2;}if(r.left<0||r.right>client.right+1||(!allowVerticalClip&&r.top<0&&r.bottom>0))return false;for(const auto& prior:seen){RECT overlap{};if(IntersectRect(&overlap,&r,&prior))return false;}seen.push_back(r);}return true;}
static HWND reopen(){HWND h=CreateWindowW(L"WaymarkPreferencesTest",L"",WS_OVERLAPPEDWINDOW|WS_VSCROLL,0,0,1000,780,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);assert(h&&window==h);return h;} // Closing now really closes the window; later checks use a fresh one
static void reviewMetadataNavigation(){
 const auto folder=io.folder;io.folder=[](){return std::wstring(L"C:\\saved-fixture");};setPage(SettingsPage);SetWindowTextW(folderEdit,L"C:\\unsaved-fixture");setPage(AboutPage);setPage(SettingsPage);assert(text(folderEdit)==L"C:\\unsaved-fixture");SetWindowTextW(folderEdit,L"C:\\saved-fixture");io.folder=folder;
}
static void reviewAboutClipboard(){
 setPage(AboutPage);DWORD_PTR reference=0;assert(GetWindowSubclass(aboutText,inertEditClipboard,92,&reference)&&"About EDIT must share the inert clipboard boundary before dispatch");const auto before=fixture::clipboard;SendMessageW(aboutText,EM_SETSEL,0,-1);SendMessageW(aboutText,WM_COPY,0,0);assert(fixture::clipboard==before);
}
int main(int argc,char** argv){
 SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);app_preferences::Snapshot stored;std::atomic<unsigned> writes{0},applies{0};DWORD loadError=0,saveError=0,applyError=0;auto writeState=app_preferences::WriteState::Unchanged;bool discard=true;app_preferences::ProcessPriority applied=app_preferences::ProcessPriority::Normal;
 preferenceHooks.load=[&](app_preferences::Snapshot& out){if(loadError)return loadError;out=stored;return DWORD(0);};
 preferenceHooks.save=[&](const app_preferences::Snapshot& expected,const app_preferences::Config& proposed,app_preferences::Snapshot& out){++writes;if(expected.exists!=stored.exists||expected.rawBytes!=stored.rawBytes)return app_preferences::SaveResult{ERROR_REVISION_MISMATCH,app_preferences::WriteState::NotAttempted};if(!saveError||writeState==app_preferences::WriteState::Committed){stored.config=proposed;stored.exists=true;stored.rawBytes=app_preferences::encode(proposed);}if(saveError)return app_preferences::SaveResult{saveError,writeState};out=stored;return app_preferences::SaveResult{0,app_preferences::WriteState::Committed};};
 preferenceHooks.priority=[&](app_preferences::ProcessPriority p){++applies;applied=p;return applyError;};preferenceHooks.confirm=[&](const std::wstring&){return discard;};preferenceHooks.closeChoice=[](){return IDCANCEL;};
 ui::awareness();INITCOMMONCONTROLSEX c{sizeof(c),ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&c);WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=proc;wc.lpszClassName=L"WaymarkPreferencesTest";assert(RegisterClassW(&wc));HWND w=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW|WS_VSCROLL,0,0,1000,780,nullptr,nullptr,wc.hInstance,nullptr);assert(w&&preferencesReady&&!preferencesDirty&&!stored.exists&&!writes);
 if(argc>1){if(!strcmp(argv[1],"review-metadata"))reviewMetadataNavigation();else if(!strcmp(argv[1],"review-about"))reviewAboutClipboard();else assert(false);DestroyWindow(w);return 0;}
 assert(text(prefsIcons)==L"Larger Home icons"&&SendMessageW(prefsPriority,CB_GETCOUNT,0,0)==3&&preferencesFromControls().selectedCleanerLocationIDs==0xb7f);
 setPage(SettingsPage);
 assert(text(prefsUpdates)==L"Check for updates automatically"&&checked(prefsUpdates)&&IsWindowEnabled(prefsUpdates));
 assert(SendMessageW(prefsUpdates,BM_GETCHECK,0,0)==BST_CHECKED);
 assert(IsWindowEnabled(prefsDesktop)&&_countof(desktopFields)==13&&!IsWindowEnabled(prefsPrompt));assert(text(desktopHelp).find(L"choose Desktop Information")!=std::wstring::npos&&text(generalHelp[2]).find(L"Confirmation remains required")!=std::wstring::npos);for(auto field:desktopFields)assert(IsWindowEnabled(field));
 const std::uint32_t masks[]={2,256,512,1024,1,4096,64,32,2048,4,8,16,128};std::uint32_t all=0;for(unsigned i=0;i<_countof(masks);++i){assert(desktopOptions[i].mask==masks[i]&&!(all&masks[i]));all|=masks[i];}assert(all==0x1fff);
 for(std::uint32_t old=0;old<=255;++old){auto config=stored.config;config.desktopFields=old;preferencesSnapshot.config=config;preferencesToControls(config);assert(preferencesFromControls().desktopFields==old);}preferencesSnapshot=stored;preferencesToControls(stored.config);
 for(unsigned i=0;i<_countof(desktopOptions);++i){const bool before=checked(desktopFields[i]);checkControl(desktopFields[i],!before);click(desktopFields[i],PrefsDesktopFirst+int(i));assert(preferencesDirty&&preferencesFromControls().desktopFields==(stored.config.desktopFields^desktopOptions[i].mask));checkControl(desktopFields[i],before);click(desktopFields[i],PrefsDesktopFirst+int(i));assert(!preferencesDirty);}assert(!writes);
 checkControl(prefsDesktop,true);for(auto field:desktopFields)checkControl(field,false);assert(preferencesFromControls().desktopOnStartup&&preferencesFromControls().desktopFields==0&&!savePreferences()&&!writes);checkControl(prefsDesktop,false);assert(app_preferences::valid(preferencesFromControls()));checkControl(prefsDesktop,true);for(unsigned i=0;i<_countof(desktopOptions);++i)if(desktopOptions[i].mask==app_preferences::CPU)checkControl(desktopFields[i],true);
 const auto cleanerBefore=stored.config.selectedCleanerLocationIDs; // WayClean owns its ticks since 0.9.2: Preferences never writes them
 checkControl(prefsIcons,true);checkControl(prefsPrompt,false);for(auto field:cleanerFields)checkControl(field,false);checkControl(cleanerFields[0],true);SendMessageW(prefsPriority,CB_SETCURSEL,2,0);click(prefsIcons,PrefsIcons);assert(preferencesDirty);
 assert(savePreferences()&&preferencesBusy&&!IsWindowEnabled(generalSave));finishPreferences();assert(writes==1&&applies==1&&applied==app_preferences::ProcessPriority::High&&stored.config.largeWorkspaceIcons&&stored.config.promptBeforeEndingNoncritical&&stored.config.desktopOnStartup&&stored.config.desktopFields==app_preferences::CPU&&stored.config.selectedCleanerLocationIDs==cleanerBefore&&!preferencesDirty);
 // A denied apply is distinct from successful persistence.
 applyError=ERROR_ACCESS_DENIED;assert(savePreferences());finishPreferences();assert(preferenceMessage.find(L"Preferences saved.")==0&&preferenceMessage.find(L"could not be applied")!=std::wstring::npos&&!preferencesDirty);applyError=0;
 // All field generations survive unrelated saves; the disabled process choice remains typed.
 stored.config.desktopOnStartup=true;stored.config.desktopFields=app_preferences::Network|app_preferences::User|app_preferences::ServicePack|app_preferences::Workgroup|app_preferences::Storage|app_preferences::ModelSerial;stored.config.promptBeforeEndingNoncritical=false;stored.rawBytes=app_preferences::encode(stored.config);loadPreferences(true);checkControl(prefsPrompt,true);assert(preferencesFromControls().desktopOnStartup&&preferencesFromControls().desktopFields==(app_preferences::Network|app_preferences::User|app_preferences::ServicePack|app_preferences::Workgroup|app_preferences::Storage|app_preferences::ModelSerial)&&!preferencesFromControls().promptBeforeEndingNoncritical);
 // No false success, lost draft or apply on a denied write; explicit retry remains possible.
 checkControl(prefsIcons,false);click(prefsIcons,PrefsIcons);saveError=ERROR_ACCESS_DENIED;const auto beforeApply=applies.load();assert(savePreferences());finishPreferences();assert(preferencesReady&&preferencesDirty&&!checked(prefsIcons)&&stored.config.largeWorkspaceIcons&&applies==beforeApply&&preferenceMessage.find(L"not fully saved")!=std::wstring::npos);saveError=0;assert(savePreferences());finishPreferences();assert(!stored.config.largeWorkspaceIcons&&!preferencesDirty);
 // Postwrite durability failure cannot apply/claim success; reload is required and cancel preserves draft.
 checkControl(prefsIcons,true);click(prefsIcons,PrefsIcons);saveError=ERROR_WRITE_FAULT;writeState=app_preferences::WriteState::Committed;assert(savePreferences());finishPreferences();assert(!preferencesReady&&preferencesDirty&&checked(prefsIcons)&&stored.config.largeWorkspaceIcons);assert(!savePreferences());discard=false;loadPreferences(true);assert(!preferencesReady&&preferencesDirty);discard=true;saveError=0;loadPreferences(true);assert(preferencesReady&&!preferencesDirty&&checked(prefsIcons));
 // A separate writer forces an explicit reload rather than a blind overwrite.
 stored.config.logAutosave=false;stored.rawBytes=app_preferences::encode(stored.config);checkControl(prefsIcons,false);click(prefsIcons,PrefsIcons);assert(savePreferences());finishPreferences();assert(!preferencesReady&&preferencesDirty&&!checked(prefsIcons));loadPreferences(true);assert(preferencesReady&&!preferencesDirty&&checked(prefsIcons));
 loadError=ERROR_INVALID_DATA;const auto prior=preferencesSnapshot.rawBytes;loadPreferences();assert(!preferencesReady&&preferencesSnapshot.rawBytes==prior&&checked(prefsIcons));loadError=0;loadPreferences();assert(preferencesReady);
 // A completing General save does not overwrite a newer metadata failure.
 auto realWriter=preferenceHooks.save;std::promise<void> release;auto gate=release.get_future().share();preferenceHooks.save=[realWriter,gate](const app_preferences::Snapshot& expected,const app_preferences::Config& proposed,app_preferences::Snapshot& out){gate.wait();return realWriter(expected,proposed,out);};setPage(SettingsPage);assert(savePreferences());io.attributes=[](const std::wstring&){return DWORD(INVALID_FILE_ATTRIBUTES);};SetWindowTextW(folderEdit,L"X:\\missing-fixture");savePrefs();const auto metadataFailure=text(status);release.set_value();finishPreferences();assert(text(status)==metadataFailure);preferenceHooks.save=realWriter;
 // Exceptions and failed close-Save remain inside owned worker boundaries.
 auto goodWriter=preferenceHooks.save;preferenceHooks.save=[](const app_preferences::Snapshot&,const app_preferences::Config&,app_preferences::Snapshot&)->app_preferences::SaveResult{throw 42;};checkControl(prefsIcons,!checked(prefsIcons));click(prefsIcons,PrefsIcons);assert(savePreferences());finishPreferences();assert(!preferencesReady&&preferencesDirty&&IsWindow(w));preferenceHooks.save=goodWriter;loadPreferences(true);
 checkControl(prefsIcons,!checked(prefsIcons));click(prefsIcons,PrefsIcons);saveError=ERROR_ACCESS_DENIED;writeState=app_preferences::WriteState::Unchanged;preferenceHooks.closeChoice=[](){return IDYES;};requestClose();assert(preferencesBusy&&closePending);finishPreferences();assert(IsWindow(w)&&!closePending&&preferencesDirty);saveError=0;preferenceHooks.closeChoice=[](){return IDCANCEL;};requestClose();assert(IsWindow(w));loadPreferences(true);
 std::promise<PreferenceCompletion> brokenPreference;preferenceWork=brokenPreference.get_future();brokenPreference.set_exception(std::make_exception_ptr(42));preferencesBusy=true;pollPreferences();assert(!preferencesBusy&&!preferencesReady);loadPreferences();
 // Review regressions also run in the default official target, without a clipboard action leak.
 discardMetadataDraft();reviewMetadataNavigation();reviewAboutClipboard();
 std::wstring sharedFolder=L"C:\\base-fixture";bool denyFolder=false,changeThenFail=false;unsigned metadataQuestions=0,generalQuestions=0,folderWrites=0;int metadataChoice=IDCANCEL;
 io.folder=[&](){return sharedFolder;};io.attributes=[](const std::wstring&){return DWORD(FILE_ATTRIBUTE_DIRECTORY);};io.saveFolder=[&](const std::wstring& value){++folderWrites;if(denyFolder)return bench_log::FolderSave::Unchanged;sharedFolder=value;return changeThenFail?bench_log::FolderSave::Unverified:bench_log::FolderSave::Saved;};io.closeMetadata=[&](){++metadataQuestions;return metadataChoice;};setPage(SettingsPage);SetWindowTextW(folderEdit,L"C:\\next-fixture");assert(metadataDirty);
 requestClose();assert(IsWindow(w)&&metadataDirty&&!folderWrites&&metadataQuestions==1);
 metadataChoice=IDNO;requestClose();assert(!IsWindow(w)&&!metadataDirty&&!folderWrites);w=reopen();setPage(SettingsPage);assert(text(folderEdit)==L"C:\\base-fixture");
 SetWindowTextW(folderEdit,L"C:\\next-fixture");metadataChoice=IDYES;denyFolder=true;requestClose();assert(IsWindow(w)&&metadataDirty&&!closePending&&sharedFolder==L"C:\\base-fixture"&&folderWrites==3&&text(status).find(L"not fully saved")!=std::wstring::npos);setPage(LogPage);setPage(SettingsPage);assert(text(folderEdit)==L"C:\\next-fixture");denyFolder=false;requestClose();assert(!IsWindow(w)&&!metadataDirty&&sharedFolder==L"C:\\next-fixture"&&folderWrites==4);w=reopen();
 // General discard and metadata Cancel are separate, and neither draft is resurrected.
 checkControl(prefsIcons,!checked(prefsIcons));click(prefsIcons,PrefsIcons);SetWindowTextW(folderEdit,L"C:\\third-draft");preferenceHooks.closeChoice=[&](){++generalQuestions;return IDNO;};metadataChoice=IDCANCEL;requestClose();assert(IsWindow(w)&&!preferencesDirty&&metadataDirty&&generalQuestions==1&&text(folderEdit)==L"C:\\third-draft");metadataChoice=IDNO;requestClose();assert(!IsWindow(w)&&!metadataDirty&&generalQuestions==1);w=reopen();setPage(SettingsPage);assert(text(folderEdit)==L"C:\\next-fixture");preferenceHooks.closeChoice=[](){return IDCANCEL;};
 // A false return can follow a host mutation. Editing back must not erase that uncertainty.
 setPage(SettingsPage);const auto originalFolder=text(folderEdit);changeThenFail=true;SetWindowTextW(folderEdit,L"C:\\changed-before-failure");assert(!savePrefs()&&sharedFolder==L"C:\\changed-before-failure");SetWindowTextW(folderEdit,originalFolder.c_str());assert(metadataDirty&&text(status).find(L"not verified")!=std::wstring::npos);metadataChoice=IDCANCEL;const auto questionsBefore=metadataQuestions;requestClose();assert(IsWindow(w)&&metadataDirty&&metadataQuestions==questionsBefore+1);
 checkControl(prefsIcons,!checked(prefsIcons));click(prefsIcons,PrefsIcons);assert(savePreferences());finishPreferences();assert(metadataDirty&&sharedFolder==L"C:\\changed-before-failure");changeThenFail=false;assert(savePrefs()&&!metadataDirty&&sharedFolder==originalFolder);
 // Explicit discard acknowledges uncertainty; it must not pretend to undo the mutation.
 changeThenFail=true;SetWindowTextW(folderEdit,L"C:\\uncertain");assert(!savePrefs());metadataChoice=IDNO;requestClose();assert(!IsWindow(w)&&!metadataDirty&&sharedFolder==L"C:\\uncertain"&&viewMessages[PrefsView].find(L"not rolled back")!=std::wstring::npos);w=reopen();setPage(SettingsPage);setPage(AboutPage);setPage(SettingsPage);assert(text(folderEdit)==L"C:\\uncertain"&&!metadataDirty);changeThenFail=false;
 assert(stored.config.desktopOnStartup&&stored.config.desktopFields==(app_preferences::Network|app_preferences::User|app_preferences::ServicePack|app_preferences::Workgroup|app_preferences::Storage|app_preferences::ModelSerial)&&!stored.config.promptBeforeEndingNoncritical&&IsWindowEnabled(prefsDesktop)&&!IsWindowEnabled(prefsPrompt));
 const auto retryWriter=preferenceHooks.save;
 autoSavePreferences=true;
 unsigned retries=0;
 preferenceHooks.save=[&](const app_preferences::Snapshot& expected,const app_preferences::Config& proposed,app_preferences::Snapshot& out){
  if(++retries<3)return app_preferences::SaveResult{ERROR_WRITE_FAULT,app_preferences::WriteState::Unchanged};
  return retryWriter(expected,proposed,out);
 };
 checkControl(prefsIcons,!checked(prefsIcons));click(prefsIcons,PrefsIcons);finishPreferences();
 assert(retries==3&&preferencesReady&&!preferencesDirty&&preferenceMessage==L"Saved.");
 for(const auto state:{app_preferences::WriteState::Unchanged,app_preferences::WriteState::Unknown,app_preferences::WriteState::NotAttempted}){
  retries=0;
  preferenceHooks.save=[&,state](const auto&,const auto&,auto&){
   ++retries;return app_preferences::SaveResult{state==app_preferences::WriteState::NotAttempted?DWORD(ERROR_REVISION_MISMATCH):DWORD(ERROR_WRITE_FAULT),state};
  };
  checkControl(prefsIcons,!checked(prefsIcons));click(prefsIcons,PrefsIcons);finishPreferences();
  if(state==app_preferences::WriteState::Unchanged)assert(retries==3&&preferencesDirty&&preferenceMessage.find(L"after 3 attempts")!=std::wstring::npos);
  else assert(retries==1&&!preferencesDirty&&preferencesReady&&preferenceMessage.find(L"reloaded")!=std::wstring::npos);
  loadPreferences();
 }
 preferenceHooks.save=retryWriter;autoSavePreferences=false;
 // General feedback consumes its measured height and expands for a wrapped failure.
 setPage(SettingsPage);preferencesSay(L"Saved.");RECT shortStatus{};GetWindowRect(generalStatus,&shortStatus);assert(shortStatus.bottom-shortStatus.top<ui::d(64));preferencesSay(L"Preferences were not fully saved. Saved values may have changed. Your edits remain available. Reload saved before retrying. The current preferences and shared metadata need separate verification before closing this workspace.");RECT longStatus{};GetWindowRect(generalStatus,&longStatus);assert(longStatus.bottom-longStatus.top>shortStatus.bottom-shortStatus.top&&tidy());
 // DPI/keyboard layout: all retained controls stay separate and lower settings scroll into view.
 for(UINT dpi:{96u,144u,192u})for(int width:{720,1000}){RECT bounds{0,0,MulDiv(width,int(dpi),96),MulDiv(650,int(dpi),96)};SendMessageW(w,WM_DPICHANGED,MAKEWPARAM(dpi,dpi),LPARAM(&bounds));setPage(SettingsPage);assert(tidy());revealControl(folderEdit);RECT field{},client{};GetWindowRect(folderEdit,&field);MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&field),2);GetClientRect(w,&client);assert(field.top>=0&&field.bottom<=client.bottom&&tidy(true));setPage(LogPage);assert(tidy());}
 SendMessageW(w,WM_THEMECHANGED,0,0);assert(tidy());DestroyWindow(w);puts("PASS native Preferences typed controls, verified async persistence/failures, scoped metadata and DPI/keyboard layout");
}








