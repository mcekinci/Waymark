#define IMAGE_ENGINE_TEST
#include "../src/disk_image_clone.cpp"
#include <iostream>
namespace fixture {
STORAGE_DEVICE_NUMBER device{FILE_DEVICE_DISK,4,2};unsigned other=0,volumeQueries=0;
BOOL WINAPI ioctl(HANDLE,DWORD code,LPVOID,DWORD,LPVOID out,DWORD size,LPDWORD got,LPOVERLAPPED){if(code==IOCTL_STORAGE_GET_DEVICE_NUMBER){if(size<sizeof(device))return FALSE;std::memcpy(out,&device,sizeof(device));*got=sizeof(device);return TRUE;}++other;SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
HANDLE WINAPI firstVolume(LPWSTR,DWORD){++volumeQueries;SetLastError(ERROR_ACCESS_DENIED);return INVALID_HANDLE_VALUE;}
}
#define DeviceIoControl fixture::ioctl
#define FindFirstVolumeW fixture::firstVolume
#include "../src/disk_inventory_native.hpp"
#undef FindFirstVolumeW
#undef DeviceIoControl
static void check(bool value,const char* text){if(!value)throw std::runtime_error(text);}
static void checkRestoreSourceVerification(){
 wchar_t dir[MAX_PATH]{};const DWORD length=GetTempPathW(MAX_PATH,dir);
 check(length>0&&length<MAX_PATH,"find fixture scratch directory");
 auto r=std::make_shared<physical::Reviewed>();r->restore=true;r->verifyBeforeWrite=true;
 r->image=std::wstring(dir)+L"waymark-restore-verify-"+std::to_wstring(GetCurrentProcessId())+L".img";
 r->source=std::make_shared<image::Handle>(CreateFileW(r->image.c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_FLAG_DELETE_ON_CLOSE,nullptr));
 BYTE data[512]{};DWORD written=0;
 check(r->source->valid()&&WriteFile(r->source->h,data,sizeof(data),&written,nullptr)&&written==sizeof(data),"write source image fixture");
 r->from.state.bytes=r->to.state.bytes=sizeof(data);r->to.state.logical=512;
 std::atomic<bool> cancel{false};image::Progress progress;
 r->expected.assign(64,L'0');
 auto mismatch=physical::run(r,cancel,progress);
 check(mismatch.error==ERROR_CRC&&!mismatch.bytes&&!fixture::volumeQueries,"optional source mismatch must stop before touching destination volumes");
 const auto matches=L"076a27c79e5ace2a3d47f9dd2e83e4ff6ea8872b3c2218f66c92b89b55f36560";
 r->expected.clear();
 check(physical::run(r,cancel,progress).error==ERROR_INVALID_PARAMETER&&!fixture::volumeQueries,"requested source verification must refuse a missing digest");
 r->verifyBeforeWrite=false;r->expected.assign(64,L'0');r->ranges={{0,512}};
 check(physical::run(r,cancel,progress).error==ERROR_CRC&&!fixture::volumeQueries,"in-place restore must verify the recorded digest before touching destination volumes");
 r->ranges.clear();r->grow=true;
 check(physical::run(r,cancel,progress).error==ERROR_CRC&&!fixture::volumeQueries,"Grow must verify the recorded digest before touching destination volumes");
 r->expected.clear();
 check(physical::run(r,cancel,progress).error==ERROR_INVALID_PARAMETER&&!fixture::volumeQueries,"Grow requires a recorded digest");
 r->grow=false;r->expected=matches;r->verifyBeforeWrite=true;cancel=true;
 check(physical::run(r,cancel,progress).cancelled&&!fixture::volumeQueries,"cancel during source verification must bypass destination locks");
 cancel=false;r->from.state.bytes+=512;
 check(physical::run(r,cancel,progress).error==ERROR_READ_FAULT&&!fixture::volumeQueries,"short source reads must fail before destination locks");
 r->from.state.bytes=sizeof(data);r->to.state.bytes=0;r->verifyBeforeWrite=false;r->expected.assign(64,L'0');
 check(physical::run(r,cancel,progress).error==ERROR_CRC&&!fixture::volumeQueries,"a smaller destination still requires a matching recorded digest");
 r->to.state.bytes=sizeof(data);
 physical::run(r,cancel,progress);
 check(!fixture::volumeQueries,"an unavailable pinned target must stop before enumerating destination volumes");
 fixture::volumeQueries=0;
 r->expected=matches;r->verifyBeforeWrite=true;
 physical::run(r,cancel,progress);
 check(!fixture::volumeQueries&&progress.phase==physical::RestoreSourceVerificationPhase&&progress.done==sizeof(data)&&progress.total==sizeof(data),"matching complete source digest must finish source verification before the unavailable pinned target is refused");
}
int main(){try{
 bool rejected=false;try{physical::inspect(reinterpret_cast<HANDLE>(1),L"partition-interface",false,true);}catch(const std::exception& e){rejected=std::string(e.what()).find("whole physical disk")!=std::string::npos;}
 check(rejected&&fixture::other==0,"partition endpoints must be rejected before disk geometry/layout or OS queries");
 check(physical::noMediaError(ERROR_NOT_READY)&&physical::noMediaError(ERROR_NO_MEDIA_IN_DRIVE)&&!physical::noMediaError(ERROR_ACCESS_DENIED)&&!physical::noMediaError(ERROR_INVALID_FUNCTION),"empty reader slots may be hidden, but unreadable/unsupported real disks must remain diagnostic entries");
 std::set<DWORD> seen;STORAGE_DEVICE_NUMBER whole{FILE_DEVICE_DISK,4,0};check(physical::claimDisk(whole,seen),"whole-disk interface should be accepted");check(!physical::claimDisk(whole,seen),"duplicate interfaces must produce only one disk row");whole.PartitionNumber=1;check(!physical::claimDisk(whole,seen),"partition interfaces must not produce disk rows");whole.DeviceNumber=5;whole.PartitionNumber=MAXDWORD;check(physical::claimDisk(whole,seen),"unpartitioned whole devices remain visible");whole.DeviceNumber=MAXDWORD;check(!physical::wholeDisk(whole),"unknown physical-path numbers cannot be clone targets");DWORD parsed=MAXDWORD;check(image::physicalPath(physical::diskPath(4),&parsed)&&parsed==4,"discovery must supply the canonical path required by capture");
 for(DWORD partition:std::array<DWORD,2>{0,MAXDWORD}){fixture::device={FILE_DEVICE_DISK,4,partition};fixture::other=0;try{physical::inspect(reinterpret_cast<HANDLE>(1),physical::diskPath(4),false,true);}catch(const std::exception&){}check(fixture::other==1,"whole devices pass classification before the simulated metadata denial");}
 fixture::device={FILE_DEVICE_DISK,4,0};fixture::other=0;try{physical::inspect(reinterpret_cast<HANDLE>(1),physical::diskPath(5),false,true);}catch(const std::exception&){}check(fixture::other==0,"canonical path/device-number mismatch must refuse before further inspection");
 bool opened=false;physical::openTargetForReview(L"fixture-target",[&](LPCWSTR,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES,DWORD disposition,DWORD flags,HANDLE){opened=true;check(access==(GENERIC_READ|GENERIC_WRITE)&&share==(FILE_SHARE_READ|FILE_SHARE_WRITE)&&disposition==OPEN_EXISTING&&flags==FILE_FLAG_WRITE_THROUGH,"target review must allow mounted-volume opens until explicit destination locking at Start");return INVALID_HANDLE_VALUE;});check(opened,"target review access contract must be exercised");
 check(target_lock::nonTargetFloppy(L"\\Device\\Floppy0",ERROR_FILE_NOT_FOUND),"An empty enumerated floppy must not block a disk restore");
 check(!target_lock::nonTargetFloppy(L"\\Device\\HarddiskVolume3",ERROR_FILE_NOT_FOUND)&&
       !target_lock::nonTargetFloppy(L"\\Device\\Floppy0\\alias",ERROR_FILE_NOT_FOUND)&&
       !target_lock::nonTargetFloppy(L"\\Device\\Floppy0",ERROR_ACCESS_DENIED)&&
       !target_lock::nonTargetFloppy(L"\\Device\\HarddiskVolume3",ERROR_INVALID_FUNCTION),
       "Missing or unreadable storage must fail closed outside the exact floppy case");
 check(target_lock::nonTargetFloppy(L"\\Device\\Floppy0",ERROR_INVALID_FUNCTION),"The floppy may open even though it cannot return disk extents");
 using target_lock::ExtentScope;
 constexpr DWORD extentBytes=offsetof(VOLUME_DISK_EXTENTS,Extents)+2*sizeof(DISK_EXTENT);
 alignas(VOLUME_DISK_EXTENTS) BYTE extentData[extentBytes]{};
 auto& extents=*reinterpret_cast<VOLUME_DISK_EXTENTS*>(extentData);
 check(target_lock::extentScope(extents,extentBytes,4)==ExtentScope::Invalid,"empty extent lists cannot prove the volume is elsewhere");
 extents.NumberOfDiskExtents=2;
 extents.Extents[0].DiskNumber=4;extents.Extents[1].DiskNumber=4;
 check(target_lock::extentScope(extents,extentBytes,4)==ExtentScope::Destination,"multiple extents on the destination alone are safe to consider for locking");
 check(target_lock::extentScope(extents,extentBytes,5)==ExtentScope::OtherDisk,"unrelated volume is skipped");
 extents.Extents[1].DiskNumber=5;
 check(target_lock::extentScope(extents,extentBytes,4)==ExtentScope::Spanning,"a volume spanning the destination and another disk must be refused");
 check(target_lock::extentScope(extents,extentBytes-1,4)==ExtentScope::Invalid,"truncated extents must fail closed");
 std::vector<target_lock::Volume> volumes{{L"fake-1",L"D:",L""},{L"fake-2",L"",L"C:\\Mount\\Second\\"}};
 std::vector<HANDLE> held;unsigned locks=0,dismounts=0,released=0;DWORD error=0;
 const auto message=target_lock::take(volumes,[&](const target_lock::Volume&){return reinterpret_cast<HANDLE>(static_cast<INT_PTR>(++locks));},[&](HANDLE){++dismounts;SetLastError(ERROR_ACCESS_DENIED);return false;},[&](HANDLE){++released;},held,&error);
 check(message.find(L"D:")==0&&error==ERROR_ACCESS_DENIED&&held.empty()&&locks==2&&dismounts==1&&released==2,"failed destination dismount must release all locks and prevent clone start");
 locks=dismounts=released=0;const auto second=target_lock::take(volumes,[&](const target_lock::Volume&){return reinterpret_cast<HANDLE>(static_cast<INT_PTR>(++locks));},[&](HANDLE){SetLastError(ERROR_BUSY);return ++dismounts==1;},[&](HANDLE){++released;SetLastError(0);},held,&error);check(second.find(L"C:\\Mount\\Second\\")==0&&error==ERROR_BUSY&&held.empty()&&released==2,"second-volume dismount failure must identify a mount folder and retain its error");
 volumes[1].mount.clear();locks=dismounts=released=0;const auto busy=target_lock::take(volumes,[&](const target_lock::Volume&){if(++locks==2){SetLastError(ERROR_SHARING_VIOLATION);return HANDLE(nullptr);}return reinterpret_cast<HANDLE>(static_cast<INT_PTR>(locks));},[&](HANDLE){++dismounts;return true;},[&](HANDLE){++released;SetLastError(0);},held,&error);check(busy.find(L"fake-2")==0&&error==ERROR_SHARING_VIOLATION&&released==1&&!dismounts&&held.empty(),"lock failure must retain the real error and identify an unmounted volume without dismounting anything");
 const auto bitLockerRead=[](uint64_t offset,void* bytes,size_t length){if(offset!=8192||length!=4096)return size_t(0);memcpy(static_cast<BYTE*>(bytes)+3,"-FVE-FS-",8);return length;};
 check(live::probeBitLocker(8192,4096,bitLockerRead),"BitLocker must use a full logical sector on 4Kn");
 bool shortBoot=false;try{live::probeBitLocker(8192,4096,[](uint64_t,void*,size_t){return size_t(512);});}catch(const std::exception&){shortBoot=true;}
 check(shortBoot,"a short BitLocker probe must fail closed");
 const std::vector<DISK_EXTENT> reviewedExtents{{4,{1024},{4096}}};
 DISK_EXTENT changed=reviewedExtents.front();changed.StartingOffset.QuadPart+=512;
 check(!target_lock::sameExtents(reviewedExtents,&changed,1),"volume offset changed during review");
 changed=reviewedExtents.front();changed.DiskNumber=5;
 check(!target_lock::sameExtents(reviewedExtents,&changed,1),"volume moved to another disk");
 auto destination=diskclone::State{};destination.number=4;destination.bytes=65536;destination.identity="reviewed";
 auto replacement=destination;replacement.identity="replacement";
 check(!physical::sameDestination(destination,destination,replacement),"same numbered physical disk with changed hardware identity must be rejected");
 check(physical::sameDestination(destination,destination,destination),"pinned and current disk identity matches review");
 diskclone::Outcome clone;clone.incomplete=true;
 check(!physical::refreshDestination(clone,false),"incomplete whole clone must suppress layout refresh");
 clone.success=true;clone.incomplete=false;
 check(physical::refreshDestination(clone,false),"successful whole clone may refresh its layout");
 check(!physical::rawMbrSectorMatches(0,512)&&!physical::rawMbrSectorMatches(512,4096)&&physical::rawMbrSectorMatches(4096,4096),"Raw MBR restore requires matching recorded logical sectors");
 DRIVE_LAYOUT_INFORMATION_EX layout{};layout.PartitionCount=1;layout.PartitionEntry[0].PartitionNumber=2;
 layout.PartitionEntry[0].StartingOffset.QuadPart=4096;layout.PartitionEntry[0].PartitionLength.QuadPart=8192;
 check(!physical::partitionSizeMatches(layout,sizeof(layout),2,4096,16384)&&physical::partitionSizeMatches(layout,sizeof(layout),2,4096,8192),"Grow read-back must match partition number, offset and length before NTFS extension");
 checkRestoreSourceVerification();
 std::cout<<"PASS clone discovery, destination lock/dismount guards and restore source verification; simulated devices only\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
