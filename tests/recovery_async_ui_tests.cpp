#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include "../src/recovery_report.hpp"
#include "../src/windows_recovery_core.hpp"
#include "../src/windows_boot.hpp"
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
static bool fatFallback=false,basicData=false,interruptBcd=false;
static std::wstring fixtureVolumeDevice;
static HANDLE volumeFlushHandle=INVALID_HANDLE_VALUE;
static unsigned failVolumeFlush=0;
struct FlushState {bool marker,live,kept;};
static std::vector<FlushState> volumeFlushes;
static std::filesystem::path bootDisk,bootVolume;
static std::wstring bootDetailRoot;
static int bootFlushFailure=0,bootLaunches=0;
static bool changeBootAfterBackup=false;
static std::vector<std::wstring> bootFlushes;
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
namespace fixture_journal {
 using journal::BcdResult;
 using journal::BcdDecision;
 using journal::parseBcdRecord;
 using journal::recoverBcdRebuild;
 using journal::bcdMarker;
 using journal::publishBcdMarker;
 using journal::atGuidPath;
 using journal::backupFile;
 using journal::backupTree;
 using journal::BcdFile;
 using journal::beginBcdRebuild;
 using journal::bootRootFiles;
 using journal::Entry;
 using journal::Files;
 using journal::finishBootRepair;
 using journal::guidPath;
 using journal::Permanent;
 using journal::pin;
 using journal::Registry;
 using journal::undo;
 using journal::undoable;
 struct BcdRebuildFiles:journal::BcdRebuildFiles {
  std::string partitionIdentity(const std::wstring& store)const{
   return store==fixtureStorePath(bcdVolume,true)?"fixture-partition":journal::BcdRebuildFiles::partitionIdentity(store);
  }
 };
 inline std::wstring volumeId(const std::wstring& path){
  return !bcdRoot.empty()&&path==bcdRoot&&remapped?L"\\\\?\\Volume{00000000-0000-0000-0000-000000000000}\\":journal::volumeId(path);
 }
}
static bool fixtureBuildBcdEdits(Recovery::FileSystem& fs,Recovery::BcdEdit edit,const std::wstring& target,
 const std::wstring& root,bool uefi,const std::wstring& system,const std::wstring& listing,
 std::vector<Recovery::Command>& commands,std::wstring& error,const std::wstring& pinned);
static void writeFixture(const std::filesystem::path& path,const char* value);
static std::string readFixture(const std::filesystem::path& path);
struct FixtureBootCodeTarget {
 HANDLE disk=INVALID_HANDLE_VALUE,volume=INVALID_HANDLE_VALUE;
 explicit FixtureBootCodeTarget(const std::wstring& root){
  if(root.empty()||bootDisk.empty())return;
  disk=CreateFileW(bootDisk.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
  volume=CreateFileW(bootVolume.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
 }
 ~FixtureBootCodeTarget(){if(disk!=INVALID_HANDLE_VALUE)CloseHandle(disk);if(volume!=INVALID_HANDLE_VALUE)CloseHandle(volume);}
 bool read(const std::wstring& root,Recovery::BootCodeIdentity& identity)const{
  if(root!=bcdRoot||disk==INVALID_HANDLE_VALUE||volume==INVALID_HANDLE_VALUE)return false;
  identity={L"fixture-volume",{2,4096,"fixture-serial"},11,1,512,2048,7,29};
  if(changeBootAfterBackup&&bootFlushes.size()==2)identity.offset+=512;
  return true;
 }
};
static bool fixtureBootPartition(const std::wstring& root,const std::wstring&,bool uefi,std::wstring&){
 return !bootDisk.empty()&&root==bcdRoot&&!uefi;
}
static BOOL WINAPI fixtureLaunch(LPCWSTR tool,LPWSTR,LPSECURITY_ATTRIBUTES,LPSECURITY_ATTRIBUTES,BOOL,DWORD,
 LPVOID,LPCWSTR,LPSTARTUPINFOW,LPPROCESS_INFORMATION){
 if(tool&&std::wstring(tool)==bcdToolFolder+L"\\bootsect.exe")++bootLaunches;
 SetLastError(ERROR_NOT_SUPPORTED);
 return FALSE;
}
static HANDLE WINAPI fixtureCreateFile(LPCWSTR path,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES security,
 DWORD mode,DWORD flags,HANDLE parent){
 if(!bcdVolume.empty()&&path==bcdVolume.substr(0,bcdVolume.size()-1)){
  if(fixtureVolumeDevice.empty()){SetLastError(ERROR_ACCESS_DENIED);return INVALID_HANDLE_VALUE;}
  const auto handle=CreateFileW(fixtureVolumeDevice.c_str(),access,share,security,mode,flags,parent);
  if(access&GENERIC_WRITE)volumeFlushHandle=handle;
  return handle;
 }
 return CreateFileW(path,access,share,security,mode,flags,parent);
}
static BOOL WINAPI fixtureFlush(HANDLE file){
 if(fatFallback&&file==volumeFlushHandle){
  const auto present=[](const std::wstring& path){
   return GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES||GetLastError()==ERROR_SHARING_VIOLATION;
  };
  bool kept=false;
  for(const auto& item:std::filesystem::directory_iterator(std::filesystem::path(bcdFile).parent_path()))
   kept=kept||item.path().filename().wstring().rfind(L"BCD.waymark-old-",0)==0;
  volumeFlushes.push_back({present(journal::bcdMarker(bcdFile)),present(bcdFile),kept});
  if(volumeFlushes.size()==failVolumeFlush){SetLastError(ERROR_WRITE_FAULT);return FALSE;}
 }
 if(!bootDisk.empty()){
  wchar_t name[32768]{};
  if(GetFinalPathNameByHandleW(file,name,_countof(name),FILE_NAME_NORMALIZED)){
   const auto path=std::filesystem::path(name).filename().wstring();
   if(path.find(L".disk-first-4k")!=path.npos||path.find(L".bootsector-first-4k")!=path.npos){
    bootFlushes.push_back(path);
    if(static_cast<int>(bootFlushes.size())==bootFlushFailure){SetLastError(ERROR_WRITE_FAULT);return FALSE;}
   }
  }
 }
 return FlushFileBuffers(file);
}
static BOOL WINAPI fixtureVolumeInformation(LPCWSTR volume,LPWSTR name,DWORD chars,LPDWORD serial,LPDWORD component,
 LPDWORD flags,LPWSTR format,DWORD size){
 if(fatFallback&&volume==bcdVolume&&format)return wcscpy_s(format,size,L"FAT32")==0;
 return GetVolumeInformationW(volume,name,chars,serial,component,flags,format,size);
}
static BOOL WINAPI fixtureVolumeIoctl(HANDLE file,DWORD code,LPVOID input,DWORD inputSize,LPVOID output,DWORD outputSize,
 LPDWORD read,LPOVERLAPPED async){
 if(fatFallback&&code==IOCTL_DISK_GET_PARTITION_INFO_EX&&outputSize==sizeof(PARTITION_INFORMATION_EX)){
  PARTITION_INFORMATION_EX part{};
  part.PartitionStyle=PARTITION_STYLE_GPT;
  const GUID esp={0xc12a7328,0xf81f,0x11d2,{0xba,0x4b,0x00,0xa0,0xc9,0x3e,0xc9,0x3b}};
  const GUID data={0xebd0a0a2,0xb9e5,0x4433,{0x87,0xc0,0x68,0xb6,0xb7,0x26,0x99,0xc7}};
  part.Gpt.PartitionType=basicData?data:esp;
  memcpy(output,&part,sizeof(part));*read=sizeof(part);return TRUE;
 }
 return DeviceIoControl(file,code,input,inputSize,output,outputSize,read,async);
}
static HANDLE WINAPI fixtureFirstVolume(LPWSTR path,DWORD size){
 if(bcdVolume.empty()||wcscpy_s(path,size,bcdVolume.c_str()))return INVALID_HANDLE_VALUE;
 return CreateEventW(nullptr,TRUE,FALSE,nullptr);
}
static BOOL WINAPI fixtureNextVolume(HANDLE,LPWSTR,DWORD){return FALSE;}
static std::string bcdBytes(const char* text,bool dirty=false){
 std::string bytes(8192,'\0');
 bytes.replace(0,4,"regf");bytes[4]=1;bytes[8]=dirty?2:1;
 bytes.replace(4096,strlen(text),text);
 return bytes;
}
static void writeBcdFixture(const std::filesystem::path& path,const char* text,bool dirty=false){
 std::ofstream file(path,std::ios::binary);file<<bcdBytes(text,dirty);
}
static bool failSecondBcd=false;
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
  }else *code=failSecondBcd?5:0;
  return true;
 }
 inline std::vector<Check> diagnose(const std::wstring&,const Facts&,const std::wstring&){WaitForSingleObject(diagnosisGate,600);if(throwDiagnosis)throw std::runtime_error("fixture unavailable");return {{L"Fixture read-only check",L"Completed",Good}};}}
static int atomicReplaces=0;
static BOOL WINAPI fixtureFileInformation(HANDLE file,FILE_INFO_BY_HANDLE_CLASS kind,LPVOID info,DWORD size){
 if(kind==FileRenameInfoEx){
  if(fatFallback){SetLastError(ERROR_NOT_SUPPORTED);return FALSE;}
  const BOOL replaced=SetFileInformationByHandle(file,kind,info,size);if(replaced)++atomicReplaces;return replaced;
 }
 if((collideAtInstall||interruptBcd)&&kind==FileRenameInfo){
  const auto* rename=static_cast<const FILE_RENAME_INFO*>(info);
  const std::wstring path(rename->FileName,rename->FileNameLength/sizeof(wchar_t));
  if(path==fixtureStorePath(bcdVolume,true)){
   if(interruptBcd){SetLastError(ERROR_WRITE_FAULT);return FALSE;}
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
namespace fixture_recovery_report {using namespace recovery_report;
 inline std::wstring detailPrefix(const std::wstring& prefix){
  return bootDetailRoot.empty()?recovery_report::detailPrefix(prefix):recovery_report::detailPrefix(prefix,bootDetailRoot);
 }
 inline bool prepareDetails(const std::wstring& prefix){
  return bootDetailRoot.empty()?recovery_report::prepareDetails(prefix):recovery_report::prepareDetails(prefix,bootDetailRoot);
 }
}
#define GetSaveFileNameW fixtureSaveName
#define CreateFileW fixtureCreateFile
#define CreateProcessW fixtureLaunch
#define DeviceIoControl fixtureVolumeIoctl
#define FlushFileBuffers fixtureFlush
#define GetVolumeInformationW fixtureVolumeInformation
#define FindFirstVolumeW fixtureFirstVolume
#define FindNextVolumeW fixtureNextVolume
#define FindVolumeClose CloseHandle
#define RecoveryBootCodeTarget FixtureBootCodeTarget
#define RecoveryBootPartition fixtureBootPartition
#define SetFileInformationByHandle fixtureFileInformation
#define GetSystemDirectoryW fixtureSystemDirectory
#define RecoveryWinPE fixtureWinPE
#define StorePath fixtureStorePath
#define journal fixture_journal
#define BuildBcdEdits fixtureBuildBcdEdits
#define offline_windows fixture_offline_windows
#define registry_restore fixture_registry_restore
#define recovery_report fixture_recovery_report
#include "../src/windows_recovery.cpp"
#undef recovery_report
#undef offline_windows
#undef registry_restore
#undef GetSaveFileNameW
#undef CreateFileW
#undef CreateProcessW
#undef DeviceIoControl
#undef FlushFileBuffers
#undef GetVolumeInformationW
#undef FindFirstVolumeW
#undef FindNextVolumeW
#undef FindVolumeClose
#undef RecoveryBootCodeTarget
#undef RecoveryBootPartition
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
static void checkBootSectorBackups(HWND host){
 const auto base=std::filesystem::current_path()/(L"Waymark-Boot-Sectors-"+std::to_wstring(GetCurrentProcessId()));
 std::filesystem::create_directories(base);
 const auto disk=base/L"disk",volume=base/L"volume";
 {std::ofstream out(disk,std::ios::binary);out<<std::string(4096,'D');}
 {std::ofstream out(volume,std::ios::binary);out<<std::string(4096,'V');}
 {
  FixtureBootCodeTarget held(L"");
  held.disk=CreateFileW(disk.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
  held.volume=CreateFileW(volume.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
  std::filesystem::rename(disk,base/L"old-disk");std::filesystem::rename(volume,base/L"old-volume");
  {std::ofstream out(disk,std::ios::binary);out<<std::string(4096,'X');}
  {std::ofstream out(volume,std::ios::binary);out<<std::string(4096,'X');}
  BootCodeIdentity identity;identity.volume=L"reviewed volume";
  const auto prefix=(base/L"saved").wstring();std::wstring note;
  must(backupBootSectors(held,identity,prefix,note)&&readFixture(prefix+L".disk-first-4k")==std::string(4096,'D')&&
   readFixture(prefix+L".bootsector-first-4k")==std::string(4096,'V'),"both backups read the held handles after path replacement");
 }
 const auto windows=base/L"Windows",config=windows/L"System32"/L"config";
 std::filesystem::create_directories(config);
 std::filesystem::create_directory(base/L"Tools");
 writeFixture(config/L"SYSTEM","fixture system");writeFixture(windows/L"System32"/L"ntoskrnl.exe","fixture kernel");
 writeFixture(base/L"Tools"/L"bootsect.exe","inert fixture");
 bcdRoot=base.root_path().wstring();bcdToolFolder=(base/L"Tools").wstring();
 bootDisk=base/L"old-disk";bootVolume=base/L"old-volume";
 ui::taskDialog=restoreConfirm;
 SetWindowTextW(targetEdit,windows.c_str());SetWindowTextW(sourceEdit,bcdRoot.c_str());
 const bool previousNative=nativeProcess;
 nativeProcess=true;
 SendMessageW(modeCombo,CB_SETCURSEL,choiceOf(-9),0);setStep(host,2);
 for(int scenario:{0,1,2,3}){
  const auto folder=base/std::to_wstring(scenario);
  std::filesystem::create_directory(folder);
  SetWindowTextW(folderEdit,folder.c_str());
  bootDetailRoot=(folder/L"LocalDetails").wstring();
  bootFlushFailure=scenario==1||scenario==2?scenario:0;
  changeBootAfterBackup=scenario==3;bootLaunches=0;bootFlushes.clear();
  SendMessageW(host,WM_COMMAND,MAKEWPARAM(201,BN_CLICKED),0);
  if(bootFlushes.size()!=(scenario==1?1u:2u))
   std::wcerr<<L"Bootsect fixture scenario "<<scenario<<L": "<<text(statusLabel)<<L" / "<<text(previewEdit)<<L'\n';
  must(bootFlushes.size()==(scenario==1?1u:2u),"Bootsect flushes the requested sector backups");
  must(bootFlushes[0].find(L".disk-first-4k")!=std::wstring::npos&&
   (bootFlushes.size()==1||bootFlushes[1].find(L".bootsector-first-4k")!=std::wstring::npos),"both sector backups flush in order");
  const auto report=readFixture(reportPath);
  if(scenario==0)must(bootLaunches==1&&report.find("CreateProcess failed")!=report.npos,"an unchanged target and durable backups reach the inert launch boundary");
  if(bootFlushFailure)must(!bootLaunches&&text(statusLabel).find(L"backup failed")!=std::wstring::npos&&
   report.find("Backup failed")!=report.npos,"either backup flush failure blocks production launch and is reported");
  if(scenario==3)must(!bootLaunches&&text(statusLabel).find(L"Bootsect was not started")!=std::wstring::npos&&
   report.find("Bootsect was not started")!=report.npos,"an extent change after backup blocks production launch and is reported");
 }
 ui::taskDialog=TaskDialogIndirect;session.clear();sessionReport={};sessionPath.clear();reportPath.clear();runs.clear();
 nativeProcess=previousNative;
 bootDisk.clear();bootVolume.clear();bootDetailRoot.clear();bootFlushes.clear();bcdRoot.clear();bcdToolFolder.clear();
 std::filesystem::remove_all(base);
}
static void checkBcd(HWND host,int scenario){
 const bool reassign=scenario==0;
 failSecondBcd=scenario==2;
 replaceDuringEdit=scenario==1;dirtyBcdEdit=scenario==3;collideAtInstall=scenario==4;
 fatFallback=scenario==4||scenario>=6;basicData=scenario==6;interruptBcd=scenario==10;
 failVolumeFlush=scenario==7?1:scenario==8?2:0;volumeFlushes.clear();
 const auto base=std::filesystem::current_path()/(L"Waymark-Recovery-BCD-"+std::to_wstring(GetCurrentProcessId()));
 const auto windows=base/L"Windows",config=windows/L"System32"/L"config";
 std::filesystem::create_directories(config);std::filesystem::create_directory(base/L"Tools");
 writeFixture(config/L"SYSTEM","fixture system");writeFixture(windows/L"System32"/L"ntoskrnl.exe","fixture kernel");
 bcdRoot=base.root_path().wstring();bcdVolume=journal::volumeId(bcdRoot);
 bcdToolFolder=(base/L"Tools").wstring();writeFixture(base/L"Tools"/L"bcdedit.exe","fixture only");
 bcdFile=(base/L"BCD").wstring();writeBcdFixture(bcdFile,"reviewed bytes");
 fixtureVolumeDevice=(base/L"volume-device").wstring();writeFixture(fixtureVolumeDevice,"inert fixture volume");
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
   if(item.path().filename().wstring().rfind(L"BCD.waymark-old-",0)==0)kept=readFixture(item.path())==bcdBytes("reviewed bytes");
  const auto marker=journal::bcdMarker(bcdFile);
  must(journal::parseBcdRecord(bcdFile,readFixture(marker)).partition=="fixture-partition","FAT collision leaves a discoverable partition-bound marker");
  must(bcdCalls==2&&session.empty()&&kept&&readFixture(bcdFile)==bcdBytes("installed by another tool")&&
   text(statusLabel).find(L"changed during installation")!=std::wstring::npos,
   "a BCD created during installation survives and the reviewed original is retained");
 }else if(scenario>=6){
  const auto marker=journal::bcdMarker(bcdFile);
  if(scenario==6){
   must(session.empty()&&volumeFlushes.empty()&&!std::filesystem::exists(marker)&&readFixture(bcdFile)==bcdBytes("reviewed bytes")&&
    text(statusLabel).find(L"cannot find its recovery marker")!=std::wstring::npos,"FAT32 GPT basic data cannot enter journaled installation");
  }else{
   must(volumeFlushes.size()==(scenario==7||scenario==10?1u:2u)&&volumeFlushes[0].marker&&volumeFlushes[0].live&&!volumeFlushes[0].kept,
    "the first checked volume flush follows marker publication and precedes the original rename");
   if(scenario==7)must(session.empty()&&!std::filesystem::exists(marker)&&readFixture(bcdFile)==bcdBytes("reviewed bytes")&&
    text(statusLabel).find(L"could not be flushed")!=std::wstring::npos,"first volume flush failure leaves the live BCD untouched");
   if(scenario==8||scenario==9){
    must(volumeFlushes[1].marker&&volumeFlushes[1].live&&volumeFlushes[1].kept&&readFixture(bcdFile)==bcdBytes("edited fixture BCD"),
     "the second checked volume flush follows the new store rename and precedes evidence cleanup");
    must(session.size()==1&&std::filesystem::exists(marker)==(scenario==8),"only a successful second flush permits journal removal");
    if(scenario==8){
     const auto record=journal::parseBcdRecord(bcdFile,readFixture(marker));
     must(tone==2&&readFixture(record.backup)==bcdBytes("reviewed bytes"),"second volume flush failure keeps the saved original and warns");
    }
   }
   if(scenario==10){
    const auto record=journal::parseBcdRecord(bcdFile,readFixture(marker));
    must(session.empty()&&!std::filesystem::exists(bcdFile)&&readFixture(record.backup)==bcdBytes("reviewed bytes"),
     "an interruption after moving the original leaves a bound marker and the saved BCD");
    interruptBcd=false;basicData=true;
    recoverInterruptedBcds(host);
    must(!std::filesystem::exists(bcdFile)&&std::filesystem::exists(marker),"startup scan skips ineligible FAT32 basic data");
    basicData=false;
    recoverInterruptedBcds(host);
    must(readFixture(bcdFile)==bcdBytes("reviewed bytes")&&!std::filesystem::exists(marker)&&!std::filesystem::exists(record.backup),
     "startup discovers the editor's FAT32 EFI marker and restores the original BCD");
   }
  }
 }else if(failSecondBcd){
  must(bcdCalls==2&&tone==3&&!atomicReplaces&&session.empty()&&readFixture(bcdFile)==bcdBytes("reviewed bytes")&&
   text(statusLabel).find(L"No changes were made to the live store")!=std::wstring::npos,
   "a failed second BCD edit leaves live bytes and Undo untouched");
 }else{
  must(bcdCalls==2&&tone==1&&session.size()==1&&readFixture(bcdFile)==bcdBytes("edited fixture BCD"),
   "all successful commands publish the edited BCD");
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
 fatFallback=basicData=interruptBcd=false;fixtureVolumeDevice.clear();volumeFlushHandle=INVALID_HANDLE_VALUE;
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
 const auto oldBenchFile=bench_log::settingsFile();bench_log::settingsFile()=(std::filesystem::temp_directory_path()/(L"waymark-recovery-async-"+std::to_wstring(GetCurrentProcessId())+L".ini")).wstring();
 for(int scenario:{0,1,2}){
  auto host=CreateWindowW(c.lpszClassName,L"Fixture",WS_POPUP,0,0,980,780,nullptr,nullptr,c.hInstance,nullptr);
  MSG posted{};while(PeekMessageW(&posted,host,WM_APP+5,WM_APP+5,PM_REMOVE)){}
  checkRestore(host,scenario);DestroyWindow(host);
 }
 for(int scenario:{0,1,2,3,4,5,6,7,8,9,10}){
  auto host=CreateWindowW(c.lpszClassName,L"Fixture",WS_POPUP,0,0,980,780,nullptr,nullptr,c.hInstance,nullptr);
  MSG posted{};while(PeekMessageW(&posted,host,WM_APP+5,WM_APP+5,PM_REMOVE)){}
  if(scenario==2){checkRepairCleanup(host);checkBootSectorBackups(host);}
  checkBcd(host,scenario);DestroyWindow(host);
 }
 {
  auto host=CreateWindowW(c.lpszClassName,L"Fixture",WS_POPUP,0,0,980,780,nullptr,nullptr,c.hInstance,nullptr);
  MSG posted{};while(PeekMessageW(&posted,host,WM_APP+5,WM_APP+5,PM_REMOVE)){}
  child=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  must(host&&child,"create inert child lifecycle fixture");
  freshStore=L"Z:\\SyntheticFixture\\BCD";
  freshFiles=std::make_unique<fixture_journal::BcdRebuildFiles>();
  SendMessageW(host,WM_CLOSE,0,0);
  must(IsWindow(host),"close stays guarded while the child runs");
  CloseHandle(child);child=nullptr;
  SendMessageW(host,WM_CLOSE,0,0);
  must(!IsWindow(host)&&freshFiles,"close is allowed after the child exits with a pending journal");
  freshFiles.reset();freshStore.clear();
 }
 RegDeleteTreeW(HKEY_CURRENT_USER,bench_log::key().c_str());bench_log::key()=oldBenchKey;DeleteFileW(bench_log::settingsFile().c_str());bench_log::settingsFile()=oldBenchFile;
 CloseHandle(diagnosisGate);std::cout<<"PASS asynchronous Recovery diagnosis, BCD edits and registry restore, stale review, partial rollback and guarded close\n";return 0;
 }catch(const std::exception&e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
