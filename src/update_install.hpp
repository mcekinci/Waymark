#pragma once
#include "home_update_check.hpp"
#include "update_crypto.hpp"
#include "packed_runtime.hpp"
#include "install_plan.hpp"
#include <thread>
#include <map>
#pragma comment(lib,"user32.lib")

namespace updater {
namespace fs=std::filesystem;
using secure_launch::Handle;
using home_updates::Result;
using home_updates::Asset;
using home_updates::Transfer;
using install_plan::entry;
using install_plan::Entry;
enum class Mode { Page, Packed, Plain, Setup, Files };
struct Target {
 Mode mode=Mode::Page;
 fs::path launcher;
 std::wstring reason;
 std::wstring distribution=L"Unidentified Waymark copy";
};
inline std::wstring wide(const std::string& s){return {s.begin(),s.end()};}
inline std::wstring environment(LPCWSTR name){
 wchar_t value[32768]{};
 DWORD n=GetEnvironmentVariableW(name,value,_countof(value));
 return n&&n<_countof(value)?value:L"";
}
inline bool writable(const fs::path& folder){
 DWORD flags=0;
 if(!GetVolumeInformationW(folder.root_path().c_str(),nullptr,0,nullptr,nullptr,&flags,nullptr,0)||
    (flags&FILE_READ_ONLY_VOLUME))return false;

 return bool(secure_launch::DirectoryChain::openDirectory(folder.native(),FILE_ADD_FILE));
}
inline std::wstring stamp(const fs::path& path){
 if(!path.is_absolute())return {};
 auto image=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE|LOAD_LIBRARY_AS_IMAGE_RESOURCE);
 if(!image)return {};
 wchar_t id[32]{};
 int length=LoadStringW(image,4901,id,_countof(id));
 FreeLibrary(image);
 return std::wstring(id,length);
}
inline std::wstring idFor(Mode mode){
 switch(mode){
 case Mode::Packed:return L"suite";
 case Mode::Setup:return L"setup";
 case Mode::Plain:return L"plain";
 case Mode::Files:return L"filemanager";
 default:return {};
 }
}
inline Target detect(const std::wstring& id,Mode expected,const fs::path& launcher,bool access){
 if(id==L"pe")return {Mode::Page,{},L"Update the PE drive from Windows.",L"Waymark PE"};
 if(expected==Mode::Page||id!=idFor(expected))
  return {Mode::Page,{},L"The package identity is missing or does not match this installation. Use the release page."};
 auto label=expected==Mode::Setup?L"Waymark installed with Setup":
  expected==Mode::Files?L"WayFile (standalone File Manager)":
  expected==Mode::Plain?L"Waymark portable (folder of files)":L"Waymark portable (single Waymark.exe)";
 if(!access)return {Mode::Page,{},L"Waymark cannot write to this folder. Use the release page.",label};
 return {expected,launcher,{},label};
}
inline bool peSession(){
 HKEY key{};
 auto status=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\MiniNT",0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&key);
 if(key)RegCloseKey(key);
 return !install_plan::absent(status)||stamp(fs::path(checked_tools::root())/L"WaymarkPE.exe")==L"pe";
}
inline bool registeredSetup(const fs::path& root,const std::wstring& arch){
 wchar_t folder[32768]{};
 DWORD size=sizeof(folder);
 HKEY key{};
 if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Waymark",
  0,KEY_QUERY_VALUE|(arch==L"x64"?KEY_WOW64_64KEY:0),&key))return false;
 auto status=RegGetValueW(key,nullptr,L"InstallLocation",RRF_RT_REG_SZ,nullptr,folder,&size);
 RegCloseKey(key);
 return status==ERROR_SUCCESS&&checked_tools::equal(root.native(),folder)&&
  entry((root/install_plan::fileList).native())==Entry::File;
}
inline Target currentTarget(bool pe,bool files=false){
 if(pe)return detect(L"pe",Mode::Page,{},false);
 const fs::path root=checked_tools::root();
 auto ini=root/install_plan::marker;
 auto record=entry(ini.native());
 fs::path launcher=environment(files?L"WAYMARK_FILE_OWNER":L"WAYMARK_OWNER_EXE");
 const auto edition=environment(L"WAYMARK_EDITION");
 Mode expected=Mode::Page;
 std::wstring id;
 if(record==Entry::File&&!files&&!PortableEdition()&&launcher.empty()){
  wchar_t module[32768]{},distribution[32]{},arch[32]{};
  DWORD n=GetModuleFileNameW(nullptr,module,_countof(module));
  GetPrivateProfileStringW(L"Waymark",L"Distribution",L"",distribution,_countof(distribution),ini.c_str());
  GetPrivateProfileStringW(L"Waymark",L"Architecture",L"",arch,_countof(arch),ini.c_str());
  launcher=module;id=distribution;
  if(n&&n<_countof(module)&&checked_tools::equal(arch,sizeof(void*)==8?L"x64":L"x86")&&
     registeredSetup(root,arch)&&checked_tools::equal(launcher.filename().native(),L"WaymarkHome.exe"))
   expected=Mode::Setup;
 }else if(record==Entry::Missing&&(files||PortableEdition())&&launcher.is_absolute()&&
          checked_tools::equal(root.native(),environment(L"WAYMARK_RUNTIME_ROOT"))){
  id=stamp(launcher);
  bool same=checked_tools::equal(launcher.parent_path().native(),root.native());
  if(files&&edition==L"Files"&&!same&&checked_tools::equal(launcher.filename().native(),L"File Manager.exe"))
   expected=Mode::Files;
  if(!files&&checked_tools::equal(launcher.filename().native(),L"Waymark.exe")){
   if(same&&PlainEdition())expected=Mode::Plain;
   if(!same&&(edition.empty()||edition==L"Packed"))expected=Mode::Packed;
  }
 }
 if(expected==Mode::Page||id!=idFor(expected))return detect(id,expected,{},false);
 DWORD attr=GetFileAttributesW(launcher.c_str());
 secure_launch::DirectoryChain location;
 bool access=launcher.is_absolute()&&location.open(launcher.parent_path().native(),0,true)&&attr!=INVALID_FILE_ATTRIBUTES&&
  !(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_READONLY));
 location.parents.clear();
 return detect(id,expected,launcher,access&&writable(launcher.parent_path()));
}
inline std::string package(Mode mode,const std::string& version){
 switch(mode){
 case Mode::Files:return "Waymark-File-Manager-"+version+".zip";
 case Mode::Setup:return "Waymark-Setup-"+version+".exe";
 case Mode::Packed:return "Waymark-Suite-"+version+".zip";
 case Mode::Plain:return "Waymark-Portable-Plain-"+version+".zip";
 default:return {};
 }
}
struct Plan {
 Asset sums,signature,payload;
 bool ready()const{return payload.size!=0;}
};
inline Plan plan(const Result& r,Mode mode){
 if(mode==Mode::Page||r.state!=home_updates::State::Newer||!home_updates::safeUrl(r.url)||
    home_updates::compare(r.version,WAYMARK_VERSION_ASCII)!=1||r.version.front()=='v')return {};
 auto tag=r.url.substr(r.url.rfind('/')+1);
 if(tag!=r.version&&tag!="v"+r.version)return {};
 auto find=[&](const std::string& name,size_t limit){
  Asset result;
  for(const auto& item:r.assets)if(item.name==name){
   if(result.size||!item.size||item.size>limit||item.url!=WAYMARK_RELEASE_URL "download/"+tag+"/"+name)return Asset{};
   result=item;
  }
  return result;
 };
 Plan p{find("SHA256SUMS.txt",65536),find("SHA256SUMS.txt.sig",64),find(package(mode,r.version),128*1024*1024)};
 return p.sums.size&&p.signature.size==64?p:Plan{};
}
inline bool skipped(const std::wstring& path,const std::string& version,bool save=false){
 if(path.empty()||!home_updates::versionParts(version))return false;
 auto value=wide(version);
 if(save)return WritePrivateProfileStringW(L"HomeUpdates",L"Skip",value.c_str(),path.c_str())!=FALSE;
 wchar_t text[64]{};
 GetPrivateProfileStringW(L"HomeUpdates",L"Skip",L"",text,_countof(text),path.c_str());
 return value==text;
}
struct Lock {
 Handle file;
 bool acquire(const fs::path& root){
  file=Handle(CreateFileW((root/L"update.lock").c_str(),GENERIC_READ|DELETE,0,nullptr,CREATE_NEW,
               FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_DELETE_ON_CLOSE,nullptr));
  return bool(file);
 }
};
// Keep the directory in place while permitting child creation and renames.
inline Handle pinFolder(const fs::path& path){
 Handle dir(CreateFileW(path.c_str(),FILE_TRAVERSE|READ_CONTROL,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
    OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
 BY_HANDLE_FILE_INFORMATION info{};
 if(!dir||!GetFileInformationByHandle(dir.value,&info)||
    (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))!=FILE_ATTRIBUTE_DIRECTORY)return Handle();
 return dir;
}
inline bool privateFolder(const fs::path& path){
 PSECURITY_DESCRIPTOR sd=nullptr;
 if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(
    L"O:BAD:P(A;OICI;FA;;;BA)(A;OICI;FA;;;SY)",SDDL_REVISION_1,&sd,nullptr))return false;
 SECURITY_ATTRIBUTES sa{sizeof(sa),sd,FALSE};
 bool ok=CreateDirectoryW(path.c_str(),&sa)!=FALSE;
 LocalFree(sd);
 return ok;
}
inline bool runWait(const fs::path& exe,std::wstring args){
 std::wstring line=L"\""+exe.native()+L"\" "+args;
 STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
 si.dwFlags=STARTF_USESHOWWINDOW;si.wShowWindow=SW_HIDE;
 if(!CreateProcessW(exe.c_str(),line.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
    exe.parent_path().c_str(),&si,&pi))return false;
 Handle process(pi.hProcess),thread(pi.hThread);
 DWORD code=1;
 return WaitForSingleObject(process.value,INFINITE)==WAIT_OBJECT_0&&GetExitCodeProcess(process.value,&code)&&code==0;
}
inline bool extract(const fs::path& file,const fs::path& target,Mode mode){
 wchar_t system[MAX_PATH]{};
 if(!GetSystemDirectoryW(system,MAX_PATH)||!CreateDirectoryW(target.c_str(),nullptr))return false;
 return runWait(fs::path(system)/L"tar.exe",L"-xf \""+file.native()+L"\" -C \""+target.native()+
   L"\""+(mode==Mode::Packed?L" Waymark.exe":mode==Mode::Files?L" \"File Manager.exe\"":L""));
}
struct Change {
 fs::path live,backup,source;
 bool saved=false,put=false;
};
struct Transaction {
 std::vector<Change> changes;
 std::map<fs::path,Handle> directories;
 bool hold(const fs::path& path){
  if(directories.count(path))return true;
  auto dir=pinFolder(path);
  if(!dir)return false;
  directories.emplace(path,std::move(dir));
  return true;
 }
 bool committed=false,handoff=false;
 bool rollback(){
  bool ok=true;
  for(auto it=changes.rbegin();it!=changes.rend();++it){
   if(it->put&&DeleteFileW(it->live.c_str()))it->put=false;
   if(it->saved&&MoveFileW(it->backup.c_str(),it->live.c_str()))it->saved=false;
   if(it->put||it->saved)ok=false;
  }
  return ok;
 }
 ~Transaction(){if(!committed)rollback();}
 bool stage(const fs::path& from,const fs::path& root,Mode mode){
  const auto starter=mode==Mode::Files?L"File Manager.exe":L"Waymark.exe";
  if(entry((from/starter).native())!=Entry::File)return false;
  for(auto& member:fs::recursive_directory_iterator(from)){
   auto path=member.path(),relative=path.lexically_relative(from);
   if(!install_plan::safeRelative(relative.native()))return false;
   auto kind=entry(path.native());
   if(kind==Entry::Directory)continue;
   if(kind!=Entry::File)return false;
   if(mode!=Mode::Plain&&relative!=starter)continue;
   auto live=root/relative;
   auto backup=relative==starter?root/(mode==Mode::Files?L"File Manager.old.exe":L"Waymark.old.exe"):fs::path(live.native()+L".waymark-old");
   if(!install_plan::safeTree(root.native(),relative.native())||entry(backup.native())!=Entry::Missing)return false;
   changes.emplace_back();
   auto& c=changes.back();
   c.live=live;c.backup=backup;c.source=path;
   auto parent=root;
   if(!hold(root))return false;
   for(const auto& part:relative.parent_path()){
    parent/=part;
    if(!CreateDirectoryW(parent.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
    if(!hold(parent))return false;
   }
  }
  return !changes.empty();
 }
 template<class Start> bool apply(const Target& target,Start launch){
  for(auto& c:changes){
   auto before=entry(c.live.native());
   if(before==Entry::File){
    if(!MoveFileW(c.live.c_str(),c.backup.c_str()))return false;
    c.saved=true;
   }else if(before!=Entry::Missing)return false;
   if(!CopyFileW(c.source.c_str(),c.live.c_str(),TRUE))return false;
   c.put=true;
  }
  auto pin=secure_launch::pinExecutable(target.launcher.native());
  if(!pin)return false;
  Handle source;
  for(auto& c:changes)if(c.live==target.launcher)source=secure_launch::pinExecutable(c.source.native());
  auto hash=secure_launch::sha256(pin.value);
  if(!source||hash.empty()||hash!=secure_launch::sha256(source.value)||!launch(target.launcher))return false;
  committed=true;
  for(auto& c:changes)if(c.saved&&(!handoff||c.live!=target.launcher))DeleteFileW(c.backup.c_str());
  return true;
 }
};
// The packed bootstrap rebuilds its command line, so also carry the one-shot
// handoff in the child environment. No paths are accepted from this channel.
// Identify backups by path AND file identity. An argument or an environment
// variable alone must never authorize deletion in a portable folder.
inline Bytes identity(const fs::path& path,HANDLE h){
 BY_HANDLE_FILE_INFORMATION info{};
 if(!GetFileInformationByHandle(h,&info)||info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))return {};
 const DWORD ids[]={info.dwVolumeSerialNumber,info.nFileIndexLow,info.nFileIndexHigh,
   info.ftCreationTime.dwLowDateTime,info.ftCreationTime.dwHighDateTime};
 auto text=path.native();
 CharUpperBuffW(text.data(),DWORD(text.size()));
 return sha(Bytes(reinterpret_cast<const char*>(ids),sizeof(ids))+
            Bytes(reinterpret_cast<const char*>(text.data()),text.size()*sizeof(wchar_t)));
}
inline Bytes backupId(const fs::path& path){
 Handle h(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
          nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
 return h?identity(path,h.value):Bytes{};
}
inline void retire(fs::path path,Bytes expected){
 if(expected.size()!=32)return;
 for(int i=0;i<100;++i){
  Handle h(CreateFileW(path.c_str(),DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
         nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
  if(h){
   if(identity(path,h.value)!=expected)return;
   FILE_DISPOSITION_INFO disposition{TRUE};
   if(SetFileInformationByHandle(h.value,FileDispositionInfo,&disposition,sizeof(disposition)))return;
  }else if(install_plan::absent(GetLastError()))return;
  Sleep(100);
 }
}
inline bool restart(const fs::path& path,const std::string& version,const fs::path& directory={},const Bytes& home={}){
 GUID guid{};
 if(FAILED(CoCreateGuid(&guid)))return false;
 wchar_t id[40]{};
 if(!StringFromGUID2(guid,id,40))return false;
 const auto name=std::wstring(L"Local\\Waymark.Update.")+id;
 Handle event(CreateEventW(nullptr,TRUE,FALSE,name.c_str()));
 if(!event||GetLastError()==ERROR_ALREADY_EXISTS)return false;
 if(!directory.empty()){
  auto launcher=backupId(path.parent_path()/(checked_tools::equal(path.filename().native(),L"File Manager.exe")?L"File Manager.old.exe":L"Waymark.old.exe"));
  if(launcher.size()!=32)return false;
  if(!install_plan::writeNew((directory/id).native(),launcher+home))return false;
 }
 const auto token=wide(version)+L" "+WAYMARK_VERSION_TEXT L" "+id;
 if(!SetEnvironmentVariableW(L"WAYMARK_AFTER_UPDATE",token.c_str()))return false;
 auto error=secure_launch::create(path.native(),L"--after-update " WAYMARK_VERSION_TEXT);
 SetEnvironmentVariableW(L"WAYMARK_AFTER_UPDATE",nullptr);
 return !error&&WaitForSingleObject(event.value,90000)==WAIT_OBJECT_0;
}
inline void homeReady(const std::wstring& old){
 auto token=environment(L"WAYMARK_AFTER_UPDATE");
 SetEnvironmentVariableW(L"WAYMARK_AFTER_UPDATE",nullptr);
 const std::wstring prefix=WAYMARK_VERSION_TEXT L" ";
 if(token.rfind(prefix,0)!=0)return;
 auto end=token.find(L' ',prefix.size());
 if(end==token.npos||token.size()-end!=39)return;
 auto previous=token.substr(prefix.size(),end-prefix.size());
 if((!old.empty()&&previous!=old)||previous.empty()||previous.find_first_not_of(L"0123456789.")!=previous.npos)return;
 auto id=token.substr(end+1);
 GUID guid{};
 if(FAILED(CLSIDFromString(id.c_str(),&guid)))return;
 Handle event(OpenEventW(EVENT_MODIFY_STATE,FALSE,(L"Local\\Waymark.Update."+id).c_str()));
 if(!event)return;
 auto notify=[&]{return SetEvent(event.value)!=FALSE;};
 const bool fileUpdate=environment(L"WAYMARK_EDITION")==L"Files";
 if(!PortableEdition()&&!fileUpdate){notify();return;}
 const auto local=waymark_local::folder();
 auto dir=fs::path(local)/L"updates"/WAYMARK_VERSION_TEXT;
 secure_launch::DirectoryChain chain;
 if(local.empty()||!chain.open(dir.native(),0,true)){notify();return;}
 auto storage=pinFolder(dir);
 if(!storage||!secure_launch::protectedObject(storage.value,true)){notify();return;}
 auto record=secure_launch::pinExecutable((dir/id).native());
 Bytes data(65,0);DWORD n=0;
 if(!record||!ReadFile(record.value,data.data(),65,&n,nullptr)||(n!=32&&n!=64)){notify();return;}
 record.reset();
 auto path=fs::path(environment(fileUpdate?L"WAYMARK_FILE_OWNER":L"WAYMARK_OWNER_EXE")).parent_path()/(fileUpdate?L"File Manager.old.exe":L"Waymark.old.exe");
 wchar_t module[32768]{};
 GetModuleFileNameW(nullptr,module,_countof(module));
 if(!notify())return;
 try{
  std::thread(retire,path,data.substr(0,32)).detach();
  if(n==64)std::thread(retire,fs::path(std::wstring(module)+L".waymark-old"),data.substr(32,32)).detach();
 }catch(...){}

}
inline bool setup(const fs::path& file,const Target& target,decltype(&runWait) run=runWait){
 auto root=target.launcher.parent_path().parent_path().parent_path().parent_path();
 return run(file,L"--quiet --root \""+root.native()+L"\"");
}
inline void sweep(const fs::path& updates){
 for(auto& child:fs::directory_iterator(updates)){
  auto name=child.path().filename().native();
  if(name.find_first_not_of(L"0123456789.")!=name.npos||
     !home_updates::versionParts(child.path().filename().string()))continue;
  auto dir=secure_launch::DirectoryChain::openDirectory(child.path().native(),READ_CONTROL);
  if(!dir||!secure_launch::protectedObject(dir.value,true)||
     entry((child.path()/L".waymark-update").native())!=Entry::File)continue;
  dir.reset();
  std::error_code ec;
  fs::remove_all(child.path(),ec);
 }
}
struct Job {
 Transfer transfer;
 Lock lock;
 fs::path directory,file;
 secure_launch::DirectoryChain held;
 Handle pinned,storage;
 std::wstring failure;
 bool owned=false;
 ~Job(){
  pinned.reset();storage.reset();
  if(owned){std::error_code ec;fs::remove_all(directory,ec);}
 }
 bool prepare(const std::string& version){
  auto local=waymark_local::folder();
  if(local.empty()||!held.open(local,0,true))return false;
  auto updates=fs::path(local)/L"updates";
  if(!CreateDirectoryW(updates.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
  if(!held.open(updates.native(),0,true))return false;
  if(!lock.acquire(updates)){failure=L"Another update may be running. Close it and try again.";return false;}
  sweep(updates);
  directory=updates/wide(version);
  owned=privateFolder(directory);
  if(!owned)return false;
  storage=pinFolder(directory);
  if(!storage||!secure_launch::protectedObject(storage.value,true)){owned=false;return false;}
  return install_plan::writeNew((directory/L".waymark-update").native(),"Waymark update v1");
 }
 template<class Get> Bytes download(const Plan& p,Get get,std::string_view key=publicKey()){
  if(!p.ready()||key.size()!=72)return {};
  auto sums=home_updates::fetchAsset(p.sums,transfer,false,get);
  auto sig=home_updates::fetchAsset(p.signature,transfer,false,get);
  if(!verified(sums,sig,key)){
   failure=L"Waymark could not verify the release signature. No files were installed.";
   return {};
  }
  auto data=home_updates::fetchAsset(p.payload,transfer,true,get);
  if(data.empty()||!matches(sums,p.payload.name,data)){
   failure=L"The download was incomplete or its checksum did not match. No files were installed.";
   return {};
  }
  return data;
 }
 bool fetch(const Result& r,const Target& target){
  auto p=plan(r,target.mode);
  if(!p.ready()||!prepare(r.version))return false;
  auto data=download(p,home_updates::getAsset);
  if(data.empty()||transfer.cancel)return false;
  file=directory/wide(p.payload.name);
  if(!install_plan::writeNew(file.native(),data))return false;
  pinned=secure_launch::pinExecutable(file.native());
  return pinned&&secure_launch::sha256(pinned.value)==wide(hex(sha(data)))&&!transfer.cancel;
 }
 bool install(const Target& target,const std::string& version){
  if(!pinned||target.mode==Mode::Page||file.filename()!=wide(package(target.mode,version)))return false;
  auto live=currentTarget(peSession(),target.mode==Mode::Files);
  if(live.mode!=target.mode||live.launcher!=target.launcher)return false;
  if(target.mode==Mode::Setup){
   if(stamp(file)!=L"setup"||!setup(file,target)){failure=L"Setup could not finish. Close all Waymark tools and retry from the release page.";return false;}
   if(restart(target.launcher,version))return true;
   failure=L"Setup finished. Open Waymark from the Start menu to continue.";
   return false;
  }
  auto stage=directory/L"files";
  if(!extract(file,stage,target.mode)){failure=L"Windows could not unpack the update. Download it from the release page.";return false;}
  auto starter=stage/(target.mode==Mode::Files?L"File Manager.exe":L"Waymark.exe");
  if(stamp(starter)!=idFor(target.mode))return false;
  secure_launch::DirectoryChain destination;
  if(!destination.open(target.launcher.parent_path().native(),0,true))return false;
  Transaction tx;tx.handoff=true;
  if(!tx.hold(target.launcher.parent_path()))return false;
  destination.parents.pop_back();
  if(tx.stage(stage,target.launcher.parent_path(),target.mode)&&
     tx.apply(target,[&](const fs::path& path){
      Bytes home;
      wchar_t module[32768]{};
      if(target.mode==Mode::Plain&&GetModuleFileNameW(nullptr,module,_countof(module))){
       for(auto& c:tx.changes)if(c.saved&&checked_tools::equal(c.live.native(),module))home=backupId(c.backup);
      }
      return restart(path,version,directory,home);
     }))return true;
  failure=tx.rollback()?L"Waymark could not restart. The original files were kept. Close all Waymark tools and retry.":
   L"Waymark could not restore every original file. Keep the backups and download a fresh copy.";
  return false;
 }
};
}
