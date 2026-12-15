#pragma warning(disable:4715)
#define NETWORK_RESCUE_TEST
#define main existingNetworkTests
#include "../src/network_rescue.cpp"
#undef main
static std::wstring textOf(HWND w){wchar_t text[2048]{};GetWindowTextW(w,text,2048);return text;}
// Test seam for ui::ask / askConfig: records what would be shown and answers with `answer`; no real dialog appears.
static int answer=IDCANCEL,dialogs=0,seenDefault=0,seenButtons=0;static std::wstring seenTitle,seenInstruction,seenContent;
static void (*onDialog)(const TASKDIALOGCONFIG*)=nullptr;
static HRESULT WINAPI fakeDialog(const TASKDIALOGCONFIG* c,int* pressed,int*,BOOL*){++dialogs;seenDefault=c->nDefaultButton;seenButtons=(int)c->cButtons;seenTitle=c->pszWindowTitle?c->pszWindowTitle:L"";seenInstruction=c->pszMainInstruction?c->pszMainInstruction:L"";seenContent=c->pszContent?c->pszContent:L"";if(onDialog)onDialog(c);*pressed=answer;return S_OK;}
static bool visible(HWND c){return (GetWindowLongW(c,GWL_STYLE)&WS_VISIBLE)!=0;}
static RECT rectIn(HWND parent,HWND c){RECT r{};GetWindowRect(c,&r);MapWindowPoints(nullptr,parent,reinterpret_cast<POINT*>(&r),2);return r;}
static fs::path fixturePath(const fs::path& path){
 return L"\\\\?\\"+path.wstring();
}
static std::string bytesAt(const fs::path& path){
 std::ifstream in(fixturePath(path),std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};
}
static fs::path sourceInf,checkedInf,installedInf;
static std::wstring shownPath;
static bool checkedBytes=false,installedBytes=false;
static int snapshotTests(HWND w,bool deep){
 const auto name=L"snapshot-fixture-"+std::to_wstring(GetCurrentProcessId());
 const auto local=fs::temp_directory_path()/name;
 auto base=(deep?executable().parent_path():fs::temp_directory_path())/name;
 if(deep&&base.native().size()<230)base/=std::wstring(230-base.native().size(),L'd');
 testRoot=base/L"Toolkit"/L"Drivers"/L"Network"/L"Fixture";
 sourceInf=testRoot/L"Imported-Fixture"/L"Inner"/L"adapter.inf";
 const auto payload=sourceInf.parent_path()/L"payload"/L"fixture.sys";
 fs::create_directories(fixturePath(local));
 fs::create_directories(fixturePath(payload.parent_path()));
 std::cout<<(deep?"Deep":"Short")<<" snapshot payload "<<payload.parent_path().native().size()
          <<" characters, driver "<<payload.native().size()<<" characters\n";
 std::ofstream(fixturePath(sourceInf))<<"original INF";
 std::ofstream(fixturePath(payload))<<"original driver";
 std::ofstream(fixturePath(sourceInf.parent_path().parent_path()/L"package.cat"))<<"original catalog";
 checkedInf.clear();installedInf.clear();shownPath.clear();checkedBytes=false;installedBytes=false;
 wchar_t saved[32768]{};const DWORD had=GetEnvironmentVariableW(L"LOCALAPPDATA",saved,32768);
 SetEnvironmentVariableW(L"LOCALAPPDATA",local.c_str());
 testRecheckMatch=[](const Device&,const Package& package,bool){
  checkedInf=package.inf;
  return checkedBytes=bytesAt(checkedInf)=="original INF"&&
   bytesAt(checkedInf.parent_path()/L"payload"/L"fixture.sys")=="original driver"&&
   bytesAt(checkedInf.parent_path().parent_path()/L"package.cat")=="original catalog";
 };
 testInstallOne=[](const std::wstring&,const std::wstring& inf,const std::wstring&,bool,const net_windows::Upgrade*){
  installedInf=inf;
  installedBytes=bytesAt(installedInf)=="original INF"&&
   bytesAt(installedInf.parent_path()/L"payload"/L"fixture.sys")=="original driver"&&
   bytesAt(installedInf.parent_path().parent_path()/L"package.cat")=="original catalog";
  return net_windows::Outcome{0,true};
 };
 answer=IDYES;
 onDialog=[](const TASKDIALOGCONFIG* config){
  if(config->pszExpandedInformation)shownPath=config->pszExpandedInformation;
  std::ofstream(fixturePath(sourceInf))<<"replacement INF";
  std::ofstream(fixturePath(sourceInf.parent_path()/L"payload"/L"fixture.sys"))<<"replacement driver";
  std::ofstream(fixturePath(sourceInf.parent_path().parent_path()/L"package.cat"))<<"replacement catalog";
 };
 Device device;device.instance=L"fixture";device.name=L"Fixture adapter";
 scanWorker(new ScanRequest{w,std::make_unique<InstallTarget>(InstallTarget{device,Package{sourceInf}})});
 MSG message{};
 if(PeekMessageW(&message,w,ScanDone,ScanDone,PM_REMOVE))wnd(w,message.message,message.wParam,message.lParam);
 onDialog=nullptr;
 if(child){WaitForSingleObject(child,INFINITE);wnd(w,WM_TIMER,1,0);}
 bool passed=(!deep||payload.native().size()>MAX_PATH)&&checkedBytes&&installedBytes&&checkedInf==installedInf&&
  driver_import::Within(checkedInf,local)&&shownPath.find(L"Snapshot path: "+checkedInf.wstring()+L"\n")!=std::wstring::npos&&
  bytesAt(sourceInf)=="replacement INF"&&!fs::exists(checkedInf.parent_path().parent_path());
 if(deep){
  const auto tooDeep=sourceInf.parent_path()/std::wstring(200,L'x')/L"another.sys";
  fs::create_directories(fixturePath(tooDeep.parent_path()));
  std::ofstream(fixturePath(tooDeep))<<"cannot fit in the short staging folder";
  const int before=dialogs;
  scanWorker(new ScanRequest{w,std::make_unique<InstallTarget>(InstallTarget{device,Package{sourceInf}})});
  if(PeekMessageW(&message,w,ScanDone,ScanDone,PM_REMOVE))wnd(w,message.message,message.wParam,message.lParam);
  const bool rejected=dialogs==before+1&&!child&&seenContent.find(L"Move it to a shorter folder and try again.")!=std::wstring::npos;
  passed=passed&&rejected;
  std::cout<<"Oversized staged package "<<(rejected?"rejected with message":"did not show the expected message")<<"\n";
 }
 testRecheckMatch=recheckMatch;testInstallOne=net_windows::installOne;testRoot.clear();
 SetEnvironmentVariableW(L"LOCALAPPDATA",had?saved:nullptr);fs::remove_all(fixturePath(base));fs::remove_all(fixturePath(local));
 if(!passed)std::cout<<"FAIL confirmation and install use the validated snapshot after source replacement\n";
 return passed?0:1;
}
static int longImportTests(HWND w){
 const auto name=L"import-fixture-"+std::to_wstring(GetCurrentProcessId());
 const auto base=executable().parent_path()/name;
 const auto local=fs::temp_directory_path()/name;
 fs::create_directories(fixturePath(local));
 const auto previousLocal=net_windows::environment(L"LOCALAPPDATA");
 auto vendor=base/L"Vendor";
 if(vendor.native().size()<260)vendor/=std::wstring(260-vendor.native().size(),L'v');
 const auto payload=vendor/L"payload"/L"fixture.sys";
 testRoot=base/L"Toolkit";
 if(testRoot.native().size()<250)testRoot/=std::wstring(250-testRoot.native().size(),L't');
 testRoot/=L"Network";
 fs::create_directories(fixturePath(payload.parent_path()));
 std::ofstream(fixturePath(vendor/L"adapter.inf"))<<"[Version]\nSignature=\"$Windows NT$\"\nClass=Net\nClassGuid={4d36e972-e325-11ce-bfc1-08002be10318}\n";
 std::ofstream(fixturePath(payload))<<"long path payload";
 SetEnvironmentVariableW(L"LOCALAPPDATA",local.c_str());
 importFrom(w,vendor);
 if(importRun){
  const ULONGLONG start=GetTickCount64();
  while(!importRun->done&&GetTickCount64()-start<10000)Sleep(10);
  if(!importRun->done)importRun->cancel=true;
 }
 SetEnvironmentVariableW(L"LOCALAPPDATA",previousLocal.empty()?nullptr:previousLocal.c_str());
 if(importRun&&!importRun->done){std::cout<<"FAIL long path import timed out\n";return 1;}
 const bool imported=importRun&&importRun->success;
 pollImport(w);
 if(!imported)std::wcout<<L"Import status: "<<textOf(statusBox)<<L"\n";
 unsigned copies=0;
 std::error_code ec;
 for(fs::directory_iterator it(fixturePath(testRoot),ec),end;!ec&&it!=end;it.increment(ec)){
  const auto importedDriver=testRoot/it->path().filename()/L"payload"/L"fixture.sys";
  if(bytesAt(importedDriver)=="long path payload")++copies;
 }
 std::cout<<"Long import driver "<<payload.native().size()<<" characters, published copies "<<copies<<"\n";
 testRoot.clear();
 fs::remove_all(fixturePath(base));
 fs::remove_all(fixturePath(local));
 if(imported&&copies==1&&payload.native().size()>MAX_PATH)return 0;
 std::cout<<"FAIL long path package import\n";return 1;
}
int main(){
 ui::awareness();INITCOMMONCONTROLSEX common{sizeof(common),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES};InitCommonControlsEx(&common);ui::taskDialog=fakeDialog;
 HWND w=CreateWindowW(L"STATIC",L"Network import fixture",WS_OVERLAPPED,0,0,800,600,nullptr,nullptr,nullptr,nullptr);
 auto control=[&](const wchar_t* type){return CreateWindowW(type,L"",WS_CHILD,0,0,1,1,w,nullptr,nullptr,nullptr);};
 listBox=control(WC_LISTVIEWW);statusBox=control(L"STATIC");noticeLabel=control(L"STATIC");EnableWindow(noticeLabel,TRUE);ShowWindow(noticeLabel,SW_SHOWNA);scanButton=control(L"BUTTON");folderButton=control(L"BUTTON");filterButton=control(L"BUTTON");installButton=control(L"BUTTON");importButton=control(L"BUTTON");progressCard=control(L"STATIC");
 int failures=0;for(const wchar_t* message:{L"Import complete. C:\\Fixture\\Package",L"Import cancelled. No driver was installed.",L"Import failed. Choose another folder."}){
  importRun=std::make_shared<ImportRun>();importRun->result=message;importRun->success=wcsstr(message,L"complete")!=nullptr;bool success=importRun->success;importRun->done=true;pollImport(w);
  if(textOf(statusBox)!=message||textOf(noticeLabel)!=(success?L"Import complete. Scan devices to validate signed packages and matches.":message)||importRun||IsWindowEnabled(installButton)){++failures;std::cout<<"FAIL import outcome retained\n";}
 }
 // The status banner stays visible while the running-job card is shown.
 working(true,L"Scanning devices");if(!visible(progressCard)||!visible(noticeLabel)||cardTitle!=L"Scanning devices"){++failures;std::cout<<"FAIL progress card shown while working\n";}
 working(false);if(visible(progressCard)||!visible(noticeLabel)){++failures;std::cout<<"FAIL notice restored after work\n";}
 // The install question is a TaskDialog whose safe choice (Cancel) is the default; nothing runs unless the technician confirms.
 const fs::path inf=L"C:\\Fixture\\Package\\adapter.inf";answer=IDCANCEL;dialogs=0;
 if(confirmInstall(w,inf,L"Fixture adapter",false)||dialogs!=1||seenDefault!=IDCANCEL||seenButtons!=2||seenTitle!=L"WayNet"||seenContent.find(L"Fixture adapter")==std::wstring::npos){++failures;std::cout<<"FAIL install confirmation\n";}
 if(seenContent.find(L"Roll back")!=std::wstring::npos){++failures;std::cout<<"FAIL first install promises rollback\n";}
 answer=IDCANCEL;if(confirmInstall(w,inf,L"Fixture adapter",false,true)||seenContent.find(L"try to save the previous driver")==std::wstring::npos){++failures;std::cout<<"FAIL existing driver confirmation explains rollback\n";}
 answer=IDYES;if(!confirmInstall(w,inf,L"Fixture adapter",true)||seenInstruction.find(L"Load")==std::wstring::npos){++failures;std::cout<<"FAIL PE confirmation\n";}
 // The installation log cannot be created: the technician is told, nothing is launched (the log is opened before any process starts).
 const fs::path blocker=fs::temp_directory_path()/(L"Waymark-netui-"+std::to_wstring(GetCurrentProcessId())+L".tmp");{std::ofstream f(fixturePath(blocker));f<<"x";}
 const auto localBefore=net_windows::environment(L"LOCALAPPDATA");
 SetEnvironmentVariableW(L"LOCALAPPDATA",blocker.c_str());dialogs=0;answer=IDYES;install(w,inf,L"Fixture adapter");
 if(dialogs!=2||busy||child||seenInstruction.find(L"log")==std::wstring::npos){++failures;std::cout<<"FAIL unusable log folder is reported ("<<dialogs<<" dialogs)\n";}
 SetEnvironmentVariableW(L"LOCALAPPDATA",nullptr);dialogs=0;install(w,inf,L"Fixture adapter");if(dialogs!=2||busy||child){++failures;std::cout<<"FAIL missing LOCALAPPDATA is reported\n";}
 answer=IDCANCEL;dialogs=0;
 if(confirmRollback(w,L"Fixture adapter",L"oem12.inf")||dialogs!=1||seenDefault!=IDCANCEL||seenContent.find(L"oem12.inf")==std::wstring::npos){++failures;std::cout<<"FAIL roll back confirmation\n";}
 SetEnvironmentVariableW(L"LOCALAPPDATA",localBefore.empty()?nullptr:localBefore.c_str());
 DeleteFileW(fixturePath(blocker).c_str());failures+=snapshotTests(w,false);failures+=snapshotTests(w,true);failures+=longImportTests(w);DestroyWindow(w);
 // The real window: command bar, status banner, work card and in-card install action.
 WNDCLASSW wc{};wc.lpfnWndProc=wnd;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"WaymarkNetworkRescueUiTest";wc.hCursor=LoadCursor(nullptr,IDC_ARROW);RegisterClassW(&wc);
 HWND real=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,0,0,900,660,nullptr,nullptr,wc.hInstance,nullptr);
 if(!real){++failures;std::cout<<"FAIL window\n";}else{RECT outer{0,0,ui::d(900),ui::d(660)};AdjustWindowRect(&outer,WS_OVERLAPPEDWINDOW,FALSE);SetWindowPos(real,nullptr,0,0,outer.right-outer.left,outer.bottom-outer.top,SWP_NOMOVE|SWP_NOZORDER);
  RECT client{};GetClientRect(real,&client);
  const RECT scan=rectIn(real,scanButton),imp=rectIn(real,importButton),folder=rectIn(real,folderButton),install=rectIn(real,installButton),details=rectIn(real,statusBox),notice=rectIn(real,noticeLabel),table=rectIn(real,listBox);
  working(true,L"Scanning devices");
  const RECT card=rectIn(real,progressCard),busyTable=rectIn(real,listBox);
  working(false);
  if(!GetPropW(filterButton,L"WaymarkToggle")||!GetPropW(virtualButton,L"WaymarkToggle")){++failures;std::cout<<"FAIL both check boxes are switches\n";}
  if(textOf(networkTitle)!=L"WayNet"){++failures;std::cout<<"FAIL header text\n";}
  if(!GetPropW(scanButton,L"WaymarkPrimary")||install.top<details.bottom||install.left!=details.left||
     !(imp.top==scan.top&&scan.left<imp.left&&imp.left<folder.left)||install.right>client.right||install.bottom>client.bottom){++failures;std::cout<<"FAIL action row order\n";}
  if(card.top<notice.bottom||card.bottom>busyTable.top||notice.bottom>scan.top){++failures;std::cout<<"FAIL bottom band\n";}
  { // Commands share one height and the filters remain above the table.
   if(scan.bottom-scan.top!=imp.bottom-imp.top||scan.bottom-scan.top!=folder.bottom-folder.top){++failures;std::cout<<"FAIL command buttons share one height\n";}
   const RECT sum=rectIn(real,summaryLabel),sw1=rectIn(real,filterButton),sw2=rectIn(real,virtualButton);
   if(sw1.top!=sw2.top||sum.bottom>table.top||sum.right>sw1.left){++failures;std::cout<<"FAIL summary row aligned and padded\n";}
   renderRows();if(visible(listBox)||!visible(emptyLabel)||textOf(emptyLabel)!=network_filter::emptyListText(false,0)){++failures;std::cout<<"FAIL empty list shows its message\n";}}
  for(HWND c=GetWindow(real,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT)){wchar_t cls[64]{};GetClassNameW(c,cls,64);if(!_wcsicmp(cls,PROGRESS_CLASSW)){++failures;std::cout<<"FAIL stock progress bar\n";}}
  { // the HP case: code 39, the built-in driver offered, Roll back beside Install
   inventory={};Device hp;hp.name=L"Ralink RT3290 802.11bgn Wi-Fi Adapter";hp.instance=L"fixture";hp.hardware={L"PCI\\VEN_1814&DEV_3290"};hp.problem=39;hp.network=true;hp.explanation=L"A driver is installed, but Windows could not load it.";hp.previous=L"oem12.inf";
   inventory.devices.push_back(hp);inventory.packages.push_back({L"C:\\Windows\\INF\\netr28x.inf",L"Microsoft Windows",1,true,true,L"5.0.57.1"});inventory.matches.push_back({0,0});renderRows();
   ListView_SetItemState(listBox,0,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);showSelection();
   wchar_t offered[128]{},can[32]{};ListView_GetItemText(listBox,0,2,offered,128);ListView_GetItemText(listBox,0,3,can,32);
   if(wcscmp(offered,L"—")||wcscmp(can,L"Needs driver")||!IsWindowEnabled(installButton)||textOf(statusBox).find(L"could not load")==std::wstring::npos){++failures;std::cout<<"FAIL built-in driver offered for code 39\n";}
   {const auto said=textOf(statusBox);
    if(said.find(L"Problem code 39")>=said.find(L"A driver is installed")||
       said.find(L"A driver is installed")>=said.find(L"Built into Windows 5.0.57.1")||
       said.find(L"Built into Windows 5.0.57.1")==std::wstring::npos||textOf(hardwareButton)!=L"Hardware IDs"){
     ++failures;std::cout<<"FAIL problem, explanation, offer and collapsed hardware IDs\n";
    }
    if(textOf(folderButton)!=L"More"){++failures;std::cout<<"FAIL More menu\n";}}
   networkLayout(real);const RECT back=rectIn(real,rollbackButton),primary=rectIn(real,installButton);
   if(!visible(rollbackButton)||back.top!=primary.top||back.left<primary.right||back.right>client.right){++failures;std::cout<<"FAIL roll back sits beside install\n";}
   RECT item{};ListView_GetItemRect(listBox,0,&item,LVIR_BOUNDS);const RECT shortTable=rectIn(real,listBox);
   if(item.bottom<=0||shortTable.bottom-shortTable.top>(std::max<LONG>)(item.bottom+ui::d(6),ui::d(56))){++failures;std::cout<<"FAIL one row list uses measured height\n";}
   inventory.devices.resize(40,hp);renderRows();
   if(ListView_GetItemCount(listBox)!=40||rectIn(real,listBox).bottom<=shortTable.bottom){++failures;std::cout<<"FAIL scrolling list grows\n";}
   inventory.devices.resize(1);renderRows();ListView_SetItemState(listBox,0,LVIS_SELECTED,LVIS_SELECTED);
   importRun=std::make_shared<ImportRun>();
   SetWindowTextW(noticeLabel,L"Copying fixture package.");working(true,L"Importing");
   auto checkImport=[&](const wchar_t* message){
    ListView_SetItemState(listBox,0,0,LVIS_SELECTED);ListView_SetItemState(listBox,0,LVIS_SELECTED,LVIS_SELECTED);showSelection();
    if(visible(installButton)||visible(rollbackButton)||IsWindowEnabled(installButton)||IsWindowEnabled(rollbackButton)||textOf(noticeLabel)!=message){++failures;std::cout<<"FAIL import preserves notice and hides actions on selection\n";}
   };
   checkImport(L"Copying fixture package.");
   SendMessageW(real,WM_COMMAND,102,0);checkImport(L"Cancelling import; waiting for the current copy to stop.");
   importRun->done=true;pollImport(real);
   if(!visible(installButton)||!visible(rollbackButton)||!IsWindowEnabled(installButton)||!IsWindowEnabled(rollbackButton)){++failures;std::cout<<"FAIL import restores actions for current selection\n";}
   inventory.devices[0].instance.clear();
   dialogs=0;beginInstall(real);
   if(!scanning||!scanThread||dialogs||IsWindowEnabled(listBox)){++failures;std::cout<<"FAIL install recheck runs on the worker and locks selection\n";}
   if(scanThread&&WaitForSingleObject(scanThread,5000)==WAIT_OBJECT_0){
    MSG done{};
    if(PeekMessageW(&done,real,ScanDone,ScanDone,PM_REMOVE))DispatchMessageW(&done);
   }
   if(scanning||dialogs!=1||!IsWindowEnabled(listBox)||ListView_GetNextItem(listBox,-1,LVNI_SELECTED)!=0){++failures;std::cout<<"FAIL Windows recheck restores selection and reports stale device\n";}
   pendingInstall={true,L"fixture",inventory.packages[0].inf};
   scanControls(true);
   if(IsWindowEnabled(listBox)){++failures;std::cout<<"FAIL pending PE recheck locks selection\n";}
   auto incomplete=new ScanResult;
   incomplete->value.complete=false;incomplete->value.note=L"Device enumeration failed: 12345";
   SendMessageW(real,ScanDone,0,reinterpret_cast<LPARAM>(incomplete));
   ListView_GetItemText(listBox,0,3,can,32);
   if(textOf(noticeLabel).find(L"12345")==std::wstring::npos||wcscmp(can,L"Stale")||
      textOf(summaryLabel).find(L"match")!=std::wstring::npos||textOf(statusBox).find(L"Available")!=std::wstring::npos||
      pendingInstall.active||!IsWindowEnabled(listBox)||IsWindowEnabled(installButton)||IsWindowEnabled(rollbackButton)||ListView_GetNextItem(listBox,-1,LVNI_SELECTED)!=0){
    ++failures;std::cout<<"FAIL incomplete scan marks retained rows stale and blocks actions\n";
   }
   auto refreshed=new ScanResult;
   refreshed->value=inventory;refreshed->value.complete=true;
   SendMessageW(real,ScanDone,0,reinterpret_cast<LPARAM>(refreshed));
   ListView_GetItemText(listBox,0,3,can,32);
   if(wcscmp(can,L"Needs driver")||textOf(summaryLabel).find(L"1 match")==std::wstring::npos){++failures;std::cout<<"FAIL successful scan restores match availability\n";}
   lastLog=L"C:\\Fixture\\drvload.log";
   auto checkLoad=[&](DWORD code,DWORD readError,const wchar_t* details,const wchar_t* notice){
    showDrvloadResult(code,readError);
    if(textOf(statusBox).find(details)==std::wstring::npos||textOf(statusBox).find(lastLog.wstring())==std::wstring::npos||textOf(noticeLabel).find(notice)!=0){
     ++failures;std::wcerr<<L"FAIL Drvload result: "<<textOf(statusBox)<<L" / "<<textOf(noticeLabel)<<L"\n";
    }
   };
   checkLoad(0,0,L"Drvload loaded the driver. Exit code 0.",L"Driver loaded.");
   checkLoad(3010,0,L"Drvload did not load the driver. Exit code 3010.",L"Driver load failed.");
   checkLoad(0,ERROR_ACCESS_DENIED,L"could not read the Drvload exit code. Windows error 5.",L"Driver load result could not be read.");
   inventory.devices.push_back(hp);inventory.devices.insert(inventory.devices.begin(),Device{});
   inventory.matches={{1,0},{1,0},{2,0}};
   onlyProblems=true;renderRows();onlyProblems=false;
   if(rows.size()!=3||rows[0].device!=1||rows[0].match!=0||rows[1].match!=1||rows[2].device!=2||rows[2].match!=2){++failures;std::cout<<"FAIL filtering keeps every match in device order\n";}
  }
  {
   inventory={};
   Device intel;intel.name=L"Intel Wi-Fi 7 BE211";intel.network=true;
   intel.driver={L"oem27.inf",L"24.70.0.3",L"Intel",L"2026-07-10"};
   intel.hardware={L"PCI\\VEN_8086&DEV_272B"};
   inventory.devices.push_back(intel);
   network_catalog::Row row;row.arch=utf8(nativeArch());row.name="Intel-BE211-24.40.0.4";row.version="24.40.0.4";
   row.models.insert(utf8(intel.hardware[0]));
   inventory.pack.resize(52,{row,network_catalog::PackState::Verified,{},true});
   inventory.pack.resize(54,{row,network_catalog::PackState::Missing,{},true});
   inventory.searched=52;
   renderRows(0);wchar_t driver[128]{},action[64]{};
   ListView_GetItemText(listBox,0,2,driver,128);ListView_GetItemText(listBox,0,3,action,64);
   const auto said=textOf(statusBox);
   if(std::wstring(driver)!=L"24.70.0.3"||std::wstring(action)!=L"Up to date"||
      said.find(L"24.40.0.4, which is older than the installed 24.70.0.3")==std::wstring::npos||
      textOf(noticeLabel).find(L"Pack 52 of 54 verified")==std::wstring::npos||
      textOf(noticeLabel).find(L"Toolkit")!=std::wstring::npos||packSummary(true).find(L"Toolkit")==std::wstring::npos||IsWindowEnabled(installButton)){
    ++failures;std::cout<<"FAIL healthy BE211 shows the older pack match without an install action\n";
   }
   const auto close=rectIn(real,closeButton),detail=rectIn(real,statusBox);
   if(textOf(closeButton)!=L"Close"||close.left<client.right/2||close.top<detail.bottom){
    ++failures;std::cout<<"FAIL bottom-right Close\n";
   }
   inventory.devices[0].upgrade=Package{};inventory.devices[0].upgrade->version=L"24.72.0.5";
   renderRows(0);
   if(!visible(installButton)||!IsWindowEnabled(installButton)||GetPropW(installButton,L"WaymarkPrimary")||
      textOf(installButton)!=L"Install newer driver"){
    ++failures;std::cout<<"FAIL healthy BE211 newer driver is a secondary action\n";
   }
  }
  busy=true;dialogs=0;SendMessageW(real,WM_CLOSE,0,0);if(!IsWindow(real)||dialogs!=1){++failures;std::cout<<"FAIL closing during a driver operation is refused with a dialog\n";}busy=false;DestroyWindow(real);}
 std::cout<<"Network import outcome fixture: "<<failures<<" failures; no scan/import/install\n";return failures?1:0;
}
