#include "../src/windows_events.hpp"
#include <cassert>
#include <iostream>
using namespace win_events;
static Event ev(const wchar_t* log,const wchar_t* provider,unsigned id,int level=2){Event e;e.log=log;e.provider=provider;e.id=id;e.level=level;return e;}
int wmain(int argc,wchar_t**){
 assert(classify(ev(L"System",L"Microsoft-Windows-Kernel-Power",41,1))==Crashes&&classify(ev(L"System",L"EventLog",6008))==Crashes&&classify(ev(L"Application",L"Application Error",1000))==ProgramCrashes);
 assert(classify(ev(L"System",L"Microsoft-Windows-Kernel-Power",109,3))!=Crashes); // only the unexpected-restart event counts
 for(int g=0;g<GroupCount;++g)assert(appGroup(g)==(g==ProgramCrashes||g==Apps||g==Other)); // System events hold the Windows groups, App events the program groups
 assert(classify(ev(L"System",L"disk",7))==Storage&&classify(ev(L"System",L"Microsoft-Windows-Ntfs",55))==Storage&&classify(ev(L"System",L"stornvme",11))==Storage&&classify(ev(L"System",L"iaStorAC",129,3))==Storage);
 assert(classify(ev(L"System",L"Microsoft-Windows-WHEA-Logger",19,3))==Hardware&&classify(ev(L"System",L"Display",4101,3))==Hardware&&classify(ev(L"System",L"Microsoft-Windows-Kernel-PnP",219,3))==Hardware);
 assert(classify(ev(L"System",L"Microsoft-Windows-WindowsUpdateClient",20))==Updates&&classify(ev(L"System",L"Microsoft-Windows-DNS Client Events",1014,3))==Network&&classify(ev(L"System",L"Service Control Manager",7000))==Services);
 assert(classify(ev(L"Application",L"SomeVendorApp",5))==Apps&&classify(ev(L"System",L"SomethingElse",5))==Other);
 assert(classify(ev(L"System",L"Diskette",1))==Storage); // shortcut: prefix match also takes rare names that start with "disk"; they are storage devices anyway
 assert(!hint(ev(L"System",L"disk",7)).empty()&&hint(ev(L"System",L"disk",7)).find(L"Back up")!=std::wstring::npos&&hint(ev(L"System",L"SomethingElse",5)).empty());
 assert(hint(ev(L"System",L"Service Control Manager",7000)).find(L"WayFix")!=std::wstring::npos);
 std::vector<Event> some{ev(L"System",L"Microsoft-Windows-Kernel-Power",41,1),ev(L"System",L"disk",7,2),ev(L"Application",L"App",1,3)};
 assert(summary(some,7)==L"1 Windows crash or unexpected shutdown, 2 errors and 1 warning in the last 7 days."&&summary({},7)==L"Windows recorded no errors or warnings in the last 7 days.");
 assert(std::wstring(levelName(1))==L"Critical"&&tone(2)==3&&tone(3)==2&&std::wstring(groupName(Storage))==L"Disks and storage");
 if(argc>1){std::vector<Event> real;DWORD error=0;const bool ok=read(real,7,250,&error);size_t groups[GroupCount]{};for(auto& e:real)++groups[classify(e)]; // read-only look at this PC
  std::wcout<<L"live read ok="<<ok<<L" error="<<error<<L" events="<<real.size()<<L"\n";for(int g=0;g<GroupCount;++g)std::wcout<<L"  "<<groupName(g)<<L": "<<groups[g]<<L"\n";
  for(size_t i=0;i<real.size()&&i<3;++i)std::wcout<<L"  "<<timeText(real[i].time)<<L" "<<levelName(real[i].level)<<L" "<<real[i].provider<<L" "<<real[i].id<<L" | "<<real[i].message.substr(0,90)<<L"\n";}
 // crashesOnly: the System log alone, filtered by Windows to the crash IDs (41, 6008, 1001); the full read takes both logs and every error and warning.
 assert(queryText(7,true)==L"*[System[(Level=1 or Level=2 or Level=3) and (EventID=41 or EventID=6008 or EventID=1001) and TimeCreated[timediff(@SystemTime) <= 604800000]]]");
 assert(queryText(2,false)==L"*[System[(Level=1 or Level=2 or Level=3) and TimeCreated[timediff(@SystemTime) <= 172800000]]]");
 {const auto crash=logsRead(true),all=logsRead(false);assert(crash.size()==1&&std::wstring(crash[0])==L"System"&&all.size()==2&&std::wstring(all[1])==L"Application");}
 {std::vector<Event> only;bool cut=true;if(read(only,7,1000,nullptr,true,&cut))for(auto& e:only)assert(classify(e)==Crashes||e.id==1001); // a live read of this PC, when the log opens: System crash events only, no messages
  assert(only.empty()||only[0].message.empty());}
 {Event c=ev(L"Application",L"Application Error",1000);c.message=L"Faulting application name: app.exe, version: 1.0";assert(title(c)==L"app.exe crashed");c.message=L"First\r\nSecond";assert(title(c)==L"First");c.message=L": The embedded controller timed out\r\nMore";assert(title(c)==L"The embedded controller timed out");}
 {std::vector<Event> r;for(int i=0;i<3;++i){Event c=ev(L"Application",L"Application Error",1000);c.message=L"Faulting application name: app.exe, version: "+std::to_wstring(i);c.time=100-i;r.push_back(c);}
  Event other=ev(L"System",L"disk",7);other.message=L"Bad block";other.time=50;r.push_back(other);collapse(r);
  assert(r.size()==2&&r[0].times==3&&r[0].time==100&&r[1].times==1&&summary(r,7)==L"4 errors and 0 warnings in the last 7 days.");} // three crashes of one program are one row, counted three times
 {std::vector<Event> r;for(int i=0;i<40;++i){Event e=ev(L"System",L"Microsoft-Windows-Kernel-PnP",225,3);e.message=L"The application program"+std::to_wstring(i)+L" with process id 1 stopped the removal";e.time=100-i;r.push_back(e);}
  for(int disk:{1,2}){Event e=ev(L"System",L"disk",11);e.message=L"The driver detected a controller error on Harddisk"+std::to_wstring(disk);r.push_back(e);}
  collapse(r);assert(r.size()==3&&r[0].times==40&&title(r[0])==L"A program blocked the removal of a device");} // one row per cause; two disks stay two rows
 {FILETIME f{};SYSTEMTIME noon{2026,11,3,11,12,0,0,0};SystemTimeToFileTime(&noon,&f);const std::int64_t now=std::int64_t((std::uint64_t(f.dwHighDateTime)<<32)|f.dwLowDateTime),hour=36000000000ll,day=24*hour;
  // local-time words around a pinned UTC "now"; the 2-hour offsets stay inside the same local day for any time zone at noon UTC +-10 h
  assert(whenText(now,now).rfind(L"Today ",0)==0||whenText(now,now).rfind(L"Yesterday ",0)==0||whenText(now,now).find(L"Nov")!=std::wstring::npos);
  assert(whenText(now-day,now).rfind(L"Yesterday ",0)==0&&whenText(now-3*day,now).find(L" Nov ")!=std::wstring::npos&&whenText(now,now).rfind(L"Today ",0)==0);}
 std::cout<<"PASS Windows events: grouping, hints, summary wording\n";return 0;}
