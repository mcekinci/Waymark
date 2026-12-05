// Startup, Setup, and uninstaller window fixture. Integration tests isolate the shortcuts and record registry writes.
// The task dialog is replaced by a recorder and "remove from this PC" is only ever answered with Cancel.
// Build: cl /std:c++17 /utf-8 /EHsc /MT /W4 /wd4191 /I tests\fixtures tests\bootstrap_ui_tests.cpp /link /subsystem:console
#define FAST_UI_TEST
#include "../src/fast_bootstrap.cpp"
static void pump();
static int failures=0;static std::wstring shotDir; // --shots <folder>: also save each window as a BMP for a visual check
// Native WM_PRINT avoids stale compositor frames; deselect the bitmap before reading its pixels.
static std::vector<unsigned char> grab(HWND w,int&cx,int&cy){pump();RECT r{};GetWindowRect(w,&r);cx=int(r.right-r.left);cy=int(r.bottom-r.top);HDC screen=GetDC(nullptr),dc=CreateCompatibleDC(screen);HBITMAP bmp=CreateCompatibleBitmap(screen,cx,cy);auto old=SelectObject(dc,bmp);const BOOL printed=PrintWindow(w,dc,0);GdiFlush();SelectObject(dc,old);
 BITMAPINFOHEADER info{sizeof(info),cx,-cy,1,32,BI_RGB};std::vector<unsigned char> px(size_t(cx)*cy*4);const int copied=GetDIBits(screen,bmp,0,cy,px.data(),reinterpret_cast<BITMAPINFO*>(&info),DIB_RGB_COLORS);if(!printed||copied!=cy){++failures;std::printf("FAIL window capture: printed=%d rows=%d/%d\n",printed,copied,cy);}DeleteObject(bmp);DeleteDC(dc);ReleaseDC(nullptr,screen);return px;}
static void shot(HWND w,const wchar_t*name){if(shotDir.empty()||!w)return;int cx=0,cy=0;auto px=grab(w,cx,cy);BITMAPINFOHEADER info{sizeof(info),cx,-cy,1,32,BI_RGB};
 BITMAPFILEHEADER file{0x4d42,DWORD(sizeof(file)+sizeof(info)+px.size()),0,0,DWORD(sizeof(file)+sizeof(info))};FILE*f=nullptr;if(_wfopen_s(&f,(shotDir+L"\\"+name).c_str(),L"wb")||!f)return;fwrite(&file,sizeof(file),1,f);fwrite(&info,sizeof(info),1,f);fwrite(px.data(),1,px.size(),f);fclose(f);}
#define CHECK(c) do{if(!(c)){++failures;std::printf("FAIL line %d: %s\n",__LINE__,#c);}}while(0)
static void pump(){MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message==WM_QUIT)continue;TranslateMessage(&m);DispatchMessageW(&m);}}
static RECT rectIn(HWND parent,HWND c){RECT r{};GetWindowRect(c,&r);MapWindowPoints(nullptr,parent,reinterpret_cast<POINT*>(&r),2);return r;}
static int gap(HWND w,HWND c){RECT k{};GetClientRect(w,&k);return int(k.bottom)-int(rectIn(w,c).bottom);} // space between a button and the window bottom
static std::wstring textOf(HWND c){wchar_t b[512]{};GetWindowTextW(c,b,512);return b;}
static bool hasProgressBar(HWND w){bool found=false;EnumChildWindows(w,[](HWND c,LPARAM p)->BOOL{wchar_t n[64]{};GetClassNameW(c,n,64);if(!_wcsicmp(n,PROGRESS_CLASSW))*reinterpret_cast<bool*>(p)=true;return TRUE;},reinterpret_cast<LPARAM>(&found));return found;}
static void rescale(HWND w,UINT dpi){RECT r{};GetWindowRect(w,&r);const UINT from=ui::dpi;r.right=r.left+MulDiv(r.right-r.left,int(dpi),int(from));r.bottom=r.top+MulDiv(r.bottom-r.top,int(dpi),int(from));SendMessageW(w,WM_DPICHANGED,MAKEWPARAM(dpi,dpi),reinterpret_cast<LPARAM>(&r));pump();}
// The button really paints (PrintWindow of the shown window): caption pixels differ from its fill and, for a secondary button, its edge differs from the fill.
static bool paints(HWND w,HWND c,bool border){ShowWindow(w,SW_SHOWNOACTIVATE);int cx=0,cy=0;auto px=grab(w,cx,cy);RECT win{},r=rectIn(w,c);GetWindowRect(w,&win);POINT o{0,0};ClientToScreen(w,&o);const int ox=o.x-win.left,oy=o.y-win.top;
 auto at=[&](int x,int y){const unsigned char*q=&px[(size_t(y+oy)*cx+size_t(x+ox))*4];return RGB(q[2],q[1],q[0]);};auto differs=[](COLORREF a,COLORREF b){return abs(int(GetRValue(a))-int(GetRValue(b)))+abs(int(GetGValue(a))-int(GetGValue(b)))+abs(int(GetBValue(a))-int(GetBValue(b)))>90;};
 const COLORREF fill=at(r.left+ui::d(10),r.top+ui::d(6));bool text=false,edge=false;for(int y=r.top+ui::d(8);y<r.bottom-ui::d(8)&&!text;++y)for(int x=r.left+ui::d(8);x<r.right-ui::d(8);++x)if(differs(at(x,y),fill)){text=true;break;}
 for(int x=r.left;x<r.left+3;++x)edge|=at(x,(r.top+r.bottom)/2)!=fill;return text&&(!border||edge);}
// ---- task dialog recorder ----
static int calls=0,answer=IDCANCEL,defaultButton=0,common=0;static std::wstring instruction,content;static std::vector<std::wstring> buttons;
static HRESULT WINAPI fakeDialog(const TASKDIALOGCONFIG*c,int*pressed,int*,BOOL*){++calls;defaultButton=c->nDefaultButton;common=int(c->dwCommonButtons);instruction=c->pszMainInstruction?c->pszMainInstruction:L"";content=c->pszContent?c->pszContent:L"";buttons.clear();for(UINT i=0;i<c->cButtons;++i)buttons.push_back(c->pButtons[i].pszButtonText);*pressed=answer;return S_OK;}
static void startupWindow(){
 headless=false;canceled=false;Preparing(true); // created and shown at once
 HWND w=bootui::window;CHECK(w&&IsWindow(w)&&shown);if(!w)return;
 CHECK(textOf(w)==L"Waymark - Startup"&&textOf(bootui::heading)==L"Opening your tools");
 CHECK(!hasProgressBar(w)&&bootui::view&&IsWindow(bootui::view)); // the shared progress card, not a stock bar
 {HDC dc=GetDC(w);const LRESULT brush=SendMessageW(w,WM_CTLCOLORSTATIC,reinterpret_cast<WPARAM>(dc),reinterpret_cast<LPARAM>(bootui::heading));CHECK(GetTextColor(dc)==ui::ink&&brush==reinterpret_cast<LRESULT>(ui::canvas));ReleaseDC(w,dc);} // suite ink on the suite ground
 Text(L"Preparing core tools for this computer...");CHECK(bootui::job.title==L"Preparing core tools for this computer..."&&textOf(bootui::view).find(L"Preparing core tools")!=std::wstring::npos);
 State s{L"C:\\fixture"};s.total=1000;Advance(s,250);CHECK(bootui::job.permille==250&&textOf(bootui::view).empty()==false);
 Advance(s,300);shot(w,L"startup.bmp");Advance(s,450);CHECK(bootui::job.permille==990); /* 100% only once the run has finished */
 const UINT before=ui::dpi;rescale(w,before*3/2);CHECK(ui::dpi==before*3/2); // per-window DPI: the window follows its monitor
 {RECT v=rectIn(w,bootui::view),c{};GetClientRect(w,&c);CHECK(v.right-v.left==ui::d(440)&&v.right<=c.right&&v.bottom<=c.bottom);}
 rescale(w,before);CHECK(ui::dpi==before);
 SendMessageW(w,WM_CLOSE,0,0);CHECK(IsWindow(w)&&bootui::closeRequested&&bootui::job.title==L"Stopping preparation..."&&!Pump()&&canceled); // the close button asks to stop, it does not destroy
 Finish();CHECK(!bootui::window&&!IsWindow(w));canceled=false;bootui::closeRequested=false;
 // the window is created only when the work takes long enough to be seen, and never in a headless run
 headless=false;Preparing();CHECK(!bootui::window&&!shown);Sleep(220);Pump();CHECK(bootui::window&&shown);Finish();
 headless=true;Preparing();Sleep(220);Pump();CHECK(!bootui::window&&!shown);Finish();headless=false;}
static void dialogs(){
 bootui::dialogHook=fakeDialog;calls=0;
 headless=false;Error(L"Waymark could not prepare its tools",L"Check the free space.");
 CHECK(calls==1&&instruction==L"Waymark could not prepare its tools"&&content==L"Check the free space."&&common==TDCBF_OK_BUTTON&&defaultButton==IDOK);
 headless=true;Error(L"x",L"y");CHECK(calls==1);headless=false; // a headless run shows nothing
 calls=0;answer=IDCANCEL;const int refused=RemoveFromPc(L"C:\\Waymark-fixture-not-there",0); // only Cancel is ever answered here: nothing is deleted
 CHECK(refused==6&&calls==1&&defaultButton==IDCANCEL&&buttons.size()==2&&buttons[0]==L"Remove"&&buttons[1]==L"Cancel"&&instruction==L"Remove Waymark's copy from this PC?");
 bootui::dialogHook=nullptr;}
static void folders(){
 CHECK(setup::CleanFolder(L"  C:\\Temp\\Waymark\\ ")==L"C:\\Temp\\Waymark"&&setup::CleanFolder(L"C:\\")==L"C:\\"&&setup::CleanFolder(L"   ").empty()&&setup::CleanFolder(L"C:\\a\\\\")==L"C:\\a");
 CHECK(setup::CleanFolder(L"D:\\Waymark \\")==L"D:\\Waymark"&&setup::CleanFolder(L"D:\\Waymark. .")==L"D:\\Waymark"&&setup::CleanFolder(L"D:\\")==L"D:\\");
 CHECK(setup::InstallFolder(L"C:\\Program Files")==L"C:\\Program Files\\Waymark"&&setup::InstallFolder(L"D:\\")==L"D:\\Waymark"&&setup::InstallFolder(L"C:\\WaymarkTools")==L"C:\\WaymarkTools\\Waymark");
 CHECK(setup::InstallFolder(L"C:\\Program Files\\Waymark")==L"C:\\Program Files\\Waymark"&&setup::InstallFolder(L"C:\\Program Files\\Waymark\\")==L"C:\\Program Files\\Waymark"); // picking the Waymark folder itself does not nest another one
 setup::root=L"relative\\path";CHECK(!setup::Install(true,false)&&!setup::note.empty()); // refused before any file is touched
}
static unsigned valueWrites=0;
static bool failNoModify=true;
static std::map<std::wstring,std::vector<BYTE>> registrationValues;
static LSTATUS WINAPI recordRegistrationValue(HKEY,LPCWSTR name,DWORD,DWORD,const BYTE* data,DWORD size){
 ++valueWrites;
 if(failNoModify&&!wcscmp(name,L"NoModify"))return ERROR_ACCESS_DENIED;
 registrationValues[name]={data,data+size};
 return ERROR_SUCCESS;
}
static bool fixtureRegistration(const std::wstring& uninstaller,unsigned long long bytes){
 return setup::writeRegistration(nullptr,uninstaller,bytes,recordRegistrationValue);
}
static bool failShortcut(const std::wstring& file,const std::wstring& target,const std::wstring& about){
 return about!=L"WayDisk"&&setup::link(file,target,about);
}
static bool shortcutTarget(const std::wstring& file,const std::wstring& expected){
 IShellLinkW* link=nullptr;
 if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))))return false;
 IPersistFile* saved=nullptr;
 wchar_t path[MAX_PATH]{};
 wchar_t expanded[MAX_PATH]{}, expandedExpected[MAX_PATH]{};
 const bool ok=SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&saved)))&&SUCCEEDED(saved->Load(file.c_str(),STGM_READ))&&
               SUCCEEDED(link->GetPath(path,MAX_PATH,nullptr,0))&&GetLongPathNameW(path,expanded,MAX_PATH)&&
               GetLongPathNameW(expected.c_str(),expandedExpected,MAX_PATH)&&!_wcsicmp(expandedExpected,expanded);
 if(!ok)std::fwprintf(stderr,L"Shortcut %ls targets %ls, expected %ls\n",file.c_str(),path,expected.c_str());
 if(saved)saved->Release();
 link->Release();
 return ok;
}
static void setupIntegration(){
 namespace fs=std::filesystem;
 wchar_t executable[MAX_PATH]{};
 const DWORD length=GetModuleFileNameW(nullptr,executable,MAX_PATH);
 CHECK(length&&length<MAX_PATH);
 if(!length||length>=MAX_PATH)return;
 const auto base=fs::path(executable).parent_path()/(L"Waymark-integration-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
 const auto init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
 CHECK(SUCCEEDED(init));
 if(FAILED(init))return;
 setup::testRoot=setup::root=(base/L"Waymark").wstring();
 CHECK(fs::create_directories(setup::root));
 auto touch=[](const std::wstring& path){
  fs::create_directories(fs::path(path).parent_path());
  HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  CHECK(file!=INVALID_HANDLE_VALUE);
  if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
 };
 for(const auto& entry:install_plan::shortcuts())touch(setup::root+L"\\"+setup::target(entry));
 touch(setup::root+L"\\"+install_plan::uninstaller);
 setup::installedBytes=2048;
#ifdef WAYMARK_PRIVATE_IDENTITY
 constexpr unsigned registrationCount=11;
#else
 constexpr unsigned registrationCount=14;
#endif
 CHECK(!setup::integrate(false,false,fixtureRegistration));
 CHECK(setup::retryIntegration&&setup::note==L"Waymark installed. The Apps & features entry is incomplete."&&valueWrites==registrationCount);
 CHECK(registrationValues.size()==registrationCount-1&&!registrationValues.count(L"NoModify"));
 failNoModify=false;
 CHECK(!setup::integrate(true,true,fixtureRegistration,failShortcut));
 CHECK(setup::retryIntegration&&setup::note==L"Waymark installed. Some requested shortcuts could not be created.");
 CHECK(!fs::exists(setup::startMenu()+L"\\WayDisk.lnk"));
 // A renamed tool (Network Rescue is now WayNet): a locked old shortcut makes Setup offer the retry; the retry removes it.
 const auto oldLink=setup::startMenu()+L"\\Network Rescue.lnk";touch(oldLink);
 {HANDLE held=CreateFileW(oldLink.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);CHECK(held!=INVALID_HANDLE_VALUE);
  CHECK(!setup::integrate(true,true,fixtureRegistration)&&setup::retryIntegration&&fs::exists(oldLink)&&fs::exists(setup::startMenu()+L"\\WayNet.lnk"));
  if(held!=INVALID_HANDLE_VALUE)CloseHandle(held);}
 CHECK(setup::integrate(true,true,fixtureRegistration)&&!setup::retryIntegration&&!fs::exists(oldLink));
 CHECK(std::distance(fs::directory_iterator(setup::startMenu()),fs::directory_iterator())==6);
 for(const auto& entry:install_plan::shortcuts())
  CHECK(shortcutTarget(setup::startMenu()+L"\\"+entry.title+L".lnk",setup::root+L"\\"+setup::target(entry)));
 CHECK(shortcutTarget(setup::startMenu()+L"\\Uninstall Waymark.lnk",setup::root+L"\\"+install_plan::uninstaller));
 CHECK(shortcutTarget(setup::desktop()+L"\\Waymark.lnk",setup::root+L"\\"+setup::target(install_plan::shortcuts()[0])));
 const std::vector<BYTE> value{1,0,0,0};
 CHECK(registrationValues.size()==registrationCount&&registrationValues[L"NoModify"]==value);
 constexpr wchar_t publisher[]=WAYMARK_PUBLISHER_TEXT;
 const auto* publisherBytes=reinterpret_cast<const BYTE*>(publisher);
 CHECK(registrationValues[L"Publisher"]==std::vector<BYTE>(publisherBytes,publisherBytes+sizeof(publisher)));
 std::printf("Setup registry publisher: %ls\n",publisher);
 fs::remove_all(base);
 setup::testRoot.clear();
 CoUninitialize();
}
static void setupWindow(bool uninstall){
 setup::removing=uninstall;setup::phase=0;setup::root=L"C:\\Fixture\\Waymark";setup::succeeded=false;canceled=false;
 CHECK(setup::Build());HWND w=setup::win;if(!w)return;
 CHECK(textOf(w)==(uninstall?L"Waymark - Uninstall":L"Waymark - Setup")&&textOf(setup::titleText)==(uninstall?L"Uninstall Waymark":L"Install Waymark"));
 CHECK(!hasProgressBar(w)&&bootui::view&&!IsWindowVisible(bootui::view)&&!(GetWindowLongPtrW(bootui::view,GWL_STYLE)&WS_VISIBLE)); // the card appears only while it works
 CHECK(textOf(setup::primary)==(uninstall?L"Uninstall":L"Install")&&textOf(setup::secondary)==L"Cancel"&&GetPropW(setup::primary,L"WaymarkPrimary")&&(GetPropW(setup::primary,L"WaymarkDanger")!=nullptr)==uninstall);
 if(!uninstall)CHECK(setup::note.find(L"Unknown publisher")==std::wstring::npos);
 if(!uninstall)CHECK(textOf(setup::startBox)==L"Start menu shortcuts for five tools and the uninstaller");
 if(uninstall)CHECK(textOf(setup::subText)==setup::root);
 CHECK(paints(w,setup::secondary,true)&&paints(w,setup::primary,false)); // the first-slot button is drawn with text and a border, not a blank box
 shot(w,uninstall?L"uninstall-choose.bmp":L"setup-choose.bmp");
 {const RECT p=rectIn(w,setup::primary),c=rectIn(w,setup::secondary);CHECK(c.left==ui::d(24)&&p.top==c.top&&p.bottom==c.bottom&&p.left>c.right&&p.bottom-p.top==ui::d(38));} // one action row: Cancel first, the main action last
 CHECK(gap(w,setup::secondary)<=ui::d(20)); // the window ends under the action row, no empty area
 setup::phase=1;setup::Layout();bootui::job.permille=420;bootui::job.title=L"Preparing core tools for this computer...";
 CHECK((GetWindowLongPtrW(bootui::view,GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(setup::primary,GWL_STYLE)&WS_VISIBLE)&&rectIn(w,setup::secondary).left==ui::d(24)); // while it works only Cancel is left, in the first slot
 CHECK(gap(w,setup::secondary)<=ui::d(20));
 CHECK(paints(w,setup::secondary,true)&&IsWindowEnabled(setup::secondary));shot(w,uninstall?L"uninstall-working.bmp":L"setup-working.bmp");
 if(!uninstall){
  SendMessageW(w,WM_CLOSE,0,0);CHECK(canceled&&IsWindow(w));canceled=false;
  setup::beginFinishing();CHECK(!IsWindowEnabled(setup::secondary)&&bootui::job.title==L"Finishing Setup...");
  SendMessageW(w,WM_CLOSE,0,0);CHECK(!canceled&&IsWindow(w));
  setup::finishing=false;setup::Layout();
 }
 {State completed{L""};completed.total=1;Advance(completed,1);CHECK(bootui::job.permille<1000);}
 setup::Settle(true);CHECK(paints(w,setup::secondary,true)); // Settle alone keeps the first slot drawn
 setup::phase=2;setup::Layout();CHECK(textOf(setup::primary)==L"Close"&&IsWindowVisible(setup::primary)&&!IsWindowVisible(setup::secondary)&&paints(w,setup::primary,false)&&gap(w,setup::primary)<=ui::d(20));shot(w,uninstall?L"uninstall-done.bmp":L"setup-done.bmp");
 if(uninstall){rescale(w,144);shot(w,L"uninstall-done-150.bmp");rescale(w,96);}CHECK(bootui::job.permille==(uninstall?-1:1000)&&bootui::job.tone==progress_card::Good&&bootui::job.title==L"Done");
 if(uninstall)CHECK(textOf(bootui::view).find(L'%')==std::wstring::npos);
 if(!uninstall){
  setup::retryIntegration=true;
  setup::Settle(false);setup::Layout();
  CHECK(bootui::job.tone==progress_card::Warn&&bootui::job.title==L"Waymark installed"&&
        textOf(setup::primary)==L"Try again"&&textOf(setup::secondary)==L"Close"&&
        IsWindowVisible(setup::secondary)&&IsWindowEnabled(setup::primary));
  setup::retryIntegration=false;
 }
 bootui::job.permille=420;setup::Settle(false);CHECK(bootui::job.permille==420&&bootui::job.tone==progress_card::Bad&&bootui::job.title==L"Stopped"); // a stopped run keeps where it got to
 setup::phase=0;setup::Layout();CHECK(paints(w,setup::secondary,true)&&paints(w,setup::primary,false)&&IsWindowEnabled(setup::secondary)&&IsWindowEnabled(setup::primary)); // back to choose: both drawn again
 for(const UINT dpi:{96u,120u,144u}){
  rescale(w,dpi);
  const RECT p=rectIn(w,setup::primary);
  CHECK(ui::dpi==dpi&&p.bottom-p.top==ui::d(38)&&rectIn(w,setup::secondary).left==ui::d(24));
  CHECK(GetNextDlgTabItem(w,setup::primary,FALSE)==setup::secondary);
 }
 DestroyWindow(w);pump();ui::cleanup();ui::dpi=96;}
static HANDLE mockVerifiedHandle=reinterpret_cast<HANDLE>(UINT_PTR(42));
static DWORD mockWaitStatus=WAIT_OBJECT_0,mockWorkerResult=0;
static unsigned waits=0,readResults=0,terminations=0,deletes=0,rebootDeletes=0;
static DWORD mockDeleteError=0;
static DWORD WINAPI waitStub(HANDLE h,DWORD timeout){
 CHECK(h==mockVerifiedHandle);
 CHECK(timeout==0||timeout==5000||timeout==INFINITE);
 ++waits;
 return mockWaitStatus;
}
static BOOL WINAPI terminateStub(HANDLE h,UINT code){
 CHECK(h==mockVerifiedHandle&&code==1);
 ++terminations;
 return TRUE;
}
static BOOL WINAPI workerCodeStub(HANDLE h,LPDWORD result){
 CHECK(h==mockVerifiedHandle);
 ++readResults;
 *result=mockWorkerResult;
 return TRUE;
}
static BOOL WINAPI deleteStub(LPCWSTR path){
 CHECK(std::wstring(path)==L"fixture-worker.exe"&&waits==1&&readResults==1);
 ++deletes;
 SetLastError(mockDeleteError);
 return !mockDeleteError;
}
static BOOL WINAPI rebootDeleteStub(LPCWSTR path,LPCWSTR renameTo,DWORD flags){
 CHECK(std::wstring(path)==L"fixture-worker.exe"&&!renameTo&&flags==MOVEFILE_DELAY_UNTIL_REBOOT&&deletes==1);
 ++rebootDeletes;
 return TRUE;
}
static void uninstallSafety(){
 setup::ForceClose(mockVerifiedHandle,waitStub,terminateStub);
 CHECK(waits==1&&terminations==0);
 waits=0;mockWaitStatus=WAIT_TIMEOUT;
 setup::ForceClose(mockVerifiedHandle,waitStub,terminateStub);
 CHECK(waits==2&&terminations==1);
 setup::root.clear(); // The fixture never requests a real directory removal.
 const auto collect=[]{
  waits=readResults=deletes=rebootDeletes=0;
  return setup::CollectUninstallWorker(mockVerifiedHandle,L"fixture-worker.exe",waitStub,
                                       workerCodeStub,deleteStub,rebootDeleteStub);
 };
 mockWorkerResult=setup::uninstallCleanupReady;
 CHECK(collect()==2&&waits==1&&readResults==0&&deletes==0&&rebootDeletes==0);
 mockWaitStatus=WAIT_OBJECT_0;mockWorkerResult=3;
 CHECK(collect()==3&&waits==1&&readResults==1&&deletes==0&&rebootDeletes==0);
 mockWorkerResult=setup::uninstallCleanupReady;
 CHECK(collect()==0&&deletes==1&&rebootDeletes==0);
 mockDeleteError=ERROR_SHARING_VIOLATION;
 CHECK(collect()==0&&deletes==1&&rebootDeletes==1);
 mockDeleteError=ERROR_FILE_NOT_FOUND;
 CHECK(collect()==0&&deletes==1&&rebootDeletes==0);
}
static void launchSafety(){
 wchar_t current[32768]{};
 const DWORD length=GetModuleFileNameW(nullptr,current,_countof(current));
 CHECK(length&&length<_countof(current));
 if(!length||length>=_countof(current))return;
 const auto dir=Parent(current)+L"\\launch fixture "+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
 CHECK(CreateDirectoryW(dir.c_str(),nullptr));
 const auto file=dir+L"\\inert bytes.exe";
 {
  secure_launch::Handle fixtureFile(CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
  DWORD recorded=0;
  CHECK(fixtureFile&&WriteFile(fixtureFile.value,"abc",3,&recorded,nullptr)&&recorded==3);
 }
 const PayloadFile expected{L"inert bytes.exe",L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",3,0,0};
 const PayloadFile other{L"inert bytes.exe",L"0000000000000000000000000000000000000000000000000000000000000000",3,0,0};
 {
  CHECK(!secure_launch::pinExecutable(dir+L"\\missing.exe"));
  auto pinned=secure_launch::pinExecutable(file);
  CHECK(pinned&&MatchesManifest(pinned.value,expected)&&!MatchesManifest(INVALID_HANDLE_VALUE,other));
  if(pinned){
   LARGE_INTEGER origin{};
   CHECK(SetFilePointerEx(pinned.value,origin,nullptr,FILE_BEGIN)&&!MatchesManifest(pinned.value,other));
  }
  secure_launch::Handle writer(CreateFileW(file.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
  CHECK(!writer&&GetLastError()==ERROR_SHARING_VIOLATION);
  secure_launch::Handle remover(CreateFileW(file.c_str(),DELETE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
  CHECK(!remover&&GetLastError()==ERROR_SHARING_VIOLATION);
 }
 CHECK(secure_launch::folderMayBeUserWritable(dir));
 const auto arguments=packed_runtime::elevationArguments(L"",dir,file);
 int count=0;auto parsed=CommandLineToArgvW((L"fixture.exe "+arguments).c_str(),&count);
 CHECK(parsed&&count==5&&std::wstring(parsed[1])==L"--packed-runtime"&&parsed[2]==dir&&
       std::wstring(parsed[3])==L"--packed-owner"&&parsed[4]==file);
 if(parsed)LocalFree(parsed);
 const std::wstring driveRoot=L"X:\\", driveOwner=driveRoot+L"Waymark.exe";
 const auto driveArgs=packed_runtime::elevationArguments(L"--preview",driveRoot,driveOwner);
 parsed=CommandLineToArgvW((L"fixture.exe "+driveArgs).c_str(),&count);
 CHECK(parsed&&count==6&&std::wstring(parsed[1])==L"--preview"&&
       std::wstring(parsed[2])==L"--packed-runtime"&&parsed[3]==driveRoot&&
       std::wstring(parsed[4])==L"--packed-owner"&&parsed[5]==driveOwner);
 if(parsed)LocalFree(parsed);
 CHECK(!packed_runtime::restoreElevationContext(dir,file,dir+L"-different"));
 CHECK(packed_runtime::restoreElevationContext(dir,file,dir)&&PortableEdition());
 SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",nullptr);
 SetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",nullptr);
 CHECK(DeleteFileW(file.c_str())&&RemoveDirectoryW(dir.c_str()));
}
int wmain(int argc,wchar_t**argv){
 if(argc==3&&!wcscmp(argv[1],L"--shots"))shotDir=argv[2];
 native=sizeof(void*)==8?2:1;ui::awareness();
 const ULONGLONG t=GetTickCount64();startupWindow();dialogs();folders();setupWindow(false);setupWindow(true);setupIntegration();uninstallSafety();launchSafety();
 std::printf("window fixture took %llu ms\n",GetTickCount64()-t);
 if(failures){std::printf("%d check(s) failed\n",failures);return 1;}
 std::puts("PASS: startup window, Setup and uninstaller windows, dialogs and folder rules.");return 0;}
