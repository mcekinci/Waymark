#pragma once
// Waymark PE Builder: service a working copy of the image with %SystemRoot%\System32\dism.exe (the ADK's DISM for the
// ADK source). Step order, 3010 handling, discard retry and the recovery command follow the retired Python builder (0.9.8).
// Cancel is honoured between steps; a running DISM step is never killed.
#include "pe_builder_core.hpp"
#include <atomic>
#include <fstream>
#include <aclapi.h>
#include <sddl.h>
#pragma comment(lib,"advapi32.lib")

namespace peb {
inline DWORD runProcess(const std::wstring& commandLine,std::string& output){
 output.clear();SECURITY_ATTRIBUTES inherit{sizeof(inherit),nullptr,TRUE};HANDLE read=nullptr,write=nullptr;
 if(!CreatePipe(&read,&write,&inherit,0))return GetLastError();
 SetHandleInformation(read,HANDLE_FLAG_INHERIT,0);
 STARTUPINFOW start{sizeof(start)};start.dwFlags=STARTF_USESTDHANDLES;start.hStdOutput=write;start.hStdError=write;start.hStdInput=nullptr;
 PROCESS_INFORMATION process{};std::wstring line=commandLine;
 const BOOL started=CreateProcessW(nullptr,line.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&start,&process);
 const DWORD startError=GetLastError();CloseHandle(write);
 if(!started){CloseHandle(read);return startError?startError:1;}
 char buffer[4096];DWORD got=0;while(ReadFile(read,buffer,sizeof(buffer),&got,nullptr)&&got)output.append(buffer,got);
 CloseHandle(read);WaitForSingleObject(process.hProcess,INFINITE);DWORD code=1;GetExitCodeProcess(process.hProcess,&code);
 CloseHandle(process.hThread);CloseHandle(process.hProcess);return code;}

struct Platform {
 Run run=runProcess;
 std::function<bool(const fs::path&,const fs::path&,std::wstring&)> extract=extractWinre;
 std::function<bool(const fs::path&,WimInfo&,std::wstring&)> info=[](const fs::path& p,WimInfo& i,std::wstring& e){return wimInfo(p,1,i,e);};
 std::function<void(DWORD)> sleep=[](DWORD ms){Sleep(ms);};
};
struct Job {Source source;Payload payload;std::vector<DriverInput> drivers;fs::path work,logs;};
enum Phase {Prepare,Service,Write,Verify,PhaseCount};
using Report=std::function<void(int phase,const std::wstring& text)>;
struct Outcome {bool ok=false,cancelled=false,workKept=false,wlan=false;std::wstring error;fs::path media,iso;std::string sha256;};
struct Stop {std::wstring message;bool cancelled=false;};

inline const wchar_t* const wlanFiles[]={L"net.exe",L"netsh.exe",L"wlanapi.dll",L"wlanhlp.dll",L"wlanmsm.dll",L"wlansec.dll",L"wlansvc.dll"};
inline std::string startupIni(bool prepare){
 return std::string("[LaunchApps]\r\n%SYSTEMROOT%\\System32\\wpeinit.exe\r\n")+
  (prepare?"%SYSTEMROOT%\\System32\\cmd.exe, /d /c %SYSTEMDRIVE%\\Waymark\\prepare-pe.cmd\r\n":"")+
  "%SYSTEMDRIVE%\\Waymark\\Waymark-PE-x64.exe\r\n%SYSTEMROOT%\\System32\\cmd.exe\r\n";}
inline std::string prepareScript(bool pawnio,bool wlan){
 std::string s="@echo off\r\nsetlocal\r\n";
 if(wlan)s+="\"%SYSTEMROOT%\\System32\\net.exe\" start WlanSvc >\"%SYSTEMDRIVE%\\Waymark\\wlan-start.log\" 2>&1\r\n";
 if(pawnio)s+="\"%~dp0Apps\\Legacy\\X64\\PawnIO\\PawnIO_setup.exe\" -install -silent >\"%~dp0pawnio-start.log\" 2>&1\r\n"
              "echo PawnIO setup exit code %ERRORLEVEL%>>\"%~dp0pawnio-start.log\"\r\n";
 return s+"exit /b 0\r\n";}
inline bool writeBytes(const fs::path& p,const std::string& bytes){std::ofstream out(p,std::ios::binary|std::ios::trunc);out.write(bytes.data(),std::streamsize(bytes.size()));return bool(out.flush());}
inline void rememberDrivers(const fs::path& folder){std::wstring e;const auto dir=localFolder({L"PEBuilder"},e);if(dir.empty())return;const auto file=dir/L"driver-folder.txt";if(folder.empty())DeleteFileW(file.c_str());else writeBytes(file,narrow(folder.wstring()));}
inline void appendLog(const fs::path& log,const std::string& text){std::ofstream out(log,std::ios::binary|std::ios::app);out<<text<<"\r\n";}
inline std::wstring quoted(const fs::path& p){return L"\""+p.wstring()+L"\"";}
inline void removeTree(const fs::path& root){
 std::error_code ec;for(fs::recursive_directory_iterator it(root,ec),end;!ec&&it!=end;it.increment(ec))SetFileAttributesW(it->path().c_str(),FILE_ATTRIBUTE_NORMAL);
 fs::remove_all(root,ec);}
// Mount Dir lines from /Get-MountedImageInfo.
inline bool stillMounted(const std::string& report,const fs::path& mount,bool& known){
 known=lower(widen(report)).find(L"no mounted images found")!=std::wstring::npos;bool listed=false;size_t start=0;
 while(start<report.size()){auto stop=report.find('\n',start);if(stop==std::string::npos)stop=report.size();auto line=widen(report.substr(start,stop-start));start=stop+1;
  const auto colon=line.find(L':');if(colon==std::wstring::npos||lower(line.substr(0,colon)).find(L"mount dir")==std::wstring::npos)continue;
  auto value=line.substr(colon+1);while(!value.empty()&&std::iswspace(value.back()))value.pop_back();while(!value.empty()&&std::iswspace(value.front()))value.erase(0,1);
  known=true;if(lower(value)==lower(mount.wstring()))listed=true;}
 return listed;}

// DISM cannot mount anywhere under AppData (error 1920, found 9 Dec), so a build works in a hidden folder at the root of the
// drive that holds %LOCALAPPDATA%, open to Administrators and SYSTEM only and removed after the build (maintainer decision 9 Dec).
inline fs::path workDrive(){const auto local=network_catalog::localData();return local.empty()?fs::path{}:local.root_path()/L"Waymark-PE-work";}
inline bool ownedByAdministrators(const fs::path& p){
 PSID owner=nullptr;PSECURITY_DESCRIPTOR sd=nullptr;
 if(GetNamedSecurityInfoW(p.c_str(),SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION,&owner,nullptr,nullptr,nullptr,&sd)!=ERROR_SUCCESS)return false;
 const bool ok=IsWellKnownSid(owner,WinBuiltinAdministratorsSid)||IsWellKnownSid(owner,WinLocalSystemSid);LocalFree(sd);return ok;}
inline bool processAlive(DWORD pid){HANDLE h=OpenProcess(SYNCHRONIZE,FALSE,pid);if(!h)return GetLastError()==ERROR_ACCESS_DENIED;const bool alive=WaitForSingleObject(h,0)==WAIT_TIMEOUT;CloseHandle(h);return alive;}
struct RemoveEmptyWorkRoot {
 fs::path path;
 secure_launch::Handle pin;
 ~RemoveEmptyWorkRoot(){pin.reset();if(!path.empty())RemoveDirectoryW(path.c_str());}
};

// A standard user can create folders at a drive root: a link there, or a folder not owned by Administrators or SYSTEM, is
// refused (OW: the owner, which is Administrators when elevated). Folders an interrupted build left (work-<stamp>-<pid>) are cleared: a still-mounted image is discarded first, and
// a folder is kept when its image cannot be discarded, when DISM cannot say, or when its builder is still running.
inline fs::path workRoot(const fs::path& root,const fs::path& dism,const Run& run,std::wstring& error,
 const std::function<bool(const fs::path&)>& trusted=ownedByAdministrators,secure_launch::Handle* pin=nullptr){
 if(root.empty()){error=L"Local AppData is not available.";return {};}
 SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,FALSE};
 if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:PAI(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;OW)",SDDL_REVISION_1,&sa.lpSecurityDescriptor,nullptr)){error=L"Waymark could not prepare "+root.wstring()+L".";return {};}
 const bool made=CreateDirectoryW(root.c_str(),&sa)!=FALSE;LocalFree(sa.lpSecurityDescriptor);
 // Another build may try to remove this root before we have populated it.
 secure_launch::Handle held(CreateFileW(root.c_str(),FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
  OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
 if(!held){error=L"Waymark could not open "+root.wstring()+L". Try building again.";return {};}
 const DWORD a=attributes(root);
 if(a==INVALID_FILE_ATTRIBUTES||!(a&FILE_ATTRIBUTE_DIRECTORY)||(a&FILE_ATTRIBUTE_REPARSE_POINT)||!trusted(root)){
  error=L"The folder "+root.wstring()+L" exists but was not made by Waymark. Delete it, then build again.";return {};}
 if(made)SetFileAttributesW(root.c_str(),FILE_ATTRIBUTE_HIDDEN);
 std::string mounts;const bool queried=run(quoted(dism)+L" /English /Get-MountedImageInfo",mounts)==0;std::error_code ec;
 for(fs::directory_iterator it(root,ec),end;!ec&&it!=end;it.increment(ec)){
  const auto name=it->path().filename().wstring();if(name.rfind(L"work-",0)!=0)continue;
  if(const DWORD pid=wcstoul(name.c_str()+name.find_last_of(L'-')+1,nullptr,10);pid&&processAlive(pid))continue;
  const auto mount=it->path()/L"mount";bool known=false;
  if(stillMounted(mounts,mount,known)){std::string out;if(run(quoted(dism)+L" /English /Unmount-Image /MountDir:"+quoted(mount)+L" /Discard",out))continue;}
  else if(!queried||!known)continue;
  removeTree(it->path());}
 if(pin)*pin=std::move(held);
 return root;}

inline Outcome service(const Job& job,const Platform& p,const std::atomic<bool>& cancel,const Report& report){
 Outcome o;const auto media=job.work/L"media",mount=job.work/L"mount",scratch=job.work/L"scratch",log=job.logs/L"build.log",bootWim=media/L"sources"/L"boot.wim";
 bool mounted=false;
 const auto dism=[&](const std::wstring& args,std::string* output=nullptr){
  const auto command=quoted(job.source.dism)+L" /English /ScratchDir:"+quoted(scratch)+L" /LogPath:"+quoted(job.logs/L"DISM.log")+L" "+args;
  appendLog(log,narrow(command));std::string out;const DWORD code=p.run(command,out);appendLog(log,out+"exit code "+std::to_string(code));if(output)*output=out;return code;};
 const auto must=[&](DWORD code,const std::wstring& what,bool restartOk=false){
  if(code&&!(restartOk&&code==3010))throw Stop{what+L" failed (DISM exit code "+std::to_wstring(code)+L")."};};
 const auto checkpoint=[&]{if(cancel)throw Stop{L"The build was cancelled. Nothing was written.",true};};
 const auto copy=[&](const fs::path& from,const fs::path& to){std::error_code ec;fs::create_directories(to.parent_path(),ec);
  if(!CopyFileW(from.c_str(),to.c_str(),TRUE))throw Stop{L"Could not copy "+from.wstring()+L" (Windows error "+std::to_wstring(GetLastError())+L")."};};
 try{
  report(Prepare,L"Preparing the working copy");
  for(auto& d:{job.work,media,media/L"sources",mount,scratch})if(!CreateDirectoryW(d.c_str(),nullptr)&&!isFolder(d))throw Stop{L"Could not create "+d.wstring()+L"."};
  for(auto& f:job.source.boot.files)copy(f.from,media/f.to);
  checkpoint();
  fs::path source=job.source.image;
  if(job.source.kind!=Kind::Adk){
   source=job.work/L"Winre.wim";
   if(job.source.kind==Kind::Media){
    report(Prepare,L"Copying the recovery image from the Windows media");std::wstring error;WimInfo info;
    if(!p.extract(job.source.image,source,error)||!p.info(source,info,error)||!checkPeImage(info,source,error))throw Stop{error};
   }else{report(Prepare,L"Copying this PC's recovery image");copy(job.source.image,source);}
  }
  checkpoint();
  report(Service,L"Making a bootable copy of the image");
  must(dism(L"/Export-Image /SourceImageFile:"+quoted(source)+L" /SourceIndex:1 /DestinationImageFile:"+quoted(bootWim)+L" /Bootable /CheckIntegrity"),L"Exporting the image");
  if(source!=job.source.image)DeleteFileW(source.c_str());
  checkpoint();
  report(Service,L"Opening the image");
  mounted=true; // DISM can register the mount before reporting an error.
  must(dism(L"/Mount-Image /ImageFile:"+quoted(bootWim)+L" /Index:1 /MountDir:"+quoted(mount)),L"Opening the image");
  for(auto& cab:job.source.packages){checkpoint();report(Service,L"Adding "+cab.stem().wstring());must(dism(L"/Image:"+quoted(mount)+L" /Add-Package /PackagePath:"+quoted(cab)),L"Adding "+cab.filename().wstring(),true);}
  if(job.source.kind!=Kind::Adk){
   o.wlan=std::all_of(std::begin(wlanFiles),std::end(wlanFiles),[&](const wchar_t* n){return isFile(mount/L"Windows"/L"System32"/n);});
   appendLog(log,o.wlan?"WinRE WLAN startup enabled.":"WinRE WLAN unavailable: the image lacks the WLAN stack.");}
  for(size_t i=0;i<job.drivers.size();++i){checkpoint();report(Service,L"Adding network drivers ("+std::to_wstring(i+1)+L" of "+std::to_wstring(job.drivers.size())+L")");
   must(dism(L"/Image:"+quoted(mount)+L" /Add-Driver /Driver:"+quoted(job.drivers[i].path)+(job.drivers[i].recurse?L" /Recurse":L"")),L"Adding a network driver",true);}
  checkpoint();
  report(Service,L"Copying Waymark into the image");
  bool pawnio=false;
  for(auto& f:job.payload.files){const auto to=mount/L"Waymark"/f.name;copy(f.path,to);
   if(payloadSha256(to,f.catalogOffset)!=f.sha256)throw Stop{L"A Waymark file changed while it was copied: "+f.name};
   pawnio|=lower(f.name).rfind(L"apps\\legacy\\x64\\pawnio\\",0)==0;}
  if((pawnio||o.wlan)&&!writeBytes(mount/L"Waymark"/L"prepare-pe.cmd",prepareScript(pawnio,o.wlan)))throw Stop{L"Could not write the PE start script."};
  if(!writeBytes(mount/L"Windows"/L"System32"/L"winpeshl.ini",startupIni(pawnio||o.wlan)))throw Stop{L"Could not write winpeshl.ini."};
  checkpoint();
  report(Service,L"Saving the image");
  must(dism(L"/Unmount-Image /MountDir:"+quoted(mount)+L" /Commit"),L"Saving the image");
  mounted=false;o.ok=true;o.media=media;
 }catch(const Stop& s){o.error=s.message;o.cancelled=s.cancelled;}
 catch(const std::exception& e){o.error=widen(e.what());}
 if(mounted){
  bool cleared=false;
  for(DWORD delay:{0ul,1000ul,3000ul}){p.sleep(delay);if(dism(L"/Unmount-Image /MountDir:"+quoted(mount)+L" /Discard")==0){cleared=true;break;}}
  // A failed Mount-Image can leave no registration to discard. Confirm before deleting.
  if(std::string mounts;!cleared&&dism(L"/Get-MountedImageInfo",&mounts)==0){bool known=false;cleared=!stillMounted(mounts,mount,known)&&known;}
  if(!cleared){o.workKept=true;o.error+=L"\n\nDISM could not close the opened image, so the working folder is kept at "+job.work.wstring()+
   L". Run this in an administrator Command Prompt, then delete that folder:\n"+quoted(job.source.dism)+L" /Unmount-Image /MountDir:"+quoted(mount)+L" /Discard";}
 }
 if(!o.ok&&!o.workKept)removeTree(job.work);
 if(!o.ok)appendLog(log,"Build stopped: "+narrow(o.error));
 return o;}
}
