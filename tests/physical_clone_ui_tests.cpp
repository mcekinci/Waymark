#define UNICODE
#define _UNICODE
#include "bench_state_fixture.hpp"
static unsigned registryWrites=0;
static LSTATUS WINAPI recordRegistryCreate(HKEY,LPCWSTR,DWORD,LPWSTR,DWORD,REGSAM,const LPSECURITY_ATTRIBUTES,PHKEY,LPDWORD){
 ++registryWrites;return ERROR_ACCESS_DENIED;
}
#define RegCreateKeyExW recordRegistryCreate
#define IMAGE_UI_START_TEST
#define WAYMARK_READ_ONLY_UI
#include "../src/disk_image_clone.cpp"
#include <iostream>
#include <chrono>
#include <shlobj.h>
#include <fstream>
static void checkUi(bool value,const char*why){if(!value)throw std::runtime_error(why);}
static LPVOID WINAPI failClipboardLock(HGLOBAL){return nullptr;}
static std::wstring statusAll(){return statusHeadline+L"\r\n"+text(statusBox);} // banner headline, then the details
static std::vector<physical::Disk> fakeDisks;static EXECUTION_STATE lastAwake=0;
static EXECUTION_STATE WINAPI recordAwake(EXECUTION_STATE s){lastAwake=s;return 0;} // WINAPI: x86 needs the same calling convention as SetThreadExecutionState
static void waitHardware(HWND host){const auto deadline=GetTickCount64()+5000;while(hardwareScan&&GetTickCount64()<deadline){SendMessageW(host,WM_TIMER,4,0);Sleep(1);}checkUi(!hardwareScan,"hardware scan completes");}
static void chooseOperation(HWND host,int index){SendMessageW(host,WM_COMMAND,MAKEWPARAM(120+index,BN_CLICKED),0);const auto deadline=GetTickCount64()+5000;while(imageScan&&GetTickCount64()<deadline){finishImageScan(host);Sleep(1);}checkUi(!imageScan,"the fixture waits for its image scan before touching catalogue state");waitHardware(host);}
static void fakeList(const physical::Disk&disk){hardwareDisks.push_back(disk);SendMessageW(diskCombo,CB_ADDSTRING,0,(LPARAM)L"Fixture hardware disk");SendMessageW(diskCombo,CB_SETCURSEL,0,0);}
static BOOL WINAPI shortReportWrite(HANDLE file,LPCVOID bytes,DWORD count,LPDWORD written,LPOVERLAPPED reserved){
 return WriteFile(file,bytes,count-1,written,reserved);
}
static int dialogAnswer=IDCANCEL,dialogsShown=0,finalCaptureAnswer=0;
static std::wstring dialogContent,dialogInstruction,dialogExpanded;static HRESULT WINAPI fakeDialog(const TASKDIALOGCONFIG*c,int*pressed,int*,BOOL*){++dialogsShown;dialogContent=c->pszContent?c->pszContent:L"";dialogInstruction=c->pszMainInstruction?c->pszMainInstruction:L"";dialogExpanded=c->pszExpandedInformation?c->pszExpandedInformation:L"";*pressed=finalCaptureAnswer&&dialogInstruction==L"Start the capture?"?finalCaptureAnswer:dialogAnswer;return S_OK;} // no real dialog
int main(){try{
 const auto fixtureRoot=fs::path(fullPath(L"build"))/(L"UiClone-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
 fs::create_directories(fixtureRoot/L"Runtime-test");
 const auto local=fixtureRoot/L"LocalAppData";fs::create_directories(local);
 checkUi(SetEnvironmentVariableW(L"LOCALAPPDATA",local.c_str())!=FALSE,"isolate Waymark local settings");
 checkUi(SetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",(fixtureRoot/L"Runtime-test").c_str())!=FALSE,"isolate portable settings");
 DWORD defaultFolderBefore=GetFileAttributesW(L"C:\\Images");
 readHardware=+[]{return std::vector<physical::Disk>{};};
 INITCOMMONCONTROLSEX common{sizeof(common),ICC_PROGRESS_CLASS};InitCommonControlsEx(&common);WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=window;cls.lpszClassName=L"WaymarkPhysicalCloneUiFixture";checkUi(RegisterClassW(&cls)!=0,"register fixture window");auto host=CreateWindowW(cls.lpszClassName,L"Fixture",WS_OVERLAPPEDWINDOW,0,0,880,690,nullptr,nullptr,cls.hInstance,nullptr);checkUi(host!=nullptr,"create fixture window");waitHardware(host);
 checkUi(SendMessageW(verifyBox,BM_GETCHECK,0,0)==BST_UNCHECKED,"Verify after capture stays off by default");
 {auto dialog=ui::taskDialog;ui::taskDialog=fakeDialog;dialogAnswer=100;
  checkUi(confirmStart(host,L"",false)&&dialogContent.find(L"checked when it is finished")==std::wstring::npos,"capture confirmation reflects Verify off");
  const auto folder=fixtureRoot/L"Resume";fs::create_directories(folder);const auto old=(folder/L"interrupted.wimg").wstring();
  auto savedDestination=text(destinationBox);SetWindowTextW(destinationBox,(folder/L"next.wimg").c_str());
  physical::Disk disk;disk.state.identity="fixture";disk.state.layoutIdentity="layout";fakeList(disk);
  {std::ofstream p(resumePartial(old).c_str());p<<"old partial";std::ofstream j(journalPath(old).c_str(),std::ios::binary);j<<"WAYMARK-RESUME 1\nsource fixture|layout\nlength "<<2ull*Chunk<<"\nchunk "<<wimg::HeaderBytes<<" 1 0 0\n";}
  CaptureStart capture;capture.destination=text(destinationBox);capture.sourceId=L"fixture|layout";capture.live=true;capture.level=wimg::Medium;capture.freeSpace=true;capture.comment=L"New comment";
  CaptureDiscard discard;dialogsShown=0;dialogAnswer=IDCANCEL;
  checkUi(!offerResume(host,capture,discard)&&dialogsShown==1&&discard.image.empty()&&fs::exists(resumePartial(old))&&fs::exists(journalPath(old)),"cancelling the older journal prompt preserves the interrupted capture");
  dialogAnswer=IDNO;checkUi(offerResume(host,capture,discard)&&discard.image==old&&fs::exists(resumePartial(old))&&fs::exists(journalPath(old)),"choosing a new capture preserves existing work until final approval");
  checkUi(discardCapture(discard)&&!fs::exists(resumePartial(old))&&!fs::exists(journalPath(old)),"confirmed discard removes the recorded interrupted capture");
  {std::ofstream j(journalPath(old).c_str(),std::ios::binary);j<<"WAYMARK-RESUME 2\nsource "<<utf8(resumeSource(capture.sourceId))<<"\nlength "<<2ull*Chunk<<"\ncompression 0\nfree 0\nchunk "<<wimg::HeaderBytes<<" 1 0 0\n";}
  const auto next=capture.destination;
  dialogAnswer=IDYES;checkUi(offerResume(host,capture,discard)&&capture.resuming&&capture.destination==old&&
   capture.level==wimg::NoCompression&&!capture.freeSpace&&text(destinationBox)==next,"resume uses the journal's settings without changing controls");
  const auto reviewed=captureOutputReview(capture,2ull*Chunk,100ull*Chunk,false);
  checkUi(reviewed.find(old)!=reviewed.npos&&reviewed.find(L"compression none")!=reviewed.npos&&reviewed.find(L"every sector")!=reviewed.npos&&reviewed.find(L"keeps its existing comment")!=reviewed.npos&&reviewed.find(L"New comment")==reviewed.npos,
   "confirmation and report use the worker's resolved capture settings");
  CaptureStart nextAttempt;nextAttempt.destination=next;nextAttempt.sourceId=capture.sourceId;nextAttempt.level=wimg::Medium;
  dialogAnswer=IDCANCEL;checkUi(!offerResume(host,nextAttempt,discard)&&!nextAttempt.resuming&&nextAttempt.destination==next&&
   nextAttempt.level==wimg::Medium,"cancelling leaves the next capture settings alone");
  hardwareDisks.clear();SendMessageW(diskCombo,CB_RESETCONTENT,0,0);SetWindowTextW(destinationBox,savedDestination.c_str());ui::taskDialog=dialog;}
 {
  const auto folder=fixtureRoot/L"CaptureWorker";fs::create_directories(folder);
  const auto source=folder/L"source.img",interrupted=folder/L"interrupted.wimg",newImage=folder/L"new.wimg";
  const std::vector<char> bytes(2*Chunk,42);
  std::ofstream(source,std::ios::binary).write(bytes.data(),bytes.size());
  std::atomic<bool> stop{false};Progress progress;Hooks saved;
  saved.journalEvery=1;saved.resumable=true;saved.sourceId=L"offline-fixture|layout";saved.compression=wimg::NoCompression;
  saved.comment=L"Saved comment";
  int writes=0;
  saved.write=[&](HANDLE file,const void* data,DWORD count,DWORD* written){
   if(++writes==3){SetLastError(ERROR_DISK_FULL);return FALSE;}
   return WriteFile(file,data,count,written,nullptr);
  };
  wimg::testThreads()=1;
  const auto partial=copy(source.wstring(),interrupted.wstring(),stop,progress,saved);
  Journal journal;
  checkUi(!partial.success&&readJournal(journalPath(interrupted.wstring()),journal)&&journal.chunks.size()==1&&journal.source==resumeSource(saved.sourceId)&&journal.source.find(saved.sourceId)==journal.source.npos,
   "the scratch capture leaves one durable chunk to resume");
  auto before=ui::taskDialog;ui::taskDialog=fakeDialog;dialogAnswer=IDYES;finalCaptureAnswer=100;
  const auto oldDestination=text(destinationBox);
  physical::Disk offlineDisk;offlineDisk.path=source.wstring();offlineDisk.state.number=71;offlineDisk.state.bytes=bytes.size();
  offlineDisk.state.offline=true;offlineDisk.state.identity="offline-fixture";offlineDisk.state.layoutIdentity="layout";offlineDisk.rawReadable=true;
  testCaptureSource=source.wstring();fakeList(offlineDisk);
  SendMessageW(intelligentBox,BM_SETCHECK,BST_CHECKED,0);
  selectedCompression=comboIndex(wimg::High);SetWindowTextW(commentBox,L"New comment");
  SetWindowTextW(destinationBox,newImage.c_str());
  start(host);
  checkUi(job&&dialogExpanded.find(interrupted.wstring())!=dialogExpanded.npos&&
   dialogExpanded.find(L"keeps its existing comment")!=dialogExpanded.npos&&dialogExpanded.find(L"New comment")==dialogExpanded.npos,
   "Start confirms the interrupted filename and explains which comment is kept");
  job->worker.join();
  checkUi(job->result.success&&job->result.message.find(L"resumed")!=job->result.message.npos&&
   job->captureOptions.find(L"Compression: none")!=job->captureOptions.npos&&
   job->captureOptions.find(L"every sector")!=job->captureOptions.npos&&!fs::exists(newImage),
   "the actual worker resumes the confirmed path and uses the journal's settings");
  Handle stored(CreateFileW(interrupted.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
  const auto resumed=wimg::open(stored.h);
  checkUi(resumed&&std::wstring(resumed->header.comment)==L"Saved comment","the resumed image retains its header comment");
  stored.close();
  SendMessageW(host,WM_APP+1,0,0);
  checkUi(report.find(L"keeps its existing comment")!=report.npos&&report.find(L"New comment")==report.npos,
   "the manual resume report explains the retained comment");
  waitHardware(host);fakeList(offlineDisk);SetWindowTextW(destinationBox,newImage.c_str());
  start(host);
  checkUi(job&&SendMessageW(intelligentBox,BM_GETCHECK,0,0)==BST_CHECKED&&
   dialogExpanded.find(L"off (every sector)")!=dialogExpanded.npos,
   "a fresh offline capture reviews whole-sector copying with the live preference still on");
  job->worker.join();
  checkUi(job->result.success&&job->captureOptions.find(L"every sector")!=job->captureOptions.npos,
   "the fresh offline worker receives whole-sector settings");
  SendMessageW(host,WM_APP+1,0,0);waitHardware(host);
  testCaptureSource.clear();finalCaptureAnswer=0;ui::taskDialog=before;wimg::testThreads()=0;
  selectedCompression=comboIndex(wimg::Medium);SetWindowTextW(commentBox,L"");
  SetWindowTextW(destinationBox,oldDestination.c_str());resultShown=false;
 }
 checkUi(GetDlgItem(host,204)&&GetDlgItem(host,205),"image name and editable pattern controls must exist");
 checkUi(text(GetDlgItem(host,204)).empty()&&text(GetDlgItem(host,205))==image_naming::defaultPattern,"default image name and pattern");
 const std::vector<std::wstring> savedSnapshots{L"volume-1 snapshot-a",L"volume-2 snapshot-b"};
 const auto ownership=snapshot_record::contents(L"capture.wimg",L"source",savedSnapshots);
 unsigned deletes=0;const auto deleteOwned=[&]{++deletes;return true;};
 checkUi(!snapshot_record::withAuthorized(ownership,"",deleteOwned)&&
     !snapshot_record::withAuthorized(snapshot_record::contents(L"other.wimg",L"source",savedSnapshots),ownership,deleteOwned)&&
     !snapshot_record::withAuthorized(snapshot_record::contents(L"capture.wimg",L"source",{L"volume-1 snapshot-c"}),ownership,deleteOwned)&&!deletes,
     "Discard must refuse missing, differently bound or changed snapshot records before calling VSS");
 checkUi(snapshot_record::withAuthorized(ownership,ownership,deleteOwned)&&deletes==1,"Discard may call VSS for the recorded snapshot set");
 auto initialDestination=text(destinationBox);checkUi(initialDestination.rfind(L"C:\\Images\\",0)==0&&initialDestination.size()>20,"default image preview must use C Images without creating it");
 SetWindowTextW(GetDlgItem(host,205),L"{UNKNOWN}");checkUi(text(destinationBox).empty()&&!IsWindowEnabled(GetDlgItem(host,105)),"invalid naming pattern clears preview and blocks review");SetWindowTextW(GetDlgItem(host,205),image_naming::defaultPattern);
 auto idOf=[]{return fs::path(text(destinationBox)).filename().wstring().substr(0,8);};SYSTEMTIME today{};GetLocalTime(&today);wchar_t day[16]{};swprintf_s(day,L"-%04u-%02u-%02u",today.wYear,today.wMonth,today.wDay);const std::wstring stamp=day;
 SetWindowTextW(GetDlgItem(host,204),L"Bench");checkUi(fs::path(text(destinationBox)).parent_path()==fs::path(namingFolder)&&fs::path(text(destinationBox)).filename().wstring()==idOf()+L"-Bench"+stamp+L".wimg","a name adds no folder: the image is Name-date.wimg directly in the current folder");
 SetWindowTextW(GetDlgItem(host,205),L"{ID}-{NAME}");SetWindowTextW(GetDlgItem(host,204),L"Bench");auto stableId=fs::path(text(destinationBox)).filename().wstring().substr(0,8);SetWindowTextW(GetDlgItem(host,204),L"Bench2");checkUi(fs::path(text(destinationBox)).filename().wstring().substr(0,8)==stableId&&text(destinationBox).find(L"-Bench2.wimg")!=std::wstring::npos,"a typed {ID} pattern keeps the run ID");SetWindowTextW(GetDlgItem(host,205),image_naming::defaultPattern);SetWindowTextW(GetDlgItem(host,204),L"Bench");
 auto missingParent=fs::path(fullPath(L"build\\Clone20261026\\CloneTask"))/(L"NamingNeverCreated-"+std::to_wstring(GetCurrentProcessId()));auto customPath=(missingParent/L"manual.wimg").wstring();checkUi(GetFileAttributesW(missingParent.c_str())==INVALID_FILE_ATTRIBUTES,"naming fixture destination must not exist");SetWindowTextW(destinationBox,customPath.c_str());chooseOperation(host,2);checkUi(!(GetWindowLongPtrW(GetDlgItem(host,204),GWL_STYLE)&WS_VISIBLE)&&text(destinationBox).empty(),"verify hides naming and has its own reference field");chooseOperation(host,1);checkUi(text(destinationBox)==customPath,"switching from verify must preserve an explicitly edited full image path");chooseOperation(host,0);checkUi(mode()==1&&GetDlgItem(host,120)==nullptr,"Copy image is retired and cannot be selected");SetWindowTextW(GetDlgItem(host,204),L"Image");checkUi(fs::path(text(destinationBox)).parent_path()==missingParent,"name edits retain the current destination parent");
 checkUi(text(destinationBox).size()>5&&isWimgPath(text(destinationBox))&&isWimgPath(image_naming::filename(L"12345678",L"x",L"{ID}",SYSTEMTIME{2026,10,2,27})),"captures are named .wimg");
 chooseOperation(host,2);SetWindowTextW(sourceBox,fullPath(L"tests\\physical_clone_ui_tests.cpp").c_str());checkUi(preflight(host)&&review.find(L"raw disk image")!=std::wstring::npos,"verify reviews a non-Waymark file as a raw image");chooseOperation(host,1);start(host);checkUi(!job&&GetFileAttributesW(missingParent.c_str())==INVALID_FILE_ATTRIBUTES,"read-only start cannot create the planned image folder");checkUi(GetFileAttributesW(L"C:\\Images")==defaultFolderBefore,"startup and naming tests must not create C Images");
 {const auto folder=fs::path(fullPath(L"build"))/(L"UiNewFolder-"+std::to_wstring(GetCurrentProcessId()));const auto file=(folder/L"x.wimg").wstring();fs::remove_all(folder);const auto realDialog=ui::taskDialog;ui::taskDialog=fakeDialog;dialogsShown=0;dialogAnswer=IDCANCEL;
  checkUi(!prepareFolder(host,file)&&dialogsShown==1&&GetFileAttributesW(folder.c_str())==INVALID_FILE_ATTRIBUTES&&statusAll().find(L"Nothing was started")!=std::wstring::npos,"Cancel on Create folder starts nothing and leaves no folder behind");
  dialogAnswer=IDYES;dialogsShown=0;checkUi(prepareFolder(host,file)&&dialogsShown==1&&GetFileAttributesW(folder.c_str())!=INVALID_FILE_ATTRIBUTES,"Create folder makes the folder");
  dialogsShown=0;checkUi(prepareFolder(host,file)&&!dialogsShown,"an existing folder is not asked about");ui::taskDialog=realDialog;fs::remove_all(folder);}
 checkUi(GetDlgItem(host,110)==nullptr,"operation dropdown must be replaced");for(int i=1;i<5;++i){auto button=GetDlgItem(host,120+i);wchar_t name[32]{};GetClassNameW(button,name,32);checkUi(std::wstring(name)==L"Button"&&(GetWindowLongPtrW(button,GWL_STYLE)&WS_TABSTOP),"all operation buttons must support keyboard focus");chooseOperation(host,i);checkUi(mode()==i&&GetPropW(button,L"WaymarkPrimary"),"operation button selection must update mode and visible selected state");}
 chooseOperation(host,1);physical::Disk disk;disk.model=L"USB fixture";disk.bus=L"USB";disk.state.number=1;disk.state.bytes=256060514304ull;disk.state.running=false;disk.state.offline=false;disk.rawReadError=ERROR_ACCESS_DENIED;fakeList(disk);showHardwareSelection(host);
 SetWindowTextW(sourceBox,L"\\\\.\\PhysicalDrive99");showHardwareSelection(host);checkUi(text(sourceBox).empty(),"blocked hardware selection must clear a stale source path");
 checkUi(hardwareDisks.size()==1&&SendMessageW(diskCombo,CB_GETCOUNT,0,0)==1,"online inaccessible disk must remain visible");checkUi(!IsWindowEnabled(GetDlgItem(host,105))&&GetDlgItem(host,103)==nullptr,"online disk capture must be disabled; the redundant Use selected disk button is gone");auto reason=statusAll();checkUi(reason.substr(0,reason.find(L"Serial ")).find(L"Online")==std::wstring::npos&&reason.find(L"error 5")!=std::wstring::npos,"capture reads mounted disks, so only the access-denied reason is shown");checkUi(reason.find(L"error 5")<reason.find(L"Serial "),"imaging blockers must appear before scrollable hardware details");checkUi(physical::capacityLabel(256060514304ull)==L"256.1 GB"&&physical::capacityLabel(1000204886016ull)==L"1.0 TB","short hardware capacity must use readable units");
 hardwareDisks[0].state.offline=true;hardwareDisks[0].rawReadable=true;showHardwareSelection(host);checkUi(IsWindowEnabled(GetDlgItem(host,105)),"offline raw-readable source must become reviewable");checkUi(text(sourceBox)==L"\\\\.\\PhysicalDrive1","selected source disk path must match the visible hardware");
 checkUi(!(GetWindowLongPtrW(intelligentBox,GWL_STYLE)&WS_VISIBLE)&&!captureFreeSpace(&hardwareDisks[0],true),
   "offline capture hides and ignores the live preference");
 hardwareDisks[0].state.offline=false;showHardwareSelection(host);
 checkUi((GetWindowLongPtrW(intelligentBox,GWL_STYLE)&WS_VISIBLE)&&captureFreeSpace(&hardwareDisks[0],true)&&
   SendMessageW(intelligentBox,BM_GETCHECK,0,0)==BST_CHECKED,"returning to live preserves the preference");
 hardwareDisks[0].state.offline=true;
 hardwareDisks[0].state.number=2;showHardwareSelection(host);checkUi(text(sourceBox)==L"\\\\.\\PhysicalDrive2","capture selection must replace the previous source path automatically");
 {const auto folder=fs::path(fullPath(L"build"))/(L"UiNaming-"+std::to_wstring(GetCurrentProcessId()));fs::remove_all(folder);fs::create_directories(folder);auto nameOf=[&]{return fs::path(text(destinationBox)).filename().wstring();};
  SetWindowTextW(destinationBox,(folder/L"x.wimg").c_str());checkUi(namingFolder==folder.wstring(),"the destination box sets the naming folder");
  SetWindowTextW(GetDlgItem(host,204),L"");checkUi(nameOf()==idOf()+stamp+L".wimg"&&idOf().find_first_not_of(L"0123456789")==std::wstring::npos,"with an empty Name the file is just the image number");
  hardwareDisks[0].model=L"Card: A/B";SendMessageW(host,WM_COMMAND,MAKEWPARAM(104,CBN_SELCHANGE),0);checkUi(nameOf()==idOf()+stamp+L".wimg","the file name does not follow the disk model");
  SetWindowTextW(destinationBox,(folder/L"mine.wimg").c_str());hardwareDisks[0].model=L"Third";SendMessageW(host,WM_COMMAND,MAKEWPARAM(104,CBN_SELCHANGE),0);checkUi(nameOf()==L"mine.wimg","a destination chosen by hand is not renamed when another disk is selected");
  SetWindowTextW(GetDlgItem(host,204),L"Bench");{const auto id=idOf();std::ofstream((folder/(id+L"-Bench"+stamp+L".wimg")).c_str())<<'x';SetWindowTextW(GetDlgItem(host,204),L"");SetWindowTextW(GetDlgItem(host,204),L"Bench");checkUi(nameOf()==id+L"-Bench"+stamp+L"-2.wimg","an existing file with the same name gets -2");}
  SetWindowTextW(GetDlgItem(host,204),L"Bench");fs::remove_all(folder);}
 {
  jobRow.known=true;jobRow.parts.resize(1);jobRow.parts[0].length=8ull<<20;
  Result result;auto observed=std::make_shared<physical::Disk>();observed->parts=jobRow.parts;
  observed->parts[0].length=64ull<<20;result.destinationLayout=observed;
  chooseOperation(host,3);
  jobImage.clear();job=std::make_unique<Job>();job->result=result;job->done=true;SendMessageW(host,WM_APP+1,0,0);
  checkUi(jobRow.known&&jobRow.parts[0].length==64ull<<20&&jobRow.name==L"Observed destination","the completion row uses the read-back size");
  result.destinationLayout.reset();result.incomplete=true;
  job=std::make_unique<Job>();job->result=result;job->done=true;SendMessageW(host,WM_APP+1,0,0);
  checkUi(!jobRow.known&&jobRow.parts.empty()&&jobRow.detail.find(L"incomplete")!=jobRow.detail.npos,
   "an unavailable layout cannot show the preview as observed");
 }
 chooseOperation(host,3);checkUi(text(sourceBox).empty(),"switching operation must clear a stale hardware source");fakeList(disk);showHardwareSelection(host);checkUi(!IsWindowEnabled(GetDlgItem(host,105))&&statusAll().rfind(L"Source unavailable",0)==0&&statusAll().find(L"choose a destination disk")!=std::wstring::npos,"clone must remain disabled and ask for a destination");
 {
  physical::Reviewed target;
  target.to.model=L"Fixture clone target";target.to.serial=L"FIXTURE-CLONE-SERIAL";
  target.to.state.bytes=512000000000ull;target.to.state.number=9;
  reviewedClone=std::make_shared<physical::Reviewed>(std::move(target));
  const auto saved=ui::taskDialog;ui::taskDialog=fakeDialog;
  dialogsShown=0;dialogAnswer=100;
  checkUi(confirmStart(host,L"Fixture review",true)&&dialogsShown==2&&
          dialogContent.find(L"Fixture clone target")!=std::wstring::npos&&
          dialogContent.find(L"FIXTURE-CLONE-SERIAL")!=std::wstring::npos&&
          dialogContent.find(L"512.0 GB")!=std::wstring::npos,
          "classic Clone confirms the destination model, serial and capacity");
  ui::taskDialog=saved;resetReview(host);
 }
 const HWND cloneAction=GetDlgItem(host,105);
 checkUi(text(cloneAction)==L"Clone disk"&&GetPropW(cloneAction,L"WaymarkDanger")!=nullptr&&
         !IsWindowEnabled(cloneAction)&&!GetDlgItem(host,187)&&!GetDlgItem(host,188),
         "Classic Clone uses a danger action and requires a destination");
 checkUi(progressLine(1,512ull<<20,1024ull<<20,4000)==L"Copying 50% | 536 / 1073 MB | 134 MB/s | 4 s left | elapsed 4 s","progress line must show percent, speed and time left");start(host);checkUi(!job,"read-only preview must never start a write worker");
 checkUi(IsWindowVisible(GetDlgItem(host,112))||!IsWindowVisible(host),"live clone option must be offered in clone mode");SendMessageW(GetDlgItem(host,112),BM_SETCHECK,BST_CHECKED,0);hardwareDisks[0].rawReadable=true;hardwareDisks[0].state.offline=false;hardwareDisks[0].state.running=true;showHardwareSelection(host);checkUi(liveMode()&&text(statusBox).find(L"read from a snapshot taken at Start")!=std::wstring::npos,"live mode must accept an online running source that is raw-readable");
 hardwareDisks[0].parts={{1048576,104857600,L"EFI"},{105906176,1000000000,L"Data"}};{HDC dc=CreateCompatibleDC(nullptr);DRAWITEMSTRUCT item{};item.hDC=dc;item.CtlID=113;item.rcItem={0,0,600,60};drawMap(&item);DeleteDC(dc);}checkUi(GetDlgItem(host,113)!=nullptr,"clone screen must have a partition map");
 chooseOperation(host,1);checkUi(liveMode()&&!(GetWindowLongPtrW(GetDlgItem(host,112),GWL_STYLE)&WS_VISIBLE),"capture always reads mounted disks; there is no live checkbox to forget");
 fakeList(disk);hardwareDisks[0].rawReadable=true;hardwareDisks[0].state.offline=false;hardwareDisks[0].state.running=false;showHardwareSelection(host);checkUi(liveMode()&&IsWindowEnabled(GetDlgItem(host,105))&&statusHeadline==L"Ready to capture"&&text(statusBox).empty(),"live capture must accept a mounted raw-readable disk such as an SD card, and say only Ready to capture");checkUi(chosenLevel()==wimg::Medium,"Medium is the default");
 SendMessageW(host,WM_COMMAND,MAKEWPARAM(172,BN_CLICKED),0);checkUi(chosenLevel()==wimg::Low,"the second button selects Low");
 SendMessageW(host,WM_COMMAND,MAKEWPARAM(174,BN_CLICKED),0);checkUi(chosenLevel()==wimg::High,"the last button selects High");
 SendMessageW(host,WM_COMMAND,MAKEWPARAM(173,BN_CLICKED),0);
 const auto pathBefore=text(destinationBox);
 captureOnSource=+[](const fs::path&,DWORD){return true;};
 SetWindowTextW(destinationBox,(fixtureRoot/L"on-source.wimg").c_str());
 checkUi(statusHeadline==L"Choose a folder on another disk"&&!IsWindowEnabled(GetDlgItem(host,105)),
         "typing a same-disk destination immediately blocks Capture");
 captureOnSource=+[](const fs::path&,DWORD){return false;};
 SetWindowTextW(destinationBox,pathBefore.c_str());
 checkUi(compressionCaption(0,40ull<<30,5e6)!=compressionCaption(0,40ull<<30,100e6),
         "measured read throughput changes the compression time estimate");

 chooseOperation(host,2);checkUi(!liveMode()&&!(GetWindowLongPtrW(GetDlgItem(host,112),GWL_STYLE)&WS_VISIBLE),"verify has no live option");
 chooseOperation(host,4);SetWindowTextW(sourceBox,L"");checkUi(restoreStep==0&&(GetWindowLongPtrW(imagesList,GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(targetCombo,GWL_STYLE)&WS_VISIBLE)&&GetPropW(GetDlgItem(host,136),L"WaymarkDanger")==nullptr&&!IsWindowEnabled(GetDlgItem(host,136)),"restore starts in the image explorer; toolbar Restore needs an image");
 checkUi(GetDlgItem(host,136)&&text(GetDlgItem(host,136))==L"Restore"&&(GetWindowLongPtrW(GetDlgItem(host,136),GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(actionFooter,GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(GetDlgItem(host,105),GWL_STYLE)&WS_VISIBLE)&&text(GetDlgItem(host,167))==L"More"&&!GetPropW(GetDlgItem(host,131),L"WaymarkGlyphOnly")&&!GetPropW(GetDlgItem(host,133),L"WaymarkGlyphOnly"),"restore library has one Restore button in the toolbar and labeled library actions");
 {const auto raw=(fixtureRoot/L"reference.raw").wstring();{std::ofstream out(raw.c_str(),std::ios::binary);out<<std::string(1024,'\0');}
  SetWindowTextW(sourceBox,raw.c_str());setRestoreStep(host,1);
  checkUi(!IsWindowEnabled(verifyRestoreBox)&&text(verifyRestoreBox).find(L"no SHA-256")!=std::wstring::npos,"a raw image without a digest cannot enable pre-write verification");
  {std::ofstream out(sidecarPath(raw).c_str());out<<std::string(64,'a');}
  setRestoreStep(host,0);setRestoreStep(host,1);checkUi(IsWindowEnabled(verifyRestoreBox)&&SendMessageW(verifyRestoreBox,BM_GETCHECK,0,0)==BST_UNCHECKED,"a raw image with a digest offers opt-in verification");
  SendMessageW(partsBox,BM_SETCHECK,BST_CHECKED,0);imageLayout(host);checkUi(!(GetWindowLongPtrW(verifyRestoreBox,GWL_STYLE)&WS_VISIBLE),"partial restore does not offer whole-image verification");
  setRestoreStep(host,0);SetWindowTextW(sourceBox,L"");}
 {auto dialog=ui::taskDialog;ui::taskDialog=fakeDialog;dialogAnswer=100;reviewedClone=std::make_shared<physical::Reviewed>();
  reviewedClone->restore=true;reviewedClone->to.state.number=7;reviewedClone->to.parts={{512,4096,L"FAT32",L"Selected",L"",L"",0,2}};reviewedClone->ranges={{512,4096}};
  checkUi(confirmStart(host,L"",true)&&dialogInstruction.find(L"partitions")!=std::wstring::npos&&dialogContent.find(L"Disk 7")!=std::wstring::npos&&dialogContent.find(L"Selected")!=std::wstring::npos,"partial restore confirmation names the selected partitions and disk");
  reviewedClone.reset();ui::taskDialog=dialog;}
 SetWindowTextW(sourceBox,L"C:\\Images\\fixture.wimg");checkUi(IsWindowEnabled(GetDlgItem(host,136)),"choosing an image enables toolbar Restore");SendMessageW(host,WM_COMMAND,MAKEWPARAM(136,BN_CLICKED),0);checkUi(restoreStep==1&&!job&&!(GetWindowLongPtrW(GetDlgItem(host,136),GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(imagesList,GWL_STYLE)&WS_VISIBLE)&&(GetWindowLongPtrW(GetDlgItem(host,108),GWL_STYLE)&WS_VISIBLE),"toolbar Restore opens the destination step without writing anything");
 checkUi(mode()==4&&GetPropW(GetDlgItem(host,105),L"WaymarkDanger")!=nullptr&&text(GetDlgItem(host,105))==L"Overwrite disk and restore","restore is a destructive mode");checkUi((GetWindowLongPtrW(layoutTop,GWL_STYLE)&WS_VISIBLE)&&(GetWindowLongPtrW(targetCombo,GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(sourceLabel,GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(destinationBox,GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(sourceBox,GWL_STYLE)&WS_VISIBLE),"the destination step shows the image layout and a destination disk");
 {HDC dc=CreateCompatibleDC(nullptr);DRAWITEMSTRUCT item{};item.hDC=dc;item.CtlID=119;item.rcItem={0,0,700,100};drawMap(&item);item.CtlID=113;item.rcItem={0,0,700,210};drawMap(&item);DeleteDC(dc);}
 fakeList(disk);hardwareDisks[0].rawReadable=true;hardwareDisks[0].state.offline=true;hardwareDisks[0].state.running=false;SendMessageW(targetCombo,CB_ADDSTRING,0,(LPARAM)L"Fixture target");SendMessageW(targetCombo,CB_SETCURSEL,0,0);showHardwareSelection(host);checkUi(IsWindowEnabled(GetDlgItem(host,105))&&statusAll().rfind(L"Destination ready",0)==0,"an offline destination makes restore reviewable");
 imageBytes=1u<<20;imageParts={{512,4096,L"FAT32"}};checkUi(mapRows()[2].known&&mapRows()[2].tail==2,"preview shows old data kept beyond the image");checkUi(!IsWindowEnabled(GetDlgItem(host,118)),"Write zeros is unavailable until Erase disk is ticked");SendMessageW(GetDlgItem(host,117),BM_SETCHECK,BST_CHECKED,0);SendMessageW(host,WM_COMMAND,MAKEWPARAM(117,BN_CLICKED),0);checkUi(mapRows()[2].tail==3&&IsWindowEnabled(GetDlgItem(host,118))&&SendMessageW(GetDlgItem(host,118),BM_GETCHECK,0,0)==BST_UNCHECKED,"Erase disk alone removes old partitions; Write zeros stays off");SendMessageW(GetDlgItem(host,118),BM_SETCHECK,BST_CHECKED,0);checkUi(mapRows()[2].tail==1&&mapRows()[2].parts.size()==1,"Write zeros changes only the preview");checkUi(!job,"preview never starts work");
 {imageEntries.clear();ImageEntry one;one.folder=L"C:\\A";one.name=L"a.wimg";one.path=L"C:\\A\\a.wimg";imageEntries.push_back(one);one.name=L"b.wimg";one.path=L"C:\\A\\b.wimg";imageEntries.push_back(one);one.folder=L"C:\\B";one.name=L"c.wimg";one.path=L"C:\\B\\c.wimg";imageEntries.push_back(one);collapsedFolders.clear();fillImagesList();
  checkUi(ListView_GetItemCount(imagesList)==5&&imageRowParam(0)==-1&&imageRowParam(1)==0&&imageRowParam(3)==-2,"the image tree shows each folder row followed by its images");toggleFolderRow(0);checkUi(ListView_GetItemCount(imagesList)==3&&imageRowParam(1)==-2,"clicking a folder row collapses it");toggleFolderRow(0);checkUi(ListView_GetItemCount(imagesList)==5,"clicking it again expands it");
  auto key=[&](WORD vk){ListView_SetItemState(imagesList,0,LVIS_FOCUSED,LVIS_FOCUSED);NMLVKEYDOWN k{};k.hdr.hwndFrom=imagesList;k.hdr.code=LVN_KEYDOWN;k.wVKey=vk;imagesNotify(&k.hdr);return ListView_GetItemCount(imagesList);};
  checkUi(key(VK_RIGHT)==5&&key(VK_LEFT)==3&&key(VK_LEFT)==3&&key(VK_RIGHT)==5&&key(VK_RIGHT)==5,"Left collapses a folder and Right expands it; neither reverses the other");
  checkUi(key(VK_SPACE)==3&&key(VK_RETURN)==5,"Space and Enter still toggle a folder");
  ListView_SetItemState(imagesList,1,LVIS_SELECTED,LVIS_SELECTED);checkUi(text(sourceBox)==L"C:\\A\\a.wimg","selecting an image row picks that image");imageEntries.clear();}
 checkUi(GetDlgItem(host,107)==nullptr&&GetDlgItem(host,140)&&GetDlgItem(host,141),"Review is gone: Start checks and confirms; status has a banner and jobs a progress card");
 hardwareDisks[0].state.running=true;showHardwareSelection(host);checkUi(!IsWindowEnabled(GetDlgItem(host,105))&&statusAll().rfind(L"Destination unavailable",0)==0,"the running Windows disk is never a restore destination");start(host);checkUi(!job,"read-only preview never starts a restore");
 {chooseOperation(host,1);SetWindowTextW(destinationBox,customPath.c_str());job=std::make_unique<Job>();job->result.success=true;job->done=true;SendMessageW(host,WM_APP+1,0,0);
  checkUi(!job&&resultShown&&!text(destinationBox).empty()&&text(destinationBox)!=customPath&&isWimgPath(text(destinationBox)),"a finished capture gets a fresh file name for the next card");
  checkUi(IsWindowVisible(GetDlgItem(host,142))==IsWindowVisible(host)&&statusAll().rfind(L"Capture complete",0)==0,"the result view shows Done and the outcome");SendMessageW(host,WM_COMMAND,MAKEWPARAM(142,BN_CLICKED),0);checkUi(!resultShown,"Done returns to the form");}
 {auto root=fs::path(fullPath(L"build"))/(L"UiFolders-"+std::to_wstring(GetCurrentProcessId()));auto sub=(root/L"IVN9").wstring();fs::create_directories(sub);
  addImageFolder(root.wstring());checkUi(hasFolder(imageDirs(imageFolders(),savedFolders(L"Hidden")),sub),"an added folder lists its subfolders");
  removeImageFolder(sub);checkUi(!hasFolder(imageDirs(imageFolders(),savedFolders(L"Hidden")),sub)&&hasFolder(imageDirs(imageFolders(),savedFolders(L"Hidden")),root.wstring()),"Remove takes a found subfolder off the list");
  removeImageFolder(namingFolder);checkUi(hasFolder(savedFolders(L"Hidden"),namingFolder),"Remove also works for the default image folder");
  removeImageFolder(root.wstring());checkUi(!hasFolder(imageDirs(imageFolders(),savedFolders(L"Hidden")),root.wstring())&&!hasFolder(imageDirs(imageFolders(),savedFolders(L"Hidden")),sub),"Remove takes an added folder and what it found off the list");
  addImageFolder(root.wstring());checkUi(hasFolder(imageDirs(imageFolders(),savedFolders(L"Hidden")),root.wstring()),"Add folder brings a removed folder back");
  {const auto one=(root/L"a.wimg").wstring();removeImage(one);const auto hidden=savedFolders(L"Hidden");checkUi(hasFolder(hidden,one)&&!hasFolder(hidden,root.wstring())&&hasFolder(imageDirs(imageFolders(),hidden),root.wstring()),"Remove on an image hides only that image, not its folder");
   addImageFolder(root.wstring());checkUi(!hasFolder(savedFolders(L"Hidden"),one),"Add folder brings removed images in it back");}
  fs::remove_all(root);}
 {auto root=fs::path(fullPath(L"build"))/(L"UiDrop-"+std::to_wstring(GetCurrentProcessId()));fs::create_directories(root);auto make=[&](const wchar_t*name,size_t bytes){auto p=(root/name).wstring();std::vector<char> data(bytes,'\x5a');FILE*f=nullptr;_wfopen_s(&f,p.c_str(),L"wb");fwrite(data.data(),1,data.size(),f);fclose(f);return p;};
  auto image=make(L"card.wimg",64),notes=make(L"notes.txt",64),odd=make(L"odd.img",1000),whole=make(L"whole.img",1024);
  checkUi(droppable(image)&&!droppable(notes)&&!droppable(odd)&&droppable(whole)&&!droppable(root.wstring()),"only disk images can be dropped");
  auto before=savedFolders();size_t bytes=sizeof(DROPFILES)+(notes.size()+2)*sizeof(wchar_t);HGLOBAL g=GlobalAlloc(GHND,bytes);auto d=static_cast<DROPFILES*>(GlobalLock(g));d->pFiles=sizeof(DROPFILES);d->fWide=TRUE;memcpy(reinterpret_cast<BYTE*>(d)+sizeof(DROPFILES),notes.c_str(),notes.size()*sizeof(wchar_t));GlobalUnlock(g);
  SendMessageW(host,WM_DROPFILES,WPARAM(g),0);checkUi(savedFolders()==before&&statusHeadline.rfind(L"Not a disk image",0)==0,"a dropped text file changes nothing and says why");fs::remove_all(root);}
 {auto renders=[&](auto draw,int width,int height,int fromX){HDC screen=GetDC(nullptr);HDC dc=CreateCompatibleDC(screen);HBITMAP bitmap=CreateCompatibleBitmap(screen,width,height);auto old=SelectObject(dc,bitmap);DRAWITEMSTRUCT item{};item.hDC=dc;item.rcItem={0,0,width,height};ui::buffered(&item,draw);bool ink=false;
   for(int y=0;y<height&&!ink;++y)for(int x=fromX;x<width&&!ink;++x){COLORREF c=GetPixel(dc,x,y);ink=GetRValue(c)+GetGValue(c)+GetBValue(c)<330;}SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);ReleaseDC(nullptr,screen);return ink;};
  status(toneGood,L"Checks passed");checkUi(renders(drawBanner,ui::d(600),ui::d(44),ui::d(40)),"the banner paints its headline off-screen");
  restoreStep=1;checkUi(renders(drawStepper,ui::d(430),ui::d(32),ui::d(430)*3/4),"the stepper paints its third step");restoreStep=0;
  shown=Shown{};shown.done=1;shown.total=2;checkUi(renders(drawProgress,ui::d(700),ui::d(100),0),"the progress card paints its percentage");shown=Shown{};
  physical::Disk card;card.model=L"SD card fixture";card.bus=L"SD";card.state.number=3;card.state.bytes=7948206080ull;card.rawReadable=true;hardwareDisks.assign(1,card);
  checkUi(renders([](DRAWITEMSTRUCT*item){item->CtlID=104;item->itemID=0;item->itemState=0;drawDiskItem(item);},ui::d(700),ui::d(60),ui::d(40)),"a disk card paints its title");hardwareDisks.clear();}
 {auto keep=catalogue::reader;int reads=0;catalogue::cache().clear();
  catalogue::reader=[&](const std::wstring&,wimg::Summary&){++reads;return true;};
  // Build a WMCAT1 file independently of save() to check compatibility with older catalogues.
  constexpr uint32_t count=10000,version=wimg::Version,summaryBytes=sizeof(wimg::Summary);
  const uint64_t size=10,written=1;
  std::vector<char> bytes{'W','M','C','A','T','1',0,0};
  auto append=[&](const void* data,size_t len){
   auto first=static_cast<const char*>(data);bytes.insert(bytes.end(),first,first+len);
  };
  append(&version,4);append(&summaryBytes,4);append(&count,4);
  for(uint32_t i=0;i<count;++i){
   const auto path=L"X:\\image-"+std::to_wstring(i)+L".wimg";const auto chars=uint32_t(path.size());
   wimg::Summary old{};old.fileBytes=i+1;
   append(&chars,4);append(path.data(),chars*sizeof(wchar_t));append(&size,8);append(&written,8);append(&old,sizeof(old));
  }
  const auto path=(fixtureRoot/L"legacy-catalogue.bin").wstring();
  {std::ofstream file(path,std::ios::binary);file.write(bytes.data(),std::streamsize(bytes.size()));checkUi(bool(file),"write old catalogue fixture");}
  checkUi(catalogue::load(path)&&catalogue::cache().size()==count,"load a pre-existing 10,000-entry catalogue");
  wimg::Summary summary{};
  checkUi(catalogue::summary(L"x:\\IMAGE-9999.WIMG",size,written,summary)&&summary.fileBytes==10000,"read the old catalogue without rereading the image");
  auto elapsed=[&](const wchar_t* path){const auto begin=std::chrono::steady_clock::now();
   for(int j=0;j<10000;++j)catalogue::summary(path,10,1,summary);
   return std::chrono::steady_clock::now()-begin;};
  const auto first=elapsed(L"x:\\IMAGE-0.WIMG"),last=elapsed(L"x:\\IMAGE-9999.WIMG");
  checkUi(reads==0&&last<first*25,"10,000 cached paths have similar lookup work at either end of insertion order");
  catalogue::reader=keep;catalogue::cache().clear();}
 {int reads=0;auto keep=catalogue::reader;catalogue::cache().clear();catalogue::reader=[&](const std::wstring&,wimg::Summary&){++reads;return true;};wimg::Summary s;
  catalogue::summary(L"X:\\a.wimg",10,1,s);catalogue::summary(L"x:\\A.wimg",10,1,s);catalogue::summary(L"X:\\b.wimg",10,1,s);checkUi(reads==2,"an unchanged image is read once");
  catalogue::summary(L"X:\\a.wimg",10,2,s);checkUi(reads==3,"a changed write time is read again");
  catalogue::summary(L"X:\\a.wimg",11,2,s);checkUi(reads==4,"a changed size is read again");catalogue::reader=keep;catalogue::cache().clear();}
 {wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);const std::wstring dir=std::wstring(temp)+L"WmCatalogue-"+std::to_wstring(GetCurrentProcessId()),file=dir+L"\\image-catalogue.bin",kept=dir+L"\\kept.wimg",gone=dir+L"\\gone.wimg";CreateDirectoryW(dir.c_str(),nullptr);
  for(auto p:{kept,gone}){HANDLE h=CreateFileW(p.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);CloseHandle(h);}int reads=0;auto keep=catalogue::reader;catalogue::cache().clear();catalogue::reader=[&](const std::wstring&,wimg::Summary&out){++reads;out.fileBytes=4242;return true;};wimg::Summary s{};
  catalogue::summary(kept,10,1,s);catalogue::summary(gone,10,1,s);DeleteFileW(gone.c_str());checkUi(catalogue::save(file)&&GetFileAttributesW((file+L".tmp").c_str())==INVALID_FILE_ATTRIBUTES,"the catalogue is saved in one step");
  catalogue::cache().clear();checkUi(catalogue::load(file)&&catalogue::cache().size()==1&&catalogue::summary(kept,10,1,s)&&reads==2&&s.fileBytes==4242,"after a restart an unchanged image comes from the saved catalogue; deleted images are dropped");
  HANDLE h=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);DWORD w=0;WriteFile(h,"WMCAT1\0\0garbage",15,&w,nullptr);CloseHandle(h);catalogue::cache().clear();checkUi(!catalogue::load(file)&&catalogue::cache().empty(),"a damaged catalogue file is ignored");
  catalogue::reader=keep;catalogue::cache().clear();for(auto p:{file,kept})DeleteFileW(p.c_str());RemoveDirectoryW(dir.c_str());}
 {live::Volume v;v.letter=L"D:";v.label=L"WES7BOOT";const auto message=live::inUseOnRemovable(v);checkUi(message.find(L"D: (WES7BOOT) on this USB or SD drive is in use")==0&&message.find(live::releaseHint)!=std::wstring::npos,"a busy USB partition is named, with the release option");
  const bool wasJob=bool(job);if(!wasJob){status(toneBad,L"Capture failed",L"Could not lock or snapshot the source; nothing was written: "+message);wchar_t label[64]{};GetWindowTextW(fixButton,label,64);checkUi(fixRelease&&fixWanted&&!wcscmp(label,live::releaseHint),"the banner offers Release the drive and retry");status(toneInfo,L"Ready");checkUi(!fixRelease,"the release button goes away with the error");}}
 {physical::Disk d;d.model=L"USB fixture";d.bus=L"USB";d.state.number=1;d.state.bytes=256060514304ull;d.state.running=false;d.state.readOnly=false;d.state.offline=true;d.rawReadable=true;d.osKnown=true;
  auto running=d;running.state.running=true;running.state.offline=false;auto denied=d;denied.rawReadable=false;denied.rawReadError=ERROR_ACCESS_DENIED;auto mounted=d;mounted.state.offline=false;auto locked=d;locked.state.readOnly=true;
  checkUi(diskState(d,true,false).label==L"Can be overwritten"&&diskState(running,true,false).label==L"Windows disk"&&diskState(denied,false,true).label==L"Needs administrator","disk card states: target, Windows disk, access denied");
  checkUi(diskState(mounted,false,false).label==L"Tick Live clone"&&diskState(mounted,false,true).label==L"Ready"&&diskState(locked,true,false).label==L"Read-only"&&diskState(mounted,true,false).label==L"Can be overwritten","disk card states: Live hint, live ready, read-only, online target (locked at Start)");}
 {imageEntries.clear();ImageEntry e;e.folder=L"C:\\A";e.name=L"front.wimg";e.path=L"C:\\A\\front.wimg";wcscpy_s(e.info.header.comment,L"bus 4521 front IVN");e.info.trailer.sha256[0]=0xab;imageEntries.push_back(e);e.name=L"rear.wimg";e.path=L"C:\\A\\rear.wimg";wcscpy_s(e.info.header.comment,L"bus 4600 rear");imageEntries.push_back(e);collapsedFolders.clear();
  imageFilter=L"4521";fillImagesList();checkUi(ListView_GetItemCount(imagesList)==2&&imageRowParam(1)==0,"search keeps the matching image and its folder");
  imageFilter=L"zzz";fillImagesList();checkUi(ListView_GetItemCount(imagesList)==1&&imageRowParam(0)==LPARAM(INT_MIN),"no match shows one message row");imageFilter.clear();fillImagesList();checkUi(ListView_GetItemCount(imagesList)==3,"an empty search shows everything");
  {const auto kept=imageEntries;chooseOperation(host,4);imageEntries=kept;imageFilter.clear();fillImagesList();SetWindowTextW(sourceBox,L"C:\\A\\rear.wimg");checkUi(restoreStep==0&&IsWindowEnabled(GetDlgItem(host,136)),"a listed image enables toolbar Restore");
   imageFilter=L"4521";fillImagesList();checkUi(text(sourceBox).empty()&&!IsWindowEnabled(GetDlgItem(host,136)),"a search that hides the chosen image clears it, so Restore cannot act on a hidden image");
   SetWindowTextW(sourceBox,L"C:\\A\\front.wimg");fillImagesList();checkUi(text(sourceBox)==L"C:\\A\\front.wimg"&&IsWindowEnabled(GetDlgItem(host,136)),"a chosen image the search still shows stays chosen");
   SetWindowTextW(sourceBox,L"D:\\Elsewhere\\dropped.wimg");fillImagesList();checkUi(text(sourceBox)==L"D:\\Elsewhere\\dropped.wimg","a browsed or dropped image outside the list stays chosen");
   SetWindowTextW(sourceBox,L"");imageFilter.clear();fillImagesList();}
  ListView_SetItemState(imagesList,1,LVIS_SELECTED,LVIS_SELECTED);SendMessageW(host,WM_COMMAND,MAKEWPARAM(137,BN_CLICKED),0);
  checkUi(fixture::clipboard.find(L"front.wimg")==0&&fixture::clipboard.find(L"Disk SHA-256: ab")!=std::wstring::npos,"Copy details puts the name and SHA-256 on the clipboard");
  fixture::clipboard.clear();imageEntries[0].info.header.version=3;SendMessageW(host,WM_COMMAND,MAKEWPARAM(137,BN_CLICKED),0);
  checkUi(fixture::clipboard.find(L"Data SHA-256 (free space not included): ab")!=std::wstring::npos&&fixture::clipboard.find(L"Disk SHA-256")==std::wstring::npos,"a version-3 image says Data SHA-256");imageEntries.clear();}
 {chooseOperation(host,2);imageEntries.clear();ImageEntry e;e.folder=L"C:\\A";e.name=L"front-bus-4521-2026.wimg";e.path=L"C:\\A\\front-bus-4521-2026.wimg";wcscpy_s(e.info.header.comment,L"a comment that takes the rest");imageEntries.push_back(e);e.name=L"b.wimg";e.path=L"C:\\A\\b.wimg";imageEntries.push_back(e);collapsedFolders.clear();fillImagesList();
  RECT rc{};GetClientRect(imagesList,&rc);int total=0;for(int c=0;c<5;++c)total+=ListView_GetColumnWidth(imagesList,c);
  checkUi(rc.right>ui::d(400)&&ListView_GetColumnWidth(imagesList,0)>=ListView_GetStringWidth(imagesList,L"front-bus-4521-2026.wimg")&&ListView_GetColumnWidth(imagesList,1)<ListView_GetColumnWidth(imagesList,4)&&total<=rc.right&&total>=rc.right-1,"image columns fit their content, the last fills the rest, nothing scrolls sideways");
  const int narrowed=ListView_GetColumnWidth(imagesList,0);imageFilter=L"b.wimg";fillImagesList(false);checkUi(ListView_GetColumnWidth(imagesList,0)==narrowed,"typing in the search box does not move the columns");imageFilter.clear();imageEntries.clear();}
 {physical::Disk d;d.bus=L"SD";d.osKnown=true;d.state.running=false;auto usb=d;usb.bus=L"USB";auto fixed=d;fixed.bus=L"NVMe";auto system=usb;system.state.running=true;auto unknown=usb;unknown.osKnown=false;
  checkUi(ejectable(d)&&ejectable(usb)&&!ejectable(fixed)&&!ejectable(system)&&!ejectable(unknown),"only a captured card or USB disk is offered for ejection");}
 {chooseOperation(host,1);jobImage.clear();physical::Disk fixed;fixed.path=L"\\\\?\\fixed";fixed.model=L"Fixed fixture";fixed.bus=L"NVMe";fixed.state.number=0;fixed.state.bytes=1ull<<40;fixed.state.running=false;fixed.state.offline=false;fixed.rawReadable=true;
  auto sd=fixed;sd.path=L"\\\\?\\card";sd.model=L"SD fixture";sd.bus=L"SD";sd.state.number=3;sd.state.bytes=7948206080ull;fakeDisks={fixed};readHardware=+[]{return fakeDisks;};listOffline(host);waitHardware(host);fakeDisks={fixed,sd};devicesChanged(host);waitHardware(host);
  checkUi(SendMessageW(diskCombo,CB_GETCURSEL,0,0)==1&&statusHeadline.rfind(L"New card: Disk 3",0)==0&&!job,"a card that arrives is selected for capture; nothing starts");
  fakeDisks={fixed};devicesChanged(host);waitHardware(host);checkUi(SendMessageW(diskCombo,CB_GETCURSEL,0,0)==0&&hardwareDisks.size()==1,"a card that leaves drops out of the list");
  chooseOperation(host,3);auto spare=sd;spare.path=L"\\\\?\\spare";spare.state.number=4;fakeDisks={fixed,sd,spare};listOffline(host);waitHardware(host);SendMessageW(diskCombo,CB_SETCURSEL,1,0);SendMessageW(targetCombo,CB_SETCURSEL,2,0);
  SendMessageW(host,WM_COMMAND,MAKEWPARAM(112,BN_CLICKED),0);waitHardware(host);checkUi(SendMessageW(diskCombo,CB_GETCURSEL,0,0)==1&&SendMessageW(targetCombo,CB_GETCURSEL,0,0)==2,"switching Live keeps the chosen clone source and destination");
  fakeDisks={fixed,spare};listOffline(host);waitHardware(host);checkUi(SendMessageW(diskCombo,CB_GETCURSEL,0,0)==0&&SendMessageW(targetCombo,CB_GETCURSEL,0,0)==1,"a chosen source that disappears falls back to the first disk; the destination follows its disk");readHardware=+[]{return std::vector<physical::Disk>{};};}
 {chooseOperation(host,1);static std::atomic<bool> entered{false},release{false};
  static std::atomic<unsigned> scans{0};readHardware=+[]{auto sample=fakeDisks;if(++scans==1){entered=true;const auto deadline=GetTickCount64()+5000;while(!release&&GetTickCount64()<deadline)Sleep(1);}return sample;};
  listOffline(host);const auto deadline=GetTickCount64()+3000;while(!entered&&GetTickCount64()<deadline)Sleep(1);
  const bool gated=entered&&hardwareScan&&!hardwareScan->done&&!IsWindowEnabled(GetDlgItem(host,105));
  SendMessageW(host,WM_COMMAND,MAKEWPARAM(122,BN_CLICKED),0);release=true;waitHardware(host);
  checkUi(gated&&mode()==2&&hardwareDisks.empty()&&scans==1,"a gated scan keeps Start off and its completion cannot update Verify");
  readHardware=+[]{return std::vector<physical::Disk>{};};}
 {chooseOperation(host,4);restoreStep=1;SendMessageW(partsBox,BM_SETCHECK,BST_CHECKED,0);
  physical::Part a{512,512,L"NTFS",L"Image"},b{1024,512,L"EFI",L"Destination only"};a.number=1;a.imageIdentity="original";b.number=9;
  physical::Disk target;target.parts={a,b};target.parts[0].number=7;target.parts[0].letter=L"Q:";target.state.bytes=4096;
  hardwareDisks={target};SendMessageW(targetCombo,CB_ADDSTRING,0,(LPARAM)L"Fixture");SendMessageW(targetCombo,CB_SETCURSEL,0,0);
  imageBytes=4096;imageParts={a};fillParts({a},true);
  auto after=mapRows()[2];checkUi(after.known&&after.tail==0&&after.replaced.size()==1&&after.parts.size()==2&&after.parts[0].number==7&&after.parts[0].letter==L"Q:"&&after.parts[1].label==b.label,"only the matching tick is marked in the destination layout");
  ListView_SetCheckState(partsList,0,FALSE);checkUi(mapRows()[2].replaced.empty()&&mapRows()[2].parts.size()==2,"unticking removes the replacement mark only");
  auto moved=a;moved.start=1536;fillParts({moved},true);checkUi(mapRows()[2].unmatched&&!mapRows()[2].known,"a tick without an exact match has no result preview");
  fillParts({a},true);physical::Reviewed fresh;fresh.imageParts={moved};fresh.from.state.bytes=4096;
  checkUi(refreshChangedParts(fresh,tickedParts())&&partRows[0].start==1536&&!ListView_GetCheckState(partsList,0),"fresh partition map clears stale ticks");
  auto different=a;different.imageIdentity="different";checkUi(!physical::sameImageSelection({a},{different},{0}),"a different partition identity at the same range requires review");
  checkUi(!copyText(host,L"fixture",failClipboardLock),"an unavailable clipboard buffer is reported without copying");
  SendMessageW(partsBox,BM_SETCHECK,BST_UNCHECKED,0);}
 {chooseOperation(host,4);jobImage.clear();SetWindowTextW(sourceBox,L"C:\\fixture\\restore.wimg");job=std::make_unique<Job>();job->result.success=true;job->done=true;SendMessageW(host,WM_APP+1,0,0);
  const auto deadline=GetTickCount64()+5000;while(imageScan&&GetTickCount64()<deadline){finishImageScan(host);Sleep(1);}showHardwareSelection(host);
  checkUi(statusHeadline==L"Restore complete","a finished restore keeps its result when the image list refreshes");
  SendMessageW(host,WM_COMMAND,MAKEWPARAM(142,BN_CLICKED),0);checkUi(statusHeadline.rfind(L"Select",0)==0,"Done returns to choosing the image to restore");}
 {chooseOperation(host,1);jobImage.clear();SetWindowTextW(GetDlgItem(host,205),L"IVN-4521-{SEQ}");const unsigned before=captureSequence;wchar_t next[16];swprintf_s(next,L"-%03u.wimg",before+1);
  job=std::make_unique<Job>();job->result.success=true;job->done=true;SendMessageW(host,WM_APP+1,0,0);auto name=text(destinationBox);
  checkUi(captureSequence==before+1&&name.size()>9&&name.substr(name.size()-9)==next,"the next card is numbered {SEQ}+1");
  SendMessageW(host,WM_COMMAND,MAKEWPARAM(147,BN_CLICKED),0);checkUi(!resultShown&&statusHeadline==L"Insert the next card"&&text(GetDlgItem(host,205))==L"IVN-4521-{SEQ}","Capture next card keeps the pattern and waits for the card");SetWindowTextW(GetDlgItem(host,205),L"{ID}-{NAME}-{DATE}-{TIME}");}
 {jobImage.clear();keepAwake=recordAwake;job=std::make_unique<Job>();jobStarted(host);checkUi(lastAwake==(ES_CONTINUOUS|ES_SYSTEM_REQUIRED),"the PC stays awake while a job runs");
  job->result.success=true;job->done=true;SendMessageW(host,WM_APP+1,0,0);checkUi(lastAwake==ES_CONTINUOUS,"and may sleep again once it ends");keepAwake=SetThreadExecutionState;}
 {chooseOperation(host,2);auto root=fs::path(fullPath(L"build"))/(L"UiReport-"+std::to_wstring(GetCurrentProcessId()));fs::create_directories(root);jobImage=(root/L"card.wimg").wstring();
  Handle folder;pinReportFolder(folder,jobImage);
  auto finish=[&]{
   job=std::make_unique<Job>();pinReportFolder(job->reportFolder,jobImage);job->result.success=true;
   job->result.sha256=L"abc123";job->result.message=L"Disk serial PRIVATE-SERIAL";job->done=true;SendMessageW(host,WM_APP+1,0,0);
  };
  auto readAll=[](const fs::path&p){std::ifstream f(p,std::ios::binary);return std::string((std::istreambuf_iterator<char>(f)),std::istreambuf_iterator<char>());};
  static_assert(std::is_same_v<decltype(&savePinnedReport),bool(*)(const Handle&,const std::wstring&,const std::wstring&,const std::wstring&)>,
   "the sidecar writer offers create-only publication");
  const auto shortName=L"short-report.txt";
  const auto countFiles=[&]{return std::distance(fs::directory_iterator(root),fs::directory_iterator{});};
  const auto beforeShort=countFiles();
  reportWrite=shortReportWrite;
  checkUi(!savePinnedReport(folder,jobImage,shortName,L"partial report")&&GetLastError()==ERROR_WRITE_FAULT&&
   !fs::exists(root/shortName)&&countFiles()==beforeShort,"an actual short report write removes its staged sibling and publishes nothing");
  reportWrite=WriteFile;
  const auto old=root/L"card.wimg.report.txt";std::ofstream(old)<<"existing";
  checkUi(!savePinnedReport(folder,jobImage,old.filename().wstring(),L"replacement")&&readAll(old)=="existing",
   "create-only publication leaves an occupied name untouched");
  const auto other=root/L"other";fs::create_directory(other);
  checkUi(!savePinnedReport(folder,(other/L"card.wimg").wstring(),L"unexpected.txt",L"report")&&
   !fs::exists(other/L"unexpected.txt")&&!fs::exists(root/L"unexpected.txt"),"changed parent is refused");
  std::atomic<bool> first{false},second{false};
  auto publish=[&](std::atomic<bool>& success,int which){
   const auto leaf=nextReportName(jobImage);
   success=savePinnedReport(folder,jobImage,leaf,L"concurrent fixture "+std::to_wstring(which));
  };
  std::thread a([&]{publish(first,1);}),b([&]{publish(second,2);});a.join();b.join();
  checkUi(first&&second,"concurrent reports receive distinct names");
  report=L"WayDisk Verify";finish();finish();
  unsigned saved=0;
  for(const auto& entry:fs::directory_iterator(root)){
   const auto leaf=entry.path().filename().wstring();
   if(leaf.rfind(L"card.wimg.report-",0)!=0)continue;
   const auto body=readAll(entry.path());
   checkUi(body.find("PRIVATE-SERIAL")==std::string::npos,"automatic reports exclude disk serials");
   if(body.find("abc123")!=std::string::npos)++saved;
  }
  checkUi(saved==2&&readAll(old)=="existing"&&report.find(L"PRIVATE-SERIAL")==report.npos,"automatic and manual reports both omit identifying details");
  auto log=readAll(root/L"Waymark-activity-log.csv");
  checkUi(std::count(log.begin(),log.end(),'\n')==3&&log.rfind("Date,Operation",0)==0&&log.find("Verify,card.wimg,,")!=std::string::npos&&log.find("PRIVATE-SERIAL")==std::string::npos,"the bench log has one header and a line per job");
  SetFileAttributesW((root/L"Waymark-activity-log.csv").c_str(),FILE_ATTRIBUTE_READONLY);finish();
  checkUi(text(statusBox).find(L"activity row could not be saved")!=std::wstring::npos&&
   text(statusBox).find(L"report could not be saved")==std::wstring::npos,"report and activity errors are tracked independently");
  SetFileAttributesW((root/L"Waymark-activity-log.csv").c_str(),FILE_ATTRIBUTE_NORMAL);
  folder.close();jobImage.clear();fs::remove_all(root);}
 {chooseOperation(host,2);imageEntries.clear();ImageEntry one;one.folder=L"C:\\Q";one.name=L"a.wimg";one.path=L"C:\\Q\\a.wimg";imageEntries.push_back(one);one.name=L"b.wimg";one.path=L"C:\\Q\\b.wimg";imageEntries.push_back(one);imageFilter.clear();collapsedFolders.clear();fillImagesList();
  ListView_SetItemState(imagesList,0,LVIS_SELECTED,LVIS_SELECTED);checkUi(text(GetDlgItem(host,105))==L"Verify all 2 images"&&folderSelection().size()==2,"a folder row verifies the whole folder");
  batch=folderSelection();batchAt=0;batchOk=batchBad=0;batchLines.clear();job=std::make_unique<Job>();job->result.success=true;job->done=true;SendMessageW(host,WM_APP+1,0,0);
  checkUi(batch.empty()&&statusHeadline==L"1 intact, 1 failed"&&text(statusBox).find(L"could not start")!=std::wstring::npos,"the folder summary counts every image, including one that could not start");imageEntries.clear();}
 {chooseOperation(host,2);
  const auto folder=fixtureRoot/L"BatchVerify";fs::create_directories(folder);
  const auto a=(folder/L"first.raw").wstring(),b=(folder/L"second.raw").wstring();const auto log=folder/L"Waymark-activity-log.csv";
  std::ofstream(a)<<"first";std::ofstream(b)<<"second";std::ofstream(log)<<"existing activity";
  checkUi(SetFileAttributesW(log.c_str(),FILE_ATTRIBUTE_READONLY)!=FALSE,"block the first activity append");
  testVerifyFolder=folder;
  batch={a,b};batchAt=0;batchOk=batchBad=batchHashed=batchNotRun=0;batchLines.clear();
  jobImage=a;jobExport=false;report=L"";
  job=std::make_unique<Job>();pinReportFolder(job->reportFolder,a);job->result.success=true;job->done=true;
  reportWrite=shortReportWrite;
  SendMessageW(host,WM_APP+1,0,0);
  reportWrite=WriteFile;
  checkUi(job&&batchAt==1&&SetFileAttributesW(log.c_str(),FILE_ATTRIBUTE_NORMAL)!=FALSE,"the batch starts the second image after the first save failures");
  job->worker.join();
  checkUi(job->result.success,"second image verifies using the actual worker");
  SendMessageW(host,WM_APP+1,0,0);testVerifyFolder.clear();
  const auto screen=text(statusBox);
  for(const auto& summary:{screen,report}){
   const auto first=summary.find(L"first.raw (");
   const auto second=summary.find(L"second.raw",first);
   checkUi(first!=summary.npos&&second!=summary.npos&&summary.find(L"report save failed",first)<second&&
    summary.find(L"activity save failed",first)<second&&summary.find(L"save failed",second)==summary.npos,
    "the screen and manual report attach both failed saves only to the first image");
  }
 }
 {HDC screen=GetDC(nullptr);HDC dc=CreateCompatibleDC(screen);HBITMAP bitmap=CreateCompatibleBitmap(screen,ui::d(360),ui::d(28));auto old=SelectObject(dc,bitmap);SetWindowPos(eraseBox,nullptr,0,0,ui::d(360),ui::d(28),SWP_NOMOVE|SWP_NOZORDER);EnableWindow(eraseBox,TRUE);
  SendMessageW(eraseBox,BM_SETCHECK,BST_CHECKED,0);NMCUSTOMDRAW c{};c.hdr.hwndFrom=eraseBox;c.hdr.code=NM_CUSTOMDRAW;c.dwDrawStage=CDDS_PREPAINT;c.hdc=dc;LRESULT drawn=0;const bool handled=ui::customDraw(LPARAM(&c),drawn);bool accent=false;
  for(int x=0;x<ui::d(40)&&!accent;++x)for(int y=0;y<ui::d(28)&&!accent;++y)accent=GetPixel(dc,x,y)==ui::accent;SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);ReleaseDC(nullptr,screen);
  checkUi(handled&&drawn==CDRF_SKIPDEFAULT&&accent&&SendMessageW(eraseBox,BM_GETCHECK,0,0)==BST_CHECKED,"a ticked option draws as a switch in the accent colour and stays a checkbox");SendMessageW(eraseBox,BM_SETCHECK,BST_UNCHECKED,0);
  SetWindowPos(statusBox,nullptr,0,0,ui::d(500),ui::d(120),SWP_NOMOVE|SWP_NOZORDER);status(toneInfo,L"Short",L"One line.");const bool quiet=!(GetWindowLongPtrW(statusBox,GWL_STYLE)&WS_VSCROLL);std::wstring many;for(int i=0;i<60;++i)many+=L"line\r\n";status(toneInfo,L"Long",many);
  checkUi(quiet&&(GetWindowLongPtrW(statusBox,GWL_STYLE)&WS_VSCROLL),"the details box shows a scroll bar only when its text does not fit");}
 {const auto data=fixtureRoot/L"Waymark-Data",secondLocal=fixtureRoot/L"LocalAppData-migration";
  fs::create_directories(data/L"Runtime-test");fs::create_directories(secondLocal/L"Waymark");
  checkUi(SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",(fixtureRoot/L"Waymark.exe").c_str())&&
          SetEnvironmentVariableW(L"LOCALAPPDATA",secondLocal.c_str()),"select fresh portable settings");
  const auto cards=(data/L"Cards").wstring(),old=(data/L"Old").wstring(),legacy=(data/L"Legacy").wstring();
  const auto localSettings=secondLocal/L"Waymark"/L"settings.ini",oldSettings=data/L"settings.ini";
  checkUi(WritePrivateProfileStringW(L"NetworkDrivers",L"FirstStart",L"never",localSettings.c_str())&&
          WritePrivateProfileStringW(L"DiskImage",L"Folders",legacy.c_str(),oldSettings.c_str()),"seed existing local and portable settings");
  checkUi(savedFolders()==std::vector<std::wstring>{legacy},"migrate portable image folders even when WayNet created the settings file");
  addImageFolder(cards);removeImageFolder(old);wchar_t ini[32768]{};
  GetPrivateProfileStringW(L"NetworkDrivers",L"FirstStart",L"",ini,_countof(ini),localSettings.c_str());
  checkUi(std::wstring(ini)==L"never"&&savedFolders()==std::vector<std::wstring>{legacy,cards}&&
          savedFolders(L"Hidden")==std::vector<std::wstring>{old},"keep local WayNet and updated WayDisk settings together");
  GetPrivateProfileStringW(L"DiskImage",L"Folders",L"",ini,_countof(ini),oldSettings.c_str());
  checkUi(ini==legacy,"leave the old portable settings intact");
  checkUi(WritePrivateProfileStringW(L"DiskImage",L"Hidden",L"",localSettings.c_str())&&
          WritePrivateProfileStringW(L"DiskImage",L"Hidden",legacy.c_str(),oldSettings.c_str())&&
          savedFolders(L"Hidden").empty(),"an explicitly empty local key wins over the portable key");
  const auto blocked=fixtureRoot/L"blocked-profile";
  {std::ofstream file(blocked);file<<"not a directory";}
  checkUi(SetEnvironmentVariableW(L"LOCALAPPDATA",blocked.c_str())&&
          savedFolders()==std::vector<std::wstring>{legacy}&&migrationWarningPosted,
          "failed migration reads the portable folders and posts a save warning");
  checkUi(WritePrivateProfileStringW(L"NetworkDrivers",L"FirstStart",L"later",oldSettings.c_str()),
          "seed the portable WayNet decision");
  checkUi(!network_catalog::suppressFirstStart(L"",100)&&!network_catalog::suppressFirstStart(L"later",100)&&
          !network_catalog::suppressFirstStart(L"download",100)&&network_catalog::suppressFirstStart(L"never",100)&&
          network_catalog::suppressFirstStart(L"retry:200",100)&&!network_catalog::suppressFirstStart(L"retry:200",200),
          "WayNet only suppresses permanently for the explicit opt-out");
  const auto fallback=network_catalog::firstStartChoice(network_catalog::settings());
  checkUi(fallback.value==L"later"&&fallback.saveFailed,"WayNet reports the failed migration and reads the old decision");
  checkUi(network_catalog::firstStartChoice(localSettings).value==L"never","WayNet keeps the newer local decision");}
 checkUi(!registryWrites,"the fixture never attempts a host registry write");
 DestroyWindow(host);
 std::cout<<"PASS physical clone UI: four keyboard-focusable icon modes, visible blocked disks/reasons, strict offline eligibility, read-only start gate; no disk enumeration or writes\n";return 0;
 }catch(const std::exception&e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}


