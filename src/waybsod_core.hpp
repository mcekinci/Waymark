#pragma once
#include <windows.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>
// WayBSOD's engine: reads Windows kernel crash dumps itself (64-bit PAGEDU64 and 32-bit PAGEDUMP headers; small
// "triage" dumps also carry the loaded drivers and the crashing thread's stack), names the driver the crash points at
// with a stated confidence, explains the stop code in plain words with what to try, finds patterns across crashes and
// writes a plain-text report. Only reads files; never changes them. Tests build dumps in memory.
namespace waybsod {

using Bytes=std::vector<unsigned char>;
inline bool fits(const Bytes& b,std::uint64_t at,std::uint64_t n){return at<=b.size()&&n<=b.size()-at;}
template<class T> T get(const Bytes& b,std::uint64_t at){T v{};if(fits(b,at,sizeof(T)))std::memcpy(&v,b.data()+static_cast<std::size_t>(at),sizeof(T));return v;}
inline std::wstring lower(std::wstring s){for(auto& c:s)c=static_cast<wchar_t>(towlower(c));return s;}

// Dump types as Windows writes them in the header.
inline const wchar_t* dumpTypeName(std::uint32_t type){
 switch(type){case 1:return L"Complete memory dump";case 2:return L"Kernel memory dump";case 3:return L"Header-only dump";case 4:return L"Small memory dump";
  case 5:return L"Complete memory dump";case 6:return L"Kernel memory dump";case 7:return L"Automatic memory dump";default:return L"Memory dump";}
}
struct Module {std::wstring name;std::uint64_t base=0;std::uint32_t size=0,stamp=0;bool contains(std::uint64_t a)const{return size&&a>=base&&a-base<size;}};
struct Dump {
 bool valid=false,wide=false;std::wstring problem; // problem: why only part (or none) of the dump could be read
 std::uint32_t machine=0,build=0,cpus=0,type=0,code=0;std::array<std::uint64_t,4> params{};std::uint64_t time=0,ip=0;
 std::vector<Module> modules;std::vector<std::size_t> stack; // stack: modules[] indices met on the crashing thread's stack, top first
};
// Header and triage layouts (Windows' DUMP_HEADER64/32 and TRIAGE_DUMP64/32; offsets from the file start).
struct Layout {std::uint64_t header,machine,cpus,code,params,type,time,context,ip,entryBase,entrySize,entryStamp,nameAt;std::uint32_t word;};
inline constexpr Layout Wide{0x2000,0x30,0x34,0x38,0x40,0xF98,0xFA8,0x348,0xF8,8+0x30,8+0x40,8+0x80,0,8};
inline constexpr Layout Narrow{0x1000,0x20,0x24,0x28,0x2C,0xF88,0xFC0,0x320,0xB8,4+0x18,4+0x20,4+0x44,0,4};
inline std::uint64_t word(const Bytes& b,std::uint64_t at,std::uint32_t size){return size==8?get<std::uint64_t>(b,at):get<std::uint32_t>(b,at);}

// b: the start of the file (for small dumps the first few MB hold everything), fileSize: the whole file's size.
inline Dump parse(const Bytes& b,std::uint64_t fileSize){
 Dump d;
 if(b.size()<8||std::memcmp(b.data(),"PAGE",4)!=0||(std::memcmp(b.data()+4,"DU64",4)!=0&&std::memcmp(b.data()+4,"DUMP",4)!=0)){d.problem=L"Not a Windows crash dump.";return d;}
 d.wide=std::memcmp(b.data()+4,"DU64",4)==0;const auto& L=d.wide?Wide:Narrow;
 if(b.size()<L.header||fileSize<L.header){d.problem=L"The dump is cut short: its header is incomplete (the PC may have lost power while writing it).";return d;}
 d.valid=true;d.build=get<std::uint32_t>(b,0x0C);d.machine=get<std::uint32_t>(b,L.machine);d.cpus=get<std::uint32_t>(b,L.cpus);d.code=get<std::uint32_t>(b,L.code);
 for(std::size_t i=0;i<4;++i)d.params[i]=word(b,L.params+i*L.word,L.word);
 d.type=get<std::uint32_t>(b,L.type);d.time=get<std::uint64_t>(b,L.time);d.ip=word(b,L.context+L.ip,L.word);
 if(d.type!=4){d.problem=std::wstring(dumpTypeName(d.type))+L": the stop code was read; its driver list needs a debugger.";return d;}
 // Triage part: driver list (name in the string pool, base, size, link time) and the raw stack of the crashing thread.
 const auto T=L.header;
 const auto stackAt=get<std::uint32_t>(b,T+0x28),stackSize=get<std::uint32_t>(b,T+0x2C),listAt=get<std::uint32_t>(b,T+0x30),count=get<std::uint32_t>(b,T+0x34),poolAt=get<std::uint32_t>(b,T+0x38);
 const std::uint64_t stride=poolAt>listAt&&count?(poolAt-listAt)/count:(d.wide?144:0x50);
 if(!count||count>4096||stride<L.entryStamp+4||!fits(b,listAt,stride*count)){d.problem=L"The dump is incomplete: its driver list could not be read.";return d;}
 for(std::uint32_t i=0;i<count;++i){
  const std::uint64_t e=listAt+stride*i;const auto nameAt=get<std::uint32_t>(b,e);const auto chars=get<std::uint32_t>(b,nameAt);
  if(!chars||chars>260||!fits(b,static_cast<std::uint64_t>(nameAt)+4,2ull*chars))continue;
  Module m;m.name.resize(chars);std::memcpy(m.name.data(),b.data()+nameAt+4,2*static_cast<std::size_t>(chars));
  m.base=word(b,e+L.entryBase,L.word);m.size=get<std::uint32_t>(b,e+L.entrySize);m.stamp=get<std::uint32_t>(b,e+L.entryStamp);d.modules.push_back(std::move(m));
 }
 const auto owner=[&](std::uint64_t a)->std::optional<std::size_t>{for(std::size_t i=0;i<d.modules.size();++i)if(d.modules[i].contains(a))return i;return {};};
 const auto note=[&](std::uint64_t a){if(const auto m=owner(a);m&&(d.stack.empty()||d.stack.back()!=*m))d.stack.push_back(*m);};
 note(d.ip);
 if(fits(b,stackAt,stackSize))for(std::uint64_t o=0;o+L.word<=stackSize;o+=L.word)note(word(b,stackAt+o,L.word));
 else d.problem=L"The dump is incomplete: the crash stack could not be read.";
 return d;
}

// The Windows kernel, its hardware layer and the watchdog that writes live reports: on nearly every such stack, so never
// "the cause" when anything else is there.
inline bool core(const std::wstring& name){const auto n=lower(name);return n==L"hal.dll"||n==L"watchdog.sys"||n.rfind(L"ntoskrnl",0)==0||n.rfind(L"ntkrnl",0)==0||n.rfind(L"ntkrpamp",0)==0||n.rfind(L"ntkrla57",0)==0;}
// Drivers that ship with Windows. Used when the driver file is not on disk to ask its publisher (offline, another PC's dump).
inline bool windowsDriver(const std::wstring& name){
 static const wchar_t* const names[]={L"acpi.sys",L"afd.sys",L"ahcache.sys",L"cdrom.sys",L"ci.dll",L"classpnp.sys",L"clfs.sys",L"cng.sys",L"disk.sys",L"dxgkrnl.sys",L"dxgmms1.sys",L"dxgmms2.sys",
  L"fltmgr.sys",L"fvevol.sys",L"fwpkclient.sys",L"hdaudbus.sys",L"hidclass.sys",L"hidparse.sys",L"hidusb.sys",L"http.sys",L"intelppm.sys",L"amdppm.sys",L"kbdclass.sys",L"kbdhid.sys",L"ks.sys",L"ksecdd.sys",
  L"ksecpkg.sys",L"mouclass.sys",L"mouhid.sys",L"mrxsmb.sys",L"mrxsmb20.sys",L"msrpc.sys",L"ndis.sys",L"netio.sys",L"nwifi.sys",L"ntfs.sys",L"partmgr.sys",L"pci.sys",L"pdc.sys",L"portcls.sys",
  L"rdbss.sys",L"refs.sys",L"srv2.sys",L"srvnet.sys",L"storahci.sys",L"stornvme.sys",L"storport.sys",L"tcpip.sys",L"tm.sys",L"ucx01000.sys",L"usbccgp.sys",L"usbhub3.sys",L"usbxhci.sys",L"usbport.sys",
  L"usbstor.sys",L"vmbus.sys",L"volmgr.sys",L"volmgrx.sys",L"volsnap.sys",L"wdf01000.sys",L"wdfldr.sys",L"wdfilter.sys",L"wd.sys",L"win32k.sys",L"win32kbase.sys",L"win32kfull.sys",L"wof.sys",
  L"wpprecorder.sys",L"bam.sys",L"ndiswan.sys",L"ndu.sys",L"netbt.sys",L"tdx.sys",L"wfplwfs.sys",L"wcifs.sys",L"cldflt.sys",L"bindflt.sys",L"storqosflt.sys",L"spaceport.sys",L"ataport.sys",L"msahci.sys",
  L"watchdog.sys",L"cdd.dll",L"basicdisplay.sys",L"basicrender.sys",L"monitor.sys",L"wdiwifi.sys",L"vwififlt.sys",L"netadaptercx.sys",L"acpiex.sys",L"intelpep.sys",L"msisadrv.sys",
  L"nsiproxy.sys",L"npfs.sys",L"msfs.sys",L"mup.sys",L"fileinfo.sys",L"filecrypt.sys",L"luafv.sys",L"dxgkrnl.sys",L"umbus.sys",L"hidi2c.sys",L"i8042prt.sys",L"usbhub.sys",L"usbehci.sys",L"rdyboost.sys",L"iorate.sys"};
 const auto n=lower(name);if(core(n))return true;for(const auto* x:names)if(n==x)return true;return false;
}

enum class Confidence {None,Low,Medium,High};
inline const wchar_t* confidenceName(Confidence c){return c==Confidence::High?L"High":c==Confidence::Medium?L"Medium":c==Confidence::Low?L"Low":L"Not named";}
struct Cause {std::wstring driver;Confidence confidence=Confidence::None;std::wstring why;};
// The parameter that holds the faulting code address for the codes that have one (index into params).
inline std::optional<std::size_t> faultParam(std::uint32_t code){
 switch(code&~0x10000000u){case 0x0A:case 0xD1:return 3;case 0x50:return 2;case 0x1E:case 0x3B:case 0x7E:case 0x8E:case 0x116:case 0x117:return 1;default:return {};}
}
// microsoft(name): true when the driver is Windows' own (the caller asks the file's publisher, or uses windowsDriver).
inline Cause causedBy(const Dump& d,const std::function<bool(const std::wstring&)>& microsoft){
 if(d.modules.empty())return {L"",Confidence::None,d.valid?L"This dump has no driver list, so no driver can be named from it.":L"The dump could not be read."};
 for(const auto i:d.stack){const auto& m=d.modules[i];if(!core(m.name)&&!microsoft(m.name))return {m.name,Confidence::High,L"The first driver not made by Microsoft on the crashing thread's stack."};}
 if(const auto p=faultParam(d.code))for(const auto& m:d.modules)if(m.contains(d.params[*p])&&!core(m.name))
  return {m.name,microsoft(m.name)?Confidence::Medium:Confidence::High,L"The address the stop code names lies inside this driver."};
 for(const auto i:d.stack){const auto& m=d.modules[i];if(!core(m.name))return {m.name,Confidence::Medium,L"A Windows driver on the crashing thread's stack. Such drivers usually crash because of what another driver or device passed to them."};}
 return {d.modules[d.stack.empty()?0:d.stack.front()].name,Confidence::Low,L"Only the Windows kernel is on the stack: the cause is a driver or hardware that left no trace there."};
}

// The stop codes a technician meets, in plain words. area decides which Waymark tool is offered.
enum class Area {Driver,Memory,Hardware,Storage,Graphics,Power,Usb,Windows,Manual};
struct Code {std::uint32_t code;const wchar_t* name;Area area;const wchar_t* plain;std::array<const wchar_t*,3> steps;};
inline const std::vector<Code>& codes(){
 static const std::vector<Code> table={
  {0x0A,L"IRQL_NOT_LESS_OR_EQUAL",Area::Driver,L"A driver touched memory it may not use at that moment.",{L"Update or roll back the driver named as the cause.",L"If no third-party driver is named, test the memory: faulty RAM causes this too.",nullptr}},
  {0xD1,L"DRIVER_IRQL_NOT_LESS_OR_EQUAL",Area::Driver,L"A driver used a memory address it may not use at that moment; the driver named is usually right.",{L"Update, roll back or remove the driver named as the cause.",L"Network, VPN and antivirus drivers are the usual ones.",nullptr}},
  {0x1E,L"KMODE_EXCEPTION_NOT_HANDLED",Area::Driver,L"A driver hit an error it did not handle.",{L"Update or roll back the driver named as the cause.",L"If it repeats with different drivers, test the memory.",nullptr}},
  {0x3B,L"SYSTEM_SERVICE_EXCEPTION",Area::Driver,L"A driver failed while doing work for a program.",{L"Update or roll back the driver named as the cause.",L"Graphics and antivirus drivers are common here.",nullptr}},
  {0x7E,L"SYSTEM_THREAD_EXCEPTION_NOT_HANDLED",Area::Driver,L"A driver's own work thread failed.",{L"Update or roll back the driver named as the cause.",L"If it appeared after a Windows update, check the PC maker for newer chipset and storage drivers.",nullptr}},
  {0x8E,L"KERNEL_MODE_EXCEPTION_NOT_HANDLED",Area::Driver,L"A driver hit an error it did not handle.",{L"Update or roll back the driver named as the cause.",L"If it repeats with different drivers, test the memory.",nullptr}},
  {0x50,L"PAGE_FAULT_IN_NONPAGED_AREA",Area::Driver,L"Something read memory that was not there: a faulty driver, damaged RAM or a failing drive.",{L"Update or roll back the driver named as the cause.",L"Test the memory, then check the system drive.",nullptr}},
  {0xBE,L"ATTEMPTED_WRITE_TO_READONLY_MEMORY",Area::Driver,L"A driver tried to write to protected memory.",{L"Update or remove the driver named as the cause.",nullptr,nullptr}},
  {0xFC,L"ATTEMPTED_EXECUTE_OF_NOEXECUTE_MEMORY",Area::Driver,L"A driver tried to run code from data memory.",{L"Update or remove the driver named as the cause.",L"Scan for malware if no driver is named.",nullptr}},
  {0xC4,L"DRIVER_VERIFIER_DETECTED_VIOLATION",Area::Driver,L"Driver Verifier caught a driver breaking the rules (it is only on when someone turned it on).",{L"The driver named as the cause is at fault: update or remove it.",L"Turn Driver Verifier off when done: verifier /reset, then restart.",nullptr}},
  {0xC9,L"DRIVER_VERIFIER_IOMANAGER_VIOLATION",Area::Driver,L"Driver Verifier caught a driver mishandling a request.",{L"The driver named as the cause is at fault: update or remove it.",L"Turn Driver Verifier off when done: verifier /reset, then restart.",nullptr}},
  {0xCE,L"DRIVER_UNLOADED_WITHOUT_CANCELLING_PENDING_OPERATIONS",Area::Driver,L"A driver unloaded while it still had work queued.",{L"Update or remove the driver named as the cause.",nullptr,nullptr}},
  {0xD5,L"DRIVER_PAGE_FAULT_IN_FREED_SPECIAL_POOL",Area::Driver,L"A driver used memory after giving it back.",{L"Update or remove the driver named as the cause.",nullptr,nullptr}},
  {0xF7,L"DRIVER_OVERRAN_STACK_BUFFER",Area::Driver,L"A driver wrote past the end of its buffer.",{L"Update or remove the driver named as the cause; scan for malware.",nullptr,nullptr}},
  {0xC2,L"BAD_POOL_CALLER",Area::Driver,L"A driver misused shared kernel memory.",{L"Update or remove the driver named as the cause.",L"Antivirus and old VPN drivers are common here.",nullptr}},
  {0xC5,L"DRIVER_CORRUPTED_EXPOOL",Area::Driver,L"A driver damaged shared kernel memory.",{L"Update or remove the driver named as the cause.",L"Test the memory if it keeps happening.",nullptr}},
  {0x19,L"BAD_POOL_HEADER",Area::Memory,L"Shared kernel memory was found damaged: a driver wrote where it should not, or RAM is faulty.",{L"Test the memory.",L"Update or remove recently installed drivers, antivirus first.",nullptr}},
  {0x1A,L"MEMORY_MANAGEMENT",Area::Memory,L"Windows found its memory bookkeeping damaged: usually RAM, sometimes a driver.",{L"Test the memory; reset any memory overclock (XMP/EXPO) to default.",L"Update the driver named as the cause, if any.",nullptr}},
  {0x4E,L"PFN_LIST_CORRUPT",Area::Memory,L"Windows' list of physical memory pages was damaged: usually RAM or a storage driver.",{L"Test the memory.",L"Update storage and chipset drivers.",nullptr}},
  {0x139,L"KERNEL_SECURITY_CHECK_FAILURE",Area::Driver,L"Windows found its own data damaged and stopped to stay safe: a driver, RAM or damaged system files.",{L"Update or remove the driver named as the cause.",L"Test the memory.",L"Repair Windows files: sfc /scannow, then DISM /Online /Cleanup-Image /RestoreHealth (administrator Command Prompt)."}},
  {0x13A,L"KERNEL_MODE_HEAP_CORRUPTION",Area::Driver,L"Kernel heap memory was damaged, almost always by a driver (graphics and audio drivers lead).",{L"Update the graphics and audio drivers with clean installs.",L"Test the memory if no driver is named.",nullptr}},
  {0x109,L"CRITICAL_STRUCTURE_CORRUPTION",Area::Memory,L"Windows' protected core was changed: faulty RAM, a driver patching the kernel, or malware.",{L"Test the memory.",L"Remove old anti-cheat, overclocking or system tweak tools; scan for malware.",nullptr}},
  {0x124,L"WHEA_UNCORRECTABLE_ERROR",Area::Hardware,L"The hardware itself reported a fatal error: CPU, memory, PCIe device, overheating or unstable overclock or undervolt.",{L"Reset BIOS overclock, XMP/EXPO and undervolt settings to default.",L"Check CPU temperatures under load.",L"Update the BIOS and chipset drivers."}},
  {0x9C,L"MACHINE_CHECK_EXCEPTION",Area::Hardware,L"The CPU reported a fatal hardware error.",{L"Reset overclock settings to default and check temperatures.",L"Update the BIOS.",nullptr}},
  {0x101,L"CLOCK_WATCHDOG_TIMEOUT",Area::Hardware,L"A CPU core stopped answering: unstable CPU, overclock, BIOS or a stuck driver.",{L"Reset overclock and undervolt settings; update the BIOS and chipset drivers.",L"Check CPU temperatures under load.",nullptr}},
  {0x12B,L"FAULTY_HARDWARE_CORRUPTED_PAGE",Area::Memory,L"Memory content changed by itself: faulty RAM.",{L"Test the memory; reseat or replace the RAM modules.",nullptr,nullptr}},
  {0x133,L"DPC_WATCHDOG_VIOLATION",Area::Driver,L"A driver kept the CPU busy far too long (storage, network and graphics drivers, or old SSD firmware).",{L"Update the driver named as the cause, plus storage controller and SSD firmware.",L"Run WayLate to see which driver holds the CPU.",nullptr}},
  {0x9F,L"DRIVER_POWER_STATE_FAILURE",Area::Power,L"A device did not finish going to sleep or waking up.",{L"Update the driver named as the cause (often network, USB or graphics).",L"Update the BIOS and chipset drivers; try with fast startup off.",nullptr}},
  {0xA0,L"INTERNAL_POWER_ERROR",Area::Power,L"Windows' power management hit a fatal error, often while hibernating.",{L"Update the BIOS and chipset drivers.",L"Check the system drive: hibernation writes a large file.",nullptr}},
  {0x7A,L"KERNEL_DATA_INPAGE_ERROR",Area::Storage,L"Windows could not read back memory it had saved to the drive: a failing drive, cable or controller, or RAM.",{L"Check the system drive's health and SMART data.",L"Reseat the drive cable; update SSD firmware.",L"Test the memory."}},
  {0x77,L"KERNEL_STACK_INPAGE_ERROR",Area::Storage,L"Windows could not read back saved memory from the drive.",{L"Check the system drive's health and SMART data.",L"Test the memory.",nullptr}},
  {0x7B,L"INACCESSIBLE_BOOT_DEVICE",Area::Storage,L"Windows could not reach its own drive while starting: a storage mode change in the BIOS, a missing storage driver or a failing drive.",{L"Undo any BIOS storage mode change (AHCI/RAID/VMD).",L"Check the system drive's health.",nullptr}},
  {0xF4,L"CRITICAL_OBJECT_TERMINATION",Area::Storage,L"A process Windows cannot live without stopped, often because the drive stopped answering.",{L"Check the system drive's health; update SSD firmware.",L"Repair Windows files: sfc /scannow, then DISM /Online /Cleanup-Image /RestoreHealth.",nullptr}},
  {0x154,L"UNEXPECTED_STORE_EXCEPTION",Area::Storage,L"Windows' memory compression store failed, usually because of the drive.",{L"Check the system drive's health; update SSD firmware.",L"Test the memory.",nullptr}},
  {0x24,L"NTFS_FILE_SYSTEM",Area::Storage,L"The NTFS file system driver failed: damaged file system or failing drive.",{L"Check the system drive's health.",L"Run chkdsk C: /f and restart.",nullptr}},
  {0xEF,L"CRITICAL_PROCESS_DIED",Area::Windows,L"A process Windows cannot live without stopped: damaged system files, a failed update or a failing drive.",{L"Repair Windows files: sfc /scannow, then DISM /Online /Cleanup-Image /RestoreHealth.",L"Check the system drive's health.",L"Undo the most recent update if it started then."}},
  {0x116,L"VIDEO_TDR_FAILURE",Area::Graphics,L"The graphics card stopped responding and could not be reset.",{L"Clean-install the GPU driver from the GPU maker.",L"Reset GPU overclocks; check GPU temperature and power cables.",nullptr}},
  {0x117,L"VIDEO_TDR_TIMEOUT_DETECTED",Area::Graphics,L"The graphics card stopped responding; Windows reset it and carried on (no blue screen).",{L"Clean-install the GPU driver from the GPU maker.",L"Reset GPU overclocks; check GPU temperature.",nullptr}},
  {0x141,L"VIDEO_ENGINE_TIMEOUT_DETECTED",Area::Graphics,L"A graphics engine stopped responding; Windows recovered.",{L"Clean-install the GPU driver from the GPU maker.",nullptr,nullptr}},
  {0x10E,L"VIDEO_MEMORY_MANAGEMENT_INTERNAL",Area::Graphics,L"The graphics driver damaged its own memory bookkeeping.",{L"Clean-install the GPU driver from the GPU maker.",nullptr,nullptr}},
  {0x119,L"VIDEO_SCHEDULER_INTERNAL_ERROR",Area::Graphics,L"The graphics scheduler hit a fatal error.",{L"Clean-install the GPU driver from the GPU maker.",L"Reset GPU overclocks.",nullptr}},
  {0xFE,L"BUGCODE_USB_DRIVER",Area::Usb,L"A USB driver failed.",{L"Unplug USB devices and hubs; update the chipset and USB drivers.",nullptr,nullptr}},
  {0x144,L"BUGCODE_USB3_DRIVER",Area::Usb,L"The USB 3 driver failed, usually because of a device or dock.",{L"Unplug docks and hubs first, then other USB devices; update the chipset and dock firmware.",nullptr,nullptr}},
  {0xE2,L"MANUALLY_INITIATED_CRASH",Area::Manual,L"Someone forced this crash on purpose (keyboard shortcut or a tool).",{L"Nothing to fix unless nobody meant to do it.",nullptr,nullptr}},
  {0x1C8,L"MANUALLY_INITIATED_POWER_BUTTON_HOLD",Area::Manual,L"The power button was held down and Windows saved a dump: the PC was stuck.",{L"Look at what the PC was doing when it hung; check the drive and drivers.",nullptr,nullptr}},
 };
 return table;
}
// Codes with the 0x10000000 flag (0x1000007E and so on) are the same errors.
inline const Code* lookup(std::uint32_t code){const auto base=code&~0x10000000u;for(const auto& c:codes())if(c.code==base)return &c;return nullptr;}
inline std::wstring hex(std::uint64_t v,int width=0){wchar_t b[24];swprintf_s(b,L"0x%0*llX",width,static_cast<unsigned long long>(v));return b;}
inline std::wstring codeText(std::uint32_t code){const auto* c=lookup(code);return (c?std::wstring(c->name)+L" ":std::wstring())+L"("+hex(code,code>0xFF?0:2)+L")";}
// What to try, with the Waymark tool that does it.
inline std::wstring toolFor(Area area,const std::wstring& driver){
 const auto n=lower(driver);
 if(n==L"ndis.sys"||n==L"tcpip.sys"||n==L"netio.sys"||n.find(L"netw")==0||n.find(L"rt6")==0||n.find(L"rt64")==0||n.find(L"e1")==0||n.find(L"bcm")==0||n.find(L"athw")==0||n.find(L"rtwlan")==0||n.find(L"mtkwl")==0)
  return L"WayNet: update or reinstall the network driver from Waymark's driver packs.";
 switch(area){
  case Area::Memory:return L"WDIAG: run the memory test.";
  case Area::Hardware:return L"WDIAG: run the memory test and watch CPU temperatures.";
  case Area::Storage:return L"Drive Health: check the system drive.";
  case Area::Graphics:return L"Update the GPU driver with a clean install from the GPU maker.";
  case Area::Driver:case Area::Power:return driver.empty()||core(driver)?L"WDIAG: run the memory test (no driver could be named).":L"Update, roll back or remove "+driver+L".";
  default:return L"";
 }
}

// One crash as the list shows it: from a dump, from the event log only (dump not kept), or a live report (no blue screen).
enum class Source {Dump,LogOnly,Live};
inline const wchar_t* sourceName(Source s){return s==Source::Live?L"Live report (no blue screen)":s==Source::LogOnly?L"Event log only (no dump kept)":L"Dump file";}
struct Crash {std::uint64_t time=0;std::uint32_t code=0;std::array<std::uint64_t,4> params{};Source source=Source::Dump;std::wstring path,problem;std::uint32_t build=0,type=0;Cause cause;std::vector<Module> modules;std::vector<std::size_t> stack;};
inline Crash fromDump(const Dump& d,const std::wstring& path,bool live,const std::function<bool(const std::wstring&)>& microsoft){
 Crash c;c.time=d.time;c.code=d.code;c.params=d.params;c.source=live?Source::Live:Source::Dump;c.path=path;c.problem=d.problem;c.build=d.build;c.type=d.type;c.cause=causedBy(d,microsoft);c.modules=d.modules;c.stack=d.stack;return c;
}

// Event log: "The computer has rebooted from a bugcheck. The bugcheck was: 0x0000000a (0x..., 0x..., 0x..., 0x...)."
// (event 1001, its first data value), and Kernel-Power 41's BugcheckCode.
struct Logged {std::uint64_t time=0;std::uint32_t code=0;std::array<std::uint64_t,4> params{};std::wstring dump;};
inline std::optional<Logged> parseBugcheck(const std::wstring& text){
 const auto at=text.find(L"0x");if(at==std::wstring::npos)return {};
 Logged l;wchar_t* end=nullptr;const auto code=wcstoull(text.c_str()+at,&end,16);if(end==text.c_str()+at||code>0xFFFFFFFFull)return {};l.code=static_cast<std::uint32_t>(code);
 auto p=text.find(L'(',static_cast<std::size_t>(end-text.c_str()));
 for(std::size_t i=0;i<4&&p!=std::wstring::npos;++i){const auto x=text.find(L"0x",p);if(x==std::wstring::npos)break;l.params[i]=wcstoull(text.c_str()+x,&end,16);p=static_cast<std::size_t>(end-text.c_str());}
 return l;
}
inline constexpr std::uint64_t Minute=60ull*10000000ull;
// Adds logged crashes whose dump was not kept (deleted, never written, or the disk was full); a logged crash that
// matches a dump (same code, logged up to an hour after the crash, or naming the dump file) is not listed twice.
inline void merge(std::vector<Crash>& crashes,const std::vector<Logged>& logged){
 for(const auto& l:logged){
  if(!l.code)continue;
  const auto file=lower(l.dump.substr(l.dump.find_last_of(L"\\/")==std::wstring::npos?0:l.dump.find_last_of(L"\\/")+1));
  bool known=false;
  for(const auto& c:crashes){
   const auto own=lower(c.path.substr(c.path.find_last_of(L"\\/")==std::wstring::npos?0:c.path.find_last_of(L"\\/")+1));
   if((!file.empty()&&file==own)||((c.code&~0x10000000u)==(l.code&~0x10000000u)&&(c.time?(l.time+5*Minute>=c.time&&l.time<=c.time+60*Minute):l.time+5*Minute>=c.time))){known=true;break;}
  }
  if(known)continue;
  Crash c;c.time=l.time;c.code=l.code;c.params=l.params;c.source=Source::LogOnly;c.path=l.dump;c.cause={L"",Confidence::None,L"Only the event log entry is left: no dump file to name a driver from."};crashes.push_back(std::move(c));
 }
 std::sort(crashes.begin(),crashes.end(),[](const Crash& a,const Crash& b){return a.time>b.time;});
}

inline std::wstring when(std::uint64_t filetime){
 if(!filetime)return L"Unknown time";FILETIME f{static_cast<DWORD>(filetime),static_cast<DWORD>(filetime>>32)};SYSTEMTIME u{},l{};
 if(!FileTimeToSystemTime(&f,&u)||!SystemTimeToTzSpecificLocalTime(nullptr,&u,&l))return L"Unknown time";
 wchar_t b[32];swprintf_s(b,L"%04u-%02u-%02u %02u:%02u",l.wYear,l.wMonth,l.wDay,l.wHour,l.wMinute);return b;
}
// Patterns across blue screens (live reports are left out: Windows recovered from those). The first line is the headline.
// changed(driver): when that driver's file was installed or updated on this disk (0 when unknown).
inline std::vector<std::wstring> patterns(const std::vector<Crash>& crashes,const std::function<std::uint64_t(const std::wstring&)>& changed){
 std::vector<std::wstring> out;std::vector<const Crash*> blue;for(const auto& c:crashes)if(c.source!=Source::Live)blue.push_back(&c);
 if(blue.empty()){out.push_back(crashes.empty()?L"No crashes recorded on this Windows.":L"No blue screens; only live reports, which Windows recovered from.");return out;}
 const auto of=[&](std::size_t n){return std::to_wstring(n)+L" of "+std::to_wstring(blue.size())+L" blue screens";};
 std::map<std::wstring,std::size_t> drivers;std::map<std::uint32_t,std::size_t> stops;
 for(const auto* c:blue){if(c->cause.confidence>=Confidence::Medium&&!core(c->cause.driver))++drivers[lower(c->cause.driver)];++stops[c->code&~0x10000000u];}
 std::wstring topDriver;std::size_t driverCount=0;for(const auto& [n,k]:drivers)if(k>driverCount){driverCount=k;topDriver=n;}
 std::uint32_t topCode=0;std::size_t codeCount=0;for(const auto& [c,k]:stops)if(k>codeCount){codeCount=k;topCode=c;}
 if(driverCount>=2){std::wstring name=topDriver;for(const auto* c:blue)if(lower(c->cause.driver)==topDriver){name=c->cause.driver;break;}out.push_back(name+L" is named in "+of(driverCount)+L".");}
 if(codeCount>=2)out.push_back(codeText(topCode)+L" in "+of(codeCount)+L".");
 if(blue.size()>=3&&stops.size()>=3&&driverCount<2)out.push_back(std::to_wstring(stops.size())+L" different stop codes and no common driver: faulty memory or unstable hardware is more likely than one driver. Run the memory test in WDIAG.");
 // A driver installed or updated shortly before the first crash naming it.
 for(const auto& [n,k]:drivers){std::uint64_t first=0;std::wstring name;for(const auto* c:blue)if(lower(c->cause.driver)==n&&(!first||c->time<first)){first=c->time;name=c->cause.driver;}
  const auto t=changed?changed(name):0;if(t&&first&&t<=first&&first-t<=14ull*24*60*Minute){const auto days=(first-t)/(24*60*Minute);
   out.push_back(name+L" was installed or updated on "+when(t).substr(0,10)+L", "+(days==0?std::wstring(L"the same day as"):std::to_wstring(days)+(days==1?L" day before":L" days before"))+L" its first crash.");}}
 if(out.empty())out.push_back(blue.size()==1?L"One blue screen recorded.":std::to_wstring(blue.size())+L" blue screens with no common driver or stop code.");
 return out;
}

// Where crash records live in a Windows folder (this PC's, or an offline one picked in WinPE).
struct Place {std::wstring path;bool live=false;};
inline std::vector<Place> dumpFiles(const std::wstring& windows){
 std::vector<Place> out;const auto scan=[&](const std::wstring& folder,bool live){WIN32_FIND_DATAW f{};HANDLE h=FindFirstFileW((folder+L"\\*.dmp").c_str(),&f);if(h==INVALID_HANDLE_VALUE)return;
  do{if(!(f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))out.push_back({folder+L"\\"+f.cFileName,live});}while(FindNextFileW(h,&f));FindClose(h);};
 scan(windows+L"\\Minidump",false);
 if(GetFileAttributesW((windows+L"\\MEMORY.DMP").c_str())!=INVALID_FILE_ATTRIBUTES)out.push_back({windows+L"\\MEMORY.DMP",false});
 const auto live=windows+L"\\LiveKernelReports";scan(live,true);
 WIN32_FIND_DATAW f{};HANDLE h=FindFirstFileW((live+L"\\*").c_str(),&f);
 if(h!=INVALID_HANDLE_VALUE){do{if((f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&f.cFileName[0]!=L'.')scan(live+L"\\"+f.cFileName,true);}while(FindNextFileW(h,&f));FindClose(h);}
 return out;
}
// Reads only what a dump needs: small dumps up to 8 MB, other kinds just their header (a full dump can be tens of GB).
inline Dump readDump(const std::wstring& path,std::wstring* error=nullptr){
 HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
 if(h==INVALID_HANDLE_VALUE){const auto e=GetLastError();if(error)*error=e==ERROR_ACCESS_DENIED?L"Access denied: run WayBSOD as administrator to read this dump.":L"The dump could not be opened.";Dump d;d.problem=error?*error:L"";return d;}
 LARGE_INTEGER size{};GetFileSizeEx(h,&size);const auto total=static_cast<std::uint64_t>(size.QuadPart);
 Bytes b(static_cast<std::size_t>((std::min<std::uint64_t>)(total,0x2000)));DWORD got=0;
 if(!b.empty()&&ReadFile(h,b.data(),static_cast<DWORD>(b.size()),&got,nullptr))b.resize(got);else b.clear();
 const bool wide=b.size()>=8&&std::memcmp(b.data()+4,"DU64",4)==0;const auto typeAt=wide?Wide.type:Narrow.type;
 if(get<std::uint32_t>(b,typeAt)==4){
  const auto want=static_cast<std::size_t>((std::min<std::uint64_t>)(total,8ull<<20));const auto had=b.size();b.resize(want);
  if(want>had){DWORD more=0;if(ReadFile(h,b.data()+had,static_cast<DWORD>(want-had),&more,nullptr))b.resize(had+more);else b.resize(had);}
 }
 CloseHandle(h);return parse(b,total);
}

// The plain-text report: overview, patterns, then each crash with its explanation and what to try.
inline std::wstring report(const std::vector<Crash>& crashes,const std::vector<std::wstring>& found,const std::wstring& windows,const std::wstring& stamp,const std::wstring& computer,std::size_t restarts){
 std::wstring o=L"Waymark WayBSOD report\r\n"+stamp+L" · "+computer+L"\r\nWindows folder: "+windows+L"\r\n\r\nSummary\r\n";
 for(const auto& f:found)o+=f+L"\r\n";
 if(restarts)o+=std::to_wstring(restarts)+(restarts==1?L" restart":L" restarts")+L" without a clean shutdown and no stop code (power loss, holding the power button, or a hard hang).\r\n";
 o+=L"\r\nCrashes, newest first\r\n";
 if(crashes.empty())o+=L"None found.\r\n";
 for(std::size_t i=0;i<crashes.size();++i){const auto& c=crashes[i];const auto* k=lookup(c.code);
  o+=L"\r\n"+std::to_wstring(i+1)+L". "+when(c.time)+L"  "+codeText(c.code)+L"\r\n   Source: "+sourceName(c.source)+(c.path.empty()?L"":L" · "+c.path)+L"\r\n";
  o+=L"   Parameters: ";for(std::size_t p=0;p<4;++p)o+=(p?L", ":L"")+hex(c.params[p]);o+=L"\r\n";
  if(c.build)o+=L"   Windows build "+std::to_wstring(c.build)+L" · "+dumpTypeName(c.type)+L"\r\n";
  if(!c.problem.empty())o+=L"   Note: "+c.problem+L"\r\n";
  o+=L"   Caused by: "+(c.cause.driver.empty()?std::wstring(L"not named"):c.cause.driver)+L" (confidence: "+confidenceName(c.cause.confidence)+L"). "+c.cause.why+L"\r\n";
  if(!c.stack.empty()){o+=L"   On the stack: ";std::size_t n=0;for(const auto s:c.stack){if(n==8)break;o+=(n++?L" > ":L"")+c.modules[s].name;}o+=L"\r\n";}
  o+=L"   What it means: "+std::wstring(k?k->plain:L"No plain explanation for this code yet; search the code name on Microsoft Learn.")+L"\r\n";
  if(k)for(const auto* s:k->steps)if(s)o+=L"   - "+std::wstring(s)+L"\r\n";
  const auto tool=toolFor(k?k->area:Area::Driver,c.cause.confidence>=Confidence::Medium?c.cause.driver:L"");if(!tool.empty())o+=L"   Waymark: "+tool+L"\r\n";
 }
 return o;
}
}
