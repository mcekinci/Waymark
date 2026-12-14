#pragma once
// Waymark PE Builder: inputs and their checks. The builder ships inside Waymark (Apps\Support\X64) and takes the PE
// files from the Waymark folder it runs in, checked against WaymarkPE-payload.json written at release staging.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <setupapi.h>
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <functional>
#include <regex>
#include <string>
#include <vector>
#include "network_catalog_runtime.hpp"
#include "checked_tool_launch.hpp"
#pragma comment(lib,"setupapi.lib")
#pragma comment(lib,"version.lib")
#pragma comment(lib,"advapi32.lib")

namespace peb {
namespace fs=std::filesystem;
using network_catalog::Json;

inline const std::vector<std::wstring>& requiredFiles(){static const std::vector<std::wstring> v{
 L"WaymarkPE.exe",L"Waymark-PE-x64.exe",L"Apps/Files/X64/WaymarkFileManager.exe",L"Apps/Legacy/X64/WaymarkWdiag.exe",
 L"Apps/Support/X64/WaymarkWayBSOD.exe",L"Apps/Support/X64/WaymarkNetworkRescue.exe",L"Apps/Support/X64/WaymarkDiskImageClone.exe",
 L"Apps/Support/X64/WaymarkWindowsRecovery.exe",L"LICENSE",L"THIRD-PARTY-NOTICES.txt"};return v;}
inline const std::vector<std::wstring>& optionalFiles(){static const std::vector<std::wstring> v{L"Apps/Support/X64/WaymarkWaySense.exe",
 L"Apps/Files/X64/Archive/7z.dll",L"Apps/Files/X64/Archive/License.txt",L"Apps/Files/X64/Archive/readme.txt",L"Apps/Files/X64/Archive/SOURCE.txt"};return v;}
// Match the pinned files in release staging and the setup hash enforced by WDIAG.
inline const std::vector<std::pair<std::wstring,std::string>>& pawnioPins(){static const std::vector<std::pair<std::wstring,std::string>> v{
 {L"Apps/Legacy/X64/PawnIO/PawnIO_setup.exe","1f519a22e47187f70a1379a48ca604981c4fcf694f4e65b734aaa74a9fba3032"},
 {L"Apps/Legacy/X64/PawnIO/IntelMSR.bin","30a5a302283de1e080dfee99e686eca91d7e53e911095cb91a320fb961f1ce12"},
 {L"Apps/Legacy/X64/PawnIO/AMDFamily17.bin","dae74615761b78bdf064dfb3e136252ddcc6fc727d88f14738d0e5800d427a91"},
 {L"Apps/Legacy/X64/PawnIO/LpcIO.bin","b3896a1cab0d808fca31fe2ebcae045d59dac690da87b17c858bb8da357eb45e"},
 {L"Apps/Legacy/X64/PawnIO/SmbusI801.bin","a0f7d066e7efda28c0e754c1f52dbd8dc280d388ba8575b514a80cb67490530c"},
 {L"Apps/Legacy/X64/PawnIO/SmbusPIIX4.bin","91f9b4b1c39e3d399ce48477a89d8f6bd3e58a2241064a4daec3a1513dff56e5"},
 {L"Apps/Legacy/X64/PawnIO/COPYING-modules.txt","1e7e6bae5a5bde32f1ae5a7c37a082d1ab03cf89354f7f936ac40be9e39a6531"},
 {L"Apps/Legacy/X64/PawnIO/COPYING-driver.txt","dd3ce02338c3a48abb6ba59b48809f7108a8bd242cb0cc8be90daafa30707c28"}};return v;}
inline const std::string* pawnioPin(const std::wstring& name){for(auto& p:pawnioPins())if(p.first==name)return &p.second;return nullptr;}
inline bool listed(const std::vector<std::wstring>& v,const std::wstring& name){return std::find(v.begin(),v.end(),name)!=v.end();}
inline std::wstring widen(const std::string& s){if(s.empty())return {};int n=MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),nullptr,0);std::wstring w(size_t(n),L'\0');MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),w.data(),n);return w;}
inline std::string narrow(const std::wstring& s){if(s.empty())return {};int n=WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),nullptr,0,nullptr,nullptr);std::string out(size_t(n),'\0');WideCharToMultiByte(CP_UTF8,0,s.data(),int(s.size()),out.data(),n,nullptr,nullptr);return out;}
inline std::wstring lower(std::wstring s){for(auto& c:s)c=wchar_t(std::towlower(c));return s;}
inline DWORD attributes(const fs::path& p){return GetFileAttributesW(p.c_str());}
inline bool isFile(const fs::path& p){const DWORD a=attributes(p);return a!=INVALID_FILE_ATTRIBUTES&&!(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));}
inline bool isFolder(const fs::path& p){const DWORD a=attributes(p);return a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_DIRECTORY)&&!(a&FILE_ATTRIBUTE_REPARSE_POINT);}
inline std::string fileSha256(const fs::path& p){secure_launch::Handle h(CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr));return h?narrow(secure_launch::sha256(h.value)):std::string{};}
inline bool validVersion(const std::string& v){return std::regex_match(v,std::regex("[0-9]+(\\.[0-9]+){2,3}"));}

// ---- Payload: the PE files inside this Waymark, listed with their SHA-256 in WaymarkPE-payload.json ----
struct Manifest {std::string version;std::vector<std::pair<std::wstring,std::string>> files;};
inline bool parseManifest(const std::string& text,Manifest& m,std::wstring& error){
 m={};Json json(text);bool filesSeen=false;
 const bool ok=network_catalog::object(json,[&](const std::string& key){
  if(key=="version")return json.string(m.version);
  if(key!="files")return json.skip();
  filesSeen=true;
  return network_catalog::object(json,[&](const std::string& name){std::string hash;if(!json.string(hash))return false;m.files.push_back({widen(name),hash});return true;});
 })&&json.end();
 if(!ok||!filesSeen){error=L"The PE payload manifest (payload.json) is missing or damaged.";return false;}
 if(!validVersion(m.version)){error=L"The PE payload manifest has an invalid version.";return false;}
 for(auto& f:m.files){
  if(!listed(requiredFiles(),f.first)&&!listed(optionalFiles(),f.first)&&!pawnioPin(f.first)){error=L"Unexpected file in the PE payload manifest: "+f.first;return false;}
  if(!network_catalog::hexString(f.second,64)){error=L"Invalid SHA-256 in the PE payload manifest: "+f.first;return false;}}
 for(auto& name:requiredFiles())if(std::none_of(m.files.begin(),m.files.end(),[&](auto& f){return f.first==name;})){error=L"The PE payload is missing a required file: "+name;return false;}
 return true;}
inline bool hasPawnio(const Manifest& m){return std::all_of(pawnioPins().begin(),pawnioPins().end(),[&](auto& pin){return std::any_of(m.files.begin(),m.files.end(),[&](auto& f){return f.first==pin.first;});});}
struct PayloadFile {std::wstring name;fs::path path;std::string sha256;ULONGLONG catalogOffset=0;};
struct Payload {std::string version;std::vector<PayloadFile> files;};
// kit is the Waymark folder that holds Apps\; the builder runs from kit\Apps\Support\X64.
inline const wchar_t* manifestName(){return L"Apps\\Support\\X64\\WaymarkPE-payload.json";}
inline fs::path kitFromBuilder(const fs::path& folder){return folder.parent_path().parent_path().parent_path();}
// The PE starts the hub under two names; both are the one hub program in the runtime.
inline std::wstring sourceOf(const std::wstring& name){return name==L"WaymarkPE.exe"||name==L"Waymark-PE-x64.exe"?L"Apps\\Support\\X64\\WaymarkPE.exe":name;}
// Release staging sets this pin before the launch catalog hashes the Builder.
inline const volatile char manifestPin[]="WAYMARK-PE-MANIFEST-SHA256\n"
 "0000000000000000000000000000000000000000000000000000000000000000";
inline std::string manifestSha256(){
 std::string hash(64,'0');
 for(size_t i=0;i<hash.size();++i)hash[i]=manifestPin[sizeof(manifestPin)-65+i];
 return hash;}
inline bool readManifest(const fs::path& kit,Manifest& m,std::wstring& error,const std::string& expected=manifestSha256()){
 auto text=network_catalog::readBounded(kit/manifestName(),1024*1024);
 if(text.empty()){error=L"The Waymark PE file list was not found. Start the PE Builder from Waymark, or reinstall Waymark.";return false;}
 BCRYPT_ALG_HANDLE algorithm{};
 BYTE digest[32];
 const bool opened=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
 const bool hashed=opened&&BCryptHash(algorithm,nullptr,0,reinterpret_cast<BYTE*>(text.data()),static_cast<ULONG>(text.size()),digest,sizeof(digest))>=0;
 if(opened)BCryptCloseAlgorithmProvider(algorithm,0);
 std::string actual;
 if(hashed)for(BYTE b:digest){actual+="0123456789abcdef"[b>>4];actual+="0123456789abcdef"[b&15];}
 if(actual.empty()||actual!=expected){
  error=L"The Waymark PE manifest could not be verified. Re-extract Waymark or reinstall it from a trusted copy.";return false;}
 return parseManifest(text,m,error);}
// The launch catalog is sealed after the manifest. Check the reserved bytes against the Builder's own catalog.
inline std::string payloadSha256(const fs::path& path,ULONGLONG offset){
 if(!offset)return fileSha256(path);
 secure_launch::Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
 LARGE_INTEGER at{};at.QuadPart=static_cast<LONGLONG>(offset);
 std::string actual(checked_tools::catalogSize,'\0');DWORD read=0;
 if(!file||!SetFilePointerEx(file.value,at,nullptr,FILE_BEGIN)||
    !ReadFile(file.value,actual.data(),checked_tools::catalogSize,&read,nullptr)||
    read!=checked_tools::catalogSize||actual!=checked_tools::catalogBytes())return {};
 return narrow(secure_launch::sha256(file.value,offset,checked_tools::catalogSize));}
// Hash every payload file against the manifest; PawnIO files are included only when asked for and must also match the pins.
inline bool verifyPayload(const fs::path& kit,bool pawnio,Payload& out,std::wstring& error,const std::string& expected=manifestSha256()){
 Manifest m;if(!readManifest(kit,m,error,expected))return false;
 std::vector<checked_tools::Entry> entries;
 checked_tools::readCatalog(checked_tools::catalogBytes(),entries);
 if(pawnio&&!hasPawnio(m)){error=L"This Waymark has no PawnIO files. Turn off CPU temperatures.";return false;}
 out={m.version,{}};
 for(auto& f:m.files){
  const auto pin=pawnioPin(f.first);
  if(pin&&!pawnio)continue;
  auto relative=f.first;std::replace(relative.begin(),relative.end(),L'/',L'\\');
  const auto source=sourceOf(relative);
  const auto path=kit/source;
  const auto entry=std::find_if(entries.begin(),entries.end(),[&](const auto& e){return e.name==source;});
  const auto offset=entry==entries.end()?0:entry->offset;
  if(!isFile(path)){error=L"Missing PE payload file: "+f.first;return false;}
  if(payloadSha256(path,offset)!=f.second||(pin&&*pin!=f.second)){error=L"SHA-256 does not match for PE payload file: "+f.first;return false;}
  out.files.push_back({relative,path,f.second,offset});}
 return true;}

// ---- WIM metadata (Windows Imaging API, read only) ----
struct WimInfo {std::wstring arch,type,build;};
inline std::wstring tag(const std::wstring& xml,const std::wstring& name){
 const auto open=L"<"+name+L">",close=L"</"+name+L">";const auto a=xml.find(open);if(a==std::wstring::npos)return {};
 const auto b=xml.find(close,a);return b==std::wstring::npos?std::wstring{}:xml.substr(a+open.size(),b-a-open.size());}
inline bool parseWimXml(const std::wstring& xml,int index,WimInfo& info){
 const auto start=xml.find(L"<IMAGE INDEX=\""+std::to_wstring(index)+L"\"");if(start==std::wstring::npos)return false;
 const auto end=xml.find(L"</IMAGE>",start);const auto image=xml.substr(start,end==std::wstring::npos?std::wstring::npos:end-start);
 const auto windows=tag(image,L"WINDOWS");if(windows.empty())return false;
 info={tag(windows,L"ARCH"),tag(windows,L"INSTALLATIONTYPE"),tag(tag(windows,L"VERSION"),L"BUILD")};return true;}
struct Wimgapi {
 using Create=HANDLE(WINAPI*)(PCWSTR,DWORD,DWORD,DWORD,DWORD,PDWORD);using Info=BOOL(WINAPI*)(HANDLE,PVOID*,PDWORD);using Close=BOOL(WINAPI*)(HANDLE);
 using Temp=BOOL(WINAPI*)(HANDLE,PCWSTR);using Load=HANDLE(WINAPI*)(HANDLE,DWORD);using Extract=BOOL(WINAPI*)(HANDLE,PCWSTR,PCWSTR,DWORD);
 HMODULE module=LoadLibraryExW(L"wimgapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
 template<class T> T get(const char* name)const{return module?reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(module,name))):nullptr;}
 Create create=get<Create>("WIMCreateFile");Info info=get<Info>("WIMGetImageInformation");Close close=get<Close>("WIMCloseHandle");
 Temp temp=get<Temp>("WIMSetTemporaryPath");Load load=get<Load>("WIMLoadImage");Extract extract=get<Extract>("WIMExtractImagePath");
 ~Wimgapi(){if(module)FreeLibrary(module);}
};
inline bool wimInfo(const fs::path& path,int index,WimInfo& info,std::wstring& error){
 Wimgapi api;if(!api.create||!api.info||!api.close){error=L"The Windows Imaging API (wimgapi.dll) is not available.";return false;}
 DWORD created=0;HANDLE wim=api.create(path.c_str(),GENERIC_READ,3/*WIM_OPEN_EXISTING*/,0,0,&created);
 if(!wim||wim==INVALID_HANDLE_VALUE){error=path.wstring()+L" is not a readable Windows image (Windows error "+std::to_wstring(GetLastError())+L").";return false;}
 void* data=nullptr;DWORD size=0;bool ok=api.info(wim,&data,&size)&&data&&size>=2;
 std::wstring xml;if(ok)xml.assign(static_cast<const wchar_t*>(data),size/2);if(data)LocalFree(data);api.close(wim);
 if(!ok||!parseWimXml(xml,index,info)){error=path.wstring()+L" has no readable Windows image at index "+std::to_wstring(index)+L".";return false;}
 return true;}
// Media route: copy WinRE out of install.wim/esd index 1 without mounting it.
inline bool extractWinre(const fs::path& install,const fs::path& dest,std::wstring& error){
 Wimgapi api;if(!api.create||!api.load||!api.extract||!api.temp||!api.close){error=L"The Windows Imaging API (wimgapi.dll) is not available.";return false;}
 DWORD created=0;HANDLE wim=api.create(install.c_str(),GENERIC_READ,3,0,0,&created);
 if(!wim||wim==INVALID_HANDLE_VALUE){error=L"Windows could not open "+install.wstring()+L" (error "+std::to_wstring(GetLastError())+L").";return false;}
 const auto temp=dest.parent_path().wstring();HANDLE image=nullptr;
 bool ok=api.temp(wim,temp.c_str())&&(image=api.load(wim,1))!=nullptr&&api.extract(image,L"\\Windows\\System32\\Recovery\\Winre.wim",dest.c_str(),0);
 const DWORD code=GetLastError();if(image)api.close(image);api.close(wim);
 if(!ok)error=L"The Windows image on this media has no recovery image to copy (Windows error "+std::to_wstring(code)+L").";
 return ok;}
inline bool checkPeImage(const WimInfo& info,const fs::path& path,std::wstring& error){
 if(info.arch!=L"9"){error=L"The recovery image is not x64: "+path.wstring();return false;}
 if(!info.type.empty()&&lower(info.type)!=L"windowspe"){error=L"Index 1 is a full Windows installation, not a recovery image: "+path.wstring();return false;}
 return true;}
inline std::wstring fileBuild(const fs::path& path){
 DWORD ignored=0;const DWORD size=GetFileVersionInfoSizeW(path.c_str(),&ignored);if(!size)return {};
 std::vector<BYTE> data(size);VS_FIXEDFILEINFO* info=nullptr;UINT length=0;
 if(!GetFileVersionInfoW(path.c_str(),0,size,data.data())||!VerQueryValueW(data.data(),L"\\",reinterpret_cast<void**>(&info),&length)||length<sizeof(*info))return {};
 return std::to_wstring(HIWORD(info->dwFileVersionLS));}

// ---- Boot files: media-relative destination and where each comes from ----
struct BootFile {std::wstring to;fs::path from;};
struct Boot {std::vector<BootFile> files;fs::path etfsboot,efisys;};
// The no-prompt UEFI image boots without "Press any key"; the prompt version times out unattended (Hyper-V: "The boot loader failed").
inline fs::path uefiImage(const fs::path& folder){const auto quiet=folder/L"efisys_noprompt.bin";return GetFileAttributesW(quiet.c_str())!=INVALID_FILE_ATTRIBUTES?quiet:folder/L"efisys.bin";}
// The DVD boot files Windows keeps in %SystemRoot%\Boot (the same set MakeWinPEMedia copies from the ADK).
inline Boot localBoot(const fs::path& windows){
 const auto b=windows/L"Boot";Boot boot;
 auto add=[&](const wchar_t* to,const fs::path& from){if(isFile(from))boot.files.push_back({to,from});};
 add(L"bootmgr",b/L"PCAT"/L"bootmgr");add(L"bootmgr.efi",b/L"EFI"/L"bootmgr.efi");
 add(L"boot\\bcd",b/L"DVD"/L"PCAT"/L"BCD");add(L"boot\\boot.sdi",b/L"DVD"/L"PCAT"/L"boot.sdi");
 add(L"efi\\boot\\bootx64.efi",b/L"EFI"/L"bootmgfw.efi");add(L"efi\\microsoft\\boot\\bcd",b/L"DVD"/L"EFI"/L"BCD");
 add(L"boot\\en-us\\bootmgr.exe.mui",b/L"PCAT"/L"en-US"/L"bootmgr.exe.mui");
 add(L"efi\\boot\\en-us\\bootx64.efi.mui",b/L"EFI"/L"en-US"/L"bootmgfw.efi.mui");
 add(L"efi\\microsoft\\boot\\en-us\\bootmgfw.efi.mui",b/L"EFI"/L"en-US"/L"bootmgfw.efi.mui");
 add(L"boot\\resources\\bootres.dll",b/L"Resources"/L"bootres.dll");add(L"efi\\microsoft\\boot\\resources\\bootres.dll",b/L"Resources"/L"bootres.dll");
 std::error_code ec;
 for(fs::directory_iterator it(b/L"Fonts",ec),end;!ec&&it!=end;it.increment(ec))if(isFile(it->path())){
  const auto name=it->path().filename().wstring();boot.files.push_back({L"boot\\fonts\\"+name,it->path()});boot.files.push_back({L"efi\\microsoft\\boot\\fonts\\"+name,it->path()});}
 boot.etfsboot=b/L"DVD"/L"PCAT"/L"etfsboot.com";boot.efisys=uefiImage(b/L"DVD"/L"EFI"/L"en-US");
 return boot;}
// Windows media or the ADK Media folder: bootmgr, bootmgr.efi and everything under boot\ and efi\.
inline Boot treeBoot(const fs::path& root,const fs::path& etfsboot,const fs::path& efisys){
 Boot boot{{},etfsboot,efisys};
 for(const wchar_t* name:{L"bootmgr",L"bootmgr.efi"})if(isFile(root/name))boot.files.push_back({name,root/name});
 for(const wchar_t* top:{L"boot",L"efi"}){std::error_code ec;
  for(fs::recursive_directory_iterator it(root/top,fs::directory_options::none,ec),end;!ec&&it!=end;it.increment(ec)){
   if(attributes(it->path())&FILE_ATTRIBUTE_REPARSE_POINT){if(it->is_directory(ec))it.disable_recursion_pending();continue;}
   if(isFile(it->path()))boot.files.push_back({fs::relative(it->path(),root,ec).wstring(),it->path()});}}
 return boot;}
inline bool containsWide(const std::string& bytes,const std::wstring& text){
 for(size_t offset:{size_t(0),size_t(1)}){if(bytes.size()<offset+2)break;std::wstring wide((bytes.size()-offset)/2,L'\0');memcpy(wide.data(),bytes.data()+offset,wide.size()*2);if(lower(wide).find(lower(text))!=std::wstring::npos)return true;}
 return false;}
inline const BootFile* bootFile(const Boot& b,const std::wstring& to){for(auto& f:b.files)if(lower(f.to)==to)return &f;return nullptr;}
inline bool checkBoot(const Boot& b,std::wstring& error){
 for(const wchar_t* need:{L"bootmgr",L"boot\\bcd",L"boot\\boot.sdi",L"efi\\boot\\bootx64.efi",L"efi\\microsoft\\boot\\bcd"})
  if(!bootFile(b,need)){error=std::wstring(L"A Windows boot file is missing: ")+need;return false;}
 if(!isFile(b.etfsboot)||!isFile(b.efisys)){error=L"The CD boot images (etfsboot.com and efisys.bin) were not found.";return false;}
 for(const wchar_t* store:{L"boot\\bcd",L"efi\\microsoft\\boot\\bcd"}){
  const auto bytes=network_catalog::readBounded(bootFile(b,store)->from,4*1024*1024);
  if(!containsWide(bytes,L"\\sources\\boot.wim")||!containsWide(bytes,L"\\boot\\boot.sdi")){error=std::wstring(L"The boot store ")+store+L" does not start \\sources\\boot.wim. Use other Windows media.";return false;}}
 return true;}

// ---- Sources ----
enum class Kind {Recovery,Media,Adk};
struct Source {Kind kind=Kind::Recovery;fs::path image,dism;Boot boot;std::wstring build,bootBuild;std::vector<fs::path> packages;};
inline fs::path windowsFolder(){wchar_t p[MAX_PATH]{};const UINT n=GetWindowsDirectoryW(p,MAX_PATH);return n&&n<MAX_PATH?fs::path(p):fs::path{};}
inline fs::path systemDism(){return windowsFolder()/L"System32"/L"dism.exe";}
inline std::wstring note(const Source& s){
 if(s.build.empty()||s.bootBuild.empty())return L"The image and boot file builds could not be compared.";
 return s.build==s.bootBuild?L"":L"The image build "+s.build+L" differs from the boot files' build "+s.bootBuild+L". Prefer matching builds.";}
inline std::wstring parseReagentc(const std::wstring& report){
 std::wsmatch m;static const std::wregex location(L"\\\\\\\\\\?\\\\GLOBALROOT\\\\device\\\\harddisk\\d+\\\\partition\\d+\\\\[^\\r\\n]+",std::regex::icase);
 if(!std::regex_search(report,m,location))return {};auto path=m.str();while(!path.empty()&&std::iswspace(path.back()))path.pop_back();return path;}
using Run=std::function<DWORD(const std::wstring& commandLine,std::string& output)>;
inline bool recoverySource(const Run& run,Source& s,std::wstring& error){
 s={};s.kind=Kind::Recovery;s.dism=systemDism();std::string report;
 const auto reagentc=L"\""+(windowsFolder()/L"System32"/L"reagentc.exe").wstring()+L"\" /info";
 const auto location=run(reagentc,report)==0?parseReagentc(widen(report)):std::wstring{};
 if(!location.empty())s.image=fs::path(location)/L"Winre.wim";
 else if(isFile(windowsFolder()/L"System32"/L"Recovery"/L"Winre.wim"))s.image=windowsFolder()/L"System32"/L"Recovery"/L"Winre.wim"; // recovery turned off moves it here
 else{error=L"This PC has no Windows Recovery image. Choose Windows media instead.";return false;}
 WimInfo info;if(!wimInfo(s.image,1,info,error)||!checkPeImage(info,s.image,error))return false;
 s.build=info.build;s.boot=localBoot(windowsFolder());s.bootBuild=fileBuild(windowsFolder()/L"Boot"/L"EFI"/L"bootmgfw.efi");
 return checkBoot(s.boot,error);}
inline bool mediaSource(const fs::path& root,Source& s,std::wstring& error){
 s={};s.kind=Kind::Media;s.dism=systemDism();
 for(const wchar_t* name:{L"install.wim",L"install.esd"})if(isFile(root/L"sources"/name)){s.image=root/L"sources"/name;break;}
 if(s.image.empty()){error=L"No Windows image (sources\\install.wim or install.esd) on "+root.wstring()+L". Choose a Windows 10 or 11 x64 USB stick or mounted ISO.";return false;}
 WimInfo info;if(!wimInfo(s.image,1,info,error))return false;
 if(info.arch!=L"9"){error=L"The Windows media is not x64.";return false;}
 if(lower(info.type)==L"windowspe"){error=L"Choose Windows installation media, not a Windows PE disc.";return false;}
 s.build=info.build;s.boot=treeBoot(root,root/L"boot"/L"etfsboot.com",uefiImage(root/L"efi"/L"microsoft"/L"boot"));
 if(const auto f=bootFile(s.boot,L"efi\\boot\\bootx64.efi"))s.bootBuild=fileBuild(f->from);
 return checkBoot(s.boot,error);}
inline fs::path adkRoot(){
 wchar_t value[MAX_PATH]{};DWORD size=sizeof(value);
 if(RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots",L"KitsRoot10",RRF_RT_REG_SZ|RRF_SUBKEY_WOW6432KEY,nullptr,value,&size)==ERROR_SUCCESS){
  const auto root=fs::path(value)/L"Assessment and Deployment Kit";if(isFolder(root))return root;}
 return {};}
// Fallback for this version: an installed ADK's WinPE with the two optional components the Python builder adds.
inline bool adkSource(const fs::path& root,Source& s,std::wstring& error){
 s={};s.kind=Kind::Adk;const auto pe=root/L"Windows Preinstallation Environment"/L"amd64",oscdimg=root/L"Deployment Tools"/L"amd64"/L"Oscdimg";
 s.image=pe/L"en-us"/L"winpe.wim";s.dism=root/L"Deployment Tools"/L"amd64"/L"DISM"/L"dism.exe";
 if(root.empty()||!isFile(s.image)||!isFile(s.dism)){error=L"The Windows ADK with the Windows PE add-on was not found.";return false;}
 for(const wchar_t* name:{L"WinPE-WMI",L"WinPE-SecureStartup"}){
  for(const auto& cab:{pe/L"WinPE_OCs"/(std::wstring(name)+L".cab"),pe/L"WinPE_OCs"/L"en-us"/(std::wstring(name)+L"_en-us.cab")}){
   if(!isFile(cab)){error=L"The ADK is missing "+cab.filename().wstring()+L".";return false;}s.packages.push_back(cab);}}
 WimInfo info;if(!wimInfo(s.image,1,info,error)||!checkPeImage(info,s.image,error))return false;
 s.build=info.build;s.boot=treeBoot(pe/L"Media",oscdimg/L"etfsboot.com",uefiImage(oscdimg));
 if(const auto f=bootFile(s.boot,L"efi\\boot\\bootx64.efi"))s.bootBuild=fileBuild(f->from);
 return checkBoot(s.boot,error);}

// ---- Network drivers ----
inline std::wstring readText(const fs::path& path){
 const auto raw=network_catalog::readBounded(path,16*1024*1024);
 if(raw.size()>=2&&(BYTE(raw[0])==0xFF&&BYTE(raw[1])==0xFE)){std::wstring w((raw.size()-2)/2,L'\0');memcpy(w.data(),raw.data()+2,w.size()*2);return w;}
 if(raw.size()>=2&&(BYTE(raw[0])==0xFE&&BYTE(raw[1])==0xFF)){std::wstring w((raw.size()-2)/2,L'\0');for(size_t i=0;i<w.size();++i)w[i]=wchar_t((BYTE(raw[2+2*i])<<8)|BYTE(raw[3+2*i]));return w;}
 const size_t skip=raw.size()>=3&&raw.compare(0,3,"\xEF\xBB\xBF")==0?3:0;return widen(raw.substr(skip));}
// Port of driver_supports_x64: a generic or amd64 [Manufacturer]/DefaultInstall decoration, else the catalog decoration.
inline bool infSupportsX64(std::wstring text){
 text=std::regex_replace(text,std::wregex(L"\\\\\\r?\\n"),L"");
 static const std::wregex arch(L"\\bnt(amd64|x86|arm64|arm|ia64)(?=[.,\"\\s]|$)"),extra(L"\\.(services|hw|coinstallers)\\b"),bare(L",\\s*\"?nt(?=[.,\"]|$)");
 std::vector<std::wstring> found;bool generic=false;std::wstring section;
 auto collect=[&](const std::wstring& s){size_t n=0;for(std::wsregex_iterator it(s.begin(),s.end(),arch),end;it!=end;++it,++n)found.push_back((*it)[1]);return n;};
 size_t start=0;
 while(start<=text.size()){
  auto stop=text.find(L'\n',start);if(stop==std::wstring::npos)stop=text.size();
  auto line=text.substr(start,stop-start);start=stop+1;
  line=line.substr(0,line.find(L';'));
  while(!line.empty()&&std::iswspace(line.back()))line.pop_back();while(!line.empty()&&std::iswspace(line.front()))line.erase(0,1);
  line=lower(line);while(!line.empty()&&line.front()==L'"')line.erase(0,1);while(!line.empty()&&line.back()==L'"')line.pop_back();
  if(!line.empty()&&line.front()==L'['){
   section=line;section.erase(std::remove(section.begin(),section.end(),L'['),section.end());section.erase(std::remove(section.begin(),section.end(),L']'),section.end());
   while(!section.empty()&&std::iswspace(section.back()))section.pop_back();while(!section.empty()&&std::iswspace(section.front()))section.erase(0,1);
   if(section.rfind(L"defaultinstall",0)==0&&!std::regex_search(section,extra))generic|=collect(section)==0;}
  else if(section==L"manufacturer"&&line.find(L'=')!=std::wstring::npos){
   const auto value=line.substr(line.find(L'=')+1);collect(value);generic|=value.find(L',')==std::wstring::npos||std::regex_search(value,bare);}
  if(stop==text.size())break;}
 if(found.empty()&&!generic){
  static const std::wregex catalog(L"^\\s*catalogfile\\.nt(amd64|x86|arm64|arm|ia64)\\s*=");std::wsmatch m;
  const auto low=lower(text);for(size_t at=0;at<=low.size();){auto stop=low.find(L'\n',at);if(stop==std::wstring::npos)stop=low.size();const auto line=low.substr(at,stop-at);at=stop+1;if(std::regex_search(line,m,catalog))found.push_back(m[1]);}}
 return found.empty()||generic||std::find(found.begin(),found.end(),L"amd64")!=found.end();}
inline bool infSigned(const fs::path& inf){
 SP_ALTPLATFORM_INFO_V2 platform{};platform.cbSize=sizeof(platform);platform.Platform=VER_PLATFORM_WIN32_NT;platform.MajorVersion=10;platform.MinorVersion=0;platform.ProcessorArchitecture=PROCESSOR_ARCHITECTURE_AMD64;
 SP_INF_SIGNER_INFO_W signer{};signer.cbSize=sizeof(signer);
 return SetupVerifyInfFileW(inf.c_str(),reinterpret_cast<PSP_ALTPLATFORM_INFO>(&platform),&signer)!=FALSE;}
struct DriverInput {fs::path path;bool recurse=false;};
struct DriverFolder {fs::path folder;size_t infs=0,accepted=0;std::vector<DriverInput> inputs;};
template<class Signed=decltype(&infSigned)> inline DriverFolder inspectDrivers(const fs::path& folder,Signed isSigned=&infSigned){
 DriverFolder out{folder};std::vector<fs::path> accepted;bool recurse=true;std::error_code ec;
 for(fs::recursive_directory_iterator it(folder,fs::directory_options::none,ec),end;!ec&&it!=end;it.increment(ec)){
  const DWORD a=attributes(it->path());
  if(a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_REPARSE_POINT)){if(a&FILE_ATTRIBUTE_DIRECTORY){it.disable_recursion_pending();recurse=false;}else if(lower(it->path().extension().wstring())==L".inf")++out.infs;continue;}
  if(lower(it->path().extension().wstring())!=L".inf"||!isFile(it->path()))continue;
  ++out.infs;if(infSupportsX64(readText(it->path()))&&isSigned(it->path()))accepted.push_back(it->path());}
 out.accepted=accepted.size();
 // Point DISM at individual INFs for a mixed folder so /Recurse cannot add skipped packages.
 if(!accepted.empty()&&recurse&&accepted.size()==out.infs)out.inputs.push_back({folder,true});
 else for(auto& p:accepted)out.inputs.push_back({p,false});
 return out;}
// Completed WayNet Catalog packages: where WayNet saves them, Local AppData and Waymark-Data beside the Waymark that started
// the builder (WAYMARK_OWNER_EXE, set by the portable launchers).
inline std::vector<fs::path> catalogPackages(){
 const std::vector<fs::path> roots{network_catalog::portableData(),network_catalog::localData()};
 std::vector<fs::path> found;
 for(auto& data:roots){
  if(data.empty())continue;const auto folder=network_catalog::packRoot(data)/L"X64";
  bool linked=false;for(auto& p:{data,data/L"Drivers",folder.parent_path(),folder})if(attributes(p)!=INVALID_FILE_ATTRIBUTES&&(attributes(p)&FILE_ATTRIBUTE_REPARSE_POINT))linked=true;
  if(linked||!isFolder(folder))continue;std::error_code ec;
  for(fs::directory_iterator it(folder,ec),end;!ec&&it!=end;it.increment(ec)){
   const auto package=it->path();if(package.filename().wstring().rfind(L"Catalog-",0)!=0||!isFolder(package)||!isFile(package/L"PROVENANCE.json"))continue;
   Json json(network_catalog::readBounded(package/L"PROVENANCE.json",1024*1024));std::string origin;
   if(!network_catalog::object(json,[&](const std::string& key){return key=="origin"?json.string(origin):json.skip();})||origin!="catalog")continue;
   const auto canonical=fs::weakly_canonical(package,ec);
   if(std::none_of(found.begin(),found.end(),[&](const fs::path& p){return lower(p.wstring())==lower(canonical.wstring());}))found.push_back(canonical);}}
 return found;}

// ---- Folders under %LOCALAPPDATA%\Waymark (the only trace on the PC) ----
inline fs::path localFolder(std::initializer_list<const wchar_t*> parts,std::wstring& error){
 auto folder=network_catalog::localData();if(folder.empty()){error=L"Local AppData is not available.";return {};}
 const auto base=folder.parent_path();if(!isFolder(base)){error=L"Local AppData is not available.";return {};}
 std::vector<fs::path> chain{folder};for(auto p:parts){folder/=p;chain.push_back(folder);}
 for(auto& p:chain){CreateDirectoryW(p.c_str(),nullptr);if(!isFolder(p)){error=L"Waymark could not use "+p.wstring()+L" (missing or redirected).";return {};}}
 return folder;}
// A driver folder the technician picked: a WayNet pack elsewhere or their own drivers, with the same checks as a found pack.
template<class Signed=decltype(&infSigned)> inline bool pickedDrivers(const fs::path& folder,DriverFolder& out,std::wstring& error,Signed isSigned=&infSigned){
 out={folder};if(!isFolder(folder)){error=L"This folder is a link or is not available. Choose the real folder.";return false;}
 out=inspectDrivers(folder,isSigned);if(out.inputs.empty()){error=L"No signed x64 network drivers in this folder.";return false;}
 return true;}
// The last picked folder, kept in %LOCALAPPDATA%\Waymark\PEBuilder (rememberDrivers).
inline fs::path rememberedDrivers(){const auto local=network_catalog::localData();if(local.empty())return {};
 const auto text=network_catalog::readBounded(local/L"PEBuilder"/L"driver-folder.txt",64*1024);return text.empty()?fs::path{}:fs::path(widen(text));}
inline ULONGLONG freeBytes(const fs::path& p){ULARGE_INTEGER free{};return GetDiskFreeSpaceExW(p.c_str(),&free,nullptr,nullptr)?free.QuadPart:0;}
inline constexpr ULONGLONG workSpace=8ull<<30;
inline std::wstring isoName(const std::string& version){return L"Waymark-PE-"+widen(version)+L"-x64.iso";}
}
