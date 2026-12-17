#pragma once
// What Windows recorded recently, read only: Critical, Error and Warning events from the System and Application
// logs, grouped by what they usually mean, with a plain-English hint for the events a bench technician meets most.
#include "knowledge_base.hpp"
#include <windows.h>
#include <winevt.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cwctype>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>
#pragma comment(lib,"wevtapi.lib")

namespace win_events {
enum Group {Crashes,ProgramCrashes,Storage,Hardware,Updates,Network,Services,Apps,Other,GroupCount};
// WayLog has two tabs: Windows itself (System events) and programs (App events).
inline bool appGroup(int g){return g==ProgramCrashes||g==Apps||g==Other;}
inline const wchar_t* groupName(int g){static const wchar_t* n[]={L"Windows crashes and unexpected shutdowns",L"Program crashes",L"Disks and storage",L"Hardware and drivers",L"Windows Update",L"Network",L"Services",L"Apps",L"Other"};return n[std::clamp(g,0,GroupCount-1)];}
struct Event {std::int64_t time=0;int level=0;unsigned id=0;std::wstring log,provider,message;unsigned times=1;std::wstring bugcheckCode,classGuid,installResult,updateName,updateCode,updateGuid,corruptionState,appName,dumpName;std::array<std::uint64_t,4> parameters{};std::wstring storageXml,driveName,driveDetail;}; // time: FILETIME ticks (UTC), the newest when times>1

inline constexpr std::wstring_view unnamedDrive=L" (disk or volume not named)"; // replaced by nameDrive before display
inline std::wstring lower(std::wstring s){for(auto& c:s)c=wchar_t(std::towlower(c));return s;}
inline bool has(const std::wstring& s,const wchar_t* part){return lower(s).find(lower(part))!=std::wstring::npos;}
inline bool is(const std::wstring& s,const wchar_t* name){return _wcsicmp(s.c_str(),name)==0;}

inline bool delayedWrite(const Event& e){
 return (has(e.provider,L"Ntfs")&&e.id==50)||
  ((is(e.provider,L"Application Popup")||is(e.provider,L"Microsoft-Windows-Application-Popup"))&&e.id==26&&has(e.message,L"Delayed Write Failed"));
}
inline int classify(const Event& e){const auto& p=e.provider;
 if((has(p,L"Kernel-Power")&&e.id==41)||(is(p,L"EventLog")&&e.id==6008)||has(p,L"BugCheck")||has(p,L"WER-SystemErrorReporting"))return Crashes;
 if((is(p,L"Application Error")&&e.id==1000)||(is(p,L"Application Hang")&&e.id==1002)||is(p,L"Windows Error Reporting"))return ProgramCrashes;
 if(delayedWrite(e))return Storage;
 // "disk", "Ntfs" or "Microsoft-Windows-Ntfs"; names that start with one ("stornvme", "iaStorAC") count too
 for(auto s:{L"disk",L"Ntfs",L"volmgr",L"volsnap",L"partmgr",L"stornvme",L"storahci",L"storport",L"iaStor",L"nvme",L"Chkdsk"})if(lower(p).rfind(lower(s),0)==0||has(p,(std::wstring(L"-")+s).c_str()))return Storage;
 for(auto s:{L"WHEA",L"Kernel-Power",L"Kernel-PnP",L"Display",L"nvlddmkm",L"amdkmdag",L"igfx",L"DriverFrameworks",L"UserPnp",L"DeviceSetupManager",L"USB",L"Kernel-Processor-Power",L"ACPI",L"Thermal"})if(has(p,s))return Hardware;
 for(auto s:{L"WindowsUpdateClient",L"Servicing",L"UpdateOrchestrator",L"WindowsUpdate",L"Store"})if(has(p,s))return Updates;
 for(auto s:{L"Tcpip",L"DNS Client",L"Dhcp",L"NetBT",L"WLAN",L"NDIS",L"NlaSvc",L"Netwtw",L"e1d",L"rt640",L"Network"})if(has(p,s))return Network;
 if(is(p,L"Service Control Manager")||has(p,L"DistributedCOM")||has(p,L"GroupPolicy")||
    has(p,L"Group Policy")||has(p,L"Time-Service"))return Services;
 if(has(p,L"Windows Defender"))return Apps;
 return is(e.log,L"Application")?Apps:Other;}

using Action=knowledge::EventAction;
using Help=knowledge::EventHelp;
inline bool blueScreen(const Event& e){return e.id==1001&&(has(e.provider,L"BugCheck")||has(e.provider,L"WER-SystemErrorReporting"));}
inline bool unexpectedShutdown(const Event& e){return (has(e.provider,L"Kernel-Power")&&e.id==41)||(is(e.provider,L"EventLog")&&e.id==6008);}
inline bool failedUpdate(const Event& e){return has(e.provider,L"WindowsUpdateClient")&&(e.id==20||e.id==25||e.id==31);}

inline const knowledge::EventEntry* knowledgeEntry(const Event& e){
 return knowledge::event(e.provider,e.id,e.id==26&&delayedWrite(e),e.id==129&&classify(e)==Storage);
}
inline Help help(const Event& e){
 const auto* entry=knowledgeEntry(e);
 return entry?entry->help:Help{L"",L""};
}
inline std::wstring hint(const Event& e){const auto h=help(e);return *h.meaning?std::wstring(h.meaning)+L" "+h.advice:L"";}

// The list row: the first line of the message, or "name crashed" for the long English program-crash text.
// Kernel-PnP 225 repeats once for every process that held the device: one cause, one row.
inline bool oneCause(const Event& e){return e.id==225&&has(e.provider,L"Kernel-PnP");}
// "Installation Failure: Windows failed to install the following update with error 0x80073D02: 9MZ95KL8MR0L-Microsoft.ScreenSketch."
// becomes "Microsoft.ScreenSketch update failed (0x80073D02)": the part that tells the rows apart comes first.
struct UpdateFailure {std::wstring name,code;};
// Keep the original event for matching. Only display complete, readable insertions.
inline bool usableText(const std::wstring& value){
 auto s=lower(value);
 if(s.empty()||s.size()>4096||s.find_first_of(L"{}<>")!=s.npos)return false;
 for(auto marker:{L"%%",L"%s",L"%d",L"&lt;",L"&gt;",L"&amp;",L"&#",L"\\r\\n",L"microsoft-windows-",L"/operational",L"bla bla",L"placeholder",L"debug:",L"kernel-power",L"whea-logger",L"bugcheckcode",L"eventdata",L"error_bad_format",L"the description for event id"})
  if(s.find(marker)!=s.npos)return false;
 std::wstring last;
 for(size_t i=0;i<s.size();){
  if(s[i]==L'%'&&i+1<s.size()&&iswdigit(s[i+1]))return false;
  if(!iswalpha(s[i])){if(!iswspace(s[i]))last.clear();++i;continue;}
  auto start=i;
  while(i<s.size()&&iswalpha(s[i]))++i;
  auto word=s.substr(start,i-start);
  if(word==last)return false;
  last=std::move(word);
 }
 auto end=s.find_last_not_of(L" \t\r\n");
 return end!=s.npos&&s[end]!=L':'&&s[end]!=L'\x2026'&&(end<2||s.compare(end-2,3,L"...")!=0);
}
inline std::wstring genericEvent(const Event& e){
 return L"Windows recorded event "+std::to_wstring(e.id)+L". Review the event in Event Viewer.";
}
inline std::wstring displayMessage(const Event& e){
 return usableText(e.message)?e.message:genericEvent(e);
}
inline std::wstring readableUpdateName(std::wstring name){
 const auto dash=name.find(L'-');
 if(dash==12&&std::all_of(name.begin(),name.begin()+12,[](wchar_t c){return iswalnum(c)!=0;}))name.erase(0,13);
 return name;
}
inline UpdateFailure updateFailure(const std::wstring& m){
 const wchar_t* lead=L"Installation Failure: Windows failed to install the following update with error ";
 const auto n=wcslen(lead);
 if(m.compare(0,n,lead)!=0)return {};
 const auto colon=m.find(L':',n);if(colon==std::wstring::npos)return {};
 auto name=m.substr(colon+1);const auto first=name.find_first_not_of(L" ");
 name=first==std::wstring::npos?L"":name.substr(first);
 while(!name.empty()&&(name.back()==L'.'||iswspace(name.back())))name.pop_back();
 return {readableUpdateName(std::move(name)),m.substr(n,colon-n)};
}
inline std::wstring updateTitle(const std::wstring& m){
 const auto update=updateFailure(m);
 if(update.name.empty())return {};
 return update.name+(has(update.name,L"update")?L" failed (":L" update failed (")+update.code+L")";
}
inline std::wstring driverPath(const Event& e){
 if(e.id!=219||!has(e.provider,L"Kernel-PnP"))return {};
 const auto start=lower(e.message).find(L"\\driver\\");
 if(start==e.message.npos)return {};
 const auto end=e.message.find_first_of(L" \r\n\t,.;\"'",start);
 return e.message.substr(start,end==e.message.npos?end:end-start);
}
inline std::wstring title(const Event& e){if(!e.message.empty()&&!usableText(e.message))return genericEvent(e);if(auto driver=driverPath(e);!driver.empty())return L"A driver didn't load: "+driver;if(oneCause(e))return L"A program blocked the removal of a device";if(auto u=updateTitle(e.message);!u.empty())return u;const wchar_t* lead=L"Faulting application name: ";const auto n=wcslen(lead);if(e.message.compare(0,n,lead)==0){const auto end=e.message.find(L',',n);if(end!=std::wstring::npos)return e.message.substr(n,end-n)+L" crashed";}
 const auto first=e.message.find_first_not_of(L" \t\r\n:;,.-");if(first==std::wstring::npos)return L"";const auto end=e.message.find_first_of(L"\r\n",first);return end==std::wstring::npos?e.message.substr(first):e.message.substr(first,end-first);}
inline const wchar_t* levelName(int level){return level==1?L"Critical":level==2?L"Error":level==3?L"Warning":L"Information";}
inline int tone(int level){return level<=2?3:level==3?2:0;} // ui::chip tones: 3 problem, 2 warning

// "Today 14:02", "Yesterday 09:10", "Mon 3 Nov 14:02" (local time); now is passed in so tests can pin it.
inline std::wstring whenText(std::int64_t ticks,std::int64_t now){auto local=[](std::int64_t t,SYSTEMTIME& s){FILETIME u{DWORD(t),DWORD(std::uint64_t(t)>>32)},l{};return FileTimeToLocalFileTime(&u,&l)&&FileTimeToSystemTime(&l,&s);};
 SYSTEMTIME t{},n{},y{};if(!local(ticks,t)||!local(now,n)||!local(now-864000000000ll,y))return L"";wchar_t clock[8]{};swprintf_s(clock,L"%02u:%02u",t.wHour,t.wMinute);
 auto same=[](const SYSTEMTIME& a,const SYSTEMTIME& b){return a.wYear==b.wYear&&a.wMonth==b.wMonth&&a.wDay==b.wDay;};
 if(same(t,n))return std::wstring(L"Today ")+clock;if(same(t,y))return std::wstring(L"Yesterday ")+clock;
 static const wchar_t* day[]={L"Sun",L"Mon",L"Tue",L"Wed",L"Thu",L"Fri",L"Sat"};static const wchar_t* month[]={L"Jan",L"Feb",L"Mar",L"Apr",L"May",L"Jun",L"Jul",L"Aug",L"Sep",L"Oct",L"Nov",L"Dec"};
 wchar_t b[40]{};swprintf_s(b,L"%s %u %s %s",day[t.wDayOfWeek%7],t.wDay,month[(t.wMonth+11)%12],clock);return b;}
inline std::wstring timeText(std::int64_t ticks){FILETIME utc{DWORD(ticks),DWORD(std::uint64_t(ticks)>>32)},local{};SYSTEMTIME t{};if(!FileTimeToLocalFileTime(&utc,&local)||!FileTimeToSystemTime(&local,&t))return L"";
 wchar_t b[32]{};swprintf_s(b,L"%04u-%02u-%02u %02u:%02u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute);return b;}

// Rows keep every original record. Channel and severity are independent parts of the key.
struct Row {
 std::vector<std::size_t> members;
 std::size_t newest=0,times=0;
 std::int64_t repeatEvery=0;
 bool folded=false;
};
inline constexpr std::int64_t ticksPerMinute=600000000, ticksPerHour=60*ticksPerMinute;
inline std::int64_t repeatInterval(const Row& row,const std::vector<Event>& all){
 if(row.members.size()<5)return 0;
 const auto first=all[row.members.back()].time;
 const auto span=all[row.newest].time-first;
 if(first<=0||span<ticksPerHour)return 0;
 std::vector<std::int64_t> gaps;
 int periods=0;
 std::int64_t lastPeriod=-1;
 for(std::size_t i=0;i<row.members.size();++i){
  const auto time=all[row.members[i]].time;
  const auto period=(time-first)/(12*ticksPerHour);
  if(period!=lastPeriod){++periods;lastPeriod=period;}
  if(i)gaps.push_back(all[row.members[i-1]].time-time);
 }
 std::sort(gaps.begin(),gaps.end());
 const auto middle=gaps[gaps.size()/2];
 const auto regular=std::count_if(gaps.begin(),gaps.end(),[&](auto gap){return gap>=middle-middle/4&&gap<=middle+middle/4;});
 if(middle>=5*ticksPerMinute&&std::size_t(regular)*4>=gaps.size()*3)return middle;
 // Use the average for frequent events spread across the window, including irregular schedules.
 return row.members.size()>=12&&periods>=3?span/std::int64_t(gaps.size()):0;
}
inline std::vector<Row> groupRows(const std::vector<Event>& all,const std::vector<bool>& timelineMembers={},const std::wstring& query={}){
 std::vector<Row> rows;
 std::map<std::tuple<int,std::wstring,std::wstring,unsigned,int>,std::size_t> byKey;
 for(std::size_t i=0;i<all.size();++i){
  const auto& e=all[i];
  if(!query.empty()&&!has(e.provider,query.c_str())&&!has(e.message,query.c_str())&&
     !has(title(e),query.c_str())&&!has(std::to_wstring(e.id),query.c_str())&&!has(levelName(e.level),query.c_str()))continue;
  auto [at,added]=byKey.emplace(std::make_tuple(classify(e),lower(e.log),lower(e.provider),e.id,e.level),rows.size());
  if(added)rows.push_back({{},i,0});
  auto& row=rows[at->second];row.members.push_back(i);row.times+=e.times;
  if(e.time>all[row.newest].time)row.newest=i;
 }
 for(auto& row:rows){
  std::stable_sort(row.members.begin(),row.members.end(),[&](auto a,auto b){return all[a].time>all[b].time;});
  row.repeatEvery=repeatInterval(row,all);
  row.folded=row.repeatEvery&&all[row.newest].level==3&&
   std::none_of(row.members.begin(),row.members.end(),[&](auto i){const auto* k=knowledgeEntry(all[i]);return (k&&*k->help.meaning&&!k->routine)||(i<timelineMembers.size()&&timelineMembers[i]);});
 }
 std::stable_sort(rows.begin(),rows.end(),[&](const Row& a,const Row& b){return all[a.newest].time>all[b.newest].time;});
 return rows;
}

inline std::wstring entryCount(std::size_t count){return std::to_wstring(count)+(count==1?L" entry":L" entries");}
inline std::wstring repeatCadence(const Row& row,const std::vector<Event>& all,std::int64_t now){
 const auto interval=row.repeatEvery;
 const auto unit=interval>=36*ticksPerHour?24*ticksPerHour:interval>=90*ticksPerMinute?ticksPerHour:ticksPerMinute;
 const auto amount=(std::max)(std::int64_t{1},(interval+unit/2)/unit);
 auto first=whenText(all[row.members.back()].time,now);
 if(const auto clock=first.rfind(L' ');clock!=first.npos)first.resize(clock);
 return L"about every "+std::to_wstring(amount)+(unit==ticksPerMinute?L" min":unit==ticksPerHour?L" h":amount==1?L" day":L" days")+
  (first.empty()?L"":L" since "+first);
}
inline std::wstring repeatText(const Row& row,const std::vector<Event>& all,std::int64_t now){
 return entryCount(row.times)+L" \x00B7 "+repeatCadence(row,all,now)+L" \x00B7 last "+whenText(all[row.newest].time,now);
}
inline constexpr auto restartReportWindow=2*ticksPerMinute;
// Chronological, anchored at the first record. A second report of the same
// kind is a new restart, even if Windows reused the same dump name.
struct RestartRecord {std::size_t index;std::int64_t time;unsigned id,code;std::array<std::uint64_t,4> params{};};
inline std::vector<std::vector<std::size_t>> correlate(std::vector<RestartRecord> records){
 std::stable_sort(records.begin(),records.end(),[](const auto& a,const auto& b){return a.time<b.time;});
 std::vector<std::vector<std::size_t>> result;
 std::int64_t start=0;unsigned code=0;std::set<unsigned> seen;
 const std::array<std::uint64_t,4> unknown{};auto params=unknown;
 for(const auto& r:records){
  const unsigned stop=r.code&~0x10000000u;
  if(!start||r.time-start>restartReportWindow||seen.count(r.id)||(code&&stop&&code!=stop)||
     (params!=unknown&&r.params!=unknown&&params!=r.params)){
   result.emplace_back();start=r.time;seen.clear();code=0;params=unknown;
  }
  if(stop)code=stop;
  if(r.params!=unknown)params=r.params;
  seen.insert(r.id);result.back().push_back(r.index);
 }
 return result;
}
inline unsigned stopCode(const Event& e){return wcstoul(e.bugcheckCode.c_str(),nullptr,0);}
inline bool isCrashGroup(const std::vector<Event>& all,const std::vector<std::size_t>& group){
 return std::any_of(group.begin(),group.end(),[&](auto i){return blueScreen(all[i])||stopCode(all[i])!=0;});
}
inline auto restartGroups(const std::vector<Event>& all){
 std::vector<RestartRecord> records;
 for(std::size_t i=0;i<all.size();++i){
  const auto& e=all[i];
  if(unexpectedShutdown(e)||blueScreen(e))records.push_back({i,e.time,e.id,stopCode(e),e.parameters});
 }
 return correlate(std::move(records));
}
inline std::wstring summary(const std::vector<Event>& all,int days,const std::vector<Row>* rows=nullptr){
 if(all.empty())return L"Windows recorded no errors or warnings in the last "+std::to_wstring(days)+L" days.";
 std::size_t blue=0,restarts=0,reports=0,errors=0,warnings=0,repeats=0,information=0;
 for(const auto& group:restartGroups(all)){
  for(auto i:group)reports+=all[i].times;
  if(isCrashGroup(all,group))++blue;else ++restarts;
 }
 for(const auto& e:all){
  if(e.level<=2)errors+=e.times;
  else if(e.level==3)warnings+=e.times;
  else information+=e.times;
 }
 if(rows)for(const auto& row:*rows)if(row.repeatEvery&&all[row.newest].level==3)repeats+=row.times-1;
 const auto n=[](std::size_t v,const wchar_t* one,const wchar_t* many){return std::to_wstring(v)+L" "+(v==1?one:many);};
 std::wstring line;
 if(blue)line+=n(blue,L"blue screen",L"blue screens")+L"  ·  ";
 if(restarts)line+=n(restarts,L"unexpected restart",L"unexpected restarts")+L"  ·  ";
 line+=n(errors,L"error",L"errors")+L"  ·  "+n(warnings-repeats,L"warning",L"warnings");
 line+=L"\nLast "+std::to_wstring(days)+L" days";
 if(reports)line+=L"  ·  "+n(reports,L"restart report",L"restart reports");
 if(information)line+=L"  ·  "+n(information,L"context event",L"context events");
 if(repeats)line+=L"  ·  "+n(repeats,L"repeat grouped",L"repeats grouped");
 return line;
}

struct StorageTarget {std::wstring label,file;};
inline StorageTarget storageTarget(const std::wstring& message){
 // Prefer an explicit drive letter. Keep a device volume or disk number when no letter is recorded.
 for(std::size_t i=0;i+1<message.size();++i){
  const auto letter=wchar_t(std::towupper(message[i]));
  const auto end=i+2;
  if(letter<L'A'||letter>L'Z'||message[i+1]!=L':'||(i&&iswalnum(message[i-1]))||
     (end<message.size()&&message[end]!=L'\\'&&!iswspace(message[end])&&message[end]!=L')'&&message[end]!=L'.'&&message[end]!=L','&&message[end]!=L'"'&&message[end]!=L'\''))continue;
  std::wstring file;
  if(end+1<message.size()&&message[end]==L'\\'){
   const bool quoted=i&&(message[i-1]==L'"'||message[i-1]==L'\'');
   auto stop=quoted?message.find(message[i-1],end):message.find_first_of(L" \r\n\t,;)",end);
   if(quoted&&stop!=message.npos)file=message.substr(i,stop-i);
   if(!quoted){
    file=message.substr(i,stop==message.npos?stop:stop-i);
    while(!file.empty()&&(file.back()==L'.'||file.back()==L'"'||file.back()==L'\''))file.pop_back();
    if(file.find(L'.',file.find_last_of(L'\\'))==file.npos)file.clear();
   }
   if(file.size()<=3||file.back()==L'\\')file.clear();
  }
  return {std::wstring{letter,L':'},file};
 }
 const auto low=lower(message);
 if(const auto guid=low.find(L"volume{");guid!=low.npos){
  const auto end=low.find(L'}',guid);
  if(end!=low.npos&&end-guid==43)return {message.substr(guid,end-guid+1),L""};
 }
 for(const std::wstring& prefix:{L"harddiskvolume",L"harddisk",L"disk "}) {
  const auto at=low.find(prefix);
  if(at==low.npos)continue;
  auto end=at+prefix.size();
  while(end<low.size()&&low[end]>=L'0'&&low[end]<=L'9')++end;
  if(end>at+prefix.size())return {message.substr(at,end-at),L""};
 }
 return {};
}

struct RowSummary {std::wstring title,items;bool mixed=false;};
inline RowSummary summarizeRow(const Row& row,const std::vector<Event>& all){
 const auto& e=all[row.newest];
 auto provider=e.provider;
 if(provider.rfind(L"Microsoft-Windows-",0)==0)provider.erase(0,18);
 const auto source=provider+L" event "+std::to_wstring(e.id);
 const bool mixed=std::any_of(row.members.begin(),row.members.end(),[&](auto i){return all[i].message!=e.message;});
 if(!mixed){
  auto label=title(e);
  return {label.empty()?source:std::move(label),{},false};
 }

 const auto group=classify(e);
 const auto update=updateFailure(e.message);
 const bool updateGroup=group==Updates&&(failedUpdate(e)||!update.name.empty());
 bool allUpdates=updateGroup,sharedCode=!update.code.empty();
 bool allDelayed=group==Storage,allFiles=group==Storage;
 std::map<std::wstring,std::wstring> names,volumes,files;
 const auto add=[](auto& items,const std::wstring& value){if(!value.empty())items.emplace(lower(value),value);};
 for(auto i:row.members){
  const auto& member=all[i];
  if(updateGroup){
   const auto failure=updateFailure(member.message);
   allUpdates=allUpdates&&!failure.name.empty();
   sharedCode=sharedCode&&is(failure.code,update.code.c_str());
   add(names,failure.name);
  }else if(group==Storage){
   const auto target=storageTarget(member.message);
   allDelayed=allDelayed&&delayedWrite(member);
   allFiles=allFiles&&!target.file.empty();
   add(volumes,target.label);
   add(files,target.file);
  }else add(names,title(member));
 }

 std::wstring label=source;
 if(updateGroup){
  label=e.id==20||allUpdates?L"Windows Update installation failed":L"Windows Update failed";
  if(allUpdates&&names.size()>1)label=L"Windows Update: "+std::to_wstring(names.size())+L" apps failed to install";
  else if(allUpdates&&names.size()==1)label=L"Windows Update: "+names.begin()->second+L" failed to install";
  if(sharedCode)label+=L" ("+update.code+L")";
 }else if(group==Storage){
  if(allDelayed)label=L"Delayed write failed";
  if(allDelayed&&allFiles&&files.size()>1){
   label+=L" \x00B7 "+std::to_wstring(files.size())+L" files";
   if(volumes.size()==1)label+=L" on "+volumes.begin()->second;
   else if(volumes.size()>1)label+=L" across "+std::to_wstring(volumes.size())+L" volumes";
  }else if(volumes.size()>1)label+=L" \x00B7 "+std::to_wstring(volumes.size())+L" disks or volumes";
 }else if(oneCause(e))label=L"A program blocked the removal of a device";
 else if(names.size()==1)label=names.begin()->second;
 else if(!driverPath(e).empty())label=std::to_wstring(names.size())+L" drivers didn't load";

 if(label==source){
  const auto readable=title(e);
  if(!readable.empty()&&std::all_of(row.members.begin(),row.members.end(),[&](auto i){return is(title(all[i]),readable.c_str());}))
   label=readable;
 }
 if(group==Storage){
  names=std::move(files);
  for(const auto& volume:volumes){
   const bool listed=std::any_of(names.begin(),names.end(),[&](const auto& item){return item.first.rfind(volume.first+L"\\",0)==0;});
   if(!listed)add(names,volume.second);
  }
 }
 std::wstring items;
 std::size_t shown=0;
 for(const auto& item:names){
  if(shown==5)break;
  if(!items.empty())items+=L"\r\n";
  items+=item.second;++shown;
 }
 if(names.size()>shown)items+=L"\r\nand "+std::to_wstring(names.size()-shown)+L" more";
 return {std::move(label),std::move(items),true};
}
inline std::wstring rowTitle(const Row& row,const std::vector<Event>& all){return summarizeRow(row,all).title;}

enum FindingKind {FileSystem,Disk,Shutdown,BlueScreen,Program,Update};
struct Finding {std::wstring label;Action action=Action::None;std::size_t times=0;std::int64_t first=0,last=0;
 std::wstring meaning,advice;
 std::vector<std::size_t> members;
 std::vector<std::wstring> lines;
 std::vector<std::wstring> related;
 std::wstring driveName,driveDetail;
};

inline constexpr auto writeBurstWindow=3*ticksPerMinute; // Buffered writes fail together when storage becomes unavailable.
inline constexpr auto corruptionWindow=24*ticksPerHour; // Give the next file-system check time to run.
inline constexpr auto hardwareCrashWindow=5*ticksPerMinute; // Associate hardware reports close to the restart.
inline constexpr auto resetCrashWindow=10*ticksPerMinute; // Storage retries can run for several minutes before a crash.
inline constexpr auto driverErrorWindow=48*ticksPerHour; // Allow time to use the device after installation.
inline constexpr auto powerContextWindow=5*ticksPerMinute; // Only use power changes close to the shutdown.
inline constexpr auto updateRetryWindow=72*ticksPerHour; // Daily automatic retries can skip a day.
inline constexpr std::size_t minimumRepeat=2; // A single event does not establish a recurring pattern.

inline bool kernelPower(const Event& e,unsigned id){return e.id==id&&has(e.provider,L"Kernel-Power");}
inline bool powerContext(const Event& e){return kernelPower(e,524)||kernelPower(e,105);}
inline bool driverInstall(const Event& e){
 return (has(e.provider,L"Kernel-PnP")&&e.id==400)||
        (has(e.provider,L"UserPnp")&&e.id==20001)||
        (has(e.provider,L"DeviceSetupManager")&&(e.id==124||e.id==234));
}
inline std::wstring deviceClass(const Event& e){
 if((is(e.provider,L"Display")&&e.id==4101)||has(e.provider,L"nvlddmkm")||has(e.provider,L"amdkmdag")||has(e.provider,L"igfx"))
  return L"graphics";
 const auto message=lower(e.message);
 const auto identify=[&](const wchar_t* guid,const wchar_t* label){
  return is(e.classGuid,guid)||message.find(guid)!=message.npos||message.find(label)!=message.npos;
 };
 if(identify(L"{4d36e968-e325-11ce-bfc1-08002be10318}",L"graphics")||has(message,L"display adapter")||has(message,L"cc_03"))return L"graphics";
 if(identify(L"{4d36e972-e325-11ce-bfc1-08002be10318}",L"network adapter")||has(message,L"cc_02"))return L"network";
 if(identify(L"{4d36e96c-e325-11ce-bfc1-08002be10318}",L"audio device")||has(message,L"hdaudio\\"))return L"audio";
 if(identify(L"{36fc9e60-c465-11cf-8056-444553540000}",L"usb controller")||has(message,L"cc_0c03"))return L"USB";
 if(identify(L"{4d36e97b-e325-11ce-bfc1-08002be10318}",L"storage controller")||has(message,L"cc_01"))return L"storage";
 return e.classGuid.empty()?L"":lower(e.classGuid);
}
inline bool driverProblem(const Event& e){
 return e.level>=1&&e.level<=3&&
  ((has(e.provider,L"Kernel-PnP")&&(e.id==219||e.id==411))||
   (has(e.provider,L"DriverFrameworks")&&(e.id==10110||e.id==10111))||
   (is(e.provider,L"Display")&&e.id==4101)||has(e.provider,L"nvlddmkm")||has(e.provider,L"amdkmdag")||has(e.provider,L"igfx"));
}
inline bool flushFailed(const Event& e){
 return (has(e.provider,L"Ntfs")&&(e.id==57||e.id==140))||
  (has(e.provider,L"Ntfs")&&has(e.message,L"failed to flush")&&has(e.message,L"transaction log"));
}
inline bool ntfsCorruption(const Event& e){
 return has(e.provider,L"Ntfs")&&(e.id==55||(e.id==98&&
  (!e.corruptionState.empty()?e.corruptionState!=L"0":
   !has(e.message,L"no action is needed")&&(has(e.message,L"corrupt")||has(e.message,L"needs to be taken offline")))));
}
inline bool wheaError(const Event& e){
 if(!has(e.provider,L"WHEA-Logger"))return false;
 switch(e.id){case 1:case 17:case 18:case 19:case 20:case 46:case 47:return true;default:return false;}
}
inline bool storageReset(const Event& e){
 return (is(e.provider,L"disk")&&(e.id==129||e.id==153))||
  (e.id==129&&(classify(e)==Storage||has(e.provider,L"storport")));
}
inline std::wstring volumeName(const std::wstring& label){
 if(label.size()==2&&iswalpha(label[0])&&label[1]==L':')return label;
 if(!usableText(label))return L"an unidentified volume";
 if(lower(label).rfind(L"harddiskvolume",0)==0)return L"volume "+label.substr(14);
 if(lower(label).rfind(L"harddisk",0)==0)return L"disk "+label.substr(8);
 return label;
}
inline std::wstring eventLine(const Event& e){
 if(delayedWrite(e))return L"Delayed write failed"+(has(e.message,L"$Mft")?std::wstring(L" (file table)"):L"");
 if(flushFailed(e))return L"NTFS transaction-log flush failed";
 if(ntfsCorruption(e)){
  const auto volume=storageTarget(e.message).label;
  return L"NTFS reported corruption"+(volume.empty()?L"":L" on "+volumeName(volume));
 }
 if(kernelPower(e,41)&&e.bugcheckCode==L"0")return L"Unexpected shutdown without a recorded crash code";
 if(kernelPower(e,524))return L"Critical battery event";
 if(kernelPower(e,105))return L"Power source changed";
 if(unexpectedShutdown(e))return L"Unexpected shutdown ("+std::to_wstring(e.id)+L")";
 if(blueScreen(e))return L"Blue screen report (1001)";
 if(storageReset(e))return L"Storage reset or retry (event "+std::to_wstring(e.id)+L")";
 if(driverInstall(e))return L"Driver installation or update";
 if(is(e.provider,L"Display")&&e.id==4101)return L"Graphics driver stopped responding (4101)";
 if(failedUpdate(e)){
  auto failure=updateFailure(e.message);
  if(!e.updateCode.empty())failure.code=e.updateCode;
  if(!usableText(failure.code)||failure.code.find_first_not_of(L"0123456789abcdefABCDEFxX")!=failure.code.npos)return L"Update failed (event "+std::to_wstring(e.id)+L")";
  return L"Update attempt failed ("+(failure.code.empty()?std::wstring(L"code unavailable"):failure.code)+L")";
 }
 if(wheaError(e))return L"Hardware error (event "+std::to_wstring(e.id)+L")";
 if(driverProblem(e))return L"Device driver problem (event "+std::to_wstring(e.id)+L")";
 if(classify(e)==Storage)return L"Storage problem (event "+std::to_wstring(e.id)+L")";
 if(classify(e)==ProgramCrashes)return L"Application crash (event "+std::to_wstring(e.id)+L")";
 return genericEvent(e);
}
inline std::vector<Finding> timelineFindings(const std::vector<Event>& all){
 std::vector<std::size_t> ordered;
 for(std::size_t i=0;i<all.size();++i)if(all[i].time>0)ordered.push_back(i);
 const auto byTime=[&](auto a,auto b){return all[a].time<all[b].time;};
 std::stable_sort(ordered.begin(),ordered.end(),byTime);
 std::vector<Finding> result;
 const auto add=[&](std::wstring label,Action action,std::wstring meaning,const wchar_t* advice,std::vector<std::size_t> members){
  std::stable_sort(members.begin(),members.end(),byTime);
  members.erase(std::unique(members.begin(),members.end()),members.end());
  Finding f;
  f.label=std::move(label);f.action=action;f.times=members.size();
  f.first=all[members.front()].time;f.last=all[members.back()].time;
  f.meaning=std::move(meaning);f.advice=advice;
  for(auto i:members)f.lines.push_back(timeText(all[i].time)+L"  "+eventLine(all[i]));
  f.members=std::move(members);result.push_back(std::move(f));
 };
 const auto within=[&](std::int64_t time,std::int64_t span,const auto& visit){
  auto pos=std::lower_bound(ordered.begin(),ordered.end(),time,[&](auto i,auto cutoff){return all[i].time<cutoff;});
  for(;pos!=ordered.end()&&all[*pos].time-time<=span;++pos)visit(*pos);
 };

 // NTFS can name both a drive letter and its device path in one record.
 std::map<std::wstring,std::set<std::wstring>> volumeLetters;
 for(auto i:ordered){
  const auto& e=all[i];
  if(!has(e.provider,L"Ntfs"))continue;
  const auto message=lower(e.message);
  const auto device=message.find(L"harddiskvolume");
  if(device==message.npos)continue;
  const auto label=storageTarget(e.message).label;
  if(label.size()==2&&label.back()==L':')volumeLetters[storageTarget(message.substr(device)).label].insert(label);
 }
 const auto volumeFor=[&](const Event& e){
  auto label=storageTarget(e.message).label;
  if(const auto it=volumeLetters.find(lower(label));it!=volumeLetters.end()&&it->second.size()==1)
   label=*it->second.begin();
  return label;
 };
 std::map<std::wstring,std::vector<std::size_t>> writes;
 for(auto i:ordered)if(delayedWrite(all[i])||flushFailed(all[i])){
  auto target=volumeFor(all[i]);
  if(!target.empty())writes[lower(target)].push_back(i);
 }
 for(const auto& item:writes){
  const auto& records=item.second;
  for(std::size_t first=0;first<records.size();){
   const auto time=all[records[first]].time;
   auto last=first+1;
   while(last<records.size()&&all[records[last]].time-time<=writeBurstWindow)++last;
   if(last-first<minimumRepeat){++first;continue;}
   std::vector<std::size_t> members(records.begin()+first,records.begin()+last);
   const auto volume=volumeName(volumeFor(all[members.front()]));
   const auto end=all[members.back()].time;
   std::size_t failed=0,flushes=0,corruption=0;
   bool fileTable=false;
   std::set<std::wstring> volumes;
   for(auto i:members){
    failed+=delayedWrite(all[i]);flushes+=flushFailed(all[i]);
    fileTable=fileTable||has(all[i].message,L"$Mft");
   }
   within(end,corruptionWindow,[&](auto i){
    const auto& e=all[i];
    if(e.time<=end||!ntfsCorruption(e))return;
    members.push_back(i);++corruption;
    auto target=volumeFor(e);
    if(!target.empty())volumes.insert(volumeName(target));
   });
   auto meaning=volume+L" likely became unavailable while Windows was writing. "+timeText(time)+L" to "+timeText(end)+L": "+
    std::to_wstring(failed)+L" delayed-write "+(failed==1?L"failure":L"failures")+(fileTable?L" (including the file table)":L"")+
    L" and "+std::to_wstring(flushes)+L" transaction-log "+(flushes==1?L"failure.":L"failures.");
   if(corruption){
    meaning+=L" "+std::to_wstring(corruption)+L" later NTFS corruption "+(corruption==1?L"report":L"reports");
    for(auto it=volumes.begin();it!=volumes.end();++it)meaning+=(it==volumes.begin()?L" on ":L", ")+*it;
    meaning+=L".";
   }
   add(L"Likely drive loss while writing: "+volume,Action::DriveHealth,std::move(meaning),
       L"Back up readable files. Check the drive's cable, enclosure and port, then review Drive Health.",std::move(members));
   first=last;
  }
 }

 const auto restarts=restartGroups(all);
 std::vector<std::size_t> resetMembers;
 std::size_t resetRestarts=0,resetCount=0;
 std::int64_t previousRestart=0;
 for(const auto& reports:restarts){
  const auto time=all[reports.front()].time;
  std::vector<std::size_t> whea,resets;
  within(time-resetCrashWindow,resetCrashWindow,[&](auto i){
   const auto& e=all[i];if(e.time>=time)return;
   if(e.time<=previousRestart)return;
   if(storageReset(e))resets.push_back(i);
   if(time-e.time<=hardwareCrashWindow&&wheaError(e))whea.push_back(i);
  });
  previousRestart=all[reports.back()].time;
  if(!whea.empty()){
   auto meaning=L"A hardware fault likely contributed. "+entryCount(whea.size())+L" from WHEA before the crash report at "+timeText(time)+L".";
   whea.insert(whea.end(),reports.begin(),reports.end());
   add(L"Hardware error, then crash",Action::Diagnostics,std::move(meaning),
       L"Check the WHEA component, then use WDIAG to test memory, CPU and temperatures.",std::move(whea));
  }
  if(!resets.empty()){
   ++resetRestarts;resetCount+=resets.size();
   resetMembers.insert(resetMembers.end(),resets.begin(),resets.end());
   resetMembers.insert(resetMembers.end(),reports.begin(),reports.end());
  }
 }
 if(resetRestarts>=minimumRepeat){
  const auto start=all[*std::min_element(resetMembers.begin(),resetMembers.end(),byTime)].time;
  const auto end=all[*std::max_element(resetMembers.begin(),resetMembers.end(),byTime)].time;
  add(L"Disk resets before crashes",Action::DriveHealth,
      L"Storage trouble likely contributed. "+std::to_wstring(resetCount)+L" resets or retries preceded "+
      std::to_wstring(resetRestarts)+L" crashes or unexpected shutdowns from "+timeText(start)+L" to "+timeText(end)+L".",
      L"Back up readable files and check storage connections and Drive Health.",std::move(resetMembers));
 }

 std::map<std::wstring,std::size_t> installs;
 std::map<std::size_t,std::vector<std::size_t>> afterInstall;
 for(auto i:ordered){
  const auto& e=all[i];
  const bool installed=driverInstall(e);
  if(!installed&&!driverProblem(e))continue;
  const auto type=deviceClass(e);if(type.empty())continue;
  if(installed){
   if(e.level>=4&&(e.installResult.empty()||e.installResult==L"0"||is(e.installResult,L"0x0")||is(e.installResult,L"0x00000000")))installs[type]=i;
   continue;
  }
  const auto it=installs.find(type);
  if(it!=installs.end()&&e.time>all[it->second].time&&e.time-all[it->second].time<=driverErrorWindow)
   afterInstall[it->second].push_back(i);
 }
 for(auto& item:afterInstall)if(item.second.size()>=minimumRepeat){
  auto& members=item.second;
  const auto& install=all[item.first];
  auto type=deviceClass(install);if(type.front()==L'{')type=L"device";
  auto meaning=L"The "+type+L" driver change at "+timeText(install.time)+L" likely contributed to "+
   entryCount(members.size())+L" from "+timeText(all[members.front()].time)+L" to "+timeText(all[members.back()].time)+L".";
  members.insert(members.begin(),item.first);
  add(L"New driver, then problems",Action::Recovery,std::move(meaning),
      L"Review the device in Device Manager. Try the last working driver or a driver from the device maker.",std::move(members));
 }

 for(const auto& reports:restarts)for(auto at:reports){
  const auto& shutdown=all[at];
  if(!kernelPower(shutdown,41)||shutdown.bugcheckCode!=L"0")continue;
  bool dump=false;
  auto members=reports;
  std::vector<std::size_t> power;
  within(shutdown.time-powerContextWindow,powerContextWindow+restartReportWindow,[&](auto i){
   const auto& e=all[i];
   dump=dump||blueScreen(e)||(has(e.provider,L"volmgr")&&(e.id==46||e.id==49||e.id==161||e.id==162));
   if(e.time<shutdown.time&&powerContext(e))power.push_back(i);
  });
  if(dump)continue;
  auto meaning=L"Power interruption is likely. At "+timeText(shutdown.time)+L" Windows recorded a shutdown without a crash code with no crash dump reported nearby.";
  if(!power.empty()){
   const auto& last=all[power.back()];
   meaning+=L" "+entryCount(power.size())+L" about battery or power, last at "+timeText(last.time)+L" ("+eventLine(last)+L").";
   members.insert(members.end(),power.begin(),power.end());
  }
  add(L"Shutdown without a crash report",Action::Diagnostics,std::move(meaning),
      L"Check the battery, charger, outlet and power supply. Use WDIAG to check power and temperatures.",std::move(members));
 }

 std::map<std::wstring,std::vector<std::size_t>> retries;
 const auto finishRetry=[&](std::vector<std::size_t>& attempts){
  if(attempts.size()>=minimumRepeat){
   const auto& first=all[attempts.front()];const auto& last=all[attempts.back()];
   auto name=first.updateName.empty()?updateFailure(first.message).name:readableUpdateName(first.updateName);
   if(!usableText(name)||name==first.updateGuid||name.size()>160||name.find_first_of(L"\r\n")!=name.npos)name=L"Windows Update (event "+std::to_wstring(first.id)+L")";
   auto meaning=L"The same update likely got stuck retrying. "+std::to_wstring(attempts.size())+L" failed attempts from "+
    timeText(first.time)+L" to "+timeText(last.time)+L".";
   add(L"Repeated update failures: "+name,Action::Fix,std::move(meaning),
       L"Check the error codes for the attempts and review Windows Update repairs in WayFix.",std::move(attempts));
  }
  attempts.clear();
 };
 for(auto i:ordered){
  const auto& e=all[i];
  const bool succeeded=e.id==19&&has(e.provider,L"WindowsUpdateClient");
  if(!succeeded&&!failedUpdate(e))continue;
  auto name=e.updateName.empty()?updateFailure(e.message).name:e.updateName;
  if(succeeded&&name.empty()){
   const std::wstring lead=L"Installation Successful: Windows successfully installed the following update:";
   if(e.message.rfind(lead,0)==0){
    const auto start=e.message.find_first_not_of(L" ",lead.size());
    if(start!=e.message.npos)name=e.message.substr(start);
    while(!name.empty()&&(name.back()==L'.'||iswspace(name.back())))name.pop_back();
   }
  }
  if(name.empty()&&e.updateGuid.empty())continue;
  auto& attempts=retries[lower(e.updateGuid.empty()?name:e.updateGuid)];
  if(succeeded||(!attempts.empty()&&e.time-all[attempts.back()].time>updateRetryWindow))finishRetry(attempts);
  if(!succeeded)attempts.push_back(i);
 }
 for(auto& item:retries)finishRetry(item.second);
 std::stable_sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.last>b.last;});
 return result;
}

inline std::vector<Finding> findings(const std::vector<Event>& all){
 std::map<std::pair<FindingKind,std::wstring>,Finding> found;
 std::vector<bool> crashReports(all.size());
 for(const auto& group:restartGroups(all))if(isCrashGroup(all,group))for(auto i:group)crashReports[i]=true;
 for(std::size_t index=0;index<all.size();++index){
  const auto& e=all[index];
  FindingKind kind;std::wstring key,label;Action action=Action::None;
  if(crashReports[index]){kind=BlueScreen;label=L"Windows recorded blue-screen reports";action=Action::BlueScreens;}
  else if(unexpectedShutdown(e)){kind=Shutdown;label=L"Windows recorded unexpected-shutdown entries";action=Action::BlueScreens;}
  else if(failedUpdate(e)){kind=Update;label=L"Windows Update recorded failures";action=Action::Fix;}
  else if(is(e.provider,L"Application Error")&&e.id==1000&&e.message.rfind(L"Faulting application name: ",0)==0){
   kind=Program;key=title(e);label=usableText(e.message)?key+L" repeatedly":L"Repeated application crashes (event 1000)";
  }else if(classify(e)==Storage&&(!has(e.provider,L"volmgr")||help(e).action!=Action::BlueScreens)&&
           (e.level<=2||((e.id==153||e.id==157||delayedWrite(e))&&*help(e).meaning))){
   kind=has(e.provider,L"Ntfs")||delayedWrite(e)?FileSystem:Disk;
   key=storageTarget(e.message).label;
   label=kind==FileSystem?L"Windows reported file-system problems":L"Windows reported storage problems";
   label+=key.empty()?std::wstring(unnamedDrive):L" on "+volumeName(key);
   action=kind==FileSystem?Action::Recovery:Action::DriveHealth;
  }else continue;
  auto [at,added]=found.try_emplace({kind,lower(key)},Finding{label,action,0,e.time,e.time,{},{},{},{}});
  auto& f=at->second;f.members.push_back(index);f.times+=e.times;f.first=(std::min)(f.first,e.time);f.last=(std::max)(f.last,e.time);
 }
 auto result=timelineFindings(all);
 for(auto& entry:found)if(entry.first.first!=Program||entry.second.times>1)result.push_back(std::move(entry.second));
 return result;
}
// A storage finding whose events named no disk or volume: title it by the drive matched from history, or say plainly
// that Windows did not record the drive (with the reason from the first event) instead of "disk or volume not named".
inline void nameDrive(Finding& f,const std::vector<Event>& all){
 if(f.label.size()<unnamedDrive.size()||f.label.compare(f.label.size()-unnamedDrive.size(),unnamedDrive.size(),unnamedDrive))return;
 f.label.resize(f.label.size()-unnamedDrive.size());
 if(f.driveName.rfind(L"Probably ",0)==0)f.label+=L", probably on "+f.driveName.substr(9);
 else if(f.driveName==L"Possible drives"||f.driveName==L"Multiple drive records")f.label+=L" (several possible drives)";
 else if(!f.driveName.empty())f.label+=L" on "+f.driveName;
 else{
  f.label+=L" (drive not recorded by Windows)";
  for(auto m:f.members)if(!all[m].driveDetail.empty()){f.driveDetail=all[m].driveDetail;break;}
 }
}
// A broad weekly summary can span several incidents. Only timeline evidence
// joins incidents. Leave any unmatched records on a separate summary card.
inline std::vector<Finding> incidents(const std::vector<Event>& all,std::vector<Finding> patterns){
 const auto none=patterns.size();
 std::vector<std::size_t> owner(all.size(),none),parent(none);
 const auto root=[&](std::size_t i){
  while(parent[i]!=i){parent[i]=parent[parent[i]];i=parent[i];}
  return i;
 };
 for(std::size_t i=0;i<none;++i){
  parent[i]=i;
  if(patterns[i].lines.empty())continue;
  for(auto m:patterns[i].members){
   if(owner[m]==none)owner[m]=i;
   else{
    const auto a=root(i),b=root(owner[m]);
    parent[(std::max)(a,b)]=(std::min)(a,b);
   }
  }
 }
 for(auto& i:owner)if(i!=none)i=root(i);
 for(std::size_t i=0;i<none;++i){
  auto& f=patterns[i];
  if(!f.lines.empty()&&root(i)==i){f.members.clear();f.lines.clear();continue;}
  std::map<std::size_t,std::size_t> shared;
  for(auto m:f.members)if(owner[m]!=none)shared[owner[m]]+=all[m].times;
  for(const auto& link:shared)
   patterns[link.first].related.push_back(f.label+L" · "+entryCount(link.second));
  f.members.erase(std::remove_if(f.members.begin(),f.members.end(),[&](auto m){return owner[m]!=none;}),f.members.end());
 }
 for(std::size_t m=0;m<owner.size();++m)if(owner[m]!=none)patterns[owner[m]].members.push_back(m);
 std::vector<Finding> result;
 for(auto& f:patterns)if(!f.members.empty()){
  const bool timeline=owner[f.members.front()]!=none;
  std::stable_sort(f.members.begin(),f.members.end(),[&](auto a,auto b){return all[a].time<all[b].time;});
  f.first=all[f.members.front()].time;f.last=all[f.members.back()].time;f.times=0;
  for(auto m:f.members){
   f.times+=all[m].times;
   // Later corruption on another volume can be context for a write burst,
   // but it must never supply the identity of the disconnected drive.
   if(usableText(all[m].driveDetail)&&usableText(all[m].driveName)&&(f.label.rfind(L"Likely drive loss while writing:",0)!=0||delayedWrite(all[m])||flushFailed(all[m]))){
    if(f.driveDetail.empty())f.driveName=all[m].driveName;
    else if(f.driveName!=all[m].driveName)f.driveName=L"Multiple drive records";
    if(f.driveDetail.find(all[m].driveDetail)==std::wstring::npos){
     if(!f.driveDetail.empty())f.driveDetail+=L" ";
     f.driveDetail+=all[m].driveDetail;
    }
   }
   if(timeline)f.lines.push_back(timeText(all[m].time)+L"  "+eventLine(all[m]));
  }
  nameDrive(f,all);
  result.push_back(std::move(f));
 }
 return result;
}
inline std::wstring findingText(const Finding& f){
 if(!f.lines.empty())return f.label+L" \x00B7 "+entryCount(f.times);
 const auto start=timeText(f.first).substr(0,10),end=timeText(f.last).substr(0,10);
 return f.label+L" \x00B7 "+std::to_wstring(f.times)+(f.times==1?L" entry":L" entries")+
  (start.empty()?L"":L" \x00B7 "+start+(end==start?L"":L" to "+end));
}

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
inline std::wstring queryText(int days,bool crashesOnly,bool timelineEvidence=false,bool appEvidence=false){
 std::wstring levels=L"Level=1 or Level=2 or Level=3";
 // Include only informational events that can supply timeline context, in the existing System channel.
 if(timelineEvidence&&!crashesOnly)levels+=
  L" or (Provider[@Name='Microsoft-Windows-Kernel-PnP'] and EventID=400)"
  L" or (Provider[@Name='Microsoft-Windows-UserPnp'] and EventID=20001)"
  L" or (Provider[@Name='Microsoft-Windows-DeviceSetupManager'] and (EventID=124 or EventID=234))"
  L" or (Provider[@Name='Microsoft-Windows-Kernel-Power'] and (EventID=105 or EventID=524))"
  L" or (Provider[@Name='Microsoft-Windows-WindowsUpdateClient'] and EventID=19)"
  L" or (Provider[@Name='User32'] and EventID=1074)"
  L" or (Provider[@Name='EventLog'] and (EventID=6005 or EventID=6009))"
  L" or (Provider[@Name='Microsoft-Windows-Kernel-General'] and (EventID=12 or EventID=13))"
  L" or (Provider[@Name='Service Control Manager'] and EventID=7045)"
  L" or (Provider[@Name='Microsoft-Windows-UserPnp'] and EventID=20003)"
  L" or ((Provider[@Name='Ntfs'] or Provider[@Name='Microsoft-Windows-Ntfs']) and EventID=98)"
  L" or (Provider[@Name='volmgr'] and EventID=162)"
  L" or ((Provider[@Name='Application Popup'] or Provider[@Name='Microsoft-Windows-Application-Popup']) and EventID=26)";
 if(appEvidence)levels+=L" or (Provider[@Name='Windows Error Reporting'] and EventID=1001)";
 return L"*[System[("+levels+L")"+(crashesOnly?L" and (EventID=41 or EventID=6008 or EventID=1001)":L"")+
  L" and TimeCreated[timediff(@SystemTime) <= "+std::to_wstring(std::uint64_t(days)*86400000ull)+L"]]]";
}
inline void readTimelineFields(EVT_HANDLE context,EVT_HANDLE event,Event& e){
 if(!context||!(kernelPower(e,41)||driverInstall(e)||driverProblem(e)||has(e.provider,L"WindowsUpdateClient")||(e.id==98&&has(e.provider,L"Ntfs"))||classify(e)==ProgramCrashes||classify(e)==Crashes))return;
 DWORD used=0,count=0;
 EvtRender(context,event,EvtRenderEventValues,0,nullptr,&used,&count);
 if(!used||used>65536)return;
 std::vector<BYTE> data(used);
 if(!EvtRender(context,event,EvtRenderEventValues,used,data.data(),&used,&count)||count!=17)return;
 const auto values=reinterpret_cast<const EVT_VARIANT*>(data.data());
 const auto field=[&](std::size_t i,bool hex=false)->std::wstring{
  const auto& v=values[i];
  if(v.Type==EvtVarTypeString&&v.StringVal)return v.StringVal;
  if(v.Type==EvtVarTypeUInt64||v.Type==EvtVarTypeHexInt64)return std::to_wstring(v.UInt64Val);
  if(v.Type==EvtVarTypeUInt32||v.Type==EvtVarTypeHexInt32){
   if(!hex)return std::to_wstring(v.UInt32Val);
   wchar_t code[11]{};swprintf_s(code,L"0x%08X",v.UInt32Val);return code;
  }
  if(v.Type==EvtVarTypeGuid&&v.GuidVal){
   const auto& g=*v.GuidVal;
   wchar_t guid[39]{};
   swprintf_s(guid,L"{%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}",g.Data1,g.Data2,g.Data3,
    g.Data4[0],g.Data4[1],g.Data4[2],g.Data4[3],g.Data4[4],g.Data4[5],g.Data4[6],g.Data4[7]);
   return guid;
  }
  return {};
 };
 e.bugcheckCode=field(0);e.classGuid=field(1);e.installResult=field(2);
 if(e.installResult.empty())e.installResult=field(3);
 if(e.classGuid.empty())e.classGuid=field(6);
 e.updateName=field(4);e.updateCode=field(5,true);e.updateGuid=field(7);e.corruptionState=field(8);e.appName=field(9);e.dumpName=field(10);
 if(e.dumpName.empty()&&classify(e)==Crashes)e.dumpName=field(11);
 if(blueScreen(e)){
  e.bugcheckCode=field(12);
  const auto text=lower(e.bugcheckCode);
  auto pos=text.find(L'(');
  for(auto& param:e.parameters){
   if(pos==text.npos||(pos=text.find(L"0x",pos))==text.npos)break;
   param=wcstoull(text.c_str()+pos,nullptr,16);pos+=2;
  }
 }else if(kernelPower(e,41)){
  for(std::size_t i=0;i<4;++i)e.parameters[i]=wcstoull(field(13+i).c_str(),nullptr,0);
 }
}
// The logs read, in order: crashesOnly reads the System log alone.
inline std::vector<const wchar_t*> logsRead(bool crashesOnly){return crashesOnly?std::vector<const wchar_t*>{L"System"}:std::vector<const wchar_t*>{L"System",L"Application"};}
inline constexpr const wchar_t* defenderLog=L"Microsoft-Windows-Windows Defender/Operational";
inline std::wstring defenderQuery(int days){
 std::wstring ids;
 for(const auto& entry:knowledge::events)if(entry.provider==L"windows defender"){
  if(!ids.empty())ids+=L" or ";
  ids+=L"EventID="+std::to_wstring(entry.id);
 }
 return L"*[System[("+ids+L") and TimeCreated[timediff(@SystemTime) <= "+
  std::to_wstring(std::uint64_t(days)*86400000ull)+L"]]]";
}
inline std::wstring logPath(const std::wstring& root,std::wstring channel){
 if(root.empty())return channel;
 const auto slash=channel.find(L'/');
 if(slash!=channel.npos)channel.replace(slash,1,L"%4");
 return root+L"\\System32\\winevt\\Logs\\"+channel+L".evtx";
}
inline std::wstring eventXml(EVT_HANDLE event){
 DWORD bytes=0,count=0;
 EvtRender(nullptr,event,EvtRenderEventXml,0,nullptr,&bytes,&count);
 if(!bytes||bytes>512*1024)return {};
 std::wstring xml(bytes/sizeof(wchar_t),0);
 if(!EvtRender(nullptr,event,EvtRenderEventXml,bytes,xml.data(),&bytes,&count))return {};
 xml.resize(wcsnlen(xml.c_str(),xml.size()));return xml;
}
inline bool read(std::vector<Event>& out,int days=7,size_t cap=1000,DWORD* error=nullptr,bool crashesOnly=false,bool* truncated=nullptr,bool timelineEvidence=false,const std::wstring& root={}){out.clear();bool opened=false;std::map<std::wstring,EVT_HANDLE> publishers;if(truncated)*truncated=false;
 const wchar_t* paths[]={L"Event/EventData/Data[@Name='BugcheckCode']",L"Event/EventData/Data[@Name='ClassGuid']",
  L"Event/EventData/Data[@Name='Status']",L"Event/EventData/Data[@Name='InstallStatus']",
  L"Event/EventData/Data[@Name='updateTitle']",L"Event/EventData/Data[@Name='errorCode']",L"Event/EventData/Data[@Name='SetupClass']",
  L"Event/EventData/Data[@Name='updateGuid']",L"Event/EventData/Data[@Name='CorruptionActionState']",
  L"Event/EventData/Data[@Name='AppName']",L"Event/EventData/Data[@Name='DumpFile']",
  L"Event/EventData/Data[@Name='param2']",L"Event/EventData/Data[@Name='param1']",
  L"Event/EventData/Data[@Name='BugcheckParameter1']",L"Event/EventData/Data[@Name='BugcheckParameter2']",
  L"Event/EventData/Data[@Name='BugcheckParameter3']",L"Event/EventData/Data[@Name='BugcheckParameter4']"};
 Handle eventData(timelineEvidence?EvtCreateRenderContext(DWORD(std::size(paths)),paths,EvtRenderContextValues):nullptr);
 if(timelineEvidence&&!eventData.h&&error)*error=GetLastError();
 Handle context(EvtCreateRenderContext(0,nullptr,EvtRenderContextSystem));
 if(!context.h){if(error)*error=GetLastError();return false;}
 auto logs=logsRead(crashesOnly);
 if(timelineEvidence&&!crashesOnly)logs.push_back(defenderLog);
 for(const wchar_t* log:logs){
  const bool defender=log==defenderLog;
  const auto query=defender?defenderQuery(days):queryText(days,crashesOnly,timelineEvidence&&is(log,L"System"),timelineEvidence&&is(log,L"Application"));
  Handle results(EvtQuery(nullptr,logPath(root,log).c_str(),query.c_str(),(root.empty()?EvtQueryChannelPath:EvtQueryFilePath)|EvtQueryReverseDirection));
  if(!results.h){if(error&&!defender)*error=GetLastError();continue;}
  if(!defender)opened=true;
  size_t taken=0;
  EVT_HANDLE batch[32];DWORD got=0;std::vector<BYTE> buffer(4096);
  while(taken<cap&&EvtNext(results.h,32,batch,2000,0,&got)){for(DWORD i=0;i<got;++i){Handle event(batch[i]);if(taken>=cap||!context.h)continue;DWORD used=0,count=0;
    if(!EvtRender(context.h,event.h,EvtRenderEventValues,DWORD(buffer.size()),buffer.data(),&used,&count)){if(GetLastError()!=ERROR_INSUFFICIENT_BUFFER){if(error&&!defender)*error=GetLastError();continue;}
     buffer.resize(used);if(!EvtRender(context.h,event.h,EvtRenderEventValues,DWORD(buffer.size()),buffer.data(),&used,&count)){if(error&&!defender)*error=GetLastError();continue;}}
    auto v=reinterpret_cast<PEVT_VARIANT>(buffer.data());Event e;e.log=log;
    if(v[EvtSystemProviderName].Type==EvtVarTypeString&&v[EvtSystemProviderName].StringVal)e.provider=v[EvtSystemProviderName].StringVal;
    e.id=v[EvtSystemEventID].Type==EvtVarTypeUInt16?v[EvtSystemEventID].UInt16Val:0;e.level=v[EvtSystemLevel].Type==EvtVarTypeByte?v[EvtSystemLevel].ByteVal:0;
    if(v[EvtSystemTimeCreated].Type==EvtVarTypeFileTime)e.time=std::int64_t(v[EvtSystemTimeCreated].FileTimeVal);
    if(e.level<1||(!timelineEvidence&&e.level>3))continue;if(!crashesOnly){e.message=describe(event.h,e.provider,publishers);/* Windows renders some messages with an empty first insertion (ACPI 15 starts ": The embedded ...") */e.message.erase(0,(std::min)(e.message.size(),e.message.find_first_not_of(L" \t\r\n:;")));if(e.message.empty())e.message=genericEvent(e);}
    if(timelineEvidence){
     readTimelineFields(eventData.h,event.h,e);
     if(classify(e)==Storage||oneCause(e)||(e.id==219&&has(e.provider,L"Kernel-PnP")))e.storageXml=eventXml(event.h);
     if(e.level>3&&!defender&&!(driverInstall(e)||powerContext(e)||delayedWrite(e)||ntfsCorruption(e)||
        (e.id==162&&has(e.provider,L"volmgr"))||knowledgeEntry(e)))continue;
    }
    out.push_back(std::move(e));++taken;}}
  if(taken>=cap){if(truncated)*truncated=true;continue;}const DWORD stop=GetLastError();if(!defender&&stop!=ERROR_NO_MORE_ITEMS&&stop!=ERROR_SUCCESS&&error)*error=stop;}
 for(auto& p:publishers)if(p.second)EvtClose(p.second);
 std::stable_sort(out.begin(),out.end(),[](const Event& a,const Event& b){return a.time>b.time;});return opened;}
}
