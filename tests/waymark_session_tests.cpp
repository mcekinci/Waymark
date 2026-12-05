// Synthetic session messages only. No actual signout/shutdown or host settings.
#include "bench_state_fixture.hpp"
#define WAYMARK_JOB_TEST
#include "../src/waymark_job.cpp"
#include <cstdio>
using namespace job;
static int failures=0;
#define CHECK(x) do{if(!(x)){std::printf("FAIL line %d: %s\n",__LINE__,#x);++failures;}}while(false)
static LRESULT query(){return SendMessageW(window,WM_QUERYENDSESSION,0,ENDSESSION_LOGOFF);}
int main(){
 SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
 ui::awareness();INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);
 WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=proc;wc.lpszClassName=L"WaymarkSessionFixture";
 CHECK(RegisterClassW(&wc)!=0);HWND w=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW|WS_VSCROLL,0,0,1000,780,nullptr,nullptr,wc.hInstance,nullptr);CHECK(w!=nullptr);if(!w)return 2;KillTimer(w,17);
 CHECK(!io.real&&!io.blockSessionEnd&&!io.clearSessionEndBlock);
 CHECK(query()==TRUE);
 preferencesDirty=true;CHECK(query()==FALSE);preferencesDirty=false;
 metadataDirty=true;CHECK(query()==FALSE);metadataDirty=false;
 metadataUnverified=true;CHECK(query()==FALSE);metadataUnverified=false;
 preferencesBusy=true;CHECK(query()==FALSE);preferencesBusy=false;
 CHECK(query()==TRUE);
 unsigned creates=0,clears=0,writes=0,dialogs=0;int createFailure=0,clearFailure=0;const DWORD uiThread=GetCurrentThreadId();
 io.blockSessionEnd=[&](HWND owner,const wchar_t* reason){++creates;CHECK(owner==w&&GetCurrentThreadId()==uiThread);CHECK(reason&&wcslen(reason)>0&&wcslen(reason)<128);if(createFailure==2)throw 7;return createFailure==0;};
 io.clearSessionEndBlock=[&](HWND owner){++clears;CHECK(owner==w&&GetCurrentThreadId()==uiThread);if(clearFailure==2)throw 8;return clearFailure==0;};
 io.saveFolder=[&](const std::wstring&){++writes;return bench_log::FolderSave::Unverified;};
 preferenceHooks.save=[&](const app_preferences::Snapshot&,const app_preferences::Config&,app_preferences::Snapshot&){++writes;return app_preferences::SaveResult{ERROR_ACCESS_DENIED,app_preferences::WriteState::NotAttempted};};
 preferenceHooks.closeChoice=[&](){++dialogs;return IDCANCEL;};io.closeMetadata=preferenceHooks.closeChoice;
 // One block reason for repeated queries; no write or dialog.
 preferencesDirty=true;metadataDirty=true;metadataUnverified=true;
 CHECK(query()==FALSE&&query()==FALSE);CHECK(creates==1&&sessionReasonRegistered&&sessionReasonNeedsClear);CHECK(!writes&&!dialogs);
 SendMessageW(w,WM_ENDSESSION,FALSE,ENDSESSION_LOGOFF);CHECK(clears==1&&!sessionReasonNeedsClear&&!sessionReasonRegistered);CHECK(preferencesDirty&&metadataDirty&&metadataUnverified);
 preferencesDirty=false;metadataDirty=false;metadataUnverified=false;
 // Failed or throwing reason APIs cannot allow unsaved work or escape WndProc.
 metadataUnverified=true;createFailure=1;CHECK(query()==FALSE&&!sessionReasonRegistered&&sessionReasonNeedsClear);clearFailure=1;SendMessageW(w,WM_ENDSESSION,FALSE,0);CHECK(sessionReasonNeedsClear&&metadataUnverified);
 createFailure=2;CHECK(query()==FALSE&&!sessionReasonRegistered);clearFailure=2;SendMessageW(w,WM_ENDSESSION,FALSE,0);CHECK(sessionReasonNeedsClear&&metadataUnverified);createFailure=0;clearFailure=0;SendMessageW(w,WM_ENDSESSION,FALSE,0);CHECK(!sessionReasonNeedsClear&&metadataUnverified);
 metadataUnverified=false;preferencesDirty=true;CHECK(query()==FALSE&&sessionReasonRegistered);preferencesDirty=false;clearFailure=1;CHECK(query()==TRUE&&sessionReasonNeedsClear);clearFailure=0;SendMessageW(w,WM_TIMER,17,0);CHECK(!sessionReasonNeedsClear&&!writes&&!dialogs);
 // Accepted session end requests start no writes: timer, command and close messages after it do nothing.
 SendMessageW(w,WM_ENDSESSION,TRUE,0);CHECK(sessionEnding);
 preferencesDirty=true;metadataDirty=true;metadataUnverified=true;
 SendMessageW(w,WM_TIMER,17,0);SendMessageW(w,WM_COMMAND,MAKEWPARAM(PrefsSave,BN_CLICKED),0);SendMessageW(w,WM_COMMAND,MAKEWPARAM(PrefsApply,BN_CLICKED),0);CHECK(!writes&&!dialogs&&metadataUnverified);
 const auto beforeDestroy=clears;sessionReasonNeedsClear=true;SendMessageW(w,WM_CLOSE,0,0);CHECK(!IsWindow(w)&&clears==beforeDestroy+1&&!sessionReasonNeedsClear&&!writes&&!dialogs);
 std::printf("%s (%d failures)\n",failures?"FAIL":"PASS",failures);return failures?1:0;
}
