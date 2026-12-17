#include "../../resources/build_version.hpp"
// WayFile's System overview: a read-only hardware and storage collector with the Production Report.
// Compiled directly into the portable File Manager: no separate process or DLL required.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <commctrl.h>
#include "ui_theme.hpp"
#include <iphlpapi.h>
#include <ws2tcpip.h>
#include <string>
#include <vector>
#include <thread>
#include <memory>
#include <atomic>
#include <cwchar>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <dxgi.h>
#pragma comment(lib,"setupapi.lib")
#pragma comment(lib,"cfgmgr32.lib")
#include "system_overview.hpp"
#include "production_report.hpp"
#include "../../src/atomic_text_save.hpp"
#include <shobjidl.h>
#include <shlobj.h>
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"iphlpapi.lib")
#pragma comment(lib,"ws2_32.lib")
namespace {
struct Row {std::wstring label,value;};
struct Section {std::wstring title;std::vector<Row> rows;};
std::vector<Section> sections;
HWND window,list,heading,refresh,subtitle,brand,copy,productionButton,tabButtons[10];int currentTab=0;HFONT font,titleFont;HINSTANCE instance;unsigned dpi=96;
HBRUSH overviewCanvas=nullptr;bool overviewPlain=false;
int S(int n){return MulDiv(n,static_cast<int>(dpi),96);}
constexpr int FirstTabId=20;
HBRUSH Ground(){return !overviewPlain&&overviewCanvas?overviewCanvas:GetSysColorBrush(COLOR_WINDOW);} // the window ground: canvas, or the system window colour in High Contrast
static std::wstring RegistryText(const wchar_t* key,const wchar_t* name) {
    wchar_t value[512]={}; DWORD size=sizeof(value);
    HKEY opened=nullptr;if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,key,0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&opened)!=ERROR_SUCCESS)return L"Unavailable";
    LSTATUS result=RegGetValueW(opened,nullptr,name,RRF_RT_REG_SZ,nullptr,value,&size);RegCloseKey(opened);if(result!=ERROR_SUCCESS)return L"Unavailable";
    return value;
}
static std::wstring Number(DWORD value) { return std::to_wstring(value); }
static std::wstring Computer() {
    wchar_t value[MAX_COMPUTERNAME_LENGTH+1]={}; DWORD length=MAX_COMPUTERNAME_LENGTH+1;
    return GetComputerNameW(value,&length)?value:L"Unavailable";
}

static std::wstring DeviceProperty(HDEVINFO devices,SP_DEVINFO_DATA& item,DWORD property){
 wchar_t value[4096]={};DWORD type=0;return SetupDiGetDeviceRegistryPropertyW(devices,&item,property,&type,reinterpret_cast<BYTE*>(value),sizeof(value),nullptr)?value:L"";
}
static std::wstring DeviceRegText(HKEY key,const wchar_t* name){wchar_t text[512]={};DWORD bytes=sizeof(text);return key!=INVALID_HANDLE_VALUE&&RegGetValueW(key,nullptr,name,RRF_RT_REG_SZ,nullptr,text,&bytes)==ERROR_SUCCESS?text:L"Unavailable";}
static std::wstring EdidText(const BYTE* data){std::wstring text;for(int i=5;i<18&&data[i]!=10&&data[i];++i)if(data[i]>=32&&data[i]<127)text+=wchar_t(data[i]);while(!text.empty()&&text.back()==L' ')text.pop_back();return text;}
static bool IsWebcamDevice(const wchar_t* deviceClass,bool videoInterface){
 return _wcsicmp(deviceClass,L"Camera")==0||videoInterface;
}
static Section CameraSection(std::vector<Row> rows){
 const bool installed=!rows.empty();rows.insert(rows.begin(),{L"Installed",installed?L"Yes":L"No"});
 if(!installed)rows.push_back({L"Detection",L"No webcam detected"});return {L"CAMERAS",std::move(rows)};
}
static std::wstring DeviceIdentity(HDEVINFO devices,SP_DEVINFO_DATA& item){
 wchar_t id[MAX_DEVICE_ID_LEN]{};return SetupDiGetDeviceInstanceIdW(devices,&item,id,MAX_DEVICE_ID_LEN,nullptr)?id:L"";
}
static std::vector<std::wstring> VideoCameraDevices(){
 // KSCATEGORY_VIDEO_CAMERA identifies video cameras, unlike the scanner-inclusive Image setup class.
 static const GUID videoCamera={0xe5323777,0xf976,0x4f5b,{0x9b,0x55,0xb9,0x46,0x99,0xc4,0x6e,0x44}};
 std::vector<std::wstring> ids;HDEVINFO devices=SetupDiGetClassDevsW(&videoCamera,nullptr,nullptr,DIGCF_PRESENT|DIGCF_DEVICEINTERFACE);
 if(devices!=INVALID_HANDLE_VALUE){SP_DEVINFO_DATA item{};item.cbSize=sizeof(item);
  for(DWORD i=0;SetupDiEnumDeviceInfo(devices,i,&item);++i){auto id=DeviceIdentity(devices,item);if(!id.empty())ids.push_back(std::move(id));}
  SetupDiDestroyDeviceInfoList(devices);
 }return ids;
}
static std::wstring IsoDate(const std::wstring& text){ // M/D/YYYY or M-D-YYYY to YYYY-MM-DD; anything else passes through
 const wchar_t* p=text.c_str();wchar_t* end=nullptr;long part[3]={};wchar_t separator=0;
 for(int i=0;i<3;++i){if(!iswdigit(*p))return text;part[i]=wcstol(p,&end,10);p=end;if(i<2){if((*p!=L'/'&&*p!=L'-')||(separator&&*p!=separator))return text;separator=*p++;}}
 if(*p||part[0]<1||part[0]>12||part[1]<1||part[1]>31||part[2]<1000||part[2]>9999)return text;
 wchar_t iso[16];swprintf_s(iso,L"%04ld-%02ld-%02ld",part[2],part[0],part[1]);return iso;
}
static std::vector<Row> CompactRows(const std::vector<Row>& rows){ // one Device row per device, even when two devices share a name
 std::vector<Row> compact;std::wstring lastDevice;
 for(auto row:rows){auto divider=row.label.rfind(L" / ");if(divider!=std::wstring::npos){auto device=row.label.substr(0,divider);if(device!=lastDevice){compact.push_back({L"Device",device});lastDevice=device;}row.label=row.label.substr(divider+3);}else if(row.label==L"Device")lastDevice=row.value;compact.push_back(row);}
 return compact;
}
struct AdapterRows{std::wstring name;std::vector<Row> rows;bool used=false;};
static void TakeAdapterRows(std::vector<AdapterRows>& adapters,const std::wstring& name,std::vector<Row>& out){ // an adapter's DXGI rows go after its own SetupAPI rows, so two GPUs do not interleave
 for(auto& a:adapters)if(!a.used&&a.name==name){a.used=true;out.insert(out.end(),a.rows.begin(),a.rows.end());return;}
}
static void CollectPeripherals(std::vector<Section>& sections){
 Section graphics={L"GRAPHICS",{}},monitors={L"MONITORS",{}},bluetooth={L"BLUETOOTH",{}},cameras={L"CAMERAS",{}};
 const auto videoCameras=VideoCameraDevices();std::vector<AdapterRows> dxgiAdapters;
 // DXGI reports adapter-dedicated memory as 64-bit bytes; Win32_VideoController's
 // legacy 32-bit AdapterRAM value overflows on modern cards.
 HMODULE dxgi=LoadLibraryW(L"dxgi.dll");if(dxgi){using Factory=HRESULT(WINAPI*)(REFIID,void**);auto create=reinterpret_cast<Factory>(GetProcAddress(dxgi,"CreateDXGIFactory"));IDXGIFactory* factory=nullptr;
 if(create&&SUCCEEDED(create(__uuidof(IDXGIFactory),reinterpret_cast<void**>(&factory)))){IDXGIAdapter* adapter=nullptr;for(UINT i=0;factory->EnumAdapters(i,&adapter)!=DXGI_ERROR_NOT_FOUND;++i){if(!adapter)break;DXGI_ADAPTER_DESC desc={};if(SUCCEEDED(adapter->GetDesc(&desc))&&!(desc.VendorId==0x1414&&desc.DeviceId==0x8C)){std::wstring prefix=desc.Description;std::vector<Row> own;own.push_back({prefix+L" / Dedicated VRAM",std::to_wstring(desc.DedicatedVideoMemory/(1ull<<20))+L" MB"});own.push_back({prefix+L" / Shared memory",std::to_wstring(desc.SharedSystemMemory/(1ull<<20))+L" MB (system memory available to adapter)"});wchar_t pci[100];swprintf_s(pci,L"VEN_%04X / DEV_%04X / SUBSYS_%08X",desc.VendorId,desc.DeviceId,desc.SubSysId);own.push_back({prefix+L" / PCI identity",pci});dxgiAdapters.push_back({prefix,std::move(own)});}adapter->Release();adapter=nullptr;}factory->Release();}FreeLibrary(dxgi);}
 HDEVINFO devices=SetupDiGetClassDevsW(nullptr,nullptr,nullptr,DIGCF_PRESENT|DIGCF_ALLCLASSES);
 if(devices!=INVALID_HANDLE_VALUE){SP_DEVINFO_DATA item={};item.cbSize=sizeof(item);for(DWORD i=0;SetupDiEnumDeviceInfo(devices,i,&item);++i){
 auto cls=DeviceProperty(devices,item,SPDRP_CLASS);const auto identity=DeviceIdentity(devices,item);bool videoInterface=false;
 for(const auto& id:videoCameras)if(_wcsicmp(id.c_str(),identity.c_str())==0){videoInterface=true;break;}
 Section* target=_wcsicmp(cls.c_str(),L"Display")==0?&graphics:_wcsicmp(cls.c_str(),L"Monitor")==0?&monitors:_wcsicmp(cls.c_str(),L"Bluetooth")==0?&bluetooth:IsWebcamDevice(cls.c_str(),videoInterface)?&cameras:nullptr;if(!target)continue;
 auto name=DeviceProperty(devices,item,SPDRP_FRIENDLYNAME);if(name.empty())name=DeviceProperty(devices,item,SPDRP_DEVICEDESC);if(name.empty())name=L"Unnamed device";
 target->rows.push_back({L"Device",name});
 auto maker=DeviceProperty(devices,item,SPDRP_MFG);if(!maker.empty())target->rows.push_back({name+L" / Manufacturer",maker});
 ULONG status=0,problem=0;CONFIGRET result=CM_Get_DevNode_Status(&status,&problem,item.DevInst,0);target->rows.push_back({name+L" / Status",result==CR_SUCCESS?(problem?L"Device problem code "+Number(problem):(status&DN_STARTED)?L"Started":L"Present (not started)"):L"Unavailable"});
 auto hardware=DeviceProperty(devices,item,SPDRP_HARDWAREID);if(!hardware.empty())target->rows.push_back({name+L" / Hardware ID",hardware});
 auto driver=SetupDiOpenDevRegKey(devices,&item,DICS_FLAG_GLOBAL,0,DIREG_DRV,KEY_READ);if(driver!=INVALID_HANDLE_VALUE){target->rows.push_back({name+L" / Driver",DeviceRegText(driver,L"DriverVersion")+L" / "+DeviceRegText(driver,L"ProviderName")});target->rows.push_back({name+L" / Driver date",IsoDate(DeviceRegText(driver,L"DriverDate"))});RegCloseKey(driver);}
 if(target==&monitors){auto key=SetupDiOpenDevRegKey(devices,&item,DICS_FLAG_GLOBAL,0,DIREG_DEV,KEY_READ);BYTE edid[512]={};DWORD length=sizeof(edid);if(key!=INVALID_HANDLE_VALUE){if(RegGetValueW(key,nullptr,L"EDID",RRF_RT_REG_BINARY,nullptr,edid,&length)==ERROR_SUCCESS&&length>=128&&edid[0]==0&&edid[1]==255){unsigned sum=0;for(int n=0;n<128;++n)sum+=edid[n];if((sum&255)==0){unsigned vendor=(edid[8]<<8)|edid[9];wchar_t m[4]={wchar_t(64+((vendor>>10)&31)),wchar_t(64+((vendor>>5)&31)),wchar_t(64+(vendor&31)),0};target->rows.push_back({name+L" / EDID manufacturer",m});if(edid[21]&&edid[22])target->rows.push_back({name+L" / Panel size",Number(edid[21])+L" x "+Number(edid[22])+L" cm"});if(edid[17])target->rows.push_back({name+L" / Manufacture",L"Week "+Number(edid[16])+L", "+Number(edid[17]+1990)});for(int d=54;d<=108;d+=18)if(edid[d]==0&&edid[d+1]==0&&(edid[d+3]==0xfc||edid[d+3]==0xff)){auto value=EdidText(edid+d);if(!value.empty())target->rows.push_back({name+(edid[d+3]==0xfc?L" / Model":L" / Serial"),value});}}}RegCloseKey(key);}}
 if(target==&graphics)TakeAdapterRows(dxgiAdapters,name,graphics.rows);
 }SetupDiDestroyDeviceInfoList(devices);}
 for(auto& a:dxgiAdapters)if(!a.used)graphics.rows.insert(graphics.rows.end(),a.rows.begin(),a.rows.end()); // adapters SetupAPI did not list
 DISPLAY_DEVICEW display={};display.cb=sizeof(display);for(DWORD i=0;EnumDisplayDevicesW(nullptr,i,&display,0);++i){if(!(display.StateFlags&DISPLAY_DEVICE_ATTACHED_TO_DESKTOP))continue;DEVMODEW mode={};mode.dmSize=sizeof(mode);if(EnumDisplaySettingsExW(display.DeviceName,ENUM_CURRENT_SETTINGS,&mode,0)){monitors.rows.push_back({std::wstring(display.DeviceName)+L" / Active mode",Number(mode.dmPelsWidth)+L" x "+Number(mode.dmPelsHeight)+L" / "+Number(mode.dmDisplayFrequency)+L" Hz / "+Number(mode.dmBitsPerPel)+L" bit"});}}
 for(auto section:{&graphics,&monitors,&bluetooth,&cameras}){
 section->rows=CompactRows(section->rows);
 if(section==&cameras)*section=CameraSection(std::move(section->rows));
 if(section->rows.empty())section->rows.push_back({L"Detection",L"No present device reported by Windows"});sections.push_back(*section);}
}

static void Collect(std::vector<Section>& sections) {
    sections.clear();
    const wchar_t* bios=L"HARDWARE\\DESCRIPTION\\System\\BIOS";
    const auto smbios=production::live::readSmbios();
    sections.push_back({L"DEVICE",{{L"Computer",Computer()},
        {L"Manufacturer",RegistryText(bios,L"SystemManufacturer")},
        {L"Model",RegistryText(bios,L"SystemProductName")}}});
    if(!smbios.systemSerial.empty())sections.back().rows.push_back({L"Serial number",smbios.systemSerial});
    if(!smbios.boardMaker.empty()||!smbios.boardProduct.empty())sections.back().rows.push_back({L"Motherboard",(smbios.boardMaker+L" "+smbios.boardProduct)});
    const wchar_t* windows=L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    std::wstring build=RegistryText(windows,L"CurrentBuildNumber");
    int buildNumber=_wtoi(build.c_str());
    std::wstring edition=RegistryText(windows,L"EditionID");
    auto product=RegistryText(windows,L"ProductName");
    std::wstring os=WindowsDisplayName(product,edition,buildNumber);
    DWORD secure=0,size=sizeof(secure);
    LSTATUS state=RegGetValueW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State",
        L"UEFISecureBootEnabled",RRF_RT_REG_DWORD,nullptr,&secure,&size);
    FIRMWARE_TYPE firmware=FirmwareTypeUnknown;
    auto getFirmware=reinterpret_cast<BOOL(WINAPI*)(PFIRMWARE_TYPE)>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetFirmwareType"));
    if(getFirmware)getFirmware(&firmware);
    DWORD revision=0,revisionSize=sizeof(revision);HKEY current=nullptr;if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,windows,0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&current)==ERROR_SUCCESS){RegGetValueW(current,nullptr,L"UBR",RRF_RT_REG_DWORD,nullptr,&revision,&revisionSize);RegCloseKey(current);}
    build+=L"."+Number(revision);
    const int boot=GetSystemMetrics(SM_CLEANBOOT);
    sections.push_back({L"WINDOWS",{{L"Operating system",os},
        {L"Version",RegistryText(windows,L"DisplayVersion")+L" / Build "+build},
        {L"Boot mode",boot==0?L"Normal":boot==1?L"Safe mode":L"Safe mode with networking"},
        {L"Firmware",firmware==FirmwareTypeUefi?L"UEFI":firmware==FirmwareTypeBios?L"Legacy BIOS":L"Unavailable"},
        {L"Secure Boot",state==ERROR_SUCCESS?(secure?L"Enabled":L"Disabled"):L"Unavailable"}}});
    MEMORYSTATUSEX memory={}; memory.dwLength=sizeof(memory); bool memoryKnown=GlobalMemoryStatusEx(&memory)!=FALSE;
    SYSTEM_INFO system={}; GetNativeSystemInfo(&system);
    const DWORD gib=static_cast<DWORD>((memory.ullTotalPhys+(1ull<<29))/(1ull<<30));
    std::wstring cpu=RegistryText(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",L"ProcessorNameString");
    while(!cpu.empty()&&cpu.front()==L' ') cpu.erase(cpu.begin());
    while(!cpu.empty()&&cpu.back()==L' ') cpu.pop_back();
    sections.push_back({L"HARDWARE",{{L"Processor",cpu},{L"Memory",memoryKnown?Number(gib)+L" GB usable":L"Unavailable"},
        {L"Logical processors",Number(system.dwNumberOfProcessors)},
        {L"Architecture",system.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_ARM64?L"ARM64":
            system.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_AMD64?L"x64":L"x86"}}});
    sections.back().rows.push_back({L"Available memory",memoryKnown?Number(static_cast<DWORD>(memory.ullAvailPhys/(1ull<<20)))+L" MB":L"Unavailable"});
    sections.back().rows.push_back({L"Memory in use",memoryKnown?Number(memory.dwMemoryLoad)+L"%":L"Unavailable"});
    sections.back().rows.push_back({L"BIOS version",RegistryText(bios,L"BIOSVersion")});
    sections.back().rows.push_back({L"BIOS date",IsoDate(RegistryText(bios,L"BIOSReleaseDate"))});
    for(size_t i=0,at=2,n;i<smbios.modules.size();i+=n){for(n=1;i+n<smbios.modules.size()&&smbios.modules[i+n]==smbios.modules[i];)++n;sections.back().rows.insert(sections.back().rows.begin()+at++,{L"Memory module",(n>1?Number(DWORD(n))+L" x ":L"")+smbios.modules[i]});} // right under Memory; equal neighbours merged
    ULONGLONG minutes=GetTickCount64()/60000;sections[1].rows.push_back({L"System uptime",Number(static_cast<DWORD>(minutes/60))+L" h "+Number(static_cast<DWORD>(minutes%60))+L" min"});
    sections.back().rows.push_back({L"Display",Number(static_cast<DWORD>(GetSystemMetrics(SM_CXSCREEN)))+L" x "+Number(static_cast<DWORD>(GetSystemMetrics(SM_CYSCREEN)))+L" (primary)"});
    SYSTEM_POWER_STATUS power={};if(GetSystemPowerStatus(&power)){sections.back().rows.push_back({L"Power",power.ACLineStatus==1?L"AC connected":power.ACLineStatus==0?L"On battery":L"Unavailable"});if(power.BatteryLifePercent<=100)sections.back().rows.push_back({L"Battery",Number(power.BatteryLifePercent)+L"%"});}
    Section network={L"NETWORK",{}};
    ULONG bytes=16384; std::vector<unsigned char> buffer(bytes);
    auto adapters=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
    ULONG result=GetAdaptersAddresses(AF_UNSPEC,GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_INCLUDE_GATEWAYS,nullptr,adapters,&bytes);
    if(result==ERROR_BUFFER_OVERFLOW) { buffer.resize(bytes); adapters=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
        result=GetAdaptersAddresses(AF_UNSPEC,GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_INCLUDE_GATEWAYS,nullptr,adapters,&bytes); }
    if(result==NO_ERROR) for(auto a=adapters;a;a=a->Next) {
        if(a->OperStatus!=IfOperStatusUp||a->IfType==IF_TYPE_SOFTWARE_LOOPBACK) continue;
        std::wstring name=a->FriendlyName?a->FriendlyName:L"Adapter";
        bool hasAddress=false;
        if(a->TransmitLinkSpeed)network.rows.push_back({name+L" / Link",std::to_wstring(a->TransmitLinkSpeed/1000000)+L" Mbps (reported link rate)"});
        if(a->PhysicalAddressLength==6){wchar_t mac[24];swprintf_s(mac,L"%02X-%02X-%02X-%02X-%02X-%02X",a->PhysicalAddress[0],a->PhysicalAddress[1],a->PhysicalAddress[2],a->PhysicalAddress[3],a->PhysicalAddress[4],a->PhysicalAddress[5]);network.rows.push_back({name+L" / MAC",mac});}
        auto text=[](const SOCKADDR* address){wchar_t value[INET6_ADDRSTRLEN]={};
            if(address&&address->sa_family==AF_INET)InetNtopW(AF_INET,&reinterpret_cast<const sockaddr_in*>(address)->sin_addr,value,INET6_ADDRSTRLEN);
            else if(address&&address->sa_family==AF_INET6)InetNtopW(AF_INET6,&reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr,value,INET6_ADDRSTRLEN);
            return std::wstring(value);};
        auto linkLocal=[](const SOCKADDR* address){return address&&address->sa_family==AF_INET6&&IN6_IS_ADDR_LINKLOCAL(&reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr);};
        bool globalV6=false;for(auto u=a->FirstUnicastAddress;u;u=u->Next)if(u->Address.lpSockaddr&&u->Address.lpSockaddr->sa_family==AF_INET6&&!linkLocal(u->Address.lpSockaddr))globalV6=true;
        // Put actionable IPv4 addresses first; never bury them behind long IPv6 strings. fe80:: shows only when it is the only IPv6.
        for(int family:{AF_INET,AF_INET6})for(auto u=a->FirstUnicastAddress;u;u=u->Next){
            const auto address=u->Address.lpSockaddr;if(!address || address->sa_family!=family || (globalV6&&linkLocal(address)))continue;
            const auto value=text(address);
            if(!value.empty()){network.rows.push_back({name+(family==AF_INET?L" / IPv4":L" / IPv6"),value});hasAddress=true;}
        }
        auto first=[&](auto* list){std::wstring any;for(auto* n=list;n;n=n->Next){auto value=text(n->Address.lpSockaddr);if(n->Address.lpSockaddr&&n->Address.lpSockaddr->sa_family==AF_INET&&!value.empty())return value;if(any.empty())any=value;}return any;}; // IPv4 first
        const auto gateway=first(a->FirstGatewayAddress),dns=first(a->FirstDnsServerAddress);
        if(!gateway.empty())network.rows.push_back({name+L" / Gateway",gateway});
        if(!dns.empty())network.rows.push_back({name+L" / DNS",dns});
        if(!hasAddress)network.rows.push_back({name,L"Connected; address unavailable"});
    }
    if(network.rows.empty()) network.rows.push_back({L"Connection",L"No active network adapters"});
    sections.push_back(network);
    Section storage={L"STORAGE",{}};
    DWORD drives=GetLogicalDrives();
    for(unsigned i=0;i<26;++i)if(drives&(1u<<i)){
        wchar_t root[]={static_cast<wchar_t>(L'A'+i),L':',L'\\',0};UINT type=GetDriveTypeW(root);
        ULARGE_INTEGER free={},total={};wchar_t value[240]={},label[128]={},fs[32]={};
        if((type==DRIVE_FIXED || type==DRIVE_REMOVABLE || type==DRIVE_RAMDISK) && GetDiskFreeSpaceExW(root,&free,&total,nullptr)){
            GetVolumeInformationW(root,label,128,nullptr,nullptr,nullptr,fs,32);
            swprintf_s(value,L"%s  %s  |  %s free of %s",label,fs,production::driveSize(free.QuadPart).c_str(),production::driveSize(total.QuadPart).c_str());
        }else wcscpy_s(value,type==DRIVE_REMOTE?L"Network drive (capacity not queried)":L"Capacity unavailable");
        storage.rows.push_back({root,value});
    }
    production::Facts disks;std::map<size_t,DWORD> diskOfRow;production::live::drives(disks,true,&diskOfRow); // the disk rows only: the full report also samples the CPU and reads firmware
    for(size_t i=0;i<disks.drives.size();++i){auto label=disks.drives[i].first;if(!label.empty()&&label.back()==L':')label.pop_back();const auto disk=diskOfRow.find(i);if(disk!=diskOfRow.end())label=L"Disk "+Number(disk->second);storage.rows.push_back({label,disks.drives[i].second});} // physical disks: model, size, bus; "Disk N" is the PhysicalDrive number, as Disk Image names it
    if(storage.rows.empty())storage.rows.push_back({L"Drives",L"No drives available"});sections.push_back(storage);
    CollectPeripherals(sections);
}

void Render(){
    ListView_DeleteAllItems(list);ListView_RemoveAllGroups(list);int row=0,group=0;int selected=currentTab;
    for(auto& section:sections){
        if(selected>0 && selected!=group+1){++group;continue;}
        LVGROUP g={};g.cbSize=sizeof(g);g.mask=LVGF_HEADER|LVGF_GROUPID;g.pszHeader=const_cast<wchar_t*>(section.title.c_str());g.iGroupId=group;ListView_InsertGroup(list,-1,&g);
        for(auto& item:section.rows){LVITEMW v={};v.mask=LVIF_TEXT|LVIF_GROUPID;v.iItem=row;v.iGroupId=group;v.pszText=const_cast<wchar_t*>(item.label.c_str());ListView_InsertItem(list,&v);ListView_SetItemText(list,row,1,const_cast<wchar_t*>(item.value.c_str()));++row;}
        ++group;
    }
}
struct InventoryRun {std::atomic<bool> ready{false};std::vector<Section> rows;std::wstring description,error;};
std::shared_ptr<InventoryRun> inventoryRun;
struct ProductionRun {std::atomic<bool> ready{false};std::string text;std::wstring name,error;};
std::shared_ptr<ProductionRun> productionRun;
void PollInventory(){
 if(!inventoryRun || !inventoryRun->ready.load())return;
 auto completed=inventoryRun;inventoryRun.reset();KillTimer(window,7);EnableWindow(refresh,!productionRun);
 if(completed->error.empty()){sections=std::move(completed->rows);Render();EnableWindow(copy,TRUE);if(!productionRun)SetWindowTextW(subtitle,completed->description.c_str());}
 else if(!productionRun)SetWindowTextW(subtitle,completed->error.c_str());
}
void Populate(){
 if(inventoryRun || productionRun)return;
 try{auto pending=std::make_shared<InventoryRun>();
  std::thread([pending]{try{Collect(pending->rows);pending->description=Computer()+L"  /  "+RegistryText(L"HARDWARE\\DESCRIPTION\\System\\BIOS",L"SystemProductName");}catch(...){pending->error=L"Inventory could not be refreshed. Previous results have been retained.";}pending->ready.store(true);}).detach();
  inventoryRun=pending;EnableWindow(refresh,FALSE);EnableWindow(copy,!sections.empty());SetWindowTextW(subtitle,L"Collecting hardware details... Previous results remain available.");SetTimer(window,7,100,nullptr);
 }catch(...){SetWindowTextW(subtitle,L"The inventory worker could not start. Try Refresh again.");}
}
void CopyReport(){
 std::wstring report=L"Waymark System overview / Version " WAYMARK_VERSION_TEXT L"\r\n";
 for(auto& section:sections){report+=L"\r\n"+section.title+L"\r\n";for(auto& row:section.rows)report+=row.label+L": "+row.value+L"\r\n";}
 SIZE_T bytes=(report.size()+1)*sizeof(wchar_t);HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,bytes);auto text=data?static_cast<wchar_t*>(GlobalLock(data)):nullptr;
 if(!text){if(data)GlobalFree(data);SetWindowTextW(subtitle,L"The report could not be copied. Try Copy report again.");return;}memcpy(text,report.c_str(),bytes);GlobalUnlock(data);bool copied=false;
 if(OpenClipboard(window)){copied=EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,data);CloseClipboard();}if(!copied)GlobalFree(data);
 SetWindowTextW(subtitle,copied?L"Report copied to the clipboard.":L"The report could not be copied. Close other clipboard operations and try again.");
}
// Production Report: ask for the header (order ID), build the sheet, save it as <header>.txt where the user chooses.
// The Save dialog has its own client ID, so Windows reopens it in the last folder used for productionButton reports.
struct HeaderPrompt {HWND edit=nullptr,ok=nullptr,include=nullptr,serial=nullptr;bool includeName=false,includeSerial=false;HFONT bodyFont=UiMakeFont(UiRole::Body,dpi);std::wstring text;bool done=false,accepted=false;~HeaderPrompt(){if(bodyFont)DeleteObject(bodyFont);}};
LRESULT CALLBACK HeaderProc(HWND h,UINT m,WPARAM w,LPARAM l){auto p=reinterpret_cast<HeaderPrompt*>(GetWindowLongPtrW(h,GWLP_USERDATA));
 switch(m){
 case WM_COMMAND:if(!p)break;if(LOWORD(w)==IDOK&&GetWindowTextLengthW(p->edit)>0){const int n=GetWindowTextLengthW(p->edit);p->text.assign(size_t(n)+1,L'\0');GetWindowTextW(p->edit,p->text.data(),n+1);p->text.resize(size_t(n));p->includeName=SendMessageW(p->include,BM_GETCHECK,0,0)==BST_CHECKED;p->includeSerial=SendMessageW(p->serial,BM_GETCHECK,0,0)==BST_CHECKED;p->accepted=true;DestroyWindow(h);return 0;}
  if(LOWORD(w)==IDCANCEL){DestroyWindow(h);return 0;}if(LOWORD(w)==100&&HIWORD(w)==EN_CHANGE)EnableWindow(p->ok,GetWindowTextLengthW(p->edit)>0);return 0;
 case WM_CTLCOLORSTATIC:case WM_CTLCOLORBTN:{UiColors colors;SetBkColor(reinterpret_cast<HDC>(w),overviewPlain?GetSysColor(COLOR_WINDOW):ColorRef(colors.canvas));SetTextColor(reinterpret_cast<HDC>(w),overviewPlain?GetSysColor(COLOR_WINDOWTEXT):ColorRef(colors.ink));return reinterpret_cast<LRESULT>(Ground());} // label and checkbox on the window ground, not grey
 case WM_ERASEBKGND:{RECT r={};GetClientRect(h,&r);FillRect(reinterpret_cast<HDC>(w),&r,Ground());return 1;}
 case WM_DRAWITEM:{auto item=reinterpret_cast<DRAWITEMSTRUCT*>(l);if(!overviewPlain&&p&&item&&item->CtlType==ODT_BUTTON){UiColors colors;PaintButton(item,p->bodyFont,nullptr,S(6),ColorRef(colors.canvas),item->CtlID==IDOK,false,HotButton(item->hwndItem));return TRUE;}break;}
 case WM_CLOSE:DestroyWindow(h);return 0;
 case WM_DESTROY:if(p)p->done=true;return 0;}
 return DefWindowProcW(h,m,w,l);}
bool AskHeader(std::wstring& header,bool& includeName,bool& includeSerial){WNDCLASSW c={};c.lpfnWndProc=HeaderProc;c.hInstance=instance;c.lpszClassName=L"Waymark.ProductionHeader";c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.hbrBackground=nullptr;RegisterClassW(&c);
 RECT o={};GetWindowRect(window,&o);HeaderPrompt p;HWND h=CreateWindowExW(WS_EX_DLGMODALFRAME,c.lpszClassName,L"Waymark - Production Report",WS_POPUP|WS_CAPTION|WS_SYSMENU,o.left+S(60),o.top+S(80),S(390),S(244),window,nullptr,instance,nullptr);if(!h)return false;SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&p));CanvasFrame(h,overviewPlain);
 HWND label=CreateWindowW(L"STATIC",L"Report number, such as the order ID. It names the file.",WS_CHILD|WS_VISIBLE,S(16),S(12),S(350),S(36),h,nullptr,instance,nullptr);
 p.edit=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,S(16),S(54),S(350),S(26),h,reinterpret_cast<HMENU>(100),instance,nullptr);
 p.include=CreateWindowW(L"BUTTON",L"Print the file name at the top of the report",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,S(16),S(90),S(350),S(24),h,reinterpret_cast<HMENU>(101),instance,nullptr); // unticked: the sheet starts with Computer:
 p.serial=CreateWindowW(L"BUTTON",L"Include the serial number",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,S(16),S(118),S(350),S(24),h,reinterpret_cast<HMENU>(102),instance,nullptr); // off by default: the PC serial (or the motherboard's) from the firmware
 p.ok=CreateWindowW(L"BUTTON",L"Save report...",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_DISABLED|(overviewPlain?BS_DEFPUSHBUTTON:BS_OWNERDRAW),S(150),S(160),S(120),S(30),h,reinterpret_cast<HMENU>(IDOK),instance,nullptr);
 HWND cancel=CreateWindowW(L"BUTTON",L"Cancel",WS_CHILD|WS_VISIBLE|WS_TABSTOP|(overviewPlain?0:BS_OWNERDRAW),S(278),S(160),S(88),S(30),h,reinterpret_cast<HMENU>(IDCANCEL),instance,nullptr);
 if(!overviewPlain)for(HWND b:{p.ok,cancel})TrackHover(b);
 for(HWND child:{label,p.edit,p.include,p.serial,p.ok,cancel})SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(p.bodyFont?p.bodyFont:GetStockObject(DEFAULT_GUI_FONT)),TRUE);SendMessageW(p.edit,EM_SETLIMITTEXT,60,0);
 EnableWindow(window,FALSE);ShowWindow(h,SW_SHOW);SetFocus(p.edit);MSG m={};bool quit=false;
 while(!p.done){const BOOL got=GetMessageW(&m,nullptr,0,0);if(got<=0){quit=got==0;DestroyWindow(h);break;}if(!IsDialogMessageW(h,&m)){TranslateMessage(&m);DispatchMessageW(&m);}}
 EnableWindow(window,TRUE);SetForegroundWindow(window);if(quit)PostQuitMessage(static_cast<int>(m.wParam));header=p.text;includeName=p.includeName;includeSerial=p.includeSerial;return p.accepted;}
bool ChooseReportPath(const std::wstring& name,std::wstring& path){const HRESULT init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);IFileSaveDialog* d=nullptr;bool chosen=false;
 if(SUCCEEDED(CoCreateInstance(CLSID_FileSaveDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&d)))){static const GUID client={0x6c1e3c52,0x7a3d,0x4a0e,{0x9b,0x51,0x2d,0x41,0x77,0x0c,0x5e,0x10}};d->SetClientGuid(client);
  // First use opens in Documents (elevated WayFile would otherwise start in System32); later Windows reopens the last folder.
  {IShellItem* documents=nullptr;if(SUCCEEDED(SHGetKnownFolderItem(FOLDERID_Documents,KF_FLAG_DEFAULT,nullptr,IID_PPV_ARGS(&documents)))){d->SetDefaultFolder(documents);documents->Release();}}
 
  COMDLG_FILTERSPEC types[]={{L"Text report",L"*.txt"}};d->SetFileTypes(1,types);d->SetDefaultExtension(L"txt");d->SetFileName(name.c_str());d->SetTitle(L"Save production report");DWORD options=0;d->GetOptions(&options);d->SetOptions(options|FOS_OVERWRITEPROMPT|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST);
  if(SUCCEEDED(d->Show(window))){IShellItem* item=nullptr;if(SUCCEEDED(d->GetResult(&item))){PWSTR chosenPath=nullptr;if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&chosenPath))){path=chosenPath;CoTaskMemFree(chosenPath);chosen=true;}item->Release();}}d->Release();}
 if(SUCCEEDED(init))CoUninitialize();return chosen;}
void PollProductionReport(){
 if(!productionRun || !productionRun->ready.load())return;
 auto completed=productionRun;productionRun.reset();KillTimer(window,8);EnableWindow(productionButton,TRUE);EnableWindow(refresh,!inventoryRun);
 if(!completed->error.empty()){SetWindowTextW(subtitle,completed->error.c_str());return;}
 std::wstring path;if(!ChooseReportPath(completed->name,path)){SetWindowTextW(subtitle,L"Production report not saved.");return;}
 const auto& text=completed->text;
 const bool saved=atomic_text_save::save(path,std::wstring(text.begin(),text.end()));
 SetWindowTextW(subtitle,(saved?L"Production report saved: "+path:L"The production report could not be saved to "+path).c_str());}
void SaveProductionReport(){
 if(productionRun)return;
 std::wstring header;bool includeName=false,includeSerial=false;if(!AskHeader(header,includeName,includeSerial))return;const auto name=production::fileName(header);if(name.empty()){SetWindowTextW(subtitle,L"The header needs a letter or digit; it also names the file.");return;}
 try{auto pending=std::make_shared<ProductionRun>();pending->name=name;
  std::thread([pending,title=includeName?header:std::wstring(),includeSerial]{try{auto facts=production::live::collect();if(!includeSerial)facts.serial.clear();pending->text=production::ascii(production::format(title,facts));}catch(...){pending->error=L"The production report could not be collected. Try Production Report again.";}pending->ready.store(true);}).detach();
  productionRun=pending;EnableWindow(productionButton,FALSE);EnableWindow(refresh,FALSE);SetWindowTextW(subtitle,L"Building production report in the background... Close this window to cancel saving.");SetTimer(window,8,100,nullptr);
 }catch(...){SetWindowTextW(subtitle,L"The production report worker could not start. Try Production Report again.");}
}
void SelectTab(int index){
 currentTab=index;for(int i=0;i<10;++i){SendMessageW(tabButtons[i],BM_SETCHECK,i==index?BST_CHECKED:BST_UNCHECKED,0);InvalidateRect(tabButtons[i],nullptr,FALSE);}
 Render();
}
// House header (Fable M3): margins 24, brand icon, title (80,12), subtitle (80,48), buttons right with Refresh far right, tabs y=84, list y=126.
void Layout(){RECT r;GetClientRect(window,&r);const int margin=S(24),width=std::max(0,int(r.right)-2*margin),right=int(r.right)-margin;
 const int refreshW=S(100),copyW=S(112),reportW=S(152),gap=S(8),refreshX=right-refreshW,copyX=refreshX-gap-copyW,reportX=copyX-gap-reportW;
 MoveWindow(brand,margin,S(12),S(40),S(40),TRUE);
 MoveWindow(heading,S(80),S(12),std::max(0,reportX-S(92)),S(36),TRUE);MoveWindow(subtitle,S(80),S(48),std::max(0,right-S(80)),S(28),TRUE);
 MoveWindow(productionButton,reportX,S(14),reportW,S(32),TRUE);MoveWindow(copy,copyX,S(14),copyW,S(32),TRUE);MoveWindow(refresh,refreshX,S(14),refreshW,S(32),TRUE);
 // Tab buttons take their label width plus padding (up to 16 px a side), squeezed evenly when the window is narrow.
 int labelW[10]={},total=0;HDC dc=GetDC(window);HGDIOBJ old=SelectObject(dc,font);
 for(int i=0;i<10;++i){wchar_t text[40]={};GetWindowTextW(tabButtons[i],text,40);SIZE size={};GetTextExtentPoint32W(dc,text,lstrlenW(text),&size);labelW[i]=size.cx;total+=size.cx;}
 SelectObject(dc,old);ReleaseDC(window,dc);
 const int tabGap=S(2),pad=std::clamp((width-9*tabGap-total)/20,S(4),S(16));int x=margin;
 for(int i=0;i<10;++i){const int w=labelW[i]+2*pad;MoveWindow(tabButtons[i],x,S(84),w,S(32),TRUE);x+=w+tabGap;}
 MoveWindow(list,margin,S(126),width,std::max(0,int(r.bottom)-S(126)-margin),TRUE);ListView_SetColumnWidth(list,0,S(176));ListView_SetColumnWidth(list,1,std::max(0,width-S(176)-UiScrollbarWidth(list)-2));}
void Fonts(){
 if(font)DeleteObject(font);if(titleFont)DeleteObject(titleFont);
 font=UiMakeFont(UiRole::Body,dpi);
 titleFont=UiMakeFont(UiRole::Title,dpi);
 SendMessageW(subtitle,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);for(HWND tab:tabButtons)SendMessageW(tab,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);SendMessageW(brand,STM_SETICON,reinterpret_cast<WPARAM>(LoadImageW(instance,MAKEINTRESOURCEW(206),IMAGE_ICON,S(40),S(40),LR_SHARED)),0);SendMessageW(copy,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);SendMessageW(productionButton,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
 SendMessageW(heading,WM_SETFONT,reinterpret_cast<WPARAM>(titleFont),TRUE);SendMessageW(list,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);SendMessageW(refresh,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
}
void RefreshOverviewTheme(){
 overviewPlain=HighContrastOn();UiColors colors;HBRUSH next=CreateSolidBrush(overviewPlain?GetSysColor(COLOR_WINDOW):ColorRef(colors.canvas));if(overviewCanvas)DeleteObject(overviewCanvas);overviewCanvas=next;
 CanvasFrame(window,overviewPlain);Fonts();
 for(HWND button:{productionButton,copy,refresh}){LONG_PTR style=GetWindowLongPtrW(button,GWL_STYLE);SetWindowLongPtrW(button,GWL_STYLE,(style&~BS_TYPEMASK)|(overviewPlain?BS_PUSHBUTTON:BS_OWNERDRAW));TrackHover(button);}
 for(HWND tab:tabButtons){LONG_PTR style=GetWindowLongPtrW(tab,GWL_STYLE)&~(BS_TYPEMASK|BS_PUSHLIKE);SetWindowLongPtrW(tab,GWL_STYLE,style|(overviewPlain?BS_AUTORADIOBUTTON|BS_PUSHLIKE:BS_OWNERDRAW));TrackHover(tab);} // High Contrast: system push-like radio buttons show the chosen tab pressed

 const COLORREF back=overviewPlain?GetSysColor(COLOR_WINDOW):ColorRef(colors.surface),text=overviewPlain?GetSysColor(COLOR_WINDOWTEXT):ColorRef(colors.ink);
 ListView_SetBkColor(list,back);ListView_SetTextBkColor(list,back);ListView_SetTextColor(list,text);
 RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_ERASE);
}
LRESULT CALLBACK Proc(HWND h,UINT m,WPARAM w,LPARAM l){
 switch(m){
 case WM_CREATE:{window=h;
 subtitle=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_ENDELLIPSIS,0,0,0,0,h,nullptr,instance,nullptr);
 productionButton=CreateWindowW(L"BUTTON",L"Production Report",WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,0,0,h,reinterpret_cast<HMENU>(5),instance,nullptr);
 copy=CreateWindowW(L"BUTTON",L"Copy report",WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,0,0,h,reinterpret_cast<HMENU>(3),instance,nullptr);
 brand=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_ICON|SS_REALSIZECONTROL,0,0,0,0,h,nullptr,instance,nullptr);
 {const wchar_t* categories[]={L"Overview",L"Device",L"Windows",L"Hardware",L"Network",L"Storage",L"Graphics",L"Monitors",L"Bluetooth",L"Cameras"};for(int i=0;i<10;++i)tabButtons[i]=CreateWindowW(L"BUTTON",categories[i],WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,0,0,0,0,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(FirstTabId+i)),instance,nullptr);currentTab=0;SendMessageW(tabButtons[0],BM_SETCHECK,BST_CHECKED,0);}
 heading=CreateWindowW(L"STATIC",L"System Overview",WS_CHILD|WS_VISIBLE,0,0,0,0,h,nullptr,instance,nullptr);refresh=CreateWindowW(L"BUTTON",L"Refresh",WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,0,0,h,reinterpret_cast<HMENU>(1),instance,nullptr);list=CreateWindowW(WC_LISTVIEWW,L"Device, Windows, hardware, network and storage",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_SHOWSELALWAYS|LVS_NOCOLUMNHEADER,0,0,0,0,h,reinterpret_cast<HMENU>(2),instance,nullptr);ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);ListView_EnableGroupView(list,TRUE);LVCOLUMNW c={};c.mask=LVCF_TEXT|LVCF_WIDTH;c.cx=S(170);c.pszText=const_cast<wchar_t*>(L"Detail");ListView_InsertColumn(list,0,&c);c.pszText=const_cast<wchar_t*>(L"Value");ListView_InsertColumn(list,1,&c);RefreshOverviewTheme();Populate();Layout();return 0;}
 case WM_THEMECHANGED:case WM_SETTINGCHANGE:case WM_SYSCOLORCHANGE:RefreshOverviewTheme();Layout();return 0;
 case WM_ERASEBKGND:{RECT r={};GetClientRect(h,&r);FillRect(reinterpret_cast<HDC>(w),&r,overviewCanvas?overviewCanvas:GetSysColorBrush(COLOR_WINDOW));return 1;}
 case WM_DRAWITEM:{auto item=reinterpret_cast<DRAWITEMSTRUCT*>(l);if(!overviewPlain&&item&&item->CtlType==ODT_BUTTON){UiColors colors;
  if(static_cast<int>(item->CtlID)==FirstTabId+currentTab){ // the chosen tab: tinted fill, accent outline, as the suite's tab buttons
   HBRUSH ground=CreateSolidBrush(ColorRef(colors.canvas));FillRect(item->hDC,&item->rcItem,ground);DeleteObject(ground);
   RECT shape={item->rcItem.left+1,item->rcItem.top+1,item->rcItem.right-2,item->rcItem.bottom-2};FillRound(item->hDC,shape,S(6),ColorRef(colors.selection),ColorRef(colors.accent),2);
   wchar_t caption[40]={};GetWindowTextW(item->hwndItem,caption,40);HGDIOBJ old=SelectObject(item->hDC,font);SetBkMode(item->hDC,TRANSPARENT);SetTextColor(item->hDC,ColorRef(colors.accent));
   DrawTextW(item->hDC,caption,-1,&item->rcItem,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);SelectObject(item->hDC,old);
   if((item->itemState&ODS_FOCUS)&&!(item->itemState&ODS_NOFOCUSRECT)){RECT ring=shape;InflateRect(&ring,-S(3),-S(3));DrawFocusRect(item->hDC,&ring);}
  }else PaintButton(item,font,nullptr,S(6),ColorRef(colors.canvas),false,false,HotButton(item->hwndItem));
  return TRUE;}break;}
 case WM_TIMER:if(w==7){PollInventory();return 0;}if(w==8){PollProductionReport();return 0;}break;
 case WM_SIZE:Layout();return 0;
 case WM_NOTIFY:if(reinterpret_cast<NMHDR*>(l)->code==LVN_KEYDOWN && reinterpret_cast<NMLVKEYDOWN*>(l)->wVKey==VK_F5){Populate();return 0;}break;
 case WM_COMMAND:if(LOWORD(w)>=FirstTabId&&LOWORD(w)<FirstTabId+10){SelectTab(LOWORD(w)-FirstTabId);return 0;}if(LOWORD(w)==3){CopyReport();return 0;}if(LOWORD(w)==5){SaveProductionReport();return 0;}if(LOWORD(w)==1){Populate();return 0;}break;
 case WM_GETMINMAXINFO:{auto size=reinterpret_cast<MINMAXINFO*>(l);size->ptMinTrackSize={S(740),S(480)};return 0;}
 case WM_DPICHANGED:{dpi=HIWORD(w);Fonts();auto r=reinterpret_cast<RECT*>(l);SetWindowPos(h,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER);return 0;}
 case WM_CTLCOLORSTATIC:{auto dc=reinterpret_cast<HDC>(w);UiColors colors;SetTextColor(dc,overviewPlain?GetSysColor(COLOR_WINDOWTEXT):ColorRef(reinterpret_cast<HWND>(l)==heading?colors.ink:colors.muted));SetBkColor(dc,overviewPlain?GetSysColor(COLOR_WINDOW):ColorRef(colors.canvas));return reinterpret_cast<LRESULT>(overviewCanvas?overviewCanvas:GetSysColorBrush(COLOR_WINDOW));}
 case WM_CLOSE:DestroyWindow(h);return 0;
 case WM_DESTROY:KillTimer(h,7);KillTimer(h,8);inventoryRun.reset();productionRun.reset();window=nullptr;list=nullptr;DeleteObject(font);DeleteObject(titleFont);font=titleFont=nullptr;if(overviewCanvas)DeleteObject(overviewCanvas);overviewCanvas=nullptr;sections.clear();return 0;
 }
 return DefWindowProcW(h,m,w,l);
}
}
void ShowSystemOverview(HINSTANCE image,HWND owner){
 INITCOMMONCONTROLSEX controls={sizeof(controls),ICC_LISTVIEW_CLASSES};if(!InitCommonControlsEx(&controls))return;
 if(window){ShowWindow(window,SW_RESTORE);SetForegroundWindow(window);return;}
 instance=image;HDC dc=GetDC(owner);dpi=static_cast<unsigned>(GetDeviceCaps(dc,LOGPIXELSX));ReleaseDC(owner,dc);if(!dpi)dpi=96;
 WNDCLASSW cls={};cls.hInstance=image;cls.lpfnWndProc=Proc;cls.lpszClassName=L"Waymark.SystemOverview";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.hbrBackground=nullptr;cls.hIcon=LoadIconW(image,MAKEINTRESOURCEW(206));RegisterClassW(&cls);
 RECT work={};SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);int width=S(780),height=S(720);if(height>work.bottom-work.top-S(40))height=work.bottom-work.top-S(40);
 HWND h=CreateWindowW(cls.lpszClassName,L"Waymark - System Overview",WS_OVERLAPPEDWINDOW,work.left+S(40),work.top+S(20),width,height,owner,nullptr,image,nullptr);if(h)ShowWindow(h,SW_SHOWNORMAL);
}
bool SystemOverviewOpen(){return window!=nullptr;}
bool RouteSystemOverviewMessage(MSG& message){
 if(!window || GetAncestor(message.hwnd,GA_ROOT)!=window)return false;
 if(message.message==WM_KEYDOWN && message.wParam==VK_F5){SendMessageW(window,WM_COMMAND,1,0);return true;}
 return IsDialogMessageW(window,&message)!=FALSE;
}

bool TestNativeSystemOverview(){
 ShowSystemOverview(GetModuleHandleW(nullptr),nullptr);HWND original=window;
 auto wait=[](){DWORD start=GetTickCount();while(inventoryRun && GetTickCount()-start<30000){MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}PollInventory();Sleep(5);}return !inventoryRun;};
 bool ok=wait() && original && list && ListView_GetItemCount(list)>=12 && ListView_GetGroupCount(list)==9 && GetDlgItem(original,5)==productionButton && IsWindowEnabled(productionButton);
 ShowSystemOverview(GetModuleHandleW(nullptr),nullptr);ok=ok && window==original;
 if(original){MSG key={};key.hwnd=copy;key.message=WM_KEYDOWN;key.wParam=VK_F5;ok=ok && RouteSystemOverviewMessage(key) && wait() && ListView_GetItemCount(list)>=12;SetWindowPos(original,nullptr,0,0,S(740),S(480),SWP_NOMOVE|SWP_NOZORDER);RECT r={};GetClientRect(list,&r);ok=ok && r.right>0 && r.bottom>0;DestroyWindow(original);}
 ok=ok && !window && !font && !titleFont;
 const auto twins=CompactRows({{L"Device",L"JBL"},{L"JBL / Status",L"Started"},{L"Device",L"JBL"},{L"JBL / Status",L"Present (not started)"}});
 const auto single=CompactRows({{L"Adapter / Dedicated VRAM",L"1 MB"},{L"Adapter / Status",L"Started"}});
 ok=ok && twins.size()==4 && twins[0].label==L"Device" && twins[2].label==L"Device" && twins[3].value==L"Present (not started)" && single.size()==3 && single[0].label==L"Device" && single[1].label==L"Dedicated VRAM";
 {std::vector<AdapterRows> adapters{{L"A",{{L"A / Dedicated VRAM",L"1 MB"}}},{L"B",{{L"B / Dedicated VRAM",L"2 MB"}}}};std::vector<Row> rows;
  for(const wchar_t* n:{L"A",L"B"}){rows.push_back({L"Device",n});rows.push_back({std::wstring(n)+L" / Status",L"Started"});TakeAdapterRows(adapters,n,rows);}
  const auto two=CompactRows(rows);int devices=0;for(const auto& r:two)if(r.label==L"Device")++devices;ok=ok && devices==2 && two.size()==6 && two[2].label==L"Dedicated VRAM" && two[5].value==L"2 MB";} // two GPUs: each listed once
 ok=ok && IsoDate(L"08/25/2026")==L"2026-08-25" && IsoDate(L"3-3-2026")==L"2026-03-03" && IsoDate(L"2026-11-12")==L"2026-11-12" && IsoDate(L"Unavailable")==L"Unavailable" && IsoDate(L"13/40/2026")==L"13/40/2026";
 return ok;
}

bool TestWebcamDetection(){
 const bool classification=IsWebcamDevice(L"Camera",false)&&IsWebcamDevice(L"Image",true)&&
  IsWebcamDevice(L"MEDIA",true)&&!IsWebcamDevice(L"Image",false)&&!IsWebcamDevice(L"Printer",false);
 const auto absent=CameraSection({});const auto present=CameraSection({{L"Device",L"Integrated Webcam"}});
 return classification&&absent.rows.size()==2&&absent.rows[0].label==L"Installed"&&absent.rows[0].value==L"No"&&
  absent.rows[1].value==L"No webcam detected"&&present.rows.size()==2&&present.rows[0].value==L"Yes";
}

// Production Report: the exact layout, wrapping, file name, SMBIOS and EDID parsing, then a live sheet from this PC.
bool TestProductionReport(){using namespace production;bool ok=true;std::string failed;auto expect=[&](bool v,const char* what){if(!v){failed+=std::string("FAILED: ")+what;ok=false;}};
 Facts f;f.computer=L"EUROCOM RAPTOR X16";f.cpu=L"Intel Core Ultra 9 290HX Plus (Arrow Lake-S/HX)";f.clock=L"3100 MHz @ 1496 MHz";f.motherboard=L"EUROCOM X56xWNx";f.bios=L"1.07.13eu, 04/28/2026";f.chipset=L"Intel HM870 (Arrow Lake-HX PCH)";f.memory=L"65536 MBytes @ 2800 MHz";
 f.modules={L"32768 MB PC44800 DDR5 SDRAM - Micron CT32G56C46S5.M8B1",L"32768 MB PC44800 DDR5 SDRAM - Micron CT32G56C46S5.M8B1"};f.graphics={{L"Intel Arrow Lake-S/HX NPU - Neural Processing Unit (Movidius VPU3720) [CLEVO/KAPOK COMPUTER]",L""}};
 f.drives={{L"Drive 1:",L"Samsung SSD 9100 PRO 2TB, 2.0 TB, NVMe"}};f.network={L"Intel Wi-Fi 7 BE200 320MHz"};f.os=L"Microsoft Windows 11 Professional (x64) Build 26300.9457";f.monitorName=L"BOE [Unknown Model: BOE0D55]";f.monitorPart=L"NE160QDM-NZL";
 f.gpu={L"NVIDIA GeForce RTX 5070 Ti Laptop GPU",L"PCI\\VEN_10DE&DEV_2F58&SUBSYS_57001558&REV_A1\\0CD3B526EA2DB04800",L"NVIDIA GeForce RTX 5070 Ti Laptop GPU, NVIDIA compatible",L"NVIDIA GeForce RTX 5070 Ti Laptop GPU",ramText(12ull<<30),L"32.0.16.1692"};f.bluetooth=L"[00000011] Bluetooth Device (Personal Area Network)";
 const auto r=format(L"210419",f);
 expect(r.rfind(std::wstring(37,L' ')+L"210419\r\n\r\nComputer:      EUROCOM RAPTOR X16\r\nCPU:           Intel Core Ultra 9 290HX Plus (Arrow Lake-S/HX)\r\n               3100 MHz @ 1496 MHz\r\n",0)==0,"header centred, then the summary\n");
 expect(r.find(L"Memory:        65536 MBytes @ 2800 MHz\r\n               - 32768 MB PC44800 DDR5 SDRAM - Micron CT32G56C46S5.M8B1\r\n")!=std::wstring::npos,"memory modules under the memory line\n");
 expect(r.find(L"Graphics:      Intel Arrow Lake-S/HX NPU - Neural Processing Unit\r\n               (Movidius VPU3720) [CLEVO/KAPOK COMPUTER]\r\n")!=std::wstring::npos,"long graphics names wrap under the value\n");
 expect(r.find(L"\r\n\r\nMonitor Name:          BOE [Unknown Model: BOE0D55]\r\nMonitor Name (Manuf):  NE160QDM-NZL\r\n\r\nName:                  NVIDIA GeForce RTX 5070 Ti Laptop GPU\r\n")!=std::wstring::npos,"panel and GPU blocks with padded labels\n");
 expect(r.find(L"PNP Device ID:         PCI\\VEN_10DE&DEV_2F58&SUBSYS_57001558&REV_A1\\\r\n                       0CD3B526EA2DB04800\r\n")!=std::wstring::npos,"the PNP ID wraps at the backslash\n");
 expect(r.find(L"Adapter RAM:           12.00 GB (12,884,901,888 bytes)\r\n")!=std::wstring::npos,"adapter RAM in GB and grouped bytes\n");
 {const std::wstring last=L"Installed:             Yes\r\n";expect(r.size()>=last.size()&&r.compare(r.size()-last.size(),last.size(),last)==0,"ends with the Bluetooth block\n");}
 size_t longest=0;for(size_t at=0;at<r.size();){const auto end=r.find(L"\r\n",at);longest=std::max(longest,end-at);at=end+2;}expect(longest<=80&&r.find(L'\t')==std::wstring::npos&&r.find(L"\r\r")==std::wstring::npos&&r.find(L"\n\n")==std::wstring::npos,"no line over 80, no tabs, CR LF only\n");
 expect(line(L"",0,std::wstring(80,L'a'))==std::wstring(80,L'a')+L"\r\n"&&line(L"",0,std::wstring(100,L'b'))==std::wstring(80,L'b')+L"\r\n"+std::wstring(20,L'b')+L"\r\n","80 fits, a value without break characters is cut at 80\n");
 expect(fileName(L"210/415 ")==L"210-415.txt"&&fileName(L" . ").empty()&&ascii(L"Intel\u00ae Arc\u2122 \u00e9")=="Intel Arc ?","file name and ASCII rules\n");
 expect(driveSize(2000398934016ull)==L"2.0 TB"&&driveSize(1000204886016ull)==L"1.0 TB"&&driveSize(999960000000ull)==L"1.0 TB"&&driveSize(500107862016ull)==L"500.1 GB","drive size in decimal GB, TB from 1000 GB (999.96 GB rounds up to 1.0 TB)\n");
 expect(format(L"",f).rfind(L"Computer:      EUROCOM RAPTOR X16\r\n",0)==0,"no header line when the file name is not printed\n");
 {auto option=[](const wchar_t* name,BYTE type,BYTE sub){std::vector<BYTE> b{1,0,0,0,0,0};for(const wchar_t* c=name;;++c){b.push_back(BYTE(*c));b.push_back(BYTE(*c>>8));if(!*c)break;}const size_t at=b.size();b.insert(b.end(),{type,sub,8,0,0,0,0,0,0x7f,0xff,4,0});b[4]=BYTE(b.size()-at);return b;};
  const auto ubuntu=option(L"ubuntu",4,1),windows=option(L"Windows Boot Manager",4,1),usb=option(L"UEFI: SanDisk",4,1),pxe=option(L"Fedora",3,11);
  expect(parseLoadOption(ubuntu.data(),ubuntu.size()).name==L"ubuntu"&&otherSystemEntry(parseLoadOption(ubuntu.data(),ubuntu.size()))&&!otherSystemEntry(parseLoadOption(windows.data(),windows.size()))&&!otherSystemEntry(parseLoadOption(usb.data(),usb.size()))&&!otherSystemEntry(parseLoadOption(pxe.data(),pxe.size())),"boot entries: an installed system yes; Windows Boot Manager, USB and non-disk entries no\n");
  {std::vector<BYTE> b{1,0,0,0,46,0,'u',0,0,0};const GUID id={0x11223344,0x5566,0x7788,{1,2,3,4,5,6,7,8}};std::vector<BYTE> hd(42,0);hd[0]=4;hd[1]=1;hd[2]=42;memcpy(hd.data()+24,&id,16);hd[40]=2;hd[41]=2;
   b.insert(b.end(),hd.begin(),hd.end());b.insert(b.end(),{0x7f,0xff,4,0});const auto e=parseLoadOption(b.data(),b.size());expect(e.disk&&e.hasPartition&&IsEqualGUID(e.partition,id),"boot entry carries its GPT partition ID\n");}
  {BootEntry e;e.hasPartition=true;e.partition={1,2,3,{4,5,6,7,8,9,10,11}};GUID other=e.partition;other.Data1=99;const std::vector<std::pair<GUID,DWORD>> ids{{e.partition,0}};
   expect(bootEntryDisk(e,{},{})==~0u&&bootEntryDisk(e,{{other,0}},{})==~0u&&bootEntryDisk(BootEntry{},ids,{})==~0u,"a boot entry whose partition is on no disk is skipped\n");
   expect(bootEntryDisk(e,ids,{})==0&&bootEntryDisk(e,ids,{{1,5ull<<30}})==1&&bootEntryDisk(e,ids,{{1,5ull<<30},{2,5ull<<30}})==0,"a boot entry names the one Linux disk, else its boot partition's disk\n");}
  Facts g=f;g.otherOs={L"Ubuntu - drive 2",L"Windows 10 Build 19045 - drive 3 (E:)"};expect(format(L"",g).find(L"Build 26300.9457\r\nOther OS:      Ubuntu - drive 2\r\n               Windows 10 Build 19045 - drive 3 (E:)\r\n")!=std::wstring::npos,"other systems listed under the OS line\n");}
 {Facts g=f;g.sound={L"Realtek Audio"};const auto t=format(L"",g);expect(t.find(L"Drive 1:       Samsung SSD 9100 PRO 2TB, 2.0 TB, NVMe\r\nSound:         Realtek Audio\r\nNetwork:       Intel Wi-Fi 7 BE200 320MHz\r\nOS:            Microsoft Windows 11 Professional (x64) Build 26300.9457\r\n")!=std::wstring::npos,"drive, sound, network and OS lines in order\n");}
 {std::vector<BYTE> c(36+3*136,0);c[12]=4;c[15]=3;for(int i=0;i<3;++i){BYTE* d=c.data()+36+i*136;memcpy(d,"Samsung SSD 990 PRO 1TB                 ",40);d[107]=2;d[108]=255;const unsigned long long blocks=1953525168ull;for(int k=0;k<8;++k)d[128+k]=BYTE(blocks>>(8*k));}
  c[36+2*136+105]=2;const auto raid=parseRaidConfig(c.data(),c.size());Facts v;int count=0;
  expect(addDrive(v,count,L"Intel Raid 5 Volume, 2.0 TB, "+raid.level,raid)==L"RAID volume"&&addDrive(v,count,L"Samsung SSD 870 EVO 1TB, 1.0 TB, SATA",{})==L"drive 4","drive numbers: RAID members first, then the next drive\n");
  expect(raid.level==L"RAID 5"&&raid.members.size()==3&&format(L"",v).find(L"Drive 1:       Samsung SSD 990 PRO 1TB, 1.0 TB, NVMe\r\nDrive 2:       Samsung SSD 990 PRO 1TB, 1.0 TB, NVMe\r\nDrive 3:       Samsung SSD 990 PRO 1TB, 1.0 TB, NVMe\r\nRAID:          Intel Raid 5 Volume, 2.0 TB, RAID 5 - Drive 1, Drive 2\r\n               (spare: Drive 3)\r\nDrive 4:       Samsung SSD 870 EVO 1TB, 1.0 TB, SATA\r\n")!=std::wstring::npos,"RAID members numbered, RAID line names them and the spare\n");
  expect(parseRaidConfig(c.data(),20).members.empty(),"a short CSMI answer is ignored\n");
  c[36+108]=0;c[36+136+108]=3;const auto typed=parseRaidConfig(c.data(),c.size());expect(typed.members.size()==3&&typed.members[0].text==L"Samsung SSD 990 PRO 1TB, 1.0 TB"&&typed.members[1].text==L"Samsung SSD 990 PRO 1TB, 1.0 TB, SATA","a member of unknown drive type prints no bus; SATA is named\n");}
 BYTE e[128]={0,255,255,255,255,255,255,0,0x09,0xE5,0x55,0x0D};const char part[]="NE160QDM-NZL\n ";BYTE* d=e+54;d[3]=0xFE;memcpy(d+5,part,13);unsigned sum=0;for(int i=0;i<127;++i)sum+=e[i];e[127]=static_cast<BYTE>((256-sum%256)%256);
 const auto panel=parseEdid(e,128);expect(panel.name==L"BOE [Unknown Model: BOE0D55]"&&panel.part==L"NE160QDM-NZL","EDID panel name and part number\n");
 std::vector<BYTE> t;auto put=[&](std::initializer_list<int> b){for(int v:b)t.push_back(static_cast<BYTE>(v));};auto strs=[&](std::initializer_list<const char*> items){for(auto s:items){while(*s)t.push_back(static_cast<BYTE>(*s++));t.push_back(0);}t.push_back(0);};
 put({0,0x12,0,0,1,2,0,0,3,0,0,0,0,0,0,0,0,0});strs({"American Megatrends","1.07.13eu","04/28/2026"});put({1,0x1B,1,0,1,2,0,3});t.resize(t.size()+0x1B-8,0);strs({"EUROCOM","RAPTOR X16","SN123456"});put({2,8,2,0,1,2,0,0});strs({"EUROCOM","X56xWNx"});
 for(int m=0;m<2;++m){std::vector<BYTE> s(0x28,0);s[0]=17;s[1]=0x28;s[0x0C]=0xFF;s[0x0D]=0x7F;s[0x12]=0x22;s[0x15]=0xE0;s[0x16]=0x15;s[0x17]=1;s[0x1A]=2;s[0x1C]=0x00;s[0x1D]=0x80;s[0x20]=0xE0;s[0x21]=0x15;t.insert(t.end(),s.begin(),s.end());strs({"Micron","CT32G56C46S5.M8B1    "});}
 put({127,4,0,0});t.push_back(0);t.push_back(0);std::vector<BYTE> raw={0,3,4,0};const DWORD length=static_cast<DWORD>(t.size());for(int i=0;i<4;++i)raw.push_back(static_cast<BYTE>(length>>(8*i)));raw.insert(raw.end(),t.begin(),t.end());
 const auto sm=parseSmbios(raw);expect(sm.biosVersion==L"1.07.13eu"&&sm.biosDate==L"04/28/2026"&&sm.systemMaker==L"EUROCOM"&&sm.systemProduct==L"RAPTOR X16"&&sm.systemSerial==L"SN123456"&&sm.boardProduct==L"X56xWNx"&&sm.totalMB==65536&&sm.clock==2800&&sm.modules.size()==2&&sm.modules[0]==L"32768 MB PC44800 DDR5 SDRAM - Micron CT32G56C46S5.M8B1","SMBIOS system, board, BIOS and DDR5 modules\n");
 const auto here=live::collect();const auto sheet=format(L"TEST-0001",here);
 expect(!here.computer.empty()&&!here.cpu.empty()&&!here.motherboard.empty()&&!here.bios.empty()&&!here.chipset.empty()&&!here.memory.empty()&&!here.drives.empty()&&!here.network.empty()&&!here.os.empty()&&!here.gpu.name.empty()&&sheet.find(L"\r\nOS:            ")!=std::wstring::npos&&sheet.find(L"\r\nDrive 1:       ")!=std::wstring::npos,"live facts from this PC, with drive and OS lines on the sheet\n");
 wchar_t temp[MAX_PATH]={};GetTempPathW(MAX_PATH,temp);const std::wstring out=std::wstring(temp)+L"Waymark-production-report-selftest.txt";const auto bytes=failed+ascii(sheet);HANDLE h=CreateFileW(out.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(h!=INVALID_HANDLE_VALUE){DWORD n=0;WriteFile(h,bytes.data(),static_cast<DWORD>(bytes.size()),&n,nullptr);CloseHandle(h);}
 return ok;}
