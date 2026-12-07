#pragma once
// The session journal behind "Undo all": every change Windows Recovery makes is recorded with what was saved before it,
// and Undo all reverses them newest first. Changes that rewrite files in place (SFC, DISM, CHKDSK) or raw boot sectors
// are recorded as "cannot be undone" so the list never promises more than it can do.
#include <functional>
#include <set>
#include <array>
#include <bcrypt.h>
#pragma comment(lib,"bcrypt.lib")
#include "registry_restore.hpp"
namespace journal {
enum Kind {Permanent,Files,Registry};
using Digest=std::array<BYTE,32>;
using Pair=std::pair<std::wstring,std::wstring>; // saved copy, original location
struct Created {std::wstring path,volume;BY_HANDLE_FILE_INFORMATION version{};};
struct Entry {std::wstring what,note;int kind=Permanent;std::vector<Pair> files;registry_restore::Plan registry;bool undone=false;std::function<size_t()> revert;std::vector<std::wstring> volumes;std::vector<Created> created;std::vector<Digest> hashes;}; // revert: optional extra undo (registry values, services, attributes), returns the number of failures; volumes: see pin()
inline bool guidPath(const std::wstring& path){
 return path.size()>=49&&_wcsnicmp(path.c_str(),L"\\\\?\\Volume{",11)==0&&path.compare(47,2,L"}\\")==0;
}
inline bool atGuidPath(HANDLE handle,const std::wstring& path){
 if(!guidPath(path))return true;
 wchar_t finalPath[32768]{};
 const auto size=GetFinalPathNameByHandleW(handle,finalPath,_countof(finalPath),VOLUME_NAME_GUID);
 return size&&size<_countof(finalPath)&&!_wcsicmp(path.c_str(),finalPath);
}
inline bool parentOnVolume(const std::wstring& path){
 if(!guidPath(path))return true;
 const auto parent=path.substr(0,(std::max)(size_t(49),path.find_last_of(L'\\')));
 offline_windows::FileHandle directory{CreateFileW(parent.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
  nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr)};
 return atGuidPath(directory.handle,parent);
}
// The volume (\\?\Volume{GUID}\) that holds a path, or "" when it cannot be read.
inline std::wstring volumeId(const std::wstring&path){
 if(guidPath(path))return path.substr(0,49);
 wchar_t root[MAX_PATH]{},name[64]{};if(!GetVolumePathNameW(path.c_str(),root,MAX_PATH)||!GetVolumeNameForVolumeMountPointW(root,name,64))return L"";return name;}
// Records which volume each changed file and registry hive is on, so Undo never writes to another disk that has since
// been given the same drive letter (disks are swapped and re-lettered all the time in a recovery session).
inline void pin(Entry&e){e.volumes.clear();for(auto&p:e.files)e.volumes.push_back(volumeId(p.second));for(auto&s:e.registry.steps)e.volumes.push_back(volumeId(s.to));}
inline bool sameVolumes(const Entry&e){
 for(const auto& file:e.created)if(file.volume.empty()||volumeId(file.path)!=file.volume)return false;
 if(e.volumes.empty())return true;
 size_t i=0;
 auto matches=[&](const std::wstring& path){if(i>=e.volumes.size())return false;const auto& was=e.volumes[i++];return was.empty()||(volumeId(path)==was&&parentOnVolume(path));};
 for(auto&p:e.files)if(!matches(p.second))return false;
 for(auto&s:e.registry.steps)if(!matches(s.to))return false;
 return true;}
inline bool missing(DWORD error){return error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND;}
inline std::wstring uniqueSibling(const std::wstring& path,const wchar_t* suffix){
 GUID id{};wchar_t name[40]{};
 if(FAILED(CoCreateGuid(&id))||!StringFromGUID2(id,name,_countof(name)))return {};
 return path+suffix+name;
}
inline bool renameFile(HANDLE file,const std::wstring& to,bool replace=false){
 auto name=registry_restore::renameInfo(to);
 reinterpret_cast<FILE_RENAME_INFO*>(name.data())->ReplaceIfExists=replace?TRUE:FALSE;
 return SetFileInformationByHandle(file,FileRenameInfo,name.data(),DWORD(name.size()))!=FALSE;
}
inline bool deleteFile(HANDLE file){
 FILE_DISPOSITION_INFO remove{TRUE};
 return SetFileInformationByHandle(file,FileDispositionInfo,&remove,sizeof(remove))!=FALSE;
}
// A rebuild record can name only an ordinary sibling backup of the BCD store.
enum class BcdFile { Missing, Present, Invalid };
enum class BcdDecision { Inspect, Restore, Keep };
enum class BcdResult { Cleared, Restored, NeedsDecision, InvalidMarker, WrongPartition, Failed };
struct BcdRecord {std::wstring backup;std::string partition;};
inline std::wstring bcdMarker(const std::wstring& store){return store+L".waymark-rebuild";}
inline BcdRecord parseBcdRecord(const std::wstring& store,const std::string& record){
 const bool legacy=record.compare(0,4,"BCD\n")==0;
 if(!legacy&&record.compare(0,5,"BCD2\n")!=0)return {};
 const auto start=legacy?4u:5u;
 const std::string prefix="BCD.waymark-old-";
 const auto end=record.find('\n',start);
 if(end==record.npos||end<=start+prefix.size()||end>start+prefix.size()+20||record.compare(start,prefix.size(),prefix))return {};
 const auto suffix=record.substr(start+prefix.size(),end-start-prefix.size());
 if(suffix.find_first_not_of("0123456789")!=suffix.npos)return {};
 BcdRecord parsed{store+L".waymark-old-"+std::wstring(suffix.begin(),suffix.end()),{}};
 if(legacy)return end+1==record.size()?parsed:BcdRecord{};
 if(end+2>=record.size()||record.back()!='\n')return {};
 parsed.partition=record.substr(end+1,record.size()-end-2);
 if(parsed.partition.size()>120||parsed.partition.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-:{}")!=record.npos)return {};
 return parsed;
}
inline std::string bcdRecord(const std::wstring& backup,const std::wstring& store,const std::string& partition){
 const auto leaf=backup.substr(store.find_last_of(L'\\')+1);
 std::string record="BCD2\n";
 for(const auto ch:leaf)record+=static_cast<char>(ch);
 return record+"\n"+partition+"\n";
}
template<class Files> std::string publishBcdMarker(Files& files,const std::wstring& store,const std::wstring& backup){
 const auto partition=files.partitionIdentity(store);
 if(partition.empty()||files.state(backup)!=BcdFile::Missing||!files.create(bcdMarker(store),bcdRecord(backup,store,partition)))return {};
 return partition;
}
template<class Files> bool beginBcdRebuild(Files& files,const std::wstring& store,const std::wstring& backup){
 const auto partition=publishBcdMarker(files,store,backup);
 if(partition.empty())return false;
 if(files.partitionIdentity(store)==partition&&files.move(store,backup))return true;
 files.remove(bcdMarker(store)); // the original was never moved
 return false;
}
template<class Files> BcdResult recoverBcdRebuild(Files& files,const std::wstring& store,const BcdRecord& record,BcdDecision choice){
 if(record.backup.empty())return BcdResult::InvalidMarker;
 const auto partition=files.partitionIdentity(store);
 if(partition.empty()||(!record.partition.empty()&&record.partition!=partition))return BcdResult::WrongPartition;
 const auto current=files.state(store),saved=files.state(record.backup);
 if(current==BcdFile::Invalid||saved==BcdFile::Invalid)return BcdResult::Failed;
 if(choice==BcdDecision::Inspect&&(record.partition.empty()||(current==BcdFile::Present&&saved==BcdFile::Present)))
  return BcdResult::NeedsDecision;
 const auto clear=[&]{return files.remove(bcdMarker(store));};
 if(saved==BcdFile::Missing||choice==BcdDecision::Keep)
  return current==BcdFile::Present&&clear()?BcdResult::Cleared:BcdResult::Failed;
 return files.restore(record.backup,store,current==BcdFile::Present)&&clear()?BcdResult::Restored:BcdResult::Failed;
}
template<class Files> bool clearInvalidBcd(Files& files,const std::wstring& store){
 return files.isUsable(store)&&files.remove(bcdMarker(store));
}

class BcdRebuildFiles {
 offline_windows::FileHandle file{INVALID_HANDLE_VALUE};
 offline_windows::FileHandle directory{INVALID_HANDLE_VALUE};
 std::wstring marker;
 bool lockDirectory(const std::wstring& path){
  if(!guidPath(path))return false;
  const auto parent=path.substr(0,path.find_last_of(L'\\'));
  directory.handle=CreateFileW(parent.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,
   FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
  BY_HANDLE_FILE_INFORMATION info{};
  return directory.handle!=INVALID_HANDLE_VALUE&&GetFileInformationByHandle(directory.handle,&info)&&
   (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)&&
   atGuidPath(directory.handle,parent);
 }
 bool acquire(const std::wstring& path,DWORD mode,bool inheritable){
  if(!lockDirectory(path))return false;
  SECURITY_ATTRIBUTES security{sizeof(security),nullptr,inheritable?TRUE:FALSE};
  file.handle=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,0,&security,mode,
   FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_WRITE_THROUGH,nullptr);
  BY_HANDLE_FILE_INFORMATION info{};
  if(!offline_windows::fileVersion(file.handle,info)||!atGuidPath(file.handle,path))return false;
  marker=path;
  return true;
 }
 static HANDLE openStore(const std::wstring& path){
  return CreateFileW(path.c_str(),GENERIC_READ|DELETE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
 }
 static bool checkedStore(HANDLE file,const std::wstring& path){
  BY_HANDLE_FILE_INFORMATION info{};
  return offline_windows::fileVersion(file,info)&&atGuidPath(file,path);
 }
public:
 BcdRebuildFiles()=default;
 BcdRebuildFiles(const BcdRebuildFiles&)=delete;
 BcdRebuildFiles& operator=(const BcdRebuildFiles&)=delete;
 HANDLE inheritedLock()const{return file.handle;}
 std::string partitionIdentity(const std::wstring& store)const{
  if(!guidPath(store))return {};
  const auto volume=store.substr(0,49);
  DWORD serial=0;
  if(!GetVolumeInformationW(volume.c_str(),nullptr,0,&serial,nullptr,nullptr,nullptr,0))return {};
  offline_windows::FileHandle device{CreateFileW(volume.substr(0,48).c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,
   nullptr,OPEN_EXISTING,0,nullptr)};
  PARTITION_INFORMATION_EX partition{};DWORD got=0;
  if(device.handle==INVALID_HANDLE_VALUE||!DeviceIoControl(device.handle,IOCTL_DISK_GET_PARTITION_INFO_EX,
     nullptr,0,&partition,sizeof(partition),&got,nullptr)||got<sizeof(partition)||partition.PartitionLength.QuadPart<=0)return {};
  std::string id;
  if(partition.PartitionStyle==PARTITION_STYLE_GPT){
   wchar_t name[40]{};const GUID zero{};
   if(IsEqualGUID(partition.Gpt.PartitionId,zero)||!StringFromGUID2(partition.Gpt.PartitionId,name,_countof(name)))return {};
   id="GPT:";for(const auto ch:std::wstring(name))id+=static_cast<char>(ch);
  }else if(partition.PartitionStyle==PARTITION_STYLE_MBR){
   VOLUME_DISK_EXTENTS extents{};
   if(!DeviceIoControl(device.handle,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,&extents,sizeof(extents),&got,nullptr)||
      got<sizeof(extents)||extents.NumberOfDiskExtents!=1||extents.Extents[0].StartingOffset.QuadPart!=partition.StartingOffset.QuadPart)return {};
   const auto path=L"\\\\.\\PhysicalDrive"+std::to_wstring(extents.Extents[0].DiskNumber);
   offline_windows::FileHandle disk{CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr)};
   std::vector<BYTE> buffer(65536);
   if(disk.handle==INVALID_HANDLE_VALUE||!DeviceIoControl(disk.handle,IOCTL_DISK_GET_DRIVE_LAYOUT_EX,
      nullptr,0,buffer.data(),DWORD(buffer.size()),&got,nullptr)||got<FIELD_OFFSET(DRIVE_LAYOUT_INFORMATION_EX,PartitionEntry))return {};
   const auto* layout=reinterpret_cast<const DRIVE_LAYOUT_INFORMATION_EX*>(buffer.data());
   if(layout->PartitionStyle!=PARTITION_STYLE_MBR||!layout->Mbr.Signature)return {};
   id="MBR:"+std::to_string(layout->Mbr.Signature);
  }else return {};
  return id+":"+std::to_string(partition.StartingOffset.QuadPart)+":"+std::to_string(partition.PartitionLength.QuadPart)+":"+std::to_string(serial);
 }
 BcdFile state(const std::wstring& path)const{
  const auto attrs=GetFileAttributesW(path.c_str());
  if(attrs==INVALID_FILE_ATTRIBUTES)return missing(GetLastError())?BcdFile::Missing:BcdFile::Invalid;
  return attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)?BcdFile::Invalid:BcdFile::Present;
 }
 bool isUsable(const std::wstring& store)const{
  if(state(store)!=BcdFile::Present)return false;
  offline_windows::FileHandle live{CreateFileW(store.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
  if(!checkedStore(live.handle,store))return false;
  offline_windows::HiveCopy copy(store,KEY_READ,{},true);
  HKEY objects=nullptr;
  const bool valid=copy.key&&RegOpenKeyExW(copy.key,L"Objects",0,KEY_READ,&objects)==ERROR_SUCCESS;
  if(objects)RegCloseKey(objects);
  return valid;
 }
 bool create(const std::wstring& path,const std::string& text){
  const auto staged=uniqueSibling(path,L".stage-");
  if(staged.empty()||!acquire(staged,CREATE_NEW,true))return false;
  DWORD wrote=0;
  if(WriteFile(file.handle,text.data(),DWORD(text.size()),&wrote,nullptr)&&wrote==text.size()&&
     FlushFileBuffers(file.handle)&&renameFile(file.handle,path)){
   marker=path;
   if(FlushFileBuffers(file.handle))return true;
  }
  remove(marker);
  return false;
 }
 bool open(const std::wstring& path,std::string& text){
  return acquire(path,OPEN_EXISTING,false)&&readRecord(text);
 }
 bool readRecord(std::string& text){
  text.clear();
  if(!SetFilePointerEx(file.handle,{},nullptr,FILE_BEGIN))return false;
  char record[256]{};
  DWORD got=0;
  if(!ReadFile(file.handle,record,DWORD(sizeof(record)),&got,nullptr))return false;
  if(got<sizeof(record))text.assign(record,got);
  return true;
 }
 bool move(const std::wstring& from,const std::wstring& to){
  if(marker.empty()||!parentOnVolume(from)||!parentOnVolume(to))return false;
  offline_windows::FileHandle source{openStore(from)};
  return checkedStore(source.handle,from)&&renameFile(source.handle,to);
 }
 bool restore(const std::wstring& backup,const std::wstring& store,bool keepCurrent){
  if(!keepCurrent)return move(backup,store);
  const auto retained=uniqueSibling(store,L".waymark-current-");
  if(retained.empty()||marker.empty()||!parentOnVolume(store)||!parentOnVolume(backup))return false;
  offline_windows::FileHandle current{openStore(store)},saved{openStore(backup)};
  if(!checkedStore(current.handle,store)||!checkedStore(saved.handle,backup)||
     !FlushFileBuffers(file.handle)||!renameFile(current.handle,retained))return false;
  if(renameFile(saved.handle,store))return true;
  renameFile(current.handle,store);
  return false;
 }
 bool remove(const std::wstring& path){
  if(marker!=path||!deleteFile(file.handle))return false;
  CloseHandle(file.handle);file.handle=INVALID_HANDLE_VALUE;marker.clear();
  return true;
 }
};
// Walk only ordinary files and directories. A missing destination tree is normal before a boot repair.
template<class Visit> bool walkTree(const std::wstring& root,const std::wstring& relative,const Visit& visit){
 const auto from=root+relative;
 const auto attrs=GetFileAttributesW(from.c_str());
 if(attrs==INVALID_FILE_ATTRIBUTES)return missing(GetLastError());
 if(!(attrs&FILE_ATTRIBUTE_DIRECTORY)||(attrs&FILE_ATTRIBUTE_REPARSE_POINT)||!visit(from,relative,true))return false;
 WIN32_FIND_DATAW data{};
 HANDLE find=FindFirstFileW((from+L"\\*").c_str(),&data);
 if(find==INVALID_HANDLE_VALUE)return GetLastError()==ERROR_FILE_NOT_FOUND;
 bool ok=true;
 do{
  const std::wstring name=data.cFileName;
  if(name==L"."||name==L"..")continue;
  if(data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT){ok=false;continue;}
  const auto item=relative+L"\\"+name;
  if(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)ok=walkTree(root,item,visit)&&ok;
  else ok=visit(root+item,item,false)&&ok;
 }while(FindNextFileW(find,&data));
 const auto end=GetLastError();FindClose(find);
 return ok&&end==ERROR_NO_MORE_FILES;
}
inline bool sha256(HANDLE file,Digest& digest){
 if(!SetFilePointerEx(file,{},nullptr,FILE_BEGIN))return false;
 BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
 if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
 bool ok=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
 BYTE buffer[65536];
 while(ok){
  DWORD got=0;
  if(!ReadFile(file,buffer,sizeof(buffer),&got,nullptr)){ok=false;break;}
  if(!got)break;
  ok=BCryptHashData(hash,buffer,got,0)>=0;
 }
 ok=ok&&BCryptFinishHash(hash,digest.data(),ULONG(digest.size()),0)>=0;
 if(hash)BCryptDestroyHash(hash);
 BCryptCloseAlgorithmProvider(algorithm,0);
 return ok&&SetFilePointerEx(file,{},nullptr,FILE_BEGIN);
}
inline bool backupFile(const std::wstring& file,const std::wstring& copy,Entry& entry){
 offline_windows::FileHandle source{CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 if(source.handle==INVALID_HANDLE_VALUE)return missing(GetLastError());
 BY_HANDLE_FILE_INFORMATION info{};Digest digest{};
 if(!offline_windows::fileVersion(source.handle,info)||!atGuidPath(source.handle,file)||!sha256(source.handle,digest))return false;
 offline_windows::FileHandle target{CreateFileW(copy.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
 if(target.handle==INVALID_HANDLE_VALUE)return false;
 if(offline_windows::HiveCopy::copyContents(source.handle,target.handle,false)||!FlushFileBuffers(target.handle)){
  deleteFile(target.handle);return false;
 }
 entry.files.push_back({copy,file});entry.hashes.push_back(digest);return true;
}
inline bool backupTree(const std::wstring& from,const std::wstring& to,Entry& entry){
 return walkTree(from,L"",[&](const auto& source,const auto& relative,bool directory){
  const auto copy=to+relative;
  if(directory)return CreateDirectoryW(copy.c_str(),nullptr)!=FALSE||GetLastError()==ERROR_ALREADY_EXISTS;
  return backupFile(source,copy,entry);
 });
}
inline bool restoreVerifiedFile(HANDLE backup,const std::wstring& target){
 if(!parentOnVolume(target))return false;
 const auto staged=uniqueSibling(target,L".waymark-undo-");
 if(staged.empty())return false;
 offline_windows::FileHandle output{CreateFileW(staged.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
 if(output.handle==INVALID_HANDLE_VALUE)return false;
 if(!offline_windows::HiveCopy::copyContents(backup,output.handle,false)&&FlushFileBuffers(output.handle)){
  const auto attributes=GetFileAttributesW(target.c_str());
  if(attributes==INVALID_FILE_ATTRIBUTES?missing(GetLastError()):!(attributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))){
   const bool readOnly=attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_READONLY);
   if(!readOnly||SetFileAttributesW(target.c_str(),FILE_ATTRIBUTE_NORMAL)){
    if(renameFile(output.handle,target,true))return true;
    if(readOnly)SetFileAttributesW(target.c_str(),attributes);
   }
  }
 }
 deleteFile(output.handle);
 return false;
}
inline const std::vector<const wchar_t*>& bootRootFiles(bool uefi){
 static const std::vector<const wchar_t*> efi={L"EFI\\Boot\\bootx64.efi",L"EFI\\Boot\\bootia32.efi",L"EFI\\Boot\\bootaa64.efi"};
 static const std::vector<const wchar_t*> bios={L"bootmgr",L"BOOTNXT"};
 return uefi?efi:bios;
}
// BCDBoot provides no per-file ownership record. Restore saved files and leave additions in place.
inline void finishBootRepair(Entry& e,const std::wstring& root,bool uefi,const std::wstring& movedStore={}){
 std::set<std::wstring> before;
 for(const auto& saved:e.files)before.insert(offline_windows::lower(saved.second));
 if(!movedStore.empty())before.insert(offline_windows::lower(movedStore));
 auto backedUp=[&](const auto& path,const auto&,bool directory){
  return directory||before.count(offline_windows::lower(path));
 };
 bool complete=walkTree(root+(uefi?L"EFI\\Microsoft\\Boot":L"Boot"),L"",backedUp);
 for(auto suffix:bootRootFiles(uefi)){
  const auto path=root+suffix;
  const auto attrs=GetFileAttributesW(path.c_str());
  complete=(attrs==INVALID_FILE_ATTRIBUTES?missing(GetLastError()):backedUp(path,L"",false))&&complete;
 }
 if(!complete)e.note=L"Undo restores saved boot files. Files added during the repair are left in place.";
 if(e.files.empty())e.kind=Permanent;
}
inline bool removeCreated(const Created& file){
 offline_windows::FileHandle opened{CreateFileW(file.path.c_str(),DELETE|FILE_READ_ATTRIBUTES|FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ,
  nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 if(opened.handle==INVALID_HANDLE_VALUE)return missing(GetLastError());
 BY_HANDLE_FILE_INFORMATION current{};
 if(!offline_windows::fileVersion(opened.handle,current)||!offline_windows::sameVersion(file.version,current))return false;
 if(!atGuidPath(opened.handle,file.path))return false;
 FILE_BASIC_INFO basic{};
 if(current.dwFileAttributes&FILE_ATTRIBUTE_READONLY){
  if(!GetFileInformationByHandleEx(opened.handle,FileBasicInfo,&basic,sizeof(basic)))return false;
  FILE_BASIC_INFO writable{};writable.FileAttributes=(basic.FileAttributes&~FILE_ATTRIBUTE_READONLY);
  if(!writable.FileAttributes)writable.FileAttributes=FILE_ATTRIBUTE_NORMAL;
  if(!SetFileInformationByHandle(opened.handle,FileBasicInfo,&writable,sizeof(writable)))return false;
 }
 FILE_DISPOSITION_INFO disposition{TRUE};
 if(SetFileInformationByHandle(opened.handle,FileDispositionInfo,&disposition,sizeof(disposition)))return true;
 if(basic.FileAttributes){FILE_BASIC_INFO restore{};restore.FileAttributes=basic.FileAttributes;SetFileInformationByHandle(opened.handle,FileBasicInfo,&restore,sizeof(restore));}
 return false;
}
// Puts one entry back. Returns the number of files that could not be restored.
inline size_t undo(Entry&e){if(e.undone||e.kind==Permanent)return 0;size_t failed=0;
 if(!sameVolumes(e)){e.note=L"The disk that held this change is no longer at the same drive letter; nothing was put back.";return e.files.size()+e.registry.steps.size()+e.created.size()+1;}
 std::vector<std::unique_ptr<offline_windows::FileHandle>> backups;
 for(size_t i=0;i<e.files.size();++i){
  const auto& path=e.files[i].first;
  auto backup=std::make_unique<offline_windows::FileHandle>();
  backup->handle=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
  BY_HANDLE_FILE_INFORMATION info{};Digest actual{};
  if(i>=e.hashes.size()||!offline_windows::fileVersion(backup->handle,info)||!atGuidPath(backup->handle,path)||
     !sha256(backup->handle,actual)||actual!=e.hashes[i]){
   e.note=L"A boot backup is missing, unreadable, or its SHA-256 has changed. Undo left the live files in place.";
   return e.files.size();
  }
  backups.push_back(std::move(backup));
 }
 if(e.kind==Registry)failed+=registry_restore::undo(e.registry);
 for(size_t i=0;i<e.files.size();++i)if(!restoreVerifiedFile(backups[i]->handle,e.files[i].second))++failed;
 for(auto it=e.created.begin();it!=e.created.end();){
  if(removeCreated(*it))it=e.created.erase(it);
  else{++failed;++it;}
 }
 if(e.revert)failed+=e.revert();
 e.undone=failed==0;return failed;}
inline size_t undoable(const std::vector<Entry>&session){size_t n=0;for(auto&e:session)n+=!e.undone&&e.kind!=Permanent;return n;}
}
