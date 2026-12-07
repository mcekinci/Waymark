#pragma once
// Live source (clone or capture of a mounted disk). At Start every mounted volume is
// locked (FSCTL_LOCK_VOLUME flushes it and keeps every other writer out), so it is read
// raw exactly as on disk. A volume Windows will not lock because it is in use (the
// running C:, open files) is read through a non-persistent VSS copy snapshot instead,
// which needs NTFS. Locks and snapshots go away when the job ends or the process exits.
#include <vss.h>
#include <vswriter.h>
#include <vsbackup.h>
#include "locked_ntfs.hpp"
#pragma comment(lib,"vssapi.lib")
#pragma comment(lib,"ole32.lib")
namespace live {
struct Volume {std::wstring name,fs,letter,label;uint64_t start=0,length=0;bool bitlocker=false,locked=false,snapshot=false,mapped=false;uint64_t excluded=0;bool coldBoot=false;};
inline std::string hr(const char*step,HRESULT h){char b[96];sprintf_s(b,"%s failed (0x%08lX).",step,static_cast<unsigned long>(h));return b;}
inline void native64(){BOOL wow=FALSE;diskclone::need(!IsWow64Process(GetCurrentProcess(),&wow)||!wow,"An in-use volume needs a VSS snapshot, which needs the 64-bit Waymark build; VSS is unavailable to 32-bit programs on 64-bit Windows.");}
inline std::string narrow(const std::wstring&s){std::string n;for(wchar_t c:s)n+=char(c&0x7f);return n;}
/* A volume without extents is skipped only when Windows names its device and that device is not the source disk. */
inline bool sourceExtentQueryRequired(const STORAGE_DEVICE_NUMBER&number,DWORD bytes,DWORD disk){
 return bytes<sizeof(number)||(number.DeviceType!=FILE_DEVICE_CD_ROM&&number.DeviceNumber==disk);
}
/* Returns true for a volume on no physical disk: the WinPE RAM disk X: reports every extent with DiskNumber MAXDWORD.
   Such a volume cannot be on the source disk and is skipped. A mix of real and MAXDWORD extents is still refused. */
inline bool validateExtents(const VOLUME_DISK_EXTENTS&e,DWORD bytes){
 constexpr auto offset=offsetof(VOLUME_DISK_EXTENTS,Extents);
 diskclone::need(bytes>=offset&&e.NumberOfDiskExtents>0&&e.NumberOfDiskExtents<=(bytes-offset)/sizeof(DISK_EXTENT),"Windows returned incomplete volume disk extents; a live copy is refused.");
 bool noDisk=true;for(DWORD i=0;i<e.NumberOfDiskExtents;++i)noDisk&=e.Extents[i].DiskNumber==MAXDWORD;if(noDisk)return true;
 for(DWORD i=0;i<e.NumberOfDiskExtents;++i){
  const auto&extent=e.Extents[i];diskclone::need(extent.DiskNumber!=MAXDWORD&&extent.StartingOffset.QuadPart>=0&&extent.ExtentLength.QuadPart>0,"Windows returned invalid volume disk extents; a live copy is refused.");
 }
 return false;
}
// Every volume with an extent on this disk. Whether it is locked or snapshotted is
// only known at Start, when take() tries the lock.
template<class RawRead> inline bool probeBitLocker(uint64_t start,uint32_t logical,RawRead raw){
 diskclone::need(logical>=512&&logical<=4096&&(logical&(logical-1))==0,"Invalid source logical sector size.");
 unsigned char boot[4096]{};
 diskclone::need(raw(start,boot,logical)==logical,"Cannot read a source volume boot sector.");
 return memcmp(boot+3,"-FVE-FS-",8)==0;
}
template<class RawRead> inline std::vector<Volume> volumes(DWORD disk,uint32_t logical,RawRead raw){
 std::vector<Volume> list;wchar_t name[MAX_PATH]{};HANDLE search=FindFirstVolumeW(name,MAX_PATH);diskclone::need(search!=INVALID_HANDLE_VALUE,"Cannot enumerate volumes on the source disk.");
 struct Guard{HANDLE h;~Guard(){FindVolumeClose(h);}}guard{search};
 do{std::wstring path=name;if(path.back()==L'\\')path.pop_back();image::Handle v(CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));
  diskclone::need(v.valid(),"Cannot open a volume to identify its disk; a live copy is refused.");
  std::vector<BYTE> data(65536);DWORD got=0;
  if(!DeviceIoControl(v.h,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,data.data(),DWORD(data.size()),&got,nullptr)){
   STORAGE_DEVICE_NUMBER number{};got=0;
   if(DeviceIoControl(v.h,IOCTL_STORAGE_GET_DEVICE_NUMBER,nullptr,0,&number,sizeof(number),&got,nullptr)&&!sourceExtentQueryRequired(number,got,disk))continue;
   throw std::runtime_error("Cannot identify which disks a volume uses; a live copy is refused.");
  }
  auto e=reinterpret_cast<VOLUME_DISK_EXTENTS*>(data.data());if(validateExtents(*e,got))continue;bool here=false;for(DWORD i=0;i<e->NumberOfDiskExtents;++i)here|=e->Extents[i].DiskNumber==disk;if(!here)continue;
  diskclone::need(e->NumberOfDiskExtents==1,"A spanned or striped volume uses the source disk; a live copy is refused.");
  Volume vol;vol.name=name;vol.start=e->Extents[0].StartingOffset.QuadPart;vol.length=e->Extents[0].ExtentLength.QuadPart;wchar_t fs[MAX_PATH]{};
  wchar_t label[MAX_PATH]{};if(GetVolumeInformationW(name,label,MAX_PATH,nullptr,nullptr,nullptr,fs,MAX_PATH)){vol.fs=fs;vol.label=label;}
  wchar_t paths[MAX_PATH*2]{};DWORD length=0;if(GetVolumePathNamesForVolumeNameW(name,paths,MAX_PATH*2,&length)&&paths[0]&&paths[1]==L':')vol.letter=std::wstring(paths,2);
  // BitLocker keeps "-FVE-FS-" in the raw boot sector. Locked, it is copied still encrypted; a snapshot would copy it decrypted.
  vol.bitlocker=probeBitLocker(vol.start,logical,raw);
  list.push_back(vol);
 }while(FindNextVolumeW(search,name,MAX_PATH));
 diskclone::need(GetLastError()==ERROR_NO_MORE_FILES,"Volume discovery did not finish; a live copy is refused.");
 return list;
}
inline void requireFileSystem(const Volume&v){
 diskclone::need(!v.fs.empty(),"A source volume could not be locked and its file system is unavailable; a live copy is refused.");
}
inline std::wstring exclusionNote(const std::vector<Volume>& list){
 uint64_t bytes=0;bool coldBoot=false;
 for(const auto& v:list){bytes+=v.excluded;coldBoot|=v.coldBoot;}
 std::wstring note;
 if(bytes)note+=L"\r\nPaging and hibernation data left out: "+image::sizeLabel(bytes)+L".";
 if(coldBoot)note+=L"\r\nThe hibernation header is saved as zeros. Windows starts cold on the affected volume and any saved hibernation session is discarded.";
 return note;
}
inline std::wstring describe(const std::vector<Volume>&list){std::wstring out=L"Live source volumes:";if(list.empty())out+=L" none mounted; the disk is read raw.";
 for(auto&v:list)out+=L"\r\n  offset "+std::to_wstring(v.start)+L", bytes "+std::to_wstring(v.length)+L", "+(v.fs.empty()?L"no file system":v.fs)+(v.bitlocker?L" (BitLocker)":L"")+(v.snapshot?L" - read from a VSS snapshot, free space copied as zeros":v.mapped?L" - locked while read, free space copied as zeros":v.locked?L" - locked while read":L" - locked at Start; if in use, NTFS is read from a VSS snapshot, anything else is refused");return out+exclusionNote(list);}
struct Snapshot {
 IVssBackupComponents*vss=nullptr,*opened=nullptr;bool com=false;std::vector<std::shared_ptr<image::Handle>> devices,locks; // opened: reads persistent snapshots of an interrupted capture
 ~Snapshot(){devices.clear();locks.clear();if(vss){IVssAsync*a=nullptr;if(SUCCEEDED(vss->BackupComplete(&a))&&a){a->Wait();a->Release();}vss->Release();}if(opened)opened->Release();if(com)CoUninitialize();}
};
inline void wait(IVssAsync*a,const char*step){diskclone::need(a!=nullptr,step);HRESULT h=a->Wait(),status=E_FAIL;if(SUCCEEDED(h))h=a->QueryStatus(&status,nullptr);a->Release();if(SUCCEEDED(h))h=status==VSS_S_ASYNC_FINISHED?S_OK:status;if(FAILED(h)||h!=S_OK)throw std::runtime_error(hr(step,h));}
inline void ok(HRESULT h,const char*step){if(FAILED(h))throw std::runtime_error(hr(step,h));}
// FSCTL_LOCK_VOLUME fails while any other handle has the volume open. Read access is tried first.
inline std::shared_ptr<image::Handle> lock(const std::wstring&volume){std::wstring path=volume;if(!path.empty()&&path.back()==L'\\')path.pop_back();DWORD got=0;
 for(DWORD access:{DWORD(GENERIC_READ),DWORD(GENERIC_READ|GENERIC_WRITE)}){auto h=std::make_shared<image::Handle>(CreateFileW(path.c_str(),access,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));if(h->valid()&&DeviceIoControl(h->h,FSCTL_LOCK_VOLUME,nullptr,0,nullptr,0,&got,nullptr))return h;}
 return nullptr;}
// The NTFS cluster bitmap of a volume (live, locked or snapshot handle): free clusters read as zeros.
inline uint64_t usedClusters(HANDLE h,diskclone::Frozen&f){
 DWORD got=0;NTFS_VOLUME_DATA_BUFFER ntfs{};
 diskclone::need(DeviceIoControl(h,FSCTL_GET_NTFS_VOLUME_DATA,nullptr,0,&ntfs,sizeof(ntfs),&got,nullptr)!=FALSE&&got>=sizeof(ntfs)&&ntfs.BytesPerCluster&&ntfs.TotalClusters.QuadPart>0,"Cannot read the NTFS geometry.");
 const uint64_t clusters=uint64_t(ntfs.TotalClusters.QuadPart),bytes=clusters/8+(clusters%8!=0);
 diskclone::need(bytes<=MAXDWORD-sizeof(VOLUME_BITMAP_BUFFER),"The NTFS bitmap is too large.");
 STARTING_LCN_INPUT_BUFFER from{};std::vector<BYTE> bitmap(sizeof(VOLUME_BITMAP_BUFFER)+size_t(bytes));
 diskclone::need(DeviceIoControl(h,FSCTL_GET_VOLUME_BITMAP,&from,sizeof(from),bitmap.data(),DWORD(bitmap.size()),&got,nullptr)!=FALSE,"Cannot read the NTFS cluster bitmap.");
 auto b=reinterpret_cast<VOLUME_BITMAP_BUFFER*>(bitmap.data());
 diskclone::need(got>=offsetof(VOLUME_BITMAP_BUFFER,Buffer)+bytes&&b->StartingLcn.QuadPart==0&&b->BitmapSize.QuadPart==ntfs.TotalClusters.QuadPart,"The NTFS cluster bitmap is incomplete.");
 f.cluster=ntfs.BytesPerCluster;f.used.assign(b->Buffer,b->Buffer+size_t(bytes));diskclone::padUsed(f.used,clusters);return clusters;
}
struct FileRuns {std::vector<diskclone::ClusterRun> runs;bool missing=false;uint64_t reference=0;};
inline FileRuns fileRuns(const std::wstring& path,uint64_t cluster){
 image::Handle file(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
 if(!file.valid())return {{},GetLastError()==ERROR_FILE_NOT_FOUND};
 constexpr DWORD expected=FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM;
 constexpr DWORD rejected=FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_SPARSE_FILE|FILE_ATTRIBUTE_COMPRESSED|FILE_ATTRIBUTE_ENCRYPTED|FILE_ATTRIBUTE_OFFLINE;
 BY_HANDLE_FILE_INFORMATION info{};FILE_STANDARD_INFO size{};
 if(!GetFileInformationByHandle(file.h,&info)||(info.dwFileAttributes&expected)!=expected||(info.dwFileAttributes&rejected)||info.nNumberOfLinks!=1||
    !GetFileInformationByHandleEx(file.h,FileStandardInfo,&size,sizeof(size))||size.Directory||size.EndOfFile.QuadPart<=0||size.AllocationSize.QuadPart<size.EndOfFile.QuadPart||
    !cluster||uint64_t(size.AllocationSize.QuadPart)%cluster)return {};
 // shortcut: a fragmented file whose full mapping exceeds the buffer is preserved until there is a reason to page the query.
 alignas(RETRIEVAL_POINTERS_BUFFER) BYTE data[4096]{};DWORD got=0;STARTING_VCN_INPUT_BUFFER from{};
 if(!DeviceIoControl(file.h,FSCTL_GET_RETRIEVAL_POINTERS,&from,sizeof(from),data,sizeof(data),&got,nullptr))return {};
 const auto map=reinterpret_cast<const RETRIEVAL_POINTERS_BUFFER*>(data);
 constexpr size_t header=offsetof(RETRIEVAL_POINTERS_BUFFER,Extents);
 if(got<header||got>sizeof(data)||map->StartingVcn.QuadPart!=0||!map->ExtentCount||map->ExtentCount>(got-header)/sizeof(map->Extents[0]))return {};
 FileRuns result;result.reference=(uint64_t(info.nFileIndexHigh)<<32)|info.nFileIndexLow;LONGLONG vcn=0;
 for(DWORD i=0;i<map->ExtentCount;++i){
  const auto next=map->Extents[i].NextVcn.QuadPart,lcn=map->Extents[i].Lcn.QuadPart;
  if(next<=vcn||lcn<0)return {};
  result.runs.push_back({uint64_t(lcn),uint64_t(next-vcn)});vcn=next;
 }
 if(uint64_t(vcn)!=uint64_t(size.AllocationSize.QuadPart)/cluster)return {};
 return result;
}
struct LockedInputs {
 lockedntfs::Geometry geometry{};
 lockedntfs::Candidates files{};
};
inline LockedInputs inspectLockedNtfs(const std::wstring& root) {
 LockedInputs result;
 NTFS_VOLUME_DATA_BUFFER data{};
 DWORD got=0, flags=0;
 {
  const auto path=root.substr(0,root.size()-1);
  image::Handle volume(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));
  if(!volume.valid() ||
     !DeviceIoControl(volume.h,FSCTL_IS_VOLUME_DIRTY,nullptr,0,&flags,sizeof(flags),&got,nullptr) || got<sizeof(flags) || flags ||
     !DeviceIoControl(volume.h,FSCTL_GET_NTFS_VOLUME_DATA,nullptr,0,&data,sizeof(data),&got,nullptr) || got<sizeof(data) ||
     data.BytesPerSector!=512 || !data.BytesPerCluster || !data.BytesPerFileRecordSegment || data.TotalClusters.QuadPart<=0 ||
     data.MftStartLcn.QuadPart<=0 || data.Mft2StartLcn.QuadPart<=0)return result;
 }
 result.geometry={data.BytesPerCluster,uint64_t(data.TotalClusters.QuadPart),data.BytesPerFileRecordSegment,
                  uint64_t(data.MftStartLcn.QuadPart),uint64_t(data.Mft2StartLcn.QuadPart),uint64_t(data.VolumeSerialNumber.QuadPart)};
 for(size_t i=0;i<lockedntfs::names.size();++i) {
  auto file=fileRuns(root+lockedntfs::names[i],result.geometry.cluster);
  if(!i && file.runs.empty())break; // Without a verified hibernation header, retain the paging data too.
  result.files[i]={file.reference,std::move(file.runs)};
 }
 return result;
}
inline bool runningVolume(const std::wstring& name){
 wchar_t windows[MAX_PATH]{},mount[MAX_PATH]{},volume[MAX_PATH]{};
 const UINT size=GetSystemWindowsDirectoryW(windows,MAX_PATH);
 return size&&size<MAX_PATH&&GetVolumePathNameW(windows,mount,MAX_PATH)&&GetVolumeNameForVolumeMountPointW(mount,volume,MAX_PATH)&&_wcsicmp(name.c_str(),volume)==0;
}
inline void optimizeSnapshot(const std::wstring& device,Volume& v,diskclone::Frozen& f,uint64_t clusters){
 const auto root=device+L"\\";
 auto hiber=fileRuns(root+L"hiberfil.sys",f.cluster);
 v.excluded=diskclone::excludeFileRuns(f,clusters,std::move(hiber.runs),true);
 v.coldBoot=f.zeroCluster!=UINT64_MAX;
 // Keep the paging data of a potentially hibernated installation unless its header is cleared.
 if(!v.coldBoot&&(!hiber.missing||!runningVolume(v.name)))return;
 for(const auto* name:{L"pagefile.sys",L"swapfile.sys"})
  v.excluded+=diskclone::excludeFileRuns(f,clusters,fileRuns(root+name,f.cluster).runs,false);
}
// The words the Disk Image banner looks for to offer its "Release the drive and retry" button.
constexpr const wchar_t*releaseHint=L"Release the drive and retry";
// An in-use partition on a USB or SD drive that can be neither locked nor snapshotted (not NTFS, BitLocker, or Windows refused
// the snapshot, as for memory cards) stops the job before anything is written.
inline std::wstring inUseOnRemovable(const Volume&v){const std::wstring who=v.letter.empty()?(v.label.empty()?std::wstring(L"A partition"):L"The partition "+v.label):v.letter+(v.label.empty()?L"":L" ("+v.label+L")");
 return who+L" on this USB or SD drive is in use, so it cannot be locked, and Windows could not take a snapshot of it. Close Explorer windows and programs using it, or choose "+std::wstring(releaseHint)+L".";}
// Asked for by the technician (after a confirmation): Windows closes every open file on the volume, then it is locked again.
inline std::shared_ptr<image::Handle> releaseAndLock(const std::wstring&volume){std::wstring path=volume;if(!path.empty()&&path.back()==L'\\')path.pop_back();DWORD got=0;
 auto h=std::make_shared<image::Handle>(CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));if(!h->valid())return nullptr;
 DeviceIoControl(h->h,FSCTL_DISMOUNT_VOLUME,nullptr,0,nullptr,0,&got,nullptr);
 for(int tries=0;tries<10;++tries){if(DeviceIoControl(h->h,FSCTL_LOCK_VOLUME,nullptr,0,nullptr,0,&got,nullptr))return h;Sleep(100);} // indexer/antivirus may reopen it for a moment after the dismount
 return nullptr;}
// Locks every volume it can, snapshots the in-use NTFS ones and returns their frozen read ranges.
// raw!=nullptr is Intelligent sector copy: locked NTFS, FAT and exFAT volumes are read raw with free clusters as zeros.
inline std::wstring guidText(const GUID&g){wchar_t b[64]{};StringFromGUID2(g,b,64);return b;}
// Persistent snapshots (resumable capture, as Macrium Reflect X does) outlive the process and a restart until removed.
inline bool removeSnapshots(const std::vector<std::wstring>&list){
 if(list.empty())return true;
 const HRESULT initialized=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
 if(FAILED(initialized)&&initialized!=RPC_E_CHANGED_MODE)return false;
 IVssBackupComponents*vss=nullptr;
 bool success=SUCCEEDED(CreateVssBackupComponents(&vss))&&SUCCEEDED(vss->InitializeForBackup())&&SUCCEEDED(vss->SetContext(VSS_CTX_ALL));
 if(success)for(const auto& entry:list){const auto space=entry.find(L' ');GUID id{};
  if(space==std::wstring::npos||FAILED(CLSIDFromString(entry.substr(space+1).c_str(),&id))){success=false;continue;}
  LONG deleted=0;VSS_ID bad{};const HRESULT removed=vss->DeleteSnapshots(id,VSS_OBJECT_SNAPSHOT,TRUE,&deleted,&bad);
  if(FAILED(removed)&&removed!=VSS_E_OBJECT_NOT_FOUND)success=false;
 }
 if(vss)vss->Release();if(SUCCEEDED(initialized))CoUninitialize();
 return success;
}
// persistent: new snapshots survive a crash or restart; their "volume snapshot-id" pairs go to created. reuse: such pairs of
// an interrupted capture, whose volumes are read from those same snapshots again (no lock, no new snapshot).
inline std::shared_ptr<Snapshot> take(std::vector<Volume>&list,std::vector<diskclone::Frozen>&frozen,std::function<size_t(uint64_t,void*,size_t)> raw=nullptr,bool removable=false,bool release=false,bool persistent=false,const std::vector<std::wstring>*reuse=nullptr,std::vector<std::wstring>*created=nullptr,const std::function<bool(const std::vector<std::wstring>&)>& beforePersistent={}){
 auto s=std::make_shared<Snapshot>();
 std::vector<std::pair<std::wstring,Volume*>> old;
 for(auto&v:list){v.locked=v.snapshot=v.mapped=v.coldBoot=false;v.excluded=0;bool reused=false;if(reuse)for(auto&r:*reuse){const auto space=r.find(L' ');if(space!=std::wstring::npos&&r.substr(0,space)==v.name){old.push_back({r.substr(space+1),&v});reused=true;}}
  if(reused){v.snapshot=true;continue;}
  LockedInputs ntfs;
  if(raw && !v.bitlocker && v.fs==L"NTFS")ntfs=inspectLockedNtfs(v.name);
  auto locked=lock(v.name);
  if(!locked&&release)locked=releaseAndLock(v.name);
  if(locked){
   s->locks.push_back(locked);v.locked=true;
   if(raw&&!v.bitlocker&&!v.fs.empty()){
    diskclone::Frozen f;f.start=v.start;f.length=v.length;
    auto read=[raw,start=v.start](uint64_t off,void*p,size_t n){return raw(start+off,p,n);};
    try{
     lockedntfs::Result result;
     if(v.fs==L"NTFS"){
      if(ntfs.geometry.cluster)result=lockedntfs::load(read,f,ntfs.geometry,ntfs.files);
      if(!result.mapped)usedClusters(locked->h,f);
     }else diskclone::need(v.fs==diskclone::fatUsed(read,f),"The file system and its boot sector disagree.");
     f.read=read;frozen.push_back(std::move(f));v.mapped=true;
     v.excluded=result.excluded;v.coldBoot=result.coldBoot;
    }catch(const std::exception&){} // Keep the full volume when its allocation map is unavailable.
   }
   continue;
  }
  requireFileSystem(v);
  if(removable&&(v.fs!=L"NTFS"||v.bitlocker))throw std::runtime_error(narrow(inUseOnRemovable(v))); // in-use NTFS on a USB disk is snapshotted like any other (Windows refuses only true removable media)
  diskclone::need(v.fs==L"NTFS",("A mounted "+narrow(v.fs)+" volume on the source is in use and cannot be locked. Close programs and Explorer windows using it, then Start again.").c_str());
  diskclone::need(!v.bitlocker,"An in-use BitLocker volume is on the source. A VSS snapshot would copy it decrypted; close what uses it so it can be locked, or take the disk offline.");v.snapshot=true;}
 auto sorted=[&]{std::sort(frozen.begin(),frozen.end(),[](const diskclone::Frozen&x,const diskclone::Frozen&y){return x.start<y.start;});return s;};
 const bool fresh=std::any_of(list.begin(),list.end(),[&](const Volume&v){return v.snapshot&&std::none_of(old.begin(),old.end(),[&](const auto&o){return o.second==&v;});});
 if(!fresh&&old.empty())return sorted();
 native64();HRESULT h=CoInitializeEx(nullptr,COINIT_MULTITHREADED);ok(h,"COM initialisation");s->com=true;
 CoInitializeSecurity(nullptr,-1,nullptr,nullptr,RPC_C_AUTHN_LEVEL_PKT_PRIVACY,RPC_C_IMP_LEVEL_IDENTIFY,nullptr,EOAC_DYNAMIC_CLOAKING,nullptr); // RPC_E_TOO_LATE is fine
 auto addFrozen=[&](const std::wstring&device,Volume&v){auto handle=std::make_shared<image::Handle>(CreateFileW(device.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));diskclone::need(handle->valid(),"Cannot open a VSS snapshot device.");s->devices.push_back(handle);
  /* The snapshot volume ends at the NTFS size, a few sectors before the partition end (the backup boot sector); extended DASD I/O reads up to the partition end. */
  DWORD dasd=0;DeviceIoControl(handle->h,FSCTL_ALLOW_EXTENDED_DASD_IO,nullptr,0,nullptr,0,&dasd,nullptr);
  DWORD got=0;GET_LENGTH_INFORMATION length{};diskclone::need(DeviceIoControl(handle->h,IOCTL_DISK_GET_LENGTH_INFO,nullptr,0,&length,sizeof(length),&got,nullptr)&&got>=sizeof(length)&&length.Length.QuadPart>0,"Cannot read a VSS snapshot length.");
  diskclone::need(uint64_t(length.Length.QuadPart)>=v.length,"The VSS snapshot does not cover the complete source volume.");
  diskclone::Frozen f;f.start=v.start;f.length=v.length;const auto clusters=usedClusters(handle->h,f);
  if(raw)optimizeSnapshot(device,v,f,clusters);
  auto buffer=std::make_shared<physical::Aligned>();f.read=[handle,buffer](uint64_t off,void*p,size_t n){return physical::transfer(handle->h,*buffer,off,p,n,false);};frozen.push_back(std::move(f));};
 if(!old.empty()){ok(CreateVssBackupComponents(&s->opened),"VSS requester creation (administrator rights are required)");ok(s->opened->InitializeForBackup(),"VSS InitializeForBackup");ok(s->opened->SetContext(VSS_CTX_ALL),"VSS SetContext");
  for(auto&[id,v]:old){GUID g{};VSS_SNAPSHOT_PROP p{};diskclone::need(SUCCEEDED(CLSIDFromString(id.c_str(),&g))&&SUCCEEDED(s->opened->GetSnapshotProperties(g,&p)),"The snapshot of the interrupted capture is gone.");
   std::wstring device=p.m_pwszSnapshotDeviceObject;
   const bool sameVolume=p.m_pwszOriginalVolumeName&&_wcsicmp(p.m_pwszOriginalVolumeName,v->name.c_str())==0;VssFreeSnapshotProperties(&p);
   diskclone::need(sameVolume,"The interrupted capture snapshot belongs to a different volume.");addFrozen(device,*v);if(created)created->push_back(v->name+L" "+id);}}
 if(!fresh)return sorted();
 // Persistent where Windows allows it; otherwise (or if Windows refuses it) the usual snapshot, which ends with the job and
 // so cannot be resumed.
 auto makeSet=[&](bool keep){ok(CreateVssBackupComponents(&s->vss),"VSS requester creation (administrator rights are required)");ok(s->vss->InitializeForBackup(),"VSS InitializeForBackup");
  ok(s->vss->SetContext(keep?VSS_CTX_BACKUP|VSS_VOLSNAP_ATTR_PERSISTENT|VSS_VOLSNAP_ATTR_NO_AUTO_RELEASE:VSS_CTX_BACKUP),"VSS SetContext");ok(s->vss->SetBackupState(false,false,VSS_BT_COPY,false),"VSS SetBackupState");
  IVssAsync*a=nullptr;ok(s->vss->GatherWriterMetadata(&a),"VSS GatherWriterMetadata");wait(a,"VSS writer metadata");
  VSS_ID set{};ok(s->vss->StartSnapshotSet(&set),"VSS StartSnapshotSet");std::vector<std::pair<VSS_ID,Volume*>> ids;
  for(auto&v:list)if(v.snapshot&&std::none_of(old.begin(),old.end(),[&](const auto&o){return o.second==&v;})){BOOL supported=FALSE;ok(s->vss->IsVolumeSupported(GUID_NULL,const_cast<wchar_t*>(v.name.c_str()),&supported),"VSS IsVolumeSupported");diskclone::need(supported!=FALSE,"VSS cannot snapshot an NTFS volume on the source disk.");VSS_ID id{};ok(s->vss->AddToSnapshotSet(const_cast<wchar_t*>(v.name.c_str()),GUID_NULL,&id),"VSS AddToSnapshotSet");ids.push_back({id,&v});}
  if(keep){
   std::vector<std::wstring> planned;for(const auto& [id,volume]:ids)planned.push_back(volume->name+L" "+guidText(id));
   diskclone::need(beforePersistent&&beforePersistent(planned),"Cannot save the protected snapshot ownership record.");
  }
  ok(s->vss->PrepareForBackup(&a),"VSS PrepareForBackup");wait(a,"VSS PrepareForBackup");ok(s->vss->DoSnapshotSet(&a),"VSS DoSnapshotSet");wait(a,"VSS snapshot");return ids;};
 bool keep=persistent;std::vector<std::pair<VSS_ID,Volume*>> ids;
 try{ids=makeSet(keep);}catch(const std::exception&e){if(removable)for(auto&v:list)if(v.snapshot)throw std::runtime_error(narrow(inUseOnRemovable(v))+" Snapshot: "+e.what()); // keeps the release offer
  if(!keep)throw;if(s->vss){s->vss->Release();s->vss=nullptr;}keep=false;ids=makeSet(false);}
 // Every persistent snapshot of the set is recorded for cleanup before any of them is opened: a failure opening one must not
 // leave the others on the disk with no record of them.
 if(keep&&created)for(auto&[id,v]:ids)created->push_back(v->name+L" "+guidText(id));
 for(auto&[id,v]:ids){VSS_SNAPSHOT_PROP p{};ok(s->vss->GetSnapshotProperties(id,&p),"VSS GetSnapshotProperties");std::wstring device=p.m_pwszSnapshotDeviceObject;VssFreeSnapshotProperties(&p);
  addFrozen(device,*v);}
 return sorted();
}
}
