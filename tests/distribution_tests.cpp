#include "../src/tool_links.hpp"
// Portable runtime home, the quick start-up check and the uninstaller's file rules. Temporary folders only.
#include "../src/runtime_home.hpp"
#include "../src/install_plan.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
namespace fs=std::filesystem;
static int failures=0;
static void check(bool v,const char*why){if(!v){++failures;std::cerr<<"FAIL "<<why<<'\n';}}
static void write(const fs::path&p,const char*text){fs::create_directories(p.parent_path());FILE*f=nullptr;_wfopen_s(&f,p.c_str(),L"wb");fputs(text,f);fclose(f);}
static std::string contents(const fs::path& path){
 std::ifstream in(path,std::ios::binary);
 return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
static DWORD run(const fs::path& image,const std::wstring& args){
 std::wstring command=L"\""+image.wstring()+L"\" "+args;
 STARTUPINFOW startup{};
 startup.cb=sizeof(startup);
 PROCESS_INFORMATION process{};
 if(!CreateProcessW(image.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&process))return MAXDWORD;
 CloseHandle(process.hThread);
 DWORD result=MAXDWORD;
 if(WaitForSingleObject(process.hProcess,10000)==WAIT_OBJECT_0)GetExitCodeProcess(process.hProcess,&result);
 else TerminateProcess(process.hProcess,MAXDWORD);
 CloseHandle(process.hProcess);
 return result;
}
static void interruption(const fs::path& base,const fs::path& self){
 const auto root=fs::absolute(base/L"Interrupted");
 const auto home=root/L"Apps"/L"Home.exe";
 fs::create_directories(home.parent_path());
 fs::copy_file(self,home);
 write(root/L"Apps"/L"previous.dll","old library");
 check(run(self,L"--interrupt \""+root.wstring()+L"\"")==88,"the worker terminates midway through commit");
 check(contents(home)=="new build","the first replacement reached the live directory before termination");
 check(install_plan::recover(root.wstring())==install_plan::Recovery::Restored,"a fresh process restores the interrupted commit");
 check(run(home,L"--old-home")==42&&contents(root/L"Apps"/L"previous.dll")=="old library",
       "the old Home starts after recovery");
 check(install_plan::recover(root.wstring())==install_plan::Recovery::Ready,"restart after recovery can retry Setup");
}
static void transaction(const fs::path& base){
 const auto root=base/L"Transaction";
 const auto stage=root/install_plan::workFolder/L"stage";
 const std::vector<std::wstring> changes{L"Apps\\Home.exe",L"Apps\\New.dll",L"Apps\\Old.dll"};
 const std::vector<std::wstring> owned{changes[0],changes[2]};
 const auto previousHome=root/changes[0], oldDll=root/changes[2];
 write(previousHome,"old Home");write(oldDll,"old dll");write(root/L"Apps"/L"report.txt","user");
 auto prepare=[&]{
  check(install_plan::begin(root.wstring()),"a fresh stage is ready");
  for(const auto& file:changes)write(stage/file,"new build");
 };
 std::wstring path;
 prepare();
 check(install_plan::discard(root.wstring()),"cancel cleans up staging");
 check(contents(previousHome)=="old Home"&&contents(oldDll)=="old dll","cancel leaves the previous build usable");
 prepare();
 HANDLE locked=CreateFileW(oldDll.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
 check(locked!=INVALID_HANDLE_VALUE,"the second old file can be opened without delete sharing");
 check(!install_plan::commit(root.wstring(),changes,owned,path)&&path==changes[2],
       "commit reports the locked file after earlier moves");
 check(install_plan::recover(root.wstring())==install_plan::Recovery::Restored,"rollback restores interrupted replacements");
 check(contents(previousHome)=="old Home"&&contents(oldDll)=="old dll"&&!fs::exists(root/changes[1]),
       "rollback restores replaced files and removes newly installed files");
 if(locked!=INVALID_HANDLE_VALUE)CloseHandle(locked);
 prepare();
 write(root/changes[1],"user data");
 check(!install_plan::commit(root.wstring(),changes,owned,path)&&path==changes[1],
       "Setup refuses an unmanaged file in the new payload's path");
 check(install_plan::discard(root.wstring())&&contents(root/changes[1])=="user data"&&contents(previousHome)=="old Home",
       "a conflict preserves the user file and the previous Home");
 fs::remove(root/changes[1]);
 prepare();
 check(install_plan::commit(root.wstring(),changes,owned,path),"retry commits with the lock closed");
 check(install_plan::discard(root.wstring())&&contents(previousHome)=="new build"&&
       contents(root/changes[1])=="new build"&&contents(root/L"Apps"/L"report.txt")=="user",
       "committed payload and user files survive transaction cleanup");
}
static void preservesUnknownWorkFiles(const fs::path& base){
 const auto root=base/L"UnownedWork", work=root/install_plan::workFolder;
 write(work/L"owner","user's own file");write(work/L"stage"/L"report.txt","user data");
 check(install_plan::recover(root.wstring())==install_plan::Recovery::Blocked&&
       contents(work/L"owner")=="user's own file"&&contents(work/L"stage"/L"report.txt")=="user data",
       "a coincidental work directory and owner name do not authorize cleanup");
 const auto incomplete=base/L"InterruptedOwner", incompleteWork=incomplete/install_plan::workFolder;
 write(incompleteWork/L"owner","");
 check(install_plan::recover(incomplete.wstring())==install_plan::Recovery::Ready&&!fs::exists(incompleteWork),
       "an interruption immediately after creating the marker clears the partial staging directory");
 write(incompleteWork/L"owner","");write(incompleteWork/L"notes.txt","user data");
 check(install_plan::recover(incomplete.wstring())==install_plan::Recovery::Blocked&&fs::exists(incompleteWork/L"owner")&&
       contents(incompleteWork/L"notes.txt")=="user data","an empty marker with other content cannot authorize cleanup");
 const auto owned=base/L"OwnedWork";
 fs::create_directories(owned);
 check(install_plan::begin(owned.wstring()),"owned staging directory created");
 const auto ownedWork=owned/install_plan::workFolder;
 write(ownedWork/L"unrelated.txt","user data");
 write(ownedWork/L"stage"/L"managed.txt","temporary staged file");
 check(!install_plan::discard(owned.wstring())&&contents(ownedWork/L"unrelated.txt")=="user data"&&
       !fs::exists(ownedWork/L"stage"),"cleanup removes staged data and preserves unknown work-directory children");
}
static void lockedUninstallOwnership(const fs::path& base){
 const auto root=base/L"LockedUninstall";
 const std::vector<std::wstring> files{L"Apps\\tool.exe",install_plan::uninstaller,install_plan::fileList};
 write(root/files[0],"tool");
 write(root/install_plan::uninstaller,"uninstaller");
 check(install_plan::writeList((root/install_plan::fileList).wstring(),files),"ownership list written before uninstall");
 HANDLE locked=CreateFileW((root/install_plan::fileList).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
 check(locked!=INVALID_HANDLE_VALUE,"ownership list can be read while deletion is locked");
 check(install_plan::readList((root/install_plan::fileList).wstring())==files,"locked ownership list can be read");
 check(install_plan::removeInstalled(root.wstring(),files)==1&&fs::exists(root/install_plan::uninstaller)&&
       fs::exists(root/install_plan::fileList)&&fs::exists(root/files[0]),"locked ownership prevents deletion and leaves Uninstall available to retry");
 if(locked!=INVALID_HANDLE_VALUE)CloseHandle(locked);
 check(!install_plan::removeInstalled(root.wstring(),files)&&!fs::exists(root/install_plan::uninstaller)&&
       !fs::exists(root/install_plan::fileList)&&!fs::exists(root/files[0]),"uninstall retry removes tools and both metadata files");
}
int wmain(int argc,wchar_t**argv){
 if(argc==2&&!wcscmp(argv[1],L"--old-home"))return 42;
 if(argc==3&&!wcscmp(argv[1],L"--interrupt")){
  const fs::path root=argv[2];
  if(!install_plan::begin(root.wstring()))return 2;
  const std::vector<std::wstring> files{L"Apps\\Home.exe",L"Apps\\previous.dll"};
  for(const auto& file:files)write(root/install_plan::workFolder/L"stage"/file,"new build");
  std::wstring failed;
  install_plan::commit(root.wstring(),files,files,failed,[]{TerminateProcess(GetCurrentProcess(),88);});
  return 3;
 }
 const fs::path base=(argc>1?fs::path(argv[1]):fs::temp_directory_path())/(L"Distribution-"+std::to_wstring(GetCurrentProcessId()));fs::create_directories(base);
 // A pinned asInvoker fixture must stay unchanged between verification and CreateProcess.
 {
  const auto folder=base/L"checked", moved=base/L"moved";
  fs::create_directory(folder);
  const auto exe=folder/L"checked.exe", dependency=folder/L"checked.dll", swap=base/L"replacement.exe";
  wchar_t self[MAX_PATH]{};
  GetModuleFileNameW(nullptr,self,MAX_PATH);
  fs::copy_file(self,exe);
  fs::copy_file(self,swap);
  write(dependency,"first");
  const auto exeHash=secure_launch::sha256(secure_launch::pinExecutable(exe.wstring()).value);
  const auto dllHash=secure_launch::sha256(secure_launch::pinExecutable(dependency.wstring()).value);
  const auto pin=[&](std::vector<secure_launch::Pin>& held){
   return secure_launch::check(exe.wstring(),exeHash,held)&&secure_launch::check(dependency.wstring(),dllHash,held);
  };
  std::vector<secure_launch::Pin> held;
  check(!exeHash.empty()&&!dllHash.empty()&&pin(held),"matching executable and private dependency");
  check(!MoveFileExW(swap.c_str(),exe.c_str(),MOVEFILE_REPLACE_EXISTING),"verified executable cannot be replaced while pinned");
  check(!MoveFileExW(folder.c_str(),moved.c_str(),0),"verified ancestor cannot be renamed while pinned");
  std::wstring command=L"\""+exe.wstring()+L"\" --old-home";
  STARTUPINFOW startup{sizeof(startup)};
  PROCESS_INFORMATION process{};
  const bool started=CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,
                                    base.c_str(),&startup,&process)!=FALSE;
  check(started,"verified asInvoker fixture launches");
  if(started){
   CloseHandle(process.hThread);
   DWORD result=0;
   check(WaitForSingleObject(process.hProcess,10000)==WAIT_OBJECT_0&&
         GetExitCodeProcess(process.hProcess,&result)&&result==42,"verified fixture exit is 42");
   CloseHandle(process.hProcess);
  }
  held.clear();
  const bool renamed=MoveFileExW(folder.c_str(),moved.c_str(),0)!=FALSE;
  check(renamed&&MoveFileExW(moved.c_str(),folder.c_str(),0),"ancestor can be renamed again after closing pins");
  write(dependency,"other");
  check(!pin(held),"same-size private dependency change is blocked");
  held.clear();
  write(exe,"wrong");
  check(!pin(held),"changed executable is blocked");
 }
 check(tool_links::route(tool_links::Kind::Volume,L"waydisk --route-volume 5")==5&&
       tool_links::route(tool_links::Kind::Repair,L"wayfix --route-repair 3391")==3391&&
       !tool_links::route(tool_links::Kind::Repair,L"wayfix --route-repair 3391junk")&&
       !tool_links::route(tool_links::Kind::Volume,L"waydisk --route-volume 27")&&
       !tool_links::route(tool_links::Kind::Volume,L"waydisk --route-volume 5 --drive-health")&&
       !tool_links::route(tool_links::Kind::Temperatures,L"waysense --route-temperatures 2")&&
       !tool_links::route(tool_links::Kind::Volume,L"waydisk --route-volume C:\\file")&&
       !tool_links::route(tool_links::Kind::Program,L"job --route-program 18446744073709551616")&&
       tool_links::identity(L"C:\\Windows\\Program.exe")==tool_links::identity(L"program.exe"),
       "typed routes reject paths and out-of-range values");
 // where the portable edition unpacks
 {auto exe=base/L"Stick";fs::create_directories(exe);auto local=base/L"Local";fs::create_directories(local);
  auto home=runtime_home::choose(exe.wstring(),local.wstring(),L"Runtime-abc",400);check(home==(local/L"Waymark"/L"Runtime-abc").wstring(),"the runtime goes to this PC's local app data, so a USB stick is only read");
  auto beside=runtime_home::choose(exe.wstring(),(exe/L"Waymark.exe").wstring(),L"Runtime-abc",400);check(beside.empty(),"unavailable Local AppData leaves the portable folder untouched");
  auto temp=fs::temp_directory_path().wstring();check(beside.rfind(temp,0)!=0||exe.wstring().rfind(temp,0)==0,"the runtime is never put under %TEMP% by choice");}
 // quick check: size and time stand in for the hash until anything changes
 {auto root=base/L"Runtime";write(root/L"Apps"/L"a.exe","first");write(root/L"Apps"/L"b.dll","second");runtime_home::Stamp s;
  for(auto name:{L"Apps\\a.exe",L"Apps\\b.dll"}){runtime_home::Fact f;check(runtime_home::facts((root/name).wstring(),f),"facts read");f.digest=L"d-"+std::wstring(name);s[name]=f;}
  check(runtime_home::writeStamp(root.wstring(),s),"stamp written");auto back=runtime_home::readStamp(root.wstring());
  check(back.size()==2&&back[L"Apps\\a.exe"].size==5&&back[L"Apps\\b.dll"].digest==L"d-Apps\\b.dll","stamp reads back");
  check(runtime_home::trusted(back,root.wstring(),L"Apps\\a.exe",L"d-Apps\\a.exe"),"an unchanged file is trusted without hashing");
  check(!runtime_home::trusted(back,root.wstring(),L"Apps\\a.exe",L"another-digest"),"a new payload digest is never trusted from an old stamp");
  write(root/L"Apps"/L"a.exe","first!");check(!runtime_home::trusted(back,root.wstring(),L"Apps\\a.exe",L"d-Apps\\a.exe"),"a resized file is hashed again");
  HANDLE h=CreateFileW((root/L"Apps"/L"b.dll").c_str(),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);FILETIME t{};t.dwLowDateTime=12345;SetFileTime(h,nullptr,nullptr,&t);CloseHandle(h);
  check(!runtime_home::trusted(back,root.wstring(),L"Apps\\b.dll",L"d-Apps\\b.dll"),"a file with another time is hashed again");
  check(!runtime_home::trusted(back,root.wstring(),L"Apps\\missing.exe",L"x"),"a file without a stamp line is hashed");}
 // a junction passed as the folder to remove is removed itself; the folder it points to stays untouched
 {auto target=base/L"JunctionTarget";write(target/L"keep.txt","x");const auto link=base/L"JunctionLink";
  const std::wstring command=L"cmd /c mklink /J \""+link.wstring()+L"\" \""+target.wstring()+L"\" >nul";
  check(_wsystem(command.c_str())==0,"test junction created");
  secure_launch::Pin throughJunction;
  secure_launch::DirectoryChain redirected;
  check(!throughJunction.open((link/L"keep.txt").wstring())&&!redirected.open(link.wstring()),"a redirected ancestor blocks the file and directory checks");
  check(runtime_home::chooseCache(link.wstring(),L"Runtime-abc",400).path.empty(),"a redirected Local AppData directory blocks cache preparation");
  check(runtime_home::removeTree(link.wstring())==0&&GetFileAttributesW(link.c_str())==INVALID_FILE_ATTRIBUTES,"a junction root is removed");
  check(GetFileAttributesW((target/L"keep.txt").c_str())!=INVALID_FILE_ATTRIBUTES,"removing a junction root leaves its target untouched");}
 // the old-build sweep leaves a build that is open, and removes it once it is closed
 {auto home=base/L"Home";write(home/L"Runtime-old"/L".waymark-verified","x");write(home/L"Runtime-old"/L"Apps"/L"tool.exe","x");write(home/L"Runtime-new"/L".waymark-verified","x");
  HANDLE open=CreateFileW((home/L"Runtime-old"/L"Apps"/L"tool.exe").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
  check(runtime_home::inUse((home/L"Runtime-old").wstring())&&!runtime_home::inUse((home/L"Runtime-new").wstring()),"a folder with an open file is in use");
  runtime_home::sweepOld(home.wstring(),L"Runtime-",L"Runtime-new");check(fs::exists(home/L"Runtime-old"/L".waymark-verified"),"an older build that is open is not deleted");CloseHandle(open);
  runtime_home::sweepOld(home.wstring(),L"Runtime-",L"Runtime-new");check(!fs::exists(home/L"Runtime-old")&&fs::exists(home/L"Runtime-new"),"once closed, the older build is removed and this build kept");}
 // uninstaller: exactly the listed files, then empty folders; user files and their folders stay
 {auto root=base/L"Program";write(root/L"Apps"/L"Support"/L"X64"/L"tool.exe","x");write(root/L"Apps"/L"Files"/L"x.dll","x");write(root/L"Apps"/L"Files"/L"notes.txt","mine");write(root/L"Images"/L"card.wimg","mine");write(root/L"waymark-files.txt","");
  std::vector<std::wstring> files{L"Apps\\Support\\X64\\tool.exe",L"Apps\\Files\\x.dll",L"..\\outside.txt",L"C:\\Windows\\win.ini"};
  check(install_plan::writeList((root/install_plan::fileList).wstring(),files),"list written");auto list=install_plan::readList((root/install_plan::fileList).wstring());
  check(list.size()==2&&list[0]==files[0],"the list drops anything outside the install folder");
  check(install_plan::removeInstalled(root.wstring(),list)==0,"listed files removed");
  check(!fs::exists(root/L"Apps"/L"Support")&&fs::exists(root/L"Apps"/L"Files"/L"notes.txt")&&fs::exists(root/L"Images"/L"card.wimg"),"emptied folders go; folders with user files stay");
  check(install_plan::removeInstalled(root.wstring(),list)==0,"a second uninstall finds nothing left to remove");}
 transaction(base);
 preservesUnknownWorkFiles(base);
 lockedUninstallOwnership(base);
 wchar_t self[MAX_PATH]{};
 if(GetModuleFileNameW(nullptr,self,MAX_PATH))interruption(base,self);
 else check(false,"fixture path is available for process interruption");
 {const auto root=base/L"Retired";
  const auto retired=root/L"Apps"/L"retired.dll";
  write(retired,"old");write(root/L"Apps"/L"report.txt","user data");
  HANDLE locked=CreateFileW(retired.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
  check(locked!=INVALID_HANDLE_VALUE,"retired file is locked by a fixture");
  std::vector<std::wstring> stillOwned;
  check(install_plan::removeInstalled(root.wstring(),{L"Apps\\retired.dll"},&stillOwned)==1&&
        stillOwned==std::vector<std::wstring>{L"Apps\\retired.dll"}&&fs::exists(retired),
        "a locked retired file remains owned");
  if(locked!=INVALID_HANDLE_VALUE)CloseHandle(locked);
  check(!install_plan::removeInstalled(root.wstring(),stillOwned)&&!fs::exists(retired)&&
        fs::exists(root/L"Apps"/L"report.txt"),"unlocked retired file can be removed and user data stays");}
 {
  const auto root=base/L"vendor-upgrade";
  const std::vector<std::wstring> oldTools={L"apps\\revo\\x64\\RevoUn.exe",L"Apps\\Recovery\\PhotoRec\\qphotorec_win.exe",
   L"Apps\\Recovery\\PhotoRec\\testdisk_win.exe",L"Apps\\Support\\HWMonitor\\HWMonitor_x64.exe",
   L"Apps\\Support\\BlueScreenView\\X64\\BlueScreenView.exe"};
  const std::wstring kept=L"Apps\\Support\\X64\\WaymarkSupport.exe";
  const std::wstring adjacent=L"Apps\\Support\\HWMonitorNotes\\report.txt";
  const std::wstring saved=L"Apps\\Recovery\\my-recovered-photo.jpg";
  auto previous=oldTools;previous.push_back(kept);previous.push_back(adjacent);
  for(const auto& file:previous){fs::create_directories((root/file).parent_path());write(root/file,"fixture");}
  write(root/saved,"user data");
  for(const auto& file:oldTools)check(install_plan::retiredVendorPath(file),"vendor path excluded from Setup");
  check(!install_plan::retiredVendorPath(kept)&&!install_plan::retiredVendorPath(adjacent),"active and adjacent paths remain eligible");
  auto retired=install_plan::retiredFiles(previous,{kept,adjacent});
  check(retired==oldTools&&!install_plan::removeInstalled(root.wstring(),retired),"upgrade retires all five tracked vendor executables");
  for(const auto& file:oldTools)check(!fs::exists(root/file),"retired vendor file is gone");
  for(auto folder:{L"apps\\revo",L"Apps\\Recovery\\PhotoRec",L"Apps\\Support\\BlueScreenView",L"Apps\\Support\\HWMonitor"})
   check(!fs::exists(root/folder),"empty vendor directory is gone");
  check(fs::exists(root/kept)&&fs::exists(root/adjacent)&&fs::exists(root/saved),"upgrade preserves current tools and untracked user data");
 }
 for(auto&s:install_plan::shortcuts())check(install_plan::safeRelative(s.x64)&&install_plan::safeRelative(s.x86),"shortcut targets stay inside the install folder");
 fs::remove_all(base);if(failures)return 1;std::cout<<"PASS distribution: runtime home, quick start-up check, installation recovery, retired ownership, uninstall file rules, vendor upgrade cleanup\n";return 0;}
