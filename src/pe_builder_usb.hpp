#pragma once
// Waymark PE Builder: write the staged media to a USB stick. USB disks only; never the Windows disk or a disk that holds
// the builder, the chosen Windows media or the work folder. The technician confirms the exact disk; it is checked again
// right before diskpart erases it. One FAT32 partition (up to 32 GB, MBR, active) boots UEFI and BIOS.
#include "pe_builder_iso.hpp"
#include <winioctl.h>
#include <malloc.h>
#include <memory>

namespace peb {
struct Stick {DWORD number=0;std::wstring model,serial;ULONGLONG bytes=0;bool usb=false;};
inline std::wstring sizeText(ULONGLONG bytes){wchar_t t[32];swprintf_s(t,L"%.1f GB",double(bytes)/1e9);return t;}
inline std::wstring describe(const Stick& s){return (s.model.empty()?std::wstring(L"USB disk"):s.model)+L" ("+sizeText(s.bytes)+L", disk "+std::to_wstring(s.number)+L")";}
inline bool sameStick(const Stick& a,const Stick& b){return a.number==b.number&&a.model==b.model&&a.serial==b.serial&&a.bytes==b.bytes&&a.usb==b.usb;}
inline constexpr ULONGLONG fat32Limit=32000ull*1000*1000,minimumStick=4000ull*1000*1000;
// Empty when the stick may be erased.
inline std::wstring refusal(const Stick& s,const std::vector<DWORD>& busy){
 if(!s.usb)return L"Only USB disks can be used.";
 if(std::find(busy.begin(),busy.end(),s.number)!=busy.end())return L"This disk holds Windows, the PE Builder, the Windows media or the work folder.";
 if(s.bytes<minimumStick)return L"The stick is smaller than 4 GB.";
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
inline std::vector<Stick> listDisks(){
 std::vector<Stick> out;
 for(DWORD n=0;n<64;++n){
  secure_launch::Handle h(CreateFileW((L"\\\\.\\PhysicalDrive"+std::to_wstring(n)).c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));if(!h)continue;
  STORAGE_PROPERTY_QUERY query{};query.PropertyId=StorageDeviceProperty;query.QueryType=PropertyStandardQuery;std::vector<BYTE> d(4096);DWORD got=0;
  if(!DeviceIoControl(h.value,IOCTL_STORAGE_QUERY_PROPERTY,&query,sizeof(query),d.data(),DWORD(d.size()),&got,nullptr)||got<sizeof(STORAGE_DEVICE_DESCRIPTOR))continue;
  auto desc=reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(d.data());
  auto field=[&](DWORD off){std::wstring s;for(DWORD i=off;off&&i<got&&d[i];++i)if(d[i]>=32&&d[i]<127)s+=wchar_t(d[i]);while(!s.empty()&&s.back()==L' ')s.pop_back();while(!s.empty()&&s.front()==L' ')s.erase(0,1);return s;};
  Stick s;s.number=n;s.usb=desc->BusType==BusTypeUsb;s.serial=field(desc->SerialNumberOffset);
  const auto vendor=field(desc->VendorIdOffset),product=field(desc->ProductIdOffset);s.model=vendor.empty()?product:product.empty()?vendor:vendor+L" "+product;
  GET_LENGTH_INFORMATION length{};if(DeviceIoControl(h.value,IOCTL_DISK_GET_LENGTH_INFO,nullptr,0,&length,sizeof(length),&got,nullptr))s.bytes=ULONGLONG(length.Length.QuadPart);
  if(s.bytes)out.push_back(s);}
 return out;}
// Windows, the builder's own disk, the Windows media and the work folder are never offered.
inline std::vector<DWORD> busyDisks(const std::vector<fs::path>& paths){
 std::vector<DWORD> busy;for(auto& p:paths)for(DWORD n:disksOf(p))busy.push_back(n);return busy;}

struct UsbPlatform {
 std::function<std::vector<Stick>()> list=listDisks;
 std::function<std::vector<DWORD>()> busy;
 Run run=runProcess;
 std::function<fs::path(DWORD)> volume; // root of the new FAT32 volume, e.g. \\?\Volume{...}\ ; empty if none
 std::function<void(const fs::path&)> flush; // write cached data to the stick before the read-back
 std::function<void(DWORD)> sleep=[](DWORD ms){Sleep(ms);};
};
inline fs::path volumeOnDisk(DWORD disk){
 wchar_t name[MAX_PATH]{};HANDLE search=FindFirstVolumeW(name,MAX_PATH);fs::path found;if(search==INVALID_HANDLE_VALUE)return found;
 do{const std::wstring root=name;if(disksOf(root)==std::vector<DWORD>{disk}){found=root;break;}}while(FindNextVolumeW(search,name,MAX_PATH));
 FindVolumeClose(search);return found;}
inline void flushVolume(const fs::path& root){
 auto path=root.wstring();if(!path.empty()&&path.back()==L'\\')path.pop_back();
 secure_launch::Handle v(CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));if(v)FlushFileBuffers(v.value);}
// Reads past the file cache (FILE_FLAG_NO_BUFFERING), so the check sees what is on the stick even while Explorer holds it open.
inline std::string uncachedSha256(const fs::path& p){
 secure_launch::Handle h(CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_NO_BUFFERING|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));if(!h)return {};
 constexpr DWORD chunk=1<<20;std::unique_ptr<BYTE,decltype(&_aligned_free)> buffer(static_cast<BYTE*>(_aligned_malloc(chunk,4096)),&_aligned_free);if(!buffer)return {};
 BCRYPT_ALG_HANDLE algorithm{};BCRYPT_HASH_HANDLE hash{};BYTE digest[32];
 bool ok=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0&&BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
 for(DWORD got=chunk;ok&&got==chunk;)ok=ReadFile(h.value,buffer.get(),chunk,&got,nullptr)&&BCryptHashData(hash,buffer.get(),got,0)>=0;
 ok=ok&&BCryptFinishHash(hash,digest,sizeof(digest),0)>=0;if(hash)BCryptDestroyHash(hash);if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);
 if(!ok)return {};std::string out;for(BYTE b:digest){out+="0123456789abcdef"[b>>4];out+="0123456789abcdef"[b&15];}return out;}
inline UsbPlatform realUsb(std::vector<fs::path> keep){UsbPlatform p;p.busy=[keep]{auto b=busyDisks(keep);for(DWORD n:disksOf(windowsFolder()))b.push_back(n);return b;};p.volume=volumeOnDisk;p.flush=flushVolume;return p;}

inline std::string diskpartScript(DWORD disk,ULONGLONG bytes){
 const ULONGLONG megabytes=std::min(bytes,fat32Limit)/(1024*1024)-8;
 return "select disk "+std::to_string(disk)+"\r\nclean\r\nconvert mbr\r\ncreate partition primary size="+std::to_string(megabytes)+
  "\r\nformat fs=fat32 quick label=WAYMARKPE\r\nactive\r\nassign\r\nexit\r\n";}
struct Staged {fs::path relative;ULONGLONG bytes=0;};
inline std::vector<Staged> stagedFiles(const fs::path& media){
 std::vector<Staged> files;std::error_code ec;
 for(fs::recursive_directory_iterator it(media,ec),end;!ec&&it!=end;it.increment(ec))if(isFile(it->path()))files.push_back({fs::relative(it->path(),media,ec),fs::file_size(it->path(),ec)});
 return files;}

// Called after servicing: media is the staged tree with sources\boot.wim. logs receives the diskpart script and output.
inline Outcome writeUsb(const fs::path& media,const Stick& chosen,const fs::path& logs,const UsbPlatform& p,const std::atomic<bool>& cancel,const Report& report,const std::function<void(int)>& permille={}){
 Outcome o;bool erased=false;const auto log=logs/L"build.log";
 try{
  const auto files=stagedFiles(media);ULONGLONG total=0;for(auto& f:files){total+=f.bytes;
   if(f.bytes>=(4ull<<30))throw Stop{L"The image is larger than 4 GB, which a FAT32 stick cannot hold. Save an ISO instead."};}
  if(total+(64ull<<20)>std::min(chosen.bytes,fat32Limit))throw Stop{L"The stick is too small for this image ("+sizeText(total)+L")."};
  if(cancel)throw Stop{L"The build was cancelled. The stick was not touched.",true};
  report(Write,L"Checking the stick again");
  const auto now=p.list();const auto match=std::find_if(now.begin(),now.end(),[&](const Stick& s){return s.number==chosen.number;});
  if(match==now.end()||!sameStick(*match,chosen))throw Stop{L"The selected stick was unplugged or replaced. Nothing was erased. Choose the stick again."};
  if(const auto why=refusal(*match,p.busy());!why.empty())throw Stop{why+L" Nothing was erased."};
  report(Write,L"Erasing and formatting the stick");
  const auto script=logs/L"diskpart.txt";if(!writeBytes(script,diskpartScript(chosen.number,chosen.bytes)))throw Stop{L"Could not write the diskpart script."};
  // shortcut: diskpart selects by number; the identity check runs just before it, a swap within that moment is not caught.
  const auto command=quoted(windowsFolder()/L"System32"/L"diskpart.exe")+L" /s "+quoted(script);
  erased=true;std::string out;const DWORD code=p.run(command,out);appendLog(log,narrow(command)+"\r\n"+out+"exit code "+std::to_string(code));
  if(code)throw Stop{L"diskpart could not prepare the stick (exit code "+std::to_wstring(code)+L")."};
  fs::path root;for(int i=0;i<20&&(root=p.volume(chosen.number)).empty();++i)p.sleep(500);
  if(root.empty())throw Stop{L"Windows did not mount the new partition on the stick."};
  report(Write,L"Copying files to the stick");ULONGLONG done=0;
  for(auto& f:files){
   if(cancel)throw Stop{L"The build was cancelled.",true};
   const auto to=root/f.relative;std::error_code ec;fs::create_directories(to.parent_path(),ec);
   if(!CopyFileW((media/f.relative).c_str(),to.c_str(),FALSE))throw Stop{L"Copying "+f.relative.wstring()+L" to the stick failed (Windows error "+std::to_wstring(GetLastError())+L")."};
   done+=f.bytes;if(permille&&total)permille(int(done*1000/total));}
  report(Verify,L"Reading the stick back");if(p.flush)p.flush(root);
  for(auto& f:files){if(cancel)throw Stop{L"The build was cancelled.",true};
   if(const auto want=fileSha256(media/f.relative);want.empty()||uncachedSha256(root/f.relative)!=want)throw Stop{L"The stick does not read back correctly ("+f.relative.wstring()+L"). Try another stick."};}
  o.ok=true;
 }catch(const Stop& s){o.error=s.message;o.cancelled=s.cancelled;}
 if(!o.ok&&erased)o.error+=L"\n\nThe stick is incomplete and will not boot. Build again to rewrite it.";
 return o;}
}
