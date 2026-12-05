// Independently written documented Windows-tool front end; no vendor code.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <string>
#include <vector>
#include <cstdio>
#include "architecture.hpp"
#include "windows_recovery_core.hpp"
#include "native_ui.hpp"
#include "windows_boot.hpp"
#include "recovery_applicability.hpp"
#include <commdlg.h>
#include <filesystem>
#pragma comment(lib,"comdlg32.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")
using namespace Recovery;
static std::wstring FinalPath(const std::wstring& p,bool foldCase=true){HANDLE h=CreateFileW(p.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);if(h==INVALID_HANDLE_VALUE)return {};std::vector<wchar_t>b(32768);DWORD n=GetFinalPathNameByHandleW(h,b.data(),(DWORD)b.size(),FILE_NAME_NORMALIZED|VOLUME_NAME_GUID);CloseHandle(h);if(!n||n>=b.size())return {};std::wstring path(b.data(),n);return foldCase?Lower(std::move(path)):path;}
static std::wstring DirectoryHandleIdentity(HANDLE h){
 BY_HANDLE_FILE_INFORMATION info{};wchar_t name[32768]{};DWORD n=GetFinalPathNameByHandleW(h,name,32768,FILE_NAME_NORMALIZED|VOLUME_NAME_GUID);
 if(!n||n>=32768||!GetFileInformationByHandle(h,&info)||!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))return {};
 std::wstring volume=Lower(std::wstring(name,n));auto end=volume.find(L"}\\");if(end==volume.npos)return {};
 return volume.substr(0,end+1)+L":"+std::to_wstring(info.dwVolumeSerialNumber)+L":"+std::to_wstring((ULONGLONG(info.nFileIndexHigh)<<32)|info.nFileIndexLow);
}
struct ReviewedDirectory {
 HANDLE handle=INVALID_HANDLE_VALUE;std::wstring identity;
 explicit ReviewedDirectory(const std::wstring& path){if(!path.empty()){handle=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES|FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);if(handle!=INVALID_HANDLE_VALUE)identity=DirectoryHandleIdentity(handle);}}
 ~ReviewedDirectory(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
 ReviewedDirectory(const ReviewedDirectory&)=delete;ReviewedDirectory&operator=(const ReviewedDirectory&)=delete;
 HANDLE release(){auto h=handle;handle=INVALID_HANDLE_VALUE;return h;}
};
static std::wstring NativeDirectoryIdentity(const std::wstring& path){ReviewedDirectory directory(path);return directory.identity;}
struct NativeFS:FileSystem {
 bool Identity(const std::wstring& p,std::wstring& out)override{out=NativeDirectoryIdentity(p);return !out.empty();}
 bool Compatible(const std::wstring& target,const std::wstring& source,const std::wstring& tool,std::wstring& facts,std::wstring& error)override{
  using namespace recovery_metadata;Image image,engine;if(!ReadImage(target+L"\\System32\\ntoskrnl.exe",image)||!ReadImage(tool,engine)){error=L"Target kernel or servicing tool metadata is unavailable; operation blocked.";return false;}
  using Version=LONG(WINAPI*)(OSVERSIONINFOW*);auto version=(Version)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion");OSVERSIONINFOW host{sizeof(host)};SYSTEM_INFO info{};GetNativeSystemInfo(&info);WORD machine=info.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_AMD64?IMAGE_FILE_MACHINE_AMD64:info.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_INTEL?IMAGE_FILE_MACHINE_I386:IMAGE_FILE_MACHINE_ARM64;
  facts=L"Target kernel: "+Describe(image)+L"\r\nServicing tool: "+Describe(engine);
  if(!version||version(&host)!=0||!ToolSupports(image,engine,host.dwBuildNumber,machine,WinPE(),error)){error=facts+L"\r\n"+error;return false;}
  if(!source.empty()){Image repair;if(!ReadImage(source+L"\\System32\\ntoskrnl.exe",repair)){error=L"Repair source metadata is unavailable.";return false;}facts+=L"\r\nRepair source kernel: "+Describe(repair);if(!SourceSupports(image,repair,ReadSourceFacts(target),ReadSourceFacts(source),error)){error=facts+L"\r\n"+error;return false;}facts+=L"\r\nSource edition, language coverage and update level matched. Source completeness is not guaranteed.";}
  return true;
 }
 bool WinPE()override{return RecoveryWinPE();}
 bool BootPartition(const std::wstring&r,const std::wstring&t,bool u,std::wstring&e)override{return RecoveryBootPartition(r,t,u,e);}
 bool DiskOf(const std::wstring&windows,unsigned long&disk,bool&mbr,std::wstring&e)override{const std::wstring volume=L"\\\\.\\"+windows.substr(0,2);
  HANDLE h=CreateFileW(volume.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(h==INVALID_HANDLE_VALUE){e=L"The drive of this Windows cannot be opened.";return false;}
  VOLUME_DISK_EXTENTS x{};PARTITION_INFORMATION_EX p{};DWORD got=0;
  const bool ok=DeviceIoControl(h,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,&x,sizeof(x),&got,nullptr)&&got>=sizeof(x)&&x.NumberOfDiskExtents==1&&DeviceIoControl(h,IOCTL_DISK_GET_PARTITION_INFO_EX,nullptr,0,&p,sizeof(p),&got,nullptr)&&got>=sizeof(p);CloseHandle(h);
  if(!ok||(p.PartitionStyle!=PARTITION_STYLE_MBR&&p.PartitionStyle!=PARTITION_STYLE_GPT)){e=L"The disk of this Windows cannot be identified (a spanned or unusual volume).";return false;}disk=x.Extents[0].DiskNumber;mbr=p.PartitionStyle==PARTITION_STYLE_MBR;return true;}
 bool ReadDiskIdentity(const std::wstring& windows,DiskIdentity& identity,std::wstring& error)override{
  error=L"The physical disk number, serial and size could not be verified.";
  const auto resolved=FinalPath(windows);
  const auto end=resolved.find(L"}\\");
  if(end==resolved.npos)return false;
  const auto volume=resolved.substr(0,end+1);
  HANDLE h=CreateFileW(volume.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
  if(h==INVALID_HANDLE_VALUE)return false;
  VOLUME_DISK_EXTENTS extents{};DWORD got=0;
  const bool oneDisk=DeviceIoControl(h,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,&extents,sizeof(extents),&got,nullptr)&&
   got>=sizeof(extents)&&extents.NumberOfDiskExtents==1;
  CloseHandle(h);
  if(!oneDisk)return false;
  const auto number=extents.Extents[0].DiskNumber;
  const auto path=L"\\\\.\\PhysicalDrive"+std::to_wstring(number);
  h=CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
  if(h==INVALID_HANDLE_VALUE)return false;
  STORAGE_DEVICE_NUMBER device{};
  STORAGE_PROPERTY_QUERY query{};query.PropertyId=StorageDeviceProperty;query.QueryType=PropertyStandardQuery;
  alignas(STORAGE_DEVICE_DESCRIPTOR) BYTE storage[4096]{};
  DISK_GEOMETRY_EX geometry{};
  const bool ok=DeviceIoControl(h,IOCTL_STORAGE_GET_DEVICE_NUMBER,nullptr,0,&device,sizeof(device),&got,nullptr)&&
   got>=sizeof(device)&&device.DeviceType==FILE_DEVICE_DISK&&device.DeviceNumber==number&&
   DeviceIoControl(h,IOCTL_DISK_GET_DRIVE_GEOMETRY_EX,nullptr,0,&geometry,sizeof(geometry),&got,nullptr)&&
   got>=FIELD_OFFSET(DISK_GEOMETRY_EX,Data)&&geometry.DiskSize.QuadPart>0&&
   DeviceIoControl(h,IOCTL_STORAGE_QUERY_PROPERTY,&query,sizeof(query),storage,sizeof(storage),&got,nullptr);
  CloseHandle(h);
  if(!ok||got<FIELD_OFFSET(STORAGE_DEVICE_DESCRIPTOR,RawDeviceProperties))return false;
  const auto* descriptor=reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(storage);
  const auto offset=descriptor->SerialNumberOffset;
  if(!offset||offset>=got)return false;
  const auto* serial=reinterpret_cast<const char*>(storage+offset);
  const auto size=strnlen_s(serial,got-offset);
  if(!size||size==got-offset)return false;
  std::string serialValue(serial,size);
  const auto begin=serialValue.find_first_not_of(' ');
  if(begin==serialValue.npos)return false;
  serialValue=serialValue.substr(begin,serialValue.find_last_not_of(' ')-begin+1);
  identity={number,static_cast<unsigned long long>(geometry.DiskSize.QuadPart),std::move(serialValue)};
  error.clear();
  return true;
 }
 bool Canonical(const std::wstring& p,std::wstring& out)override{std::vector<wchar_t>b(32768);DWORD n=GetFullPathNameW(p.c_str(),(DWORD)b.size(),b.data(),nullptr);if(!n||n>=b.size())return false;out.assign(b.data(),n);return true;}
 bool MissingDirectory(const std::wstring&p)override{if(GetFileAttributesW(p.c_str())!=INVALID_FILE_ATTRIBUTES)return false;const auto e=GetLastError();return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND;}
 bool Directory(const std::wstring& p)override{DWORD a=GetFileAttributesW(p.c_str());return a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_DIRECTORY);}
 bool File(const std::wstring& p)override{DWORD a=GetFileAttributesW(p.c_str());return a!=INVALID_FILE_ATTRIBUTES&&!(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));}
 bool Local(const std::wstring& p)override{wchar_t root[4]={p[0],L':',L'\\',0};UINT type=GetDriveTypeW(root);return type==DRIVE_FIXED||type==DRIVE_REMOVABLE||type==DRIVE_RAMDISK;}
 bool NoReparse(const std::wstring& p)override{if(!SafeLocal(p))return false;for(size_t i=3;i<=p.size();++i){if(i<p.size()&&p[i]!=L'\\')continue;auto part=p.substr(0,i);DWORD a=GetFileAttributesW(part.c_str());if(a==INVALID_FILE_ATTRIBUTES||(a&FILE_ATTRIBUTE_REPARSE_POINT))return false;}return true;}
 bool RunningWindows(const std::wstring& p)override{std::vector<wchar_t>b(32768);UINT n=GetWindowsDirectoryW(b.data(),(UINT)b.size());if(!n||n>=b.size())return true;auto target=FinalPath(p),running=FinalPath(std::wstring(b.data(),n));return target.empty()||running.empty()||target==running;}
};
#include "windows_recovery_ui.hpp"
