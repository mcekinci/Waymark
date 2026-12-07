// Independently implemented raw-byte image copy and offline, read-only capture.
// No Lazesoft source, algorithms or image formats are used.
// Separate reviewed offline physical-clone mode is implemented by disk_clone_engine.hpp.
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <winternl.h>
#include <winioctl.h>
#include <bcrypt.h>
#include <commdlg.h>
#include <commctrl.h>
#include <filesystem>
#include <string>
#include <vector>
#include <array>
#include <functional>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <memory>
#include <stdexcept>
#include <algorithm>
#include <sstream>
#include <iomanip>
#pragma comment(lib,"bcrypt.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"comdlg32.lib")
#pragma comment(lib,"comctl32.lib")
#include "wimg_format.hpp"
namespace physical {struct Disk;}
namespace image {
namespace fs=std::filesystem;
constexpr DWORD Chunk=4*1024*1024; // 4 MiB per request: far fewer round trips to USB sticks and SSDs than 1 MiB
static_assert(Chunk==wimg::ChunkBytes,"capture skips free image chunks one request at a time");
struct Handle {
 HANDLE h=INVALID_HANDLE_VALUE;
 explicit Handle(HANDLE value=INVALID_HANDLE_VALUE):h(value){}
 ~Handle(){close();}
 Handle(const Handle&)=delete;Handle&operator=(const Handle&)=delete;
 void close(){if(h!=INVALID_HANDLE_VALUE){CloseHandle(h);h=INVALID_HANDLE_VALUE;}}
 bool valid()const{return h!=INVALID_HANDLE_VALUE;}
};
struct Failure:std::runtime_error {DWORD code;explicit Failure(const char*m,DWORD c=ERROR_INVALID_DATA):std::runtime_error(m),code(c){}};
static void require(bool condition,const char*message){if(!condition)throw Failure(message,GetLastError());}
static std::wstring fullPath(const std::wstring& value){
 if(value.empty())throw Failure("Choose a path.");DWORD n=GetFullPathNameW(value.c_str(),0,nullptr,nullptr);if(!n||n>32767)throw Failure("Invalid path.");std::wstring result(n,L'\0');DWORD len=GetFullPathNameW(value.c_str(),n,result.data(),nullptr);if(!len||len>=n)throw Failure("Invalid path.");result.resize(len);return result;
}
static bool physicalPath(const std::wstring&s,DWORD*number=nullptr){
 const std::wstring prefix=L"\\\\.\\PhysicalDrive";if(s.size()<=prefix.size()||_wcsnicmp(s.c_str(),prefix.c_str(),prefix.size()))return false;
 unsigned n=0;for(size_t i=prefix.size();i<s.size();++i){if(s[i]<L'0'||s[i]>L'9'||n>999)return false;n=n*10+(s[i]-L'0');}if(number)*number=n;return true;
}
static bool normalFilePath(const std::wstring&p){
 if(p.size()<3||p.rfind(L"\\\\.\\",0)==0||p.rfind(L"\\\\?\\",0)==0||p.rfind(L"\\??\\",0)==0)return false;
 bool drive=p.size()>3&&iswalpha(p[0])&&p[1]==L':'&&p[2]==L'\\';bool unc=p.rfind(L"\\\\",0)==0;if(!drive&&!unc)return false;
 for(size_t i=drive?2:0;i<p.size();++i)if(p[i]==L':'||p[i]==L'"'||p[i]==L'*'||p[i]==L'?'||p[i]==L'<'||p[i]==L'>'||p[i]==L'|'||p[i]<32)return false;
 if(p.back()==L'\\'||p.back()==L'.'||p.back()==L' ')return false;
 for(auto&component:fs::path(p)){auto name=component.wstring();size_t dot=name.find(L'.');if(dot!=std::wstring::npos)name.resize(dot);std::transform(name.begin(),name.end(),name.begin(),towupper);if(name==L"CON"||name==L"NUL"||name==L"PRN"||name==L"AUX"||(name.size()==4&&(name.rfind(L"COM",0)==0||name.rfind(L"LPT",0)==0)&&name[3]>=L'1'&&name[3]<=L'9'))return false;}return true;
}
static bool offline(HANDLE h){GET_DISK_ATTRIBUTES a{};a.Version=sizeof(a);DWORD got=0;return DeviceIoControl(h,IOCTL_DISK_GET_DISK_ATTRIBUTES,nullptr,0,&a,sizeof(a),&got,nullptr)&&got>=sizeof(a)&&(a.Attributes&DISK_ATTRIBUTE_OFFLINE);}
static ULONGLONG diskLength(HANDLE h){GET_LENGTH_INFORMATION l{};DWORD got=0;require(DeviceIoControl(h,IOCTL_DISK_GET_LENGTH_INFO,nullptr,0,&l,sizeof(l),&got,nullptr)&&l.Length.QuadPart>0,"Cannot determine physical disk capacity.");return static_cast<ULONGLONG>(l.Length.QuadPart);}
static bool destinationOnSource(const fs::path&directory,DWORD sourceDisk){
 wchar_t mount[32768]{},volume[32768]{};require(GetVolumePathNameW(directory.c_str(),mount,32768)!=FALSE,"Capture requires a local destination volume.");require(GetVolumeNameForVolumeMountPointW(mount,volume,32768)!=FALSE,"Cannot identify destination volume.");std::wstring v=volume;if(!v.empty()&&v.back()==L'\\')v.pop_back();Handle volumeHandle(CreateFileW(v.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr));require(volumeHandle.valid(),"Cannot inspect destination volume.");std::vector<BYTE>buffer(65536);DWORD got=0;require(DeviceIoControl(volumeHandle.h,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,buffer.data(),(DWORD)buffer.size(),&got,nullptr)!=FALSE,"Cannot establish that destination is on a separate physical disk.");auto ext=reinterpret_cast<VOLUME_DISK_EXTENTS*>(buffer.data());require(got>=FIELD_OFFSET(VOLUME_DISK_EXTENTS,Extents)&&ext->NumberOfDiskExtents<=((got-FIELD_OFFSET(VOLUME_DISK_EXTENTS,Extents))/sizeof(DISK_EXTENT)),"Invalid destination volume extent data.");require(ext->NumberOfDiskExtents>0,"Destination volume has no inspectable disk extents.");for(DWORD i=0;i<ext->NumberOfDiskExtents;++i)if(ext->Extents[i].DiskNumber==sourceDisk)return true;
 return false;
}
static void separateDestinationVolume(const fs::path&directory,DWORD sourceDisk){
 if(destinationOnSource(directory,sourceDisk))throw Failure("Destination must be on a different physical disk.");
}
class Sha256 {
 BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;std::vector<BYTE>context;
public:
 Sha256(){ULONG n=0,got=0;if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)throw Failure("SHA-256 provider unavailable.");if(BCryptGetProperty(algorithm,BCRYPT_OBJECT_LENGTH,reinterpret_cast<BYTE*>(&n),sizeof(n),&got,0)<0){BCryptCloseAlgorithmProvider(algorithm,0);algorithm=nullptr;throw Failure("SHA-256 context unavailable.");}context.resize(n);if(BCryptCreateHash(algorithm,&hash,context.data(),n,nullptr,0,0)<0){BCryptCloseAlgorithmProvider(algorithm,0);algorithm=nullptr;throw Failure("SHA-256 initialization failed.");}}
 ~Sha256(){if(hash)BCryptDestroyHash(hash);if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);}
 Sha256(const Sha256&)=delete;Sha256&operator=(const Sha256&)=delete;
 void add(const BYTE*p,DWORD n){if(BCryptHashData(hash,const_cast<BYTE*>(p),n,0)<0)throw Failure("SHA-256 update failed.");}
 std::array<BYTE,32> finish(){std::array<BYTE,32>r{};if(BCryptFinishHash(hash,r.data(),(ULONG)r.size(),0)<0)throw Failure("SHA-256 finalization failed.");return r;}
};
// Version 3 images hash each used chunk as its 8-byte little-endian chunk number then its bytes, so the SHA-256 also covers where data sits.
static void addChunk(Sha256&h,bool indexed,uint64_t i,const BYTE*p,DWORD n){if(indexed){BYTE b[8];for(int k=0;k<8;++k)b[k]=BYTE(i>>(8*k));h.add(b,8);}h.add(p,n);}
static std::wstring hex(const std::array<BYTE,32>&hash){std::wostringstream out;out<<std::hex<<std::setfill(L'0');for(auto c:hash)out<<std::setw(2)<<unsigned(c);return out.str();}
// Positional reads through a FILE_FLAG_NO_BUFFERING handle: offset and length are widened to 4096-byte blocks in a pooled
// page-aligned buffer and copied out; a read that ends at end of file counts when it covers the bytes asked for. Thread-safe.
static std::function<bool(uint64_t,void*,size_t)> directReader(HANDLE h){static constexpr size_t Block=4096,Window=Chunk+2*Block;
 struct Pool {std::mutex m;std::vector<BYTE*> free;~Pool(){for(auto p:free)VirtualFree(p,0,MEM_RELEASE);}};auto pool=std::make_shared<Pool>();
 return [h,pool](uint64_t off,void*out,size_t n){BYTE*b=nullptr;{std::lock_guard<std::mutex> l(pool->m);if(!pool->free.empty()){b=pool->free.back();pool->free.pop_back();}}
  if(!b&&!(b=static_cast<BYTE*>(VirtualAlloc(nullptr,Window,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE))))return false;
  auto o=static_cast<BYTE*>(out);DWORD error=ERROR_SUCCESS;
  while(n){const uint64_t start=off&~uint64_t(Block-1);const size_t skip=size_t(off-start),take=(std::min)(n,Window-skip);OVERLAPPED at{};at.Offset=DWORD(start);at.OffsetHigh=DWORD(start>>32);DWORD got=0;
   if(!ReadFile(h,b,DWORD((skip+take+Block-1)&~(Block-1)),&got,&at)){error=GetLastError();if(!error)error=ERROR_READ_FAULT;break;}
   if(got<skip+take){error=ERROR_HANDLE_EOF;break;}
   memcpy(o,b+skip,take);o+=take;n-=take;off+=take;}
  {std::lock_guard<std::mutex> l(pool->m);pool->free.push_back(b);}
  if(error)SetLastError(error);return error==ERROR_SUCCESS;};}
static HANDLE reopenUncached(HANDLE h){return ReOpenFile(h,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,FILE_FLAG_NO_BUFFERING|FILE_FLAG_SEQUENTIAL_SCAN);}
// Both handles address the same file. Keep them open until the parallel reads finish.
static std::function<bool(uint64_t,void*,size_t)> driveReader(HANDLE h,Handle&direct,std::atomic<bool>&fromDrive,const std::function<HANDLE(HANDLE)>&reopen=reopenUncached){
 auto buffered=wimg::fileReader(h);
 fromDrive=false;direct.h=reopen(h);if(!direct.valid())return buffered;
 auto uncached=directReader(direct.h);BYTE probe[8];
 if(!uncached(0,probe,size_t(std::min<uint64_t>(8,wimg::fileSize(h))))){direct.close();return buffered;}
 fromDrive=true;
 return [uncached=std::move(uncached),buffered=std::move(buffered),&fromDrive](uint64_t offset,void* data,size_t size){
  if(fromDrive){
   if(uncached(offset,data,size))return true;
   const DWORD error=GetLastError();
   if(error!=ERROR_INVALID_PARAMETER&&error!=ERROR_NOT_SUPPORTED&&error!=ERROR_INVALID_FUNCTION)return false;
   fromDrive=false;
  }
  return buffered(offset,data,size);
 };
}
static std::wstring readNote(bool fromDrive){return fromDrive?L" It was read from the drive, not from Windows' file cache.":L" Verification read data through Windows' file cache because direct reads were unavailable.";}
struct Progress {std::atomic<ULONGLONG>done{0},total{0},read{0}; /* read: bytes actually read from the device when free space is skipped (live capture) */std::atomic<unsigned>phase{0};};
struct Hooks {
 HANDLE reviewedSource=INVALID_HANDLE_VALUE;
 std::function<BOOL(HANDLE,void*,DWORD,DWORD*)>read=[](HANDLE h,void*b,DWORD n,DWORD*got){return ReadFile(h,b,n,got,nullptr);};
 std::function<BOOL(HANDLE,const void*,DWORD,DWORD*)>write=[](HANDLE h,const void*b,DWORD n,DWORD*got){return WriteFile(h,b,n,got,nullptr);};
 std::function<bool(uint64_t,uint64_t)> unused; // capture: this disk range is free file-system space (intelligent live capture)
 // Resumable capture (.wimg): the partial image (<image>.waymark-partial) and a journal of its finished chunks
 // (<image>.waymark-journal) keep fixed names and stay after a failure. resume: continue them when the journal matches this
 // source; the part already captured is decoded and compared with the source first. snapshots: "volume snapshot-id" pairs.
 bool resumable=false,resume=false;std::wstring sourceId;std::vector<std::wstring> snapshots;size_t journalEvery=64;
 DWORD retryDelay=2000; // between the 3 retries of a failed image write
 std::function<void(HANDLE)>beforeVerify;
 std::function<HANDLE(HANDLE)> reopen=reopenUncached; // opens the uncached handle that reads the image back (test seam)
 bool liveSource=false; // mounted disk: hooks.read comes from locked volumes / a VSS snapshot
 // Opt-in rescue of failing media: a chunk that fails is re-read one sector at a time; unreadable
 // sectors become zeros and are reported. The image is then not an exact copy, and says so.
 bool skipBad=false;DWORD sector=512;
 std::wstring description,comment; // stored in a .wimg header
 int compression=wimg::Medium;
 std::vector<wimg::PartRecord> parts; // source partition table for the .wimg header
 bool verify=true; // Verify after capture: decode the finished .wimg and compare its SHA-256 (raw images are always read back)
 std::function<bool(HANDLE,ULONGLONG,void*,DWORD)> readAt=[](HANDLE h,ULONGLONG off,void*b,DWORD n){LARGE_INTEGER at{};at.QuadPart=LONGLONG(off);DWORD got=0;return SetFilePointerEx(h,at,nullptr,FILE_BEGIN)&&ReadFile(h,b,n,&got,nullptr)&&got==n;};
 std::function<void(HANDLE,ULONGLONG)> seek=[](HANDLE h,ULONGLONG off){LARGE_INTEGER at{};at.QuadPart=LONGLONG(off);SetFilePointerEx(h,at,nullptr,FILE_BEGIN);};
 std::function<void(const fs::path&)>beforePublish;
 std::function<ULONGLONG(const fs::path&)>freeSpace=[](const fs::path&directory){ULARGE_INTEGER avail{};require(GetDiskFreeSpaceExW(directory.c_str(),&avail,nullptr,nullptr)!=FALSE,"Cannot determine destination free space.");return avail.QuadPart;};
};
struct Result {bool success=false,cancelled=false,incomplete=false;ULONGLONG bytes=0;DWORD error=0;std::wstring sha256,message,partial;std::shared_ptr<physical::Disk> destinationLayout;std::vector<std::pair<ULONGLONG,ULONGLONG>> bad; /* unreadable [start,end) byte ranges written as zeros */};
// "<sha256> *<file name>" beside every created image (sha256sum format), so Verify and Restore can check it later.
static std::wstring sidecarPath(const std::wstring&image){return image+L".sha256";}
static std::wstring readSidecar(const std::wstring&image){Handle f(CreateFileW(sidecarPath(image).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));if(!f.valid())return L"";char data[64]{};DWORD got=0;if(!ReadFile(f.h,data,64,&got,nullptr)||got!=64)return L"";std::wstring hash(data,data+64);return std::all_of(hash.begin(),hash.end(),[](wchar_t c){return iswxdigit(c)!=0;})?hash:L"";}
struct RawReference {std::wstring sha;DWORD sector=0;};
static constexpr char sectorRecord[]="\n# WayDisk logical sector bytes: ";
static RawReference readRawReference(const std::wstring& image){
 RawReference result;
 Handle file(CreateFileW(sidecarPath(image).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
 if(!file.valid())return result;
 FILE_ATTRIBUTE_TAG_INFO info{};
 if(!GetFileInformationByHandleEx(file.h,FileAttributeTagInfo,&info,sizeof(info))||(info.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))return result;
 std::string text(32768,'\0');DWORD got=0;
 if(!ReadFile(file.h,text.data(),DWORD(text.size()),&got,nullptr)||got<64)return result;
 text.resize(got);
 const auto hexDigit=[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');};
 if(!std::all_of(text.begin(),text.begin()+64,hexDigit))return result;
 result.sha.assign(text.begin(),text.begin()+64);
 const auto marker=text.find(sectorRecord,64);
 if(marker!=std::string::npos){
  const auto value=text.substr(marker+sizeof(sectorRecord)-1);
  for(DWORD sector:{512u,1024u,2048u,4096u})if(value==std::to_string(sector)+"\n")result.sector=sector;
 }
 return result;
}
static bool writeSidecar(const std::wstring&image,const std::wstring&sha,DWORD sector=0){Handle f(CreateFileW(sidecarPath(image).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));if(!f.valid())return false;auto name=fs::path(image).filename().wstring();std::string line;for(wchar_t c:sha)line+=char(c);line+=" *";int n=WideCharToMultiByte(CP_UTF8,0,name.c_str(),-1,nullptr,0,nullptr,nullptr);std::string utf8(n>0?n-1:0,'\0');if(n>1)WideCharToMultiByte(CP_UTF8,0,name.c_str(),-1,utf8.data(),n,nullptr,nullptr);line+=utf8;if(sector)line+=sectorRecord+std::to_string(sector);line+="\n";DWORD wrote=0;return WriteFile(f.h,line.data(),DWORD(line.size()),&wrote,nullptr)&&wrote==line.size();}
static bool isWimgPath(const std::wstring&path){return path.size()>5&&_wcsicmp(path.c_str()+path.size()-5,L".wimg")==0;}
static std::wstring sizeLabel(ULONGLONG bytes){wchar_t b[32];if(bytes>=999950000000ull)swprintf_s(b,L"%.1f TB",double(bytes)/1e12);else if(bytes>=999950000ull)swprintf_s(b,L"%.1f GB",double(bytes)/1e9);else swprintf_s(b,L"%.1f MB",double(bytes)/1e6);return b;}
static std::wstring capturedAt(uint64_t created){FILETIME utc{DWORD(created),DWORD(created>>32)};SYSTEMTIME u{},l{};if(!FileTimeToSystemTime(&utc,&u)||!SystemTimeToTzSpecificLocalTime(nullptr,&u,&l))return L"unknown time";wchar_t b[40];swprintf_s(b,L"%04u-%02u-%02u %02u:%02u",l.wYear,l.wMonth,l.wDay,l.wHour,l.wMinute);return b;}
// Version 3 hashes only the chunks that were read; versions 1-2 hash the whole disk, free space as zeros.
static std::wstring hashName(uint32_t version){return version>=3?L"Data SHA-256 (free space not included)":L"Disk SHA-256";}
// One-paragraph summary of a .wimg for review screens and results.
static std::wstring describeWimg(const wimg::Reader&r){std::wstring source(r.header.source,wcsnlen(r.header.source,1024));uint8_t sha[32];memcpy(sha,r.trailer.sha256,32);std::array<BYTE,32> digest{};memcpy(digest.data(),sha,32);
 std::wstring comment(r.header.comment,wcsnlen(r.header.comment,256));
 return L"Waymark image captured "+capturedAt(r.header.created)+(comment.empty()?L"":L"\r\nComment: "+comment)+L"\r\nSource: "+(source.empty()?L"not recorded":source)+L"\r\nDisk size: "+sizeLabel(r.header.diskBytes)+L" ("+std::to_wstring(r.header.diskBytes)+L" bytes), "+std::to_wstring(r.header.sectorBytes)+L"-byte sectors\r\nImage file: "+sizeLabel(r.fileBytes)+L"\r\n"+hashName(r.header.version)+L": "+hex(digest)+((r.trailer.flags&wimg::UnreadableZeroed)?L"\r\nWARNING: unreadable source sectors were stored as zeros; this image is not an exact copy.":L"");}
// Resumable capture journal (UTF-8 text): what was captured, then one "chunk" line per chunk known to be on disk.
constexpr DWORD ResumeChanged=ERROR_REVISION_MISMATCH; // the source differs from the interrupted capture: it starts over
struct Journal {int format=2;std::wstring source;ULONGLONG length=0;DWORD sector=0;int compression=0;bool free=false;std::vector<std::wstring> snapshots;std::vector<wimg::Entry> chunks;};
static std::wstring journalPath(const std::wstring&image){return image+L".waymark-journal";}
static std::wstring resumePartial(const std::wstring&image){return image+L".waymark-partial";}
// Use the opened directory as the root for sibling operations even if a parent path changes.
static void pinJournalFolder(Handle& pin,const fs::path& folder){
 pin.h=CreateFileW(folder.c_str(),FILE_TRAVERSE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
 FILE_ATTRIBUTE_TAG_INFO info{};
 require(pin.valid()&&GetFileInformationByHandleEx(pin.h,FileAttributeTagInfo,&info,sizeof(info))&&
         (info.FileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&!(info.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT),"Cannot pin the resume journal folder.");
}
static void openJournalSide(Handle& handle,HANDLE folder,const std::wstring& destination){
 std::array<BYTE,16> bytes{};
 if(BCryptGenRandom(nullptr,bytes.data(),ULONG(bytes.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)
  throw Failure("Cannot create a unique resume journal name.");
 std::wostringstream suffix;suffix<<std::hex<<std::setfill(L'0');for(auto byte:bytes)suffix<<std::setw(2)<<unsigned(byte);
 const auto side=destination+L".new-"+suffix.str();
 using NtCreate=NTSTATUS(NTAPI*)(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES,PIO_STATUS_BLOCK,PLARGE_INTEGER,ULONG,ULONG,ULONG,ULONG,PVOID,ULONG);
 using ToWin32=ULONG(NTAPI*)(NTSTATUS);
 const auto ntdll=GetModuleHandleW(L"ntdll.dll");
 const auto create=reinterpret_cast<NtCreate>(GetProcAddress(ntdll,"NtCreateFile"));
 const auto error=reinterpret_cast<ToWin32>(GetProcAddress(ntdll,"RtlNtStatusToDosError"));
 if(!create||!error)throw Failure("Cannot create a resume journal in the pinned folder.");
 const auto nameBytes=USHORT(side.size()*sizeof(wchar_t));
 UNICODE_STRING name{nameBytes,nameBytes,const_cast<wchar_t*>(side.c_str())};
 OBJECT_ATTRIBUTES attributes{sizeof(attributes),folder,&name,OBJ_CASE_INSENSITIVE,nullptr,nullptr};
 IO_STATUS_BLOCK io{};HANDLE opened=nullptr;
 // FILE_CREATE is the native equivalent of CREATE_NEW, with the directory supplied by handle.
 const auto status=create(&opened,GENERIC_WRITE|DELETE|SYNCHRONIZE,&attributes,&io,nullptr,FILE_ATTRIBUTE_NORMAL,FILE_SHARE_READ,
                          FILE_CREATE,FILE_NON_DIRECTORY_FILE|FILE_SYNCHRONOUS_IO_NONALERT|FILE_OPEN_REPARSE_POINT,nullptr,0);
 if(status<0)throw Failure("Cannot create a unique resume journal beside the image.",error(status));
 handle.h=opened;
}
static void publishJournalSide(HANDLE handle,const std::wstring& destination,bool replace){
 const size_t bytes=destination.size()*sizeof(wchar_t);
 std::vector<BYTE> storage(sizeof(FILE_RENAME_INFO)+bytes);
 auto rename=reinterpret_cast<FILE_RENAME_INFO*>(storage.data());rename->ReplaceIfExists=replace?TRUE:FALSE;
 rename->FileNameLength=DWORD(bytes);memcpy(rename->FileName,destination.data(),bytes);
 using NtSet=NTSTATUS(NTAPI*)(HANDLE,PIO_STATUS_BLOCK,PVOID,ULONG,FILE_INFORMATION_CLASS);
 using ToWin32=ULONG(NTAPI*)(NTSTATUS);
 const auto ntdll=GetModuleHandleW(L"ntdll.dll");
 const auto set=reinterpret_cast<NtSet>(GetProcAddress(ntdll,"NtSetInformationFile"));
 const auto error=reinterpret_cast<ToWin32>(GetProcAddress(ntdll,"RtlNtStatusToDosError"));
 if(!set||!error)throw Failure("Cannot replace the resume journal in the pinned folder.");
 // FileRenameInformation accepts a simple name relative to the source file's own directory.
 constexpr auto renameInformation=static_cast<FILE_INFORMATION_CLASS>(10);
 IO_STATUS_BLOCK io{};const auto status=set(handle,&io,rename,ULONG(storage.size()),renameInformation);
 if(status<0)throw Failure("Cannot replace the resume journal beside the image.",error(status));
}
static std::string utf8(const std::wstring&w){std::string s(size_t(WideCharToMultiByte(CP_UTF8,0,w.c_str(),int(w.size()),nullptr,0,nullptr,nullptr)),'\0');WideCharToMultiByte(CP_UTF8,0,w.c_str(),int(w.size()),s.data(),int(s.size()),nullptr,nullptr);return s;}
static std::wstring fromUtf8(const std::string&s){std::wstring w(size_t(MultiByteToWideChar(CP_UTF8,0,s.c_str(),int(s.size()),nullptr,0)),L'\0');MultiByteToWideChar(CP_UTF8,0,s.c_str(),int(s.size()),w.data(),int(w.size()));return w;}
static bool writeText(HANDLE h,const std::string&s,decltype(&WriteFile) write=WriteFile){
 if(s.empty())return true;
 if(s.size()>MAXDWORD){SetLastError(ERROR_FILE_TOO_LARGE);return false;}
 DWORD wrote=0;
 if(!write(h,s.data(),DWORD(s.size()),&wrote,nullptr))return false;
 if(wrote==s.size())return true;
 SetLastError(ERROR_WRITE_FAULT);return false;
}
// A line cut short by a crash ends the list; every chunk listed was flushed to the partial image before it was listed.
static bool readJournal(const std::wstring&path,Journal&j){Handle f(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));LARGE_INTEGER size{};
 if(!f.valid()||!GetFileSizeEx(f.h,&size)||size.QuadPart>(64ll<<20))return false;std::string text(size_t(size.QuadPart),'\0');DWORD got=0;if(!text.empty()&&(!ReadFile(f.h,text.data(),DWORD(text.size()),&got,nullptr)||got!=text.size()))return false;
 std::istringstream in(text);std::string line;if(!std::getline(in,line)||(line!="WAYMARK-RESUME 1"&&line!="WAYMARK-RESUME 2"))return false;j.format=line.back()=='1'?1:2;uint64_t next=wimg::HeaderBytes;
 while(std::getline(in,line)){std::istringstream l(line);std::string key,rest;l>>key;
  if(key=="chunk"){wimg::Entry e{};unsigned method=9;if(!(l>>e.offset>>e.stored>>e.crc>>method)||e.offset!=next||method>wimg::LastMethod)break;e.method=uint8_t(method);next+=e.stored;j.chunks.push_back(e);continue;}
  std::getline(l,rest);if(!rest.empty()&&rest[0]==' ')rest.erase(0,1);
  if(key=="source")j.source=fromUtf8(rest);else if(key=="length")j.length=_strtoui64(rest.c_str(),nullptr,10);else if(key=="sector")j.sector=DWORD(strtoul(rest.c_str(),nullptr,10));
  else if(key=="compression")j.compression=atoi(rest.c_str());else if(key=="free")j.free=rest=="1";else if(key=="snapshot")j.snapshots.push_back(fromUtf8(rest));}
 return true;}
static std::wstring resumeSource(const std::wstring& source){
 const auto bytes=utf8(source);
 Sha256 digest;
 digest.add(reinterpret_cast<const BYTE*>(bytes.data()),DWORD(bytes.size()));
 return L"sha256:"+hex(digest.finish());
}
static std::string journalHeader(const Hooks&hooks,ULONGLONG length){std::string s="WAYMARK-RESUME 2\nsource "+utf8(resumeSource(hooks.sourceId))+"\nlength "+std::to_string(length)+"\nsector "+std::to_string(hooks.sector)+"\ncompression "+std::to_string(hooks.compression)+"\nfree "+(hooks.unused?"1":"0")+"\n";
 for(auto&x:hooks.snapshots)s+="snapshot "+utf8(x)+"\n";return s;}
static Result copy(const std::wstring&source,const std::wstring&destination,std::atomic<bool>&cancel,Progress&progress,Hooks hooks={}){
 Result result;fs::path temporary;Handle output,journal;bool ownsPartial=false,ownsJournal=false,resumable=false,resumedRun=false;size_t journaled=0;std::wstring journalFile;
 try{
  DWORD disk=0;bool capture=physicalPath(source,&disk);std::wstring src=capture?source:fullPath(source),dst=fullPath(destination);
  if(!normalFilePath(dst))throw Failure("Destination must be a new ordinary image file; physical disk/volume writes and alternate streams are disabled.");if(!capture&&!normalFilePath(src))throw Failure("Source must be an ordinary image file or an explicitly selected offline physical disk.");
  if(GetFileAttributesW(dst.c_str())!=INVALID_FILE_ATTRIBUTES)throw Failure("Destination already exists. Existing files are never overwritten.",ERROR_FILE_EXISTS);DWORD attributeError=GetLastError();if(attributeError!=ERROR_FILE_NOT_FOUND&&attributeError!=ERROR_PATH_NOT_FOUND)throw Failure("Cannot inspect destination.",attributeError);
  if(!capture&&_wcsicmp(src.c_str(),dst.c_str())==0)throw Failure("The destination is the source image. Choose a different file name.");bool container=isWimgPath(dst);resumable=container&&hooks.resumable;if(resumable){journalFile=journalPath(dst);}
  Handle input;
  if(hooks.reviewedSource!=INVALID_HANDLE_VALUE)require(DuplicateHandle(GetCurrentProcess(),hooks.reviewedSource,GetCurrentProcess(),&input.h,0,FALSE,DUPLICATE_SAME_ACCESS)!=FALSE,"Reviewed source is no longer available.");
  else input.h=CreateFileW(src.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN|(capture?0:FILE_FLAG_OPEN_REPARSE_POINT),nullptr);
  require(input.valid(),"Cannot open source read-only. Close programs writing to the source image.");
  ULONGLONG length=0;FILE_STANDARD_INFO initial{};FILE_BASIC_INFO initialBasic{};
  if(capture){if(!hooks.liveSource&&!offline(input.h))throw Failure("Physical capture is restricted to disks already offline. This tool never takes a disk offline.");length=diskLength(input.h);separateDestinationVolume(fs::path(dst).parent_path(),disk);}
  else {require(GetFileType(input.h)==FILE_TYPE_DISK&&GetFileInformationByHandleEx(input.h,FileStandardInfo,&initial,sizeof(initial))&&GetFileInformationByHandleEx(input.h,FileBasicInfo,&initialBasic,sizeof(initialBasic)),"Source is not a readable regular file.");if(initial.Directory||initialBasic.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)throw Failure("Directories and source reparse points are unsupported.");length=static_cast<ULONGLONG>(initial.EndOfFile.QuadPart);}
  // A .wimg is compressed and skips empty space, so its final size is unknown; a full destination fails the write and the partial file is removed.
  progress.total=length;progress.done=0;progress.phase=1;if(hooks.freeSpace(fs::path(dst).parent_path())<(container?std::min<ULONGLONG>(length,64ull<<20):length))throw Failure("Insufficient destination free space.",ERROR_DISK_FULL);
  DWORD capturedSector=0;
  if(capture){DISK_GEOMETRY g{};DWORD got=0;
   if(DeviceIoControl(input.h,IOCTL_DISK_GET_DRIVE_GEOMETRY,nullptr,0,&g,sizeof(g),&got,nullptr)&&got>=sizeof(g)&&g.BytesPerSector)hooks.sector=capturedSector=g.BytesPerSector;
  }
  if(cancel)throw Failure("Cancelled.",ERROR_CANCELLED);
  std::vector<wimg::Entry> resumed;
  if(resumable){temporary=resumePartial(dst);Journal j;
   if(hooks.resume&&readJournal(journalFile,j)&&j.format==2&&j.source==resumeSource(hooks.sourceId)&&j.length==length&&j.sector==hooks.sector&&j.compression==hooks.compression&&j.free==bool(hooks.unused)&&j.snapshots==hooks.snapshots&&!j.chunks.empty()&&j.chunks.size()*ULONGLONG(Chunk)<length)
    output.h=CreateFileW(temporary.c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
   if(output.valid()){resumed=j.chunks;journaled=resumed.size();ownsJournal=true;}}
  else temporary=fs::path(dst).wstring()+L".waymark-partial-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
  // Read sharing only, for the uncached read-back handle: nobody else can write, rename or delete the partial.
  if(!output.valid())output.h=CreateFileW(temporary.c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
  require(output.valid(),"Cannot create a new partial image file.");ownsPartial=true;result.partial=temporary.wstring();
  if(GetFileType(output.h)!=FILE_TYPE_DISK)throw Failure("Destination is not a disk file.");
  // A failed write is retried 3 times, retryDelay apart, from the same offset (a USB or network destination that drops
  // out for a moment). A full, write-protected or refused destination fails at once.
  ULONGLONG at=0;
  auto writeAll=[&](const void*data,size_t n){auto p=static_cast<const BYTE*>(data);while(n){DWORD ask=DWORD(std::min<size_t>(n,Chunk)),written=0;BOOL ok=hooks.write(output.h,p,ask,&written);
    for(int retry=0;!ok&&retry<3;++retry){const DWORD e=GetLastError();if(e==ERROR_DISK_FULL||e==ERROR_HANDLE_DISK_FULL||e==ERROR_WRITE_PROTECT||e==ERROR_ACCESS_DENIED)break;
     Sleep(hooks.retryDelay);LARGE_INTEGER to{};to.QuadPart=LONGLONG(at);written=0;ok=SetFilePointerEx(output.h,to,nullptr,FILE_BEGIN)&&hooks.write(output.h,p,ask,&written);if(!ok&&!GetLastError())SetLastError(e);}
    require(ok!=FALSE,"Destination write failed.");if(written==0||written>ask)throw Failure("Invalid or short destination write.",ERROR_WRITE_FAULT);p+=written;n-=written;at+=written;}};
  std::unique_ptr<wimg::Writer> writer;std::function<bool(uint64_t)> unusedChunk;if(container){if(hooks.sector<512||hooks.sector>4096||length%hooks.sector)throw Failure("The source size is not a whole number of sectors.");if(hooks.unused)unusedChunk=[&hooks,length](uint64_t i){const uint64_t off=i*wimg::ChunkBytes;return hooks.unused(off,std::min<uint64_t>(wimg::ChunkBytes,length-off));};
   if(resumed.empty())writer=std::make_unique<wimg::Writer>(writeAll,length,hooks.sector,hooks.description,hooks.comment,hooks.compression,hooks.parts,bool(unusedChunk));}
  // VirtualAlloc gives page alignment for storage stacks that impose sector alignment.
  struct Buffer {BYTE*p=(BYTE*)VirtualAlloc(nullptr,Chunk,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);~Buffer(){if(p)VirtualFree(p,0,MEM_RELEASE);}}buffer;require(buffer.p!=nullptr,"Cannot allocate copy buffer.");Sha256 sourceHash;
  ULONGLONG position=0;const bool sparse=container&&wimg::versionFor(hooks.compression,bool(unusedChunk))>=3; // hashed as Verify will read the header
  if(!resumed.empty()){progress.phase=2; // the part already captured is decoded and compared with the source again
   bool same=true;const ULONGLONG end=resumed.back().offset+resumed.back().stored;
   try{struct Decompressors{DECOMPRESSOR_HANDLE d[3]{};~Decompressors(){for(auto x:d)if(x)CloseDecompressor(x);}}decompressors;auto readImage=wimg::fileReader(output.h);
    LARGE_INTEGER size{};wimg::Header h{};same=GetFileSizeEx(output.h,&size)&&ULONGLONG(size.QuadPart)>=end&&readImage(0,&h,sizeof(h))&&!memcmp(h.magic,wimg::Magic,8)&&h.crc==wimg::crc32(&h,offsetof(wimg::Header,crc))&&h.diskBytes==length&&h.sectorBytes==hooks.sector;
    std::vector<uint8_t> packed,decoded;hooks.seek(input.h,0);
    for(size_t i=0;same&&i<resumed.size();++i){if(cancel)throw Failure("Cancelled.",ERROR_CANCELLED);const auto&e=resumed[i];DECOMPRESSOR_HANDLE d=nullptr;
     if(e.method==wimg::Unused){same=unusedChunk&&unusedChunk(i);hooks.seek(input.h,(i+1)*ULONGLONG(Chunk));progress.done=(i+1)*ULONGLONG(Chunk);continue;} // free then and free now: nothing to read or compare
     if(wimg::compressed(e.method)){auto&slot=decompressors.d[wimg::codecSlot(e.method)];if(!slot)require(CreateDecompressor(wimg::codec(e.method),nullptr,&slot)!=FALSE,"The Windows compression engine is unavailable.");d=slot;}
     wimg::decodeChunk(readImage,e,i,Chunk,d,packed,decoded);DWORD read=0;require(hooks.read(input.h,buffer.p,Chunk,&read)!=FALSE,"Cannot reread the source for resume; saved progress was kept.");if(read!=Chunk)throw Failure("Short source read during resume; saved progress was kept.",ERROR_HANDLE_EOF);same=!memcmp(buffer.p,decoded.data(),Chunk);
     if(same){addChunk(sourceHash,sparse,i,decoded.data(),Chunk);progress.done=(i+1)*ULONGLONG(Chunk);}}
    if(same){LARGE_INTEGER to{};to.QuadPart=LONGLONG(end);require(SetFilePointerEx(output.h,to,nullptr,FILE_BEGIN)!=FALSE&&SetEndOfFile(output.h)!=FALSE,"Cannot continue the partial image.");at=end;}
   }catch(const Failure&){throw;}catch(const std::exception&){same=false;}
   if(!same)throw Failure("The source has changed since the interrupted capture, so it cannot be resumed safely. The capture starts again from the beginning.",ResumeChanged);
   writer=std::make_unique<wimg::Writer>(writeAll,length,hooks.sector,hooks.description,hooks.comment,hooks.compression,hooks.parts,bool(unusedChunk),&resumed);
   position=resumed.size()*ULONGLONG(Chunk);result.bytes=position;progress.done=position;progress.phase=1;resumedRun=true;}
  auto commitJournal=[&]{require(FlushFileBuffers(output.h)!=FALSE,"Could not flush destination data.");std::string lines;const auto&e=writer->entries();
   for(;journaled<e.size();++journaled)lines+="chunk "+std::to_string(e[journaled].offset)+" "+std::to_string(e[journaled].stored)+" "+std::to_string(e[journaled].crc)+" "+std::to_string(unsigned(e[journaled].method))+"\n";
   require(writeText(journal.h,lines)&&FlushFileBuffers(journal.h)!=FALSE,"Could not write the resume journal.");};
  if(resumable&&resumed.empty()){journal.h=CreateFileW(journalFile.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);ownsJournal=journal.valid();journaled=0;require(journal.valid()&&writeText(journal.h,journalHeader(hooks,length)),"Cannot create the resume journal beside the image.");if(!writer->entries().empty())commitJournal();}
  else if(resumable){
   // Resuming: the saved checkpoint is rewritten to a side file and swapped in, so a second interruption (power loss)
   // never finds the journal emptied. Keep writing through the same open handle after replacement.
   const auto path=fs::path(journalFile);Handle folder;pinJournalFolder(folder,path.parent_path());
   const auto sibling=path.filename().wstring();
   openJournalSide(journal,folder.h,sibling);
   const size_t previous=journaled;journaled=0;
   try{
    require(writeText(journal.h,journalHeader(hooks,length)),"Cannot rewrite the resume journal beside the image.");
    commitJournal();
    publishJournalSide(journal.h,sibling,true);
   }catch(...){FILE_DISPOSITION_INFO remove{TRUE};SetFileInformationByHandle(journal.h,FileDispositionInfo,&remove,sizeof(remove));journal.close();journaled=previous;throw;}
  }
  {struct Item {bool skip=false;DWORD n=0;std::vector<std::pair<ULONGLONG,ULONGLONG>> bad;std::exception_ptr failed;};
   // A reader thread reads (or skips) the source up to 4 chunks ahead while this thread hashes, compresses and writes them
   // in order. A read failure is built on the reader thread (its own GetLastError) and rethrown here when its turn comes.
   struct Ring {Buffer buffer[4];Item item[4];std::mutex m;std::condition_variable cv;size_t head=0,count=0;bool stop=false;std::thread t;
    ~Ring(){{std::lock_guard<std::mutex> l(m);stop=true;}cv.notify_all();if(t.joinable())t.join();}}ring; // joined before the buffers, source handle and hooks go
   for(auto&b:ring.buffer)require(b.p!=nullptr,"Cannot allocate copy buffer.");
   ring.t=std::thread([&,from=position]{ULONGLONG pos=from;for(size_t tail=0;pos<length;tail=(tail+1)%4){
     {std::unique_lock<std::mutex> l(ring.m);ring.cv.wait(l,[&]{return ring.stop||ring.count<4;});if(ring.stop)return;}
     auto&it=ring.item[tail];BYTE*const p=ring.buffer[tail].p;it.skip=false;it.n=0;it.bad.clear();it.failed=nullptr;
     try{if(cancel)throw Failure("Cancelled.",ERROR_CANCELLED);
      if(unusedChunk&&unusedChunk(pos/Chunk)){it.skip=true;it.n=DWORD(std::min<ULONGLONG>(Chunk,length-pos));hooks.seek(input.h,pos+it.n);} // free space: no read, copy, hash or flush
      else{if(capture&&!hooks.liveSource&&!offline(input.h))throw Failure("Source disk is no longer offline; capture cancelled.");DWORD request=(DWORD)std::min<ULONGLONG>(Chunk,length-pos),read=0;BOOL readOk=hooks.read(input.h,p,request,&read);
       if((!readOk||read!=request)&&hooks.skipBad&&hooks.sector&&request%hooks.sector==0){for(DWORD s=0;s<request;s+=hooks.sector){if(cancel)throw Failure("Cancelled.",ERROR_CANCELLED);if(hooks.readAt(input.h,pos+s,p+s,hooks.sector))continue;memset(p+s,0,hooks.sector);if(!it.bad.empty()&&it.bad.back().second==pos+s)it.bad.back().second+=hooks.sector;else it.bad.push_back({pos+s,pos+s+hooks.sector});}read=request;readOk=TRUE;hooks.seek(input.h,pos+request);}
       require(readOk!=FALSE,"Source read failed. Unreadable sectors are not skipped unless Skip unreadable sectors is ticked.");if(read!=request)throw Failure("Unexpected short source read. Incomplete images are discarded.",ERROR_HANDLE_EOF);it.n=read;}
     }catch(...){it.failed=std::current_exception();}
     {std::lock_guard<std::mutex> l(ring.m);++ring.count;}ring.cv.notify_all();if(it.failed)return;pos+=it.n;}});
   while(position<length){if(cancel)throw Failure("Cancelled.",ERROR_CANCELLED);
    {std::unique_lock<std::mutex> l(ring.m);ring.cv.wait(l,[&]{return ring.count>0;});}auto&it=ring.item[ring.head];BYTE*const p=ring.buffer[ring.head].p;if(it.failed)std::rethrow_exception(it.failed);
    if(it.skip)writer->skip(it.n);
    else{for(auto&r:it.bad)if(!result.bad.empty()&&result.bad.back().second==r.first)result.bad.back().second=r.second;else result.bad.push_back(r);
     addChunk(sourceHash,sparse,position/Chunk,p,it.n);if(writer)writer->add(p,it.n);else writeAll(p,it.n);if(journal.valid()&&writer->entries().size()>=journaled+hooks.journalEvery)commitJournal();}
    position+=it.n;progress.done=position;result.bytes=position;
    {std::lock_guard<std::mutex> l(ring.m);ring.head=(ring.head+1)%4;--ring.count;}ring.cv.notify_all();}}
  if(capture){if((!hooks.liveSource&&!offline(input.h))||diskLength(input.h)!=length)throw Failure("Source disk state/capacity changed during capture.");}
  else {FILE_STANDARD_INFO final{};FILE_BASIC_INFO finalBasic{};require(GetFileInformationByHandleEx(input.h,FileStandardInfo,&final,sizeof(final))&&GetFileInformationByHandleEx(input.h,FileBasicInfo,&finalBasic,sizeof(finalBasic)),"Cannot recheck source file state.");if(final.EndOfFile.QuadPart!=initial.EndOfFile.QuadPart||finalBasic.LastWriteTime.QuadPart!=initialBasic.LastWriteTime.QuadPart)throw Failure("Source image changed during copy.");}
  auto sourceDigest=sourceHash.finish();if(writer)writer->finish(sourceDigest.data(),result.bad.empty()?0:wimg::UnreadableZeroed);
  require(FlushFileBuffers(output.h)!=FALSE,"Could not flush destination data.");if(hooks.beforeVerify)hooks.beforeVerify(output.h);progress.phase=2;progress.done=0;Sha256 destinationHash;position=0;ULONGLONG storedBytes=0;
  const bool verified=!container||hooks.verify;Handle direct;std::atomic<bool> fromDrive{false};const auto readBack=verified?driveReader(output.h,direct,fromDrive,hooks.reopen):wimg::fileReader(output.h);
  if(container&&!verified){try{wimg::Reader reader(wimg::fileReader(output.h),wimg::fileSize(output.h));storedBytes=reader.fileBytes;require(reader.diskBytes()==length&&!memcmp(reader.trailer.sha256,sourceDigest.data(),32),"The written image header does not match the source.");}catch(const Failure&){throw;}catch(const std::exception&e){throw Failure(e.what(),ERROR_CRC);}} // header, index and trailer are still checked
  else if(container){// Decode the finished file exactly as Verify and Restore will (chunks decoded ahead on worker threads); the SHA-256 is still taken in disk order.
   try{wimg::Reader reader(readBack,wimg::fileSize(output.h));reader.ahead=wimg::workers();storedBytes=reader.fileBytes;require(reader.diskBytes()==length&&!memcmp(reader.trailer.sha256,sourceDigest.data(),32),"The written image header does not match the source.");
    for(uint64_t i=0;i<reader.index.size();++i){if(cancel)throw Failure("Cancelled.",ERROR_CANCELLED);if(reader.hashed(i)){auto&c=reader.chunk(i);addChunk(destinationHash,reader.header.version>=3,i,c.data(),DWORD(c.size()));}position+=reader.chunkSize(i);progress.done=position;}
    if(position!=length)throw Failure("Image read-back was truncated.",ERROR_HANDLE_EOF);
   }catch(const Failure&){throw;}catch(const std::exception&e){throw Failure(e.what(),ERROR_CRC);}}
  else while(position<length){if(cancel)throw Failure("Cancelled.",ERROR_CANCELLED);const DWORD request=(DWORD)std::min<ULONGLONG>(Chunk,length-position);if(!readBack(position,buffer.p,request)){const DWORD e=GetLastError();throw Failure("Destination read-back failed or was truncated.",e?e:ERROR_HANDLE_EOF);}destinationHash.add(buffer.p,request);position+=request;progress.done=position;}
  if(verified){auto destinationDigest=destinationHash.finish();if(sourceDigest!=destinationDigest)throw Failure("SHA-256 verification failed. Partial image discarded.",ERROR_CRC);}if(cancel)throw Failure("Cancelled.",ERROR_CANCELLED);progress.phase=3;
  if(hooks.beforePublish)hooks.beforePublish(temporary);
  // Rename the still-open, exclusively held verified object; no replacement.
  size_t nameBytes=dst.size()*sizeof(wchar_t);std::vector<BYTE> renameStorage(sizeof(FILE_RENAME_INFO)+nameBytes);auto rename=reinterpret_cast<FILE_RENAME_INFO*>(renameStorage.data());rename->ReplaceIfExists=FALSE;rename->RootDirectory=nullptr;rename->FileNameLength=(DWORD)nameBytes;memcpy(rename->FileName,dst.data(),nameBytes);
  require(SetFileInformationByHandle(output.h,FileRenameInfo,rename,(DWORD)renameStorage.size())!=FALSE,"Cannot publish image. Destination may have appeared during the copy.");ownsPartial=false;result.partial.clear();result.success=true;result.sha256=hex(sourceDigest);result.message=container&&!verified?L"Completed. The image was written with its chunk checksums and SHA-256, but not read back (Verify after capture was off). Run Verify image before relying on it. Image size "+sizeLabel(storedBytes)+L" for a "+sizeLabel(length)+L" disk.":container?L"Completed. The image was read back and decoded: every chunk checksum and the SHA-256 match the source. Image size "+sizeLabel(storedBytes)+L" for a "+sizeLabel(length)+L" disk.":L"Completed. Destination read-back SHA-256 matches the bytes read from the source.";if(verified)result.message+=readNote(fromDrive);
  if(!result.bad.empty()){ULONGLONG lost=0;for(auto&r:result.bad)lost+=r.second-r.first;result.message+=L" WARNING: "+std::to_wstring(lost/hooks.sector)+L" unreadable sectors ("+std::to_wstring(lost)+L" bytes in "+std::to_wstring(result.bad.size())+L" ranges) were written as zeros. The image is NOT an exact copy of the source; the ranges are listed in the report.";}
  output.close();if(!container)result.message+=writeSidecar(dst,result.sha256,capturedSector)?L" SHA-256 saved beside the image as "+fs::path(sidecarPath(dst)).filename().wstring()+L".":L" The .sha256 file could not be written beside the image.";progress.phase=4;
 }catch(const Failure&e){result.error=e.code;result.cancelled=e.code==ERROR_CANCELLED;std::string message=e.what();result.message.assign(message.begin(),message.end());}
 catch(const std::exception&e){result.error=ERROR_GEN_FAILURE;std::string m=e.what();result.message=L"Operation failed: "+std::wstring(m.begin(),m.end());}
 journal.close();
 // A failure keeps the finished part for a resume; a cancel, a success or a changed source removes the journal.
 if(resumable&&ownsPartial&&!result.cancelled&&result.error!=ResumeChanged&&journaled>0){output.close();ownsPartial=false;result.partial=temporary.wstring();result.message+=L" The finished part was kept: start the same capture again to resume it.";if(!hooks.snapshots.empty())result.message+=L" Windows keeps a snapshot of the disk for it, which uses space on that disk; to drop both, start the capture into the same folder and choose No.";}
 else{if(ownsJournal&&!journalFile.empty())DeleteFileW(journalFile.c_str());}
 if(result.success&&resumedRun)result.message+=L" It was resumed after an interruption: the part captured before was read again and matched the source.";
 output.close();if(ownsPartial){if(DeleteFileW(temporary.c_str()))result.partial.clear();else result.message+=L" Partial-file removal failed; remove this incomplete file: "+temporary.wstring();}return result;
}

// The 512-byte footer of a fixed VHD (Microsoft's VHD format, big-endian): geometry by the specification's CHS rule,
// the checksum is the one's complement of the byte sum with the checksum field zero.
static std::array<BYTE,512> vhdFooter(ULONGLONG bytes,DWORD timestamp,const BYTE id[16]){std::array<BYTE,512> f{};
 auto be=[&](size_t at,ULONGLONG v,int n){for(int i=n-1;i>=0;--i){f[at+size_t(i)]=BYTE(v&0xff);v>>=8;}};
 memcpy(f.data(),"conectix",8);be(8,2,4);be(12,0x00010000,4);be(16,~0ull,8);be(24,timestamp,4);memcpy(f.data()+28,"wmrk",4);be(32,0x00010000,4);memcpy(f.data()+36,"Wi2k",4);be(40,bytes,8);be(48,bytes,8);
 ULONGLONG sectors=std::min<ULONGLONG>(bytes/512,65535ull*16*255);ULONGLONG spt,heads,cth;
 if(sectors>=65535ull*16*63){spt=255;heads=16;cth=sectors/spt;}
 else{spt=17;cth=sectors/spt;heads=std::max<ULONGLONG>(4,(cth+1023)/1024);if(cth>=heads*1024||heads>16){spt=31;heads=16;cth=sectors/spt;}if(cth>=heads*1024){spt=63;heads=16;cth=sectors/spt;}}
 be(56,cth/heads,2);f[58]=BYTE(heads);f[59]=BYTE(spt);be(60,2,4);memcpy(f.data()+68,id,16);
 DWORD sum=0;for(auto b:f)sum+=b;be(64,~sum&0xffffffffu,4);return f;}
// Export a .wimg as a fixed VHD beside it (<name>.vhd). Zero chunks stay holes in a sparse file. The VHD's disk bytes are
// read back and must match the image's SHA-256 before the file gets its final name. Windows mounts a .vhd from Explorer.
static Result exportVhd(const std::wstring& source,std::atomic<bool>&cancel,Progress&progress){
 Result r;fs::path temporary;Handle out;bool owns=false;
 try{
  auto path=fullPath(source);if(!normalFilePath(path))throw Failure("Select an ordinary image file.");
  Handle in(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));require(in.valid(),"Cannot open image read-only.");
  auto reader=wimg::open(in.h);if(!reader)throw Failure("Only Waymark images (.wimg) can be exported as a VHD.");
  if(reader->header.sectorBytes!=512)throw Failure("This image has 4096-byte sectors; a VHD holds only 512-byte-sector disks.");
  const ULONGLONG bytes=reader->diskBytes();if(bytes>(2040ull<<30))throw Failure("A VHD holds at most 2.19 TB; this disk is larger.");
  const auto target=fs::path(path).replace_extension(L".vhd");if(GetFileAttributesW(target.c_str())!=INVALID_FILE_ATTRIBUTES)throw Failure("A file with the VHD's name already exists beside the image.",ERROR_FILE_EXISTS);
  temporary=target;temporary+=L".partial";
  out.h=CreateFileW(temporary.c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);require(out.valid(),"Cannot create the VHD file beside the image.");owns=true;
  DWORD got=0;DeviceIoControl(out.h,FSCTL_SET_SPARSE,nullptr,0,nullptr,0,&got,nullptr); // best effort: FAT and exFAT write the zeros instead
  progress.total=bytes*2;progress.phase=1;std::vector<BYTE> chunk(Chunk);Sha256 hash;ULONGLONG done=0;
  auto at=[&](ULONGLONG off){LARGE_INTEGER p{};p.QuadPart=LONGLONG(off);require(SetFilePointerEx(out.h,p,nullptr,FILE_BEGIN)!=FALSE,"Cannot position in the VHD file.");};
  auto writeAll=[&](const BYTE*p,size_t n){while(n){DWORD wrote=0;require(WriteFile(out.h,p,DWORD(std::min<size_t>(n,Chunk)),&wrote,nullptr)!=FALSE&&wrote,"Writing the VHD failed.");p+=wrote;n-=wrote;}};
  try{while(done<bytes){if(cancel)throw Failure("Cancelled.",ERROR_CANCELLED);const size_t n=size_t(std::min<ULONGLONG>(Chunk,bytes-done));const uint64_t i=done/Chunk;if(reader->hashed(i)){if(reader->read(done,chunk.data(),n)!=n)throw Failure("Image read failed.");addChunk(hash,reader->header.version>=3,i,chunk.data(),DWORD(n));
    if(!std::all_of(chunk.begin(),chunk.begin()+n,[](BYTE b){return b==0;})){at(done);writeAll(chunk.data(),n);}}done+=n;progress.done=done;}}catch(const Failure&){throw;}catch(const std::exception&e){throw Failure(e.what(),ERROR_CRC);}
  const auto digest=hash.finish();if(memcmp(digest.data(),reader->trailer.sha256,32))throw Failure("The image decodes, but its SHA-256 does not match the value recorded at capture. The image is damaged.",ERROR_CRC);
  BYTE id[16]{};require(BCryptGenRandom(nullptr,id,16,BCRYPT_USE_SYSTEM_PREFERRED_RNG)>=0,"No random numbers for the VHD identifier.");
  FILETIME now{};GetSystemTimeAsFileTime(&now);const ULONGLONG ticks=(ULONGLONG(now.dwHighDateTime)<<32)|now.dwLowDateTime;const DWORD seconds=DWORD((ticks/10000000ull)-12591158400ull); // since 2000-01-01
  const auto footer=vhdFooter(bytes,seconds,id);at(bytes);writeAll(footer.data(),footer.size());require(SetEndOfFile(out.h)!=FALSE&&FlushFileBuffers(out.h)!=FALSE,"Finishing the VHD file failed.");
  progress.phase=2;at(0);Sha256 again;ULONGLONG back=0;
  while(back<bytes){if(cancel)throw Failure("Cancelled.",ERROR_CANCELLED);const DWORD n=DWORD(std::min<ULONGLONG>(Chunk,bytes-back));const uint64_t i=back/Chunk;if(reader->hashed(i)){at(back);DWORD read=0;require(ReadFile(out.h,chunk.data(),n,&read,nullptr)!=FALSE&&read==n,"Reading the VHD back failed.");addChunk(again,reader->header.version>=3,i,chunk.data(),n);}back+=n;progress.done=bytes+back;}
  at(bytes);std::array<BYTE,512> tail{};DWORD read=0;require(ReadFile(out.h,tail.data(),512,&read,nullptr)!=FALSE&&read==512,"Reading the VHD back failed.");
  if(again.finish()!=digest||tail!=footer)throw Failure("The VHD read back differs from the image. It was not kept.",ERROR_CRC);
  out.close();require(MoveFileExW(temporary.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH)!=FALSE,"Cannot give the VHD its final name.");owns=false;
  r.success=true;r.bytes=bytes;r.sha256=hex(digest);r.partial=target.wstring();
  r.message=L"Exported "+target.wstring()+L": a fixed VHD of "+std::to_wstring(bytes/1000000)+L" MB. Its disk bytes were read back and match the image (SHA-256). To look inside, right-click it in Explorer and choose Mount, then Eject when done. Do not mount it on the PC the disk came from while that disk is connected.";progress.phase=4;
 }catch(const Failure&e){r.error=e.code;r.cancelled=e.code==ERROR_CANCELLED;std::string m=e.what();r.message.assign(m.begin(),m.end());}
 catch(const std::exception&e){r.error=ERROR_GEN_FAILURE;std::string m=e.what();r.message=L"The VHD export failed: "+std::wstring(m.begin(),m.end());}
 if(owns){out.close();DeleteFileW(temporary.c_str());}
 return r;
}
static Result verifyImage(const std::wstring& source,const std::wstring& expected,std::atomic<bool>&cancel,Progress&progress){
 Result r;
 try{
  auto path=fullPath(source);if(!normalFilePath(path))throw Failure("Select an ordinary image file.");
  if(!expected.empty()&&(expected.size()!=64||!std::all_of(expected.begin(),expected.end(),[](wchar_t c){return iswxdigit(c)!=0;})))throw Failure("Expected SHA-256 must contain exactly 64 hexadecimal characters.");
  Handle in(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));require(in.valid(),"Cannot open image read-only.");
  FILE_STANDARD_INFO size{};FILE_BASIC_INFO before{};require(GetFileInformationByHandleEx(in.h,FileStandardInfo,&size,sizeof(size))&&GetFileInformationByHandleEx(in.h,FileBasicInfo,&before,sizeof(before)),"Cannot inspect image.");
  if(size.Directory||(before.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))throw Failure("Directories and reparse points are not images.");
  Handle direct;std::atomic<bool> fromDrive{false};const auto readImage=driveReader(in.h,direct,fromDrive);
  if(auto reader=wimg::open(in.h,readImage)){progress.total=reader->diskBytes();progress.phase=2;std::vector<BYTE> bytes(Chunk);Sha256 hash;ULONGLONG done=0;
   try{while(done<reader->diskBytes()){if(cancel)throw Failure("Cancelled.",ERROR_CANCELLED);size_t n=size_t(std::min<ULONGLONG>(Chunk,reader->diskBytes()-done));const uint64_t i=done/Chunk;if(reader->hashed(i)){if(reader->read(done,bytes.data(),n)!=n)throw Failure("Image read failed.");addChunk(hash,reader->header.version>=3,i,bytes.data(),DWORD(n));}done+=n;progress.done=done;}}catch(const Failure&){throw;}catch(const std::exception&e){throw Failure(e.what(),ERROR_CRC);}
   auto digest=hash.finish();r.bytes=done;r.sha256=hex(digest);if(memcmp(digest.data(),reader->trailer.sha256,32))throw Failure("The image decodes, but its SHA-256 does not match the value recorded at capture. The image is damaged.",ERROR_CRC);
   if(!expected.empty()&&_wcsicmp(expected.c_str(),r.sha256.c_str()))throw Failure("The image is intact, but its SHA-256 does not match the reference you entered.",ERROR_CRC);
   r.success=true;r.message=L"Image verified: all "+std::to_wstring(reader->index.size())+L" chunk checksums and the SHA-256 match the capture."+readNote(fromDrive)+L"\r\n\r\n"+describeWimg(*reader);progress.phase=4;return r;}
  // A .wimg that does not open as one is damaged: hashing it as a raw file would pass a broken image.
  if(path.size()>=5&&!_wcsicmp(path.c_str()+path.size()-5,L".wimg"))throw Failure("This .wimg file does not open as a Waymark image: its header is damaged or it is not a Waymark image. It cannot be verified or restored.",ERROR_CRC);
  progress.total=size.EndOfFile.QuadPart;progress.phase=2;std::vector<BYTE> bytes(Chunk);Sha256 hash;ULONGLONG done=0;
  while(done<ULONGLONG(size.EndOfFile.QuadPart)){if(cancel)throw Failure("Cancelled.",ERROR_CANCELLED);const DWORD n=DWORD(std::min<ULONGLONG>(Chunk,size.EndOfFile.QuadPart-done));require(readImage(done,bytes.data(),n),"Image read failed.");hash.add(bytes.data(),n);done+=n;progress.done=done;}
  FILE_BASIC_INFO after{};FILE_STANDARD_INFO last{};require(GetFileInformationByHandleEx(in.h,FileBasicInfo,&after,sizeof(after))&&GetFileInformationByHandleEx(in.h,FileStandardInfo,&last,sizeof(last)),"Cannot recheck image.");
  if(done!=(ULONGLONG)size.EndOfFile.QuadPart||last.EndOfFile.QuadPart!=size.EndOfFile.QuadPart||before.LastWriteTime.QuadPart!=after.LastWriteTime.QuadPart)throw Failure("Image changed while being read.");
  r.bytes=done;r.sha256=hex(hash.finish());if(!expected.empty()&&_wcsicmp(expected.c_str(),r.sha256.c_str()))throw Failure("Image SHA-256 does not match the supplied reference.",ERROR_CRC);
  r.success=true;r.message=expected.empty()?L"Read completed. SHA-256 fingerprint calculated; no reference hash was supplied.":L"Read completed. SHA-256 matches the supplied reference.";r.message+=readNote(fromDrive);progress.phase=4;
 }catch(const Failure&e){r.error=e.code;r.cancelled=e.code==ERROR_CANCELLED;std::string m=e.what();r.message.assign(m.begin(),m.end());}
 catch(const std::exception&e){r.error=ERROR_GEN_FAILURE;std::string m=e.what();r.message=L"Image reading failed: "+std::wstring(m.begin(),m.end());}
 return r;
}
} // namespace image

#ifndef IMAGE_ENGINE_TEST
#include "disk_image_ui.hpp"
#endif
