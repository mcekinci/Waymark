#pragma once
#include <winioctl.h>
#include "windows_recovery_core.hpp"
#pragma comment(lib,"advapi32.lib")
inline bool RecoveryWinPE(){HKEY key=nullptr;bool yes=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\MiniNT",0,KEY_READ,&key)==ERROR_SUCCESS;if(key)RegCloseKey(key);return yes;}
inline bool RecoveryDiskNumber(const std::wstring& path,DWORD& number){
 wchar_t mount[32768]{},name[32768]{};
 if(!GetVolumePathNameW(path.c_str(),mount,32768)||!GetVolumeNameForVolumeMountPointW(mount,name,32768))return false;
 std::wstring volume=name;if(volume.back()==L'\\')volume.pop_back();HANDLE h=CreateFileW(volume.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(h==INVALID_HANDLE_VALUE)return false;
 VOLUME_DISK_EXTENTS extents{};DWORD got=0;
 const bool ok=DeviceIoControl(h,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,&extents,sizeof(extents),&got,nullptr)!=FALSE;
 CloseHandle(h);
 if(!ok||got<sizeof(extents)||extents.NumberOfDiskExtents!=1)return false;
 number=extents.Extents[0].DiskNumber;return true;
}
inline bool RecoveryBootPartition(const std::wstring& root,const std::wstring& target,bool uefi,std::wstring& error){
 wchar_t fileSystem[64]{};
 if(!GetVolumeInformationW(root.c_str(),nullptr,0,nullptr,nullptr,nullptr,fileSystem,64)){error=L"The system partition is inaccessible or locked.";return false;}
 if(_wcsicmp(fileSystem,uefi?L"FAT32":L"NTFS")){error=uefi?L"UEFI repair requires a FAT32 EFI System Partition.":L"BIOS repair requires an active NTFS MBR partition.";return false;}
 auto device=L"\\\\.\\"+root.substr(0,2);HANDLE h=CreateFileW(device.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(h==INVALID_HANDLE_VALUE){error=L"The system partition cannot be inspected read-only.";return false;}
 PARTITION_INFORMATION_EX part{};DWORD got=0;bool inspected=DeviceIoControl(h,IOCTL_DISK_GET_PARTITION_INFO_EX,nullptr,0,&part,sizeof(part),&got,nullptr)!=FALSE;CloseHandle(h);
 const GUID esp={0xc12a7328,0xf81f,0x11d2,{0xba,0x4b,0x00,0xa0,0xc9,0x3e,0xc9,0x3b}};
 if(!inspected||(uefi?(part.PartitionStyle!=PARTITION_STYLE_GPT||!IsEqualGUID(part.Gpt.PartitionType,esp)):(part.PartitionStyle!=PARTITION_STYLE_MBR||!part.Mbr.BootIndicator))){error=L"Partition type does not match the selected firmware mode. No partition flags or formats are changed automatically.";return false;}
 DWORD bootDisk=0,targetDisk=0;if(!RecoveryDiskNumber(root,bootDisk)||!RecoveryDiskNumber(target,targetDisk)||bootDisk!=targetDisk){error=L"The Windows and system partitions must be on the same identifiable physical disk. Spanned or cross-disk layouts are not supported.";return false;}
 for(auto suffix:{L"EFI",L"EFI\\Microsoft",L"EFI\\Microsoft\\Boot",L"EFI\\Boot",L"Boot"}){std::wstring path=root+suffix;DWORD a=GetFileAttributesW(path.c_str());if(a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_REPARSE_POINT)){error=L"A boot folder contains a junction or symbolic link.";return false;}}
 return true;
}

inline bool RecoveryReadDiskIdentity(HANDLE h,DWORD number,Recovery::DiskIdentity& identity){
 DWORD got=0;
  STORAGE_DEVICE_NUMBER device{};
  STORAGE_PROPERTY_QUERY query{};query.PropertyId=StorageDeviceProperty;query.QueryType=PropertyStandardQuery;
  alignas(STORAGE_DEVICE_DESCRIPTOR) BYTE storage[4096]{};
  DISK_GEOMETRY_EX geometry{};
  const bool ok=DeviceIoControl(h,IOCTL_STORAGE_GET_DEVICE_NUMBER,nullptr,0,&device,sizeof(device),&got,nullptr)&&
   got>=sizeof(device)&&device.DeviceType==FILE_DEVICE_DISK&&device.DeviceNumber==number&&
   DeviceIoControl(h,IOCTL_DISK_GET_DRIVE_GEOMETRY_EX,nullptr,0,&geometry,sizeof(geometry),&got,nullptr)&&
   got>=FIELD_OFFSET(DISK_GEOMETRY_EX,Data)&&geometry.DiskSize.QuadPart>0&&
   DeviceIoControl(h,IOCTL_STORAGE_QUERY_PROPERTY,&query,sizeof(query),storage,sizeof(storage),&got,nullptr);
  if(!ok||got<FIELD_OFFSET(STORAGE_DEVICE_DESCRIPTOR,RawDeviceProperties))return false;
  const auto* descriptor=reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(storage);
  const auto offset=descriptor->SerialNumberOffset;
  std::string serialValue;
  if(offset&&offset<got){
   const auto* serial=reinterpret_cast<const char*>(storage+offset);
   const auto size=strnlen_s(serial,got-offset);
   if(size==got-offset)return false;
   serialValue.assign(serial,size);
   const auto begin=serialValue.find_first_not_of(' ');
   serialValue=begin==serialValue.npos?std::string():serialValue.substr(begin,serialValue.find_last_not_of(' ')-begin+1);
  }
  unsigned long signature=0;
  if(serialValue.empty()){ // no serial: pin the disk by its MBR signature, or refuse
   std::vector<BYTE> bytes(65536);
   if(!DeviceIoControl(h,IOCTL_DISK_GET_DRIVE_LAYOUT_EX,nullptr,0,bytes.data(),DWORD(bytes.size()),&got,nullptr)||
      got<FIELD_OFFSET(DRIVE_LAYOUT_INFORMATION_EX,PartitionEntry))return false;
   const auto& layout=*reinterpret_cast<const DRIVE_LAYOUT_INFORMATION_EX*>(bytes.data());
   if(layout.PartitionStyle!=PARTITION_STYLE_MBR||!layout.Mbr.Signature)return false;
   signature=layout.Mbr.Signature;
  }
  identity={number,static_cast<unsigned long long>(geometry.DiskSize.QuadPart),std::move(serialValue),signature};
  return true;
}
struct RecoveryBootCodeTarget {
 std::wstring volumeName;
 HANDLE volume=INVALID_HANDLE_VALUE,disk=INVALID_HANDLE_VALUE;
 explicit RecoveryBootCodeTarget(const std::wstring& root){
  volumeName=mapping(root);
  if(volumeName.empty())return;
  volume=open(volumeName.substr(0,volumeName.size()-1));
  VOLUME_DISK_EXTENTS extent{};
  if(getExtent(volume,extent))disk=open(diskPath(extent.Extents[0].DiskNumber));
 }
 RecoveryBootCodeTarget(const RecoveryBootCodeTarget&)=delete;
 RecoveryBootCodeTarget& operator=(const RecoveryBootCodeTarget&)=delete;
 ~RecoveryBootCodeTarget(){
  if(disk!=INVALID_HANDLE_VALUE)CloseHandle(disk);
  if(volume!=INVALID_HANDLE_VALUE)CloseHandle(volume);
 }
 static HANDLE open(const std::wstring& path){
  return CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
 }
 static std::wstring mapping(const std::wstring& root){
  wchar_t name[MAX_PATH]{};
  return GetVolumeNameForVolumeMountPointW(root.c_str(),name,_countof(name))?Recovery::Lower(name):L"";
 }
 static std::wstring diskPath(DWORD number){return L"\\\\.\\PhysicalDrive"+std::to_wstring(number);}
 static bool getExtent(HANDLE handle,VOLUME_DISK_EXTENTS& extents){
  DWORD got=0;
  return handle!=INVALID_HANDLE_VALUE&&DeviceIoControl(handle,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,
   &extents,sizeof(extents),&got,nullptr)&&got>=sizeof(extents)&&extents.NumberOfDiskExtents==1;
 }
 bool read(const std::wstring& root,Recovery::BootCodeIdentity& identity)const{
  if(volumeName.empty()||disk==INVALID_HANDLE_VALUE||mapping(root)!=volumeName)return false;
  VOLUME_DISK_EXTENTS extents{};PARTITION_INFORMATION_EX part{};DWORD got=0,serial=0;
  wchar_t filesystem[64]{};
  if(!getExtent(volume,extents)||
     !GetVolumeInformationByHandleW(volume,nullptr,0,&serial,nullptr,nullptr,filesystem,_countof(filesystem))||
     _wcsicmp(filesystem,L"NTFS")||
     !DeviceIoControl(volume,IOCTL_DISK_GET_PARTITION_INFO_EX,nullptr,0,&part,sizeof(part),&got,nullptr)||
     got<sizeof(part)||part.PartitionStyle!=PARTITION_STYLE_MBR||!part.Mbr.BootIndicator||
     part.StartingOffset.QuadPart<0||part.PartitionLength.QuadPart<=0)return false;
  const auto& extent=extents.Extents[0];
  if(extent.StartingOffset.QuadPart!=part.StartingOffset.QuadPart||extent.ExtentLength.QuadPart!=part.PartitionLength.QuadPart||
     !RecoveryReadDiskIdentity(disk,extent.DiskNumber,identity.disk))return false;
  // Read the current number mapping as well as the held handle.
  const auto current=open(diskPath(extent.DiskNumber));
  if(current==INVALID_HANDLE_VALUE)return false;
  Recovery::DiskIdentity mapped;
  const bool same=RecoveryReadDiskIdentity(current,extent.DiskNumber,mapped)&&identity.disk.matches(mapped);
  CloseHandle(current);
  if(!same)return false;
  std::vector<BYTE> bytes(65536);
  if(!DeviceIoControl(disk,IOCTL_DISK_GET_DRIVE_LAYOUT_EX,nullptr,0,bytes.data(),DWORD(bytes.size()),&got,nullptr)||
     got<FIELD_OFFSET(DRIVE_LAYOUT_INFORMATION_EX,PartitionEntry)||got>bytes.size())return false;
  const auto& layout=*reinterpret_cast<const DRIVE_LAYOUT_INFORMATION_EX*>(bytes.data());
  if(layout.PartitionStyle!=PARTITION_STYLE_MBR||
     layout.PartitionCount>(got-FIELD_OFFSET(DRIVE_LAYOUT_INFORMATION_EX,PartitionEntry))/sizeof(PARTITION_INFORMATION_EX))return false;
  for(DWORD i=0;i<layout.PartitionCount;++i){
   const auto& entry=layout.PartitionEntry[i];
   if(entry.PartitionNumber==part.PartitionNumber&&entry.StartingOffset.QuadPart==part.StartingOffset.QuadPart&&
      entry.PartitionLength.QuadPart==part.PartitionLength.QuadPart&&entry.Mbr.PartitionType==part.Mbr.PartitionType&&entry.Mbr.BootIndicator){
    identity.volume=volumeName;identity.signature=layout.Mbr.Signature;identity.partition=part.PartitionNumber;
    identity.offset=part.StartingOffset.QuadPart;identity.length=part.PartitionLength.QuadPart;
    identity.type=part.Mbr.PartitionType;identity.volumeSerial=serial;
    return mapping(root)==volumeName;
   }
  }
  return false;
 }
};
