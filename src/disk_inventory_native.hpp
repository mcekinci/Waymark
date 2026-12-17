#pragma once
// Included after the existing image engine: reuse its handle and SHA-256 helpers.
#include "disk_clone_engine.hpp"
#include "drive_health.hpp"
#include <setupapi.h>
#include <set>
#pragma comment(lib,"setupapi.lib")
namespace physical {
using image::Handle;
// One partition as the layout overview shows it; label/fs/letter/used come from its mounted volume, if any.
struct Part {uint64_t start=0,length=0;std::wstring kind,label,fs,letter;uint64_t used=0;uint32_t number=0;bool active=false;std::string imageIdentity;};
struct Disk {std::vector<Part> parts;std::wstring path,model,serial,bus,mounts,partitions,hardwareId,issue;diskclone::State state;bool rawReadable=false,osKnown=true;DWORD rawReadError=0;drive_health::Verdict health;};
// Discovery uses access-any metadata IOCTLs. Opening a raw-read handle is a
// separate eligibility check; denied imaging privileges must not hide a disk.
template<class Open> inline HANDLE openInventoryReadOnly(const std::wstring&path,Open open){return open(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);}
// Review pins identity; destination volumes become exclusive only after all locks succeed at Start.
template<class Open> inline HANDLE openTargetForReview(const std::wstring& path,Open open){return open(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_WRITE_THROUGH,nullptr);}
inline void requireOpen(const Handle& h,const char* role){if(!h.valid()){const DWORD error=GetLastError();const auto message=std::string("Cannot open ")+role+" (Windows error "+std::to_string(error)+"). Close programs using it; administrative access may be required.";throw image::Failure(message.c_str(),error);}}
inline std::wstring wide(const std::string&s){return std::wstring(s.begin(),s.end());}
inline std::wstring capacityLabel(uint64_t bytes){std::wostringstream out;if(bytes>=999950000000ull)out<<std::fixed<<std::setprecision(1)<<double(bytes)/1e12<<L" TB";else out<<std::fixed<<std::setprecision(1)<<double(bytes)/1e9<<L" GB";return out.str();}
inline bool ctl(HANDLE h,DWORD code,void*in,DWORD inSize,void*out,DWORD size,DWORD&got){return DeviceIoControl(h,code,in,inSize,out,size,&got,nullptr)!=FALSE;}
inline bool windowsDisk(DWORD number){
 wchar_t windows[MAX_PATH]{},mount[MAX_PATH]{},name[MAX_PATH]{};
 diskclone::need(GetWindowsDirectoryW(windows,MAX_PATH)&&GetVolumePathNameW(windows,mount,MAX_PATH)&&GetVolumeNameForVolumeMountPointW(mount,name,MAX_PATH),"Cannot identify the running Windows volume; cloning is blocked.");
 std::wstring path=name;if(path.back()==L'\\')path.pop_back();Handle v(CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));
 std::vector<BYTE> bytes(65536);DWORD got=0;diskclone::need(v.valid()&&ctl(v.h,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,bytes.data(),DWORD(bytes.size()),got),"Cannot identify the running Windows disk extents; cloning is blocked.");
 auto e=reinterpret_cast<VOLUME_DISK_EXTENTS*>(bytes.data());diskclone::need(got>=FIELD_OFFSET(VOLUME_DISK_EXTENTS,Extents)&&e->NumberOfDiskExtents>0&&e->NumberOfDiskExtents<=(got-FIELD_OFFSET(VOLUME_DISK_EXTENTS,Extents))/sizeof(DISK_EXTENT),"Invalid Windows volume disk extents.");
 for(DWORD i=0;i<e->NumberOfDiskExtents;++i)if(e->Extents[i].DiskNumber==number)return true;return false;
}
// Short partition role for the clone map.
inline std::wstring partKind(const PARTITION_INFORMATION_EX&p){
 if(p.PartitionStyle==PARTITION_STYLE_GPT){const GUID efi={0xc12a7328,0xf81f,0x11d2,{0xba,0x4b,0x00,0xa0,0xc9,0x3e,0xc9,0x3b}},msr={0xe3c9e316,0x0b5c,0x4db8,{0x81,0x7d,0xf9,0x2d,0xf0,0x02,0x15,0xae}},data={0xebd0a0a2,0xb9e5,0x4433,{0x87,0xc0,0x68,0xb6,0xb7,0x26,0x99,0xc7}},recovery={0xde94bba4,0x06d1,0x4d40,{0xa1,0x6a,0xbf,0xd5,0x01,0x79,0xd6,0xac}};
  return p.Gpt.PartitionType==efi?L"EFI":p.Gpt.PartitionType==msr?L"MSR":p.Gpt.PartitionType==data?L"Data":p.Gpt.PartitionType==recovery?L"Recovery":L"Other";}
 switch(p.Mbr.PartitionType){case 0x07:return L"NTFS";case 0x0b:case 0x0c:return L"FAT32";case 0x06:case 0x0e:return L"FAT";case 0x83:return L"Linux";case 0x27:return L"Recovery";default:return L"Other";}
}
inline bool noMediaError(DWORD error){return error==ERROR_NOT_READY||error==ERROR_NO_MEDIA_IN_DRIVE;}
inline bool wholeDisk(const STORAGE_DEVICE_NUMBER& n){return n.DeviceType==FILE_DEVICE_DISK&&n.DeviceNumber!=MAXDWORD&&(n.PartitionNumber==0||n.PartitionNumber==MAXDWORD);}
inline bool claimDisk(const STORAGE_DEVICE_NUMBER& n,std::set<DWORD>& seen){return wholeDisk(n)&&seen.insert(n.DeviceNumber).second;}
inline std::wstring diskPath(DWORD number){return L"\\\\.\\PhysicalDrive"+std::to_wstring(number);}
inline Disk inspect(HANDLE h,const std::wstring&path,bool layoutInfo=true,bool metadataOnly=false){
 Disk d;d.path=path;d.rawReadable=!metadataOnly;DWORD got=0;STORAGE_DEVICE_NUMBER number{};
 diskclone::need(ctl(h,IOCTL_STORAGE_GET_DEVICE_NUMBER,nullptr,0,&number,sizeof(number),got)&&got>=sizeof(number)&&number.DeviceType==FILE_DEVICE_DISK,"Cannot identify the physical disk number.");diskclone::need(wholeDisk(number),"The selected endpoint is not a whole physical disk.");DWORD expectedNumber=0;if(image::physicalPath(path,&expectedNumber))diskclone::need(expectedNumber==number.DeviceNumber,"Physical disk path and reported device number disagree. Refresh the disk list.");d.state.number=number.DeviceNumber;
 GET_DISK_ATTRIBUTES attributes{};attributes.Version=sizeof(attributes);diskclone::need(ctl(h,IOCTL_DISK_GET_DISK_ATTRIBUTES,nullptr,0,&attributes,sizeof(attributes),got)&&got>=sizeof(attributes),"Cannot inspect disk offline/read-only attributes.");
 d.state.offline=(attributes.Attributes&DISK_ATTRIBUTE_OFFLINE)!=0;d.state.readOnly=(attributes.Attributes&DISK_ATTRIBUTE_READ_ONLY)!=0;
 try{d.state.running=windowsDisk(number.DeviceNumber);}catch(const std::exception&e){if(!metadataOnly)throw;d.osKnown=false;d.state.running=true;d.issue=L"Windows system disk identification unavailable: "+wide(e.what())+L" Imaging remains blocked.";}
 if(metadataOnly){std::vector<BYTE> geometry(65536);diskclone::need(ctl(h,IOCTL_DISK_GET_DRIVE_GEOMETRY_EX,nullptr,0,geometry.data(),DWORD(geometry.size()),got)&&got>=FIELD_OFFSET(DISK_GEOMETRY_EX,Data),"Cannot inspect geometry/capacity metadata.");auto g=reinterpret_cast<DISK_GEOMETRY_EX*>(geometry.data());diskclone::need(g->DiskSize.QuadPart>0,"Invalid disk capacity metadata.");d.state.bytes=g->DiskSize.QuadPart;}
 else {GET_LENGTH_INFORMATION length{};diskclone::need(ctl(h,IOCTL_DISK_GET_LENGTH_INFO,nullptr,0,&length,sizeof(length),got)&&got>=sizeof(length)&&length.Length.QuadPart>0,"Cannot inspect disk capacity.");d.state.bytes=length.Length.QuadPart;}
 STORAGE_PROPERTY_QUERY query{};query.PropertyId=StorageAccessAlignmentProperty;query.QueryType=PropertyStandardQuery;STORAGE_ACCESS_ALIGNMENT_DESCRIPTOR alignment{};
 diskclone::need(ctl(h,IOCTL_STORAGE_QUERY_PROPERTY,&query,sizeof(query),&alignment,sizeof(alignment),got)&&got>=sizeof(alignment),"Disk sector alignment is unavailable.");d.state.logical=alignment.BytesPerLogicalSector;d.state.physical=alignment.BytesPerPhysicalSector;
 query.PropertyId=StorageDeviceProperty;std::vector<BYTE> descriptor(65536);diskclone::need(ctl(h,IOCTL_STORAGE_QUERY_PROPERTY,&query,sizeof(query),descriptor.data(),DWORD(descriptor.size()),got)&&got>=sizeof(STORAGE_DEVICE_DESCRIPTOR),"Hardware descriptor is unavailable.");
 auto desc=reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(descriptor.data());auto field=[&](DWORD off){std::string s;if(off&&off<got){for(DWORD i=off;i<got&&descriptor[i];++i){if(descriptor[i]<32||descriptor[i]>=127)continue;s+=char(descriptor[i]);}}while(!s.empty()&&s.back()==' ')s.pop_back();return s;};
 auto model=field(desc->VendorIdOffset)+" "+field(desc->ProductIdOffset),serial=field(desc->SerialNumberOffset);
 std::string shownModel,shownSerial=serial; // display only: the identity below keeps the raw strings
 for(char c:model)if(c!=' '||(!shownModel.empty()&&shownModel.back()!=' '))shownModel+=c;while(!shownModel.empty()&&shownModel.back()==' ')shownModel.pop_back();while(!shownSerial.empty()&&shownSerial.back()=='.')shownSerial.pop_back();
 d.model=wide(shownModel);d.serial=shownSerial.empty()?L"unavailable":wide(shownSerial);
 switch(desc->BusType){case BusTypeUsb:d.bus=L"USB";break;case BusTypeSata:d.bus=L"SATA";break;case BusTypeNvme:d.bus=L"NVMe";break;case BusTypeScsi:d.bus=L"SCSI";break;case BusTypeSas:d.bus=L"SAS";break;case BusTypeAta:d.bus=L"ATA";break;case BusTypeSd:d.bus=L"SD";break;case BusTypeMmc:d.bus=L"MMC";break;case BusTypeAtapi:d.bus=L"ATAPI";break;case BusType1394:d.bus=L"FireWire";break;case BusTypeRAID:d.bus=L"RAID";break;case BusTypeiScsi:d.bus=L"iSCSI";break;
  case BusTypeVirtual:d.bus=L"Virtual";break;case BusTypeFileBackedVirtual:d.bus=L"VHD";break;case BusTypeSpaces:d.bus=L"Storage Spaces";break;default:d.bus=L"Bus "+std::to_wstring(unsigned(desc->BusType));}
 // A serial plus model/bus is stable across disk-number changes. Device IDs
 // provide additional identity where the storage stack exposes them.
 std::string deviceId;query.PropertyId=StorageDeviceIdProperty;std::vector<BYTE> ids(65536);
 if(ctl(h,IOCTL_STORAGE_QUERY_PROPERTY,&query,sizeof(query),ids.data(),DWORD(ids.size()),got)&&got>=sizeof(STORAGE_DEVICE_ID_DESCRIPTOR)){
  auto id=reinterpret_cast<STORAGE_DEVICE_ID_DESCRIPTOR*>(ids.data());size_t off=FIELD_OFFSET(STORAGE_DEVICE_ID_DESCRIPTOR,Identifiers);
  for(DWORD i=0;i<id->NumberOfIdentifiers&&i<256;++i){diskclone::need(off+FIELD_OFFSET(STORAGE_IDENTIFIER,Identifier)<=got,"Invalid disk device identifier.");auto item=reinterpret_cast<STORAGE_IDENTIFIER*>(ids.data()+off);diskclone::need(item->IdentifierSize<=got-off-FIELD_OFFSET(STORAGE_IDENTIFIER,Identifier),"Truncated disk identifier.");if(item->Association==StorageIdAssocDevice&&item->IdentifierSize){deviceId+=std::to_string(unsigned(item->Type))+":";static const char hex[]="0123456789abcdef";for(unsigned j=0;j<item->IdentifierSize;++j){deviceId+=hex[item->Identifier[j]>>4];deviceId+=hex[item->Identifier[j]&15];}}if(!item->NextOffset)break;diskclone::need(item->NextOffset>=FIELD_OFFSET(STORAGE_IDENTIFIER,Identifier)+item->IdentifierSize&&item->NextOffset<=got-off,"Invalid disk identifier chain.");off+=item->NextOffset;}
 }
 if(!serial.empty()||!deviceId.empty()){d.state.identity=model+"|"+serial+"|"+std::to_string(unsigned(desc->BusType))+"|"+deviceId;image::Sha256 hash;hash.add(reinterpret_cast<const BYTE*>(d.state.identity.data()),DWORD(d.state.identity.size()));d.hardwareId=image::hex(hash.finish());}
 if(!layoutInfo)return d; // A destination being overwritten can temporarily have invalid partition metadata.
 std::vector<BYTE> layout(1024*1024);diskclone::need(ctl(h,IOCTL_DISK_GET_DRIVE_LAYOUT_EX,nullptr,0,layout.data(),DWORD(layout.size()),got)&&got>=FIELD_OFFSET(DRIVE_LAYOUT_INFORMATION_EX,PartitionEntry),"Partition layout unavailable.");auto l=reinterpret_cast<DRIVE_LAYOUT_INFORMATION_EX*>(layout.data());
 diskclone::need(l->PartitionCount<=(got-FIELD_OFFSET(DRIVE_LAYOUT_INFORMATION_EX,PartitionEntry))/sizeof(PARTITION_INFORMATION_EX),"Truncated partition layout.");d.state.layout=l->PartitionStyle==PARTITION_STYLE_GPT?"GPT":l->PartitionStyle==PARTITION_STYLE_MBR?"MBR":"RAW";
 std::ostringstream stamp;stamp<<d.state.layout<<":";for(DWORD i=0;i<l->PartitionCount;++i){auto&p=l->PartitionEntry[i];if(!p.PartitionLength.QuadPart)continue;stamp<<p.StartingOffset.QuadPart<<","<<p.PartitionLength.QuadPart<<","<<p.PartitionNumber<<";";d.parts.push_back({uint64_t(p.StartingOffset.QuadPart),uint64_t(p.PartitionLength.QuadPart),partKind(p),L"",L"",L"",0,p.PartitionNumber,p.PartitionStyle==PARTITION_STYLE_MBR&&p.Mbr.BootIndicator});d.partitions+=L"\r\n  Partition "+std::to_wstring(p.PartitionNumber)+L": offset "+std::to_wstring(p.StartingOffset.QuadPart)+L", bytes "+std::to_wstring(p.PartitionLength.QuadPart);}
 auto stampBytes=[&](const void*data,size_t size){auto bytes=static_cast<const BYTE*>(data);for(size_t i=0;i<size;++i)stamp<<unsigned(bytes[i])<<",";};
 if(l->PartitionStyle==PARTITION_STYLE_GPT)stampBytes(&l->Gpt.DiskId,sizeof(GUID));else if(l->PartitionStyle==PARTITION_STYLE_MBR)stamp<<l->Mbr.Signature<<":";
 for(DWORD i=0;i<l->PartitionCount;++i){auto&p=l->PartitionEntry[i];if(!p.PartitionLength.QuadPart)continue;if(p.PartitionStyle==PARTITION_STYLE_GPT){stampBytes(&p.Gpt.PartitionType,sizeof(GUID));stampBytes(&p.Gpt.PartitionId,sizeof(GUID));stamp<<p.Gpt.Attributes<<":";}else if(p.PartitionStyle==PARTITION_STYLE_MBR)stamp<<unsigned(p.Mbr.PartitionType)<<":"<<unsigned(p.Mbr.BootIndicator)<<":";}
 d.state.layoutIdentity=stamp.str();return d;
}
inline std::wstring sourceUnavailable(const Disk&d){std::wstring reason=d.issue;if(d.osKnown&&d.state.running){if(!reason.empty())reason+=L" ";reason+=L"Running Windows disk is blocked.";}if(!d.state.offline){if(!reason.empty())reason+=L" ";reason+=L"Online: tick Live to read a mounted disk, or take it offline first. This tool never changes disk state.";}if(!d.rawReadable){if(!reason.empty())reason+=L" ";reason+=L"Waymark cannot read this disk (Windows error "+std::to_wstring(d.rawReadError)+L"). Run Waymark as administrator.";}return reason;}
// Spec-sheet style summary shown under the selection and in reviews.
inline std::wstring describe(const Disk&d){
 std::wstring parts;for(auto&p:d.parts){if(!parts.empty())parts+=L", ";parts+=p.kind+L" "+image::sizeLabel(p.length);}
 auto why=sourceUnavailable(d);
 return L"Disk "+(d.state.number==MAXDWORD?L"?":std::to_wstring(d.state.number))+L"  |  "+d.model+L"  |  "+d.bus+L"  |  "+capacityLabel(d.state.bytes)+L"  |  "+wide(d.state.layout)+L"  |  "+(d.state.offline?L"Offline":L"Online")+(d.state.readOnly?L"  |  Read-only":L"")+(!d.osKnown?L"  |  Windows disk unknown":d.state.running?L"  |  Running Windows":L"")
  +L"\r\nPartitions:  "+(parts.empty()?L"none":parts)+L"\r\nMounted as:  "+(d.mounts.empty()?L"not mounted":d.mounts)+L"\r\nSerial:      "+d.serial+L"\r\nSectors:     "+std::to_wstring(d.state.logical)+L" bytes logical, "+std::to_wstring(d.state.physical)+L" physical  ("+std::to_wstring(d.state.bytes)+L" bytes total)"
  +L"\r\nHardware ID: "+(d.hardwareId.empty()?L"unavailable (clone blocked)":d.hardwareId);}
template<class Inspect> inline Disk discoverVisible(const std::wstring&path,const std::wstring&friendly,Inspect inspect){try{return inspect();}catch(const std::exception&e){DWORD error=GetLastError();Disk d;d.path=path;d.model=friendly.empty()?L"Unidentified hardware disk":friendly;d.serial=L"unavailable";d.osKnown=false;d.state.number=MAXDWORD;d.state.layout="unavailable";d.issue=L"Metadata unavailable: "+wide(e.what())+L" (Windows error "+std::to_wstring(error)+L").";return d;}}
inline std::vector<Disk> inventory(){
 const GUID diskInterface={0x53f56307,0xb6bf,0x11d0,{0x94,0xf2,0x00,0xa0,0xc9,0x1e,0xfb,0x8b}};
 HDEVINFO info=SetupDiGetClassDevsW(&diskInterface,nullptr,nullptr,DIGCF_PRESENT|DIGCF_DEVICEINTERFACE);diskclone::need(info!=INVALID_HANDLE_VALUE,"Cannot enumerate disk device interfaces.");
 struct Guard{HDEVINFO h;~Guard(){SetupDiDestroyDeviceInfoList(h);}}guard{info};std::vector<Disk> list;std::set<DWORD> seen;
 for(DWORD i=0;;++i){SP_DEVICE_INTERFACE_DATA iface{};iface.cbSize=sizeof(iface);if(!SetupDiEnumDeviceInterfaces(info,nullptr,&diskInterface,i,&iface)){diskclone::need(GetLastError()==ERROR_NO_MORE_ITEMS,"Disk enumeration failed.");break;}DWORD bytes=0;SetupDiGetDeviceInterfaceDetailW(info,&iface,nullptr,0,&bytes,nullptr);if(!bytes||bytes>65536)continue;std::vector<BYTE> data(bytes);auto detail=reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(data.data());detail->cbSize=sizeof(*detail);SP_DEVINFO_DATA device{};device.cbSize=sizeof(device);if(!SetupDiGetDeviceInterfaceDetailW(info,&iface,detail,bytes,nullptr,&device))continue;
  wchar_t friendly[1024]{};SetupDiGetDeviceRegistryPropertyW(info,&device,SPDRP_FRIENDLYNAME,nullptr,reinterpret_cast<BYTE*>(friendly),sizeof(friendly),nullptr);
  std::wstring path=detail->DevicePath;Handle probe(openInventoryReadOnly(path,CreateFileW));if(!probe.valid()&&noMediaError(GetLastError()))continue;STORAGE_DEVICE_NUMBER number{};DWORD numberBytes=0;const bool numberOk=probe.valid()&&ctl(probe.h,IOCTL_STORAGE_GET_DEVICE_NUMBER,nullptr,0,&number,sizeof(number),numberBytes);const bool numbered=numberOk&&numberBytes>=sizeof(number);if(probe.valid()&&!numberOk&&noMediaError(GetLastError()))continue;
  if(probe.valid()){std::vector<BYTE> media(65536);DWORD mediaBytes=0;if(!ctl(probe.h,IOCTL_DISK_GET_DRIVE_GEOMETRY_EX,nullptr,0,media.data(),DWORD(media.size()),mediaBytes)&&noMediaError(GetLastError()))continue;}
  if(numbered){if(!claimDisk(number,seen))continue;path=diskPath(number.DeviceNumber);}
  auto disk=discoverVisible(path,friendly,[&]{Handle h(openInventoryReadOnly(path,CreateFileW));diskclone::need(h.valid(),"Cannot open disk metadata handle.");return inspect(h.h,path,true,true);});if(numbered&&!disk.issue.empty())disk.state.number=number.DeviceNumber;
  Handle raw(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));disk.rawReadable=raw.valid();disk.rawReadError=raw.valid()?ERROR_SUCCESS:GetLastError();list.push_back(std::move(disk));
 }
 // Mount paths are supplementary review information; offline disks often have
 // none. Failure to enumerate them never substitutes for the OS-disk check.
 wchar_t volume[32768]{};HANDLE search=FindFirstVolumeW(volume,32768);if(search!=INVALID_HANDLE_VALUE){do{std::wstring path=volume;if(!path.empty()&&path.back()==L'\\')path.pop_back();Handle v(CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));std::vector<BYTE> data(65536);DWORD got=0;if(!v.valid()||!ctl(v.h,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,data.data(),DWORD(data.size()),got))continue;auto ext=reinterpret_cast<VOLUME_DISK_EXTENTS*>(data.data());if(got<FIELD_OFFSET(VOLUME_DISK_EXTENTS,Extents)||ext->NumberOfDiskExtents>(got-FIELD_OFFSET(VOLUME_DISK_EXTENTS,Extents))/sizeof(DISK_EXTENT))continue;wchar_t paths[32768]{};DWORD needed=0;if(!GetVolumePathNamesForVolumeNameW(volume,paths,32768,&needed))continue;// Label, file system, drive letter and usage for the partition this volume sits on.
 wchar_t label[MAX_PATH]{},fsName[MAX_PATH]{};bool named=GetVolumeInformationW(volume,label,MAX_PATH,nullptr,nullptr,nullptr,fsName,MAX_PATH)!=FALSE;ULARGE_INTEGER total{},free{};bool space=named&&GetDiskFreeSpaceExW(volume,nullptr,&total,&free)!=FALSE;
 for(auto&d:list)if(ext->NumberOfDiskExtents==1&&ext->Extents[0].DiskNumber==d.state.number)for(auto&part:d.parts)if(part.start==uint64_t(ext->Extents[0].StartingOffset.QuadPart)){if(named){part.label=label;part.fs=fsName;}if(space)part.used=total.QuadPart-free.QuadPart;for(auto p=paths;*p;p+=wcslen(p)+1)if(wcslen(p)==3&&p[1]==L':'){part.letter=std::wstring(p,2);break;}}
 for(auto&d:list)for(DWORD i=0;i<ext->NumberOfDiskExtents;++i)if(ext->Extents[i].DiskNumber==d.state.number){for(auto p=paths;*p;p+=wcslen(p)+1){if(!d.mounts.empty())d.mounts+=L", ";d.mounts+=p;}break;}}while(FindNextVolumeW(search,volume,32768));FindVolumeClose(search);}
 for(auto&d:list)d.health=drive_health::read(d.path,d.bus); // read-only; needs administrator
 return list;
}
struct Reviewed;
// Page-aligned I/O buffer reused across chunks; one per endpoint, used only by the clone worker thread.
struct Aligned {void*p=nullptr;size_t size=0;Aligned()=default;Aligned(const Aligned&)=delete;Aligned&operator=(const Aligned&)=delete;~Aligned(){if(p)VirtualFree(p,0,MEM_RELEASE);}void*get(size_t n){if(n>size){if(p)VirtualFree(p,0,MEM_RELEASE);p=VirtualAlloc(nullptr,n,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);size=p?n:0;}return p;}};
inline size_t transfer(HANDLE h,Aligned&buffer,uint64_t off,void*bytes,size_t n,bool writing){
 if(n>MAXDWORD)return 0;LARGE_INTEGER offset{};offset.QuadPart=off;if(!SetFilePointerEx(h,offset,nullptr,FILE_BEGIN))return 0;
 void*aligned=buffer.get(n);if(!aligned)return 0;DWORD got=0;if(writing)memcpy(aligned,bytes,n);BOOL ok=writing?WriteFile(h,aligned,DWORD(n),&got,nullptr):ReadFile(h,aligned,DWORD(n),&got,nullptr);if(ok&&!writing)memcpy(bytes,aligned,got);return ok?got:0;
}
inline diskclone::Endpoint endpoint(const std::shared_ptr<Handle>&h,const Disk&disk){auto written=std::make_shared<bool>(false);auto buffer=std::make_shared<Aligned>();return {[h,path=disk.path,written]{return inspect(h->h,path,!*written).state;},[h,buffer](uint64_t off,void*p,size_t n){return transfer(h->h,*buffer,off,p,n,false);},[h,written,buffer](uint64_t off,const void*p,size_t n){*written=true;return transfer(h->h,*buffer,off,const_cast<void*>(p),n,true);},[h]{return FlushFileBuffers(h->h)!=FALSE;}};}
}
#include "vss_live.hpp"
#include "target_lock.hpp"
namespace physical {
struct Reviewed {std::shared_ptr<Handle> source,target;Disk from,to;bool live=false,restore=false,grow=false,verifyBeforeWrite=false,rawMbr=false;std::vector<std::pair<uint64_t,uint64_t>> ranges; /* restore in place: only these partitions */int erase=0; /* 0 keep, 1 erase old partitions, 2 also write zeros */std::vector<live::Volume> volumes;std::vector<Part> imageParts;std::wstring image,expected,imageInfo;std::vector<std::wstring> writerRecords;};
inline std::vector<std::wstring> reviewWriter(const std::wstring& key){
 DWORD error=ERROR_SUCCESS;std::wstring note;
 auto writer=target_lock::Writer::acquire(key,note,error);
 if(!writer)throw image::Failure(live::narrow(note).c_str(),error);
 target_lock::WriterRecords records(key);
 error=records.read();
 if(error)throw image::Failure("WayDisk could not check this destination's interruption record. No destination bytes were written.",error);
 return std::move(records.files);
}
inline std::wstring interruptedWriterReview(const Reviewed& review){
 return review.writerRecords.empty()?L"":L"A previous WayDisk write to this destination was interrupted. The destination may be incomplete. Check the disk and the selected operation before continuing.";
}
// A .wimg carries its logical sector size. Raw MBR needs a sector size recorded with its digest.
// Raw GPT without a recorded size is validated by reading its GPT at the destination's sector size.
using ImageRead=std::function<size_t(uint64_t,void*,size_t)>;
inline diskclone::State imageState(HANDLE h,const std::wstring&path,uint32_t logical,uint64_t bytes,const ImageRead&read){
 FILE_STANDARD_INFO size{};FILE_BASIC_INFO basic{};diskclone::need(GetFileInformationByHandleEx(h,FileStandardInfo,&size,sizeof(size))&&GetFileInformationByHandleEx(h,FileBasicInfo,&basic,sizeof(basic))&&!size.Directory,"Cannot inspect the image file.");
 diskclone::State s;s.identity="image|"+live::narrow(path)+"|"+std::to_string(basic.LastWriteTime.QuadPart)+"|"+std::to_string(size.EndOfFile.QuadPart);s.number=MAXDWORD;s.bytes=bytes;s.logical=s.physical=logical;s.offline=true;s.running=false;s.readOnly=true;
 unsigned char mbr[512]{};diskclone::need(read(0,mbr,sizeof(mbr))==sizeof(mbr),"Cannot read the image's first sector.");s.layout=mbr[450]==0xee?"GPT":"MBR";s.layoutIdentity=s.layout;return s;}
inline diskclone::Endpoint imageEndpoint(const std::shared_ptr<Handle>&h,const std::wstring&path,uint32_t logical){
 ImageRead read;uint64_t bytes=0;
 std::function<bool(uint64_t,size_t)> unused;bool hashFree=false;
 if(auto r=wimg::open(h->h)){hashFree=r->header.version<3;read=[r](uint64_t off,void*p,size_t n){return r->read(off,p,n);};bytes=r->diskBytes();logical=r->header.sectorBytes;
  unused=[r](uint64_t off,size_t n){if(!n)return false;for(uint64_t c=off/wimg::ChunkBytes,last=(off+n-1)/wimg::ChunkBytes;c<=last;++c)if(!r->unusedChunk(c))return false;return true;};}
 else{auto buffer=std::make_shared<Aligned>();read=[h,buffer](uint64_t off,void*p,size_t n){return transfer(h->h,*buffer,off,p,n,false);};bytes=wimg::fileSize(h->h);}
 return {[h,path,logical,bytes,read]{return imageState(h->h,path,logical,bytes,read);},read,[](uint64_t,const void*,size_t){return size_t(0);},[]{return true;},unused,hashFree};}
// A live source only needs raw read access; online and running Windows are allowed.
inline std::wstring liveSourceUnavailable(const Disk&d){std::wstring reason=d.issue;if(!d.rawReadable){if(!reason.empty())reason+=L" ";reason+=L"Waymark cannot read this disk (Windows error "+std::to_wstring(d.rawReadError)+L"). Run Waymark as administrator.";}return reason;}
inline std::shared_ptr<Reviewed> review(const Disk&source,const Disk&target,bool liveSource=false){
 diskclone::need(source.issue.empty()&&target.issue.empty(),"Selected hardware metadata is unavailable. Inspect its discovery error and refresh.");
 auto r=std::make_shared<Reviewed>();r->writerRecords=reviewWriter(target.hardwareId);r->live=liveSource;r->source=std::make_shared<Handle>(CreateFileW(source.path.c_str(),GENERIC_READ,liveSource?FILE_SHARE_READ|FILE_SHARE_WRITE:FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));requireOpen(*r->source,"source disk");r->target=std::make_shared<Handle>(openTargetForReview(target.path,CreateFileW));requireOpen(*r->target,"destination disk");
 r->from=inspect(r->source->h,source.path);r->to=inspect(r->target->h,target.path);r->from.mounts=source.mounts;r->to.mounts=target.mounts;
 diskclone::need(diskclone::same(source.state,r->from.state)&&diskclone::same(target.state,r->to.state),"Hardware or disk state changed since selection. Refresh the inventory.");diskclone::eligible(r->from.state,r->to.state,liveSource);
 DWORD got=0;diskclone::need(ctl(r->target->h,IOCTL_DISK_IS_WRITABLE,nullptr,0,nullptr,0,got),"Destination media is not writable.");auto s=endpoint(r->source,r->from);diskclone::plan(s,r->from.state,r->to.state);if(liveSource)r->volumes=live::volumes(r->from.state.number,r->from.state.logical,s.read);return r;
}
// Partitions of an image, for the layout preview. Returns nothing when the first sectors are not MBR/GPT.
inline std::vector<Part> layoutParts(const ImageRead&read,uint32_t logical,uint64_t bytes){
 std::vector<Part> parts;std::vector<unsigned char> m(logical);if(logical<512||read(0,m.data(),logical)!=logical||m[510]!=0x55||m[511]!=0xaa)return parts;
 if(m[450]==0xee){std::vector<unsigned char> h(logical);if(read(logical,h.data(),logical)!=logical||memcmp(h.data(),"EFI PART",8))return parts;uint64_t at=diskclone::u64(h.data()+72);uint32_t count=diskclone::u32(h.data()+80),size=diskclone::u32(h.data()+84);if(size<128||size>4096||count>131072||uint64_t(count)*size>16*1024*1024||at>=bytes/logical||uint64_t(count)*size>bytes-at*logical)return parts;
  std::vector<unsigned char> t(size_t(count)*size);if(read(at*logical,t.data(),t.size())!=t.size())return parts;
  for(uint32_t i=0;i<count;++i){auto e=t.data()+size_t(i)*size;if(std::all_of(e,e+16,[](unsigned char c){return c==0;}))continue;PARTITION_INFORMATION_EX p{};p.PartitionStyle=PARTITION_STYLE_GPT;memcpy(&p.Gpt.PartitionType,e,16);uint64_t first=diskclone::u64(e+32),last=diskclone::u64(e+40);if(last<first||last>=bytes/logical)continue;Part part{first*logical,(last-first+1)*logical,partKind(p)};part.number=i+1;part.imageIdentity.assign(reinterpret_cast<const char*>(e),128);parts.push_back(std::move(part));}}
 else for(unsigned i=0;i<4;++i){auto e=m.data()+446+16*i;if(!e[4])continue;PARTITION_INFORMATION_EX p{};p.PartitionStyle=PARTITION_STYLE_MBR;p.Mbr.PartitionType=e[4];uint64_t first=diskclone::u32(e+8),count=diskclone::u32(e+12);if(!count||(first+count)*logical>bytes)continue;Part part{first*logical,count*logical,partKind(p)};part.number=i+1;part.active=e[0]==0x80;part.imageIdentity.assign(reinterpret_cast<const char*>(e),16);part.imageIdentity.append(reinterpret_cast<const char*>(m.data()+440),4);parts.push_back(std::move(part));}
 return parts;}
// Clone and restore reports: partitions that do not start on a 1 MiB boundary slow SSDs down (Windows aligns to 1 MiB).
inline std::wstring alignmentNote(const std::vector<Part>&parts){if(parts.empty())return L"";std::wstring off;for(size_t i=0;i<parts.size();++i)if(parts[i].start%(1ull<<20))off+=(off.empty()?L"":L", ")+std::to_wstring(i+1);
 return off.empty()?L" Alignment: all "+std::to_wstring(parts.size())+L" partitions start on 1 MB boundaries.":L" Alignment: partition "+off+L" does not start on a 1 MB boundary; on an SSD that can slow it down.";}
// Restore some partitions in place: each chosen image partition must sit at exactly the same start and size on the
// destination, whose partition table is then left as it is. Returns the byte ranges to copy, in disk order.
inline std::vector<std::pair<uint64_t,uint64_t>> inPlaceRanges(const std::vector<Part>&image,const std::vector<Part>&target,const std::vector<size_t>&chosen){
 diskclone::need(!chosen.empty(),"Tick at least one partition to restore.");std::vector<std::pair<uint64_t,uint64_t>> ranges;
 for(auto i:chosen){diskclone::need(i<image.size(),"The image's partition list changed. Choose the image again.");bool found=false;for(auto&t:target)found|=t.start==image[i].start&&t.length==image[i].length;
  diskclone::need(found,("Partition "+std::to_string(i+1)+" of the image is not at the same place and size on the destination. Restore the whole disk instead.").c_str());ranges.push_back({image[i].start,image[i].length});}
 std::sort(ranges.begin(),ranges.end());return ranges;}
// Grow: after a whole-disk restore, the last partition, when it holds data, is extended to the end of the usable space
// (1 MiB aligned, at least 16 MiB more). A recovery or other partition at the end is left as it is.
struct Growth {size_t index=SIZE_MAX;uint64_t bytes=0;};
inline Growth growLast(const std::vector<Part>&parts,uint64_t usableEnd){Growth g;size_t last=SIZE_MAX;for(size_t i=0;i<parts.size();++i)if(last==SIZE_MAX||parts[i].start>parts[last].start)last=i;
 if(last==SIZE_MAX||(parts[last].kind!=L"Data"&&parts[last].kind!=L"NTFS"))return g;const uint64_t end=parts[last].start+parts[last].length,newEnd=usableEnd/(1ull<<20)*(1ull<<20);
 if(newEnd<=end||newEnd-end<(16ull<<20))return g;g.index=last;g.bytes=newEnd-end;return g;}
// Grows the partition with Windows' IOCTL_DISK_GROW_PARTITION, then its NTFS file system with FSCTL_EXTEND_VOLUME once
// Windows has mounted it. Anything unexpected leaves the partition or file system at its restored size, and says so.
inline bool partitionSizeMatches(const DRIVE_LAYOUT_INFORMATION_EX& layout,DWORD bytes,DWORD number,uint64_t start,uint64_t size){
 constexpr auto header=offsetof(DRIVE_LAYOUT_INFORMATION_EX,PartitionEntry);
 if(bytes<header||layout.PartitionCount>(bytes-header)/sizeof(PARTITION_INFORMATION_EX))return false;
 for(DWORD i=0;i<layout.PartitionCount;++i){const auto& part=layout.PartitionEntry[i];
  if(part.PartitionNumber==number&&uint64_t(part.StartingOffset.QuadPart)==start&&uint64_t(part.PartitionLength.QuadPart)==size)return true;
 }
 return false;
}
template<class Enumerate=decltype(&target_lock::volumesOn),class Open=decltype(&CreateFileW),
         class Verify=decltype(&target_lock::currentExtentsMatch)>
inline Handle openGrowthVolume(DWORD disk,uint64_t start,uint64_t length,const std::wstring& expected,std::wstring& name,
 Enumerate enumerate=target_lock::volumesOn,Open open=CreateFileW,Verify verify=target_lock::currentExtentsMatch){
 std::vector<target_lock::Volume> volumes;
 if(!enumerate(disk,volumes,nullptr))return Handle(INVALID_HANDLE_VALUE);
 const target_lock::Volume* match=nullptr;
 for(const auto& volume:volumes){
  if(volume.extents.size()!=1)continue;
  const auto& extent=volume.extents.front();
  if(extent.DiskNumber!=disk||uint64_t(extent.StartingOffset.QuadPart)!=start||uint64_t(extent.ExtentLength.QuadPart)!=length)continue;
  if(match)return Handle(INVALID_HANDLE_VALUE);
  match=&volume;
 }
 if(!match||(!expected.empty()&&_wcsicmp(expected.c_str(),match->name.c_str())))return Handle(INVALID_HANDLE_VALUE);
 auto path=match->name;path.pop_back();
 HANDLE handle=open(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
 if(handle!=INVALID_HANDLE_VALUE&&!verify(handle,*match)){CloseHandle(handle);handle=INVALID_HANDLE_VALUE;}
 if(handle!=INVALID_HANDLE_VALUE)name=match->name;
 return Handle(handle);
}
template<class StillReviewed,class Open,class Filesystem,class Ioctl> inline std::wstring growLastPartition(HANDLE disk,DWORD number,uint64_t diskBytes,uint32_t sector,StillReviewed stillReviewed,Open open,Filesystem filesystem,Ioctl ioctl,bool* incomplete=nullptr){
 if(!stillReviewed())return L" WayDisk skipped Grow because the destination identity could not be confirmed.";
 std::vector<BYTE> buffer(64*1024);DWORD got=0;
 if(!ioctl(disk,IOCTL_DISK_GET_DRIVE_LAYOUT_EX,nullptr,0,buffer.data(),DWORD(buffer.size()),&got,nullptr))return L" The last partition was not grown: the new layout could not be read.";
 auto l=reinterpret_cast<DRIVE_LAYOUT_INFORMATION_EX*>(buffer.data());std::vector<Part> parts;std::vector<DWORD> numbers;
 constexpr auto header=offsetof(DRIVE_LAYOUT_INFORMATION_EX,PartitionEntry);
 if(got<header||got>buffer.size()||l->PartitionCount>(got-header)/sizeof(PARTITION_INFORMATION_EX))return L" The partition layout could not be verified for Grow.";
 for(DWORD i=0;i<l->PartitionCount;++i){auto&p=l->PartitionEntry[i];if(!p.PartitionLength.QuadPart||(p.PartitionStyle==PARTITION_STYLE_MBR&&!p.Mbr.PartitionType))continue;Part part;part.start=uint64_t(p.StartingOffset.QuadPart);part.length=uint64_t(p.PartitionLength.QuadPart);part.kind=partKind(p);parts.push_back(part);numbers.push_back(p.PartitionNumber);}
 const uint64_t usableEnd=l->PartitionStyle==PARTITION_STYLE_GPT?uint64_t(l->Gpt.StartingUsableOffset.QuadPart+l->Gpt.UsableLength.QuadPart):std::min<uint64_t>(diskBytes,(1ull<<32)*sector);
 const auto g=growLast(parts,usableEnd);
 if(g.index==SIZE_MAX)return L" The last partition was left at its size: it is not a data partition, or there is little free space after it.";
 const auto start=parts[g.index].start;
 std::wstring name;
 auto before=open(number,start,parts[g.index].length,L"",name);
 if(!before.valid()||filesystem(before.h)!=L"NTFS")return L" WayDisk skipped Grow because an exact NTFS volume could not be confirmed.";
 if(!stillReviewed())return L" WayDisk skipped Grow because the destination identity could not be confirmed.";
 DISK_GROW_PARTITION grow{};grow.PartitionNumber=numbers[g.index];grow.BytesToGrow.QuadPart=LONGLONG(g.bytes);
 if(incomplete)*incomplete=true;
 if(!ioctl(disk,IOCTL_DISK_GROW_PARTITION,&grow,sizeof(grow),nullptr,0,&got,nullptr))return L" The last partition could not be grown (Windows error "+std::to_wstring(GetLastError())+L"); it keeps its restored size.";
 ioctl(disk,IOCTL_DISK_UPDATE_PROPERTIES,nullptr,0,nullptr,0,&got,nullptr);
 const uint64_t length=parts[g.index].length+g.bytes;
 if(!ioctl(disk,IOCTL_DISK_GET_DRIVE_LAYOUT_EX,nullptr,0,buffer.data(),DWORD(buffer.size()),&got,nullptr)||got>buffer.size()||
    !partitionSizeMatches(*l,got,grow.PartitionNumber,start,length))return L" Windows accepted the partition growth, but WayDisk could not verify the new size. NTFS extension was skipped.";
 const auto grown=L" The last partition grew by "+image::sizeLabel(g.bytes)+L" to "+image::sizeLabel(length);
 for(int attempt=0;attempt<20;++attempt){
  std::wstring currentName;
  auto volume=open(number,start,length,name,currentName);
  if(!volume.valid()){Sleep(500);continue;}
  if(!stillReviewed())return grown+L". WayDisk skipped the NTFS extension because the destination identity could not be confirmed.";
  LONGLONG sectors=LONGLONG(length/sector);
   if(filesystem(volume.h)!=L"NTFS")return grown+L". WayDisk skipped the NTFS extension because the reopened volume is no longer confirmed to be NTFS.";
  if(!ioctl(volume.h,FSCTL_EXTEND_VOLUME,&sectors,sizeof(sectors),nullptr,0,&got,nullptr))
   return grown+L". NTFS extension failed (Windows error "+std::to_wstring(GetLastError())+L").";
  NTFS_VOLUME_DATA_BUFFER data{};
  if(!ioctl(volume.h,FSCTL_GET_NTFS_VOLUME_DATA,nullptr,0,&data,sizeof(data),&got,nullptr)||
     got<sizeof(data)||data.BytesPerSector!=sector||data.NumberSectors.QuadPart<=0)
   return grown+L". Windows accepted the NTFS extension, but WayDisk could not verify the new file-system size.";
  const auto observed=uint64_t(data.NumberSectors.QuadPart);
  // NTFS keeps its backup boot sector in the partition's last sector and does not count it.
  if(observed+1!=uint64_t(sectors))return grown+L". NTFS reported "+std::to_wstring(observed)+L" sectors after extension; the requested size was "+std::to_wstring(sectors)+L" sectors.";
  if(incomplete)*incomplete=false;
  return grown+L". NTFS size verified at "+image::sizeLabel(length)+L".";
 }
 return grown+L", but its volume did not appear; extend the volume in Disk Management.";
}
template<class StillReviewed> inline std::wstring growLastPartition(HANDLE disk,DWORD number,uint64_t diskBytes,uint32_t sector,StillReviewed stillReviewed,bool* incomplete=nullptr){
 const auto open=[](DWORD diskNumber,uint64_t start,uint64_t length,const std::wstring& expected,std::wstring& name){
  // The restored partition's volume arrives a moment after the layout refresh: the first lookup waits up to 10 s for it.
  for(int attempt=0;expected.empty()&&attempt<20&&!openGrowthVolume(diskNumber,start,length,expected,name).valid();++attempt)Sleep(500);
  return openGrowthVolume(diskNumber,start,length,expected,name);
 };
 return growLastPartition(disk,number,diskBytes,sector,stillReviewed,open,[](HANDLE volume){
  wchar_t fs[MAX_PATH]{};
  if(!GetVolumeInformationByHandleW(volume,nullptr,0,nullptr,nullptr,nullptr,fs,MAX_PATH))return std::wstring{};
  return !_wcsicmp(fs,L"NTFS")?std::wstring(L"NTFS"):std::wstring(fs);
 },DeviceIoControl,incomplete);
}
inline std::vector<std::pair<uint64_t,uint64_t>> inPlaceRanges(const std::vector<Part>&image,const std::vector<Part>&target,const std::vector<size_t>&chosen,const diskclone::State&from,const diskclone::State&to){
 auto ranges=inPlaceRanges(image,target,chosen);diskclone::restoreRangeBytes(ranges,from,to);return ranges;
}
inline bool sameImageSelection(const std::vector<Part>&shown,const std::vector<Part>&fresh,const std::vector<size_t>&chosen){
 if(shown.size()!=fresh.size())return false;
 for(auto i:chosen){
  if(i>=shown.size())return false;const auto&a=shown[i];const auto&b=fresh[i];
  if(a.number!=b.number||a.start!=b.start||a.length!=b.length||a.imageIdentity!=b.imageIdentity)return false;
 }
 return true;
}
inline std::vector<Part> reviewRestoreLayout(diskclone::Endpoint&s,const diskclone::State&from,const diskclone::State&to,bool inPlace){
 diskclone::plan(s,from,inPlace?from:to);
 return inPlace?layoutParts(s.read,from.logical,from.bytes):std::vector<Part>{};
}
inline bool rawMbrSectorMatches(DWORD recorded,DWORD destination){return recorded>=512&&recorded<=4096&&(recorded&(recorded-1))==0&&recorded==destination;}
inline std::shared_ptr<Reviewed> reviewRestore(const std::wstring&imagePath,const Disk&target,bool inPlace=false){
 diskclone::need(target.issue.empty(),"Selected hardware metadata is unavailable. Inspect its discovery error and refresh.");auto path=image::fullPath(imagePath);diskclone::need(image::normalFilePath(path),"Choose an ordinary image file to restore.");
 auto r=std::make_shared<Reviewed>();r->writerRecords=reviewWriter(target.hardwareId);r->restore=true;r->image=path;
 r->source=std::make_shared<Handle>(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr));requireOpen(*r->source,"source image");r->target=std::make_shared<Handle>(openTargetForReview(target.path,CreateFileW));requireOpen(*r->target,"destination disk");
 diskclone::need(GetFileType(r->source->h)==FILE_TYPE_DISK,"The image is not a regular file.");
 r->to=inspect(r->target->h,target.path);r->to.mounts=target.mounts;diskclone::need(diskclone::same(target.state,r->to.state),"Hardware or disk state changed since selection. Refresh the inventory.");
 const auto w=wimg::open(r->source->h);
 const auto raw=w?image::RawReference{}:image::readRawReference(path);
 if(w){r->imageInfo=image::describeWimg(*w);std::array<BYTE,32> sha{};memcpy(sha.data(),w->trailer.sha256,32);r->expected=image::hex(sha);diskclone::need(w->header.sectorBytes==r->to.state.logical,"The image was captured from a disk with a different sector size than the destination.");}
 else r->expected=raw.sha;
 auto s=imageEndpoint(r->source,path,(!w&&raw.sector)?raw.sector:r->to.state.logical);
 r->from.path=path;r->from.model=L"Image file";r->from.state=s.state();r->rawMbr=!w&&r->from.state.layout=="MBR";
 if(r->rawMbr)diskclone::need(rawMbrSectorMatches(raw.sector,r->to.state.logical),"Raw MBR restore requires a recorded logical sector size that matches the destination. Use the original WayDisk capture and its SHA-256 sidecar.");
 diskclone::eligible(r->from.state,r->to.state);
 DWORD got=0;diskclone::need(ctl(r->target->h,IOCTL_DISK_IS_WRITABLE,nullptr,0,nullptr,0,got),"Destination media is not writable.");r->imageParts=reviewRestoreLayout(s,r->from.state,r->to.state,inPlace);return r;
}
// Quick erase zeroes the first MiB of every old partition (boot sector / file-system signature) and the
// last MiB of the disk (backup GPT), so no old partition reappears; Write zeros covers the whole disk.
inline std::vector<std::pair<uint64_t,uint64_t>> eraseRanges(const Reviewed&r){const uint64_t end=r.to.state.bytes,mib=1ull<<20;std::vector<std::pair<uint64_t,uint64_t>> zero;
 if(r.erase==2)zero.push_back({0,end});else if(r.erase==1){for(auto&p:r.to.parts)zero.push_back({p.start,std::min<uint64_t>(end,p.start+mib)});zero.push_back({end>mib?end-mib:0,end});
  std::sort(zero.begin(),zero.end());std::vector<std::pair<uint64_t,uint64_t>> merged;for(auto&z:zero){if(!merged.empty()&&z.first<=merged.back().second)merged.back().second=std::max<uint64_t>(merged.back().second,z.second);else merged.push_back(z);}zero=merged;}
 return zero;}
inline constexpr unsigned RestoreSourceVerificationPhase=6;
// A smaller restore hashes only its copied prefix; validate the complete recorded image before any write.
inline bool sourceReferenceMatches(diskclone::Endpoint&s,uint64_t bytes,const std::wstring&expected,std::atomic<bool>&cancel,image::Progress&progress){progress.total=bytes;progress.done=0;progress.phase=RestoreSourceVerificationPhase;
 image::Sha256 hash;std::vector<BYTE> buffer(image::Chunk);const bool indexed=!s.hashFree&&bool(s.unused);
 for(uint64_t off=0;off<bytes;){if(cancel)throw image::Failure("Cancelled before restore.",ERROR_CANCELLED);DWORD n=DWORD(std::min<uint64_t>(buffer.size(),bytes-off));if(indexed&&s.unused(off,n)){off+=n;progress.done=off;continue;}if(s.read(off,buffer.data(),n)!=n)throw image::Failure("Cannot read the complete image before restore.",ERROR_READ_FAULT);image::addChunk(hash,indexed,off/image::Chunk,buffer.data(),n);off+=n;progress.done=off;}
 return !_wcsicmp(expected.c_str(),image::hex(hash.finish()).c_str());}
inline bool sameDestination(const diskclone::State& reviewed,const diskclone::State& pinned,const diskclone::State& current){
 return diskclone::same(reviewed,pinned)&&diskclone::same(reviewed,current);
}
inline bool stillReviewedDestination(const Reviewed& reviewed,bool layout=true){
 if(!reviewed.target||!reviewed.target->valid())return false;
 try{
  Handle current(CreateFileW(diskPath(reviewed.to.state.number).c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));
  if(!current.valid())return false;
  auto expected=reviewed.to.state;
  if(!layout){expected.layout.clear();expected.layoutIdentity.clear();}
  return sameDestination(expected,inspect(reviewed.target->h,reviewed.to.path,layout).state,inspect(current.h,reviewed.to.path,layout).state);
 }catch(const std::exception&){return false;}
}
template<class StillReviewed,class Inspect>
inline std::shared_ptr<Disk> observeDestinationLayout(const std::string& identity,StillReviewed stillReviewed,Inspect inspectLayout){
 try{
  if(!stillReviewed())return {};
  auto observed=inspectLayout();
  if(identity.empty()||observed.state.identity!=identity||!stillReviewed())return {};
  return std::make_shared<Disk>(std::move(observed));
 }catch(const std::exception&){return {};}
}
inline bool refreshDestination(const diskclone::Outcome& outcome,bool inPlace){return inPlace||outcome.success||!outcome.incomplete;}
struct NativeCloneOperations {
 diskclone::Endpoint source(const Reviewed& review) const{
  return review.restore?imageEndpoint(review.source,review.image,review.from.state.logical?review.from.state.logical:review.to.state.logical):endpoint(review.source,review.from);
 }
 diskclone::Endpoint destination(const Reviewed& review) const{return endpoint(review.target,review.to);}
 bool stillReviewed(const Reviewed& review,bool layout=true) const{return stillReviewedDestination(review,layout);}
 std::shared_ptr<target_lock::Held> lockDestination(const Reviewed& review,std::wstring& note,DWORD& error) const{
  return target_lock::lockDisk(review.to.state.number,[&]{return stillReviewed(review);},note,error);
 }
 void refresh(const Reviewed& review) const{
  DWORD got=0;DeviceIoControl(review.target->h,IOCTL_DISK_UPDATE_PROPERTIES,nullptr,0,nullptr,0,&got,nullptr);
 }
 std::wstring grow(const Reviewed& review,bool& incomplete) const{
  return growLastPartition(review.target->h,review.to.state.number,review.to.state.bytes,review.to.state.logical,[&]{return stillReviewed(review,false);},&incomplete);
 }
 Disk inspectLayout(const Reviewed& review) const{return inspect(review.target->h,review.to.path);}
};
template<class Operations=const NativeCloneOperations>
inline image::Result run(const std::shared_ptr<Reviewed>&r,std::atomic<bool>&cancel,image::Progress&progress,Operations& operations=NativeCloneOperations{}){image::Result result;
 const bool inPlace=!r->ranges.empty();
 const bool mandatoryHash=r->restore&&(inPlace||r->grow||r->rawMbr);
 if((mandatoryHash||r->verifyBeforeWrite)&&(!r->restore||r->expected.empty())){result.error=ERROR_INVALID_PARAMETER;result.message=L"This restore requires a recorded SHA-256. No destination bytes were written.";return result;}
 bool verifyingSource=r->restore&&!r->expected.empty()&&(mandatoryHash||r->verifyBeforeWrite||r->from.state.bytes>r->to.state.bytes);
 try{std::shared_ptr<live::Snapshot> snapshot; // declared first so the endpoints holding snapshot devices close before VSS releases the set
  auto s=operations.source(*r),d=operations.destination(*r);
  if(r->live){progress.phase=5;std::vector<diskclone::Frozen> frozen;try{diskclone::need(diskclone::same(r->from.state,s.state()),"The live source changed. Review again.");r->volumes=live::volumes(r->from.state.number,r->from.state.logical,s.read);snapshot=live::take(r->volumes,frozen,r->erase!=2?s.read:nullptr);}catch(const std::exception&e){result.error=ERROR_GEN_FAILURE;result.message=L"VSS snapshot failed before any write: "+wide(e.what());return result;}if(!frozen.empty())s.unused=[frozen](uint64_t off,size_t n){return diskclone::allFree(frozen,off,n);};s.read=diskclone::snapshotReads(s.read,std::move(frozen));}
  if(verifyingSource){
   if(!sourceReferenceMatches(s,r->from.state.bytes,r->expected,cancel,progress))throw image::Failure("The image does not match the SHA-256 recorded when it was created.",ERROR_CRC);
   if(cancel)throw image::Failure("Cancelled before restore.",ERROR_CANCELLED);
   verifyingSource=false;
  }
  std::wstring busy,growNote;
  auto writer=target_lock::Writer::acquire(r->to.hardwareId,busy,result.error);
  if(!writer){result.message=busy;return result;}
  target_lock::WriterRecords records(r->to.hardwareId);
  if((result.error=records.read())!=ERROR_SUCCESS){result.message=L"WayDisk could not check this destination's interruption record. No destination bytes were written.";return result;}
  if(records.files!=r->writerRecords){
   result.error=ERROR_ABANDONED_WAIT_0;
   result.message=L"The destination's interruption record changed after your review. A previous write may have left the disk incomplete. Review the destination again. No destination bytes were written.";
   return result;
  }
  if(!operations.stillReviewed(*r)){result.error=ERROR_DEVICE_NOT_CONNECTED;result.message=L"Destination identity changed or could not be confirmed. Review the disk again. No destination bytes were written.";return result;}
  auto targetLocks=operations.lockDestination(*r,busy,result.error);if(!targetLocks){result.message=busy;return result;}
  if((result.error=records.begin())!=ERROR_SUCCESS){result.message=L"WayDisk could not save this destination's in-progress record. No destination bytes were written.";return result;}
  auto report=[&](uint64_t n,uint64_t total,unsigned phase){progress.done=n;progress.total=total;progress.phase=phase;};
  auto out=inPlace?diskclone::restoreRanges<image::Sha256>(s,d,r->from.state,r->to.state,cancel,report,r->ranges):diskclone::clone<image::Sha256>(s,d,r->from.state,r->to.state,cancel,report,r->live,eraseRanges(*r),(r->restore||r->live)&&r->erase!=2);result.success=out.success;result.cancelled=out.cancelled;result.incomplete=out.incomplete;result.bytes=out.bytes;result.message=out.message;result.sha256=out.sha256;result.error=out.success?0:out.cancelled?ERROR_CANCELLED:ERROR_INVALID_DATA;
  if(out.success&&r->restore&&!inPlace&&!r->expected.empty()&&!out.trimmed&&_wcsicmp(r->expected.c_str(),out.sha256.c_str())){
   out.success=false;out.incomplete=true;result.success=false;result.incomplete=true;result.error=ERROR_CRC;
   result.message=L"The image does not match the SHA-256 recorded when it was created. The destination is INCOMPLETE and must not be used.";
  }
  targetLocks.reset();
  if(refreshDestination(out,inPlace))operations.refresh(*r);
  else result.message+=L" WayDisk did not refresh the disk layout. Keep the destination disconnected until you can repeat the operation.";
  bool growIncomplete=false;
  if(out.success&&r->grow&&!inPlace)growNote=operations.grow(*r,growIncomplete);
  result.destinationLayout=observeDestinationLayout(r->to.state.identity,
   [&]{return operations.stillReviewed(*r,false);},[&]{return operations.inspectLayout(*r);});
  if(out.success&&r->restore&&!inPlace)result.message=std::wstring(L"Restore completed: every byte written was read back from the destination and matches the image (SHA-256). ")+(r->grow?L"":L"Partition sizes are unchanged. ")+L"This is not a boot test."+diskclone::skippedNote(out);
  if(out.success&&!inPlace)result.message+=alignmentNote(layoutParts(s.read,r->to.state.logical,r->from.state.bytes));
  result.message+=growNote;if(out.success&&r->live)result.message+=live::exclusionNote(r->volumes);
  if(out.success&&r->erase==2&&out.erased)result.message+=L" The rest of the destination ("+image::sizeLabel(out.erased)+L") was overwritten with zeros and read back.";
  if(out.success&&r->erase==1)result.message+=out.erased?L" The destination's old partitions beyond the copied data were removed and checked.":L" The copied data replaced the destination's whole partition area.";
  if(out.success&&out.trimmed)result.message+=L" The destination is smaller than the source: only its first "+std::to_wstring(out.bytes)+L" bytes were copied; the source's trailing unallocated space was left out.";
  if(growIncomplete)result.message+=L" WayDisk kept the in-progress record because Grow could not be verified. Review the destination again before the next write.";
  if(!out.incomplete&&!growIncomplete){
   const DWORD cleanup=records.clear(out.success);
   if(cleanup)result.message+=L" WayDisk could not clear the in-progress record (Windows error "+std::to_wstring(cleanup)+L"). Review the destination again before the next write.";
  }
 }catch(const image::Failure&e){result.error=e.code;result.cancelled=e.code==ERROR_CANCELLED;result.message=wide(e.what());if(verifyingSource)result.message+=L" No destination bytes were written.";}
 catch(const std::exception&e){result.error=ERROR_GEN_FAILURE;result.message=verifyingSource?L"Could not verify the source image: "+wide(e.what())+L" No destination bytes were written.":L"Physical clone/restore worker failed. The destination may be INCOMPLETE; no rollback is available.";}
 return result;}
}
