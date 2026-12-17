#include "controller.hpp"
#include <cassert>
#include <iostream>
#include <chrono>
#include <thread>
using namespace processes_ui;
using sections::Group;
static process_provider::Entry entry(DWORD pid,const wchar_t* name,const wchar_t* path,std::uint64_t memoryMB,DWORD parent=1){
 process_provider::Entry e;e.pid=pid;e.parentPidUnverified=parent;e.snapshotName=name;e.identity={Knowledge::Known,Identity{pid,1000+pid},0};
 if(path)e.image={Knowledge::Known,std::wstring(path),0};else e.image={Knowledge::Denied,std::nullopt,ERROR_ACCESS_DENIED};
 e.memory={Knowledge::Known,process_provider::Memory{memoryMB*1048576ull},0};return e;
}
static Sample machine(){
 Sample s;s.nowMs=1000;s.topology=1;s.processors=4;s.wholeMachine=true;s.frame.state=process_provider::State::Known;s.frame.enumerationComplete=s.frame.identitiesComplete=true;
 s.frame.rows={entry(4,L"System",nullptr,1,0),entry(10,L"explorer.exe",L"C:\\Windows\\explorer.exe",120),
  entry(20,L"chrome.exe",L"C:\\Program Files\\Google\\Chrome\\chrome.exe",200),entry(21,L"chrome.exe",L"C:\\Program Files\\Google\\Chrome\\chrome.exe",90,20),
  entry(22,L"chrome.exe",L"C:\\Program Files\\Google\\Chrome\\chrome.exe",60,20),entry(30,L"svchost.exe",L"C:\\Windows\\System32\\svchost.exe",20),
  entry(31,L"svchost.exe",L"C:\\Windows\\System32\\svchost.exe",30),entry(40,L"RuntimeBroker.exe",L"C:\\Windows\\System32\\RuntimeBroker.exe",15),
  entry(50,L"updater.exe",L"C:\\Profiles\\Technician\\AppData\\Local\\updater.exe",40)};
 return s;
}
static void drain(Controller& c){const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(10);while(c.busy()&&std::chrono::steady_clock::now()<end){c.poll();std::this_thread::sleep_for(std::chrono::milliseconds(1));}assert(!c.busy());} // a time limit, not a yield count: the release builds run alongside
static DWORD pid(const Controller& c,std::size_t n){const auto* d=c.row(n);return d?d->entry.pid:0;}
static std::optional<std::size_t> header(const Controller& c,Group g){for(std::size_t n=0;n<c.lines();++n)if(const auto* l=c.line(n);l&&!l->d&&l->group==static_cast<int>(g))return n;return {};}
int main(){
 // Rules, in order: kernel processes, a visible window, a hosted service, the Windows folder, everything else.
 const auto is=[](DWORD p,const wchar_t* name,const wchar_t* path,bool window,bool service,bool microsoft=false){sections::Facts f;f.pid=p;f.name=name;f.path=path;f.window=window;f.service=service;f.microsoft=microsoft;return sections::classify(f);};
 assert(is(4,L"System",L"",false,false)==Group::System&&is(0,L"Idle",L"",false,false)==Group::System);
 assert(is(88,L"Registry",L"",false,false)==Group::System&&is(88,L"Memory Compression",L"",false,false)==Group::System);
 assert(is(88,L"Registry",L"C:\\Tools\\Registry",false,false)==Group::Background); // a program that only shares the name
 assert(is(89,L"vmmemCmZygote",L"",false,false)==Group::System); // virtual machine memory
 assert(is(90,L"notepad.exe",L"C:\\Windows\\notepad.exe",true,false)==Group::Apps);
 assert(is(91,L"svchost.exe",L"C:\\Windows\\System32\\svchost.exe",true,true)==Group::Apps); // a window wins
 assert(is(92,L"svchost.exe",L"C:\\Windows\\System32\\svchost.exe",false,true)==Group::Services);
 assert(is(93,L"spoolsv.exe",L"C:\\WINDOWS\\System32\\spoolsv.exe",false,false,true)==Group::Windows);
 assert(is(93,L"spoolsv.exe",L"C:\\WINDOWS\\System32\\spoolsv.exe",false,false)==Group::Background);
 assert(is(93,L"spoolsv.exe",L"C:\\WINDOWS\\Temp\\spoolsv.exe",false,false,true)==Group::Background);
 assert(is(94,L"app.exe",L"C:\\WindowsApps\\app.exe",false,false)==Group::Background);
 assert(is(95,L"Restricted",L"",false,false)==Group::Background); // no path: not guessed into Windows
 assert(sections::foldKey({1,L"A.exe",L"C:\\X\\A.EXE"})==sections::foldKey({2,L"a.exe",L"c:\\x\\a.exe"}));

 Hooks hooks;hooks.sample=[](const auto&){return machine();};hooks.confirmClose=[](const auto&){return true;};
 Controller c(hooks);
 const std::set<DWORD> windows{10,20},services{30,31};
 c.group([&](const Display& d){sections::Facts f;f.pid=d.entry.pid;f.name=d.entry.snapshotName;if(d.entry.image.value)f.path=*d.entry.image.value;f.window=windows.count(f.pid)>0;f.service=services.count(f.pid)>0;f.microsoft=f.pid==40;return f;});
 assert(c.refresh());drain(c);
 // Apps (chrome folded with its two helpers, explorer), Background, then Windows, Services and Drivers and system closed.
 assert(c.count()==9&&c.lines()==8);
 assert(header(c,Group::Apps)==0u&&pid(c,1)==20&&pid(c,2)==10&&header(c,Group::Background)==3u&&pid(c,4)==50);
 assert(header(c,Group::Windows)==5u&&header(c,Group::Services)==6u&&header(c,Group::System)==7u);
 const auto* apps=c.line(0);assert(apps->members.size()==4&&apps->memory==470ull*1048576ull&&apps->open);
 const auto* chrome=c.line(1);assert(chrome->members.size()==3&&chrome->memory==350ull*1048576ull&&!chrome->open&&chrome->depth==0);
 assert(!c.line(6)->open&&c.line(6)->members.size()==2&&c.cell(0,0).empty()&&c.row(1)->entry.snapshotName==L"chrome.exe");
 // Opening the fold lists the helpers under it; plain process lines do not toggle.
 assert(!c.toggle(2)&&c.toggle(1)&&c.lines()==10&&c.line(2)->depth==1&&c.line(3)->depth==1&&pid(c,2)==21&&pid(c,3)==22&&pid(c,4)==10);
 // Opening Services shows the two svchost processes as one program.
 const auto svc=*header(c,Group::Services);assert(c.toggle(svc)&&c.lines()==11&&pid(c,svc+1)==30&&c.line(svc+1)->members.size()==2);
 assert(c.toggle(svc)&&c.lines()==10);
 // A section header can hold the selection; it clears the process selection.
 c.select(4);assert(c.selected()&&c.selected()->pid==10&&c.selectedRow()==4u);
 c.select(0);assert(!c.selected()&&c.selectedRow()==0u);
 c.select(1);assert(c.selected()&&c.selected()->pid==20);
 // Memory, largest first: chrome's 350 MB leads explorer's 120 MB inside Apps; the sections keep their order.
 c.sort(Sort::Memory);c.sort(Sort::Memory);assert(header(c,Group::Apps)==0u&&pid(c,1)==20&&pid(c,4)==10&&header(c,Group::Background)==5u);
 c.sort(Sort::Memory);assert(pid(c,1)==10&&pid(c,2)==20);
 c.sort(Sort::Name);
 // A search opens every section and fold so each match shows.
 c.filter(L"svchost");assert(c.count()==2&&c.lines()==3&&header(c,Group::Services)==0u&&pid(c,1)==30&&c.line(2)->depth==1);
 c.filter(L"updater");assert(c.count()==1&&c.lines()==2&&pid(c,1)==50);
 c.filter(L"");assert(c.lines()==10);
 // Ranked views and Needs attention stay flat.
 c.view([](const Display& d){return static_cast<double>(d.entry.pid);});assert(c.lines()==c.count()&&!c.line(0)&&pid(c,0)==50);
 c.view(nullptr);assert(c.lines()==10&&header(c,Group::Apps)==0u);
 std::cout<<"PASS WayMon sections: rules, apps with their helpers, folds with sums, open/close, header selection, sort inside sections, search opens all, ranked views flat\n";
}
