#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include "../src/recovery_report.hpp"
#include "../src/windows_recovery_core.hpp"
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <functional>
#include <commdlg.h>
static HANDLE diagnosisGate=nullptr;static bool throwDiagnosis=false;
static HANDLE bcdGate=nullptr,bcdEntered=nullptr;
static std::wstring bcdRoot,bcdVolume,bcdFile,bcdToolFolder;
static bool remapped=false,remapOnConfirm=false,replaceDuringEdit=false,dirtyBcdEdit=false;
static unsigned bcdCalls=0;
static bool collideAtInstall=false;
static bool fixtureWinPE(){return !bcdRoot.empty();}
static UINT WINAPI fixtureSystemDirectory(LPWSTR path,UINT size){
 if(bcdToolFolder.empty())return GetSystemDirectoryW(path,size);
 return wcscpy_s(path,size,bcdToolFolder.c_str())==0?UINT(bcdToolFolder.size()):0;
}
static std::wstring fixtureStorePath(const std::wstring& root,bool uefi){
 if(!bcdRoot.empty()&&(root==bcdRoot||root==bcdVolume))
  return root+(uefi?bcdFile.substr(bcdRoot.size()):bcdFile.substr(bcdRoot.size())+L".bios");
 return Recovery::StorePath(root,uefi);
}
namespace fixture_journal {using namespace journal;
 inline std::wstring volumeId(const std::wstring& path){
  return !bcdRoot.empty()&&path==bcdRoot&&remapped?L"\\\\?\\Volume{00000000-0000-0000-0000-000000000000}\\":journal::volumeId(path);
 }
}
static bool fixtureBuildBcdEdits(Recovery::FileSystem& fs,Recovery::BcdEdit edit,const std::wstring& target,
 const std::wstring& root,bool uefi,const std::wstring& system,const std::wstring& listing,
 std::vector<Recovery::Command>& commands,std::wstring& error,const std::wstring& pinned);
static void writeFixture(const std::filesystem::path& path,const char* value);
static std::string readFixture(const std::filesystem::path& path);
static std::string bcdBytes(const char* text,bool dirty=false){
 std::string bytes(8192,'\0');
 bytes.replace(0,4,"regf");bytes[4]=1;bytes[8]=dirty?2:1;
 bytes.replace(4096,strlen(text),text);
 return bytes;
}
static void writeBcdFixture(const std::filesystem::path& path,const char* text,bool dirty=false){
 std::ofstream file(path,std::ios::binary);file<<bcdBytes(text,dirty);
}
namespace fixture_offline_windows {using namespace offline_windows;
 inline bool capture(const std::wstring&,const std::wstring& arguments,std::wstring& output,DWORD,DWORD* code){
  if(arguments.find(L" /enum ")!=std::wstring::npos){
   SetEvent(bcdEntered);WaitForSingleObject(bcdGate,900);output=L"fixture BCD listing";*code=0;return true;
  }
  const auto prefix=Recovery::Quote(L"/store")+L" "+L"\"";
  const auto end=arguments.find(L'\"',prefix.size());
  if(arguments.rfind(prefix,0)!=0||end==std::wstring::npos){*code=87;return true;}
  const auto copy=arguments.substr(prefix.size(),end-prefix.size());
  ++bcdCalls;
  if(bcdCalls==1){
   if(readFixture(copy)!=bcdBytes("reviewed bytes")){*code=87;return true;}
   if(replaceDuringEdit)writeBcdFixture(bcdFile,"changed by another tool");
   writeBcdFixture(copy,"edited fixture BCD",dirtyBcdEdit);
   *code=dirtyBcdEdit?ERROR_TIMEOUT:0;
  }else *code=replaceDuringEdit||collideAtInstall?0:5;
  return true;
 }
 inline std::vector<Check> diagnose(const std::wstring&,const Facts&,const std::wstring&){WaitForSingleObject(diagnosisGate,600);if(throwDiagnosis)throw std::runtime_error("fixture unavailable");return {{L"Fixture read-only check",L"Completed",Good}};}}
static int atomicReplaces=0;
static BOOL WINAPI fixtureFileInformation(HANDLE file,FILE_INFO_BY_HANDLE_CLASS kind,LPVOID info,DWORD size){
 if(kind==FileRenameInfoEx){
  if(collideAtInstall){SetLastError(ERROR_NOT_SUPPORTED);return FALSE;} /* as on FAT (the EFI partition): no one-step replace, so the two renames run */
  const BOOL replaced=SetFileInformationByHandle(file,kind,info,size);if(replaced)++atomicReplaces;return replaced;
 }
 if(collideAtInstall&&kind==FileRenameInfo){
  const auto* rename=static_cast<const FILE_RENAME_INFO*>(info);
  const std::wstring path(rename->FileName,rename->FileNameLength/sizeof(wchar_t));
  if(path==fixtureStorePath(bcdVolume,true)){
   collideAtInstall=false;
   writeBcdFixture(bcdFile,"installed by another tool");
  }
 }
 return SetFileInformationByHandle(file,kind,info,size);
}
static HANDLE planGate=nullptr,applyGate=nullptr,planEntered=nullptr,applyEntered=nullptr;
static std::filesystem::path restoreConfig;
static bool staleRestore=false,partialRestore=false;
static void writeFixture(const std::filesystem::path& path,const char* value){std::ofstream file(path,std::ios::binary);file<<value;}
static std::string readFixture(const std::filesystem::path& path){std::ifstream file(path,std::ios::binary);return {std::istreambuf_iterator<char>(file),{}};}
static BOOL WINAPI failMovingLog(LPCWSTR source,LPCWSTR target,DWORD flags){
 if(std::wstring(source).find(L".LOG1")==std::wstring::npos)return MoveFileExW(source,target,flags);
 CreateDirectoryW((restoreConfig/L"SOFTWARE").c_str(),nullptr);
 SetLastError(ERROR_ACCESS_DENIED);return FALSE;
}
namespace fixture_registry_restore {using namespace registry_restore;
 inline Plan plan(const std::wstring& windows,const std::wstring& source){
  if(planGate){SetEvent(planEntered);WaitForSingleObject(planGate,900);}
  return registry_restore::plan(windows,source);
 }
 inline bool apply(Plan& plan,const std::wstring& stamp,std::wstring& error){
  if(applyGate){SetEvent(applyEntered);WaitForSingleObject(applyGate,900);}
  return registry_restore::apply(plan,stamp,error,partialRestore?failMovingLog:MoveFileExW);
 }
}
static std::wstring exportTarget;
static BOOL WINAPI fixtureSaveName(LPOPENFILENAMEW save){
 if(exportTarget.empty())return FALSE;
 return wcscpy_s(save->lpstrFile,save->nMaxFile,exportTarget.c_str())==0;
}
#define GetSaveFileNameW fixtureSaveName
#define SetFileInformationByHandle fixtureFileInformation
#define GetSystemDirectoryW fixtureSystemDirectory
#define RecoveryWinPE fixtureWinPE
#define StorePath fixtureStorePath
#define journal fixture_journal
#define BuildBcdEdits fixtureBuildBcdEdits
#define offline_windows fixture_offline_windows
#define registry_restore fixture_registry_restore
#include "../src/windows_recovery.cpp"
#undef offline_windows
#undef registry_restore
#undef GetSaveFileNameW
#undef SetFileInformationByHandle
#undef GetSystemDirectoryW
#undef RecoveryWinPE
#undef StorePath
#undef journal
#undef BuildBcdEdits
#include <iostream>
static bool fixtureBuildBcdEdits(Recovery::FileSystem& files,Recovery::BcdEdit,const std::wstring& target,
 const std::wstring& root,bool,const std::wstring& system,const std::wstring& listing,
 std::vector<Recovery::Command>& commands,std::wstring& error,const std::wstring& pinned){
 Recovery::Target windows;
 std::wstring identity;
 if(listing!=L"fixture BCD listing"||!Recovery::ValidateWindows(files,target,windows,error)||!files.Identity(root,identity))return false;
 commands.clear();
 for(auto id:{L"{fixture-1}",L"{fixture-2}"})
  commands.push_back({system+L"\\bcdedit.exe",{L"/store",pinned,L"/delete",id},L"Remove fixture entry",windows.identity,identity});
 return true;
}
static void must(bool v,const char*why){if(!v)throw std::runtime_error(why);}
static void pumpUntil(const std::function<bool()>&done){const auto end=GetTickCount64()+3000;while(!done()&&GetTickCount64()<end){MsgWaitForMultipleObjects(0,nullptr,FALSE,20,QS_ALLINPUT);MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message!=WM_QUIT){TranslateMessage(&m);DispatchMessageW(&m);}}}must(done(),"worker result returned to UI");}
static int searches=0;
static LRESULT CALLBACK countSearch(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR){if(m==WM_COMMAND&&LOWORD(a)==30){++searches;return 0;}return DefSubclassProc(w,m,a,b);}
static int searchesForF5(HWND w,int at){searches=0;step=at;MSG key{};key.hwnd=w;key.message=WM_KEYDOWN;key.wParam=VK_F5;SetWindowSubclass(w,countSearch,931,0);routeRecoveryMessage(w,&key);RemoveWindowSubclass(w,countSearch,931);return searches;}
static HRESULT WINAPI restoreConfirm(const TASKDIALOGCONFIG* dialog,int* pressed,int*,BOOL*){
 if(!wcscmp(dialog->pszMainInstruction,L"Restore these registry files?")&&staleRestore){
  const auto backup=restoreConfig/L"RegBack"/L"SOFTWARE";
  std::filesystem::rename(backup,restoreConfig/L"old-backup");
  std::filesystem::copy_file(restoreConfig/L"old-backup",backup);
 }
 if(!wcscmp(dialog->pszMainInstruction,L"Change the boot configuration?")&&remapOnConfirm)remapped=true;
 *pressed=IDOK;return S_OK;
}
static void checkRestore(HWND host,int scenario){
 const auto base=std::filesystem::current_path()/(L"Waymark-Recovery-Restore-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(scenario));
 const auto windows=base/L"Windows";
 restoreConfig=windows/L"System32"/L"config";
 std::filesystem::create_directories(restoreConfig/L"RegBack");
 writeFixture(restoreConfig/L"SYSTEM","fixture system");
 writeFixture(windows/L"System32"/L"ntoskrnl.exe","fixture kernel");
 writeFixture(restoreConfig/L"SOFTWARE","damaged hive");
 writeFixture(restoreConfig/L"SOFTWARE.LOG1","original log");
 const auto backup=restoreConfig/L"RegBack"/L"SOFTWARE";
 HKEY hive{};
 must(RegLoadAppKeyW(backup.c_str(),&hive,KEY_ALL_ACCESS,REG_PROCESS_APPKEY,0)==ERROR_SUCCESS,"create a disposable backup hive");
 DWORD value=3;
 must(RegSetValueExW(hive,L"Fixture",0,REG_DWORD,reinterpret_cast<const BYTE*>(&value),sizeof(value))==ERROR_SUCCESS,"populate disposable backup");
 RegCloseKey(hive);
 staleRestore=scenario==0;partialRestore=scenario==1;
 planGate=CreateEventW(nullptr,TRUE,FALSE,nullptr);applyGate=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 planEntered=CreateEventW(nullptr,TRUE,FALSE,nullptr);applyEntered=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 ui::taskDialog=restoreConfirm;
 SetWindowTextW(targetEdit,windows.c_str());SetWindowTextW(sourceEdit,L"");SetWindowTextW(folderEdit,base.c_str());
 SendMessageW(modeCombo,CB_SETCURSEL,choiceOf(-3),0);setStep(host,2);
 const auto start=GetTickCount64();
 SendMessageW(host,WM_COMMAND,MAKEWPARAM(201,BN_CLICKED),0);
 must(GetTickCount64()-start<300&&repairJob&&WaitForSingleObject(planEntered,300)==WAIT_OBJECT_0,"restore planning starts off the UI thread");
 must(!IsWindowEnabled(GetDlgItem(host,201))&&!IsWindowEnabled(GetDlgItem(host,208)),"Start and Undo are disabled during planning");
 SendMessageW(host,WM_CLOSE,0,0);
 must(IsWindow(host)&&repairJob,"Close is guarded during planning");
 SetEvent(planGate);
 if(!staleRestore){
  pumpUntil([]{return WaitForSingleObject(applyEntered,0)==WAIT_OBJECT_0;});
  must(!IsWindowEnabled(GetDlgItem(host,201))&&!IsWindowEnabled(GetDlgItem(host,208)),"Start and Undo stay disabled during apply");
  SendMessageW(host,WM_COMMAND,MAKEWPARAM(208,BN_CLICKED),0);
  SendMessageW(host,WM_CLOSE,0,0);
  must(IsWindow(host)&&repairJob&&session.empty(),"Close and queued Undo wait for the worker journal");
  SetEvent(applyGate);
 }
 pumpUntil([]{return !repairJob;});
 if(staleRestore){
  must(tone==3&&text(statusLabel).find(L"changed after review")!=std::wstring::npos&&session.empty()&&
   readFixture(restoreConfig/L"SOFTWARE")=="damaged hive"&&WaitForSingleObject(applyEntered,0)==WAIT_TIMEOUT,
   "replacing the backup after review blocks apply");
 }else if(partialRestore){
  must(tone==3&&session.size()==1&&journal::undoable(session)==1&&std::filesystem::is_directory(restoreConfig/L"SOFTWARE"),
   "a failed rollback leaves a journal after the worker completes");
  std::filesystem::remove(restoreConfig/L"SOFTWARE");
  SendMessageW(host,WM_COMMAND,MAKEWPARAM(208,BN_CLICKED),0);
  must(session[0].undone&&readFixture(restoreConfig/L"SOFTWARE")=="damaged hive"&&readFixture(restoreConfig/L"SOFTWARE.LOG1")=="original log",
   "Undo restores the original hive and leaves the untouched log in place");
 }else{
  must(tone==1&&session.size()==1&&readFixture(restoreConfig/L"SOFTWARE")==readFixture(backup)&&!std::filesystem::exists(restoreConfig/L"SOFTWARE.LOG1"),
   "worker installs the staged bytes and saves the success journal");
  SendMessageW(host,WM_COMMAND,MAKEWPARAM(208,BN_CLICKED),0);
  must(session[0].undone&&readFixture(restoreConfig/L"SOFTWARE")=="damaged hive"&&readFixture(restoreConfig/L"SOFTWARE.LOG1")=="original log",
   "Undo restores a hive and log after successful apply");
 }
 for(auto h:{planGate,applyGate,planEntered,applyEntered})CloseHandle(h);
 planGate=applyGate=planEntered=applyEntered=nullptr;
 ui::taskDialog=TaskDialogIndirect;
 session.clear();sessionReport={};sessionPath.clear();reportPath.clear();runs.clear();
 std::filesystem::remove_all(base);
}
static void checkRepairCleanup(HWND host){
 const auto entered=CreateEventW(nullptr,TRUE,FALSE,nullptr),release=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 const auto finished=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 must(entered&&release&&finished,"create repair cleanup events");
 auto job=std::make_shared<RepairJob>();
 auto cleanup=std::shared_ptr<void>(nullptr,[entered,release,finished](void*){
  SetEvent(entered);WaitForSingleObject(release,1000);SetEvent(finished);
 });
 must(startRepair(host,job,[cleanup=std::move(cleanup)](RepairJob&){}),"start cleanup fixture");
 const bool reached=WaitForSingleObject(entered,500)==WAIT_OBJECT_0;
 const bool published=job->done.load();
 SetEvent(release);
 must(WaitForSingleObject(finished,1500)==WAIT_OBJECT_0,"cleanup fixture finished");
 pumpUntil([]{return !repairJob;});
 CloseHandle(entered);CloseHandle(release);CloseHandle(finished);
 must(reached&&!published,"worker completion waits for cleanup of captured state");
}
static void checkBcd(HWND host,int scenario){
 const bool reassign=scenario==0;
 replaceDuringEdit=scenario==1;dirtyBcdEdit=scenario==3;collideAtInstall=scenario==4;
 const auto base=std::filesystem::current_path()/(L"Waymark-Recovery-BCD-"+std::to_wstring(GetCurrentProcessId()));
 const auto windows=base/L"Windows",config=windows/L"System32"/L"config";
 std::filesystem::create_directories(config);std::filesystem::create_directory(base/L"Tools");
 writeFixture(config/L"SYSTEM","fixture system");writeFixture(windows/L"System32"/L"ntoskrnl.exe","fixture kernel");
 bcdRoot=base.root_path().wstring();bcdVolume=journal::volumeId(bcdRoot);
 bcdToolFolder=(base/L"Tools").wstring();writeFixture(base/L"Tools"/L"bcdedit.exe","fixture only");
 bcdFile=(base/L"BCD").wstring();writeBcdFixture(bcdFile,"reviewed bytes");
 bcdGate=CreateEventW(nullptr,TRUE,FALSE,nullptr);bcdEntered=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 bcdCalls=0;atomicReplaces=0;remapOnConfirm=reassign;remapped=false;
 ui::taskDialog=restoreConfirm;
 SetWindowTextW(targetEdit,windows.c_str());SetWindowTextW(sourceEdit,bcdRoot.c_str());SetWindowTextW(folderEdit,base.c_str());
 SendMessageW(modeCombo,CB_SETCURSEL,choiceOf(-6),0);setStep(host,2);
 const auto start=GetTickCount64();
 SendMessageW(host,WM_COMMAND,MAKEWPARAM(201,BN_CLICKED),0);
 must(GetTickCount64()-start<300&&repairJob&&WaitForSingleObject(bcdEntered,500)==WAIT_OBJECT_0,"BCD enumeration starts off the UI thread");
 SendMessageW(host,WM_CLOSE,0,0);
 must(IsWindow(host)&&!IsWindowEnabled(GetDlgItem(host,201))&&!IsWindowEnabled(GetDlgItem(host,208)),"BCD review guards Start, Undo and Close");
 SetEvent(bcdGate);
 pumpUntil([]{return !repairJob;});
 if(reassign){
  must(!bcdCalls&&session.empty()&&readFixture(bcdFile)==bcdBytes("reviewed bytes")&&text(statusLabel).find(L"changed after review")!=std::wstring::npos,
   "reassigning the reviewed boot letter blocks all writes");
 }else if(replaceDuringEdit){
  must(bcdCalls==2&&session.empty()&&readFixture(bcdFile)==bcdBytes("changed by another tool")&&
   text(statusLabel).find(L"changed after review")!=std::wstring::npos,
   "a BCD changed during editing survives and gets no Undo entry");
 }else if(dirtyBcdEdit){
  must(bcdCalls==1&&tone==3&&session.empty()&&readFixture(bcdFile)==bcdBytes("reviewed bytes"),
   "a timed-out BCD edit cannot publish a private hive that needs its logs");
 }else if(scenario==4){
  bool kept=false;
  for(const auto& item:std::filesystem::directory_iterator(base))
   if(item.path().filename().wstring().rfind(L"BCD.before-",0)==0)kept=readFixture(item.path())==bcdBytes("reviewed bytes");
  must(bcdCalls==2&&session.empty()&&kept&&readFixture(bcdFile)==bcdBytes("installed by another tool")&&
   text(statusLabel).find(L"changed during installation")!=std::wstring::npos,
   "a BCD created during installation survives and the reviewed original is retained");
 }else{
  must(bcdCalls==2&&tone==3&&session.size()==1&&readFixture(bcdFile)==bcdBytes("edited fixture BCD"),
   "a later BCD command failure keeps the original store backup");
  {bool leftover=false;for(const auto& item:std::filesystem::directory_iterator(base))leftover=leftover||item.path().filename().wstring().rfind(L"BCD.",0)==0;
   must(atomicReplaces==1&&!leftover,"on NTFS the edited store replaces the live one in one step, so the store is never missing");}
  must(session[0].files.size()==1,"journal records one saved BCD store");
  const auto& saved=session[0].files.front().first;
  must(journal::guidPath(saved)&&readFixture(saved)==bcdBytes("reviewed bytes"),"BCD Undo reads the original bytes through the report volume GUID");
  SendMessageW(host,WM_COMMAND,MAKEWPARAM(208,BN_CLICKED),0);
  must(session[0].undone&&readFixture(bcdFile)==bcdBytes("reviewed bytes"),"BCD Undo restores the reviewed bytes on the pinned volume");
 }
 CloseHandle(bcdGate);CloseHandle(bcdEntered);bcdGate=bcdEntered=nullptr;
 remapped=remapOnConfirm=replaceDuringEdit=dirtyBcdEdit=collideAtInstall=false;bcdRoot.clear();bcdVolume.clear();bcdToolFolder.clear();bcdFile.clear();
 ui::taskDialog=TaskDialogIndirect;session.clear();sessionReport={};sessionPath.clear();reportPath.clear();runs.clear();
 std::filesystem::remove_all(base);
}
int main(){try{diagnosisGate=CreateEventW(nullptr,TRUE,FALSE,nullptr);WNDCLASSW c{};c.hInstance=GetModuleHandleW(nullptr);c.lpfnWndProc=proc;c.lpszClassName=L"WaymarkRecoveryAsyncFixture";RegisterClassW(&c);
 for(int scenario:{0,1,2}){throwDiagnosis=scenario==1;ResetEvent(diagnosisGate);auto host=CreateWindowW(c.lpszClassName,L"Fixture",WS_POPUP,0,0,980,780,nullptr,nullptr,c.hInstance,nullptr);MSG pending{};while(PeekMessageW(&pending,host,WM_APP+5,WM_APP+5,PM_REMOVE)){}installs={{L"Z:\\Windows",{},false,false}};installs[0].facts.product=L"Fixture Windows";fillInstalls();SendMessageW(installList,LB_SETCURSEL,0,0);chooseInstall(host);const auto start=GetTickCount64();setStep(host,1);must(GetTickCount64()-start<200,"diagnosis must return without blocking the UI");must(!IsWindowEnabled(GetDlgItem(host,205))&&!IsWindowEnabled(GetDlgItem(host,207)),"navigation and repeat checks disabled while diagnosing");SendMessageW(host,WM_COMMAND,MAKEWPARAM(205,BN_CLICKED),0);must(step==1,"queued Next command cannot leave active diagnosis");
  if(scenario==2){SendMessageW(host,WM_CLOSE,0,0);must(IsWindow(host),"close waits for active read-only worker cleanup");SetEvent(diagnosisGate);pumpUntil([&]{return !IsWindow(host);});}
  else{SetEvent(diagnosisGate);pumpUntil([&]{return IsWindowEnabled(GetDlgItem(host,207))!=FALSE;});if(scenario==0)must(SendMessageW(checkList,LB_GETCOUNT,0,0)==1&&tone==1,"successful diagnosis populates checks");else must(tone>=2&&SendMessageW(checkList,LB_GETCOUNT,0,0)==0,"failure clears old checks and explains failure");
   if(scenario==0){must(searchesForF5(host,1)==0,"F5 on Diagnose keeps the chosen Windows");must(searchesForF5(host,2)==0,"F5 on Repair keeps the chosen Windows");must(searchesForF5(host,0)==1,"F5 on the Windows step looks again");}
   if(scenario==0){
    auto root=std::filesystem::current_path()/(L"Waymark-Recovery-UI-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    std::filesystem::create_directory(root);
    reportPath=(root/L"command.txt").wstring();
    must(recovery_report::save(reportPath,L"Command output"),"fixture command report created");
    step=2;
    SetWindowTextW(folderEdit,(root/L"missing").c_str());
    runs.push_back(L"Fixture command returned");
    saveSession();
    recoveryLayout(host);
    say(1,L"Command finished.");
    must(sessionReport.pending&&sessionReport.latest.find(L"Fixture command returned")!=std::wstring::npos,"failed summary is retained in memory");
    must((GetWindowLongW(GetDlgItem(host,204),GWL_STYLE)&WS_VISIBLE)!=0&&text(GetDlgItem(host,204))==L"Export session report","failed summary enables export");
    must(IsWindowEnabled(GetDlgItem(host,202))&&sessionReport.openPath(reportPath)==reportPath,"command report is still available");
    must(text(statusLabel).find(L"could not be saved")!=std::wstring::npos,"banner explains failed summary");
    exportTarget=(root/L"exported.txt").wstring();
    SendMessageW(host,WM_COMMAND,MAKEWPARAM(204,BN_CLICKED),0);
    must(!sessionReport.pending&&sessionReport.savedPath==exportTarget&&report_io::Tail(exportTarget).find(L"Fixture command returned")!=std::wstring::npos,"Export writes the newest summary after an automatic save failure");
    std::filesystem::remove(exportTarget);
    exportTarget.clear();
    SetWindowTextW(folderEdit,root.c_str());
    saveSession();
    recoveryLayout(host);
    must(!sessionReport.pending&&std::filesystem::exists(sessionReport.savedPath),"summary can be saved after selecting a writable folder");
    std::filesystem::remove(sessionReport.savedPath);
    std::filesystem::remove(reportPath);
    std::filesystem::remove(root);
    sessionReport={};sessionPath.clear();reportPath.clear();runs.clear();
   }
   DestroyWindow(host);}
 }
 const auto oldBenchKey=bench_log::key();bench_log::key()=L"Software\\Waymark\\RecoveryAsyncTests";
 for(int scenario:{0,1,2}){
  auto host=CreateWindowW(c.lpszClassName,L"Fixture",WS_POPUP,0,0,980,780,nullptr,nullptr,c.hInstance,nullptr);
  MSG posted{};while(PeekMessageW(&posted,host,WM_APP+5,WM_APP+5,PM_REMOVE)){}
  checkRestore(host,scenario);DestroyWindow(host);
 }
 for(int scenario:{0,1,2,3,4}){
  auto host=CreateWindowW(c.lpszClassName,L"Fixture",WS_POPUP,0,0,980,780,nullptr,nullptr,c.hInstance,nullptr);
  MSG posted{};while(PeekMessageW(&posted,host,WM_APP+5,WM_APP+5,PM_REMOVE)){}
  if(scenario==2)checkRepairCleanup(host);
  checkBcd(host,scenario);DestroyWindow(host);
 }
 {
  auto host=CreateWindowW(c.lpszClassName,L"Fixture",WS_POPUP,0,0,980,780,nullptr,nullptr,c.hInstance,nullptr);
  MSG posted{};while(PeekMessageW(&posted,host,WM_APP+5,WM_APP+5,PM_REMOVE)){}
  child=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  must(host&&child,"create inert child lifecycle fixture");
  freshStore=L"Z:\\SyntheticFixture\\BCD";
  freshFiles=std::make_unique<journal::BcdRebuildFiles>();
  SendMessageW(host,WM_CLOSE,0,0);
  must(IsWindow(host),"close stays guarded while the child runs");
  CloseHandle(child);child=nullptr;
  SendMessageW(host,WM_CLOSE,0,0);
  must(!IsWindow(host)&&freshFiles,"close is allowed after the child exits with a pending journal");
  freshFiles.reset();freshStore.clear();
 }
 RegDeleteTreeW(HKEY_CURRENT_USER,bench_log::key().c_str());bench_log::key()=oldBenchKey;
 CloseHandle(diagnosisGate);std::cout<<"PASS asynchronous Recovery diagnosis, BCD edits and registry restore, stale review, partial rollback and guarded close\n";return 0;
 }catch(const std::exception&e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
