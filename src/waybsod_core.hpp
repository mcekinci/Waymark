#pragma once
#include "knowledge_base.hpp"
#include "windows_events.hpp"
#include "report_privacy.hpp"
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
 if(b.size()<8){d.problem=L"The dump is damaged. Its header is incomplete.";return d;}
 if(std::memcmp(b.data(),"PAGE",4)!=0||(std::memcmp(b.data()+4,"DU64",4)!=0&&std::memcmp(b.data()+4,"DUMP",4)!=0)){d.problem=L"Not a Windows crash dump. This format is unsupported.";return d;}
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
using knowledge::Area;
using Code=knowledge::StopCode;
inline const auto& codes(){return knowledge::stops;}
inline const Code* lookup(std::uint32_t code){return knowledge::stopCode(code);}
inline std::wstring hex(std::uint64_t v,int width=0){wchar_t b[24];swprintf_s(b,L"0x%0*llX",width,static_cast<unsigned long long>(v));return b;}
inline std::wstring codeText(std::uint32_t code){const auto* c=lookup(code);return (c?std::wstring(c->name)+L" ":std::wstring())+L"("+hex(code,code>0xFF?0:2)+L")";}
// What to try, with the Waymark tool that does it.
inline std::wstring toolFor(Area area,const std::wstring& driver){
 if(const auto* entry=knowledge::driver(driver);entry&&entry->route==knowledge::Kind::Volume)
  return L"Drive Health: check the system drive.";
 if(knowledge::networkDriver(driver))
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
inline const wchar_t* sourceName(Source s){return s==Source::Live?L"Live report (no blue screen)":s==Source::LogOnly?L"Event log only":L"Dump file";}
struct Crash {std::uint64_t time=0;std::uint32_t code=0;std::array<std::uint64_t,4> params{};Source source=Source::Dump;std::wstring path,problem;std::uint32_t build=0,type=0;Cause cause;std::vector<Module> modules;std::vector<std::size_t> stack;std::wstring related;};
inline Crash fromDump(const Dump& d,const std::wstring& path,bool live,const std::function<bool(const std::wstring&)>& microsoft){
 Crash c;c.time=d.time;c.code=d.code;c.params=d.params;c.source=live?Source::Live:Source::Dump;c.path=path;c.problem=d.problem;c.build=d.build;c.type=d.type;c.cause=causedBy(d,microsoft);c.modules=d.modules;c.stack=d.stack;return c;
}

// Event log: "The computer has rebooted from a bugcheck. The bugcheck was: 0x0000000a (0x..., 0x..., 0x..., 0x...)."
// (event 1001, its first data value), and Kernel-Power 41's BugcheckCode.
struct Logged {std::uint64_t time=0;std::uint32_t code=0;std::array<std::uint64_t,4> params{};std::wstring dump;unsigned id=1001;std::uint64_t record=0;std::wstring problem;};
inline std::optional<Logged> parseBugcheck(const std::wstring& text){
 const auto at=lower(text).find(L"0x");if(at==std::wstring::npos)return {};
 Logged l;wchar_t* end=nullptr;const auto code=wcstoull(text.c_str()+at,&end,16);if(end==text.c_str()+at||code>0xFFFFFFFFull)return {};l.code=static_cast<std::uint32_t>(code);
 auto p=text.find(L'(',static_cast<std::size_t>(end-text.c_str()));
 for(std::size_t i=0;i<4&&p!=std::wstring::npos;++i){const auto x=lower(text).find(L"0x",p);if(x==std::wstring::npos)break;l.params[i]=wcstoull(text.c_str()+x,&end,16);p=static_cast<std::size_t>(end-text.c_str());}
 return l;
}
inline constexpr std::uint64_t Minute=60ull*10000000ull;
inline std::wstring when(std::uint64_t filetime);
inline bool compatible(const std::array<std::uint64_t,4>& a,const std::array<std::uint64_t,4>& b){
 return a==b||a==decltype(Logged::params){}||b==decltype(Logged::params){};
}
// Each dump can explain one restart. Never let a reused file name override
// the stop code, time or parameters, or match a live recovery.
inline std::size_t merge(std::vector<Crash>& crashes,const std::vector<Logged>& logged){
 std::vector<win_events::RestartRecord> records;
 std::set<std::uint64_t> ids;
 for(std::size_t i=0;i<logged.size();++i){
  const auto& l=logged[i];
  if(l.record&&!ids.insert(l.record).second)continue;
  records.push_back({i,static_cast<std::int64_t>(l.time),l.id,l.code,l.params});
 }
 std::size_t restarts=0;
 for(const auto& group:win_events::correlate(std::move(records))){
  Logged event;std::wstring related;
  for(auto index:group){
   const auto& l=logged[index];
   related+=when(l.time)+L"   ·   Event "+std::to_wstring(l.id)+(l.record?L"   ·   Record "+std::to_wstring(l.record):L"")+L"\r\n";
   if(!l.code)continue;
   if(!event.code)event=l;
   if(!l.dump.empty()){event.dump=l.dump;event.problem=l.problem;}
   if(event.params==decltype(event.params){})event.params=l.params;
  }
  if(!event.code){++restarts;continue;}
  Crash* best=nullptr;std::uint64_t distance=6*Minute;
  for(auto& c:crashes){
   if(c.source!=Source::Dump||!c.related.empty()||!event.time||!c.time||
      ((c.code^event.code)&~0x10000000u)||!compatible(c.params,event.params))continue;
   const auto delta=event.time>=c.time?event.time-c.time:c.time-event.time;
   if(delta>5*Minute||(c.time>event.time&&delta>Minute))continue;
   if(delta<distance||(delta==distance&&lower(c.path)==lower(event.dump))){best=&c;distance=delta;}
  }
  if(best){best->related=related;continue;}
  Crash c;c.time=event.time;c.code=event.code;c.params=event.params;c.source=Source::LogOnly;
  c.path=event.dump;c.problem=event.problem;c.related=related;
  c.cause={L"",Confidence::None,L"Windows recorded this crash, but WayBSOD could not find a matching readable dump."};
  crashes.push_back(std::move(c));
 }
 std::sort(crashes.begin(),crashes.end(),[](const Crash& a,const Crash& b){return a.time>b.time;});
 return restarts;
}

inline std::wstring when(std::uint64_t filetime){
 if(!filetime)return L"Unknown time";FILETIME f{static_cast<DWORD>(filetime),static_cast<DWORD>(filetime>>32)};SYSTEMTIME u{},l{};
 if(!FileTimeToSystemTime(&f,&u)||!SystemTimeToTzSpecificLocalTime(nullptr,&u,&l))return L"Unknown time";
 wchar_t b[32];swprintf_s(b,L"%04u-%02u-%02u %02u:%02u",l.wYear,l.wMonth,l.wDay,l.wHour,l.wMinute);return b;
}
inline std::wstring datedDriver(const Crash& c){
 if(c.cause.driver.empty())return L"Not named";
 return c.cause.driver+L" · "+(c.time?when(c.time).substr(0,10):L"Date unknown");
}
inline std::wstring dumpSetting(DWORD mode){
 switch(mode){
  case 0:return L"Dumps off";
  case 1:return L"Complete dumps";
  case 2:return L"Kernel dumps";
  case 3:return L"Small dumps";
  case 7:return L"Automatic dumps";
  default:return L"Dumps unknown";
 }
}
inline std::wstring dumpReadiness(DWORD mode,bool pathIssue){
 const auto setting=dumpSetting(mode);
 if(!mode)return L"Crash dumps are disabled. In Startup and Recovery, choose a dump type to collect evidence at the next blue screen.";
 if(setting==L"Dumps unknown")return L"Could not confirm crash dump settings for this Windows installation. Review Startup and Recovery.";
 if(pathIssue)return setting+L" are enabled, but a configured path could not be confirmed. Check the dump location in Startup and Recovery.";
 return setting+L" are enabled. Windows may save evidence at the next blue screen. Check paging or dedicated dump space and free space at the destination.";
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
 if(driverCount>=2){const Crash* latest=nullptr;
  for(const auto* c:blue)if(c->cause.confidence>=Confidence::Medium&&lower(c->cause.driver)==topDriver&&(!latest||c->time>latest->time))latest=c;
  out.push_back(latest->cause.driver+L" is named in "+of(driverCount)+L". Last named "+when(latest->time).substr(0,10)+L".");}
 if(codeCount>=2)out.push_back(codeText(topCode)+L" in "+of(codeCount)+L".");
 if(blue.size()>=3&&stops.size()>=3&&driverCount<2)out.push_back(std::to_wstring(stops.size())+L" different stop codes and no common driver: faulty memory or unstable hardware is more likely than one driver. Run the memory test in WDIAG.");
 // A driver installed or updated shortly before the first crash naming it.
 for(const auto& [n,k]:drivers){std::uint64_t first=0;std::wstring name;for(const auto* c:blue)if(lower(c->cause.driver)==n&&(!first||c->time<first)){first=c->time;name=c->cause.driver;}
  const auto t=changed?changed(name):0;if(t&&first&&t<=first&&first-t<=14ull*24*60*Minute){const auto days=(first-t)/(24*60*Minute);
   out.push_back(name+L" was installed or updated on "+when(t).substr(0,10)+L", "+(days==0?std::wstring(L"the same day as"):std::to_wstring(days)+(days==1?L" day before":L" days before"))+L" its first crash ("+when(first).substr(0,10)+L").");}}
 if(out.empty())out.push_back(blue.size()==1?L"One blue screen recorded.":std::to_wstring(blue.size())+L" blue screens with no common driver or stop code.");
 return out;
}

// Where crash records live in a Windows folder (this PC's, or an offline one picked in WinPE).
struct Place {std::wstring path;bool live=false;};
// Resolve against the selected Windows, never the host's environment.
// An offline drive other than the original system drive is ambiguous.
inline std::wstring resolvePath(std::wstring path,const std::wstring& windows,bool local,wchar_t original=L'C'){
 if(windows.size()<3)return {};
 if(path.rfind(L"\\??\\",0)==0)path.erase(0,4);
 const auto key=lower(path);
 if(key.rfind(L"%systemroot%\\",0)==0)path=windows+path.substr(12);
 else if(key.rfind(L"%windir%\\",0)==0)path=windows+path.substr(8);
 else if(key.rfind(L"\\systemroot\\",0)==0)path=windows+path.substr(11);
 else if(key.rfind(L"%systemdrive%\\",0)==0)path=windows.substr(0,2)+path.substr(13);
 else if(!local&&!path.empty()){
  if(towupper(path[0])!=towupper(original))return {};
  path[0]=windows[0];
 }
 if(path.size()<4||!iswalpha(path[0])||path.substr(1,2)!=L":\\"||
    path.find_first_of(L"/:*?\"<>|%",2)!=path.npos||path.find(L"\\..")!=path.npos)return {};
 return path;
}
inline std::wstring systemLog(const std::wstring& windows){return windows+L"\\System32\\winevt\\Logs\\System.evtx";}
inline std::wstring eventWarning(bool opened,DWORD error,bool limited){
 if(!opened)return L"System event log unavailable (Windows error "+std::to_wstring(error)+L").";
 std::wstring text=error?L"Partial System log read (Windows error "+std::to_wstring(error)+L").":L"";
 if(limited)text+=(text.empty()?std::wstring{}:L" ")+L"Only the newest 2,000 restart reports were checked.";
 return text;
}
inline std::wstring openProblem(DWORD error){
 if(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND)return L"The referenced dump is missing.";
 if(error==ERROR_ACCESS_DENIED)return L"Access denied. Run WayBSOD as administrator to read this dump.";
 return L"The dump is inaccessible (Windows error "+std::to_wstring(error)+L").";
}
inline std::vector<Place> dumpFiles(const std::wstring& windows,const std::wstring& folderOverride={},bool* partial=nullptr){
 std::vector<Place> out;const auto scan=[&](const std::wstring& folder,bool live){WIN32_FIND_DATAW f{};HANDLE h=FindFirstFileW((folder+L"\\*.dmp").c_str(),&f);if(h==INVALID_HANDLE_VALUE){
   const auto error=GetLastError();if(partial&&error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_PATH_NOT_FOUND)*partial=true;return;
  }
  do{if(!(f.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))out.push_back({folder+L"\\"+f.cFileName,live});}while(FindNextFileW(h,&f));if(partial&&GetLastError()!=ERROR_NO_MORE_FILES)*partial=true;FindClose(h);};
 if(!folderOverride.empty())scan(folderOverride,lower(folderOverride+L"\\").find(L"\\livekernelreports\\")!=std::wstring::npos);
 scan(windows+L"\\Minidump",false);
 if(GetFileAttributesW((windows+L"\\MEMORY.DMP").c_str())!=INVALID_FILE_ATTRIBUTES)out.push_back({windows+L"\\MEMORY.DMP",false});
 const auto live=windows+L"\\LiveKernelReports";scan(live,true);
 WIN32_FIND_DATAW f{};HANDLE h=FindFirstFileW((live+L"\\*").c_str(),&f);
 if(h!=INVALID_HANDLE_VALUE){do{if((f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&!(f.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)&&f.cFileName[0]!=L'.')scan(live+L"\\"+f.cFileName,true);}while(FindNextFileW(h,&f));FindClose(h);}
 return out;
}
// Reads only what a dump needs: small dumps up to 8 MB, other kinds just their header (a full dump can be tens of GB).
inline Dump readDump(const std::wstring& path,std::wstring* error=nullptr){
 HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
 if(h==INVALID_HANDLE_VALUE){const auto e=GetLastError();if(error)*error=openProblem(e);Dump d;d.problem=error?*error:L"";return d;}
 LARGE_INTEGER size{};GetFileSizeEx(h,&size);const auto total=static_cast<std::uint64_t>(size.QuadPart);
 Bytes b(static_cast<std::size_t>((std::min<std::uint64_t>)(total,0x2000)));DWORD got=0;
 if(!b.empty()&&ReadFile(h,b.data(),static_cast<DWORD>(b.size()),&got,nullptr))b.resize(got);else b.clear();
 const bool wide=b.size()>=8&&std::memcmp(b.data()+4,"DU64",4)==0;const auto typeAt=wide?Wide.type:Narrow.type;
 if(get<std::uint32_t>(b,typeAt)==4){
  const auto want=static_cast<std::size_t>((std::min<std::uint64_t>)(total,8ull<<20));const auto had=b.size();b.resize(want);
  if(want>had){DWORD more=0;if(ReadFile(h,b.data()+had,static_cast<DWORD>(want-had),&more,nullptr))b.resize(had+more);else b.resize(had);}
 }
 CloseHandle(h);
 if(total&&!got){Dump d;d.problem=L"The dump is inaccessible.";if(error)*error=d.problem;return d;}
 return parse(b,total);
}

// The plain-text report: overview, patterns, then each crash with its explanation and what to try.
inline std::wstring report(const std::vector<Crash>& crashes,const std::vector<std::wstring>& found,const std::wstring& stamp,std::size_t restarts){
 std::wstring o=L"Waymark WayBSOD report\r\n"+stamp+L"\r\n\r\nSummary\r\n";
 for(const auto& f:found)o+=f+L"\r\n";
 if(restarts)o+=std::to_wstring(restarts)+(restarts==1?L" restart":L" restarts")+L" without a clean shutdown and no stop code (power loss, holding the power button, or a hard hang).\r\n";
 o+=L"\r\nCrashes, newest first\r\n";
 if(crashes.empty())o+=L"None found.\r\n";
 for(std::size_t i=0;i<crashes.size();++i){const auto& c=crashes[i];const auto* k=lookup(c.code);
  o+=L"\r\n"+std::to_wstring(i+1)+L". "+when(c.time)+L"  "+codeText(c.code)+L"\r\n   Source: "+sourceName(c.source)+(c.path.empty()?L"":L" · "+c.path.substr(c.path.find_last_of(L"\\/")+1))+L"\r\n";
  o+=L"   Parameters: ";for(std::size_t p=0;p<4;++p)o+=(p?L", ":L"")+hex(c.params[p]);o+=L"\r\n";
  if(c.build)o+=L"   Windows build "+std::to_wstring(c.build)+L" · "+dumpTypeName(c.type)+L"\r\n";
  if(!c.problem.empty())o+=L"   Note: "+c.problem+L"\r\n";
  o+=L"   Likely driver: "+(c.cause.driver.empty()?std::wstring(L"not named"):datedDriver(c))+L" (confidence: "+confidenceName(c.cause.confidence)+L"). "+c.cause.why+L"\r\n";
  if(const auto* driver=knowledge::driver(c.cause.driver))o+=L"   Driver: "+std::wstring(driver->meaning)+L"\r\n";
  if(!c.stack.empty()){o+=L"   On the stack: ";std::size_t n=0;for(const auto s:c.stack){if(n==8)break;o+=(n++?L" > ":L"")+c.modules[s].name;}o+=L"\r\n";}
  o+=L"   What it means: "+std::wstring(k?k->plain:L"No plain explanation for this code yet; search the code name on Microsoft Learn.")+L"\r\n";
  if(k)for(const auto* s:k->steps)if(s)o+=L"   - "+std::wstring(s)+L"\r\n";
  const auto tool=toolFor(k?k->area:Area::Driver,c.cause.confidence>=Confidence::Medium?c.cause.driver:L"");if(!tool.empty())o+=L"   Waymark: "+tool+L"\r\n";
 }
 return report_privacy::redact(o);
}
}
