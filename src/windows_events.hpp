#pragma once
// What Windows recorded recently, read only: Critical, Error and Warning events from the System and Application
// logs, grouped by what they usually mean, with a plain-English hint for the events a bench technician meets most.
#include <windows.h>
#include <winevt.h>
#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <map>
#include <string>
#include <vector>
#pragma comment(lib,"wevtapi.lib")

namespace win_events {
enum Group {Crashes,ProgramCrashes,Storage,Hardware,Updates,Network,Services,Apps,Other,GroupCount};
// The Event Log has two tabs: Windows itself (System events) and programs (App events).
inline bool appGroup(int g){return g==ProgramCrashes||g==Apps||g==Other;}
inline const wchar_t* groupName(int g){static const wchar_t* n[]={L"Windows crashes and unexpected shutdowns",L"Program crashes",L"Disks and storage",L"Hardware and drivers",L"Windows Update",L"Network",L"Services",L"Apps",L"Other"};return n[std::clamp(g,0,GroupCount-1)];}
struct Event {std::int64_t time=0;int level=0;unsigned id=0;std::wstring log,provider,message;unsigned times=1;}; // time: FILETIME ticks (UTC), the newest when times>1

inline std::wstring lower(std::wstring s){for(auto& c:s)c=wchar_t(std::towlower(c));return s;}
inline bool has(const std::wstring& s,const wchar_t* part){return lower(s).find(lower(part))!=std::wstring::npos;}
inline bool is(const std::wstring& s,const wchar_t* name){return _wcsicmp(s.c_str(),name)==0;}

inline int classify(const Event& e){const auto& p=e.provider;
 if((has(p,L"Kernel-Power")&&e.id==41)||(is(p,L"EventLog")&&e.id==6008)||has(p,L"BugCheck")||has(p,L"WER-SystemErrorReporting"))return Crashes;
 if((is(p,L"Application Error")&&e.id==1000)||(is(p,L"Application Hang")&&e.id==1002)||is(p,L"Windows Error Reporting"))return ProgramCrashes;
 // "disk", "Ntfs" or "Microsoft-Windows-Ntfs"; names that start with one ("stornvme", "iaStorAC") count too
 for(auto s:{L"disk",L"Ntfs",L"volmgr",L"volsnap",L"partmgr",L"stornvme",L"storahci",L"iaStor",L"nvme",L"Chkdsk"})if(lower(p).rfind(lower(s),0)==0||has(p,(std::wstring(L"-")+s).c_str()))return Storage;
 for(auto s:{L"WHEA",L"Kernel-PnP",L"Display",L"nvlddmkm",L"amdkmdag",L"igfx",L"DriverFrameworks",L"USB",L"Kernel-Processor-Power",L"ACPI",L"Thermal"})if(has(p,s))return Hardware;
 for(auto s:{L"WindowsUpdateClient",L"Servicing",L"UpdateOrchestrator",L"WindowsUpdate",L"Store"})if(has(p,s))return Updates;
 for(auto s:{L"Tcpip",L"DNS Client",L"Dhcp",L"NetBT",L"WLAN",L"NDIS",L"NlaSvc",L"Netwtw",L"e1d",L"rt640",L"Network"})if(has(p,s))return Network;
 if(is(p,L"Service Control Manager"))return Services;
 return is(e.log,L"Application")?Apps:Other;}

// A short "what it means / what to try" line for well-known events; empty when there is nothing useful to add.
inline std::wstring hint(const Event& e){const auto& p=e.provider;const unsigned id=e.id;
 if(has(p,L"Kernel-Power")&&id==41)return L"Windows restarted without shutting down cleanly: power loss, a forced power-off or a crash. Check the power supply or battery and the crash reports.";
 if(is(p,L"EventLog")&&id==6008)return L"The previous shutdown was unexpected.";
 if(has(p,L"WER-SystemErrorReporting")||has(p,L"BugCheck"))return L"A blue screen (stop error). WayBSOD shows the driver involved and what to try.";
 if(is(p,L"Application Error")&&id==1000)return L"A program crashed. Repeated crashes of the same program point to that program or a damaged install.";
 if(is(p,L"Application Hang")&&id==1002)return L"A program stopped responding and was closed.";
 if(is(p,L"disk")&&(id==7||id==11))return L"The disk reported a bad block or a controller error. Back up, then check the drive in Drive Health.";
 if(is(p,L"disk")&&(id==51||id==153||id==129))return L"Disk requests had to be retried or reset. Check the cable, the port and the drive's health.";
 if(has(p,L"Ntfs")&&(id==55||id==98||id==137))return L"Windows found a file system problem. Run a disk check from Windows Recovery.";
 if(has(p,L"volsnap")&&(id==25||id==36))return L"Restore points were deleted because there was not enough space.";
 if(has(p,L"WHEA"))return L"The hardware reported an error (processor, memory or PCIe). Run WDIAG and check temperatures.";
 if(has(p,L"Display")&&id==4101)return L"The graphics driver stopped responding and recovered. Update or reinstall the graphics driver.";
 if(has(p,L"Kernel-PnP")&&id==219)return L"A driver did not load for a device.";
 if(is(p,L"Service Control Manager")&&(id==7000||id==7009||id==7011))return L"A service did not start. WayFix can restore default services.";
 if(is(p,L"Service Control Manager")&&(id==7031||id==7034))return L"A service stopped unexpectedly.";
 if(has(p,L"WindowsUpdateClient")&&id==20)return L"A Windows update failed to install. WayFix has a Windows Update repair.";
 if(has(p,L"DNS Client")&&id==1014)return L"A name lookup timed out. Check the network connection; WayFix has network repairs.";
 return L"";}

// The list row: the first line of the message, or "name crashed" for the long English program-crash text.
// Kernel-PnP 225 repeats once for every process that held the device: one cause, one row.
inline bool oneCause(const Event& e){return e.id==225&&has(e.provider,L"Kernel-PnP");}
// "Installation Failure: Windows failed to install the following update with error 0x80073D02: 9MZ95KL8MR0L-Microsoft.ScreenSketch."
// becomes "Microsoft.ScreenSketch update failed (0x80073D02)": the part that tells the rows apart comes first.
inline std::wstring updateTitle(const std::wstring& m){const wchar_t* lead=L"Installation Failure: Windows failed to install the following update with error ";const auto n=wcslen(lead);
 if(m.compare(0,n,lead)!=0)return L"";const auto colon=m.find(L':',n);if(colon==std::wstring::npos)return L"";const auto code=m.substr(n,colon-n);
 auto name=m.substr(colon+1);const auto first=name.find_first_not_of(L" ");name=first==std::wstring::npos?L"":name.substr(first);while(!name.empty()&&(name.back()==L'.'||iswspace(name.back())))name.pop_back();
 const auto dash=name.find(L'-');if(dash==12&&std::all_of(name.begin(),name.begin()+12,[](wchar_t c){return iswalnum(c)!=0;}))name.erase(0,13); /* a Store product ID */
 std::wstring low=name;for(auto& c:low)c=wchar_t(towlower(c));
 return name.empty()?L"":name+(low.find(L"update")==std::wstring::npos?L" update failed (":L" failed (")+code+L")";}
inline std::wstring title(const Event& e){if(oneCause(e))return L"A program blocked the removal of a device";if(auto u=updateTitle(e.message);!u.empty())return u;const wchar_t* lead=L"Faulting application name: ";const auto n=wcslen(lead);if(e.message.compare(0,n,lead)==0){const auto end=e.message.find(L',',n);if(end!=std::wstring::npos)return e.message.substr(n,end-n)+L" crashed";}
 const auto first=e.message.find_first_not_of(L" \t\r\n:;,.-");if(first==std::wstring::npos)return L"";const auto end=e.message.find_first_of(L"\r\n",first);return end==std::wstring::npos?e.message.substr(first):e.message.substr(first,end-first);}
inline const wchar_t* levelName(int level){return level==1?L"Critical":level==2?L"Error":L"Warning";}
inline int tone(int level){return level<=2?3:2;} // ui::chip tones: 3 problem, 2 warning

// "2 Windows crashes or unexpected shutdowns, 5 errors and 18 warnings in the last 7 days." Crashes counts Windows itself, not programs.
inline std::wstring summary(const std::vector<Event>& all,int days){size_t crashes=0,errors=0,warnings=0;for(auto& e:all){if(classify(e)==Crashes&&e.level<=2)crashes+=e.times;if(e.level<=2)errors+=e.times;else warnings+=e.times;}
 if(all.empty())return L"Windows recorded no errors or warnings in the last "+std::to_wstring(days)+L" days.";
 auto n=[](size_t v,const wchar_t* one,const wchar_t* many){return std::to_wstring(v)+L" "+(v==1?one:many);};
 return (crashes?n(crashes,L"Windows crash or unexpected shutdown, ",L"Windows crashes or unexpected shutdowns, "):std::wstring())+n(errors,L"error",L"errors")+L" and "+n(warnings,L"warning",L"warnings")+L" in the last "+std::to_wstring(days)+L" days.";}

// Repeated events (same source, ID and row title) become one row with a count; input is newest first, so the kept
// row carries the newest time and message.
inline void collapse(std::vector<Event>& all){std::vector<Event> out;std::map<std::wstring,size_t> at;
 for(auto& e:all){const auto key=e.provider+L"|"+std::to_wstring(e.id)+L"|"+title(e);auto it=at.find(key);
  if(it==at.end()){at.emplace(key,out.size());out.push_back(std::move(e));}else{auto& kept=out[it->second];kept.times+=e.times;if(e.time>kept.time)kept.time=e.time;}}
 all=std::move(out);}
// "Today 14:02", "Yesterday 09:10", "Mon 3 Nov 14:02" (local time); now is passed in so tests can pin it.
inline std::wstring whenText(std::int64_t ticks,std::int64_t now){auto local=[](std::int64_t t,SYSTEMTIME& s){FILETIME u{DWORD(t),DWORD(std::uint64_t(t)>>32)},l{};return FileTimeToLocalFileTime(&u,&l)&&FileTimeToSystemTime(&l,&s);};
 SYSTEMTIME t{},n{},y{};if(!local(ticks,t)||!local(now,n)||!local(now-864000000000ll,y))return L"";wchar_t clock[8]{};swprintf_s(clock,L"%02u:%02u",t.wHour,t.wMinute);
 auto same=[](const SYSTEMTIME& a,const SYSTEMTIME& b){return a.wYear==b.wYear&&a.wMonth==b.wMonth&&a.wDay==b.wDay;};
 if(same(t,n))return std::wstring(L"Today ")+clock;if(same(t,y))return std::wstring(L"Yesterday ")+clock;
 static const wchar_t* day[]={L"Sun",L"Mon",L"Tue",L"Wed",L"Thu",L"Fri",L"Sat"};static const wchar_t* month[]={L"Jan",L"Feb",L"Mar",L"Apr",L"May",L"Jun",L"Jul",L"Aug",L"Sep",L"Oct",L"Nov",L"Dec"};
 wchar_t b[40]{};swprintf_s(b,L"%s %u %s %s",day[t.wDayOfWeek%7],t.wDay,month[(t.wMonth+11)%12],clock);return b;}
inline std::wstring timeText(std::int64_t ticks){FILETIME utc{DWORD(ticks),DWORD(std::uint64_t(ticks)>>32)},local{};SYSTEMTIME t{};if(!FileTimeToLocalFileTime(&utc,&local)||!FileTimeToSystemTime(&local,&t))return L"";
 wchar_t b[32]{};swprintf_s(b,L"%04u-%02u-%02u %02u:%02u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute);return b;}

// ---- reader (wevtapi) ----
struct Handle {EVT_HANDLE h=nullptr;explicit Handle(EVT_HANDLE v=nullptr):h(v){}~Handle(){if(h)EvtClose(h);}Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;};
inline std::wstring describe(EVT_HANDLE event,const std::wstring& provider,std::map<std::wstring,EVT_HANDLE>& publishers){
 auto it=publishers.find(provider);if(it==publishers.end())it=publishers.emplace(provider,EvtOpenPublisherMetadata(nullptr,provider.c_str(),nullptr,0,0)).first;if(!it->second)return L"";
 DWORD used=0;EvtFormatMessage(it->second,event,0,0,nullptr,EvtFormatMessageEvent,0,nullptr,&used);if(!used||used>65536)return L"";
 std::wstring text(used,L'\0');if(!EvtFormatMessage(it->second,event,0,0,nullptr,EvtFormatMessageEvent,used,text.data(),&used))return L"";
 text.resize(wcsnlen(text.c_str(),text.size()));while(!text.empty()&&(text.back()==L'\r'||text.back()==L'\n'||text.back()==L' '))text.pop_back();return text;}
// Newest first, at most `cap` events per log; *truncated is set when a log held more. crashesOnly reads just the System crash events
// (Kernel-Power 41, 6008, 1001) without formatting messages, which is all Home's crash count needs. Returns false only when no log could be opened; error keeps the last failure.
// The filter Windows applies: errors and warnings (and critical) of the last `days`; crashesOnly keeps only the crash event IDs.
inline std::wstring queryText(int days,bool crashesOnly){return std::wstring(L"*[System[(Level=1 or Level=2 or Level=3)")+(crashesOnly?L" and (EventID=41 or EventID=6008 or EventID=1001)":L"")+L" and TimeCreated[timediff(@SystemTime) <= "+std::to_wstring(std::uint64_t(days)*86400000ull)+L"]]]";}
// The logs read, in order: crashesOnly reads the System log alone.
inline std::vector<const wchar_t*> logsRead(bool crashesOnly){return crashesOnly?std::vector<const wchar_t*>{L"System"}:std::vector<const wchar_t*>{L"System",L"Application"};}
inline bool read(std::vector<Event>& out,int days=7,size_t cap=1000,DWORD* error=nullptr,bool crashesOnly=false,bool* truncated=nullptr){out.clear();bool opened=false;std::map<std::wstring,EVT_HANDLE> publishers;if(truncated)*truncated=false;
 const std::wstring query=queryText(days,crashesOnly);
 Handle context(EvtCreateRenderContext(0,nullptr,EvtRenderContextSystem));
 for(const wchar_t* log:logsRead(crashesOnly)){Handle results(EvtQuery(nullptr,log,query.c_str(),EvtQueryChannelPath|EvtQueryReverseDirection));if(!results.h){if(error)*error=GetLastError();continue;}opened=true;size_t taken=0;
  EVT_HANDLE batch[32];DWORD got=0;std::vector<BYTE> buffer(4096);
  while(taken<cap&&EvtNext(results.h,32,batch,2000,0,&got)){for(DWORD i=0;i<got;++i){Handle event(batch[i]);if(taken>=cap||!context.h)continue;DWORD used=0,count=0;
    if(!EvtRender(context.h,event.h,EvtRenderEventValues,DWORD(buffer.size()),buffer.data(),&used,&count)){if(GetLastError()!=ERROR_INSUFFICIENT_BUFFER)continue;buffer.resize(used);if(!EvtRender(context.h,event.h,EvtRenderEventValues,DWORD(buffer.size()),buffer.data(),&used,&count))continue;}
    auto v=reinterpret_cast<PEVT_VARIANT>(buffer.data());Event e;e.log=log;
    if(v[EvtSystemProviderName].Type==EvtVarTypeString&&v[EvtSystemProviderName].StringVal)e.provider=v[EvtSystemProviderName].StringVal;
    e.id=v[EvtSystemEventID].Type==EvtVarTypeUInt16?v[EvtSystemEventID].UInt16Val:0;e.level=v[EvtSystemLevel].Type==EvtVarTypeByte?v[EvtSystemLevel].ByteVal:0;
    if(v[EvtSystemTimeCreated].Type==EvtVarTypeFileTime)e.time=std::int64_t(v[EvtSystemTimeCreated].FileTimeVal);
    if(e.level<1||e.level>3)continue;if(!crashesOnly){e.message=describe(event.h,e.provider,publishers);/* Windows renders some messages with an empty first insertion (ACPI 15 starts ": The embedded ...") */e.message.erase(0,(std::min)(e.message.size(),e.message.find_first_not_of(L" \t\r\n:;")));if(e.message.empty())e.message=L"No description is installed for this event (ID "+std::to_wstring(e.id)+L").";}
    out.push_back(std::move(e));++taken;}}
  if(truncated&&taken>=cap)*truncated=true;const DWORD stop=GetLastError();if(stop!=ERROR_NO_MORE_ITEMS&&stop!=ERROR_SUCCESS&&error)*error=stop;}
 for(auto& p:publishers)if(p.second)EvtClose(p.second);
 std::stable_sort(out.begin(),out.end(),[](const Event& a,const Event& b){return a.time>b.time;});return opened;}
}
