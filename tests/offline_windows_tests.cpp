// Windows Recovery steps 1-2 on a fixture Windows folder built in a temporary directory (hives made with RegLoadAppKey).
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include "../src/recovery_report.hpp"
#include "../src/bench_log.hpp"
#include "../src/product_keys.hpp"
#include "../src/registry_edit_export.hpp"
#include "../src/registry_viewer.hpp"
#include "../src/account_recovery_ui.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
namespace fs=std::filesystem;using namespace offline_windows;
static int failures=0;static void check(bool v,const char*why){if(!v){++failures;std::cerr<<"FAIL "<<why<<'\n';}}
static LSTATUS WINAPI failRegistryFlush(HKEY){return ERROR_WRITE_FAULT;}
static BOOL WINAPI failAfterMovingHive(LPCWSTR source,LPCWSTR,LPCWSTR backup,DWORD,LPVOID,LPVOID){
 if(!MoveFileExW(source,backup,MOVEFILE_WRITE_THROUGH))return FALSE;
 SetLastError(ERROR_UNABLE_TO_MOVE_REPLACEMENT_2);
 return FALSE;
}
static void touch(const fs::path&p,const char*data="x"){fs::create_directories(p.parent_path());HANDLE h=CreateFileW(p.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);DWORD wrote=0;WriteFile(h,data,DWORD(strlen(data)),&wrote,nullptr);CloseHandle(h);}
static BOOL WINAPI failWithNewLog(LPCWSTR source,LPCWSTR,LPCWSTR,DWORD,LPVOID,LPVOID){
 touch(std::wstring(source)+L".LOG1","new file");
 SetLastError(ERROR_WRITE_FAULT);return FALSE;
}
static std::string bytes(const fs::path&p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static bool reachedSecondHiveLog=false;
static BOOL WINAPI failSecondHiveLog(LPCWSTR source,LPCWSTR target,DWORD flags){
 const fs::path log(source);
 if(log.filename()!=L"SAM.LOG1")return MoveFileExW(source,target,flags);
 reachedSecondHiveLog=true;
 const auto config=log.parent_path();
 check(bytes(config/L"SYSTEM")==bytes(config/L"RegBack"/L"SYSTEM")&&
  !fs::exists(config/L"SYSTEM.LOG1")&&bytes(config/L"SYSTEM.waymark-old-t2.LOG1")=="system log",
  "the first hive is installed and its log moved before the second hive fails");
 SetLastError(ERROR_WRITE_FAULT);return FALSE;
}
static BOOL WINAPI replaceNextHive(LPCWSTR source,LPCWSTR target,DWORD flags){
 const fs::path log(source);
 if(log.filename()==L"SYSTEM.LOG1"){
  const auto config=log.parent_path();
  if(!MoveFileExW((config/L"SAM").c_str(),(config/L"SamReplacedByFixture").c_str(),0))return FALSE;
  touch(config/L"SAM","repaired by another tool");
 }
 return MoveFileExW(source,target,flags);
}
static void makeHive(const fs::path&p,void(*fill)(HKEY)){fs::create_directories(p.parent_path());HKEY k{};check(RegLoadAppKeyW(p.c_str(),&k,KEY_ALL_ACCESS,REG_PROCESS_APPKEY,0)==ERROR_SUCCESS,"fixture hive created");if(!k)return;if(fill)fill(k);RegCloseKey(k);
 for(int i=0;i<40;++i){std::error_code e;fs::remove(fs::path(p.wstring()+L".LOG1"),e);fs::remove(fs::path(p.wstring()+L".LOG2"),e);if(!fs::exists(p.wstring()+L".LOG1")&&!fs::exists(p.wstring()+L".LOG2"))break;Sleep(25);}}
static void set(HKEY root,const wchar_t*key,const wchar_t*name,const std::wstring&v){HKEY k{};RegCreateKeyExW(root,key,0,nullptr,0,KEY_ALL_ACCESS,nullptr,&k,nullptr);RegSetValueExW(k,name,0,REG_SZ,reinterpret_cast<const BYTE*>(v.c_str()),DWORD((v.size()+1)*2));RegCloseKey(k);}
static void setNumber(HKEY root,const wchar_t*key,const wchar_t*name,DWORD v){HKEY k{};RegCreateKeyExW(root,key,0,nullptr,0,KEY_ALL_ACCESS,nullptr,&k,nullptr);RegSetValueExW(k,name,0,REG_DWORD,reinterpret_cast<const BYTE*>(&v),sizeof(v));RegCloseKey(k);}
int main(int argc,char**argv){
 const bool keep=argc>2&&std::string(argv[1])=="--fixture"; // --fixture <dir>: build the fake Windows for screenshots and stop
 const fs::path base=keep?fs::path(argv[2]):(argc>1?fs::path(argv[1]):fs::temp_directory_path())/(L"OfflineWindows-"+std::to_wstring(GetCurrentProcessId()));const auto win=base/L"Windows";const auto config=win/L"System32"/L"config";
 makeHive(config/L"SOFTWARE",[](HKEY k){const wchar_t*cv=L"Microsoft\\Windows NT\\CurrentVersion";set(k,cv,L"ProductName",L"Windows 10 Pro");set(k,cv,L"EditionID",L"Professional");set(k,cv,L"DisplayVersion",L"24H2");set(k,cv,L"CurrentBuild",L"26100");setNumber(k,cv,L"UBR",2033);
  HKEY current=nullptr;BYTE synthetic[67]{};synthetic[52]=1;
  check(RegOpenKeyExW(k,cv,0,KEY_SET_VALUE,&current)==ERROR_SUCCESS,"open disposable SOFTWARE CurrentVersion");
  if(current){check(RegSetValueExW(current,L"DigitalProductId",0,REG_BINARY,synthetic,sizeof(synthetic))==ERROR_SUCCESS,"write only the synthetic product identifier");RegCloseKey(current);}
  HKEY p{};RegCreateKeyExW(k,L"Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending",0,nullptr,0,KEY_ALL_ACCESS,nullptr,&p,nullptr);RegCloseKey(p);});
 makeHive(config/L"SYSTEM",[](HKEY k){setNumber(k,L"Select",L"Current",1);HKEY w{};RegCreateKeyExW(k,L"ControlSet001\\Control\\Windows",0,nullptr,0,KEY_ALL_ACCESS,nullptr,&w,nullptr);FILETIME t{};SYSTEMTIME s{2026,10,2,27,21,37,0,0};SystemTimeToFileTime(&s,&t);RegSetValueExW(w,L"ShutdownTime",0,REG_BINARY,reinterpret_cast<const BYTE*>(&t),sizeof(t));RegCloseKey(w);});
 for(auto name:{L"SAM",L"SECURITY",L"DEFAULT"})makeHive(config/name,nullptr);
 fs::create_directories(config/L"RegBack");for(auto name:registry_restore::hives)fs::copy_file(config/name,config/L"RegBack"/name,fs::copy_options::overwrite_existing); // backup copies, as older Windows kept them
 for(auto f:{L"System32\\ntoskrnl.exe",L"System32\\hal.dll",L"System32\\winload.efi",L"System32\\winload.exe",L"Minidump\\102726-01.dmp"})touch(win/f);
 if(keep){touch(win/L"System32"/L"config"/L"BCD-Template");touch(win/L"Boot"/L"EFI"/L"bootmgfw.efi");return failures?1:0;}
 const auto softwareBefore=bytes(config/L"SOFTWARE"),systemBefore=bytes(config/L"SYSTEM");
 {
  const auto source=base/L"FixtureAccountSAM",target=base/L"EnabledAccountSAM";
  makeHive(source,[](HKEY hive){
   for(DWORD rid:{1001ul,1002ul}){
    const bool internet=rid==1002;
    const auto index=std::wstring(account_recovery::names)+L"\\"+(internet?L"FixtureCloud":L"FixtureOperator");
    registry_edit::CloseKey name{},user{};
    check(RegCreateKeyExW(hive,index.c_str(),0,nullptr,0,KEY_ALL_ACCESS,nullptr,&name.key,nullptr)==ERROR_SUCCESS,"create synthetic account name index");
    check(name.key&&RegSetValueExW(name.key,L"",0,rid,nullptr,0)==ERROR_SUCCESS,"store RID in the synthetic name index");
    check(RegCreateKeyExW(hive,account_recovery::userKey(rid).c_str(),0,nullptr,0,KEY_ALL_ACCESS,nullptr,&user.key,nullptr)==ERROR_SUCCESS,"create synthetic account record");
    BYTE record[account_recovery::minRecord]{};
    const WORD flags=account_recovery::disabled|account_recovery::normal|account_recovery::autoLocked|0x0200;
    memcpy(record+account_recovery::ridOffset,&rid,sizeof(rid));
    memcpy(record+account_recovery::flagsOffset,&flags,sizeof(flags));
    check(user.key&&RegSetValueExW(user.key,L"F",0,REG_BINARY,record,sizeof(record))==ERROR_SUCCESS,"write the synthetic account state");
    if(internet)check(RegSetValueExW(user.key,L"InternetUserName",0,REG_SZ,reinterpret_cast<const BYTE*>(L"fixture"),sizeof(L"fixture"))==ERROR_SUCCESS,"mark synthetic connected identity");
   }
   registry_edit::CloseKey orphan{};
   const auto index=std::wstring(account_recovery::names)+L"\\FixtureUnreadable";
   check(!RegCreateKeyExW(hive,index.c_str(),0,nullptr,0,KEY_ALL_ACCESS,nullptr,&orphan.key,nullptr)&&
     !RegSetValueExW(orphan.key,L"",0,1003,nullptr,0),"create a name with a missing account record");
  });
  const auto before=bytes(source);
  HiveCopy original(source.wstring());std::vector<account_recovery::Account> accounts;
  check(original.key&&account_recovery::list(original.key,accounts)==ERROR_SUCCESS&&accounts.size()==3,"keep readable account rows when one record is missing");
  auto selected=std::find_if(accounts.begin(),accounts.end(),[](const auto& account){return account.name==L"FixtureOperator";});
  auto linked=std::find_if(accounts.begin(),accounts.end(),[](const auto& account){return account.name==L"FixtureCloud";});
  check(linked!=accounts.end()&&!account_recovery::canEnable(*linked),"connected identity is excluded");
  const auto unreadable=std::find_if(accounts.begin(),accounts.end(),[](const auto& account){return account.name==L"FixtureUnreadable";});
  check(unreadable!=accounts.end()&&unreadable->rid==1003&&unreadable->readError==ERROR_FILE_NOT_FOUND&&!account_recovery::canEnable(*unreadable),
    "missing account record remains visible but ineligible");
  if(selected!=accounts.end()){
   auto stale=*selected;stale.name=L"FixtureRenamed";
   check(account_recovery::exportEnabled(source.wstring(),target.wstring(),stale)==ERROR_REVISION_MISMATCH&&!fs::exists(target),"fresh private copy must still map the reviewed name to its RID");
   check(account_recovery::canEnable(*selected)&&account_recovery::exportEnabled(source.wstring(),target.wstring(),*selected)==ERROR_SUCCESS,"export a copy with the reviewed local account enabled");
   HiveCopy edited(target.wstring());account_recovery::Account reopened;
   auto expected=selected->record;expected.bytes[account_recovery::flagsOffset]&=BYTE(~account_recovery::disabled);
   check(edited.key&&!account_recovery::readAccount(edited.key,selected->name,reopened)&&
     reopened.flags==(selected->flags&~account_recovery::disabled)&&registry_edit::same(expected,reopened.record),"only the disabled bit changes in the reopened export");
   const auto inPlace=base/L"InPlaceAccountSAM";
   fs::copy_file(source,inPlace);touch(inPlace.wstring()+L".LOG1","fixture account log");
   BY_HANDLE_FILE_INFORMATION identity{};
   check(registry_edit::identity(inPlace.wstring(),identity),"identify disposable account hive");
   const auto otherVolume=identity.dwVolumeSerialNumber^1u;
   check(account_recovery::applyEnabled(inPlace.wstring(),*selected,false,otherVolume).error==ERROR_NOT_SUPPORTED&&
     account_recovery::applyEnabled(inPlace.wstring(),*selected,true,identity.dwVolumeSerialNumber).error==ERROR_ACCESS_DENIED,
     "in-place account changes are gated by PE and the running Windows volume");
   check(account_recovery::applyEnabled(inPlace.wstring(),stale,true,otherVolume).error==ERROR_REVISION_MISMATCH&&
     bytes(inPlace)==before&&bytes(inPlace.wstring()+L".LOG1")=="fixture account log","stale account review leaves the original and its log untouched");
   const auto applied=account_recovery::applyEnabled(inPlace.wstring(),*selected,true,otherVolume);
   check(!applied.error&&!applied.backup.empty()&&bytes(applied.backup)==before&&bytes(applied.backup+L".LOG1")=="fixture account log",
     "in-place enable keeps the original SAM and log backup");
   HiveCopy saved(inPlace.wstring());
   check(saved.key&&!account_recovery::readAccount(saved.key,selected->name,reopened)&&registry_edit::same(expected,reopened.record),
     "in-place enable reopens with only the reviewed bit changed");
  }
  check(bytes(source)==before,"account recovery export preserves the original SAM bytes");
  INITCOMMONCONTROLSEX common{sizeof(common),ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&common);
  const auto window=account_ui::open(GetModuleHandleW(nullptr),SW_HIDE);
  check(window&&!IsWindowEnabled(account_ui::exportButton)&&!account_ui::applyButton,"desktop account screen starts with export disabled and no in-place action");
  if(window){
   account_ui::load(window,source.wstring());
   check(account_ui::work.valid()&&!IsWindowEnabled(account_ui::findButton),"account screen disables controls while loading");
   if(account_ui::work.valid())account_ui::work.wait();
   account_ui::finish(window);
   check(ListView_GetItemCount(account_ui::rows)==3&&IsWindowEnabled(account_ui::findButton),"account screen loads the readable and unreadable accounts");
   for(int i=0;i<int(account_ui::accounts.size());++i){
    ListView_SetItemState(account_ui::rows,i,LVIS_SELECTED,LVIS_SELECTED);
    check(bool(IsWindowEnabled(account_ui::exportButton))==account_recovery::canEnable(account_ui::accounts[size_t(i)]),
     "account screen enables export only for the eligible selected account");
   }
   DestroyWindow(window);
  }
 }
 auto facts=read(win.wstring());
 check(facts.readable&&facts.product==L"Windows 11 Pro"&&facts.version==L"24H2"&&facts.build==L"26100.2033"&&facts.edition==L"Professional","edition, version and build come from the offline SOFTWARE hive (Windows 11 named correctly)");
 check(facts.pending,"RebootPending marks pending updates");check(facts.shutdown.size()==16&&facts.shutdown.rfind(L"2026-10-2",0)==0,"the last shutdown comes from the offline SYSTEM hive");
 check(bytes(config/L"SOFTWARE")==softwareBefore&&bytes(config/L"SYSTEM")==systemBefore&&!fs::exists(config/L"SOFTWARE.LOG1"),"reading never writes to the client's hives (a private copy is loaded)");
 {
  const auto key=product_keys::readOffline((config/L"SOFTWARE").wstring());
  check(!key.error&&key.cleaned&&!wcscmp(key.keys.installed.data(),L"BBBBB-BBBBB-BBBBB-BBBBB-BBBBC"),"valid disposable offline SOFTWARE key round trip");
  viewer::Read request;request.file=(config/L"SOFTWARE").wstring();request.label=L"Fixture SOFTWARE";
  request.path=product_keys::offlineVersion;request.values=true;viewer::collect(request);
  check(request.error.empty()&&std::any_of(request.rows.begin(),request.rows.end(),[](const auto& row){
   return row.name==L"EditionID"&&row.value==L"Professional";
  }),"viewer enumerates values from the explicitly selected hive");
  check(viewer::hive&&viewer::hive->close(),"viewer private hive copy is removed");
  viewer::hive.reset();viewer::hiveFile.clear();
  check(bytes(config/L"SOFTWARE")==softwareBefore,"viewer and key reader leave the valid source hive unchanged");
  registry_edit::Change change{(config/L"SOFTWARE").wstring(),(base/L"Edited-SOFTWARE.hive").wstring(),product_keys::offlineVersion,L"UBR",{},{}};
  check(registry_edit::encode(REG_DWORD,L"2033",change.before)&&registry_edit::encode(REG_DWORD,L"0x7F2",change.after),"encode reviewed DWORD");
  check(registry_edit::exportChange(change)==ERROR_SUCCESS,"publish a flushed and reopened hive copy");
  {
   HiveCopy edited(change.target);DWORD number=0;
   check(edited.key&&offline_windows::number(edited.key,product_keys::offlineVersion,L"UBR",number)&&number==2034,"published hive retains the edited value after reopening");
  }
  check(registry_edit::exportChange(change)==ERROR_ALREADY_EXISTS,"export never replaces an existing file");
  change.target=(base/L"Blocked-SOFTWARE.hive").wstring();
  check(registry_edit::exportChange(change,failRegistryFlush)==ERROR_WRITE_FAULT&&!fs::exists(change.target),"flush failure publishes nothing");
  change.before=change.after;
  check(registry_edit::exportChange(change)==ERROR_REVISION_MISMATCH&&!fs::exists(change.target),"changed source value invalidates review");
  change.name=L"EditionID";
  check(registry_edit::encode(REG_SZ,L"Professional",change.before)&&registry_edit::encode(REG_SZ,L"Fixture edition",change.after),"encode reviewed text");
  touch(change.target+L".LOG1","existing log");
  check(registry_edit::exportChange(change)==ERROR_ALREADY_EXISTS&&!fs::exists(change.target),"export refuses an occupied transaction-log name");
  fs::remove(change.target+L".LOG1");
  check(registry_edit::exportChange(change)==ERROR_SUCCESS,"export a verified text change");
  {
   HiveCopy edited(change.target);
   check(edited.key&&offline_windows::text(edited.key,product_keys::offlineVersion,L"EditionID")==L"Fixture edition","published hive retains its edited text");
  }
  change.source=(base/L"In-place SOFTWARE").wstring();change.target.clear();
  fs::copy_file(config/L"SOFTWARE",change.source);
  BY_HANDLE_FILE_INFORMATION info{};
  check(registry_edit::identity(change.source,info),"identify the disposable source");
  const DWORD fixturePEVolume=info.dwVolumeSerialNumber^1u;
  check(registry_edit::applyChange(change,false,fixturePEVolume).error==ERROR_NOT_SUPPORTED,"in-place editing requires Windows PE");
  check(registry_edit::applyChange(change,true,info.dwVolumeSerialNumber).error==ERROR_ACCESS_DENIED,"in-place editing rejects the running Windows volume");
  if(HANDLE mutex=CreateMutexW(nullptr,TRUE,registry_edit::applyMutexName)){
   registry_edit::Applied busy;
   std::thread competing([&]{busy=registry_edit::applyChange(change,true,fixturePEVolume);});
   competing.join();
   check(busy.error==ERROR_BUSY&&bytes(change.source)==softwareBefore,"competing Waymark writes are refused while another replacement holds the lock");
   ReleaseMutex(mutex);CloseHandle(mutex);
  }else check(false,"create the competing replacement fixture lock");
  const auto log1=change.source+L".LOG1",log2=change.source+L".LOG2";
  touch(log1,"original log one");
  fs::create_directory(log2);
  check(registry_edit::applyChange(change,true,fixturePEVolume).error==ERROR_ACCESS_DENIED&&bytes(log1)=="original log one"&&bytes(change.source)==softwareBefore,
    "refuse a directory at a log path before moving anything");
  fs::remove(log2);touch(log2,"original log two");
  const auto dirty=change.source+L".dirty";
  fs::copy_file(change.source,dirty);
  {std::fstream file(dirty,std::ios::in|std::ios::out|std::ios::binary);file.seekg(8);char octet=0;file.get(octet);file.seekp(8);file.put(char(octet^1));}
  touch(dirty+L".LOG1","dirty hive log");
  auto dirtyChange=change;dirtyChange.source=dirty;
  check(registry_edit::applyChange(dirtyChange,true,fixturePEVolume).error==ERROR_REGISTRY_CORRUPT&&bytes(dirty+L".LOG1")=="dirty hive log",
    "dirty source is refused before its log is moved");
  auto stale=change;stale.before=stale.after;
  check(registry_edit::applyChange(stale,true,fixturePEVolume).error==ERROR_REVISION_MISMATCH,"in-place editing rejects stale reviews");
  const auto failed=registry_edit::applyChange(change,true,fixturePEVolume,failAfterMovingHive);
  check(failed.error==ERROR_UNABLE_TO_MOVE_REPLACEMENT_2&&failed.restored&&bytes(change.source)==softwareBefore&&
    bytes(log1)=="original log one"&&bytes(log2)=="original log two","partial replacement restores exact source and log bytes");
  const auto applied=registry_edit::applyChange(change,true,fixturePEVolume);
  if(applied.error)std::cerr<<"Apply error "<<applied.error<<'\n';
  check(applied.error==ERROR_SUCCESS&&!applied.backup.empty()&&bytes(applied.backup)==softwareBefore,"replacement keeps an exact original backup");
  check(!applied.backup.empty()&&bytes(applied.backup+L".LOG1")=="original log one"&&bytes(applied.backup+L".LOG2")=="original log two"&&
    !fs::exists(log1)&&!fs::exists(log2),"old logs accompany the original hive and stay away from the replacement");
  auto collision=change;collision.source=(base/L"Log collision.hive").wstring();
  fs::copy_file(config/L"SOFTWARE",collision.source);touch(collision.source+L".LOG1","original file");
  const auto blocked=registry_edit::applyChange(collision,true,fixturePEVolume,failWithNewLog);
  check(blocked.error==ERROR_WRITE_FAULT&&blocked.logsOnly&&!blocked.backup.empty()&&!blocked.restored&&
    bytes(blocked.backup+L".LOG1")=="original file"&&bytes(collision.source+L".LOG1")=="new file"&&bytes(collision.source)==softwareBefore,
    "rollback preserves a newly occupied path and reports the exact prefix for the retained log");
  {
   HiveCopy edited(change.source);
   check(edited.key&&offline_windows::text(edited.key,product_keys::offlineVersion,L"EditionID")==L"Fixture edition","replacement retains edited value after reopening");
  }
  check(std::none_of(fs::directory_iterator(base),fs::directory_iterator{},[](const auto& entry){
   return entry.path().filename().wstring().rfind(L"Waymark-Hive-",0)==0;
  }),"exports clean up staging directories");
  check(bytes(config/L"SOFTWARE")==softwareBefore,"export, collision, flush failure and stale review leave source bytes unchanged");
  using registry_edit::Action;
  registry_edit::Change structural{change.source,(base/L"New key.hive").wstring(),product_keys::offlineVersion,L"WaymarkFixture",{},{},Action::CreateKey};
  check(registry_edit::exportChange(structural)==ERROR_SUCCESS,"create and verify a new empty key");
  structural.source=structural.target;structural.target=(base/L"New value.hive").wstring();
  structural.path+=L"\\WaymarkFixture";structural.name=L"FixtureNumber";structural.action=Action::CreateValue;
  check(registry_edit::encode(REG_QWORD,L"18446744073709551615",structural.after),"encode maximum QWORD");
  registry_edit::Value invalid;
  check(!registry_edit::encode(REG_QWORD,L"18446744073709551616",invalid),"reject overflowing QWORD");
  check(registry_edit::exportChange(structural)==ERROR_SUCCESS,"create and verify a QWORD value");
  structural.source=structural.target;structural.target=(base/L"Duplicate.hive").wstring();
  check(registry_edit::exportChange(structural)==ERROR_REVISION_MISMATCH&&!fs::exists(structural.target),"creation cannot overwrite an existing value");
  auto removeKey=structural;removeKey.path=product_keys::offlineVersion;removeKey.name=L"WaymarkFixture";
  removeKey.action=Action::DeleteKey;removeKey.after={};
  check(registry_edit::exportChange(removeKey)==ERROR_REVISION_MISMATCH,"refuse to delete a key containing a value");
  structural.target=(base/L"Deleted value.hive").wstring();
  structural.action=Action::DeleteValue;structural.before=structural.after;structural.after={};
  check(registry_edit::exportChange(structural)==ERROR_SUCCESS,"delete the reviewed value and verify its absence");
  removeKey.source=structural.target;removeKey.target=(base/L"Deleted key.hive").wstring();
  check(registry_edit::exportChange(removeKey)==ERROR_SUCCESS,"delete and verify absence of an empty key");
  registry_edit::Value binary,multi,empty;
  const std::wstring entries=L"C:\\One\r\nD:\\Two";
  check(registry_edit::encode(REG_BINARY,L"00 af\r\nFF",binary)&&binary.bytes==std::vector<BYTE>{0,0xaf,0xff},"binary editor preserves each byte");
  check(!registry_edit::encode(REG_BINARY,L"00 F",invalid)&&!registry_edit::encode(REG_BINARY,L"GG",invalid),"reject invalid hex pairs");
  check(registry_edit::encode(REG_BINARY,L"",empty)&&empty.bytes.empty(),"empty binary value is valid");
  check(registry_edit::encode(REG_MULTI_SZ,entries,multi)&&registry_edit::inputText(multi)==entries,"multi-string editor preserves item boundaries and literal paths");
  check(!registry_edit::encode(REG_MULTI_SZ,L"One\r\n\r\nTwo",invalid),"refuse blank items in multi-string");
  check(registry_edit::encode(REG_MULTI_SZ,L"",empty)&&empty.bytes==std::vector<BYTE>{0,0},"encode an empty multi-string sequence");
  registry_edit::Change typed{removeKey.target,(base/L"Binary.hive").wstring(),product_keys::offlineVersion,L"FixtureBinary",{},binary,Action::CreateValue};
  check(registry_edit::exportChange(typed)==ERROR_SUCCESS,"persist and verify binary bytes");
  typed.source=typed.target;typed.target=(base/L"Multi.hive").wstring();typed.name=L"FixtureMulti";typed.after=multi;
  check(registry_edit::exportChange(typed)==ERROR_SUCCESS,"persist and verify multi-string entries");
  {
   HiveCopy edited(typed.target);registry_edit::CloseKey key{};
   registry_edit::Value actual;
   check(edited.key&&!registry_edit::openKey(edited.key,typed.path,KEY_READ,key.key)&&
     !registry_edit::query(key.key,L"FixtureBinary",actual)&&registry_edit::same(actual,binary)&&
     !registry_edit::query(key.key,L"FixtureMulti",actual)&&registry_edit::same(actual,multi),"both new value types round-trip in one exported hive");
  }
 }
 check(systemFiles(win.wstring()).level==Good,"start-up files present");fs::remove(win/L"System32"/L"winload.exe");{auto sf=systemFiles(win.wstring());check(sf.level==Bad&&sf.detail.find(L"winload.exe")!=std::wstring::npos&&sf.detail.find(L"ntoskrnl.exe")==std::wstring::npos,"only the missing boot loader is named");}
 check(registry(win.wstring()).level==Good,"five valid hives");{std::fstream f(config/L"SAM",std::ios::in|std::ios::out|std::ios::binary);f.seekp(0);f.write("XXXX",4);}auto reg=registry(win.wstring());check(reg.level==Bad&&reg.detail.find(L"SAM")!=std::wstring::npos,"a damaged hive is a problem and is named");
 {const auto damagedSam=bytes(config/L"SAM"),goodSam=bytes(config/L"RegBack"/L"SAM");touch(config/L"SAM.LOG1","log");auto plan=registry_restore::plan(win.wstring(),(config/L"RegBack").wstring());
  const auto backup=config/L"RegBack"/L"SAM";
  const auto corrupt=goodSam.substr(0,4096)+std::string(goodSam.size()-4096,'\0');
  auto write=[&](const std::string& value){std::ofstream f(backup,std::ios::binary|std::ios::trunc);f.write(value.data(),value.size());};
  write(corrupt);
  check(hive(backup.wstring()).valid&&!hive(backup.wstring()).dirty,"fixture corruption passes the hive header check");
  check(registry_restore::plan(win.wstring(),(config/L"RegBack").wstring()).steps.empty(),"a load failure excludes a header-valid backup");
  std::wstring error;
  check(!registry_restore::apply(plan,L"stale",error)&&bytes(config/L"SAM")==damagedSam&&bytes(config/L"SAM.LOG1")=="log"&&!fs::exists(config/L"SAM.waymark-old-stale"),
   "a source corrupted after review leaves the hive and its log untouched");
  if(!plan.steps.empty()&&plan.steps[0].installed)registry_restore::undo(plan);
  write(goodSam);plan=registry_restore::plan(win.wstring(),(config/L"RegBack").wstring());
  fs::rename(config/L"SAM",base/L"ReviewedSAM");
  touch(config/L"SAM","a different damaged hive");
  check(!registry_restore::apply(plan,L"stale-original",error)&&bytes(config/L"SAM")=="a different damaged hive"&&bytes(config/L"SAM.LOG1")=="log",
   "an original changed after review is left alone");
  fs::remove(config/L"SAM");fs::rename(base/L"ReviewedSAM",config/L"SAM");
  plan=registry_restore::plan(win.wstring(),(config/L"RegBack").wstring());
  check(plan.steps.size()==1&&plan.steps[0].name==L"SAM","only the damaged hive is planned");check(registry_restore::apply(plan,L"t1",error),"restore applies");
  check(bytes(config/L"SAM")==goodSam&&bytes(config/L"SAM.waymark-old-t1")==damagedSam&&bytes(config/L"SAM.waymark-old-t1.LOG1")=="log"&&!fs::exists(config/L"SAM.LOG1")&&hive((config/L"SAM").wstring()).valid,"the damaged hive and its log move aside and the backup copy takes its place");
  registry_restore::undo(plan);check(bytes(config/L"SAM")==damagedSam&&bytes(config/L"SAM.LOG1")=="log"&&!fs::exists(config/L"SAM.waymark-old-t1"),"Undo puts the damaged hive and its log back");
  auto none=registry_restore::plan(win.wstring(),(base/L"Empty").wstring());check(none.steps.empty()&&none.note.find(L"SAM")!=std::wstring::npos,"no usable copy: nothing planned, and the hive is named");
  const auto damagedSystem=std::string("XXXX")+bytes(config/L"SYSTEM").substr(4);{std::ofstream f(config/L"SYSTEM",std::ios::binary);f<<damagedSystem;}auto both=registry_restore::plan(win.wstring(),(config/L"RegBack").wstring());check(both.steps.size()==2,"two damaged hives planned");
  touch(config/L"SYSTEM.LOG1","system log");
  check(!registry_restore::apply(both,L"t2",error,failSecondHiveLog)&&reachedSecondHiveLog&&bytes(config/L"SYSTEM")==damagedSystem&&
   bytes(config/L"SYSTEM.LOG1")=="system log"&&bytes(config/L"SAM")==damagedSam&&bytes(config/L"SAM.LOG1")=="log"&&
   !fs::exists(config/L"SYSTEM.waymark-old-t2")&&!fs::exists(config/L"SYSTEM.waymark-old-t2.LOG1"),"rollback restores the first hive and its log");
  both=registry_restore::plan(win.wstring(),(config/L"RegBack").wstring());
  const bool applied=registry_restore::apply(both,L"later-original",error,replaceNextHive);
  check(!applied&&bytes(config/L"SAM")=="repaired by another tool"&&bytes(config/L"SAM.LOG1")=="log"&&
   bytes(config/L"SYSTEM")==damagedSystem&&bytes(config/L"SYSTEM.LOG1")=="system log"&&
   !fs::exists(config/L"SAM.waymark-old-later-original"),"a later hive replaced during apply survives and earlier work rolls back");
  if(applied)registry_restore::undo(both);
  fs::copy_file(config/L"RegBack"/L"SYSTEM",config/L"SYSTEM",fs::copy_options::overwrite_existing);}
 {const BYTE text[]={'a',0,'b',0,0,0};const BYTE multi[]={'x',0,0,0,'y',0,0,0,0,0};const DWORD dword=26100;BYTE blob[70]{};
  check(valueText(REG_SZ,text,sizeof(text))==L"ab"&&valueText(REG_MULTI_SZ,multi,sizeof(multi))==L"x  |  y"&&valueText(REG_DWORD,reinterpret_cast<const BYTE*>(&dword),4)==L"0x000065f4 (26100)"&&valueText(REG_BINARY,blob,70).find(L"(70 bytes)")!=std::wstring::npos&&std::wstring(typeName(REG_QWORD))==L"REG_QWORD","registry viewer value formatting");}
 check(pending(facts).level==Warn,"pending updates are a warning");check(crashDumps(win.wstring()).level==Note&&crashDumps(win.wstring()).detail.find(L"1 small dump")==0,"crash dumps are counted");
 check(repairFiles(win.wstring()).level==Warn,"no BCD template: boot files cannot be rebuilt from here");touch(win/L"System32"/L"config"/L"BCD-Template");touch(win/L"Boot"/L"PCAT"/L"bootmgr");check(repairFiles(win.wstring()).level==Good,"template and BIOS boot manager present");
 const std::wstring manager=L"Windows Boot Manager\r\n--------------------\r\nidentifier              {9dea862c-5cdd-4e70-acc1-f32b344d4795}\r\ndevice                  partition=S:\r\npath                    \\EFI\\Microsoft\\Boot\\bootmgfw.efi\r\ndescription             Windows Boot Manager\r\ndefault                 {3a1c0000-0000-0000-0000-000000000001}\r\ndisplayorder            {3a1c0000-0000-0000-0000-000000000001}\r\n                        {3a1c0000-0000-0000-0000-000000000002}\r\n\r\n";
 auto loader=[](const wchar_t*id,const wchar_t*drive,const wchar_t*name){return std::wstring(L"Windows Boot Loader\r\n-------------------\r\nidentifier              ")+id+L"\r\ndevice                  partition="+drive+L"\r\npath                    \\Windows\\system32\\winload.efi\r\ndescription             "+name+L"\r\nosdevice                partition="+drive+L"\r\nsystemroot              \\Windows\r\n\r\n";};
 const std::wstring good=manager+loader(L"{3a1c0000-0000-0000-0000-000000000001}",L"Z:",L"Windows 11")+loader(L"{3a1c0000-0000-0000-0000-000000000002}",L"Y:",L"Old Windows");
 auto entries=parseBcd(good);check(entries.size()==3&&entries[0].defaultId==L"{3a1c0000-0000-0000-0000-000000000001}"&&entries[1].osdevice==L"partition=z:"&&entries[2].description==L"Old Windows","bcdedit /v output is parsed");
 auto ok=judgeBcd(L"S:\\EFI\\Microsoft\\Boot\\BCD",good,L"Z:");check(ok.level==Warn&&ok.detail.find(L"by default")!=std::wstring::npos&&ok.detail.find(L"1 entry points")!=std::wstring::npos,"default boot entry found; the entry for a missing Windows is reported");
 const auto clean=manager+loader(L"{3a1c0000-0000-0000-0000-000000000001}",L"Z:",L"Windows 11");
 check(judgeBcdEnumeration(L"S:\\BCD",clean,L"Z:",true,true,0).level==Good,"a completed clean enumeration verifies this Windows");
 for(const auto code:{DWORD(ERROR_TIMEOUT),DWORD(ERROR_INVALID_DATA)}){
  const auto failed=judgeBcdEnumeration(L"S:\\BCD",clean,L"Z:",true,true,code);
  check(failed.level==Warn&&failed.detail.find(L"could not be verified")!=std::wstring::npos,
   "partial default-loader output cannot verify boot configuration after a failed enumeration");
 }
 check(judgeBcdEnumeration(L"S:\\BCD",L"",L"Z:",false,false,0).detail.find(L"could not be copied")!=std::wstring::npos&&
  judgeBcdEnumeration(L"S:\\BCD",L"",L"Z:",true,false,0).detail.find(L"could not be started")!=std::wstring::npos,
  "copy and launch failures report why the store is unverified");
 {const auto listing=manager+loader(L"{3a1c0000-0000-0000-0000-000000000001}",L"Z:",L"Windows 11");
  const auto elsewhere=judgeBcd(L"S:\\BCD",listing,L"Z:",bcdLocation(true,1,true,2));
  const auto unknown=judgeBcd(L"S:\\BCD",listing,L"Z:",bcdLocation(false,2,true,2));
  const auto matching=judgeBcd(L"S:\\BCD",listing,L"Z:",bcdLocation(true,2,true,2));
  check(elsewhere.level==Warn&&elsewhere.detail.find(L"another physical disk")!=std::wstring::npos&&unknown.level==Warn&&matching.level==Good,
   "a boot store can pass only when its physical disk matches the target");}
 check(judgeBcd(L"S:\\BCD",good,L"Y:").level==Warn,"this Windows in the menu but not the default is a warning");
 check(judgeBcd(L"S:\\BCD",good,L"X:").level==Bad,"no entry for this Windows is a problem");check(judgeBcd(L"S:\\BCD",L"garbage",L"Z:").level==Bad,"an unreadable store is a problem");
 {const auto esp=base/L"Esp"/L"EFI"/L"Microsoft"/L"Boot";touch(esp/L"BCD","store-1");touch(esp/L"bootmgfw.efi","manager-1");touch(esp/L"en-US"/L"bootmgfw.efi.mui","text-1");
  journal::Entry boot;boot.what=L"Rebuild";boot.kind=journal::Files;check(journal::backupTree(esp.wstring(),(base/L"Saved").wstring(),boot.files)&&boot.files.size()==3,"every boot file is copied before a boot repair");
  touch(esp/L"BCD","store-2");touch(esp/L"bootmgfw.efi","manager-2");journal::Entry sfc;sfc.what=L"SFC";std::vector<journal::Entry> session{boot,sfc};check(journal::undoable(session)==1,"only changes with a backup count as undoable");
  check(journal::undo(session[0])==0&&session[0].undone&&bytes(esp/L"BCD")=="store-1"&&bytes(esp/L"bootmgfw.efi")=="manager-1"&&bytes(esp/L"en-US"/L"bootmgfw.efi.mui")=="text-1","Undo puts the saved boot files back");
  check(journal::undo(session[1])==0&&!session[1].undone&&journal::undoable(session)==0,"a change that cannot be undone stays listed as such");
  std::vector<journal::Pair> single;check(journal::backupFile((esp/L"BCD").wstring(),(base/L"bcd-before").wstring(),single)&&single.size()==1&&journal::backupFile((base/L"missing").wstring(),(base/L"x").wstring(),single)&&single.size()==1,"a single store is saved; a missing one is simply not listed");}
 {const auto volume=journal::volumeId(base.wstring());
  wchar_t mount[MAX_PATH]{};
  const bool mounted=GetVolumePathNameW(base.c_str(),mount,_countof(mount))!=FALSE;
  check(mounted&&!volume.empty(),"identify the fixture volume for boot Undo");
  const auto fixture=(base/L"BlankBoot").wstring()+L"\\";
  const auto root=mounted&&!volume.empty()?volume+fixture.substr(wcslen(mount)):fixture;
  journal::Entry boot;boot.kind=journal::Files;
  check(journal::backupTree(root+L"EFI\\Microsoft\\Boot",(base/L"BlankSaved").wstring(),boot.files)&&boot.files.empty(),
   "a blank EFI destination can be backed up");
  touch(root+L"EFI\\Microsoft\\Boot\\bootmgfw.efi","old manager");
  check(journal::backupTree(root+L"EFI\\Microsoft\\Boot",(base/L"OneSaved").wstring(),boot.files),"back up the existing EFI manager");
  touch(root+L"EFI\\Microsoft\\Boot\\bootmgfw.efi","rewritten manager");
  const auto bcd=root+L"EFI\\Microsoft\\Boot\\BCD",fallback=root+L"EFI\\Boot\\bootx64.efi";
  const auto unrelated=root+L"EFI\\Microsoft\\Boot\\another-tool.efi";
  touch(bcd,"new BCD");touch(fallback,"new fallback");touch(unrelated,"added during repair");
  journal::Entry blank;blank.kind=journal::Files;
  journal::finishBootRepair(blank,root,true);
  check(blank.kind==journal::Permanent&&!blank.note.empty(),"a boot repair without saved files is not undoable");
  journal::finishBootRepair(boot,root,true);
  journal::pin(boot);
  check(!boot.note.empty()&&journal::undo(boot)==0&&boot.undone&&
   bytes(root+L"EFI\\Microsoft\\Boot\\bootmgfw.efi")=="old manager"&&bytes(unrelated)=="added during repair"&&
   bytes(bcd)=="new BCD"&&bytes(fallback)=="new fallback",
   "Undo restores the manager and preserves every addition without proven ownership");}
 {offline_windows::Facts facts;facts.product=L"Windows 11 Pro";facts.build=L"26100";const std::vector<Check> checks={judgeBcd(L"S:\\BCD",good,L"Z:"),systemFiles(win.wstring()),registry(win.wstring()),pending(facts),
  {L"File system",L"Fixture volume.",Good},{L"Free space",L"Fixture free space.",Good},crashDumps(win.wstring()),repairFiles(win.wstring())};
  journal::Entry boot;boot.what=L"Repair UEFI boot files";boot.kind=journal::Files;boot.files.push_back({L"R:\\x.boot-before\\BCD",L"S:\\EFI\\Microsoft\\Boot\\BCD"});journal::Entry sfc;sfc.what=L"Repair protected system files";journal::Entry undone=boot;undone.undone=true;
  const auto report=recovery_report::text(L"D:\\Windows",facts,checks,{L"bcdboot.exe D:\\Windows /s S: -> exit code 0",L"sfc.exe /scannow -> exit code 1"},{boot,sfc,undone});bool all=checks.size()==8;for(auto&c:checks)all=all&&report.find(c.name+L": "+c.detail)!=std::wstring::npos;
  check(all,"the session report lists every check with its result");check(report.find(L"bcdboot.exe D:\\Windows /s S: -> exit code 0")!=std::wstring::npos&&report.find(L"sfc.exe /scannow -> exit code 1")!=std::wstring::npos,"the session report lists every command with its exit code");
  check(report.find(L"backup: R:\\x.boot-before\\BCD  (of S:\\EFI\\Microsoft\\Boot\\BCD)")!=std::wstring::npos&&report.find(L"[cannot be undone] Repair protected system files")!=std::wstring::npos&&report.find(L"[undone] Repair UEFI boot files")!=std::wstring::npos,"the session report names backups and undo results");
  {int bad=0;for(auto&c:checks)bad+=c.level==offline_windows::Bad;check(report.find(L"\r\n\r\nFound: "+std::to_wstring(bad)+(bad==1?L" problem,":L" problems,"))!=std::wstring::npos&&report.find(L"Done: 2 changes, 1 undone\r\nNext: start this Windows")!=std::wstring::npos,"the report opens with a three-line summary");}
  check(recovery_report::summary({},{})==L"Found: no checks run\r\nDone: nothing changed\r\nNext: no repair was made\r\n","an empty session says nothing was changed");
  {const auto saved=(base/L"session.txt").wstring();check(recovery_report::save(saved,L"one")&&recovery_report::save(saved,L"two")&&bytes(base/L"session.txt")=="two"&&GetFileAttributesW((saved+L".tmp").c_str())==INVALID_FILE_ATTRIBUTES&&!recovery_report::save((base/L"missing"/L"x.txt").wstring(),L"x"),"the session report is replaced in one step");}
  check(offline_windows::sizeText(0)==L"0 KB"&&offline_windows::sizeText(1000)==L"1 KB"&&offline_windows::sizeText(64000)==L"64 KB"&&offline_windows::sizeText(1000000)==L"1 MB"&&offline_windows::sizeText(3000000000ull)==L"3.0 GB","sizes below 1 MB show in KB");
  check(offline_windows::sizeText(999600000ull)==L"1.0 GB"&&offline_windows::sizeText(999400000ull)==L"999 MB"&&offline_windows::sizeText(999500ull)==L"1 MB","a size that rounds up moves to the next unit");
  check(recovery_report::wayBsod(L"D:\\Windows")==L"--windows \"D:\\Windows\"","WayBSOD opens this Windows' crash records");
  check(bench_log::line({L"a",L"b,c",L"say \"hi\""})==L"a,\"b,c\",\"say \"\"hi\"\"\"","bench log fields are quoted as CSV");
  {const auto drivers=base/L"Drv"/L"Windows"/L"System32"/L"drivers";fs::create_directories(drivers);FILETIME crash{};GetSystemTimeAsFileTime(&crash);const unsigned long long day=24ull*3600*10000000ull,now=(unsigned long long)crash.dwHighDateTime<<32|crash.dwLowDateTime;
   auto made=[&](const wchar_t*name,long long days){HANDLE h=CreateFileW((drivers/name).c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);const unsigned long long t=now+days*(long long)day;FILETIME ft{DWORD(t),DWORD(t>>32)};SetFileTime(h,&ft,nullptr,nullptr);CloseHandle(h);};
   made(L"newgpu.sys",-1);made(L"chipset.sys",-3);made(L"old.sys",-30);made(L"later.sys",2);const auto found=offline_windows::driversBefore((base/L"Drv"/L"Windows").wstring(),crash);
   check(found==std::vector<std::wstring>{L"newgpu.sys",L"chipset.sys"},"drivers added in the week before a crash are named, newest first");}
  check(offline_windows::lockedByBitLocker(0x80310000u)&&!offline_windows::lockedByBitLocker(ERROR_ACCESS_DENIED)&&!offline_windows::lockedByBitLocker(ERROR_NOT_READY),"only the BitLocker locked-volume error marks a drive as locked");
  bench_log::key()=L"Software\\Waymark\\OfflineWindowsTests";bench_log::settingsFile()=(base/L"settings.ini").wstring();
  const auto folder=(base/L"Bench").wstring();CreateDirectoryW(folder.c_str(),nullptr);check(bench_log::append(folder,{L"1",L"x"})&&bench_log::append(folder+L"\\",{L"2",L"y"})&&bytes(base/L"Bench"/L"Waymark-activity-log.csv")=="Date,Operation,Image,Source serial,Disk size,SHA-256,Result\r\n1,x\r\n2,y\r\n","the bench log gets its header once, then one line per operation");check(bench_log::lastLog()==folder+L"\\Waymark-activity-log.csv","the last bench log is remembered for Support Tools");RegDeleteTreeW(HKEY_CURRENT_USER,bench_log::key().c_str());}
 std::error_code e;fs::remove_all(base,e);if(failures)return 1;std::cout<<"PASS offline Windows: facts from private hive copies, start-up files, hives, pending updates, dumps, boot repair files, BCD parsing and judging\n";return 0;}
