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
static void checkGrow(){
 for(int scenario=0;scenario<6;++scenario){
  std::vector<DWORD> operations;bool grown=false,opened=false;
  unsigned filesystemChecks=0;
  auto ioctl=[&](HANDLE,DWORD code,LPVOID,DWORD,LPVOID output,DWORD,LPDWORD got,LPOVERLAPPED)->BOOL{
   operations.push_back(code);
   if(code==IOCTL_DISK_GET_DRIVE_LAYOUT_EX){
    auto& layout=*static_cast<DRIVE_LAYOUT_INFORMATION_EX*>(output);layout={};
    layout.PartitionStyle=PARTITION_STYLE_MBR;layout.PartitionCount=1;
    auto& part=layout.PartitionEntry[0];part.PartitionStyle=PARTITION_STYLE_MBR;part.Mbr.PartitionType=7;
    part.PartitionNumber=1;part.StartingOffset.QuadPart=1ull<<20;part.PartitionLength.QuadPart=(grown?63ull:8ull)<<20;
    *got=sizeof(layout);
   }else if(code==IOCTL_DISK_GROW_PARTITION)grown=true;
   else if(code==FSCTL_GET_NTFS_VOLUME_DATA){
    auto& fs=*static_cast<NTFS_VOLUME_DATA_BUFFER*>(output);fs.BytesPerSector=512;fs.NumberSectors.QuadPart=(63ull<<20)/512-1;*got=sizeof(fs);
   }
   return TRUE;
  };
  auto open=[&](DWORD disk,uint64_t start,uint64_t length,const std::wstring& expected,std::wstring& name){
   check(disk==4&&start==1ull<<20&&length==(grown?63ull:8ull)<<20&&expected==(grown?L"volume":L""),"Grow requests the reviewed disk and exact before/after extent and name");
   opened=true;name=L"volume";
   return image::Handle(scenario==3?INVALID_HANDLE_VALUE:CreateEventW(nullptr,FALSE,FALSE,nullptr));
  };
  auto filesystem=[&](HANDLE){
   ++filesystemChecks;operations.push_back(0);
   return scenario==0?L"exFAT":scenario==1?L"FAT32":scenario==2?L"":scenario==5&&grown?L"ReFS":L"NTFS";
  };
  bool incomplete=false;
  auto note=physical::growLastPartition(nullptr,4,64ull<<20,512,[]{return true;},open,filesystem,ioctl,&incomplete);
  check(incomplete==(scenario==5),"only unverified growth must keep the interruption record");
  auto has=[&](DWORD code){return std::find(operations.begin(),operations.end(),code)!=operations.end();};
  check(opened,"Grow checks the original volume");
  if(scenario<4)check(!has(IOCTL_DISK_GROW_PARTITION)&&!has(FSCTL_EXTEND_VOLUME),"unconfirmed NTFS cannot grow");
  else if(scenario==5)check(grown&&filesystemChecks==2&&!has(FSCTL_EXTEND_VOLUME)&&note.find(L"no longer confirmed")!=std::wstring::npos,"reopened volume changed to ReFS; never issue NTFS extension");
  else check(operations==std::vector<DWORD>{IOCTL_DISK_GET_DRIVE_LAYOUT_EX,0,IOCTL_DISK_GROW_PARTITION,
    IOCTL_DISK_UPDATE_PROPERTIES,IOCTL_DISK_GET_DRIVE_LAYOUT_EX,0,FSCTL_EXTEND_VOLUME,FSCTL_GET_NTFS_VOLUME_DATA}&&
    note.find(L"NTFS size verified")!=std::wstring::npos,"verify the new partition size and recheck NTFS on the reopened volume before extension");
 }
 for(int mismatch=0;mismatch<8;++mismatch){
  const std::wstring expected=L"reviewed-volume\\";
  target_lock::Volume volume{mismatch==4?L"another-volume\\":expected,L"",L"",{{4,{1024},{4096}}}};
  if(mismatch==1)++volume.extents[0].DiskNumber;
  if(mismatch==2)++volume.extents[0].StartingOffset.QuadPart;
  if(mismatch==3)++volume.extents[0].ExtentLength.QuadPart;
  if(mismatch==5)volume.extents.push_back(volume.extents[0]);
  auto enumerate=[&](DWORD disk,std::vector<target_lock::Volume>& volumes,std::wstring*){
   check(disk==4,"enumerate the reviewed disk");volumes={volume};
   if(mismatch==6)volumes.push_back(volume);
   return true;
  };
  unsigned opens=0;
  auto open=[&](LPCWSTR name,DWORD,DWORD,LPSECURITY_ATTRIBUTES,DWORD,DWORD,HANDLE){
   ++opens;check(std::wstring(name)==L"reviewed-volume","open the exact named volume");
   return CreateEventW(nullptr,FALSE,FALSE,nullptr);
  };
  auto extents=[&](HANDLE,const target_lock::Volume&){return mismatch!=7;};
  std::wstring found;
  auto handle=physical::openGrowthVolume(4,1024,4096,expected,found,enumerate,open,extents);
  check(handle.valid()==(mismatch==0)&&opens==(mismatch==0||mismatch==7?1u:0u)&&found==(mismatch==0?expected:L""),"Grow must open only one volume matching the reviewed disk, offset, size and name");
 }
}
static int writerChild(const std::wstring& key,DWORD expected){
 DWORD error=0;std::wstring note;
 auto held=target_lock::Writer::acquire(key,note,error);
 return error==expected&&bool(held)==(expected==ERROR_SUCCESS)?0:1;
}
static void expectWriterChild(const std::wstring& args,DWORD expectedExit){
 wchar_t exe[MAX_PATH]{};
 check(GetModuleFileNameW(nullptr,exe,MAX_PATH)>0,"find writer test executable");
 std::wstring command=L"\""+std::wstring(exe)+L"\" "+args;
 STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
 check(CreateProcessW(exe,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)!=FALSE,"start unelevated writer fixture");
 image::Handle process(pi.hProcess),thread(pi.hThread);
 DWORD code=1;
 check(WaitForSingleObject(process.h,10000)==WAIT_OBJECT_0&&GetExitCodeProcess(process.h,&code)&&code==expectedExit,"cross-process writer result");
}
struct WriterRun {
 std::wstring key;
 std::array<BYTE,4096> sourceBytes{},destinationBytes{};
 std::vector<std::string> stages;
 bool crash=false,layoutAvailable=true,verified=false,partialGrow=false;
 explicit WriterRun(const std::wstring& key):key(key){sourceBytes[510]=0x55;sourceBytes[511]=0xaa;}
 void expectHeld(){
  if(crash)return;
  expectWriterChild(L"--writer "+key+L" "+std::to_wstring(ERROR_BUSY),0);
 }
 void expectRecord(){
  target_lock::WriterRecords record(key);
  check(!record.read()&&!record.files.empty(),"the in-progress record is durable before writing and through verification and Grow");
 }
 diskclone::Endpoint source(const physical::Reviewed& review){
  return {[&review]{return review.from.state;},[this](uint64_t off,void* bytes,size_t n){
   std::memcpy(bytes,sourceBytes.data()+off,n);return n;},{},{}};
 }
 diskclone::Endpoint destination(const physical::Reviewed& review){
  return {[&review]{return review.to.state;},[this](uint64_t off,void* bytes,size_t n){
   if(!verified&&std::find(stages.begin(),stages.end(),"flush")!=stages.end()){
    stages.push_back("verify");expectHeld();expectRecord();verified=true;
   }
   std::memcpy(bytes,destinationBytes.data()+off,n);return n;
  },[this](uint64_t off,const void* bytes,size_t n){
   stages.push_back("write");expectHeld();expectRecord();
   if(crash)ExitProcess(73);
   std::memcpy(destinationBytes.data()+off,bytes,n);return n;
  },[this]{stages.push_back("flush");return true;}};
 }
 bool stillReviewed(const physical::Reviewed&,bool layout=true){return layout||layoutAvailable;}
 std::shared_ptr<target_lock::Held> lockDestination(const physical::Reviewed&,std::wstring&,DWORD&){
  stages.push_back("lock");expectHeld();return std::make_shared<target_lock::Held>();
 }
 void refresh(const physical::Reviewed&){stages.push_back("refresh");}
 std::wstring grow(const physical::Reviewed&,bool& incomplete){
  stages.push_back("grow");expectHeld();expectRecord();incomplete=partialGrow;
  return partialGrow?L" Grow fixture could not verify the new NTFS size.":L" Grow fixture finished.";
 }
 physical::Disk inspectLayout(const physical::Reviewed& review){
  stages.push_back("layout");physical::Disk result=review.to;result.parts.push_back({0,4096,L"Read back"});return result;
 }
};
static std::shared_ptr<physical::Reviewed> writerReview(const std::wstring& key){
 auto review=std::make_shared<physical::Reviewed>();
 review->from.state={"source",1,4096,512,512,true,false,false,"MBR","source layout"};
 review->to.state={"target",2,4096,512,512,true,false,false,"MBR","initial layout"};
 review->to.hardwareId=key;review->grow=true;
 review->writerRecords=physical::reviewWriter(key);
 return review;
}
static image::Result runWriter(const std::shared_ptr<physical::Reviewed>& review,WriterRun& operations){
 std::atomic<bool> cancel{false};image::Progress progress;
 return physical::run(review,cancel,progress,operations);
}
static void checkWriter(){
 wchar_t temp[MAX_PATH]{};
 const DWORD length=GetTempPathW(MAX_PATH,temp);
 check(length>0&&length<MAX_PATH,"find writer fixture scratch path");
 const auto key=std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
 const auto scratch=std::wstring(temp)+L"waymark-writer-"+key;
 check(CreateDirectoryW(scratch.c_str(),nullptr)&&SetEnvironmentVariableW(L"LOCALAPPDATA",scratch.c_str()),"isolate persistent records under the fixture scratch path");
 auto stale=writerReview(key);
 expectWriterChild(L"--writer-crash "+key,73);
 expectWriterChild(L"--writer "+key+L" 0",0);
 WriterRun rejected(key);
 const auto refused=runWriter(stale,rejected);
 check(refused.error==ERROR_ABANDONED_WAIT_0&&refused.message.find(L"Review")!=std::wstring::npos&&rejected.stages.empty(),"the production Start path must reject the stale review before volume locks, even after the crashed process lost its last mutex handle");
 auto fresh=writerReview(key);
 check(!fresh->writerRecords.empty()&&!physical::interruptedWriterReview(*fresh).empty(),"a fresh review detects and explains the interruption");
 expectWriterChild(L"--writer "+key+L"-other 0",0);
 WriterRun guarded(key);
 const auto completed=runWriter(fresh,guarded);
 check(completed.success&&guarded.stages==std::vector<std::string>{"lock","write","flush","verify","refresh","grow","layout"},"the production write, read-back, Grow and layout run completes under the destination writer guard");
 check(completed.destinationLayout&&completed.destinationLayout->parts.size()==1&&completed.destinationLayout->parts[0].kind==L"Read back","physical::run returns the observed destination layout after Grow");
 target_lock::WriterRecords record(key);
 check(!record.read()&&record.files.empty(),"successful verify and Grow clear the interruption record");
 expectWriterChild(L"--writer "+key+L" 0",0);
 WriterRun unavailable(key);unavailable.layoutAvailable=false;
 const auto noLayout=runWriter(writerReview(key),unavailable);
 check(noLayout.success&&!noLayout.destinationLayout&&unavailable.stages.back()=="grow","physical::run leaves the layout unavailable when the post-Grow identity cannot be confirmed");
 auto beforePartialGrow=writerReview(key);
 WriterRun partial(key);partial.partialGrow=true;
 const auto partialResult=runWriter(beforePartialGrow,partial);
 check(partialResult.success&&partialResult.message.find(L"kept the in-progress record")!=std::wstring::npos,"unverified Grow must explain the retained interruption record");
 WriterRun afterPartial(key);
 check(runWriter(beforePartialGrow,afterPartial).error==ERROR_ABANDONED_WAIT_0&&afterPartial.stages.empty(),"unverified Grow must require a fresh review");
 check(runWriter(writerReview(key),afterPartial).success,"fresh review allows the technician to complete the next verified job");
 check(RemoveDirectoryW((scratch+L"\\Waymark").c_str())&&RemoveDirectoryW(scratch.c_str()),"successful fixture runs leave no files in the scratch location");
 const auto mutexName=target_lock::Writer::name(key);
 image::Handle abandoned(CreateMutexW(nullptr,FALSE,mutexName.c_str()));
 check(abandoned.valid(),"create abandoned mutex fixture");
 std::thread owner([&]{WaitForSingleObject(abandoned.h,INFINITE);});owner.join();
 WriterRun abandonedRun(key);
 const auto abandonedResult=runWriter(stale,abandonedRun);
 check(abandonedResult.error==ERROR_ABANDONED_WAIT_0&&abandonedRun.stages.empty(),"an abandoned writer mutex also stops the production Start path");
 expectWriterChild(L"--writer "+key+L" 0",0);
}
int wmain(int argc,wchar_t** argv){try{
 if(argc==4&&std::wstring(argv[1])==L"--writer")return writerChild(argv[2],wcstoul(argv[3],nullptr,10));
 if(argc==3&&std::wstring(argv[1])==L"--writer-crash"){
  WriterRun crash(argv[2]);crash.crash=true;
  runWriter(writerReview(argv[2]),crash);return 1;
 }
 checkWriter();checkGrow();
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
