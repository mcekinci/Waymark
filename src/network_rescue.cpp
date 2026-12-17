#define UNICODE
#define _UNICODE
#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <devguid.h>
#include <shellapi.h>
#include <shlobj.h>
#include <filesystem>
#include <string>
#include <vector>
#include <set>
#include <sstream>
#include <iostream>
#include <fstream>
#include <algorithm>
#include <cassert>
#include <memory>
#include <functional>
#include <cctype>
#include <cwctype>
#include "native_ui.hpp"
#include "tool_links.hpp"
#include "grouped_list.hpp"
#include "network_filter.hpp"
#include "network_windows.hpp"
#include "network_import.hpp"
#include <thread>
#include <mutex>
#include "network_driver_mode.hpp"
#include "packed_runtime.hpp"
#include "network_catalog_download.hpp"
#include "bench_log.hpp"
#include <atomic>
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"setupapi.lib")
#pragma comment(lib,"cfgmgr32.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"uuid.lib")
namespace fs=std::filesystem;
using net_windows::ioPath;
using net_windows::plainPath;
static bool peSession();
static std::wstring localFolder(){
 return net_windows::environment(L"LOCALAPPDATA");
}
static bool equal(const std::wstring&a,const std::wstring&b){return _wcsicmp(a.c_str(),b.c_str())==0;}
static std::vector<std::wstring> multi(const wchar_t*p,size_t n){std::vector<std::wstring> r;size_t i=0;while(i<n&&p[i]){size_t s=i;while(i<n&&p[i])++i;if(i==n)return {};r.emplace_back(p+s,i-s);++i;}return r;}
static bool repairable(ULONG problem){return problem!=0&&problem!=CM_PROB_DISABLED&&problem!=CM_PROB_NEED_RESTART;}
static std::wstring quote(const std::wstring&s){std::wstring r=L"\"";size_t slash=0;for(wchar_t c:s){if(c==L'\\'){++slash;continue;}if(c==L'\"')r.append(slash*2+1,L'\\');else r.append(slash,L'\\');slash=0;r+=c;}r.append(slash*2,L'\\');return r+L"\"";}
static std::wstring nativeArch(){SYSTEM_INFO s{};GetNativeSystemInfo(&s);switch(s.wProcessorArchitecture){case PROCESSOR_ARCHITECTURE_AMD64:return L"X64";case PROCESSOR_ARCHITECTURE_INTEL:return L"X86";case PROCESSOR_ARCHITECTURE_ARM64:return L"ARM64";}return L"Unsupported";}
static bool nativeBinary(){
#ifdef _M_X64
return nativeArch()==L"X64";
#elif defined(_M_IX86)
return nativeArch()==L"X86";
#elif defined(_M_ARM64)
return nativeArch()==L"ARM64";
#endif
}
static bool supportedWindows(){OSVERSIONINFOW v{};v.dwOSVersionInfoSize=sizeof(v);using GetVer=LONG(WINAPI*)(OSVERSIONINFOW*);auto get=reinterpret_cast<GetVer>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));return get&&get(&v)==0&&v.dwMajorVersion>=10;}
static fs::path executable(){
 std::wstring path(MAX_PATH,L'\0');
 for(;;){
  const DWORD used=GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()));
  if(!used)return {};
  if(used<path.size()){path.resize(used);return plainPath(path);}
  if(path.size()>=32768)return {};
  path.resize((std::min)(path.size()*2,size_t(32768)));
 }
}
#ifdef NETWORK_RESCUE_TEST
static fs::path testRoot;
#endif
static fs::path driverRoot(){
#ifdef NETWORK_RESCUE_TEST
if(!testRoot.empty())return testRoot;
#endif
return executable().parent_path().parent_path().parent_path().parent_path()/L"Drivers"/L"Network"/nativeArch();}
static fs::path runtimeRoot(){return executable().parent_path().parent_path().parent_path().parent_path();}
static std::vector<fs::path> driverRoots(){
 std::vector<fs::path> roots{driver_import::absolutePath(driverRoot())};
#ifdef NETWORK_RESCUE_TEST
 if(!testRoot.empty())return roots;
#endif
 const auto removable=peSession()?fs::path{}:network_catalog::portableData();
 for(const auto& data:{removable,network_catalog::localData()}){
  if(data.empty())continue;
  const auto root=driver_import::absolutePath(network_catalog::packRoot(data)/nativeArch());
  if(std::find(roots.begin(),roots.end(),root)==roots.end())roots.push_back(root);
 }
 if(!peSession()){
  const auto shared=network_catalog::sharedSource();
  if(!shared.empty())roots.push_back(driver_import::absolutePath(shared/nativeArch()));
 }
 return roots;
}
static std::wstring property(HDEVINFO h,SP_DEVINFO_DATA&d,DWORD p){std::vector<BYTE>b(65536);DWORD t=0,n=0;if(!SetupDiGetDeviceRegistryPropertyW(h,&d,p,&t,b.data(),(DWORD)b.size(),&n)||t!=REG_SZ||n<2||n>b.size())return L"";b[n-1]=0;b[n-2]=0;return reinterpret_cast<wchar_t*>(b.data());}
static std::vector<std::wstring> ids(HDEVINFO h,SP_DEVINFO_DATA&d){std::vector<BYTE>b(65536);DWORD t=0,n=0;if(!SetupDiGetDeviceRegistryPropertyW(h,&d,SPDRP_HARDWAREID,&t,b.data(),(DWORD)b.size(),&n)||t!=REG_MULTI_SZ||n>b.size())return {};return multi(reinterpret_cast<wchar_t*>(b.data()),n/2);}
struct Package {fs::path inf;std::wstring signer;unsigned healthyCompatible=0;bool windows=false,builtIn=false;std::wstring version,provider,date,origin;fs::path root;bool microsoft=false;};
struct Device {std::wstring name,instance;std::vector<std::wstring> hardware;ULONG problem=0;bool network=false;net_windows::Installed driver;std::wstring explanation,previous;std::optional<Package> upgrade;};
static std::string utf8(const std::wstring& s);
static bool strictlyNewer(const std::wstring& oldVersion,const std::wstring& oldDate,const std::wstring& version,const std::wstring& date){
 const auto old=home_updates::versionParts(utf8(oldVersion)),next=home_updates::versionParts(utf8(version));
 return old&&next&&(*next>*old||(*next==*old&&!oldDate.empty()&&date>oldDate));
}
static bool microsoftInf(const fs::path& inf,const SP_INF_SIGNER_INFO_W& signer){
 fs::path catalog=signer.CatalogFile;
 if(catalog.empty())return false;
 if(!catalog.is_absolute())catalog=inf.parent_path()/catalog;
 return network_catalog::microsoftSignature(catalog);
}
static std::wstring driverIdentity(const net_windows::Installed& driver){
 auto identity=driver.provider;
 if(!driver.version.empty())identity+=(identity.empty()?L"":L" ")+driver.version;
 if(!driver.date.empty())identity+=(identity.empty()?L"":L", ")+driver.date;
 return identity.empty()?driver.inf:identity;
}
static std::wstring healthyReason(const net_windows::Installed& driver){
 const auto identity=driverIdentity(driver);
 return identity.empty()?L"Windows reports a working adapter. Nothing to install.":
  L"Working driver installed ("+identity+L"). Nothing to install.";
}
static std::wstring packageNotice(bool prepareFailed,bool hasBundle){
 if(prepareFailed)return L"Waymark's own driver packages could not be prepared, so only Windows' drivers were searched. Scan devices tries again; check the free space on this PC's drive.";
 return hasBundle?L"Only signed network and Bluetooth drivers that name the adapter's exact hardware ID are offered.":
  L"This build has no bundled driver packs. Use Add drivers… to load a vendor package.";
}
static secure_launch::Handle createInstallLog(const fs::path& local,const fs::path& name){
 if(!local.is_absolute()||local.root_name().native().size()!=2||name.has_parent_path())return secure_launch::Handle();
 std::vector<secure_launch::Handle> parents;
 auto path=local.root_path();
 const auto hold=[&](const fs::path& folder){
  secure_launch::Handle pin(CreateFileW(ioPath(folder).c_str(),0,
      FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
  BY_HANDLE_FILE_INFORMATION info{};
  if(!pin||!GetFileInformationByHandle(pin.value,&info)||!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||
     (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
  parents.push_back(std::move(pin));
  return true;
 };
 for(const auto& part:local.relative_path()){
  if(part==L"."||part==L"..")return secure_launch::Handle();
  path/=part;
  const auto flags=GetFileAttributesW(ioPath(path).c_str());
  if(flags==INVALID_FILE_ATTRIBUTES||!(flags&FILE_ATTRIBUTE_DIRECTORY)||(flags&FILE_ATTRIBUTE_REPARSE_POINT))
   return secure_launch::Handle();
 }
 if(!hold(path)||!bench_log::plainHandle(parents.back().value,bench_log::longPathOf(path.wstring())))
  return secure_launch::Handle();
 for(auto part:{L"Waymark",L"Logs"}){
  path/=part;
  if(!CreateDirectoryW(ioPath(path).c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return secure_launch::Handle();
  if(!hold(path))return secure_launch::Handle();
 }
 SECURITY_ATTRIBUTES attributes{sizeof(attributes),nullptr,TRUE};
 return secure_launch::Handle(CreateFileW(ioPath(path/name).c_str(),FILE_APPEND_DATA,FILE_SHARE_READ,
       &attributes,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
}
struct Match {size_t device,package;};
struct Inventory {FILETIME checkedAt{};std::vector<Device>devices;std::vector<Package>packages;std::vector<Match>matches;std::vector<network_catalog::PackEntry>pack;size_t searched=0;unsigned rejected=0,longPaths=0;bool complete=true;std::wstring note;ULONGLONG adaptersMs=0,packMs=0;};
static bool compatible(HDEVINFO h,SP_DEVINFO_DATA&d,const fs::path&inf,const std::vector<std::wstring>&hw={},bool* hasExact=nullptr,Package* detail=nullptr){
 if(hasExact)*hasExact=false;
 if(!net_windows::singleInf(h,&d,inf.wstring())||!SetupDiBuildDriverInfoList(h,&d,SPDIT_COMPATDRIVER))return false;
 bool any=false;
 if(hasExact){
  any=net_windows::eachDriver(h,&d,SPDIT_COMPATDRIVER,[&](const SP_DRVINFO_DATA_W& info,const SP_DRVINFO_DETAIL_DATA_W&,const std::vector<std::wstring>& listed){
   if(!net_windows::names(hw,listed))return;
   *hasExact=true;
   if(detail){
    const auto version=net_windows::versionText(info.DriverVersion),date=net_windows::dateText(info.DriverDate);
    if(detail->version.empty()||strictlyNewer(detail->version,detail->date,version,date)){
     detail->version=version;detail->date=date;detail->provider=info.ProviderName;
    }
   }
  });
 }else{
  SP_DRVINFO_DATA_W driver{};driver.cbSize=sizeof(driver);
  any=SetupDiEnumDriverInfoW(h,&d,SPDIT_COMPATDRIVER,0,&driver)!=FALSE;
 }
 SetupDiDestroyDriverInfoList(h,&d,SPDIT_COMPATDRIVER);return any;
}
template<class Fits> static void countProtectedMatches(Inventory& inventory,std::vector<SP_DEVINFO_DATA>& protectedDevices,Fits fits,
                                                        const std::vector<fs::path>& setupInfs={}){
 for(size_t i=0;i<inventory.packages.size();++i)
  for(auto& device:protectedDevices)
   if(fits(device,i<setupInfs.size()?setupInfs[i]:inventory.packages[i].inf))++inventory.packages[i].healthyCompatible;
}
// The portable Waymark.exe unpacks its network driver group only when asked (--prepare-network); installed, PE and
// extracted copies have no packed context and return at once. 0 not asked yet, 1 ready, 2 failed (asked again next scan).
static std::atomic<int> bundled{0};
#ifdef NETWORK_RESCUE_TEST
static std::function<bool()> prepareHook;
static bool prepareBundled(){return prepareHook?prepareHook():true;}
#else
static bool prepareBundled(){return EnsurePackedComponent(nullptr,L"prepare-network");}
#endif
static void ensureBundled(){if(bundled!=1)bundled=prepareBundled()?1:2;}
static Inventory scan(const fs::path& selectedPeInf={},fs::path* peInf=nullptr,
                      std::unique_ptr<driver_import::Snapshot>* peSnapshot=nullptr){
 Inventory out;ensureBundled();
 const auto incomplete=[&](const std::wstring& note){out.complete=false;if(out.note.empty())out.note=note;};
 if(!supportedWindows()){incomplete(L"WayNet requires Windows 10 or Windows 11.");return out;}
 if(!nativeBinary()){incomplete(L"Native architecture binary required. ARM64 drivers require an ARM64 build; emulation is not supported.");return out;}
 
 bool hasBundle=false;
 std::vector<fs::path> setupInfs;
 std::vector<std::unique_ptr<driver_import::Snapshot>> snapshots;
 const auto shared=peSession()?fs::path{}:network_catalog::sharedSource();
 for(const auto& root:driverRoots()){
 const bool isShared=!shared.empty()&&root==driver_import::absolutePath(shared/nativeArch());
 std::set<fs::path> verifiedInfs;
 if(isShared){
  network_catalog::Cancel cancel{false};
  for(const auto& row:network_catalog::loadInventory(runtimeRoot())){
   if(row.arch!=utf8(nativeArch()))continue;
   const auto folder=shared/network_catalog::packagePath(row);
   std::set<std::wstring,install_plan::PathLess> files;
   if(network_catalog::checkedPackage(folder,row,cancel,false,&files))
    for(const auto& file:files)verifiedInfs.insert(folder/file);
  }
 }
 std::error_code ec;
 if(fs::exists(ioPath(root),ec))for(auto it=fs::recursive_directory_iterator(ioPath(root),ec);!ec&&it!=fs::recursive_directory_iterator();it.increment(ec)){
  const DWORD attributes=GetFileAttributesW(it->path().c_str());
  if(attributes==INVALID_FILE_ATTRIBUTES){
   const DWORD error=GetLastError();
   if(error==ERROR_FILENAME_EXCED_RANGE){++out.rejected;++out.longPaths;it.disable_recursion_pending();continue;}
   ec.assign(error,std::system_category());break;
  }
  if(attributes&FILE_ATTRIBUTE_REPARSE_POINT){it.disable_recursion_pending();continue;}
  if((attributes&FILE_ATTRIBUTE_DIRECTORY)||!equal(it->path().extension().wstring(),L".inf"))continue;
  const auto original=plainPath(it->path());auto inf=original;
  if(isShared&&!verifiedInfs.count(original))continue;
  const auto relative=original.lexically_relative(root);
  const std::wstring origin=network_catalog::origin(relative);
  if(origin==L"Bundled"&&root==driver_import::absolutePath(driverRoot()))hasBundle=true;
  const bool selected=original==selectedPeInf;
  SP_INF_SIGNER_INFO_W signer{};
  std::unique_ptr<driver_import::Snapshot> snapshot;
  bool signedInf=false;
  if(!selected&&net_windows::setupPath(inf)){
   SetLastError(ERROR_SUCCESS);
   signedInf=net_windows::signedNetInf(inf.c_str(),signer);
   if(!signedInf&&GetLastError()!=ERROR_FILENAME_EXCED_RANGE){++out.rejected;continue;}
  }
  if(!signedInf){
   try{
    snapshot=driver_import::SnapshotPackage(inf,root,localFolder());
   }catch(const driver_import::PathTooLong&){++out.rejected;++out.longPaths;continue;}
   catch(...){++out.rejected;if(!net_windows::setupPath(original))++out.longPaths;continue;}
   if(!net_windows::signedNetInf(inf.c_str(),signer)){++out.rejected;continue;}
  }
  if(selected&&peSnapshot){*peInf=inf;*peSnapshot=std::move(snapshot);}
  else if(snapshot)snapshots.push_back(std::move(snapshot));
  if(isShared&&!microsoftInf(inf,signer)){++out.rejected;continue;}
  setupInfs.push_back(inf);
  out.packages.push_back({original,signer.DigitalSigner,0,false,false,{},{},{},isShared?L"Shared":origin,root});
  if(origin==L"Catalog"&&!peSession())out.packages.back().microsoft=microsoftInf(inf,signer);
 }
 if(ec)incomplete(L"Reading the driver package folder failed. Windows error "+std::to_wstring(ec.value())+L".");
 }
 out.searched=out.packages.size();const int integrity=net_windows::memoryIntegrity();
 HDEVINFO h=SetupDiGetClassDevsW(nullptr,nullptr,nullptr,DIGCF_ALLCLASSES|DIGCF_PRESENT);
 if(h==INVALID_HANDLE_VALUE){incomplete(L"Device enumeration failed. Windows error "+std::to_wstring(GetLastError())+L".");return out;}
 std::vector<SP_DEVINFO_DATA> protectedDevices;
 for(DWORD i=0;;++i){SP_DEVINFO_DATA d{};d.cbSize=sizeof(d);
  if(!SetupDiEnumDeviceInfo(h,i,&d)){const DWORD error=GetLastError();if(error!=ERROR_NO_MORE_ITEMS)incomplete(L"Device enumeration failed. Windows error "+std::to_wstring(error)+L".");break;}
  ULONG status=0,problem=0;const auto state=CM_Get_DevNode_Status(&status,&problem,d.DevInst,0);
  if(state!=CR_SUCCESS){incomplete(L"Reading a device's state failed. Configuration Manager code "+std::to_wstring(state)+L".");continue;}
  const bool net=IsEqualGUID(d.ClassGuid,GUID_DEVCLASS_NET);
  const bool supportedClass=net_windows::driverClass(d.ClassGuid);
  if(!problem&&!supportedClass)continue;
  auto hardware=ids(h,d);
  if(!supportedClass&&!net_windows::relevant(d.ClassGuid,hardware))continue;
  if(!repairable(problem))protectedDevices.push_back(d);
  wchar_t inst[MAX_DEVICE_ID_LEN]{};const auto identified=CM_Get_Device_IDW(d.DevInst,inst,MAX_DEVICE_ID_LEN,0);
  if(identified!=CR_SUCCESS){incomplete(L"Reading a device's identity failed. Configuration Manager code "+std::to_wstring(identified)+L".");continue;}
  Device device;device.instance=inst;device.driver=net_windows::installed(h,d);device.previous=net_windows::previous(device.instance,device.driver.inf);
  if(!net&&!problem&&device.previous.empty())continue; // a repaired Bluetooth device stays listed for Roll back
  device.name=property(h,d,SPDRP_FRIENDLYNAME);if(device.name.empty())device.name=property(h,d,SPDRP_DEVICEDESC);device.hardware=std::move(hardware);device.problem=problem;device.network=net;
  if(problem)device.explanation=net_windows::explain(problem,device.driver,integrity,problem==CM_PROB_DRIVER_FAILED_LOAD||problem==CM_PROB_DRIVER_BLOCKED||problem==CM_PROB_UNSIGNED_DRIVER?net_windows::blocked(device.driver.file):net_windows::Block{});
  const auto already=repairable(problem)?net_windows::onThisPc(h,d,device.hardware,device.driver,problem):std::vector<net_windows::Offer>{};
  if(!problem&&!peSession()&&!device.driver.missing&&net_windows::infName(device.driver.inf)){
   for(size_t p=0;p<out.searched;++p){
    auto candidate=out.packages[p];
    if(!candidate.microsoft)continue;
    bool match=false;
    if(!compatible(h,d,setupInfs[p],device.hardware,&match,&candidate)||!match||
       !strictlyNewer(device.driver.version,device.driver.date,candidate.version,candidate.date))continue;
    if(!device.upgrade||strictlyNewer(device.upgrade->version,device.upgrade->date,candidate.version,candidate.date))
     device.upgrade=std::move(candidate);
   }
  }
  size_t idx=out.devices.size();out.devices.push_back(std::move(device));
  if(repairable(problem))for(size_t p=0;p<out.searched;++p){bool ex=false;if(compatible(h,d,setupInfs[p],out.devices.back().hardware,&ex)&&ex)out.matches.push_back({idx,p});}
  for(auto& offer:already){out.packages.push_back({offer.inf,offer.signer,0,true,offer.builtIn,offer.version,offer.provider,offer.date});out.matches.push_back({idx,out.packages.size()-1});}
 }
 countProtectedMatches(out,protectedDevices,[h](SP_DEVINFO_DATA& device,const fs::path& inf){
  return compatible(h,device,inf);
 },setupInfs);
 SetupDiDestroyDeviceInfoList(h);if(!out.complete)return out;out.note=packageNotice(bundled==2&&!hasBundle,hasBundle);if(out.longPaths)out.note+=std::wstring(L" ")+net_windows::pathTooLong;return out;
}
static std::string utf8(const std::wstring&s){int n=WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),nullptr,0,nullptr,nullptr);std::string r(n,'\0');if(n)WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),r.data(),n,nullptr,nullptr);return r;}
static std::string json(const std::wstring&s){std::string r="\"";for(unsigned char c:utf8(s)){if(c=='"'||c=='\\'){r+='\\';r+=c;}else if(c<32){char b[7];sprintf_s(b,"\\u%04x",c);r+=b;}else r+=c;}return r+"\"";}
static std::string report(const Inventory&s){std::ostringstream o;o<<"{\"mode\":\"read-only\",\"native_architecture\":"<<json(nativeArch())<<",\"driver_root\":"<<json(driverRoot().wstring())<<",\"validated_packages\":"<<s.searched<<",\"rejected_packages\":"<<s.rejected<<",\"complete\":"<<(s.complete?"true":"false")<<",\"timings_ms\":{\"devices_and_drivers\":"<<s.adaptersMs<<",\"pack\":"<<s.packMs<<"},\"note\":"<<json(s.note)<<",\"devices\":[";for(size_t i=0;i<s.devices.size();++i){auto&d=s.devices[i];if(i)o<<',';o<<"{\"name\":"<<json(d.name)<<",\"instance\":"<<json(d.instance)<<",\"problem\":"<<d.problem<<",\"network_class\":"<<(d.network?"true":"false")<<",\"hardware_ids\":[";for(size_t j=0;j<d.hardware.size();++j){if(j)o<<',';o<<json(d.hardware[j]);}o<<"]}";}o<<"],\"matches\":[";for(size_t i=0;i<s.matches.size();++i){auto&m=s.matches[i];if(i)o<<',';o<<"{\"device\":"<<m.device<<",\"inf\":"<<json(s.packages[m.package].inf.wstring())<<",\"healthy_compatible_devices\":"<<s.packages[m.package].healthyCompatible<<'}';}return o.str()+"]}\n";}

static int scanExit(const Inventory& result){return result.complete?0:2;}
static Inventory scanForReport(){try{const auto start=GetTickCount64();auto out=scan();out.adaptersMs=GetTickCount64()-start;return out;}catch(...){Inventory failed;failed.complete=false;failed.note=L"The scan did not finish.";return failed;}}


static HWND listBox,statusBox,installButton,scanButton,importButton,filterButton,virtualButton,summaryLabel,emptyLabel,noticeLabel,detailsLabel,networkTitle,networkSubtitle,progressCard,folderButton;
static Inventory inventory;
struct VisibleRow{size_t device;int match=-1;};
static std::vector<VisibleRow> rows;
static bool busy=false,scanning=false,closeRequested=false,onlyProblems=false,showVirtual=false,rendering=false;
static HANDLE child=nullptr,scanThread=nullptr;
static fs::path lastLog;
static secure_launch::Handle installLog;
static std::unique_ptr<driver_import::Snapshot> runningPeSnapshot;
static constexpr UINT ScanDone=WM_APP+10;
struct InstallTarget{Device device;Package package;std::unique_ptr<driver_import::Snapshot> snapshot;bool upgrade=false;};
struct ScanResult{Inventory value;bool failed=false;std::unique_ptr<InstallTarget> target;bool confirmed=false,pathTooLong=false;fs::path peInf;std::unique_ptr<driver_import::Snapshot> peSnapshot;};
struct ScanRequest{HWND window;std::unique_ptr<InstallTarget> target;fs::path peInf;};
struct PendingInstall{bool active=false;std::wstring instance;fs::path inf;};
static HWND rollbackButton,closeButton,packButton,onlineButton,cancelButton,catalogProgress,downloadLocation;
static HWND installedTitle,installedBox,hardwareButton,copyButton;
static HWND packList,packFilter,packUpdate,packFolder;
static bool showDownload=false,showPack=false,matchPack=false,showIds=false,catalogRescan=false;
static network_catalog::Download downloadState;
static progress_card::Card downloadCard(const network_catalog::Download& state,std::uint64_t now);
static void refreshCommands();
static void renderPack();
static void openPack(HWND w,bool open);
static bool catalogActive();
static std::wstring packSummary(bool all);
static std::wstring catalogLabel(std::string_view text);
static std::wstring packageName(const network_catalog::Row& row);
static bool matchesAdapter(const network_catalog::Row& row,const Device& device){
 return std::any_of(device.hardware.begin(),device.hardware.end(),[&](const auto& id){return row.models.count(network_catalog::infToken(utf8(id)))!=0;});
}
static const network_catalog::Row* packOffer(const Device& device){
 const network_catalog::Row* best=nullptr;
 for(const auto& entry:inventory.pack){
  const auto& row=entry.row;
  if(entry.state!=network_catalog::PackState::Verified||catalogLabel(row.arch)!=nativeArch()||!matchesAdapter(row,device))continue;
  if(!best||home_updates::versionParts(row.version)>home_updates::versionParts(best->version))best=&row;
 }
 return best;
}
static PendingInstall pendingInstall;
static bool recheckMatch(const Device& device,const Package& package,bool upgrade=false);
static void showSelection();
static void networkLayout(HWND w);
static bool canInstall(const Inventory& inv,const VisibleRow& row,bool pe=false){return inv.complete&&row.device<inv.devices.size()&&repairable(inv.devices[row.device].problem)&&row.match>=0&&(size_t)row.match<inv.matches.size()&&inv.matches[(size_t)row.match].device==row.device&&inv.matches[(size_t)row.match].package<inv.packages.size()&&(!pe||!inv.packages[inv.matches[(size_t)row.match].package].healthyCompatible);}
static std::wstring offeredAs(const Package& p){return p.windows?(p.builtIn?L"Built into Windows ":L"Already on this PC ")+p.version:p.inf.filename().wstring();}
static std::wstring adapterAction(const Device& device){
 if(repairable(device.problem))return L"No match";
 if(device.problem)return L"Excluded";
 const auto offer=packOffer(device);
 if(device.upgrade)return L"Newer in pack";
 if(!offer)return L"No match";
 const auto installed=home_updates::versionParts(utf8(device.driver.version));
 return installed&&home_updates::versionParts(offer->version)>installed?L"Newer in pack":L"Up to date";
}
static std::wstring deviceState(const Device& device){if(!device.problem)return L"No reported problem";if(device.problem==CM_PROB_DISABLED)return L"Disabled";if(device.problem==CM_PROB_NEED_RESTART)return L"Restart pending";return L"Problem code "+std::to_wstring(device.problem);}
// Running-job card (progress_card) in place of the notice line while a scan, import or install runs; its detail line follows the notice text.
static constexpr int CardId=112;
static bool checkingUpdates=false;
static std::wstring downloadNotice;
static std::wstring cardTitle;static int sweep=0; // no total is known: the card's bar sweeps
static progress_card::Card workCard(){progress_card::Card c;c.title=cardTitle;wchar_t t[512]{};GetWindowTextW(noticeLabel,t,512);c.detail=t;c.indeterminate=true;c.sweep=sweep;return c;}
static void working(bool on,const wchar_t*title=L""){HWND w=GetParent(progressCard);cardTitle=title;if(!on)checkingUpdates=false;sweep=0;if(on){for(auto c:{installButton,rollbackButton})if(c){EnableWindow(c,FALSE);ShowWindow(c,SW_HIDE);}SetTimer(w,3,120,nullptr);SetWindowTextW(progressCard,progress_card::summary(workCard()).c_str());}else{KillTimer(w,3);showSelection();}networkLayout(w);}
struct ImportRun {std::atomic<bool> cancel{false},done{false};std::wstring result;bool success=false;};
static std::shared_ptr<ImportRun> importRun;
// Driver folders already on a connected drive (a USB stick with a vendor download, a second disk): folders up to three levels
// deep that hold a network or Bluetooth INF. Windows, program and profile folders are skipped; the search stops after 4000 folders.
static void tell(HWND w,PCWSTR icon,const wchar_t*instruction,const std::wstring& content);
static std::vector<fs::path> foundDriverFolders(){std::vector<fs::path> out;const auto windows=net_windows::directoryPath(GetWindowsDirectoryW);const fs::path own=driverRoot();size_t visited=0;
 std::function<void(const fs::path&,int)> walk=[&](const fs::path& dir,int depth){if(out.size()>=12||++visited>4000)return;std::error_code e;bool has=false;std::vector<fs::path> subs;
  for(fs::directory_iterator it(ioPath(dir),fs::directory_options::skip_permission_denied,e),end;!e&&it!=end;it.increment(e)){const auto p=plainPath(it->path());const DWORD a=GetFileAttributesW(it->path().c_str());if(a==INVALID_FILE_ATTRIBUTES||(a&FILE_ATTRIBUTE_REPARSE_POINT))continue;
   if(a&FILE_ATTRIBUTE_DIRECTORY){const auto n=p.filename().wstring();if(n.empty()||n[0]==L'$'||n[0]==L'.'||!_wcsicmp(n.c_str(),L"Windows")||!_wcsicmp(n.c_str(),L"Program Files")||!_wcsicmp(n.c_str(),L"Program Files (x86)")||!_wcsicmp(n.c_str(),L"ProgramData")||!_wcsicmp(n.c_str(),L"Users")||!_wcsicmp(n.c_str(),L"System Volume Information")||!_wcsicmp(n.c_str(),L"Recovery"))continue;subs.push_back(p);}
   else if(!has&&!_wcsicmp(p.extension().c_str(),L".inf")){
    try{has=driver_import::ImportNetInf(p);}catch(const std::runtime_error&){}catch(const driver_import::PathTooLong&){}
   }}
  if(has){if(!own.empty()&&!_wcsnicmp(dir.c_str(),own.c_str(),own.native().size()))return;out.push_back(dir);return;}
  if(depth<3)for(auto& s:subs)walk(s,depth+1);};
 DWORD previousMode=0;SetThreadErrorMode(SEM_FAILCRITICALERRORS,&previousMode); /* an empty card reader must not raise a "no disk" box */
 const DWORD drives=GetLogicalDrives();for(wchar_t d=L'C';d<=L'Z';++d){if(!(drives&(1u<<(d-L'A'))))continue;const std::wstring root{d,L':',L'\\'};const UINT type=GetDriveTypeW(root.c_str());if(type!=DRIVE_REMOVABLE&&type!=DRIVE_FIXED)continue;
  if(!windows.empty()&&towupper(windows.front())==d&&!peSession())continue; /* the running Windows' own drive */ walk(root,0);}
 SetThreadErrorMode(previousMode,nullptr);return out;}
static void importFrom(HWND w,const fs::path& source);
static void chooseDrivers(HWND w){HCURSOR old=SetCursor(LoadCursorW(nullptr,IDC_WAIT));const auto found=foundDriverFolders();SetCursor(old);
 HMENU m=CreatePopupMenu();for(size_t i=0;i<found.size();++i)AppendMenuW(m,MF_STRING,UINT(i+1),found[i].c_str());if(found.empty())AppendMenuW(m,MF_STRING|MF_GRAYED,0,L"No network or Bluetooth driver folders were found on the connected drives");
 AppendMenuW(m,MF_SEPARATOR,0,nullptr);AppendMenuW(m,MF_STRING,1000,L"Another folder...");RECT r{};GetWindowRect(importButton,&r);const UINT pick=UINT(TrackPopupMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON,r.left,r.bottom,0,w,nullptr));DestroyMenu(m);
 if(pick==1000){BROWSEINFOW b{};b.hwndOwner=w;b.lpszTitle=L"Choose a complete extracted official network or Bluetooth package";b.ulFlags=BIF_RETURNONLYFSDIRS|BIF_NEWDIALOGSTYLE;auto item=SHBrowseForFolderW(&b);if(!item)return;IShellItem* folder=nullptr;
  PWSTR path=nullptr;
  if(SUCCEEDED(SHCreateItemFromIDList(item,IID_PPV_ARGS(&folder)))){
   folder->GetDisplayName(SIGDN_FILESYSPATH,&path);folder->Release();
  }
  CoTaskMemFree(item);
  if(path){const fs::path source(path);CoTaskMemFree(path);importFrom(w,source);}
  else tell(w,TD_WARNING_ICON,L"The folder could not be opened",L"Choose a local or USB driver package folder.");}
 else if(pick&&pick<=found.size())importFrom(w,found[pick-1]);}
static void importFrom(HWND w,const fs::path& source){
 try{auto pending=std::make_shared<ImportRun>();
  const auto local=network_catalog::packRoot(network_catalog::localData());
  auto root=local.empty()?fs::path{}:local/nativeArch();
#ifdef NETWORK_RESCUE_TEST
  if(!testRoot.empty())root=testRoot;
#endif
  if(root.empty()){SetWindowTextW(noticeLabel,L"WayNet could not find local storage for the driver package.");return;}
  std::thread([pending,source,root]{try{auto target=driver_import::Stage(source,root,pending->cancel);pending->success=true;pending->result=L"Complete package imported. Scan validates signed network and Bluetooth packages and exact hardware matches. No driver was installed.\r\n"+target.wstring();}catch(const driver_import::PathTooLong&){pending->result=net_windows::pathTooLong;}catch(...){pending->result=pending->cancel?L"Import cancelled. Incomplete staging is outside the scanned package folder; no driver was installed.":L"Import failed. Choose a separate complete network or Bluetooth driver package. Reparse points are rejected. Incomplete staging is outside the scanned package folder; no driver was installed.";}pending->done=true;}).detach();
  importRun=pending;for(auto c:{scanButton,folderButton,filterButton,virtualButton,installButton})EnableWindow(c,FALSE);SetWindowTextW(importButton,L"Cancel import");SetWindowTextW(noticeLabel,L"Copying the complete package in the background. Cancel stops copying; no driver will be installed.");working(true,L"Copying driver package");SetTimer(w,2,100,nullptr);
 }catch(...){SetWindowTextW(noticeLabel,L"The import worker could not start. Try Add drivers again.");}
}
static void pollImport(HWND w){
 if(!importRun || !importRun->done.load())return;auto completed=importRun;importRun.reset();KillTimer(w,2);
 if(closeRequested){DestroyWindow(w);return;}
 for(auto c:{scanButton,folderButton,filterButton,virtualButton})EnableWindow(c,TRUE);SetWindowTextW(importButton,L"Add drivers...");working(false);SetWindowTextW(statusBox,completed->result.c_str());SetWindowTextW(noticeLabel,completed->success?L"Import complete. Scan devices to validate signed packages and matches.":completed->result.c_str());
}

static void addCell(int row,int column,const std::wstring& text){ListView_SetItemText(listBox,row,column,const_cast<wchar_t*>(text.c_str()));}
static std::uint64_t linkedDriver=0;
static void renderRows(int selection=-1){rendering=true;SendMessageW(listBox,WM_SETREDRAW,FALSE,0);ListView_DeleteAllItems(listBox);rows.clear();unsigned problems=0,eligible=0,hidden=0,virtualCount=0;size_t matchIndex=0;const bool pe=peSession();
 for(size_t d=0;d<inventory.devices.size();++d){auto& device=inventory.devices[d];if(device.problem)++problems;
  const bool arrived=linkedDriver&&tool_links::identity(device.driver.file)==linkedDriver;
  if(arrived&&selection<0){selection=static_cast<int>(rows.size());linkedDriver=0;}
  const bool optional=!arrived&&!device.problem&&network_filter::virtualAdapter(device.name);
  if(optional)++virtualCount;
  if(!arrived&&onlyProblems&&!device.problem)continue;
  if(optional&&!showVirtual){++hidden;continue;}
  while(matchIndex<inventory.matches.size()&&inventory.matches[matchIndex].device<d)++matchIndex;
  const size_t firstMatch=matchIndex;
  auto add=[&](int m){VisibleRow row{d,m};LVITEMW item{};item.mask=LVIF_TEXT;item.iItem=(int)rows.size();item.pszText=const_cast<wchar_t*>(device.name.empty()?L"Unclassified device":device.name.c_str());int at=ListView_InsertItem(listBox,&item);rows.push_back(row);addCell(at,1,device.problem==CM_PROB_DISABLED?L"Disabled":device.problem?L"Problem":L"OK");if(m>=0){auto& match=inventory.matches[(size_t)m];auto& package=inventory.packages[match.package];const bool allowed=!package.healthyCompatible||!pe;addCell(at,2,device.driver.version.empty()?L"—":device.driver.version);addCell(at,4,package.origin.empty()?L"Windows":package.origin);addCell(at,3,!inventory.complete?L"Stale":allowed?L"Needs driver":L"Blocked");if(inventory.complete&&allowed)++eligible;}else{
   addCell(at,2,device.driver.version.empty()?L"—":device.driver.version);
   addCell(at,3,!inventory.complete?L"Stale":adapterAction(device));
  }};
  while(matchIndex<inventory.matches.size()&&inventory.matches[matchIndex].device==d)add((int)matchIndex++);
  if(firstMatch==matchIndex)add(-1);
 }
 auto count=[](size_t n,const wchar_t*one,const wchar_t*many){return std::to_wstring(n)+L" "+(n==1?one:many);};
 std::wstring summary=count(problems,L"problem",L"problems");if(eligible)summary+=L" · "+count(eligible,L"match",L"matches");if(inventory.complete&&!inventory.devices.empty())summary+=L" · Searched Windows"+(inventory.searched?L" + "+count(inventory.searched,L"package",L"packages"):std::wstring());
 if(inventory.rejected)summary+=L"  ·  "+count(inventory.rejected,L"package rejected",L"packages rejected");
 SetWindowTextW(virtualButton,(L"Virtual adapters ("+std::to_wstring(virtualCount)+L")").c_str());
 SetWindowTextW(summaryLabel,summary.c_str());
 /* D2: an empty result shows a message instead of an empty grid */
 SetWindowTextW(emptyLabel,network_filter::emptyListText(onlyProblems,hidden));ShowWindow(emptyLabel,rows.empty()&&!showPack?SW_SHOWNA:SW_HIDE);ShowWindow(listBox,rows.empty()||showPack?SW_HIDE:SW_SHOWNA);
 SendMessageW(listBox,WM_SETREDRAW,TRUE,0);InvalidateRect(listBox,nullptr,TRUE);networkLayout(GetParent(listBox));
 if(selection>=0&&size_t(selection)<rows.size()){
  ListView_SetItemState(listBox,selection,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
  ListView_EnsureVisible(listBox,selection,FALSE);
 }
 rendering=false;showSelection();if(showPack)renderPack();
}
static void showSelection(){
 EnableWindow(installButton,FALSE);
 ShowWindow(installButton,SW_HIDE);
 ShowWindow(rollbackButton,SW_HIDE);
 EnableWindow(rollbackButton,FALSE);
 if(busy||scanning||importRun)return;
 const int selection=ListView_GetNextItem(listBox,-1,LVNI_SELECTED);
 unsigned problems=0;
 for(const auto& device:inventory.devices)if(repairable(device.problem))++problems;
 const auto count=inventory.devices.size();
 const auto banner=inventory.complete?(problems?std::to_wstring(problems)+(problems==1?L" adapter needs a driver":L" adapters need a driver"):
  std::to_wstring(count)+(count==1?L" adapter":L" adapters")+L" · no driver problems"):inventory.note;
 const auto pack=packSummary(false);
 const auto summary=banner+(pack.empty()?L"":L"   ·   "+pack);
 SetWindowTextW(noticeLabel,(!inventory.complete||downloadNotice.empty()?summary:downloadNotice).c_str());
 InvalidateRect(noticeLabel,nullptr,FALSE);
 if(showPack)return;
 if(selection<0||size_t(selection)>=rows.size()){
  SetWindowTextW(installedBox,L"Select an adapter to review its installed driver.");
  SetWindowTextW(statusBox,L"Signed repair options appear here.");
  EnableWindow(hardwareButton,FALSE);EnableWindow(copyButton,FALSE);
  return;
 }
 const auto row=rows[size_t(selection)];
 const auto& device=inventory.devices[row.device];
 EnableWindow(hardwareButton,!device.hardware.empty());EnableWindow(copyButton,!device.hardware.empty());
 SetWindowTextW(hardwareButton,showIds?L"Hide hardware IDs":L"Hardware IDs");
 std::wstring identity;
 if(showIds){for(const auto& id:device.hardware)identity+=id+L"\r\n";}
 else identity=(device.driver.version.empty()?L"Installed driver details unavailable":device.driver.version+L"  ·  "+device.driver.provider)+
  (device.driver.date.empty()?L"":L"\r\n"+device.driver.date)+(device.driver.inf.empty()?L"":L"  ·  "+device.driver.inf+
  (net_windows::builtIn(device.driver.inf)?L"  ·  Built into Windows":L"  ·  Windows driver store"));
 SetWindowTextW(installedBox,identity.c_str());
 std::wstring detail;
 if(row.match>=0){
  const auto& p=inventory.packages[inventory.matches[size_t(row.match)].package];
  detail=deviceState(device);
  const auto meaning=net_windows::meaning(device.problem);
  if(!meaning.empty())detail+=L". "+meaning;
  if(!device.explanation.empty())detail+=L"\r\n"+device.explanation;
  detail+=L"\r\n"+offeredAs(p)+L"  ·  "+(p.origin.empty()?L"Windows":p.origin)+L"\r\n";
  detail+=!inventory.complete?L"Scan devices again before installing.":
   p.healthyCompatible&&peSession()?L"Blocked in PE because the package also fits a working device.":
   L"Signed driver names this adapter. Installation asks first.";
 }else if(!device.problem){
  const auto offer=packOffer(device);
  if(offer){
   const auto version=catalogLabel(offer->version);
   const auto found=home_updates::versionParts(offer->version),installed=home_updates::versionParts(utf8(device.driver.version));
   if(installed&&found<installed)detail=L"The offline pack has "+packageName(*offer)+L" "+version+
    L", which is older than the installed "+device.driver.version+L". Nothing to install.";
   else if(installed&&found>installed)detail=L"The offline pack has a newer driver ("+version+L"). Windows reports no problem.";
   else detail=L"The offline pack has "+packageName(*offer)+L" "+version+L". "+healthyReason(device.driver);
  }else detail=healthyReason(device.driver);
 }else{
  detail=deviceState(device);
  const auto meaning=net_windows::meaning(device.problem);
  if(!meaning.empty())detail+=L". "+meaning;
  if(!device.explanation.empty())detail+=L"\r\n"+device.explanation;
  if(repairable(device.problem))detail+=L"\r\nUse Add drivers to load a signed vendor driver.";
 }
 if(!inventory.complete)detail=L"Scan devices again to refresh this result.\r\n"+detail;
 SetWindowTextW(statusBox,detail.c_str());
 const bool offer=canInstall(inventory,row,peSession());
 const bool upgrade=!peSession()&&!device.problem&&inventory.complete&&device.upgrade.has_value();
 if(upgrade){
  detail=L"The offline pack has a newer driver ("+device.upgrade->version+
   L"). Windows reports no problem. Installation is optional and asks first.";
  SetWindowTextW(statusBox,detail.c_str());
  RemovePropW(installButton,L"WaymarkPrimary");
 }else SetPropW(installButton,L"WaymarkPrimary",(HANDLE)1);
 if(offer||upgrade){
  ShowWindow(installButton,SW_SHOWNA);EnableWindow(installButton,!catalogActive());
  SetWindowTextW(installButton,upgrade?L"Install newer driver":peSession()?L"Load driver in PE":L"Install driver");
 }
 if(inventory.complete&&!device.previous.empty()&&!peSession()){
  ShowWindow(rollbackButton,SW_SHOWNA);EnableWindow(rollbackButton,!catalogActive());
 }
}
#ifdef NETWORK_RESCUE_TEST
static auto testRecheckMatch=recheckMatch;
static auto testInstallOne=net_windows::installOne;
#endif
static void prepareInstallSnapshot(InstallTarget& target){
 // Windows-provided offers already live in Windows' managed driver files.
 if(target.package.windows)return;
 const auto local=localFolder();
 if(local.empty())throw std::runtime_error("local staging unavailable");
 auto inf=driver_import::absolutePath(target.package.inf);
 target.snapshot=driver_import::SnapshotPackage(inf,target.package.root.empty()?driver_import::absolutePath(driverRoot()):target.package.root,local);
 target.package.inf=std::move(inf);
}
static DWORD WINAPI scanWorker(LPVOID context){
 std::unique_ptr<ScanRequest> request(static_cast<ScanRequest*>(context));
 auto result=std::make_unique<ScanResult>();result->target=std::move(request->target);
 try{
  if(result->target){
   prepareInstallSnapshot(*result->target);
#ifdef NETWORK_RESCUE_TEST
   result->confirmed=testRecheckMatch(result->target->device,result->target->package,result->target->upgrade);
#else
   result->confirmed=recheckMatch(result->target->device,result->target->package,result->target->upgrade);
#endif
  }
  else{
   network_catalog::beginScanChecks();
   const auto start=GetTickCount64();
   result->value=scan(request->peInf,&result->peInf,&result->peSnapshot);
   result->value.adaptersMs=GetTickCount64()-start;
   if(!peSession()){
    network_catalog::Cancel cancel{false};
    result->value.pack=network_catalog::inspectPack(network_catalog::loadInventory(runtimeRoot()),
        network_catalog::packRoot(network_catalog::portableData()),network_catalog::packRoot(network_catalog::localData()),cancel,network_catalog::sharedSource());
    result->value.packMs=GetTickCount64()-start-result->value.adaptersMs;
    GetSystemTimeAsFileTime(&result->value.checkedAt);
   }
  }
 }catch(const driver_import::PathTooLong&){result->failed=true;result->pathTooLong=true;}
 catch(...){result->failed=true;}
 if(result->target&&!result->confirmed)result->target->snapshot.reset();
 auto completed=result.release();
 if(!PostMessageW(request->window,ScanDone,0,reinterpret_cast<LPARAM>(completed)))delete completed;
 return 0;
}
static void scanControls(bool running,bool targeted=false){
 scanning=running;
 for(auto c:{scanButton,importButton,folderButton,filterButton,virtualButton})EnableWindow(c,!running);
 EnableWindow(listBox,!running||(!pendingInstall.active&&!targeted));
 SetWindowTextW(scanButton,running?L"Scanning...":L"Scan devices");
 refreshCommands();
}
static void beginScan(HWND w,std::unique_ptr<InstallTarget> target={},bool updated=false){
 if(scanning||busy)return;
 const bool targeted=target!=nullptr,checking=pendingInstall.active||targeted;
 auto request=new ScanRequest{w,std::move(target),pendingInstall.active?pendingInstall.inf:fs::path{}};
 scanControls(true,targeted);
 SetWindowTextW(noticeLabel,checking?L"Rechecking the selected device and package before confirmation...":L"Scanning devices and verifying signed packages. Existing results remain visible.");
 downloadNotice.clear();checkingUpdates=updated;
 if(updated)SetWindowTextW(noticeLabel,L"Checking updated drivers…");
 working(true,checking?L"Rechecking before install":bundled!=1?L"Preparing Waymark network drivers":L"Scanning devices");
 scanThread=CreateThread(nullptr,0,scanWorker,request,0,nullptr);
 if(!scanThread){
  delete request;pendingInstall.active=false;scanControls(false);working(false);
  SetWindowTextW(noticeLabel,L"The scan could not start. Try Scan devices again.");
 }
}
#ifdef NETWORK_RESCUE_TEST
static bool peSession(){return false;}
#else
static bool peSession(){HKEY key{};bool pe=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\MiniNT",0,KEY_READ,&key)==ERROR_SUCCESS;if(key)RegCloseKey(key);return pe;}
#endif
// One-button notice as a TaskDialog; the questions go through ui::ask.
static void tell(HWND w,PCWSTR icon,const wchar_t*instruction,const std::wstring& content){ui::notify(w,L"WayNet",instruction,content.c_str(),icon);}
// Cancel is the default and Esc; the package path sits in the details.
static bool confirmInstall(HWND w,const fs::path& inf,const std::wstring& adapter,bool pe,bool hasPrevious=false,bool snapshot=false){
 auto content=L"Adapter: "+adapter+(snapshot?L"\nPackage snapshot: ":L"\nPackage: ")+inf.filename().wstring()+L"\n\n";
 if(pe)content+=L"This loads the driver into the current PE session. It does not repair drivers in offline Windows. Drivers requiring a restart may not load.";
 else{
  content+=L"Only this adapter is changed. ";
  if(hasPrevious)content+=L"WayNet will try to save the previous driver for Roll back. ";
  else content+=L"There is no previous driver to restore. ";
  content+=L"Windows may need a restart. No restart will be forced.";
 }
 return ui::ask(w,L"WayNet",pe?L"Load this network driver?":L"Install this network driver?",content.c_str(),(snapshot?L"Snapshot path: ":L"Full path: ")+inf.wstring()+(pe?L"\nTool: Windows Drvload":L"\nTool: Windows device installation (this adapter only)"),{IDYES,pe?L"Load driver":L"Install driver"},L"Cancel")==IDYES;}
struct DeviceJob {std::wstring instance,inf,before;std::optional<net_windows::Upgrade> upgrade;bool restoring=false,undoSaved=false;net_windows::Outcome result;std::unique_ptr<driver_import::Snapshot> snapshot;};
static std::shared_ptr<DeviceJob> deviceJob;
static DWORD WINAPI deviceWorker(LPVOID context){
 std::unique_ptr<std::shared_ptr<DeviceJob>> held(static_cast<std::shared_ptr<DeviceJob>*>(context));auto& job=**held;
 try{
#ifdef NETWORK_RESCUE_TEST
  job.result=testInstallOne(job.instance,job.inf,job.before,job.restoring,job.upgrade?&*job.upgrade:nullptr);
#else
  job.result=net_windows::installOne(job.instance,job.inf,job.before,job.restoring,job.upgrade?&*job.upgrade:nullptr);
#endif
 }catch(...){job.result.error=ERROR_GEN_FAILURE;job.result.step=L"The installation stopped";}
 // SetupCopyOEMInf stages the complete package in the Driver Store before installation.
 job.snapshot.reset();
 job.undoSaved=job.result.undoSaved;
 return job.result.error;}
static bool confirmRollback(HWND w,const std::wstring& adapter,const std::wstring& previous){
 const auto content=L"Adapter: "+adapter+L"\nPrevious driver: "+previous+L"\n\nOnly this adapter is changed. If that driver was not working, its problem returns.";
 return ui::ask(w,L"WayNet",L"Roll back to the previous driver?",content.c_str(),L"",{IDYES,L"Roll back"},L"Cancel")==IDYES;}
static void install(HWND w,const fs::path& inf,const std::wstring& adapter,const std::wstring& instance=L"",const std::wstring& before=L"",bool restoring=false,
                    std::unique_ptr<driver_import::Snapshot> snapshot={},std::optional<net_windows::Upgrade> upgrade={}){
 bool pe=peSession();
 if(!net_windows::setupPath(inf)){tell(w,TD_WARNING_ICON,L"The driver path is too long",net_windows::pathTooLong);return;}
 if(upgrade){
  const auto content=adapter+L"\nInstalled: "+upgrade->previousVersion+L"  ("+upgrade->previousDate+
   L")\nOffline pack: "+upgrade->version+L"  ("+upgrade->date+
   L")\n\nWindows reports no problem. Your current driver stays available for Roll back.";
  if(ui::ask(w,L"WayNet",L"Install newer driver?",content.c_str(),L"",{IDYES,L"Install newer driver"},L"Cancel")!=IDYES)return;
 }else if(restoring?!confirmRollback(w,adapter,inf.filename().wstring()):!confirmInstall(w,inf,adapter,pe,!before.empty(),snapshot!=nullptr))return;
 const auto local=localFolder();
 if(local.empty()){tell(w,TD_ERROR_ICON,L"The installation log cannot be created",L"WayNet found no local folder for its installation log, so nothing was installed.");return;}
 const auto name=fs::path(L"NetworkRescue-"+std::to_wstring(GetTickCount64())+L".txt");
 lastLog=fs::path(local)/L"Waymark"/L"Logs"/name;
 auto log=createInstallLog(local,name);
 if(!log){tell(w,TD_ERROR_ICON,L"The installation log cannot be created",
  L"WayNet could not create a new log in a regular Waymark Logs folder. The driver was not changed.");return;}
 if(!pe){ // one device, through Windows' own device installer
  const std::string line=utf8((restoring?L"Roll back ":L"Install ")+inf.wstring()+L"\r\nAdapter: "+adapter+L"\r\nDevice: "+instance+L"\r\nDriver before: "+(before.empty()?L"none":before)+L"\r\n");
  DWORD put=0;
  if(!WriteFile(log.value,line.data(),DWORD(line.size()),&put,nullptr)||put!=line.size()){
   tell(w,TD_ERROR_ICON,L"The installation log cannot be written",L"The driver was not changed.");return;
  }
  if(instance.empty()){tell(w,TD_ERROR_ICON,L"The adapter was not identified",L"Nothing was installed. Scan devices again.");return;}
  deviceJob=std::make_shared<DeviceJob>();deviceJob->instance=instance;deviceJob->inf=inf.wstring();deviceJob->before=before;deviceJob->restoring=restoring;deviceJob->upgrade=std::move(upgrade);deviceJob->snapshot=std::move(snapshot);
  auto held=new std::shared_ptr<DeviceJob>(deviceJob);child=CreateThread(nullptr,0,deviceWorker,held,0,nullptr);
  if(!child){delete held;deviceJob.reset();tell(w,TD_ERROR_ICON,L"The installation could not start",L"Nothing was installed.");return;}
  installLog=std::move(log);
  busy=true;for(auto c:{installButton,rollbackButton,scanButton,importButton,folderButton,filterButton,virtualButton})EnableWindow(c,FALSE);
  SetWindowTextW(noticeLabel,L"Windows is changing the driver of the selected adapter only. Please wait.");working(true,restoring?L"Rolling back driver":L"Installing driver");SetTimer(w,1,500,nullptr);return;}
 const auto sys=net_windows::directoryPath(GetSystemDirectoryW);
 const auto tool=fs::path(sys)/network_mode::tool(pe);
 std::wstring cmd=quote(tool.wstring())+L" "+network_mode::arguments(pe,quote(inf.wstring()));
 SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
 secure_launch::Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr));
 if(!input){tell(w,TD_ERROR_ICON,L"Drvload could not open its input",L"The driver was not loaded.");return;}
 STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;si.hStdOutput=log.value;si.hStdError=log.value;si.hStdInput=input.value;PROCESS_INFORMATION pi{};BOOL launched=!sys.empty()&&CreateProcessW(tool.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,sys.c_str(),&si,&pi);DWORD err=GetLastError();if(!launched){tell(w,TD_ERROR_ICON,pe?L"Drvload did not start":L"PnPUtil did not start",L"Windows error "+std::to_wstring(err)+L". Nothing was installed.");return;}CloseHandle(pi.hThread);runningPeSnapshot=std::move(snapshot);child=pi.hProcess;busy=true;EnableWindow(installButton,FALSE);EnableWindow(scanButton,FALSE);EnableWindow(importButton,FALSE);EnableWindow(folderButton,FALSE);EnableWindow(filterButton,FALSE);EnableWindow(virtualButton,FALSE);SetWindowTextW(noticeLabel,pe?L"Loading the confirmed driver into this PE session. Waiting for Drvload...":L"Windows is validating and installing the confirmed package. Waiting for PnPUtil...");working(true,pe?L"Loading driver":L"Installing driver");SetTimer(w,1,500,nullptr);
}

static bool catalogWindow(){
 return equal(executable().filename().wstring(),L"WaymarkNetworkCatalog.exe");
}
static bool openInstallTool(HWND w){
 if(!catalogWindow())return false;
 const auto waynet=executable().parent_path()/L"WaymarkNetworkRescue.exe";
 if(ui::ask(w,L"WayNet",L"Open WayNet to install a driver?",
   L"Windows will ask for administrator access. Review the adapter and choose the driver again in WayNet.",
   L"",{IDYES,L"Open WayNet"},L"Cancel")==IDYES){
  std::vector<secure_launch::Pin> held;
  std::wstring image;
  if (!checked_tools::pin(checked_tools::root(),waynet.wstring(),held,image)) {
   const auto warning=checked_tools::blocked(L"WayNet");
   tell(w,TD_ERROR_ICON,L"WayNet did not open",warning.c_str());
  } else {
   SHELLEXECUTEINFOW request{sizeof(request)};
   request.hwnd=w;
   request.fMask=SEE_MASK_NOASYNC|SEE_MASK_NOCLOSEPROCESS|SEE_MASK_FLAG_NO_UI;
   request.lpVerb=L"open";
   request.lpFile=image.c_str();
   request.nShow=SW_SHOWNORMAL;
   const bool opened=ShellExecuteExW(&request)!=FALSE;
   if(request.hProcess)CloseHandle(request.hProcess);
   if(!opened)tell(w,TD_INFORMATION_ICON,L"WayNet did not open",L"Use Waymark Home to open WayNet when you are ready to install.");
  }
 }
 return true;
}
static void beginRollback(HWND w){
 if(busy||scanning||importRun||!inventory.complete||peSession()||openInstallTool(w))return;
 const int selection=ListView_GetNextItem(listBox,-1,LVNI_SELECTED);if(selection<0||size_t(selection)>=rows.size())return;
 const auto& device=inventory.devices[rows[size_t(selection)].device];if(device.previous.empty())return;
 const auto inf=fs::path(net_windows::windowsFolder())/L"INF"/device.previous;
 if(GetFileAttributesW(ioPath(inf).c_str())==INVALID_FILE_ATTRIBUTES){tell(w,TD_WARNING_ICON,L"The previous driver is no longer on this PC",device.previous+L" was removed from Windows, so it cannot be rolled back.");return;}
 install(w,inf,device.name,device.instance,device.driver.inf,true);}

static void networkLayout(HWND w){
 RECT r{};GetClientRect(w,&r);
 const int width=MulDiv(r.right,96,int(ui::dpi)),height=MulDiv(r.bottom,96,int(ui::dpi));
 const int span=width-48;
 ui::place(ui::brandControl,24,16,40,40);ui::place(networkTitle,80,12,span-56,34);ui::place(networkSubtitle,80,48,span-56,23);
 ui::place(noticeLabel,24,82,span,40);
 const int commandY=134;
 ui::place(scanButton,24,commandY,140,36);
 ui::place(importButton,174,commandY,142,36);
 ui::place(packButton,326,commandY,162,36);
 ui::place(onlineButton,498,commandY,130,36);
 ui::place(folderButton,peSession()?326:638,commandY,96,36);
 int paneY=182;
 if(showDownload){
  const int cardHeight=progress_card::height(downloadCard(downloadState,GetTickCount64()),span-32)+4;
  ui::place(catalogProgress,40,paneY+4,span-32,cardHeight);
  ui::place(downloadLocation,40,paneY+cardHeight+7,span-208,26);
  ui::place(cancelButton,width-180,paneY+cardHeight+5,140,30);
  paneY+=cardHeight+46;
 }
 const bool workVisible=!showDownload&&!cardTitle.empty()&&!checkingUpdates;
 ShowWindow(progressCard,workVisible?SW_SHOWNA:SW_HIDE);
 for(auto control:{catalogProgress,downloadLocation,cancelButton})ShowWindow(control,showDownload?SW_SHOWNA:SW_HIDE);
 if(workVisible){ui::place(progressCard,40,paneY,span-32,74);paneY+=80;}
 const int actionY=height-44;
 const int tableTop=paneY+42;
 const int detailHeight=156;
 int tableHeight=std::max(54,actionY-detailHeight-tableTop-28);
 const int count=ListView_GetItemCount(listBox);
 RECT lastItem{};
 if(!showPack&&count&&ListView_GetItemRect(listBox,count-1,&lastItem,LVIR_BOUNDS)&&ListView_GetTopIndex(listBox)==0)
  tableHeight=(std::min)(tableHeight,(std::max)(54,MulDiv(lastItem.bottom+2,96,int(ui::dpi))));
 ui::clearCards(w);
 if(showDownload)ui::card(w,24,182,span,paneY-190);
 ui::actionBar(w,actionY-4);
 ui::place(closeButton,width-112,actionY,88,34);
 ui::place(summaryLabel,40,paneY+5,span-452,32);
 ui::place(filterButton,width-458,paneY+6,156,28);
 ui::place(virtualButton,width-284,paneY+6,248,28);

 ui::place(listBox,32,tableTop,span-16,tableHeight);
 ui::place(emptyLabel,46,tableTop+8,span-44,30);
 const int viewWidth=ui::d(span-16)-ui::scrollbarWidth(listBox)-4;
 const int driverWidth=ui::d(150),stateWidth=ui::d(92),actionWidth=ui::d(144),originWidth=ui::d(94);
 const int columns[]={viewWidth-driverWidth-stateWidth-actionWidth-originWidth,stateWidth,driverWidth,actionWidth,originWidth};
 for(int i=0;i<5;++i)ListView_SetColumnWidth(listBox,i,columns[i]);
 const int detailsY=tableTop+tableHeight+12;
 const int installedWidth=(span-12)*42/100;
 const int offerX=24+installedWidth+12,offerWidth=span-installedWidth-12;
 if(showPack){
  ui::card(w,24,paneY,span,actionY-paneY-12);
  ui::place(summaryLabel,40,paneY+4,span-220,34);
  ui::place(packFilter,width-232,paneY+6,188,28);
  ui::place(packList,32,tableTop,span-16,std::max(60,actionY-tableTop-18));
  const int fixed[]={ui::d(128),ui::d(104),ui::d(88),ui::d(240)};
  ListView_SetColumnWidth(packList,0,viewWidth-fixed[0]-fixed[1]-fixed[2]-fixed[3]);
  for(int i=0;i<4;++i)ListView_SetColumnWidth(packList,i+1,fixed[i]);
  ui::place(packUpdate,24,actionY,144,34);
  ui::place(packFolder,178,actionY,144,34);
 }else{
  ui::card(w,24,paneY,span,tableTop+tableHeight+6-paneY);
  ui::card(w,24,detailsY,installedWidth,detailHeight);
  ui::card(w,offerX,detailsY,offerWidth,detailHeight);
  ui::place(installedTitle,40,detailsY+8,installedWidth-30,22);
  ui::place(installedBox,40,detailsY+35,installedWidth-30,80);
  ui::place(hardwareButton,40,detailsY+116,126,30);
  ui::place(copyButton,174,detailsY+116,88,30);
  ui::place(detailsLabel,offerX+16,detailsY+8,offerWidth-32,22);
  ui::place(statusBox,offerX+16,detailsY+34,offerWidth-32,78);
  ui::place(installButton,offerX+16,detailsY+116,184,30);
  ui::place(rollbackButton,offerX+208,detailsY+116,118,30);
 }
 ui::laidOut(w);
}
static bool recheckMatch(const Device& device,const Package& package,bool upgrade){
 if(device.instance.empty())return false;
 HDEVINFO h=SetupDiCreateDeviceInfoList(nullptr,nullptr);if(h==INVALID_HANDLE_VALUE)return false;
 struct Close{HDEVINFO h;~Close(){SetupDiDestroyDeviceInfoList(h);}} close{h};
 SP_DEVINFO_DATA d{};d.cbSize=sizeof(d);ULONG status=0,problem=0;DEVINST present=0;
 if(CM_Locate_DevNodeW(&present,const_cast<wchar_t*>(device.instance.c_str()),CM_LOCATE_DEVNODE_NORMAL)!=CR_SUCCESS||
    !SetupDiOpenDeviceInfoW(h,device.instance.c_str(),nullptr,0,&d)||d.DevInst!=present||
    CM_Get_DevNode_Status(&status,&problem,d.DevInst,0)!=CR_SUCCESS||(upgrade?problem!=0:!repairable(problem)))return false;
 const auto current=net_windows::installed(h,d);
 if(!equal(current.inf,device.driver.inf))return false;
 SP_INF_SIGNER_INFO_W signer{};bool exact=false;
 Package actual;
 if(!net_windows::signedNetInf(package.inf.c_str(),signer)||
    !compatible(h,d,package.inf,ids(h,d),&exact,upgrade?&actual:nullptr)||!exact)return false;
 if(!upgrade)return true;
 return microsoftInf(package.inf,signer)&&current.version==device.driver.version&&current.date==device.driver.date&&
  actual.version==package.version&&actual.date==package.date&&strictlyNewer(current.version,current.date,actual.version,actual.date);
}
static void beginInstall(HWND w){
 if(busy||scanning||importRun)return;
 const bool pe=peSession();const int selection=ListView_GetNextItem(listBox,-1,LVNI_SELECTED);
 if(selection<0||size_t(selection)>=rows.size()||!inventory.complete)return;
 const auto row=rows[size_t(selection)];const auto& device=inventory.devices[row.device];
 if(!pe&&!device.problem&&device.upgrade){
  if(!openInstallTool(w))beginScan(w,std::make_unique<InstallTarget>(InstallTarget{device,*device.upgrade,{},true}));
  return;
 }
 if(!canInstall(inventory,row,pe)||openInstallTool(w))return;
 const auto& package=inventory.packages[inventory.matches[size_t(row.match)].package];
 if(pe){pendingInstall={true,device.instance,package.inf};beginScan(w);return;}
 beginScan(w,std::make_unique<InstallTarget>(InstallTarget{device,package}));
}
static void showDrvloadResult(DWORD code,DWORD readError){
 const auto outcome=readError?L"WayNet could not read the Drvload exit code. Windows error "+std::to_wstring(readError)+L".":
  std::wstring(code?L"Drvload did not load the driver. Exit code ":L"Drvload loaded the driver. Exit code ")+std::to_wstring(code)+L".";
 const auto details=outcome+L"\r\nScan again and check adapter state.\r\nLog: "+lastLog.wstring();
 SetWindowTextW(statusBox,details.c_str());
 SetWindowTextW(noticeLabel,readError?L"Driver load result could not be read. See the details.":code?L"Driver load failed. See the details.":L"Driver loaded. Scan devices again to check the adapter.");
}
#include "network_catalog_waynet.hpp"
static bool catalogActive(){return bool(catalogRun);}
static const wchar_t* packSource(const network_catalog::PackEntry& p){
 return p.portable?L"Toolkit":p.folder.parent_path().parent_path()==network_catalog::sharedRoot()?L"Shared":L"Account";
}
static std::wstring packSummary(bool all){
 if(inventory.pack.empty())return {};
 unsigned total=0,verified=0,damaged=0,older=0;
 std::uint64_t bytes=0;
 std::set<std::wstring> sources;
 for(const auto& entry:inventory.pack){
  ++total;
  if(entry.state==network_catalog::PackState::Damaged)++damaged;
  if(entry.state==network_catalog::PackState::Older)++older;
  if(entry.state!=network_catalog::PackState::Verified)continue;
  ++verified;sources.insert(packSource(entry));bytes+=entry.row.extracted;
 }
 if(!total)return {};
 if(!all)return L"Pack "+std::to_wstring(verified)+L" of "+std::to_wstring(total)+L" verified";
 std::wstring summary=L"Offline driver pack";
 for(const auto& source:sources)summary+=L" · "+source;
 const auto date=net_windows::dateText(inventory.checkedAt);
 if(!date.empty())summary+=L" · Checked "+date+L" UTC";
 if(!verified&&!damaged&&!older)return L"Offline driver pack: Not downloaded";
 if(verified==total)summary+=L" · Matches Waymark " WAYMARK_VERSION_TEXT;
 if(damaged)summary+=L" · "+std::to_wstring(damaged)+L" damaged";
 if(older)summary+=L" · "+std::to_wstring(older)+L" with newer drivers available";
 if(total>verified+damaged+older)summary+=L" · "+std::to_wstring(total-verified-damaged-older)+L" missing";
 if(bytes)summary+=L" · "+mb(bytes);
 return summary;
}
static std::wstring connectionType(const std::wstring& name,bool bluetooth=false){
 const auto low=net_windows::lower(name);
 if(low.find(L"bluetooth")!=low.npos||bluetooth)return L"Bluetooth";
 if(low.find(L"wifi")!=low.npos||low.find(L"wi-fi")!=low.npos||low.find(L"wireless")!=low.npos||
    low.find(L"rtl885")!=low.npos||low.find(L"802.11")!=low.npos)return L"Wi-Fi";
 return L"Ethernet";
}
static void renderPack(){
 SetWindowTextW(summaryLabel,inventory.pack.empty()?L"Checking the pinned Catalog inventory…":packSummary(true).c_str());
 SendMessageW(packList,WM_SETREDRAW,FALSE,0);
 static bool folded[2]{};
 for(int g=0;g<2;++g)if(ListView_HasGroup(packList,g+1))folded[g]=grouped::collapsed(packList,g+1);
 ListView_DeleteAllItems(packList);
 ListView_RemoveAllGroups(packList);
 for(int g=0;g<2;++g){
  const char* arch=g?"X86":"X64";
  unsigned total=0,verified=0;
  for(const auto& p:inventory.pack)if(p.row.arch==arch){++total;if(p.state==network_catalog::PackState::Verified)++verified;}
  if(!total)continue;
  grouped::add(packList,g+1,grouped::header(catalogLabel(arch),total,total-verified,L"not on the drive"),folded[g]);
  LVITEMW item{};item.mask=LVIF_TEXT|LVIF_GROUPID;item.iGroupId=g+1;
  for(const auto& p:inventory.pack){
   if(p.row.arch!=arch)continue;
   const bool exact=std::any_of(inventory.devices.begin(),inventory.devices.end(),[&](const auto& d){return matchesAdapter(p.row,d);});
   if(matchPack&&(!exact||p.row.arch!=utf8(nativeArch())))continue;
   const auto name=packageName(p.row);
   item.iItem=ListView_GetItemCount(packList);item.pszText=const_cast<wchar_t*>(name.c_str());
   const int at=ListView_InsertItem(packList,&item);
   std::wstring status=p.state==network_catalog::PackState::Verified?L"Verified":
     p.state==network_catalog::PackState::Damaged?L"Damaged":
     p.state==network_catalog::PackState::Older?L"Newer available":L"Missing";
   const bool failed=std::any_of(downloadState.failures.begin(),downloadState.failures.end(),[&](const auto& f){return f.id==p.row.id;});
   if(p.state!=network_catalog::PackState::Verified&&(failed||p.row.id==downloadState.current.id)){
    if(failed||downloadState.stopped)status+=L" · Download failed";
    else if(catalogActive())status+=L" · Downloading";
   }else if(p.state==network_catalog::PackState::Missing&&p.row.arch!=utf8(nativeArch()))status+=L" · Other architecture";
   if(p.state==network_catalog::PackState::Verified)
    status+=std::wstring(L" · ")+packSource(p);
   else if(exact&&p.row.arch==utf8(nativeArch()))status+=L" · This PC";
   const std::wstring values[]={catalogLabel(p.row.version),connectionType(name),mb(p.row.extracted),status};
   for(int c=0;c<4;++c)ListView_SetItemText(packList,at,c+1,const_cast<wchar_t*>(values[c].c_str()));
  }
 }
 SendMessageW(packList,WM_SETREDRAW,TRUE,0);
 InvalidateRect(packList,nullptr,TRUE);
}
static void refreshCommands(){
 const bool pe=peSession();
 for(auto control:{packButton,onlineButton})ShowWindow(control,pe?SW_HIDE:SW_SHOWNA);
 const bool idle=!busy&&!scanning&&!importRun;
 EnableWindow(packButton,!pe);
 EnableWindow(packUpdate,idle&&!catalogActive()&&!inventory.pack.empty());
 EnableWindow(scanButton,idle&&!showPack);
 const wchar_t scanGlyphs[]={0xE895,0xE72C,0xE8EE,0xE777};
 const auto glyph=scanning?scanGlyphs[(sweep/60)%4]:wchar_t(0xE72C);
 SetPropW(scanButton,L"WaymarkGlyph",(HANDLE)(INT_PTR)glyph);
 InvalidateRect(scanButton,nullptr,FALSE);
 EnableWindow(importButton,(!busy&&!scanning&&!catalogActive())&&!showPack);
 EnableWindow(onlineButton,idle&&!catalogActive()&&!showPack&&onlineDevice());
 EnableWindow(folderButton,idle&&!showPack);
 const auto total=inventory.pack.size();
 const auto verified=std::count_if(inventory.pack.begin(),inventory.pack.end(),[](const auto& p){return p.state==network_catalog::PackState::Verified;});
 const auto label=showPack?L"Adapters":!total?L"Driver pack":L"Driver pack  "+std::to_wstring(verified)+L"/"+std::to_wstring(total);
 SetWindowTextW(packButton,label.c_str());
}
static void openPack(HWND w,bool open){
 showPack=open;
 for(auto control:{filterButton,virtualButton,installedTitle,installedBox,hardwareButton,copyButton,detailsLabel,statusBox})
  ShowWindow(control,open?SW_HIDE:SW_SHOWNA);
 for(auto control:{packList,packFilter,packUpdate,packFolder})
  ShowWindow(control,open?SW_SHOWNA:SW_HIDE);
 if(open){ShowWindow(installButton,SW_HIDE);ShowWindow(rollbackButton,SW_HIDE);}
 renderRows();
 refreshCommands();
 networkLayout(w);
 SetFocus(open?packList:scanButton);
}
static LRESULT drawAdapters(NMLVCUSTOMDRAW* item){
 if(ui::highContrast)return CDRF_DODEFAULT;
 const auto stage=item->nmcd.dwDrawStage;
 if(stage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW;
 if(stage==CDDS_ITEMPREPAINT)return CDRF_NOTIFYSUBITEMDRAW;
 if(stage!=(CDDS_ITEMPREPAINT|CDDS_SUBITEM))return CDRF_DODEFAULT;
 const int row=static_cast<int>(item->nmcd.dwItemSpec),col=item->iSubItem;
 RECT cell{};if(!ListView_GetSubItemRect(listBox,row,col,LVIR_BOUNDS,&cell))return CDRF_DODEFAULT;
 if(col==0)cell.right=cell.left+ListView_GetColumnWidth(listBox,col);
 const auto dc=item->nmcd.hdc;const bool selected=ListView_GetItemState(listBox,row,LVIS_SELECTED)!=0;
 HBRUSH fill=CreateSolidBrush(selected?ui::tintAccent():ui::white);FillRect(dc,&cell,fill);DeleteObject(fill);
 RECT rule{cell.left,cell.bottom-1,cell.right,cell.bottom};fill=CreateSolidBrush(ui::hairline());FillRect(dc,&rule,fill);DeleteObject(fill);
 wchar_t buffer[256]{};ListView_GetItemText(listBox,row,col,buffer,_countof(buffer));const std::wstring value=buffer;
 cell.left+=ui::d(8);cell.right-=ui::d(6);
 if(col==0&&size_t(row)<rows.size()){
  const auto& device=inventory.devices[rows[size_t(row)].device];
  const auto type=connectionType(device.name,!device.network);
  const wchar_t icon=network_filter::virtualAdapter(device.name)?0xE968:type==L"Bluetooth"?0xE702:type==L"Wi-Fi"?0xE701:0xE839;
  ui::glyph(dc,{cell.left,cell.top,cell.left+ui::d(24),cell.bottom},icon,ui::muted,15);
  cell.left+=ui::d(29);
 }
 const int tone=col==1?(value==L"OK"?1:value==L"Disabled"?0:2):
                col==3?(value==L"Up to date"?1:value==L"Needs driver"?2:0):-1;
 if(tone>=0){const auto pill=ui::chip(dc,cell,value,tone,true,true);if(pill.right>pill.left)return CDRF_SKIPDEFAULT;}
 auto old=SelectObject(dc,col==0?ui::strong:ui::body);SetBkMode(dc,TRANSPARENT);
 SetTextColor(dc,col==0||selected?ui::ink:ui::muted);
 DrawTextW(dc,value.c_str(),-1,&cell,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
 SelectObject(dc,old);return CDRF_SKIPDEFAULT;
}
static HWND networkList(HWND parent,int id,const wchar_t* label,std::initializer_list<const wchar_t*> headings){
 auto list=CreateWindowExW(0,WC_LISTVIEWW,label,WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_SINGLESEL|
  LVS_SHOWSELALWAYS,0,0,1,1,parent,(HMENU)(INT_PTR)id,nullptr,nullptr);
 ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
 SendMessageW(list,WM_SETFONT,(WPARAM)ui::body,TRUE);
 ui::modern(list);ui::polishList(list);
 int i=0;
 for(auto heading:headings){
  LVCOLUMNW col{};col.mask=LVCF_TEXT|LVCF_WIDTH;col.pszText=const_cast<wchar_t*>(heading);col.cx=150;
  ListView_InsertColumn(list,i++,&col);
 }
 return list;
}
static HWND detailBox(HWND w,int id){
 auto control=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|ES_READONLY|
  WS_VSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)id,nullptr,nullptr);
 SendMessageW(control,WM_SETFONT,(WPARAM)ui::captionFont,TRUE);SetPropW(control,L"WaymarkFont",(HANDLE)3);
 ui::modern(control);ui::autoScroll(control);
 return control;
}
static void copyHardware(HWND w){
 const int selection=ListView_GetNextItem(listBox,-1,LVNI_SELECTED);
 if(selection<0||size_t(selection)>=rows.size())return;
 std::wstring text;
 for(const auto& id:inventory.devices[rows[size_t(selection)].device].hardware)text+=id+L"\r\n";
 const auto bytes=(text.size()+1)*sizeof(wchar_t);
 HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,bytes);
 if(!data)return;
 auto target=GlobalLock(data);
 if(!target){GlobalFree(data);return;}
 memcpy(target,text.c_str(),bytes);GlobalUnlock(data);
 if(!OpenClipboard(w)){GlobalFree(data);return;}
 if(!EmptyClipboard()||!SetClipboardData(CF_UNICODETEXT,data))GlobalFree(data);
 CloseClipboard();
}
static LRESULT CALLBACK wnd(HWND w,UINT msg,WPARAM wp,LPARAM lp){if(LRESULT painted=0;ui::paintSurface(w,msg,painted))return painted;switch(msg){
 case WM_CREATE:{ui::init(w);ui::surface(w);networkTitle=ui::text(w,L"WayNet",1,ui::title);networkSubtitle=ui::text(w,L"Inspect adapter problems and restore drivers from Windows or offline packages.",2);ui::secondary(networkSubtitle);SetPropW(networkTitle,L"WaymarkCanvas",(HANDLE)1);SetPropW(networkSubtitle,L"WaymarkCanvas",(HANDLE)1);
 scanButton=ui::glyphButton(w,L"Scan devices",100,0xE72C);SetPropW(scanButton,L"WaymarkPrimary",(HANDLE)1);
 importButton=ui::glyphButton(w,L"Add drivers",102,0xE8F4);
 folderButton=ui::glyphButton(w,L"More",104,0xE712);
 packButton=ui::glyphButton(w,L"Driver pack",108,0xE7B8);
 onlineButton=ui::glyphButton(w,L"Find online",109,0xE774);
 for(auto c:{scanButton,importButton,folderButton,packButton,onlineButton})SetPropW(c,L"WaymarkGlyphOutline",(HANDLE)1);
 cancelButton=ui::button(w,L"Cancel download",114);
 hardwareButton=ui::button(w,L"Hardware IDs",115);SetPropW(hardwareButton,L"WaymarkLink",(HANDLE)1);
 copyButton=ui::glyphButton(w,L"Copy",116,0xE8C8);

 const auto toggle=[&](const wchar_t* label,int id){
  auto c=CreateWindowW(L"BUTTON",label,WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)(INT_PTR)id,nullptr,nullptr);
  SendMessageW(c,WM_SETFONT,(WPARAM)ui::body,TRUE);ui::toggle(c);return c;
 };
 filterButton=toggle(L"Only problems",103);
 virtualButton=toggle(L"Virtual adapters (0)",105);
 packFilter=toggle(L"Adapters in this PC",118);
 packUpdate=ui::glyphButton(w,L"Update pack",119,0xE896);SetPropW(packUpdate,L"WaymarkPrimary",(HANDLE)1);
 packFolder=ui::glyphButton(w,L"Open folder",120,0xE838);
 summaryLabel=ui::text(w,L"Preparing the first scan…",3,ui::captionFont);
 emptyLabel=ui::text(w,L"Scanning devices…",6);ui::secondary(emptyLabel);
 listBox=networkList(w,110,L"Network adapters", {L"Adapter",L"Status",L"Installed driver",L"Action",L"Offer origin"});
 packList=networkList(w,121,L"Offline driver packages", {L"Brand and device",L"Driver version",L"Type",L"Size",L"Status"});
 grouped::enable(packList);
 installedTitle=ui::text(w,L"Installed driver",7,ui::section);
 detailsLabel=ui::text(w,L"Pack / Windows offer",4,ui::section);
 installedBox=detailBox(w,122);statusBox=detailBox(w,111);
 noticeLabel=ui::text(w,L"Scanning adapters",5,ui::captionFont,SS_OWNERDRAW);
 downloadLocation=ui::text(w,L"",8,ui::captionFont,SS_CENTERIMAGE);ui::secondary(downloadLocation);
 installButton=ui::button(w,peSession()?L"Load driver in PE":L"Install driver",101,true);
 rollbackButton=ui::button(w,L"Roll back",106);
 closeButton=ui::button(w,L"Close",107);
 progressCard=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)CardId,nullptr,nullptr);
 catalogProgress=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)123,nullptr,nullptr);
 for(auto c:{packList,packFilter,packUpdate,packFolder,cancelButton,downloadLocation,listBox,installButton,rollbackButton})ShowWindow(c,SW_HIDE);
 refreshCommands();
 return 0;}
 case WM_SIZE:networkLayout(w);return 0;
 case WM_MOUSEWHEEL:{
  RECT detail{};GetWindowRect(statusBox,&detail);
  const POINT at{static_cast<short>(LOWORD(lp)),static_cast<short>(HIWORD(lp))};
  return ui::forwardWheel(showPack?packList:PtInRect(&detail,at)?statusBox:listBox,msg,wp,lp);
 }
 case WM_GETMINMAXINFO:{auto m=(MINMAXINFO*)lp;m->ptMinTrackSize={ui::d(900),ui::d(700)};return 0;}
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(wp,lp))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:case WM_DPICHANGED:{if(msg==WM_DPICHANGED)ui::changeDpi(w,wp,lp);else ui::changeDpi(w,MAKELONG(ui::dpi,ui::dpi),0);networkLayout(w);return 0;}
 case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:return ui::color((HDC)wp,(HWND)lp);
 case WM_DRAWITEM:{
  auto draw=reinterpret_cast<DRAWITEMSTRUCT*>(lp);
  if(draw->CtlID==5){
   ui::buffered(draw,[](DRAWITEMSTRUCT* d){
    wchar_t text[512]{};GetWindowTextW(noticeLabel,text,_countof(text));
    unsigned problems=0;for(const auto& item:inventory.devices)if(repairable(item.problem))++problems;
    auto area=d->rcItem;
    ui::banner(d->hDC,area,scanning?0:!inventory.complete||problems||!downloadNotice.empty()?2:inventory.devices.empty()?0:1,text,ui::ground);
   });
   return TRUE;
  }
  if(draw->CtlID==CardId||draw->CtlID==123){
   ui::buffered(draw,[](DRAWITEMSTRUCT* d){
    auto style=ui::progressStyle();style.back=d->CtlID==123?ui::white:ui::ground;
    auto card=d->CtlID==123?downloadCard(downloadState,GetTickCount64()):workCard();
    card.sweep=sweep;progress_card::draw(d->hDC,d->rcItem,card,style);
   });
   return TRUE;
  }
  if(ui::drawButton(lp))return TRUE;
  break;
 }
 case WM_NOTIFY:if(LRESULT drawn=0;ui::customDraw(lp,drawn))return drawn;
  if(LRESULT drawn=0;grouped::drawHeader(lp,drawn,packList))return drawn;
  if(((NMHDR*)lp)->hwndFrom==listBox&&((NMHDR*)lp)->code==NM_CUSTOMDRAW)
   return drawAdapters(reinterpret_cast<NMLVCUSTOMDRAW*>(lp));if(((NMHDR*)lp)->hwndFrom==listBox&&((NMHDR*)lp)->code==LVN_ITEMCHANGED&&!rendering){showIds=false;showSelection();refreshCommands();}return 0;
 case WM_COMMAND:{
  if(HIWORD(wp)==BN_CLICKED&&LOWORD(wp)==107){SendMessageW(w,WM_CLOSE,0,0);return 0;}
  if(HIWORD(wp)!=BN_CLICKED)return 0;
  switch(LOWORD(wp)){
  case 108:if(!peSession())openPack(w,!showPack);return 0;
  case 114:
   if(catalogRun)cancelCatalog();
   else{showDownload=false;networkLayout(w);}
   return 0;
  case 115:showIds=!showIds;showSelection();return 0;
  case 116:copyHardware(w);return 0;

  case 118:matchPack=SendMessageW(packFilter,BM_GETCHECK,0,0)==BST_CHECKED;renderPack();return 0;
  case 103:onlyProblems=SendMessageW(filterButton,BM_GETCHECK,0,0)==BST_CHECKED;renderRows();return 0;
  case 105:showVirtual=SendMessageW(virtualButton,BM_GETCHECK,0,0)==BST_CHECKED;renderRows();return 0;
  }
#ifdef NETWORK_RESCUE_PREVIEW
  if(LOWORD(wp)==100){inventory={};Device fixture;fixture.name=L"Intel Wi-Fi 7 BE211";fixture.network=true;
   fixture.driver={L"oem27.inf",L"24.70.0.3",L"Intel",L"2026-07-10"};
   fixture.hardware={L"PCI\\VEN_8086&DEV_272B"};inventory.devices.push_back(std::move(fixture));
   for(const auto& row:network_catalog::loadInventory(runtimeRoot()))
    inventory.pack.push_back({row,inventory.pack.size()%3?network_catalog::PackState::Missing:network_catalog::PackState::Verified});
   Device virtualDevice;virtualDevice.name=L"WAN Miniport (VPN)";virtualDevice.network=true;inventory.devices.push_back(virtualDevice);
   inventory.note=packageNotice(false,false);renderRows(0);refreshCommands();
   if(wcsstr(GetCommandLineW(),L"--fixture-confirm"))
    confirmShared(w,LR"(C:\Waymark\WayNet\Drivers\Network)",0,wcsstr(GetCommandLineW(),L"--fixture-confirm-remove")!=nullptr);
   if(wcsstr(GetCommandLineW(),L"--fixture-pack")){
    inventory.pack.clear();GetSystemTimeAsFileTime(&inventory.checkedAt);
    for(const auto& row:network_catalog::loadInventory(fs::current_path())){
     const auto index=inventory.pack.size()%4;
     const auto base=index==0?network_catalog::sharedRoot():fs::path(LR"(C:\Fixture\Network)");
     inventory.pack.push_back({row,index==3?network_catalog::PackState::Missing:network_catalog::PackState::Verified,
                               base/network_catalog::packagePath(row),index==1});
    }
    openPack(w,true);
   }
   if(wcsstr(GetCommandLineW(),L"--fixture-place")){
    using network_catalog::Where;
    CatalogRun fixtureRun;
    fixtureRun.places={{2001,Where::Usb,L"Next to Waymark",L"Travels with the toolkit and works with PE Builder.",LR"(C:\Waymark-Data\Drivers\Network)",{246920470,1283487916},204050000000},
     {2002,Where::ThisPc,L"This Windows account",L"Available to your account on this PC.",LR"(C:\)" LR"(Users\Tech\AppData\Local\Waymark\Drivers\Network)",{246920470,1283487916},204050000000},
     {2003,Where::Shared,L"Shared on this PC",L"Requires administrator permission. Remains after Waymark cleanup.",LR"(C:\Waymark\WayNet\Drivers\Network)",{246920470,1283487916},204050000000}};
    Where ignored{};choosePackPlace(w,fixtureRun,ignored);
   }
   if(wcsstr(GetCommandLineW(),L"--fixture-rescan")){
    showVirtual=true;SendMessageW(virtualButton,BM_SETCHECK,BST_CHECKED,0);renderRows(0);
    showDownload=true;scanning=true;checkingUpdates=true;
    SetWindowTextW(noticeLabel,L"Checking updated drivers…");working(true,L"Scanning devices");
    SendMessageW(w,WM_COMMAND,114,0);
   }
  }
  return 0;
#endif
  if(LOWORD(wp)==102&&importRun){importRun->cancel=true;SetWindowTextW(noticeLabel,L"Cancelling import; waiting for the current copy to stop.");return 0;}
  if(busy||scanning||importRun)return 0;
  const int command=LOWORD(wp);
  if(command==100){beginScan(w);return 0;}
  if(command==104){
   RECT at{};GetWindowRect(folderButton,&at);HMENU more=CreatePopupMenu();if(!more)return 0;
   AppendMenuW(more,MF_STRING,120,L"Open folder");
   AppendMenuW(more,MF_STRING|(IsWindowEnabled(rollbackButton)&&IsWindowVisible(rollbackButton)?0:MF_GRAYED),106,L"Roll back");
   if(peSession())AppendMenuW(more,MF_STRING|(IsWindowEnabled(installButton)?0:MF_GRAYED),101,L"Load driver in PE");
   const auto choice=TrackPopupMenu(more,TPM_RETURNCMD|TPM_NONOTIFY|TPM_LEFTALIGN|TPM_TOPALIGN,at.left,at.bottom,0,w,nullptr);
   DestroyMenu(more);if(choice)SendMessageW(w,WM_COMMAND,MAKEWPARAM(choice,BN_CLICKED),0);return 0;
  }
  if(command==120){
   auto dir=driverRoot();
   if(!peSession()){
    const auto usb=network_catalog::packRoot(network_catalog::portableData()),pc=network_catalog::packRoot(network_catalog::localData());
    std::vector<fs::path> availableRoots;
    for(const auto& root:{usb,pc,network_catalog::sharedSource()})if(network_catalog::directoryExists(root))availableRoots.push_back(root);
    if(availableRoots.size()==1)dir=availableRoots.front();
    if(availableRoots.size()>1){
     HMENU menu=CreatePopupMenu();if(!menu)return 0;
     for(size_t i=0;i<availableRoots.size();++i)AppendMenuW(menu,MF_STRING,i+1,availableRoots[i].c_str());
     RECT r{};GetWindowRect(packFolder,&r);
     const auto pick=TrackPopupMenu(menu,TPM_NONOTIFY|TPM_RETURNCMD,r.left,r.bottom,0,w,nullptr);
     DestroyMenu(menu);if(!pick)return 0;dir=availableRoots[pick-1];
    }
   }
   if((INT_PTR)ShellExecuteW(w,L"open",dir.c_str(),nullptr,nullptr,SW_SHOWNORMAL)<=32)
    tell(w,TD_INFORMATION_ICON,L"Package folder is unavailable",L"Download the driver pack or add a driver package first.");
   return 0;
  }
  if(catalogRun)return 0;
  if(command==101)beginInstall(w);
  if(command==106)beginRollback(w);
  if(command==102)chooseDrivers(w);
  if(command==109)searchCatalog(w);
  if(command==119&&!peSession())confirmPack(w,std::any_of(inventory.pack.begin(),inventory.pack.end(),[](const auto& p){return p.state!=network_catalog::PackState::Missing;}));
  return 0;}
 case ScanDone:{std::unique_ptr<ScanResult> result((ScanResult*)lp);if(scanThread){CloseHandle(scanThread);scanThread=nullptr;}if(closeRequested){scanning=false;pendingInstall.active=false;if(!catalogRun)DestroyWindow(w);return 0;}scanControls(false);
  if(result->target){
   working(false);
   auto& target=*result->target;
   if(result->confirmed){
    const auto& device=target.device;const auto& package=target.package;
    std::optional<net_windows::Upgrade> upgrade;
    if(target.upgrade)upgrade=net_windows::Upgrade{device.driver.version,device.driver.date,package.version,package.date,microsoftInf};
    install(w,package.inf,device.name,device.instance,device.driver.inf,false,std::move(target.snapshot),upgrade);
   }
   else if(result->pathTooLong)tell(w,TD_WARNING_ICON,L"The driver path is too long",net_windows::pathTooLong);
   else tell(w,TD_WARNING_ICON,L"The selected match could not be confirmed",L"The adapter or its driver package may have changed. Scan devices again. Nothing was installed.");
   return 0;
  }
  if(result->failed||!result->value.complete){
   inventory.complete=false;pendingInstall.active=false;catalogRescan=false;
   inventory.note=(result->value.note.empty()?L"The scan did not finish.":result->value.note)+std::wstring(L" Try Scan devices again. Installation is unavailable.");
   const int selection=ListView_GetNextItem(listBox,-1,LVNI_SELECTED);
   working(false);renderRows(selection);
   if(rows.empty())SetWindowTextW(emptyLabel,L"The scan did not finish. Try Scan devices again.");
   return 0;}
  working(false);inventory=std::move(result->value);renderRows(0);refreshCommands();
  if(catalogRescan){catalogRescan=false;beginScan(w,{},true);return 0;}if(!inventory.note.empty()&&(inventory.longPaths||inventory.devices.empty()||(inventory.pack.empty()&&!inventory.searched&&std::none_of(inventory.devices.begin(),inventory.devices.end(),[](const Device& d){return d.problem!=0;}))))SetWindowTextW(noticeLabel,inventory.note.c_str());
  if(pendingInstall.active){auto pending=pendingInstall;pendingInstall.active=false;bool allowed=false;std::wstring adapter,before;for(auto& match:inventory.matches){auto& device=inventory.devices[match.device];auto& package=inventory.packages[match.package];if(device.instance==pending.instance&&package.inf==pending.inf&&(!package.healthyCompatible||!peSession())){allowed=true;adapter=device.name;before=device.driver.inf;break;}}if(allowed){
   const auto inf=result->peSnapshot?result->peInf:pending.inf;
   install(w,inf,adapter,pending.instance,before,false,std::move(result->peSnapshot));
  }else SetWindowTextW(noticeLabel,inventory.longPaths?net_windows::pathTooLong:L"The selected match is no longer eligible. Review the refreshed adapter list.");}return 0;}
 case WM_TIMER:if(wp==4){pollCatalog(w);return 0;}if(wp==2){pollImport(w);return 0;}if(wp==3){sweep=(sweep+60)%1000;InvalidateRect(progressCard,nullptr,FALSE);if(scanning)refreshCommands();return 0;}if(child&&WaitForSingleObject(child,0)==WAIT_OBJECT_0){DWORD code=0,readError=0;auto job=deviceJob;deviceJob.reset();if(job)code=job->result.error;else if(!GetExitCodeProcess(child,&code)){readError=GetLastError();if(!readError)readError=ERROR_GEN_FAILURE;}CloseHandle(child);child=nullptr;runningPeSnapshot.reset();
  inventory.complete=false;inventory.note=L"Scan devices again to refresh adapter state.";
 if(job){KillTimer(w,1);busy=false;for(auto c:{scanButton,importButton,folderButton,filterButton,virtualButton})EnableWindow(c,TRUE);working(false);EnableWindow(installButton,FALSE);EnableWindow(rollbackButton,FALSE);
  wchar_t hex[16];swprintf_s(hex,L"0x%08lX",code);
  auto said=code?job->result.step+L" failed (Windows error "+hex+L")."+(code==ERROR_REQUEST_ABORTED?L" Nothing was installed.":L""):std::wstring(job->restoring?L"The previous driver was put back.":L"The driver was installed on this adapter.")+(job->result.reboot?L" Restart to finish.":L"")+(job->restoring?L"":job->undoSaved?L" Roll back is available after scanning again.":L" No rollback was saved.")+L"\r\nThis confirms the driver change, not that the adapter works. Scan again and check its state.";
  const auto logLine=utf8(said)+ "\r\n";
  DWORD written=0;
  if(!WriteFile(installLog.value,logLine.data(),DWORD(logLine.size()),&written,nullptr)||written!=logLine.size())
   said+=L"\r\nThe final result could not be written to the log.";
  installLog.reset();
  said+=L"\r\nLog: "+lastLog.wstring();SetWindowTextW(statusBox,said.c_str());
  SetWindowTextW(noticeLabel,code?L"The driver was not changed successfully. The details give the reason.":job->result.reboot?L"Driver changed. Restart to finish, then scan again.":L"Driver changed. Scan devices again to see whether the adapter works.");return 0;}
 KillTimer(w,1);busy=false;for(auto c:{scanButton,importButton,folderButton,filterButton,virtualButton})EnableWindow(c,TRUE);working(false);
 showDrvloadResult(code,readError);}return 0;
 case WM_CLOSE:if(catalogRun){cancelCatalog();closeRequested=true;return 0;}if(importRun){importRun->cancel=true;closeRequested=true;SetWindowTextW(noticeLabel,L"Cancelling import before closing...");return 0;}if(busy){tell(w,TD_INFORMATION_ICON,L"A driver operation is still running",L"Wait for it to finish before closing WayNet.");return 0;}if(scanning){closeRequested=true;ShowWindow(w,SW_HIDE);return 0;}DestroyWindow(w);return 0;
 case WM_DESTROY:ui::cleanup();PostQuitMessage(0);return 0;
 }return DefWindowProcW(w,msg,wp,lp);}
#ifdef NETWORK_RESCUE_TEST
static void importTests(){
 assert(driver_import::Separate(L"E:\\Drivers\\Vendor",L"C:\\Waymark\\Drivers"));
 assert(driver_import::Separate(L"C:\\Vendor",L"C:\\Waymark\\Drivers"));
 assert(!driver_import::Separate(L"C:\\WAYMARK",L"c:\\waymark\\Drivers"));
 assert(!driver_import::Separate(L"C:\\Waymark\\Drivers\\Pack",L"C:\\Waymark\\Drivers"));
 wchar_t temp[32768]{};GetTempPathW(32768,temp);auto base=fs::path(temp)/(L"Waymark-import-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));auto source=base/L"Vendor",target=base/L"Toolkit"/L"Network";fs::create_directories(source);fs::create_directories(target);{std::ofstream f(source/L"fixture.inf");f<<"[Version]\nSignature = \"$WINDOWS NT$\"\nClass = Net\nClassGuid = {4d36e972-e325-11ce-bfc1-08002be10318}\n";}{std::ofstream f(target/L"user-sentinel.txt");f<<"retain";}
 std::atomic<bool> cancel{false};auto published=driver_import::Stage(source,target,cancel);assert(fs::exists(published/L"fixture.inf")&&fs::exists(target/L"user-sentinel.txt"));
 auto leaks=[&]{size_t n=0;for(auto&e:fs::directory_iterator(target.parent_path()))if(e.path().filename().wstring().find(L".waymark-import-incomplete-")==0)++n;return n;};
 {auto notInf=base/L"NoInf";fs::create_directories(notInf);std::ofstream(notInf/L"readme.txt")<<"no driver";cancel=false;bool refused=false;try{driver_import::Stage(notInf,target,cancel);}catch(...){refused=true;}assert(refused&&leaks()==0&&"a package without INF files leaves no staging folder");}
 {auto other=base/L"Other";fs::create_directories(other);std::ofstream(other/L"media.inf")<<"[Version]\nSignature = \"$WINDOWS NT$\"\nClass = Media\nClassGuid = {4d36e96c-e325-11ce-bfc1-08002be10318}\n";
  bool refused=false;const auto count=std::distance(fs::directory_iterator(target),fs::directory_iterator{});try{driver_import::Stage(other,target,cancel);}catch(...){refused=true;}
  assert(refused&&leaks()==0&&std::distance(fs::directory_iterator(target),fs::directory_iterator{})==count&&"an unrelated INF is rejected without publishing");}
 const auto publishedCount=std::distance(fs::directory_iterator(target),fs::directory_iterator{});
  bool copied=false,cancelled=false;
  try{driver_import::Stage(source,target,cancel,[&](const fs::path& dest){
   copied=dest.filename()==L"fixture.inf"&&fs::is_regular_file(dest)&&
    dest.parent_path().filename().wstring().find(L".waymark-import-incomplete-")==0;
   cancel=true;
  });}catch(...){cancelled=true;}
 const bool cleaned=leaks()==0&&std::distance(fs::directory_iterator(target),fs::directory_iterator{})==publishedCount;
 assert(fs::canonical(base).parent_path()==fs::canonical(temp) && base.filename().wstring().find(L"Waymark-import-test-")==0);fs::remove_all(base);
 if(!copied||!cancelled||!cleaned){std::cout<<"FAIL: cancellation after the first staged copy cleans up without publishing\n";std::exit(1);}
 std::cout<<"PASS: cross-drive/overlap import rules, atomic package publication, cancel and user sentinel preservation\n";
}
// "%Desc%=section,,ID" leaves the first slot empty and puts the ID among the compatible IDs; nearly every built-in INF does.
static void modelTests(){
 const std::wstring id=L"PCI\\VEN_1814&DEV_3290&SUBSYS_18EC103C";
 const DWORD bytes=DWORD(FIELD_OFFSET(SP_DRVINFO_DETAIL_DATA_W,HardwareID)+(id.size()+3)*sizeof(wchar_t));std::vector<BYTE> raw(bytes+16);
 auto detail=reinterpret_cast<SP_DRVINFO_DETAIL_DATA_W*>(raw.data());detail->CompatIDsOffset=1;detail->CompatIDsLength=DWORD(id.size()+2);memcpy(detail->HardwareID+1,id.c_str(),id.size()*sizeof(wchar_t));
 if(!net_windows::names({id},net_windows::models(detail,bytes))){std::cout<<"FAIL: an driver model with an empty first ID slot is matched\n";std::exit(1);}
 std::cout<<"PASS: driver models with an empty first ID slot\n";
}
static void need(bool ok,const char* what){if(!ok){std::cout<<"FAIL: "<<what<<"\n";std::exit(1);}}
static void protectedMatchTests(){
 Inventory fixture;
 Device broken;broken.problem=CM_PROB_FAILED_INSTALL;fixture.devices.push_back(broken);
 fixture.packages={{L"vendor.inf",L"",0},{L"inbox.inf",L"",0,true,true},{L"other.inf",L"",0,true,false}};
 fixture.matches={{0,0},{0,1},{0,2}};
 std::vector<SP_DEVINFO_DATA> protectedDevices(2);
 protectedDevices[0].ClassGuid=GUID_DEVCLASS_NET;
 protectedDevices[1].ClassGuid=GUID_DEVCLASS_BLUETOOTH;
 countProtectedMatches(fixture,protectedDevices,[](const SP_DEVINFO_DATA& device,const fs::path& inf){
  return IsEqualGUID(device.ClassGuid,GUID_DEVCLASS_BLUETOOTH)&&inf!=L"other.inf";
 });
 need(fixture.packages[0].healthyCompatible==1&&fixture.packages[1].healthyCompatible==1&&
      !canInstall(fixture,{0,0},true)&&!canInstall(fixture,{0,1},true)&&canInstall(fixture,{0,2},true)&&
      canInstall(fixture,{0,1},false),"PE blocks disk and Windows offers that also match an unlisted working Bluetooth device");
 std::cout<<"PASS: PE protects working devices from disk and Windows packages\n";
}
static void windowsDriverTests(bool fixturesOnly){
 namespace nw=net_windows;const GUID none{};
 need(nw::relevant(GUID_DEVCLASS_BLUETOOTH,{})&&nw::relevant(GUID_DEVCLASS_NET,{}),"network and Bluetooth devices are listed");
 need(!nw::relevant(GUID_DEVCLASS_DISPLAY,{L"PCI\\VEN_10DE&DEV_1234&CC_030000"}),"a broken display adapter is not listed");
 need(nw::relevant(none,{L"PCI\\VEN_1814&DEV_3298",L"PCI\\VEN_1814&DEV_3298&CC_0D11"}),"an unknown radio is listed");
 need(!nw::relevant(none,{L"PCI\\VEN_8086&DEV_A323&CC_0C0500"})&&!nw::relevant(none,{L"ACPI\\INT33A1"}),"unknown non-network devices are not listed");
 need(nw::relevant(none,{L"USB\\VID_0BDA&PID_8153"}),"an unknown USB device stays listed");
 nw::Installed now;now.inf=L"oem12.inf";
 need(nw::worthOffering(L"C:\\Windows\\INF\\netr28x.inf",now,39)&&!nw::worthOffering(L"C:\\Windows\\INF\\OEM12.INF",now,39),"code 39 offers a different driver, not the same one");
 now.missing=true;need(nw::worthOffering(L"C:\\Windows\\INF\\oem12.inf",now,39),"a missing file can be reinstalled");now.missing=false;
 need(nw::builtIn(L"C:\\Windows\\INF\\netr28x.inf")&&!nw::builtIn(L"C:\\Windows\\INF\\oem12.inf"),"built-in and added drivers are told apart");
 now.version=L"5.0.57.0";now.file=L"C:\\Windows\\System32\\drivers\\netr28x.sys";
 const auto guess=nw::explain(39,now,1,{}),named=nw::explain(39,now,1,{3087,L"2026-11-22"});
 need(nw::meaning(39).find(L"could not load")!=std::wstring::npos&&nw::installedLine(now).find(L"oem12.inf")!=std::wstring::npos&&guess.find(L"not confirmed")!=std::wstring::npos,"code 39 without a log entry claims no cause");
 need(nw::explain(39,now,0,{}).find(L"not confirmed")!=std::wstring::npos,"code 39 with Memory Integrity off claims no cause");
 need(named.find(L"event 3087")!=std::wstring::npos&&named.find(L"never turns")!=std::wstring::npos,"code 39 with a log entry names it");
 need(nw::explain(28,{},1,{}).find(L"Memory Integrity")==std::wstring::npos,"other codes do not blame Memory Integrity");
 wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);const auto base=fs::path(temp)/(L"Waymark-netundo-"+std::to_wstring(GetCurrentProcessId()));fs::create_directories(base);
 wchar_t saved[32768]{};const DWORD had=GetEnvironmentVariableW(L"LOCALAPPDATA",saved,32768);SetEnvironmentVariableW(L"LOCALAPPDATA",base.c_str());
 const std::wstring device=L"PCI\\VEN_1814&DEV_3290&SUBSYS_18EC103C&REV_00\\4&1A2B&0&00E4";
 need(nw::remember(device,L"oem34.inf",L"oem12.inf")&&nw::previous(device,L"OEM34.INF")==L"oem12.inf","previous driver is tied to the installed INF");
 need(nw::previous(device,L"oem56.inf").empty(),"a newer Windows driver cannot roll back to the older record");
 {
  nw::AdapterLock first(device);
  bool blocksSame=false,allowsOther=false;
  std::thread competing([&]{
   nw::AdapterLock same(nw::lower(device)),other(device+L"-other");
   blocksSame=!same.acquired;allowsOther=other.acquired;
  });
  competing.join();
  need(first.acquired&&blocksSame&&allowsOther,"adapter binds are serialized independently of case");
 }
 constexpr auto staged=L"oem56.inf",current=L"oem34.inf",prior=L"oem12.inf";
 const auto eligible=[] {return true;};
 const auto observed=[](const wchar_t* inf,bool readable=true){
  nw::Installed info;info.inf=inf;info.infReadable=readable;return info;
 };
 int binds=0;
 const auto neverBind=[&](BOOL&){++binds;return DWORD(ERROR_SUCCESS);};
 const auto knownCurrent=[&]{return observed(current);};
 int checks=0;
 auto changed=nw::bindReviewed(device,staged,current,false,[&]{return ++checks==1;},neverBind,knownCurrent);
 need(changed.error==ERROR_REQUEST_ABORTED&&!binds&&checks==2&&nw::previous(device,current)==prior,
      "a changed adapter after the rollback write blocks the bind and keeps the current rollback");
 const auto blocked=base/L"not-a-folder";{std::ofstream file(blocked);file<<"fixture";}
 SetEnvironmentVariableW(L"LOCALAPPDATA",blocked.c_str());
 auto unsaved=nw::bindReviewed(device,staged,current,false,eligible,neverBind,knownCurrent);
 SetEnvironmentVariableW(L"LOCALAPPDATA",base.c_str());
 need(unsaved.error==ERROR_WRITE_FAULT&&!binds&&nw::previous(device,current)==prior,
      "a failed rollback write blocks the bind");
 const auto failBind=[&](BOOL&){
  ++binds;
  need(nw::previous(device,current)==prior&&nw::previous(device,staged)==current,
       "both rollback choices were saved before Windows could bind");
  return DWORD(ERROR_GEN_FAILURE);
 };
 const auto knownFailure=nw::bindReviewed(device,staged,current,false,eligible,failBind,knownCurrent);
 need(knownFailure.error==ERROR_GEN_FAILURE&&binds==1&&nw::previous(device,current)==prior&&
      nw::previous(device,staged).empty(),"a failed bind preserves the observed driver's rollback");
 const auto unknownFailure=nw::bindReviewed(device,staged,current,false,eligible,failBind,[&]{return observed(L"",false);});
 need(unknownFailure.error==ERROR_GEN_FAILURE&&binds==2&&nw::previous(device,current)==prior&&
      nw::previous(device,staged)==current,"an indeterminate bind retains both possible rollback records");
 const auto newDriver=nw::bindReviewed(device,staged,current,false,eligible,neverBind,[&]{return observed(staged);});
 need(!newDriver.error&&newDriver.undoSaved&&nw::previous(device,staged)==current&&nw::previous(device,current).empty(),
      "a completed repair retains one rollback step for the new driver");
 const auto reinstall=nw::bindReviewed(device,staged,staged,false,eligible,neverBind,[&]{return observed(staged);});
 need(!reinstall.error&&reinstall.undoSaved&&nw::previous(device,staged)==current,"a same-INF reinstall retains the genuine rollback");
 const auto failedRestore=nw::bindReviewed(device,current,staged,true,eligible,
  [](BOOL&){return DWORD(ERROR_GEN_FAILURE);},[&]{return observed(staged);});
 need(failedRestore.error==ERROR_GEN_FAILURE&&nw::previous(device,staged)==current,"a failed restore keeps its record");
 const auto restored=nw::bindReviewed(device,current,staged,true,eligible,neverBind,knownCurrent);
 need(!restored.error&&nw::previous(device,staged).empty(),"a confirmed restore clears its record");
 need(WritePrivateProfileStringW(L"Previous",device.c_str(),prior,nw::undoFile().c_str())&&nw::previous(device,current).empty(),
      "legacy unbound rollback records are ignored");
 need(!nw::remember(device,current,L"..\\..\\elsewhere.inf"),"a record cannot point outside Windows\\INF");
 need(nw::remember(device,current,prior)&&nw::previous(device,L"").empty(),"an unknown installed INF hides the rollback record");
 const auto firstInstall=nw::bindReviewed(device,current,L"",false,eligible,neverBind,knownCurrent);
 need(!firstInstall.error&&!firstInstall.undoSaved&&nw::previous(device,current).empty(),"first install clears stale rollback");
 {std::ofstream f(base/L"bt.inf");f<<"[Version]\nSignature = \"$WINDOWS NT$\"\nClass = Bluetooth\nClassGuid = {e0cbf06c-cd8b-4647-bb8a-263b43f0f974}\n";}need(nw::netInf((base/L"bt.inf").c_str()),"Add drivers finds Bluetooth packages");
 {std::ofstream f(base/L"media.inf");f<<"[Version]\nSignature = \"$WINDOWS NT$\"\nClass = Media\nClassGuid = {4d36e96c-e325-11ce-bfc1-08002be10318}\n; Class=Net (comment from a sample)\n";}need(!nw::netInf((base/L"media.inf").c_str()),"a comment naming Class=Net does not make a media package a network package");
 {std::ofstream f(base/L"svc.inf");f<<"[Version]\nClass = NetService\n";}need(!nw::netInf((base/L"svc.inf").c_str()),"network services are not adapters");
 SetEnvironmentVariableW(L"LOCALAPPDATA",had?saved:nullptr);fs::remove_all(base);
 // This PC's own netr28x.inf, where present, names the HP adapter in its second slot (read-only).
 const auto inbox=nw::windowsFolder()+L"\\INF\\netr28x.inf";
 if(!fixturesOnly&&GetFileAttributesW(inbox.c_str())!=INVALID_FILE_ATTRIBUTES&&nativeBinary()){
  GUID cls=GUID_DEVCLASS_NET;HDEVINFO h=SetupDiCreateDeviceInfoList(&cls,nullptr);bool found=false;
  if(nw::singleInf(h,nullptr,inbox)&&SetupDiBuildDriverInfoList(h,nullptr,SPDIT_CLASSDRIVER)){
   const bool compatible=nw::eachDriver(h,nullptr,SPDIT_CLASSDRIVER,[&](const SP_DRVINFO_DATA_W&,const SP_DRVINFO_DETAIL_DATA_W&,const std::vector<std::wstring>& listed){found=found||nw::names({L"PCI\\VEN_1814&DEV_3290&SUBSYS_18EC103C"},listed);});
   SetupDiDestroyDriverInfoList(h,nullptr,SPDIT_CLASSDRIVER);need(compatible,"the shared iterator sees compatible candidates even without testing their IDs");}
  SetupDiDestroyDeviceInfoList(h);need(found,"Windows' built-in INF matches the HP RT3290");}
 std::cout<<"PASS: Windows drivers, Bluetooth, problem explanations and undo record; no driver installed\n";
}
static void bundledTests(){
 const auto empty=fs::temp_directory_path()/L"wm-nr-bundled";std::error_code ec;fs::remove_all(empty,ec);fs::create_directories(empty);testRoot=empty;
 int asked=0;bool works=false;prepareHook=[&]{++asked;return works;};bundled=0;
 auto first=scan();need(asked==1&&bundled==2,"a failed preparation is recorded");
 need(!first.complete||first.note.find(L"could not be prepared")!=std::wstring::npos,"a failed preparation says so instead of 'no packages here'");
 works=true;scan();need(asked==2&&bundled==1,"the next scan asks again and succeeds");
 auto third=scan();need(asked==2,"a prepared component is not asked for again");
 need(!third.complete||third.note.find(L"could not be prepared")==std::wstring::npos,"no failure note once prepared");
 prepareHook=nullptr;bundled=0;testRoot.clear();fs::remove_all(empty,ec);
 std::cout<<"PASS: bundled drivers prepared before the scan, once; a failure is reported and retried\n";
}
static void catalogProgressTests(){
 network_catalog::Download state;
 auto card=downloadCard(state,0);
 assert(card.indeterminate&&card.title==L"Downloading the offline driver pack");
 state.checking=false;state.total=640000000;state.bytes=123000000;state.transferred=42000000;state.started=1;
 state.current.name="Realtek-RTL8852AE-6001.10.356.3";state.current.version="6001.10.356.3";
 card=downloadCard(state,10001);
 assert(card.permille==192&&!card.indeterminate&&!card.showPercent&&card.detail.find(L"4.2 MB/s")!=card.detail.npos);
 state.stopped=true;card=downloadCard(state,10001);
 assert(card.tone==progress_card::Bad&&card.title==L"Download stopped"&&card.steps.size()==1&&card.steps[0].state==progress_card::Failed);
 state.expanding=true;assert(downloadCard(state,10001).steps[0].note.find(L"verifying")==std::wstring::npos);
 state.stopped=false;state.expanding=false;state.cancelled=true;assert(downloadCard(state,10001).title==L"Download cancelled");
 {
  std::vector<network_catalog::Row> packages(54);
  std::vector<std::pair<const network_catalog::Row*,fs::path>> pending;
  for(size_t i=0;i<packages.size();++i){packages[i].id="id"+std::to_string(i);packages[i].name="Pkg-"+std::to_string(i)+"-1.0";packages[i].version="1.0";packages[i].bytes=100;pending.emplace_back(&packages[i],fs::path{});}
  network_catalog::Download run;run.total=5400;run.count=54;network_catalog::Cancel stop{false};size_t calls=0;
  network_catalog::downloadAll(pending,run,stop,[](const network_catalog::Download&){},[&](const network_catalog::Row& row,const fs::path&,const network_catalog::ByteProgress&,const std::function<void()>& expanding){
   ++calls;expanding();if(row.id=="id49")throw std::runtime_error("CAB does not contain the expected network INF hardware IDs.");});
  assert(calls==54&&run.done&&run.verified==53&&run.failed==1&&run.failures.size()==1&&run.failures[0].id=="id49"&&run.bytes==run.total);
  card=downloadCard(run,10001);
  assert(card.title==L"Done · 1 failed"&&card.tone==progress_card::Warn&&card.steps.size()==2);
  assert(card.steps[0].name==L"Pkg 49"&&card.steps[0].note.find(L"hardware IDs")!=std::wstring::npos&&card.steps[0].state==progress_card::Failed);
  for(const auto& step:card.steps)assert(step.note.find(L"verifying")==std::wstring::npos);
  network_catalog::Download cancelled;stop=true;bool threw=false;
  try{network_catalog::downloadAll(pending,cancelled,stop,[](const network_catalog::Download&){},[&](const network_catalog::Row&,const fs::path&,const network_catalog::ByteProgress&,const std::function<void()>&){throw std::runtime_error("cancelled");});}
  catch(const std::runtime_error&){threw=true;}
  assert(threw&&cancelled.cancelled&&!cancelled.done&&cancelled.failed==0);
 }
 state.cancelled=false;state.done=true;state.bytes=state.total;
 card=downloadCard(state,10001);
 assert(card.title==L"Done"&&card.permille==1000&&progress_card::summary(card).find(L'%')==std::wstring::npos);
 assert(!strictlyNewer(L"24.70.0.3",L"2026-07-10",L"24.40.0.4",L"2026-03-10"));
 assert(!strictlyNewer(L"24.70.0.3",L"2026-07-10",L"24.70.0.3",L"2026-07-10"));
 assert(strictlyNewer(L"24.70.0.3",L"2026-07-10",L"24.70.0.3",L"2026-07-11"));
 assert(strictlyNewer(L"24.70.0.3",L"2026-07-10",L"24.71.0.0",L"2026-07-09"));
 std::cout<<"PASS: Catalog progress states and BE211 update ordering\n";
}
static void catalogPackTests(){
 using namespace network_catalog;
 Staging scratch(fs::temp_directory_path());
 Cancel cancel{false};
 checkMemo().file=scratch.root/L"pack-checks.txt"; // never the real %LOCALAPPDATA%
 const auto portable=scratch.root/L"USB",local=scratch.root/L"PC";
 Row row;
 row.arch="X64";row.name="Intel-BE211-24.40.0.4";row.version="24.40.0.4";row.digest=std::string(64,'a');
 row.models={R"(PCI\VEN_8086&DEV_272B)"};
 Row x86=row;x86.arch="X86";
 assert(inspectPackage(row,portable,local,cancel).state==PackState::Missing);
 const auto fixture=[&](const fs::path& folder,const Row& metadata){
  fs::create_directories(folder);
  std::ofstream(folder/L"driver.inf")<<"[Version]\nClass=Net\n[Manufacturer]\nFixture=Models\n[Models]\nadapter=Install,"
   <<*metadata.models.begin()<<'\n';
  std::ofstream(folder/L"PROVENANCE.json")
   <<"{\"origin\":\"catalog\",\"archive_sha256\":"<<quoted(metadata.digest)<<",\"version\":"<<quoted(metadata.version)
   <<",\"files\":[{\"name\":\"driver.inf\",\"sha256\":"<<quoted(digest(folder/L"driver.inf",cancel))<<"}]}";
 };
 fixture(portable/packagePath(x86),x86);
 auto pack=inspectPack({row,x86},portable,local,cancel);
 assert(pack[0].state==PackState::Missing&&pack[1].state==PackState::Verified&&pack[1].portable);
 fixture(local/packagePath(row),row);
 pack=inspectPack({row,x86},portable,local,cancel);
 assert(pack[0].state==PackState::Verified&&!pack[0].portable&&pack[1].state==PackState::Verified);
 {// The status cache trusts unchanged size and write time; installs never use it.
  const auto inf=local/packagePath(row)/L"driver.inf";
  WIN32_FILE_ATTRIBUTE_DATA before{};assert(GetFileAttributesExW(inf.c_str(),GetFileExInfoStandard,&before));
  const auto size=fs::file_size(inf);{std::ofstream(inf,std::ios::binary)<<std::string(size_t(size),'x');}
  const HANDLE h=CreateFileW(inf.c_str(),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
  assert(h!=INVALID_HANDLE_VALUE&&SetFileTime(h,nullptr,nullptr,&before.ftLastWriteTime));CloseHandle(h);
  assert(inspectPackage(row,portable,local,cancel).state==PackState::Verified&&!installed(local/packagePath(row),row,cancel));
  assert(readBounded(checkMemo().file,1<<20).find("Intel-BE211")!=std::string::npos);
 }
 std::ofstream(local/packagePath(row)/L"driver.inf",std::ios::app)<<"damaged";
 assert(inspectPackage(row,portable,local,cancel).state==PackState::Damaged);
 Row previous=row;previous.version="24.30.0.0";previous.name="Intel-BE211-24.30.0.0";previous.digest=std::string(64,'b');
 fixture(portable/packagePath(previous),previous);
 pack=inspectPack({row,x86},portable,{},cancel);
 assert(pack[0].state==PackState::Older&&pack[1].state==PackState::Verified);
 std::cout<<"PASS: missing, partial, current, damaged, older and x86-only pack fixtures, status cache\n";
}
static int catalogSignatureFixtures(const fs::path& oldCab,const fs::path& thirdParty){
 using namespace network_catalog;
 bool trusted=false;
 need(microsoftSignature(oldCab,&trusted)&&trusted,"the older Microsoft CAB is trusted and accepted");
 need(!microsoftSignature(thirdParty,&trusted)&&trusted,"the trusted third-party signature is refused");
 std::cout<<"PASS: older Microsoft CAB and valid third-party signature\n";
 return 0;
}
static void catalogDownloadTests(){
 using namespace network_catalog;
 auto source=imagePath().parent_path();
 for(;!source.empty()&&!fs::exists(source/L"tests/fixtures/network-catalog-policy.tsv");){
  const auto parent=source.parent_path();
  if(parent==source){source.clear();break;}
  source=parent;
 }
 assert(!source.empty());
 std::ifstream cases(source/L"tests/fixtures/network-catalog-policy.tsv");
 std::string line;
 while(std::getline(cases,line)){
  if(line.empty()||line[0]=='#')continue;
  std::istringstream fields(line);
  std::string kind,flag,value;
  assert(std::getline(fields,kind,'\t')&&std::getline(fields,flag,'\t')&&std::getline(fields,value));
  const bool accepted=kind=="url"?allowedDownload(value):acceptedStatus(std::stoul(value));
  assert(accepted==(flag=="1"));
 }
 assert(readBounded(source/L"tests/fixtures/network-catalog-policy.tsv",2).empty());
 const auto response=readBounded(source/L"tests/fixtures/network-catalog-dialog.txt",2*1024*1024);
 assert(!dialogUrl(response).empty());
 const auto rows=loadInventory(source);
 assert(rows.size()>=21);
 assert(inventoryRows(R"([{"verified":false}])").empty());
 const auto portable=packRoot(portableData(L"P:\\Waymark.exe"));
 const auto local=packRoot(L"C:\\profile\\Waymark");
 assert(writeRoot(portable,local,[&](const auto& path){return path==local;})==local);
 assert(writeRoot({},local,[](const auto&){return true;})==local);
 assert(writeRoot(portable,local,[](const auto&){return true;},Where::ThisPc)==local);
 assert(writeRoot(portable,local,[](const auto&){return true;},Where::Usb)==portable);
 assert(writeRoot(portable,local,[&](const auto& path){return path==local;},Where::Usb).empty());
 Staging work(fs::temp_directory_path());
 const auto cab=work.root/L"package.cab";
 std::ofstream(cab,std::ios::binary)<<"fixture";
 Row row;
 Cancel cancel{false};
 row.bytes=7;
 row.digest=std::string(64,'0');
 auto refuse=[&](const char* message){
  try{verifyCab(cab,row,cancel);assert(false);}catch(const std::runtime_error& error){
   assert(std::string(error.what()).find(message)!=std::string::npos);
  }
 };
 refuse("SHA-256");
 row.digest=digest(cab,cancel);
 row.bytes=6;
 refuse("size");
 row.bytes=7;
 refuse("Microsoft signature");
 const std::set<std::wstring,install_plan::PathLess> files{L"model.inf"};
 const std::set<std::string> ids{R"(PCI\VEN_8086&DEV_1234&SUBSYS_00018086)"};
 std::ofstream(work.root/L"model.inf")<<"[Version]\nClass = Net\n[Manufacturer]\nVendor=Models\n[Models]\n%model% = Install,PCI\\VEN_8086&DEV_1234\n";
 assert(!matchingInf(work.root,files,ids,cancel));
 std::ofstream(work.root/L"model.inf")<<"[Version]\nClass = Net\n[Manufacturer]\nVendor=Models\n[Models]\n%model% = Install,\xa0"<<*ids.begin()<<'\n';
 assert(matchingInf(work.root,files,ids,cancel));
 std::ofstream(work.root/L"model.inf")<<"[Version]\nClass=Net\n[Manufacturer]\nVendor=Models,NTx86\n[Models.NTx86]\nmodel=Install,"<<*ids.begin()<<'\n';
 assert(!matchingInf(work.root,files,ids,cancel,"X64"));
 assert(matchingInf(work.root,files,ids,cancel,"X86"));
 const auto target=work.root/L"damaged",staged=work.root/L"replacement";
 fs::create_directory(target);
 std::ofstream(target/L"old")<<"old";
 try{publishStaged(work,staged,target,row,cancel);assert(false);}catch(const std::runtime_error&){}
 assert(fs::exists(target/L"old"));
 fs::create_directory(staged);
 std::ofstream(staged/L"new")<<"new";
 publishStaged(work,staged,target,row,cancel);
 assert(fs::exists(target/L"new")&&!fs::exists(target/L"old"));
 const auto folder=work.root/L"X86"/L"Catalog-test";
 fs::create_directories(folder);
 std::ofstream(folder/L"PROVENANCE.json")<<"{}";
 assert(hasPack(work.root,L"X86")&&!hasPack(work.root,L"X64"));
 assert(createInstallLog(work.root,L"fixture.txt"));
 assert(!createInstallLog(work.root,L"fixture.txt"));
 fs::create_directories(work.root/L"redirect"/L"Waymark");
 std::ofstream(work.root/L"redirect"/L"Waymark"/L"Logs")<<"not a directory";
 assert(!createInstallLog(work.root/L"redirect",L"fixture.txt"));

 std::ofstream(work.root/L"model.inf")<<"[Version]\nClass = Net\n[Manufacturer]\nVendor=Models,NTamd64\n[Models.NTamd64]\n[Strings]\nmodel=Install,"<<*ids.begin()<<'\n';
 assert(!matchingInf(work.root,files,ids,cancel));

 std::cout<<"PASS: recorded Catalog URL and redirect policy, size and SHA-256, Microsoft publisher refusal, exact hardware IDs and writable-root fallback\n";
}
static void catalogPathTests(){
 using namespace network_catalog;
 assert(portableData(L"D:\\Waymark.exe")==fs::path(L"D:\\Waymark-Data"));
 assert(portableData(L"P:\\Waymark.exe")==fs::path(L"P:\\Waymark-Data"));
 assert(portableData(fs::path{}).empty());
 assert(std::wstring(origin(L"Imported-1/e.inf"))==L"Imported");
 assert(std::wstring(origin(L"Catalog-1/e.inf"))==L"Catalog");
 assert(std::wstring(origin(L"Vendor/e.inf"))==L"Bundled");
 assert(shouldPrompt(false,true,false,false));
 assert(!shouldPrompt(true,true,false,false));
 assert(!shouldPrompt(false,false,false,false));
 assert(!shouldPrompt(false,true,true,false));
 const auto ini=fs::temp_directory_path()/(L"Waymark-Catalog-Preferences-"+std::to_wstring(GetCurrentProcessId())+L".ini");
 assert(preference(ini).empty());
 assert(savePreference(ini,L"never"));
 assert(preference(ini)==L"never"&&!shouldPrompt(false,true,false,!preference(ini).empty()));
 std::error_code error;fs::remove(ini,error);
 std::cout<<"PASS: Catalog origins, portable paths, and first-start state\n";
}
static void selectionTests(){assert(std::wstring(network_mode::tool(true))==L"drvload.exe");assert(std::wstring(network_mode::tool(false))==L"pnputil.exe");assert(network_mode::arguments(true,L"\"Y:\\Drivers\\Network adapter\\driver.inf\"")==L"\"Y:\\Drivers\\Network adapter\\driver.inf\"");assert(network_mode::arguments(false,L"\"C:\\Drivers\\adapter.inf\"")==L"/add-driver \"C:\\Drivers\\adapter.inf\" /install");Inventory f;assert(!canInstall(f,{0,-1}));f.devices.push_back({L"Fixture adapter",L"fixture-id",{L"PCI\\VEN_1234&DEV_5678"},CM_PROB_FAILED_INSTALL,true});f.packages.push_back({L"fixture.inf",L"fixture signer",0});f.matches.push_back({0,0});assert(canInstall(f,{0,0}));assert(!canInstall(f,{0,-1}));assert(!canInstall(f,{1,0}));f.packages[0].healthyCompatible=1;assert(!canInstall(f,{0,0},true));assert(canInstall(f,{0,0}));f.packages[0].healthyCompatible=0;f.devices[0].problem=0;assert(!canInstall(f,{0,0}));f.devices[0].problem=CM_PROB_DISABLED;assert(!canInstall(f,{0,0}));f.devices[0].problem=CM_PROB_NEED_RESTART;assert(!canInstall(f,{0,0}));f.devices[0].problem=CM_PROB_FAILED_INSTALL;f.matches[0].package=4;assert(!canInstall(f,{0,0}));f.matches.clear();f.complete=false;f.note=L"Device enumeration failed: 12345";const auto output=report(f);need(scanExit(f)==2&&output.find("\"complete\":false")!=std::string::npos&&output.find("12345")!=std::string::npos,"an incomplete JSON scan keeps its diagnostic and exits nonzero");std::cout<<"PASS: 9 selection eligibility checks; no driver installed\n";}
int main(int argc,char**argv){if(argc==4&&std::string(argv[1])=="--catalog-signatures")return catalogSignatureFixtures(fs::u8path(argv[2]),fs::u8path(argv[3]));if(argc>=2&&std::string(argv[1])=="--scan-json"){if(argc==3)testRoot=fs::u8path(argv[2]);const auto result=scanForReport();std::cout<<report(result);return scanExit(result);}assert(net_windows::names({L"PCI\\VEN_1234&DEV_5678"},{L"pci\\ven_1234&dev_5678"}));assert(!net_windows::names({L"PCI\\VEN_1234&DEV_5678"},{L"PCI\\VEN_1234&DEV_567"}));assert(!net_windows::names({L"USB\\VID_1234&PID_5678"},{L"PCI\\VID_1234&PID_5678"}));assert(!net_windows::names({},{}));assert(!repairable(0));assert(!repairable(CM_PROB_DISABLED));assert(!repairable(CM_PROB_NEED_RESTART));assert(repairable(CM_PROB_FAILED_INSTALL));assert(quote(L"C:\\with space\\driver.inf")==L"\"C:\\with space\\driver.inf\"");assert(quote(L"C:\\end\\")==L"\"C:\\end\\\\\"");const wchar_t m[]={L'a',0,L'b',0,0};assert(multi(m,5).size()==2);const wchar_t malformed[]={L'a',L'b'};assert(multi(malformed,2).empty());assert(json(L"a\nb\\\"")=="\"a\\u000ab\\\\\\\"\"");std::cout<<"PASS: 13 policy/parser/quoting checks\n";modelTests();protectedMatchTests();windowsDriverTests(argc==2&&std::string(argv[1])=="--fixtures-only");importTests();selectionTests();bundledTests();catalogPathTests();catalogProgressTests();catalogPackTests();catalogDownloadTests();}
#else
#ifdef NETWORK_RESCUE_PREVIEW
static constexpr bool previewBuild=true;
#else
static constexpr bool previewBuild=false;
#endif
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show){linkedDriver=tool_links::route(tool_links::Kind::Network);int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);bool cli=argc==2&&equal(argv[1],L"--scan-json");
 const bool buildPack=argc==2&&equal(argv[1],L"--build-driver-pack")&&!previewBuild&&!peSession();
 const bool removePack=argc==2&&equal(argv[1],L"--remove-shared-pack")&&!previewBuild&&!peSession();
 const bool reviewShared=argc>=2&&equal(argv[1],L"--review-shared-pack")&&!previewBuild&&!peSession();
 std::set<std::string> selected;
 if(reviewShared)for(int i=2;i<argc;++i){
  const auto id=utf8(argv[i]);if(!network_catalog::updateId(id)){LocalFree(argv);return 2;}selected.insert(id);
 }
 if(argv)LocalFree(argv);
 if(removePack){
  ui::awareness();INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);
  const auto root=network_catalog::sharedRoot();
  if(!network_catalog::prepareShared(root,false)){
   tell(nullptr,TD_WARNING_ICON,L"Shared pack unavailable",L"Check administrator permission and whether a safe shared pack exists.");return 1;
  }
  if(!confirmShared(nullptr,root,0,true))return 0;
  const bool removed=network_catalog::prepareShared(root,false)&&network_catalog::removeCatalogTree(root);
  if(!removed)tell(nullptr,TD_WARNING_ICON,L"Could not finish removing the shared pack",L"Close other WayNet windows and check for unexpected files or redirected folders.");
  else tell(nullptr,TD_INFORMATION_ICON,L"Shared driver pack removed",root.wstring());
  return removed?0:1;
 }
 if(cli){const auto result=scanForReport();auto r=report(result);DWORD n=0;WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),r.data(),(DWORD)r.size(),&n,nullptr);return scanExit(result);}if(!nativeBinary()&&!previewBuild){tell(nullptr,TD_INFORMATION_ICON,L"Open the native WayNet build",L"Use the build made for this computer. ARM64 support requires a separately built ARM64 binary and native ARM64 drivers.");return 2;}ui::awareness();INITCOMMONCONTROLSEX common{sizeof(common),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES};InitCommonControlsEx(&common);CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_USER_DIRS);WNDCLASSW c{};c.lpfnWndProc=wnd;c.hInstance=instance;c.lpszClassName=L"WaymarkNetworkRescue";c.hCursor=LoadCursor(nullptr,IDC_ARROW);c.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);RegisterClassW(&c);HWND w=CreateWindowW(c.lpszClassName,previewBuild?L"Waymark - WayNet (preview, fixture data)":L"Waymark - WayNet",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,900,660,nullptr,nullptr,instance,nullptr);if(w){ui::initialSize(w,900,710);if(!buildPack)SendMessageW(w,WM_COMMAND,100,0);} // DPI-scaled, like the other suite tools; the first scan is under way (banner and progress card set) before the first paint
 ShowWindow(w,show);
 if(w&&reviewShared&&IsUserAnAdmin()&&confirmShared(w,network_catalog::sharedRoot(),selected.size()))
  startCatalog(w,selected,nullptr,network_catalog::Where::Shared);
 if(w&&buildPack){beginScan(w);startCatalog(w);}MSG m{};while(GetMessageW(&m,nullptr,0,0)>0){if(!IsDialogMessageW(w,&m)){TranslateMessage(&m);DispatchMessageW(&m);}}return (int)m.wParam;}
#endif
