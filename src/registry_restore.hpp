#pragma once
// Restores damaged offline registry hives from a backup folder (RegBack, or a folder of hive copies). Only hives that
// fail the header check are replaced. The damaged hive and its transaction logs move aside as
// <hive>.waymark-old-<time>, so every restore can be undone; the logs move with it, or Windows would replay old
// changes onto the restored hive.
#include "offline_windows.hpp"
#include <memory>
namespace registry_restore {
inline const wchar_t*const hives[]={L"SYSTEM",L"SOFTWARE",L"SAM",L"SECURITY",L"DEFAULT"};
inline const wchar_t*const logs[]={L"",L".LOG",L".LOG1",L".LOG2"};
struct Step {std::wstring name,from,to,kept;std::vector<std::wstring> moved;bool installed=false;BY_HANDLE_FILE_INFORMATION backup{},original{};bool originalPresent=false;};
struct Plan {std::vector<Step> steps;std::wstring note;};
inline bool usable(const std::wstring& path){
 const auto state=offline_windows::hive(path);
 if(!state.valid||state.dirty)return false;
 offline_windows::HiveCopy copy(path,KEY_READ,{},true);
 return copy.key!=nullptr;
}
inline bool readOriginal(const std::wstring& path,BY_HANDLE_FILE_INFORMATION& version,bool& present){
 const auto attrs=GetFileAttributesW(path.c_str());
 present=attrs!=INVALID_FILE_ATTRIBUTES;
 if(present)return offline_windows::fileVersion(path,version);
 const auto error=GetLastError();
 return error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND;
}
inline bool samePlan(const Plan& a,const Plan& b){
 return a.steps.size()==b.steps.size()&&std::equal(a.steps.begin(),a.steps.end(),b.steps.begin(),[](const Step& x,const Step& y){
  return x.to==y.to&&x.from==y.from&&offline_windows::sameVersion(x.backup,y.backup)&&
   x.originalPresent==y.originalPresent&&(!x.originalPresent||offline_windows::sameVersion(x.original,y.original));
 });
}
inline Plan plan(const std::wstring&windows,const std::wstring&source){Plan p;const auto config=windows+L"\\System32\\config\\";std::wstring damaged,unusable;
 for(auto name:hives){
  const auto from=source+L"\\"+name;
  Step step{name,from,config+name,L"",{}};
  const bool inspected=readOriginal(step.to,step.original,step.originalPresent);
  if(offline_windows::hive(step.to).valid)continue;
  damaged+=(damaged.empty()?L"":L", ")+std::wstring(name);
  BY_HANDLE_FILE_INFORMATION after{};
  if(inspected&&offline_windows::fileVersion(from,step.backup)&&
     usable(from)&&offline_windows::fileVersion(from,after)&&offline_windows::sameVersion(step.backup,after)){
   p.steps.push_back(std::move(step));
  }else unusable+=(unusable.empty()?L"":L", ")+std::wstring(name);}
 if(damaged.empty())p.note=L"No registry file is damaged, so there is nothing to restore.";
 else if(p.steps.empty())p.note=L"The damaged registry files ("+damaged+L") have no usable copy in "+source+L". Choose a folder with backup copies, or repair Windows files instead.";
 else if(!unusable.empty())p.note=L"No usable copy for: "+unusable+L". Only the others are restored.";
 return p;}
// Only this attempt's mutations belong to its rollback; successful moves are retired for safe retries.
inline size_t putBack(Step&s){size_t failed=0;if(s.installed){if(!DeleteFileW(s.to.c_str())&&GetLastError()!=ERROR_FILE_NOT_FOUND&&GetLastError()!=ERROR_PATH_NOT_FOUND)return 1;s.installed=false;}
 for(auto it=s.moved.begin();it!=s.moved.end();){if(MoveFileExW((s.kept+*it).c_str(),(s.to+*it).c_str(),MOVEFILE_WRITE_THROUGH))it=s.moved.erase(it);else{++failed;++it;}}return failed;}
inline size_t undo(Plan&p){size_t failed=0;for(size_t j=p.steps.size();j-->0;)failed+=putBack(p.steps[j]);return failed;}
inline std::vector<BYTE> renameInfo(const std::wstring& path){
 const auto nameBytes=path.size()*sizeof(wchar_t);
 std::vector<BYTE> data(sizeof(FILE_RENAME_INFO)+nameBytes);
 auto* info=reinterpret_cast<FILE_RENAME_INFO*>(data.data());
 info->FileNameLength=DWORD(nameBytes);memcpy(info->FileName,path.data(),nameBytes);
 return data;
}
struct StagedHive {
 offline_windows::FileHandle file{INVALID_HANDLE_VALUE};
 std::vector<BYTE> rename,keepOriginal;
 ~StagedHive(){
  if(file.handle!=INVALID_HANDLE_VALUE){FILE_DISPOSITION_INFO remove{TRUE};SetFileInformationByHandle(file.handle,FileDispositionInfo,&remove,sizeof(remove));}
 }
 bool prepare(const Step& step,const std::wstring& suffix){
  offline_windows::FileHandle source{CreateFileW(step.from.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
  BY_HANDLE_FILE_INFORMATION version{};
  if(!offline_windows::fileVersion(source.handle,version)||!offline_windows::sameVersion(step.backup,version))return false;
  // Keep the staged file open against other writers. A sibling also inherits the normal config folder ACL.
  file.handle=CreateFileW((step.to+suffix).c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(file.handle==INVALID_HANDLE_VALUE||offline_windows::HiveCopy::copyContents(source.handle,file.handle,true)||
     !FlushFileBuffers(file.handle)||!SetFilePointerEx(file.handle,{},nullptr,FILE_BEGIN))return false;
  offline_windows::HiveCopy validation;validation.prepare({});
  if(validation.error)return false;
  {
   offline_windows::FileHandle copy{CreateFileW(validation.copy.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
   if(copy.handle==INVALID_HANDLE_VALUE||offline_windows::HiveCopy::copyContents(file.handle,copy.handle,true))return false;
  }
  validation.load(KEY_READ);
  if(!validation.key)return false;
  rename=renameInfo(step.to);
  if(step.originalPresent)keepOriginal=renameInfo(step.kept);
  return true;
 }
 bool install(){
  if(!SetFileInformationByHandle(file.handle,FileRenameInfo,rename.data(),DWORD(rename.size())))return false;
  CloseHandle(file.handle);file.handle=INVALID_HANDLE_VALUE;return true;
 }
};
// Match and move the same file, excluding writers and other renames until the move completes.
inline bool keepReviewedOriginal(Step& step,std::vector<BYTE>& rename){
 offline_windows::FileHandle original{CreateFileW(step.to.c_str(),DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ,
  nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 if(original.handle==INVALID_HANDLE_VALUE){
  const auto error=GetLastError();
  return !step.originalPresent&&(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND);
 }
 BY_HANDLE_FILE_INFORMATION current{};
 if(!step.originalPresent||!offline_windows::fileVersion(original.handle,current)||!offline_windows::sameVersion(current,step.original)){
  SetLastError(ERROR_REVISION_MISMATCH);
  return false;
 }
 if(!SetFileInformationByHandle(original.handle,FileRenameInfo,rename.data(),DWORD(rename.size())))return false;
 step.moved.emplace_back();
 return true;
}
// All or nothing, with retained ownership metadata if any rollback needs another attempt.
inline bool apply(Plan&p,const std::wstring&stamp,std::wstring&error,decltype(&MoveFileExW) move=MoveFileExW){
 for(auto&s:p.steps){s.kept=s.to+L".waymark-old-"+stamp;for(auto suffix:logs)if(GetFileAttributesW((s.kept+suffix).c_str())!=INVALID_FILE_ATTRIBUTES){error=L"A saved registry copy already uses this backup name. Nothing was changed; retry with a new timestamp.";return false;}}
 // Stage every replacement beside its destination, then load a private copy of those exact bytes.
 std::vector<std::unique_ptr<StagedHive>> staged;
 GUID id{};wchar_t unique[40]{};
 if(FAILED(CoCreateGuid(&id))||!StringFromGUID2(id,unique,_countof(unique))){error=L"A staging name could not be made. Nothing was changed.";return false;}
 const auto stageSuffix=L".waymark-stage-"+std::wstring(unique);
 for(auto& s:p.steps){
  s.moved.reserve(std::size(logs));
  auto copy=std::make_unique<StagedHive>();
  if(!copy->prepare(s,stageSuffix)){
   error=L"The backup for "+s.name+L" changed or could not be staged and opened. Nothing was changed.";
   return false;
  }
  staged.push_back(std::move(copy));
 }
 for(const auto& s:p.steps){
  BY_HANDLE_FILE_INFORMATION current{};bool present=false;
  if(!readOriginal(s.to,current,present)||present!=s.originalPresent||(present&&!offline_windows::sameVersion(current,s.original))){
   error=L"The original "+s.name+L" registry file changed after review. Nothing was changed.";
   return false;
  }
 }
 for(size_t i=0;i<p.steps.size();++i){auto&s=p.steps[i];bool ok=keepReviewedOriginal(s,staged[i]->keepOriginal);
  if(ok)for(auto suffix:logs){if(!*suffix)continue;const auto file=s.to+suffix;if(GetFileAttributesW(file.c_str())==INVALID_FILE_ATTRIBUTES){const auto e=GetLastError();if(e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND)continue;ok=false;break;}if(!move(file.c_str(),(s.kept+suffix).c_str(),MOVEFILE_WRITE_THROUGH)){ok=false;break;}s.moved.push_back(suffix);}
  if(ok){ok=staged[i]->install();s.installed=ok;}
  if(!ok){const auto failure=GetLastError();const auto rollback=undo(p);error=L"The "+s.name+L" registry file could not be replaced (Windows error "+std::to_wstring(failure)+L"). "+(rollback?std::to_wstring(rollback)+L" files could not be put back. Keep this session open and retry Undo all.":L"The files changed by this attempt were put back.");return false;}
  SetFileAttributesW(s.to.c_str(),FILE_ATTRIBUTE_NORMAL);}
 return true;}
}
