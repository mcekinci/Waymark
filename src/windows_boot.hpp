#pragma once
#include <winioctl.h>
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
