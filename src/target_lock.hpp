#pragma once
// Restore and clone write to a destination whose partitions may be mounted, the way Macrium does it: every volume on the
// destination disk is locked (no other program may use it), and only when all of them are locked are they dismounted
// (Windows lets go of them). The locks are held until the job ends; then Windows re-reads the disk. The disk's online or
// offline setting is never changed. If any volume cannot be locked, every lock taken so far is released and nothing is
// written.
#include <windows.h>
#include <objbase.h>
#include <algorithm>
#pragma comment(lib,"ole32.lib")
#include <memory>
#include <cstddef>
#include <string>
#include <vector>
namespace target_lock {
class Writer {
 HANDLE handle_;
 explicit Writer(HANDLE handle):handle_(handle){}
public:
 Writer(const Writer&)=delete;
 Writer& operator=(const Writer&)=delete;
 ~Writer(){if(handle_){ReleaseMutex(handle_);CloseHandle(handle_);}}
 static std::wstring name(const std::wstring& key){return L"Global\\WaymarkDiskWriter-"+key;}
 static std::unique_ptr<Writer> acquire(const std::wstring& key,std::wstring& note,DWORD& error){
  note.clear();error=ERROR_SUCCESS;
  if(key.empty()){error=ERROR_INVALID_DATA;note=L"The destination has no stable identity. Review the disk again. Nothing was written.";return nullptr;}
  auto writer=std::unique_ptr<Writer>(new Writer(nullptr));
  const auto mutex=name(key);
  HANDLE handle=CreateMutexW(nullptr,FALSE,mutex.c_str());
  if(!handle){error=GetLastError();note=L"The destination writer lock could not be opened. Nothing was written.";return nullptr;}
  const DWORD wait=WaitForSingleObject(handle,0);
  if(wait==WAIT_OBJECT_0){writer->handle_=handle;return writer;}
  if(wait==WAIT_ABANDONED){
   writer->handle_=handle;error=ERROR_ABANDONED_WAIT_0;
   note=L"A previous write to this disk was interrupted. Review the destination again. Nothing was written.";
   return nullptr;
  }
  error=wait==WAIT_TIMEOUT?ERROR_BUSY:GetLastError();
  CloseHandle(handle);
  note=wait==WAIT_TIMEOUT?L"Another WayDisk job is using this destination. Nothing was written.":L"The destination writer lock could not be acquired. Nothing was written.";
  return nullptr;
 }
};
// Called under the destination writer mutex. The generation in each filename
// survives even a process exit before the record body is flushed. Keep any
// acknowledged records until a successful job completes.
class WriterRecords {
 std::wstring directory_,prefix_,created_;
public:
 std::vector<std::wstring> files;
 explicit WriterRecords(const std::wstring& key):prefix_(L"WayDisk-"+key+L"-"){
  const DWORD needed=GetEnvironmentVariableW(L"LOCALAPPDATA",nullptr,0);
  if(!needed)return;
  std::wstring local(needed,L'\0');
  const DWORD length=GetEnvironmentVariableW(L"LOCALAPPDATA",local.data(),needed);
  if(!length||length>=needed)return;
  local.resize(length);
  directory_=local+L"\\Waymark\\";
 }
 DWORD read(){
  files.clear();
  if(directory_.empty())return ERROR_PATH_NOT_FOUND;
  WIN32_FIND_DATAW entry{};
  const auto pattern=directory_+prefix_+L"*.in-progress";
  const HANDLE search=FindFirstFileW(pattern.c_str(),&entry);
  if(search==INVALID_HANDLE_VALUE){
   const DWORD error=GetLastError();
   return error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND?ERROR_SUCCESS:error;
  }
  DWORD error=ERROR_SUCCESS;
  do{
   if(entry.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)){error=ERROR_INVALID_DATA;break;}
   files.emplace_back(entry.cFileName);
  }while(FindNextFileW(search,&entry));
  if(error==ERROR_SUCCESS&&GetLastError()!=ERROR_NO_MORE_FILES)error=GetLastError();
  FindClose(search);
  std::sort(files.begin(),files.end());
  return error;
 }
 DWORD begin(){
  if(directory_.empty())return ERROR_PATH_NOT_FOUND;
  const auto folder=directory_.substr(0,directory_.size()-1);
  if(!CreateDirectoryW(folder.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return GetLastError();
  GUID generation{};
  wchar_t id[39]{};
  if(FAILED(CoCreateGuid(&generation))||!StringFromGUID2(generation,id,39))return ERROR_GEN_FAILURE;
  const auto path=directory_+prefix_+id+L".in-progress";
  HANDLE record=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_FLAG_WRITE_THROUGH,nullptr);
  if(record==INVALID_HANDLE_VALUE)return GetLastError();
  created_=path;
  constexpr char body[]="WayDisk destination write in progress\r\n";
  DWORD written=0,error=ERROR_SUCCESS;
  if(!WriteFile(record,body,sizeof(body)-1,&written,nullptr))error=GetLastError();
  else if(written!=sizeof(body)-1)error=ERROR_WRITE_FAULT;
  else if(!FlushFileBuffers(record))error=GetLastError();
  CloseHandle(record);
  return error;
 }
 DWORD clear(bool completed){
  if(completed)for(const auto& file:files){
   if(!DeleteFileW((directory_+file).c_str())&&GetLastError()!=ERROR_FILE_NOT_FOUND)return GetLastError();
  }
  if(!DeleteFileW(created_.c_str())&&GetLastError()!=ERROR_FILE_NOT_FOUND)return GetLastError();
  return ERROR_SUCCESS;
 }
};
struct Volume {std::wstring name,letter,mount;std::vector<DISK_EXTENT> extents;};
inline bool sameExtents(const std::vector<DISK_EXTENT>& expected,const DISK_EXTENT* observed,size_t count){
 if(expected.size()!=count)return false;
 for(size_t i=0;i<count;++i)if(expected[i].DiskNumber!=observed[i].DiskNumber||
     expected[i].StartingOffset.QuadPart!=observed[i].StartingOffset.QuadPart||
     expected[i].ExtentLength.QuadPart!=observed[i].ExtentLength.QuadPart)return false;
 return true;
}
inline const std::wstring& volumeLabel(const Volume& volume){
 if(!volume.letter.empty())return volume.letter;
 return volume.mount.empty()?volume.name:volume.mount;
}
enum class ExtentScope { Invalid, OtherDisk, Destination, Spanning };
inline ExtentScope extentScope(const VOLUME_DISK_EXTENTS& extents,DWORD bytes,DWORD disk){
 constexpr auto header=offsetof(VOLUME_DISK_EXTENTS,Extents);
 if(bytes<header||!extents.NumberOfDiskExtents||extents.NumberOfDiskExtents>(bytes-header)/sizeof(DISK_EXTENT))return ExtentScope::Invalid;
 bool here=false,other=false;
 for(DWORD i=0;i<extents.NumberOfDiskExtents;++i){
  if(extents.Extents[i].DiskNumber==disk)here=true;
  else other=true;
 }
 if(!here)return ExtentScope::OtherDisk;
 return other?ExtentScope::Spanning:ExtentScope::Destination;
}
// The order of work, kept pure so it can be tested with fakes: lock all, then dismount all; on any failure release all.
template<class Lock,class Dismount,class Release> std::wstring take(const std::vector<Volume>&list,Lock lock,Dismount dismount,Release release,std::vector<HANDLE>&held,DWORD* failure=nullptr){
 held.reserve(held.size()+list.size());
 for(auto&v:list){HANDLE h=lock(v);if(!h){const DWORD error=GetLastError();for(auto x:held)release(x);held.clear();
   if(failure)*failure=error?error:ERROR_LOCK_VIOLATION;
   return volumeLabel(v)+L" on the destination disk could not be locked. Close programs and Explorer windows using it, then Start again. Nothing was written.";}
  held.push_back(h);}
 for(size_t i=0;i<held.size();++i)if(!dismount(held[i])){const DWORD error=GetLastError();for(auto h:held)release(h);held.clear();if(failure)*failure=error?error:ERROR_GEN_FAILURE;return volumeLabel(list[i])+L" on the destination disk could not be dismounted. Nothing was written.";}return L"";}
// WinPE can enumerate a legacy floppy even when its volume cannot open or report disk extents.
inline bool nonTargetFloppy(const wchar_t* device,DWORD error){
 constexpr wchar_t prefix[]=L"\\Device\\Floppy";
 constexpr size_t length=sizeof(prefix)/sizeof(*prefix)-1;
 if((error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_INVALID_FUNCTION)||_wcsnicmp(device,prefix,length))return false;
 const auto* digit=device+length;
 if(*digit<L'0'||*digit>L'9')return false;
 while(*digit>=L'0'&&*digit<=L'9')++digit;
 return !*digit;
}
// Only known volume types or device numbers can be skipped after a failed extent query.
inline bool elsewhere(HANDLE v,DWORD disk,const std::wstring& path){
 const DWORD error=GetLastError();
 if(error==ERROR_NOT_READY||error==ERROR_NO_MEDIA_IN_DRIVE)return true;
 if(error==ERROR_MORE_DATA||error==ERROR_INSUFFICIENT_BUFFER)return false;
 if((error==ERROR_FILE_NOT_FOUND||error==ERROR_INVALID_FUNCTION)&&path.compare(0,4,L"\\\\?\\")==0){
  wchar_t device[MAX_PATH]{};
  if(QueryDosDeviceW(path.c_str()+4,device,MAX_PATH)&&nonTargetFloppy(device,error))return true;
 }
 STORAGE_DEVICE_NUMBER n{};DWORD got=0;
 return v!=INVALID_HANDLE_VALUE&&DeviceIoControl(v,IOCTL_STORAGE_GET_DEVICE_NUMBER,nullptr,0,&n,sizeof(n),&got,nullptr)&&got>=sizeof(n)&&(n.DeviceType!=FILE_DEVICE_DISK||n.DeviceNumber!=disk);
}
// Every volume with an extent on this disk, with its drive letter when it has one.
inline bool volumesOn(DWORD disk,std::vector<Volume>&list,std::wstring* spanning=nullptr){list.clear();wchar_t name[MAX_PATH]{};HANDLE search=FindFirstVolumeW(name,MAX_PATH);if(search==INVALID_HANDLE_VALUE)return GetLastError()==ERROR_NO_MORE_FILES;bool complete=true;
 do{std::wstring path=name;if(path.back()==L'\\')path.pop_back();HANDLE v=CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(v==INVALID_HANDLE_VALUE){if(elsewhere(v,disk,path))continue;complete=false;break;}
  std::vector<BYTE> data(65536);DWORD got=0;const bool ok=DeviceIoControl(v,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,data.data(),DWORD(data.size()),&got,nullptr)!=FALSE;const bool skip=!ok&&elsewhere(v,disk,path);CloseHandle(v);if(skip)continue;if(!ok||got>data.size()||got<offsetof(VOLUME_DISK_EXTENTS,Extents)){complete=false;break;}
  const auto scope=extentScope(*reinterpret_cast<VOLUME_DISK_EXTENTS*>(data.data()),got,disk);
  if(scope==ExtentScope::Invalid){complete=false;break;}
  if(scope==ExtentScope::OtherDisk)continue;
  Volume vol;vol.name=name;wchar_t paths[MAX_PATH*2]{};DWORD length=0;
  if(GetVolumePathNamesForVolumeNameW(name,paths,MAX_PATH*2,&length)&&paths[0]){
   vol.mount=paths;
   for(const wchar_t* mount=paths;*mount;mount+=wcslen(mount)+1){
    if(wcslen(mount)==3&&mount[1]==L':'&&mount[2]==L'\\'){vol.letter.assign(mount,2);break;}
   }
  }
  if(scope==ExtentScope::Spanning){if(spanning)*spanning=volumeLabel(vol);complete=false;break;}
  const auto extents=reinterpret_cast<const VOLUME_DISK_EXTENTS*>(data.data());
  vol.extents.assign(extents->Extents,extents->Extents+extents->NumberOfDiskExtents);
  list.push_back(std::move(vol));
 }while(FindNextVolumeW(search,name,MAX_PATH));const auto end=GetLastError();FindVolumeClose(search);return complete&&end==ERROR_NO_MORE_FILES;}
// Three tries a short moment apart: Explorer and indexers often let go of a volume within a second.
inline bool currentExtentsMatch(HANDLE volume,const Volume& reviewed){
 std::vector<BYTE> data(65536);DWORD got=0;
 if(!DeviceIoControl(volume,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,data.data(),DWORD(data.size()),&got,nullptr)||
    reviewed.extents.empty()||got>data.size()||got<offsetof(VOLUME_DISK_EXTENTS,Extents)){SetLastError(ERROR_DEVICE_NOT_CONNECTED);return false;}
 const auto current=reinterpret_cast<const VOLUME_DISK_EXTENTS*>(data.data());
 if(extentScope(*current,got,reviewed.extents.front().DiskNumber)!=ExtentScope::Destination||
    !sameExtents(reviewed.extents,current->Extents,current->NumberOfDiskExtents)){SetLastError(ERROR_DEVICE_NOT_CONNECTED);return false;}
 return true;
}
inline HANDLE lockOne(const Volume&v){std::wstring path=v.name;if(!path.empty()&&path.back()==L'\\')path.pop_back();
 DWORD error=ERROR_LOCK_VIOLATION;for(int attempt=0;attempt<3;++attempt){HANDLE h=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(h!=INVALID_HANDLE_VALUE){DWORD got=0;if(currentExtentsMatch(h,v)&&DeviceIoControl(h,FSCTL_LOCK_VOLUME,nullptr,0,nullptr,0,&got,nullptr))return h;error=GetLastError();CloseHandle(h);}else error=GetLastError();if(attempt<2)Sleep(300);}SetLastError(error?error:ERROR_LOCK_VIOLATION);
 return nullptr;}
struct Held {std::vector<HANDLE> handles;~Held(){for(auto h:handles){DWORD got=0;DeviceIoControl(h,FSCTL_UNLOCK_VOLUME,nullptr,0,nullptr,0,&got,nullptr);CloseHandle(h);}}};
template<class StillReviewed> inline std::shared_ptr<Held> lockDisk(DWORD disk,StillReviewed stillReviewed,std::wstring&error,DWORD&failure){auto held=std::make_shared<Held>();
 failure=ERROR_SUCCESS;
 std::wstring spanning;std::vector<Volume> list;
 if(!volumesOn(disk,list,&spanning)){
  failure=spanning.empty()?ERROR_GEN_FAILURE:ERROR_NOT_SUPPORTED;
  error=spanning.empty()?L"Destination volumes could not be completely inspected. Nothing was written. Reconnect the disk and retry.":spanning+L" spans the destination disk and another disk. Waymark cannot safely lock it for cloning or restore. Nothing was written.";
  return nullptr;
 }
 if(!stillReviewed()){failure=ERROR_DEVICE_NOT_CONNECTED;error=L"Destination identity changed. Review the disk again. Nothing was written.";return nullptr;}
 size_t dismounting=0;
 error=take(list,[&](const Volume& volume){if(!stillReviewed()){SetLastError(ERROR_DEVICE_NOT_CONNECTED);return HANDLE(nullptr);}return lockOne(volume);},
  [&](HANDLE h){if(!stillReviewed()){SetLastError(ERROR_DEVICE_NOT_CONNECTED);return false;}
   DWORD got=0;return currentExtentsMatch(h,list[dismounting++])&&DeviceIoControl(h,FSCTL_DISMOUNT_VOLUME,nullptr,0,nullptr,0,&got,nullptr)!=FALSE;},
  [](HANDLE h){CloseHandle(h);},held->handles,&failure);
 return error.empty()?held:nullptr;}
}
