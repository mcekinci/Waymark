#pragma once
// Waymark PE Builder: write the staged media to a USB stick. USB disks only; never the Windows disk or a disk that holds
// the builder, the chosen Windows media or the work folder. The technician confirms the exact disk; it is checked again
// through the same open device used to partition it. One active FAT32 partition (up to 32 GB) boots UEFI and BIOS.
#include "pe_builder_iso.hpp"
#include <winioctl.h>
#include <dbt.h>
#include <mutex>
#include <malloc.h>
#include <memory>
#include <cstring>
#include <optional>
#include <cstddef>

namespace peb {
struct Stick {DWORD number=0;std::wstring model,serial;ULONGLONG bytes=0;bool usb=false,removableMedia=false;};
inline std::wstring sizeText(ULONGLONG bytes){wchar_t t[32];swprintf_s(t,L"%.1f GB",double(bytes)/1e9);return t;}
inline std::wstring describe(const Stick& s){return (s.model.empty()?std::wstring(L"USB disk"):s.model)+L" ("+sizeText(s.bytes)+L", disk "+std::to_wstring(s.number)+L")";}
inline bool sameStickIdentity(const Stick& a,const Stick& b){return a.model==b.model&&a.serial==b.serial&&a.bytes==b.bytes;}
inline bool sameStick(const Stick& a,const Stick& b){return a.number==b.number&&a.usb==b.usb&&sameStickIdentity(a,b);}
inline constexpr ULONGLONG fat32Limit=32000ull*1000*1000,minimumStick=4000ull*1000*1000;
// Empty when the stick may be erased.
inline std::wstring refusal(const Stick& s,const std::vector<DWORD>& busy,const std::vector<Stick>& attached){
 if(!s.usb)return L"Only USB disks can be used.";
 if(std::find(busy.begin(),busy.end(),s.number)!=busy.end())return L"This disk holds Windows, the PE Builder, the Windows media or the work folder.";
 if(s.bytes<minimumStick)return L"The stick is smaller than 4 GB.";
 if(s.serial.empty())return L"This USB stick has no serial number. Choose another stick.";
 if(std::any_of(attached.begin(),attached.end(),[&](const Stick& other){return other.usb&&other.number!=s.number&&sameStickIdentity(s,other);}))
  return L"Another attached USB stick has the same identity. Disconnect it or choose another stick.";
 return {};}

inline std::vector<DWORD> disksOf(const fs::path& path){
 std::vector<DWORD> out;wchar_t mount[MAX_PATH]{},name[MAX_PATH]{};
 if(path.empty()||!GetVolumePathNameW(path.c_str(),mount,MAX_PATH)||!GetVolumeNameForVolumeMountPointW(mount,name,MAX_PATH))return out;
 std::wstring volume=name;if(!volume.empty()&&volume.back()==L'\\')volume.pop_back();
 secure_launch::Handle v(CreateFileW(volume.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));std::vector<BYTE> data(65536);DWORD got=0;
 if(!v||!DeviceIoControl(v.value,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,data.data(),DWORD(data.size()),&got,nullptr)||got<sizeof(VOLUME_DISK_EXTENTS))return out;
 auto e=reinterpret_cast<VOLUME_DISK_EXTENTS*>(data.data());
 for(DWORD i=0;i<e->NumberOfDiskExtents&&i<(got-FIELD_OFFSET(VOLUME_DISK_EXTENTS,Extents))/sizeof(DISK_EXTENT);++i)out.push_back(e->Extents[i].DiskNumber);
 return out;}
inline Stick readStick(HANDLE disk,DWORD number){
 STORAGE_PROPERTY_QUERY query{};query.PropertyId=StorageDeviceProperty;query.QueryType=PropertyStandardQuery;
 alignas(STORAGE_DEVICE_DESCRIPTOR) BYTE data[4096]{};DWORD got=0;
 if(!DeviceIoControl(disk,IOCTL_STORAGE_QUERY_PROPERTY,&query,sizeof(query),data,sizeof(data),&got,nullptr)||
    got<sizeof(STORAGE_DEVICE_DESCRIPTOR)||got>sizeof(data))return {};
 const auto* desc=reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(data);
 const auto field=[&](DWORD off){
  std::wstring s;for(DWORD i=off;off&&i<got&&data[i];++i)if(data[i]>=32&&data[i]<127)s+=wchar_t(data[i]);
  while(!s.empty()&&s.back()==L' ')s.pop_back();while(!s.empty()&&s.front()==L' ')s.erase(0,1);return s;};
 Stick s;s.number=number;s.usb=desc->BusType==BusTypeUsb;s.removableMedia=desc->RemovableMedia!=FALSE;s.serial=field(desc->SerialNumberOffset);
 const auto vendor=field(desc->VendorIdOffset),product=field(desc->ProductIdOffset);
 s.model=vendor.empty()?product:product.empty()?vendor:vendor+L" "+product;
 GET_LENGTH_INFORMATION length{};
 if(DeviceIoControl(disk,IOCTL_DISK_GET_LENGTH_INFO,nullptr,0,&length,sizeof(length),&got,nullptr)&&got>=sizeof(length))
  s.bytes=ULONGLONG(length.Length.QuadPart);
 return s;
}
inline std::vector<Stick> listDisks(){
 std::vector<Stick> out;
 for(DWORD n=0;n<64;++n){
  secure_launch::Handle h(CreateFileW((L"\\\\.\\PhysicalDrive"+std::to_wstring(n)).c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));
  if(h){auto s=readStick(h.value,n);if(s.bytes)out.push_back(std::move(s));}
 }
 return out;
}
// Windows, the builder's own disk, the Windows media and the work folder are never offered.
inline std::vector<DWORD> busyDisks(const std::vector<fs::path>& paths){
 std::vector<DWORD> busy;for(auto& p:paths)for(DWORD n:disksOf(p))busy.push_back(n);return busy;}

struct UsbTarget {
 virtual ~UsbTarget()=default;
 virtual bool attached()=0;
 virtual bool mediaUnchanged(){return true;}
 virtual DWORD prepare(ULONGLONG bytes,bool& erased)=0;
 virtual fs::path volume()=0;
 virtual bool ownsVolume(const fs::path& root)=0;
};

inline secure_launch::Handle openUsbVolume(const fs::path& root,DWORD access){
 auto path=root.wstring();
 if(!path.empty()&&path.back()==L'\\')path.pop_back();
 return secure_launch::Handle(CreateFileW(path.c_str(),access,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));
}

inline std::optional<ULONG> usbMediaCount(HANDLE disk){
 ULONG count=0;DWORD got=0;
 if(DeviceIoControl(disk,IOCTL_STORAGE_CHECK_VERIFY2,nullptr,0,&count,sizeof(count),&got,nullptr)&&got==sizeof(count))
  return count;
 return std::nullopt;
}

inline bool sameUsbMedium(std::optional<ULONG> confirmed,std::optional<ULONG> current){
 return !confirmed||current==confirmed;
}

template<class Volume,class Control,class Write>
DWORD withUsbVolumesLocked(std::vector<Volume> volumes,Control control,Write write){
 for(auto& volume:volumes)if(const DWORD code=control(volume,FSCTL_LOCK_VOLUME))return code;
 for(auto& volume:volumes)if(const DWORD code=control(volume,FSCTL_DISMOUNT_VOLUME))return code;
 return write(); // Closing the volume handles releases the locks, including on failure.
}

inline bool matchesOldUsbExtent(const PARTITION_INFORMATION_EX* partitions,DWORD count,const DISK_EXTENT& extent,ULONGLONG bytes){
 const auto start=extent.StartingOffset.QuadPart,length=extent.ExtentLength.QuadPart;
 if(start<0||length<=0||ULONGLONG(start)>bytes||ULONGLONG(length)>bytes-ULONGLONG(start))return false;
 if(!start)return true; // Partitionless filesystem starts at sector zero.
 for(DWORD i=0;i<count;++i){
  const auto& part=partitions[i];
  if(start==part.StartingOffset.QuadPart&&length==part.PartitionLength.QuadPart)return true;
 }
 return false;
}

inline DRIVE_LAYOUT_INFORMATION_EX newUsbMbr(ULONGLONG bytes,DWORD sectorBytes=512){
 DRIVE_LAYOUT_INFORMATION_EX layout{};
 constexpr ULONGLONG mib=1ull<<20;
 if(bytes<minimumStick||sectorBytes<512||sectorBytes>mib||mib%sectorBytes)return layout;
 do{
  if(BCryptGenRandom(nullptr,reinterpret_cast<BYTE*>(&layout.Mbr.Signature),
                     sizeof(layout.Mbr.Signature),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)return {};
 }while(!layout.Mbr.Signature);
 layout.PartitionStyle=PARTITION_STYLE_MBR;
 layout.PartitionCount=1;
 auto& part=layout.PartitionEntry[0];
 part.PartitionStyle=PARTITION_STYLE_MBR;
 part.PartitionNumber=1;
 part.StartingOffset.QuadPart=mib;
 part.PartitionLength.QuadPart=LONGLONG((std::min(bytes,fat32Limit)/mib-8)*mib);
 part.RewritePartition=TRUE;
 part.Mbr.PartitionType=0x0c;
 part.Mbr.BootIndicator=part.Mbr.RecognizedPartition=TRUE;
 part.Mbr.HiddenSectors=DWORD(mib/sectorBytes);
 return layout;
}

inline bool matchesUsbPartition(const PARTITION_INFORMATION_EX& expected,const PARTITION_INFORMATION_EX& part){
 return part.PartitionStyle==PARTITION_STYLE_MBR&&part.Mbr.PartitionType==expected.Mbr.PartitionType&&
  part.StartingOffset.QuadPart==expected.StartingOffset.QuadPart&&part.PartitionLength.QuadPart==expected.PartitionLength.QuadPart;
}

inline bool matchesUsbMbrVolume(const DRIVE_LAYOUT_INFORMATION_EX& expected,const DRIVE_LAYOUT_INFORMATION_EX& current,
                                const VOLUME_DISK_EXTENTS& extents,DWORD diskNumber){
 const auto& part=expected.PartitionEntry[0];
 const auto& extent=extents.Extents[0];
 return expected.Mbr.Signature&&current.PartitionStyle==PARTITION_STYLE_MBR&&
  current.Mbr.Signature==expected.Mbr.Signature&&(current.PartitionCount==1||current.PartitionCount==4)&&
  matchesUsbPartition(part,current.PartitionEntry[0])&&extents.NumberOfDiskExtents==1&&extent.DiskNumber==diskNumber&&
  extent.StartingOffset.QuadPart==part.StartingOffset.QuadPart&&extent.ExtentLength.QuadPart==part.PartitionLength.QuadPart;
}

// Waymark's own 16-bit MBR bootstrap. Relocate below 0x7c00, find the active primary
// partition, then read and start its volume boot record. No Windows boot code is embedded.
inline constexpr BYTE usbMbrBootstrap[]={
 0xfa,                                     // cli
 0x31,0xc0,                                // xor ax, ax
 0x8e,0xd0,                                // mov ss, ax
 0xbc,0x00,0x7c,                           // mov sp, 0x7c00
 0x8e,0xd8,                                // mov ds, ax
 0x8e,0xc0,                                // mov es, ax
 0xfb,                                     // sti
 0xfc,                                     // cld
 0xbe,0x00,0x7c,                           // mov si, 0x7c00
 0xbf,0x00,0x06,                           // mov di, 0x0600
 0xb9,0x00,0x01,                           // mov cx, 256
 0xf3,0xa5,                                // rep movsw
 0xea,0x1e,0x06,                           // jmp 0:relocated (offset below)
 0x00,0x00,                                // far jump segment 0
 0x88,0x16,0xd8,0x06,                      // mov [drive], dl
 0xbe,0xbe,0x07,                           // mov si, 0x07be (first relocated partition entry)
 0xb9,0x04,0x00,                           // mov cx, 4
 0x80,0x3c,0x80,                           // cmp byte [si], 0x80
 0x74,0x08,                                // je found
 0x83,0xc6,0x10,                           // add si, 16
 0xe2,0xf6,                                // loop scan
 0xe9,0x9f,0x00,                           // jmp near fail
 0x56,                                     // push si (partition entry for the VBR)
 0xb8,0x00,0x41,                           // mov ax, 0x4100 (probe INT 13h extensions)
 0xbb,0xaa,0x55,                           // mov bx, 0x55aa
 0xcd,0x13,                                // int 0x13
 0x5e,                                     // pop si
 0x72,0x22,                                // jc chs
 0x81,0xfb,0x55,0xaa,                      // cmp bx, 0xaa55
 0x75,0x1c,                                // jne chs
 0xf6,0xc1,0x01,                           // test cl, 1
 0x74,0x17,                                // jz chs
 0x66,0x8b,0x44,0x08,                      // mov eax, [si+8] (partition LBA)
 0x66,0xa3,0xe4,0x06,                      // mov [lba], eax
 0x56,                                     // push si
 0xbe,0xdc,0x06,                           // mov si, packet
 0xb4,0x42,                                // mov ah, 0x42 (read by LBA)
 0x8a,0x16,0xd8,0x06,                      // mov dl, [drive]
 0xcd,0x13,                                // int 0x13
 0x5e,                                     // pop si
 0x73,0x60,                                // jnc loaded
 0x8a,0x16,0xd8,0x06,                      // mov dl, [drive]
 0xb4,0x08,                                // mov ah, 0x08 (query BIOS geometry)
 0x56,                                     // push si
 0x06,                                     // push es (AH=08h can return ES:DI)
 0xcd,0x13,                                // int 0x13
 0x07,                                     // pop es
 0x5e,                                     // pop si
 0x72,0x63,                                // jc fail
 0x89,0xcd,                                // mov bp, cx (save maximum cylinder)
 0x80,0xe1,0x3f,                           // and cl, 63 (sectors per track)
 0x74,0x5c,                                // jz fail
 0x66,0x0f,0xb6,0xc9,                      // movzx ecx, cl
 0x66,0x0f,0xb6,0xde,                      // movzx ebx, dh (maximum head)
 0x66,0x43,                                // inc ebx (number of heads)
 0x66,0x8b,0x44,0x08,                      // mov eax, [si+8] (partition LBA)
 0x66,0x31,0xd2,                           // xor edx, edx
 0x66,0xf7,0xf1,                           // div ecx (track quotient and zero-based sector remainder)
 0x89,0xd7,                                // mov di, dx (save sector remainder)
 0x66,0x31,0xd2,                           // xor edx, edx
 0x66,0xf7,0xf3,                           // div ebx (cylinder quotient and head remainder)
 0x66,0x3d,0xff,0x03,0x00,0x00,            // cmp eax, 1023
 0x77,0x38,                                // ja fail
 0x89,0xe9,                                // mov cx, bp
 0x86,0xe9,                                // xchg cl, ch
 0xc0,0xed,0x06,                           // shr ch, 6 (decode maximum cylinder)
 0x39,0xc8,                                // cmp ax, cx
 0x77,0x2d,                                // ja fail
 0x88,0xd6,                                // mov dh, dl (head)
 0x89,0xf9,                                // mov cx, di
 0x41,                                     // inc cx (one-based sector)
 0x88,0xc5,                                // mov ch, al (low cylinder bits)
 0xc0,0xe4,0x06,                           // shl ah, 6
 0x08,0xe1,                                // or cl, ah (high cylinder bits)
 0x8a,0x16,0xd8,0x06,                      // mov dl, [drive]
 0xbb,0x00,0x7c,                           // mov bx, 0x7c00
 0xb8,0x01,0x02,                           // mov ax, 0x0201 (read one CHS sector)
 0x56,                                     // push si
 0xcd,0x13,                                // int 0x13
 0x5e,                                     // pop si
 0x72,0x11,                                // jc fail
 0x81,0x3e,0xfe,0x7d,0x55,0xaa,            // cmp word [0x7dfe], 0xaa55 (VBR signature)
 0x75,0x09,                                // jne fail
 0x8a,0x16,0xd8,0x06,                      // mov dl, [drive]
 0xea,0x00,0x7c,0x00,0x00,                 // jmp 0:0x7c00 (DL and DS:SI passed to VBR)
 0xcd,0x18,                                // int 0x18 (firmware boot failure)
 0xeb,0xfc,                                // jmp fail
 0x00,                                     // BIOS drive number
 0x00,0x00,0x00,                           // align the disk address packet to four bytes
 0x10,0x00,0x01,0x00,0x00,0x7c,0x00,0x00,  // EDD packet: length, count, destination 0:0x7c00
 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,  // EDD packet: starting LBA
};
inline constexpr size_t usbMbrCodeBytes=440;
static_assert(sizeof(usbMbrBootstrap)<=usbMbrCodeBytes);

// Keep the original device object open while the technician confirms and the image is serviced.
class UsbConnection final:public UsbTarget {
 secure_launch::Handle disk;
 const DWORD confirmedNumber;
 HDEVNOTIFY notification=nullptr;
 std::optional<ULONG> mediaCount;
 bool removalPrevented=false,mediaUnsupported=false;
 std::mutex lock;
 DRIVE_LAYOUT_INFORMATION_EX layout{};

 bool connected(){
  STORAGE_DEVICE_NUMBER current{};DWORD got=0;
  return notification&&disk&&DeviceIoControl(disk.value,IOCTL_STORAGE_GET_DEVICE_NUMBER,nullptr,0,&current,sizeof(current),&got,nullptr)&&
   got>=sizeof(current)&&current.DeviceNumber==confirmedNumber;
 }
 bool sameMedium(){return sameUsbMedium(mediaCount,mediaCount?usbMediaCount(disk.value):std::nullopt);}
 bool preventRemoval(bool prevent){
  PREVENT_MEDIA_REMOVAL request{BOOLEAN(prevent)};DWORD got=0;
  return DeviceIoControl(disk.value,IOCTL_STORAGE_MEDIA_REMOVAL,&request,sizeof(request),nullptr,0,&got,nullptr)!=FALSE;
 }
 void allowRemoval(){
  if(removalPrevented){preventRemoval(false);removalPrevented=false;}
 }
 DWORD existingVolumes(ULONGLONG bytes,std::vector<secure_launch::Handle>& handles){
  // Compare volume extents against the layout read from the confirmed handle, including a whole-disk filesystem.
  constexpr DWORD bufferSize=65536;
  alignas(DRIVE_LAYOUT_INFORMATION_EX) BYTE rawLayout[bufferSize]{};
  DWORD got=0;
  if(!DeviceIoControl(disk.value,IOCTL_DISK_GET_DRIVE_LAYOUT_EX,nullptr,0,rawLayout,bufferSize,&got,nullptr))
   return GetLastError();
  const auto& old=*reinterpret_cast<const DRIVE_LAYOUT_INFORMATION_EX*>(rawLayout);
  constexpr size_t header=offsetof(DRIVE_LAYOUT_INFORMATION_EX,PartitionEntry);
  if(got<header||old.PartitionCount>(got-header)/sizeof(PARTITION_INFORMATION_EX))return ERROR_INVALID_DATA;

  const auto* partitions=reinterpret_cast<const PARTITION_INFORMATION_EX*>(rawLayout+header);

  wchar_t name[MAX_PATH]{};
  std::unique_ptr<void,decltype(&FindVolumeClose)> search(FindFirstVolumeW(name,MAX_PATH),&FindVolumeClose);
  if(search.get()==INVALID_HANDLE_VALUE){
   const DWORD code=GetLastError();search.release();
   return code==ERROR_NO_MORE_FILES?ERROR_SUCCESS:code;
  }
  STORAGE_DEVICE_NUMBER device{};
  do{
   if(GetDriveTypeW(name)==DRIVE_CDROM)continue;
   auto volume=openUsbVolume(name,0);
   if(!volume)return GetLastError();
   alignas(VOLUME_DISK_EXTENTS) BYTE rawExtents[bufferSize]{};
   if(!DeviceIoControl(volume.value,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,rawExtents,bufferSize,&got,nullptr)){
    const DWORD code=GetLastError();
    if(DeviceIoControl(volume.value,IOCTL_STORAGE_GET_DEVICE_NUMBER,nullptr,0,&device,sizeof(device),&got,nullptr)&&
       got>=sizeof(device)&&(device.DeviceType!=FILE_DEVICE_DISK||device.DeviceNumber!=confirmedNumber))continue;
    return code;
   }
   const auto& extents=*reinterpret_cast<const VOLUME_DISK_EXTENTS*>(rawExtents);
   constexpr size_t extentHeader=offsetof(VOLUME_DISK_EXTENTS,Extents);
   if(got<extentHeader||extents.NumberOfDiskExtents>(got-extentHeader)/sizeof(DISK_EXTENT))return ERROR_INVALID_DATA;
   const auto* begin=reinterpret_cast<const DISK_EXTENT*>(rawExtents+extentHeader);
   if(std::none_of(begin,begin+extents.NumberOfDiskExtents,[&](const auto& extent){return extent.DiskNumber==confirmedNumber;}))continue;
   if(!connected()||!sameMedium())return ERROR_MEDIA_CHANGED;
   if(extents.NumberOfDiskExtents!=1||!matchesOldUsbExtent(partitions,old.PartitionCount,*begin,bytes))return ERROR_INVALID_DATA;
   auto writable=openUsbVolume(name,GENERIC_READ|GENERIC_WRITE);
   if(!writable)return GetLastError();
   VOLUME_DISK_EXTENTS check{};
   if(!DeviceIoControl(writable.value,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,&check,sizeof(check),&got,nullptr))
    return GetLastError();
   if(got<sizeof(check)||check.NumberOfDiskExtents!=1||check.Extents[0].DiskNumber!=confirmedNumber||
      check.Extents[0].StartingOffset.QuadPart!=begin->StartingOffset.QuadPart||
      check.Extents[0].ExtentLength.QuadPart!=begin->ExtentLength.QuadPart)return ERROR_INVALID_DATA;
   handles.push_back(std::move(writable));
  }while(FindNextVolumeW(search.get(),name,MAX_PATH));
  const DWORD code=GetLastError();
  return code==ERROR_NO_MORE_FILES?ERROR_SUCCESS:code;
 }
 DWORD installBootstrap(DWORD sectorBytes){
  std::unique_ptr<BYTE,decltype(&_aligned_free)> sector(
   static_cast<BYTE*>(_aligned_malloc(sectorBytes,sectorBytes)),&_aligned_free);
  if(!sector)return ERROR_OUTOFMEMORY;
  DWORD done=0;
  const LARGE_INTEGER zero{};
  if(!SetFilePointerEx(disk.value,zero,nullptr,FILE_BEGIN)||
     !ReadFile(disk.value,sector.get(),sectorBytes,&done,nullptr))return GetLastError();
  if(done!=sectorBytes)return ERROR_READ_FAULT;
  constexpr size_t entry=446,entryBytes=16,tableEnd=510;
  DWORD signature=0,startLba=0,sectors=0;
  std::memcpy(&signature,sector.get()+usbMbrCodeBytes,sizeof(signature));
  std::memcpy(&startLba,sector.get()+entry+8,sizeof(startLba));
  std::memcpy(&sectors,sector.get()+entry+12,sizeof(sectors));
  const auto& part=layout.PartitionEntry[0];
  if(signature!=layout.Mbr.Signature||sector.get()[510]!=0x55||sector.get()[511]!=0xaa||
     sector.get()[entry]!=0x80||sector.get()[entry+4]!=part.Mbr.PartitionType||
     startLba!=part.StartingOffset.QuadPart/sectorBytes||sectors!=part.PartitionLength.QuadPart/sectorBytes||
     std::any_of(sector.get()+entry+entryBytes,sector.get()+tableEnd,[](BYTE b){return b!=0;}))
   return ERROR_INVALID_DATA;
  // Replace empty or unknown bootstrap code while preserving the disk ID and partition table.
  if(std::memcmp(sector.get(),usbMbrBootstrap,sizeof(usbMbrBootstrap))==0)return ERROR_SUCCESS;
  std::memset(sector.get(),0,usbMbrCodeBytes);
  std::memcpy(sector.get(),usbMbrBootstrap,sizeof(usbMbrBootstrap));
  if(!sameMedium())return ERROR_MEDIA_CHANGED;
  if(!SetFilePointerEx(disk.value,zero,nullptr,FILE_BEGIN)||
     !WriteFile(disk.value,sector.get(),sectorBytes,&done,nullptr))return GetLastError();
  if(done!=sectorBytes)return ERROR_WRITE_FAULT;
  return FlushFileBuffers(disk.value)?ERROR_SUCCESS:GetLastError();
 }
public:
 UsbConnection(HWND window,const Stick& chosen):disk(CreateFileW((L"\\\\.\\PhysicalDrive"+std::to_wstring(chosen.number)).c_str(),
  GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr)),confirmedNumber(chosen.number){
  if(!disk)return;
  const auto current=readStick(disk.value,chosen.number);
  if(!sameStick(current,chosen))return;
  if(current.removableMedia)removalPrevented=preventRemoval(true);
  mediaCount=usbMediaCount(disk.value);
  mediaUnsupported=current.removableMedia&&!mediaCount&&!removalPrevented;
  if(mediaUnsupported)return;
  DEV_BROADCAST_HANDLE target{};
  target.dbch_size=sizeof(target);target.dbch_devicetype=DBT_DEVTYP_HANDLE;target.dbch_handle=disk.value;
  notification=RegisterDeviceNotificationW(window,&target,DEVICE_NOTIFY_WINDOW_HANDLE);
 }
 ~UsbConnection() override{
  allowRemoval();
  if(notification)UnregisterDeviceNotification(notification);
 }
 bool cannotProtectMedia()const{return mediaUnsupported;}
 void close(){
  std::lock_guard<std::mutex> guard(lock);
  allowRemoval();
  disk.reset();
 }
 bool mediaUnchanged() override{
  std::lock_guard<std::mutex> guard(lock);
  return connected()&&sameMedium();
 }
 bool attached() override{
  std::lock_guard<std::mutex> guard(lock);
  return connected();
 }
 void deviceChange(WPARAM event,LPARAM data){
  if(!data||(event!=DBT_DEVICEQUERYREMOVE&&event!=DBT_DEVICEREMOVEPENDING&&event!=DBT_DEVICEREMOVECOMPLETE))return;
  const auto* target=reinterpret_cast<const DEV_BROADCAST_HANDLE*>(data);
  if(target->dbch_devicetype!=DBT_DEVTYP_HANDLE||target->dbch_hdevnotify!=notification)return;
  close();
 }
 DWORD prepare(ULONGLONG bytes,bool& erased) override{
  std::lock_guard<std::mutex> guard(lock);
  if(!connected())return ERROR_DEVICE_NOT_CONNECTED;
  DISK_GEOMETRY geometry{};
  DWORD got=0;
  if(!DeviceIoControl(disk.value,IOCTL_DISK_GET_DRIVE_GEOMETRY,nullptr,0,&geometry,sizeof(geometry),&got,nullptr))
   return GetLastError();
  if(got<sizeof(geometry))return ERROR_INVALID_DATA;
  layout=newUsbMbr(bytes,geometry.BytesPerSector);
  if(!layout.PartitionCount)return ERROR_GEN_FAILURE;
  CREATE_DISK create{};
  create.PartitionStyle=PARTITION_STYLE_MBR;
  create.Mbr.Signature=layout.Mbr.Signature;
  std::vector<secure_launch::Handle> volumes;
  if(const DWORD code=existingVolumes(bytes,volumes))return code;
  const DWORD code=withUsbVolumesLocked(std::move(volumes),[](auto& volume,DWORD control){
   DWORD done=0;
   return DeviceIoControl(volume.value,control,nullptr,0,nullptr,0,&done,nullptr)?ERROR_SUCCESS:GetLastError();
  },[&]() -> DWORD{
   if(!connected()||!sameMedium())return ERROR_MEDIA_CHANGED;
   erased=true;
   if(!DeviceIoControl(disk.value,IOCTL_DISK_CREATE_DISK,&create,sizeof(create),nullptr,0,&got,nullptr))
    return GetLastError();
   if(!sameMedium())return ERROR_MEDIA_CHANGED;
   if(!DeviceIoControl(disk.value,IOCTL_DISK_SET_DRIVE_LAYOUT_EX,&layout,sizeof(layout),nullptr,0,&got,nullptr))
    return GetLastError();
   if(!sameMedium())return ERROR_MEDIA_CHANGED;
   return installBootstrap(geometry.BytesPerSector);
  });
  if(code)return code;
  return DeviceIoControl(disk.value,IOCTL_DISK_UPDATE_PROPERTIES,nullptr,0,nullptr,0,&got,nullptr)
   ?ERROR_SUCCESS:GetLastError();
 }
 bool ownsVolume(const fs::path& root) override{
  std::lock_guard<std::mutex> guard(lock);
  if(!connected()||!layout.PartitionCount)return false;
  // A Windows MBR layout can include three unused primary slots.
  struct {
   DRIVE_LAYOUT_INFORMATION_EX layout;
   PARTITION_INFORMATION_EX unused[3];
  } current{};
  DWORD got=0;
  if(!DeviceIoControl(disk.value,IOCTL_DISK_GET_DRIVE_LAYOUT_EX,nullptr,0,&current,sizeof(current),&got,nullptr)||
     got<sizeof(current.layout))return false;

  auto volume=openUsbVolume(root,0);
  PARTITION_INFORMATION_EX info{};
  VOLUME_DISK_EXTENTS extents{};
  // Bind the volume's single extent to the disk signature and partition layout read through the held handle.
  return volume&&DeviceIoControl(volume.value,IOCTL_DISK_GET_PARTITION_INFO_EX,nullptr,0,&info,sizeof(info),&got,nullptr)&&
   got>=sizeof(info)&&matchesUsbPartition(layout.PartitionEntry[0],info)&&
   DeviceIoControl(volume.value,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,&extents,sizeof(extents),&got,nullptr)&&
   got>=sizeof(extents)&&matchesUsbMbrVolume(layout,current.layout,extents,confirmedNumber)&&connected();
 }
 fs::path volume() override{
  wchar_t name[MAX_PATH]{};
  const HANDLE search=FindFirstVolumeW(name,MAX_PATH);
  if(search==INVALID_HANDLE_VALUE)return {};
  fs::path found;
  do{if(ownsVolume(name)){found=name;break;}}while(FindNextVolumeW(search,name,MAX_PATH));
  FindVolumeClose(search);
  return found;
 }
};

struct UsbPlatform {
 std::function<std::vector<Stick>()> list=listDisks;
 std::function<std::vector<DWORD>()> busy;
 Run run=runProcess;
 std::function<void(const fs::path&)> flush;
 std::function<void(DWORD)> sleep=[](DWORD ms){Sleep(ms);};
};
inline void flushVolume(const fs::path& root){
 auto v=openUsbVolume(root,GENERIC_READ|GENERIC_WRITE);
 if(v)FlushFileBuffers(v.value);}
// Reads past the file cache (FILE_FLAG_NO_BUFFERING), so the check sees what is on the stick even while Explorer holds it open.
inline std::string uncachedSha256(const fs::path& p){
 secure_launch::Handle h(CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_NO_BUFFERING|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));if(!h)return {};
 constexpr DWORD chunk=1<<20;std::unique_ptr<BYTE,decltype(&_aligned_free)> buffer(static_cast<BYTE*>(_aligned_malloc(chunk,4096)),&_aligned_free);if(!buffer)return {};
 BCRYPT_ALG_HANDLE algorithm{};BCRYPT_HASH_HANDLE hash{};BYTE digest[32];
 bool ok=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0&&BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
 for(DWORD got=chunk;ok&&got==chunk;)ok=ReadFile(h.value,buffer.get(),chunk,&got,nullptr)&&BCryptHashData(hash,buffer.get(),got,0)>=0;
 ok=ok&&BCryptFinishHash(hash,digest,sizeof(digest),0)>=0;if(hash)BCryptDestroyHash(hash);if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);
 if(!ok)return {};std::string out;for(BYTE b:digest){out+="0123456789abcdef"[b>>4];out+="0123456789abcdef"[b&15];}return out;}
inline UsbPlatform realUsb(std::vector<fs::path> keep){UsbPlatform p;p.busy=[keep]{auto b=busyDisks(keep);for(DWORD n:disksOf(windowsFolder()))b.push_back(n);return b;};p.flush=flushVolume;return p;}

struct Staged {fs::path relative;ULONGLONG bytes=0;};
inline std::vector<Staged> stagedFiles(const fs::path& media){
 std::vector<Staged> files;std::error_code ec;
 for(fs::recursive_directory_iterator it(media,ec),end;!ec&&it!=end;it.increment(ec))if(isFile(it->path()))files.push_back({fs::relative(it->path(),media,ec),fs::file_size(it->path(),ec)});
 return files;}

// Called after servicing. The target is the connection held since before confirmation.
inline Outcome writeUsb(const fs::path& work,const Stick& chosen,const fs::path& logs,const UsbPlatform& p,UsbTarget& target,const std::atomic<bool>& cancel,const Report& report,const std::function<void(int)>& permille={}){
 Outcome o;bool erased=false;const auto media=work/L"media",log=logs/L"build.log";
 try{
  const auto files=stagedFiles(media);ULONGLONG total=0;for(auto& f:files){total+=f.bytes;
   if(f.bytes>=(4ull<<30))throw Stop{L"The image is larger than 4 GB, which a FAT32 stick cannot hold. Save an ISO instead."};}
  if(total+(64ull<<20)>std::min(chosen.bytes,fat32Limit))throw Stop{L"The stick is too small for this image ("+sizeText(total)+L")."};
  if(cancel)throw Stop{L"The build was cancelled. The stick was not touched.",true};
  report(Write,L"Checking the stick again");
  const auto now=p.list();const auto match=std::find_if(now.begin(),now.end(),[&](const Stick& s){return s.number==chosen.number;});
  if(match==now.end()||!sameStick(*match,chosen))throw Stop{L"The selected stick was unplugged or replaced. Nothing was erased. Choose and confirm the stick again."};
  if(const auto why=refusal(*match,p.busy(),now);!why.empty())throw Stop{why+L" Nothing was erased."};
  report(Write,L"Erasing and formatting the stick");
  if(!target.attached())
   throw Stop{L"The selected stick disconnected. Nothing was erased. Choose and confirm the stick again."};
  if(cancel)throw Stop{L"The build was cancelled. The stick was not touched.",true};
  const auto checkMedium=[&]{
   if(!target.mediaUnchanged())throw Stop{L"The selected media changed or could not be checked. Choose and confirm the stick again."};
  };
  checkMedium();
  if(const DWORD code=target.prepare(chosen.bytes,erased)){
   if(code==ERROR_MEDIA_CHANGED)throw Stop{L"The selected media changed or could not be checked. Choose and confirm the stick again."};
   throw Stop{L"Could not partition the selected stick (Windows error "+std::to_wstring(code)+L")."+
    (erased?std::wstring{}:L" Nothing was erased.")};
  }

  fs::path root;
  for(int i=0;i<20;++i){
   if(cancel)throw Stop{L"The build was cancelled.",true};
   if(!target.attached())throw Stop{L"The selected stick disconnected."};
   root=target.volume();
   if(!root.empty())break;
   p.sleep(500);
  }
  if(root.empty())throw Stop{L"Windows did not mount the new partition on the stick."};
  const auto checkVolume=[&]{
   if(cancel)throw Stop{L"The build was cancelled.",true};
   if(!target.ownsVolume(root))throw Stop{L"The new volume is no longer on the confirmed stick."};
   checkMedium();
  };
  // A volume GUID path contains no spaces. Keep its trailing backslash without command-line quotes.
  // Windows FAT32 format supplies the volume boot record that loads BOOTMGR.
  const auto command=quoted(windowsFolder()/L"System32"/L"format.com")+L" "+root.wstring()+L" /FS:FAT32 /Q /V:WAYMARKPE /Y";
  std::string out;
  checkVolume();
  const DWORD code=p.run(command,out);
  appendLog(log,narrow(command)+"\r\n"+out+"exit code "+std::to_string(code));
  if(code)throw Stop{L"Windows could not format the selected volume (exit code "+std::to_wstring(code)+L")."};

  report(Write,L"Copying files to the stick");ULONGLONG done=0;
  checkVolume();
  for(auto& f:files){
   checkVolume();
   const auto to=root/f.relative;std::error_code ec;fs::create_directories(to.parent_path(),ec);
   if(!CopyFileW((media/f.relative).c_str(),to.c_str(),FALSE))throw Stop{L"Copying "+f.relative.wstring()+L" to the stick failed (Windows error "+std::to_wstring(GetLastError())+L")."};
   done+=f.bytes;if(permille&&total)permille(int(done*1000/total));}
  report(Verify,L"Reading the stick back");checkVolume();if(p.flush)p.flush(root);
  for(auto& f:files){if(cancel)throw Stop{L"The build was cancelled.",true};
   if(const auto want=fileSha256(media/f.relative);want.empty()||uncachedSha256(root/f.relative)!=want)throw Stop{L"The stick does not read back correctly ("+f.relative.wstring()+L"). Try another stick."};}
  checkVolume();
  o.ok=true;
 }catch(const Stop& s){o.error=s.message;o.cancelled=s.cancelled;}
 if(!o.ok&&erased)o.error+=L"\n\nThe stick is incomplete and will not boot. Build again to rewrite it.";
 return o;}
}
