#pragma once
// Waymark PE Builder: write the staged media as an ISO with Windows' own IMAPI2FS (ISO 9660 + Joliet + UDF, El Torito
// BIOS and UEFI entries), then read it back with our own check before publishing it without overwriting anything.
#include "pe_builder_service.hpp"
#include <imapi2fs.h>
#include <shlwapi.h>
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"oleaut32.lib")
#pragma comment(lib,"shlwapi.lib")

namespace peb {
template<class T> struct Com {T* p=nullptr;~Com(){if(p)p->Release();}T* operator->()const{return p;}T** operator&(){return &p;}};
inline std::wstring hresult(HRESULT hr){wchar_t text[16];swprintf_s(text,L"0x%08lX",static_cast<unsigned long>(hr));return text;}
inline bool bootOptions(const fs::path& file,PlatformId platform,IBootOptions** out,std::wstring& error){
 Com<IBootOptions> options;Com<IStream> stream;HRESULT hr=CoCreateInstance(__uuidof(BootOptions),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&options));
 if(SUCCEEDED(hr))hr=SHCreateStreamOnFileEx(file.c_str(),STGM_READ|STGM_SHARE_DENY_WRITE,0,FALSE,nullptr,&stream);
 if(SUCCEEDED(hr))hr=options->AssignBootImage(stream.p);
 if(SUCCEEDED(hr))hr=options->put_PlatformId(platform);
 if(SUCCEEDED(hr))hr=options->put_Emulation(EmulationNone);
 if(FAILED(hr)){error=L"Windows could not use the boot image "+file.wstring()+L" ("+hresult(hr)+L").";return false;}
 *out=options.p;options.p=nullptr;return true;}
// Writes to the caller's new temporary file. COM must be initialised on this thread.
inline bool writeIso(const fs::path& media,const Boot& boot,HANDLE out,const std::atomic<bool>& cancel,std::wstring& error,const std::function<void(int)>& permille){
 Com<IFileSystemImage> image;Com<IFileSystemImage2> image2;Com<IFsiDirectoryItem> root;Com<IBootOptions> bios,uefi;Com<IFileSystemImageResult> result;Com<IStream> stream;
 HRESULT hr=CoCreateInstance(__uuidof(MsftFileSystemImage),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&image));
 if(SUCCEEDED(hr))hr=image->ChooseImageDefaultsForMediaType(IMAPI_MEDIA_TYPE_DVDPLUSR_DUALLAYER);
 if(SUCCEEDED(hr))hr=image->put_FileSystemsToCreate(static_cast<FsiFileSystems>(FsiFileSystemISO9660|FsiFileSystemJoliet|FsiFileSystemUDF));
 BSTR label=SysAllocString(L"WAYMARK_PE");if(SUCCEEDED(hr))hr=image->put_VolumeName(label);SysFreeString(label);
 if(SUCCEEDED(hr))hr=image->get_Root(&root);
 BSTR folder=SysAllocString(media.c_str());if(SUCCEEDED(hr))hr=root->AddTree(folder,VARIANT_FALSE);SysFreeString(folder);
 if(FAILED(hr)){error=L"Windows could not lay out the ISO ("+hresult(hr)+L").";return false;}
 if(!bootOptions(boot.etfsboot,PlatformX86,&bios,error)||!bootOptions(boot.efisys,PlatformEFI,&uefi,error))return false;
 hr=image->QueryInterface(IID_PPV_ARGS(&image2));
 if(SUCCEEDED(hr)){
  SAFEARRAY* entries=SafeArrayCreateVector(VT_VARIANT,0,2);hr=entries?S_OK:E_OUTOFMEMORY;
  IBootOptions* both[]={bios.p,uefi.p};
  for(LONG i=0;SUCCEEDED(hr)&&i<2;++i){VARIANT v;VariantInit(&v);v.vt=VT_DISPATCH;v.pdispVal=both[i];hr=SafeArrayPutElement(entries,&i,&v);}
  if(SUCCEEDED(hr))hr=image2->put_BootImageOptionsArray(entries);
  if(entries)SafeArrayDestroy(entries);}
 if(SUCCEEDED(hr))hr=image->CreateResultImage(&result);
 if(SUCCEEDED(hr))hr=result->get_ImageStream(&stream);
 LONG blocks=0,blockSize=2048;if(SUCCEEDED(hr)){result->get_TotalBlocks(&blocks);result->get_BlockSize(&blockSize);}
 if(FAILED(hr)){error=L"Windows could not build the ISO ("+hresult(hr)+L").";return false;}
 const ULONGLONG total=ULONGLONG(blocks)*ULONGLONG(blockSize);ULONGLONG done=0;std::vector<BYTE> buffer(1<<20);
 for(;;){
  if(cancel){error=L"The build was cancelled. Nothing was written.";return false;}
  ULONG got=0;hr=stream->Read(buffer.data(),ULONG(buffer.size()),&got);
  if(FAILED(hr)){error=L"Reading the ISO from Windows failed ("+hresult(hr)+L").";return false;}
  if(!got)break;
  DWORD wrote=0;if(!WriteFile(out,buffer.data(),got,&wrote,nullptr)||wrote!=got){error=L"Writing the ISO failed (Windows error "+std::to_wstring(GetLastError())+L"). Check free space on the output drive.";return false;}
  done+=got;if(permille&&total)permille(int(std::min<ULONGLONG>(1000,done*1000/total)));}
 if(!FlushFileBuffers(out)){error=L"Writing the ISO failed (Windows error "+std::to_wstring(GetLastError())+L").";return false;}
 return true;}

// Independent read-back: ISO 9660 descriptors, UDF recognition, the El Torito catalog with a BIOS and a UEFI
// no-emulation entry, extents inside the file, and the boot images byte for byte.
struct Reader {HANDLE h;ULONGLONG size;
 bool read(ULONGLONG offset,void* to,DWORD n)const{if(offset>size||n>size-offset)return false;OVERLAPPED at{};at.Offset=DWORD(offset);at.OffsetHigh=DWORD(offset>>32);DWORD got=0;return ReadFile(h,to,n,&got,&at)&&got==n;}};
inline DWORD le32(const BYTE* p){return DWORD(p[0])|DWORD(p[1])<<8|DWORD(p[2])<<16|DWORD(p[3])<<24;}
inline WORD le16(const BYTE* p){return WORD(p[0]|p[1]<<8);}
inline bool sameBytes(const Reader& iso,DWORD sector,const fs::path& file){
 const auto bytes=network_catalog::readBounded(file,64*1024*1024);if(bytes.empty())return false;
 std::string image(bytes.size(),'\0');return iso.read(ULONGLONG(sector)*2048,image.data(),DWORD(image.size()))&&image==bytes;}
inline bool checkIso(HANDLE file,const Boot& boot,std::wstring& error){
 LARGE_INTEGER size{};
 if(!GetFileSizeEx(file,&size)){error=L"The ISO could not be opened to check it.";return false;}
 const Reader iso{file,ULONGLONG(size.QuadPart)};BYTE s[2048];bool primary=false,udf=false;DWORD catalog=0;int terminator=-1;
 for(int n=16;n<64;++n){
  if(!iso.read(ULONGLONG(n)*2048,s,2048))break;
  if(terminator<0&&!memcmp(s+1,"CD001",5)){
   if(s[0]==1){primary=le16(s+128)==2048&&ULONGLONG(le32(s+80))*2048<=iso.size;}
   else if(s[0]==0&&!memcmp(s+7,"EL TORITO SPECIFICATION",23))catalog=le32(s+0x47);
   else if(s[0]==255)terminator=n;continue;}
  if(!memcmp(s+1,"NSR02",5)||!memcmp(s+1,"NSR03",5))udf=true;}
 if(!primary||terminator<0){error=L"The ISO has no valid ISO 9660 volume.";return false;}
 if(!udf){error=L"The ISO has no UDF file system.";return false;}
 if(!catalog||!iso.read(ULONGLONG(catalog)*2048,s,2048)){error=L"The ISO has no El Torito boot catalog.";return false;}
 WORD sum=0;for(int i=0;i<32;i+=2)sum=WORD(sum+le16(s+i));
 if(s[0]!=1||s[30]!=0x55||s[31]!=0xAA||sum!=0){error=L"The ISO boot catalog is damaged.";return false;}
 const auto entry=[&](const BYTE* e,DWORD& rba){if(e[0]!=0x88||(e[1]&0x0F)!=0)return false;rba=le32(e+8);return true;};
 DWORD biosRba=0,uefiRba=0,rba=0;bool bios=false,uefi=false;
 if(entry(s+32,rba)){if(s[1]==0){bios=true;biosRba=rba;}else if(s[1]==0xEF){uefi=true;uefiRba=rba;}}
 for(int at=64;at+32<=2048&&(s[at]==0x90||s[at]==0x91);){
  const BYTE platform=s[at+1];const WORD count=le16(s+at+2);const bool last=s[at]==0x91;at+=32;
  for(WORD i=0;i<count&&at+32<=2048;++i,at+=32){DWORD found=0;if(entry(s+at,found)){if(platform==0xEF&&!uefi){uefi=true;uefiRba=found;}else if(platform==0&&!bios){bios=true;biosRba=found;}}}
  if(last)break;}
 if(!bios||!uefi){error=std::wstring(L"The ISO is missing its ")+(bios?L"UEFI":L"BIOS")+L" boot entry.";return false;}
 if(!sameBytes(iso,biosRba,boot.etfsboot)||!sameBytes(iso,uefiRba,boot.efisys)){error=L"The ISO boot images do not match the boot files.";return false;}
 return true;}
inline bool checkIso(const fs::path& path,const Boot& boot,std::wstring& error){
 secure_launch::Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));
 return checkIso(file.value,boot,error);}

struct IsoTemporary {
 secure_launch::Handle file;
 bool published=false;
 ~IsoTemporary(){if(file&&!published){FILE_DISPOSITION_INFO remove{TRUE};SetFileInformationByHandle(file.value,FileDispositionInfo,&remove,sizeof(remove));}}
};

// Write, check, hash and publish. The ISO name never replaces an existing file.
inline Outcome makeIso(const fs::path& media,const Boot& boot,const fs::path& target,const std::atomic<bool>& cancel,const Report& report,const std::function<void(int)>& permille={}){
 Outcome o;if(isFile(target)||attributes(target)!=INVALID_FILE_ATTRIBUTES){o.error=L"The ISO already exists: "+target.wstring()+L". Choose another folder.";return o;}
 const auto cancelled=[](){Outcome stopped;stopped.cancelled=true;stopped.error=L"The build was cancelled. Nothing was written.";return stopped;};
 if(cancel)return cancelled();
 std::error_code ec;const auto destination=fs::absolute(target,ec);
 if(ec){o.error=L"Could not locate the output folder for "+target.wstring()+L".";return o;}
 GUID id{};wchar_t name[40]{};
 if(FAILED(CoCreateGuid(&id))||!StringFromGUID2(id,name,_countof(name))){o.error=L"Could not name the temporary ISO file.";return o;}
 const auto partial=destination.parent_path()/(std::wstring(L"Waymark-PE-")+name+L".partial");
 report(Write,L"Writing the ISO");
 // Keep the same handle through writing, checking, publishing, and any cleanup.
 IsoTemporary temporary{secure_launch::Handle(CreateFileW(partial.c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
  FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr))};
 if(!temporary.file){o.error=L"Could not create "+partial.wstring()+L" (Windows error "+std::to_wstring(GetLastError())+L").";return o;}
 const HANDLE file=temporary.file.value;
 if(!writeIso(media,boot,file,cancel,o.error,permille)){o.cancelled=cancel.load();return o;}
 report(Verify,L"Checking the ISO");
 if(cancel)return cancelled();
 if(!checkIso(file,boot,o.error))return o;
 o.sha256=narrow(secure_launch::sha256(file));
 if(o.sha256.empty()){o.error=L"Could not calculate the ISO's SHA-256.";return o;}
 const auto nameBytes=destination.native().size()*sizeof(wchar_t);
 std::vector<BYTE> rename(sizeof(FILE_RENAME_INFO)+nameBytes);
 auto* info=reinterpret_cast<FILE_RENAME_INFO*>(rename.data());
 info->ReplaceIfExists=FALSE;
 info->FileNameLength=DWORD(nameBytes);
 memcpy(info->FileName,destination.c_str(),nameBytes);
 if(cancel)return cancelled();
 if(!SetFileInformationByHandle(file,FileRenameInfo,info,DWORD(rename.size()))){
  o.error=L"The ISO could not be saved as "+target.wstring()+L" (Windows error "+std::to_wstring(GetLastError())+L").";return o;}
 temporary.published=true;
 o.ok=true;o.iso=target;return o;}
}
