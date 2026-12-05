#pragma once
#include <windows.h>
#include <filesystem>
#include <memory>
#include <utility>
#include <atomic>
#include "network_windows.hpp"
#include <string>
#include <stdexcept>
#ifdef NETWORK_RESCUE_TEST
#include <functional>
#endif
namespace driver_import {
namespace fs=std::filesystem;
using net_windows::ioPath;
using net_windows::plainPath;
struct PathTooLong {};
inline fs::path absolutePath(const fs::path& path){
 const auto plain=plainPath(path);
 return (plain.is_absolute()?plain:fs::absolute(plain)).lexically_normal();
}
inline bool Within(const fs::path& child,const fs::path& parent){
 auto a=child.lexically_normal(),b=parent.lexically_normal();auto x=a.begin(),y=b.begin();
 for(;y!=b.end();++x,++y)if(x==a.end()||CompareStringOrdinal(x->c_str(),-1,y->c_str(),-1,TRUE)!=CSTR_EQUAL)return false;return true;
}
inline bool Separate(const fs::path& source,const fs::path& root){return !Within(source,root)&&!Within(root,source);}
inline void NoReparse(const fs::path& path){fs::path part;for(const auto& name:plainPath(path)){part/=name;if(part==part.root_name())continue;DWORD a=GetFileAttributesW(ioPath(part).c_str());if(a==INVALID_FILE_ATTRIBUTES || a&FILE_ATTRIBUTE_REPARSE_POINT)throw std::runtime_error("unavailable/reparse path");}}
template<class AfterCopy> inline void CopyPackage(const fs::path& source,const fs::path& stage,std::atomic<bool>& cancel,AfterCopy afterCopy,bool forSetup=false){
 for(const auto& entry:fs::recursive_directory_iterator(ioPath(source))){
  const auto file=plainPath(entry.path());
  if(cancel.load())throw std::runtime_error("import cancelled");NoReparse(file);if(!entry.is_regular_file())continue;
  const auto dest=stage/file.lexically_relative(source);
  if(forSetup&&!net_windows::setupPath(dest))throw PathTooLong{};
  fs::create_directories(ioPath(dest.parent_path()));
  BOOL cancelled=FALSE;auto progress=[](LARGE_INTEGER,LARGE_INTEGER,LARGE_INTEGER,LARGE_INTEGER,DWORD,DWORD,HANDLE,HANDLE,LPVOID context)->DWORD{return static_cast<std::atomic<bool>*>(context)->load()?PROGRESS_CANCEL:PROGRESS_CONTINUE;};
  if(!CopyFileExW(ioPath(file).c_str(),ioPath(dest).c_str(),progress,&cancel,&cancelled,COPY_FILE_FAIL_IF_EXISTS|COPY_FILE_COPY_SYMLINK))throw std::runtime_error("package copy failed");
  NoReparse(dest);afterCopy(dest);
 }
 if(cancel.load())throw std::runtime_error("import cancelled");
}
// An unpublished copy has one owner, including while confirmation is open.
class Snapshot {
 fs::path folder,extended;
public:
 explicit Snapshot(fs::path path):folder(std::move(path)),extended(ioPath(folder)){
  if(!fs::create_directory(extended))throw std::runtime_error("staging collision");
 }
 Snapshot(const Snapshot&)=delete;
 Snapshot& operator=(const Snapshot&)=delete;
 ~Snapshot(){std::error_code ignored;fs::remove_all(extended,ignored);}
 const fs::path& path() const{return folder;}
};
inline std::unique_ptr<Snapshot> ShortWorkFolder(const fs::path& source,const fs::path& local,const fs::path& relativeInf){
 if(!local.is_absolute()||GetDriveTypeW(local.root_path().c_str())!=DRIVE_FIXED)throw std::runtime_error("local staging unavailable");
 NoReparse(local);
 const auto stage=plainPath(fs::canonical(ioPath(local)))/L"Waymark"/L"NetStage";
 if(!Separate(source,stage))throw std::runtime_error("overlapping package and staging path");
 static std::atomic<unsigned> serial{0};
 const auto work=stage/(std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(++serial));
 if(!net_windows::setupPath(work/relativeInf))throw PathTooLong{};
 for(const auto& folder:{stage.parent_path(),stage}){fs::create_directory(ioPath(folder));NoReparse(folder);}
 return std::make_unique<Snapshot>(work);
}
inline fs::path PackageFolder(const fs::path& inf,const fs::path& root){
 const auto parent=inf.parent_path();
 if(parent==root||!Within(parent,root))return parent;
 return root / *parent.lexically_relative(root).begin();
}
inline std::unique_ptr<Snapshot> SnapshotPackage(fs::path& inf,const fs::path& root,const fs::path& local){
 const auto source=PackageFolder(inf,root);
 if(source==source.root_path())throw std::runtime_error("invalid package path");
 NoReparse(source);
 const auto canonical=plainPath(fs::canonical(ioPath(source)));
 const auto relative=inf.lexically_relative(source);
 auto snapshot=ShortWorkFolder(canonical,local,relative);
 std::atomic<bool> cancel{false};
 CopyPackage(canonical,snapshot->path(),cancel,[](const fs::path&){},true);
 inf=snapshot->path()/relative;
 return snapshot;
}
// weakly_canonical on a missing \?\ path walks every ancestor and can fail with access denied on profile
// folders; canonicalise only the nearest existing ancestor and append the missing tail.
inline fs::path ResolvedRoot(const fs::path& path){
 fs::path existing=path.lexically_normal(),rest;
 while(existing!=existing.root_path()&&GetFileAttributesW(ioPath(existing).c_str())==INVALID_FILE_ATTRIBUTES){
  rest=rest.empty()?existing.filename():existing.filename()/rest;existing=existing.parent_path();
 }
 const auto base=plainPath(fs::canonical(ioPath(existing)));return rest.empty()?base:base/rest;
}
inline bool ImportNetInf(const fs::path& inf){
 if(net_windows::setupPath(inf))return net_windows::netInf(inf.c_str());
 const auto local=net_windows::environment(L"LOCALAPPDATA");
 if(local.empty())throw PathTooLong{};
 auto work=ShortWorkFolder(inf.parent_path(),local,L"driver.inf");
 const auto copy=work->path()/L"driver.inf";
 if(!CopyFileW(ioPath(inf).c_str(),copy.c_str(),TRUE))throw std::runtime_error("INF staging failed");
 return net_windows::netInf(copy.c_str());
}
inline fs::path Stage(const fs::path& rawSource,const fs::path& rawRoot,std::atomic<bool>& cancel
#ifdef NETWORK_RESCUE_TEST
 ,const std::function<void(const fs::path&)>& afterCopy={}
#endif
 ){
 const auto input=absolutePath(rawSource),output=absolutePath(rawRoot);
 NoReparse(input);const auto source=plainPath(fs::canonical(ioPath(input))),root=ResolvedRoot(output);
 if(!Separate(source,root))throw std::runtime_error("overlapping source and toolkit");
 // A drive root is never a package: an INF at the top of a USB stick would otherwise copy the whole stick.
 if(source==source.root_path())throw std::runtime_error("a drive root is not a driver package; choose the package folder");
 bool inf=false,longInf=false;
 const auto validInf=[&](const fs::path& path){
  if(_wcsicmp(path.extension().c_str(),L".inf"))return false;
  try{return ImportNetInf(path);}catch(const PathTooLong&){longInf=true;return false;}
 };
 for(const auto& entry:fs::recursive_directory_iterator(ioPath(source))){
  if(cancel.load())throw std::runtime_error("import cancelled");
  const auto path=plainPath(entry.path());NoReparse(path);
  if(entry.is_regular_file()&&validInf(path)){inf=true;break;}
 }
 if(!cancel.load()&&!inf&&longInf)throw PathTooLong{};
 if(cancel.load()||!inf)throw std::runtime_error("cancelled or no network or Bluetooth INF files");
 fs::create_directories(ioPath(output));NoReparse(output);
 // Staging is a sibling, never inside the scanned driver tree.
 auto id=std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());auto stage=root.parent_path()/(L".waymark-import-incomplete-"+id),target=root/(L"Imported-"+id);
 if(!fs::create_directory(ioPath(stage)))throw std::runtime_error("staging collision");inf=false;longInf=false;
 try{ // a cancelled or failed import must not leave its half-copied package behind
 CopyPackage(source,stage,cancel,[&](const fs::path& dest){
#ifdef NETWORK_RESCUE_TEST
  if(afterCopy)afterCopy(dest);
#endif
  if(!inf)inf=validInf(dest);
 });
 if(!cancel.load()&&!inf&&longInf)throw PathTooLong{};
 if(cancel.load()||!inf)throw std::runtime_error("cancelled or no network or Bluetooth INF files");
 fs::rename(ioPath(stage),ioPath(target));return target;
 }catch(...){std::error_code ignored;fs::remove_all(ioPath(stage),ignored);throw;}
}
}
