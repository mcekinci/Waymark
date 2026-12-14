#include "../src/home_model.hpp"
#include "../src/workspace_catalog.hpp"
#include <cassert>
#include <cwchar>
#include <iostream>
#include <filesystem>
int wmain(int argc,wchar_t** argv){
 assert(home::tools.size()==19&&home::action(110)==10&&home::action(111)==11&&home::action(113)==-1&&home::action(114)==-1&&home::action(115)==13&&home::action(119)==17&&home::action(120)==18&&home::action(121)==-1);
 // WayMon (processes) is the last Diagnostics row, after WaySense; it opens the same exe as its All tools entry.
 assert(!wcscmp(home::tools[17].name,L"WayMon")&&!wcscmp(home::tools[17].x64,L"Processes\\WaymarkProcesses.exe")&&!wcscmp(home::tools[17].x86,home::tools[17].x64)&&!wcscmp(home::arm64ToolPath(17),home::tools[17].x64)&&home::tools[17].icon==114&&!home::tools[17].args&&!home::tools[17].command);
 // WayLate (latency checker) is the second Troubleshoot and repair row, after WayFix.
 // WaySense occupies the Sensors tile position; no ARM64 build yet.
 assert(!wcscmp(home::tools[14].name,L"WaySense")&&wcsstr(home::tools[14].x64,L"Support\\X64\\WaymarkWaySense.exe")&&wcsstr(home::tools[14].x86,L"Support\\X86\\WaymarkWaySense.exe")&&home::tools[14].icon==132&&!home::tools[14].args&&!home::arm64ToolPath(14));
 // WayBSOD is in Troubleshoot and repair; no ARM64 build yet.
 assert(!wcscmp(home::tools[13].name,L"WayBSOD")&&wcsstr(home::tools[13].x64,L"Support\\X64\\WaymarkWayBSOD.exe")&&wcsstr(home::tools[13].x86,L"Support\\X86\\WaymarkWayBSOD.exe")&&home::tools[13].icon==111&&!home::tools[13].args&&!home::arm64ToolPath(13));
 assert(!wcscmp(home::tools[16].name,L"WayLate")&&wcsstr(home::tools[16].x64,L"Support\\X64\\WaymarkWayLate.exe")&&wcsstr(home::tools[16].x86,L"Support\\X86\\WaymarkWayLate.exe")&&home::tools[16].icon==136&&!home::tools[16].args&&!home::arm64ToolPath(16));
 // Support Tools is folded into Home (0.9.2): Windows Recovery takes its Start here card, the vendor tools have rows that open through WaymarkSupport.exe.
 assert(!wcscmp(home::tools[6].name,L"Windows Recovery")&&wcsstr(home::tools[6].x64,L"Support\\X64\\WaymarkWindowsRecovery.exe")&&home::tools[6].icon==108&&!home::tools[6].args);
 assert(!wcscmp(home::tools[12].name,L"WayNet")&&wcsstr(home::tools[12].x64,L"WaymarkNetworkRescue.exe")); // display rename of Network Rescue; the exe keeps its name
 assert((home::groupCounts==std::array<int,4>{4,4,5,3})&&(home::newTools==std::array<int,1>{18}));

 for(size_t i=0;i<home::tools.size();++i)for(size_t j=i+1;j<home::tools.size();++j)assert(home::tools[i].icon!=home::tools[j].icon); // every tool has its own logo
 assert(!wcscmp(home::tools[0].name,L"WayFile")&&!wcscmp(home::tools[10].name,L"WayDisk")&&home::tools[10].icon==107);
 assert(!wcscmp(home::tools[10].x64,L"..\\..\\Support\\X64\\WaymarkDiskImageClone.exe"));
 assert(!wcscmp(home::tools[10].x86,L"..\\..\\Support\\X86\\WaymarkDiskImageClone.exe"));
 assert(!wcscmp(home::arm64ToolPath(10),L"..\\..\\Support\\ARM64\\WaymarkDiskImageClone.exe")&&!wcscmp(home::arm64ToolPath(11),home::arm64ToolPath(10)));
 // Drive Health has its own row: WayDisk's program with --drive-health and its own icon.
 assert(!wcscmp(home::tools[11].name,L"Drive Health")&&!wcscmp(home::tools[11].x64,home::tools[10].x64)&&!wcscmp(home::tools[11].args,L"--drive-health")&&home::tools[11].icon==124);
 assert(home::action(500)==-1&&home::action(501)==-1); // the pill toolbar is gone
 for(int i=0;i<int(home::tools.size());++i){
  const auto&t=home::tools[size_t(i)];assert(home::action(home::controlId(i))==i);
  assert(wcscmp(t.name,L"Data Recovery")&&wcscmp(t.name,L"Partition Recovery")&&!wcsstr(t.x64,L"WaymarkSupport.exe")&&(!t.x86||!wcsstr(t.x86,L"WaymarkSupport.exe")));
  assert(t.command!=3147&&!wcsstr(t.name,L"Field Notes"));assert(t.name[0]&&t.about[0]);assert(t.command==home::Catalog||(t.x64[0]&&(!t.x86||t.x86[0])));
  assert(!t.command||t.command==home::Catalog||workspace::find(t.command));
 }
 if(argc==2){const std::filesystem::path root(argv[1]);for(const auto& t:home::tools){if(t.command==home::Catalog)continue;
#ifdef _WIN64
  const auto path=root/t.x64;
#else
  // X64 only (Waymark PE).
  if(!t.x86)continue;
  const auto path=root/t.x86;
#endif
  if(!std::filesystem::is_regular_file(path)){std::wcerr<<L"Missing tool route: "<<path<<L"\n";return 1;}
 }for(const auto& l:home::links){if(!l.x64)continue;
#ifdef _WIN64
  const auto path=root/l.x64;
#else
  const auto path=root/l.x86;
#endif
  if(!std::filesystem::is_regular_file(path)){std::wcerr<<L"Missing card link route: "<<path<<L"\n";return 1;}
 }for(const auto& feature:workspace::features){
#ifdef _WIN64
  const auto relative=feature.x64;
#else
  const auto relative=feature.x86;
#endif
  if(!feature.windows&&relative&&!std::filesystem::is_regular_file(root/relative)){std::wcerr<<L"Missing catalog route: "<<relative<<L"\n";return 1;}
 }std::cout<<"PASS: dashboard and catalog tool routes exist in the preserved runtime; no tool launched\n";}
 assert(home::action(99)==-1&&home::action(121)==-1&&home::action(499)==-1&&home::action(507)==-1);
 assert(!wcscmp(home::tools[3].name,L"WayRemove")&&!wcscmp(home::tools[3].x64,L"..\\..\\Support\\X64\\WaymarkWayRemove.exe")&&!wcscmp(home::tools[3].x86,L"..\\..\\Support\\X86\\WaymarkWayRemove.exe")&&home::tools[3].icon==118&&!home::tools[3].args&&!home::tools[3].command&&!home::arm64ToolPath(3));
 for(unsigned command:{3156u,42816u,3363u}){
  const auto* feature=workspace::find(command);
  assert(feature&&feature->tool==3&&!feature->x64&&!feature->x86&&wcsstr(feature->name,L"WayRemove"));
 }
 // Card links: WayFile's Profile backup and Map network drive, WayDisk's four pages and Windows Recovery's two other pages; WayDisk's names are the ones its --mode accepts.
 assert(home::links.size()==8&&home::link(160)==0&&home::link(167)==7&&home::link(159)==-1&&home::link(168)==-1);
 for(const auto& l:home::links){assert(l.tool==0||l.tool==10||l.tool==6);assert(l.glyph);assert(l.x64?bool(l.x86):bool(l.args));}
 assert(!wcscmp(home::links[0].label,L"Profile backup")&&!home::links[0].x64&&!wcscmp(home::links[0].args,L"--profile-backup")&&!wcscmp(home::links[6].args,L"--account-recovery")&&!wcscmp(home::links[7].args,L"--registry-viewer")&&!wcscmp(home::links[1].x64,L"WaymarkHome.exe")&&!wcscmp(home::links[1].args,L"--network-drives"));
 assert(!wcscmp(home::links[2].args,L"--mode capture")&&!wcscmp(home::links[3].args,L"--mode restore")&&!wcscmp(home::links[4].args,L"--mode verify")&&!wcscmp(home::links[5].args,L"--mode clone"));
 const auto overlaps=[](const layout::Box& a,const layout::Box& b){return !(a.x+a.w<=b.x||b.x+b.w<=a.x||a.y+a.h<=b.y||b.y+b.h<=a.y);};
 const auto inside=[](const layout::Box& a,const layout::Box& b){return a.x>=b.x&&a.y>=b.y&&a.x+a.w<=b.x+b.w&&a.y+a.h<=b.y+b.h;};
 for(int width:{640,680,759,760,900,999,1000,1040,1400})for(int recent:{0,3}){
  const auto g=home::geometry(width,false,recent);assert(g.body.tiles.size()==19&&g.body.labels.size()==5&&g.strip.x==24&&g.strip.x+g.strip.w==width-24&&g.strip.h>=56&&g.strip.y>=64);
  const int bottom=g.strip.y+g.strip.h;
  assert(recent?g.recent.y>=bottom+12&&g.recent.h==44+recent*28&&g.groups[0].y>=g.recent.y+g.recent.h+12:g.recent.h==0&&g.groups[0].y>=bottom+12);
  for(size_t i=0;i<g.body.tiles.size();++i){const auto&a=g.body.tiles[i];assert(a.w>0&&a.h>0&&a.x>=24&&a.x+a.w<=width-24);
   for(size_t j=i+1;j<g.body.tiles.size();++j)assert(!overlaps(a,g.body.tiles[j]));}
  assert(g.body.footer>=g.body.tiles.back().y+g.body.tiles.back().h);
  assert((home::cardOrder==std::array<int,19>{0,10,6,1,2,3,15,4,11,14,17,5,16,13,12,18,7,8,9}));
  // Each Start here card holds its open button; links sit inside the card, below the button, apart from each other.
  for(size_t card=0;card<3;++card){const auto& c=g.cards[card];const auto& tile=g.body.tiles[size_t(home::cardOrder[card])];assert(inside(tile,c));
   for(size_t l=0;l<home::links.size();++l)if(home::links[l].tool==home::cardOrder[card]){const auto& link=g.links[l];assert(inside(link,c)&&link.y>=tile.y+tile.h&&link.x>=c.x+16&&link.x+link.w<=c.x+c.w-16);
    for(size_t m=l+1;m<home::links.size();++m)assert(!overlaps(link,g.links[m]));}}
  const auto& file=g.cards[0];const auto& disk=g.cards[1];const auto& support=g.cards[2];
  assert(file.y==g.groups[0].y+32&&file.w==disk.w&&disk.w==support.w);
  if(width<760)assert(file.x==disk.x&&disk.x==support.x&&disk.y==file.y+file.h+14&&support.y==disk.y+disk.h+14);
  else assert(file.y==disk.y&&disk.y==support.y&&file.h==disk.h&&disk.h==support.h&&disk.x==file.x+file.w+14&&support.x==disk.x+disk.w+14);
  if(width>=1100)assert(g.links[5].y==g.links[2].y&&g.links[1].y==g.links[0].y); // the four WayDisk links fit on one line at the default width
  // The other fifteen tools are rows under their group headings.
  const auto& all=g.body.tiles[7];const auto& events=g.body.tiles[8];const auto& workspace=g.groups[4];
  for(int i:{1,2,3,4,5,7,8,9,11,12,13,14,15,16,17}){const auto& row=g.body.tiles[size_t(i)];assert(row.h==home::RowHeight&&row.y>=support.y+support.h+56);}
  for(int group=1;group<5;++group)assert(g.groups[size_t(group)].y>=support.y+support.h+24);
  assert(all.y==workspace.y+32);
  if(width<1000)assert(all.y==events.y&&all.x<events.x);
  else assert(all.y==events.y&&events.x==g.cards[1].x&&g.body.tiles[9].x==g.cards[2].x); // wide: Workspace is one row of three
  const auto noticed=home::geometry(width,true,recent);for(size_t i=0;i<g.body.tiles.size();++i)assert(noticed.body.tiles[i].y==g.body.tiles[i].y+56);
  {const auto found=home::geometry(width,true,recent,0,44,150);assert(found.findings.y==noticed.notice.y+56&&found.findings.h==150&&(recent==0||found.recent.y==found.findings.y+164));
   for(size_t i=0;i<g.body.tiles.size();++i)assert(found.body.tiles[i].y==noticed.body.tiles[i].y+164);} // the Findings card sits under the notice and pushes the rest down
  assert(g.body.height==g.body.footer+4);
  if(width>=1000){
   // Wide: System maintenance, Diagnostics, Troubleshoot and repair side by side under the cards (four rows each); Workspace starts the next row.
   assert(g.body.tiles[1].x==file.x&&g.body.tiles[4].x==disk.x&&g.body.tiles[12].x==support.x&&all.x==file.x);
   for(int i:{1,2,3,15})assert(g.body.tiles[size_t(i)].x==file.x);for(int i:{4,11,14,17})assert(g.body.tiles[size_t(i)].x==disk.x);for(int i:{5,16,13,12})assert(g.body.tiles[size_t(i)].x==support.x);
   assert(g.body.tiles[3].y<g.body.tiles[15].y&&g.body.tiles[14].y<g.body.tiles[17].y&&g.body.tiles[5].y<g.body.tiles[16].y&&g.body.tiles[13].y<g.body.tiles[12].y&&g.body.tiles[1].y==g.body.tiles[4].y&&g.body.tiles[4].y==g.body.tiles[5].y&&g.body.tiles[15].y==g.body.tiles[12].y);
   assert(workspace.y>=g.body.tiles[13].y+g.body.tiles[13].h+20&&workspace.y>=g.body.tiles[16].y+g.body.tiles[16].h+20);
  }
 }
 for(int width:{1000,1400})for(int view:{600,900,1100,4000}){const auto natural=home::geometry(width,false,0),tall=home::geometry(width,false,0,view);
  const int h=tall.body.tiles[1].h;assert(h>=home::RowHeight&&h<=home::MaxRowHeight);for(size_t i=3;i<home::cardOrder.size();++i)assert(tall.body.tiles[size_t(home::cardOrder[i])].h==h);
  if(view<=natural.body.height)assert(h==home::RowHeight&&tall.body.height==natural.body.height);else assert(tall.body.height<=view&&(h==home::MaxRowHeight||tall.body.height>view-6));}
 {const auto narrow=home::geometry(900,false,0,4000);assert(narrow.body.tiles[1].h==home::RowHeight);} // narrow layouts keep their row height
 home::Wheel wheel;int distance=0;for(int i=0;i<4;++i)distance+=wheel.distance(30,3,500);assert(distance==54);
 assert(wheel.distance(-120,3,500)==-54&&wheel.distance(120,0,500)==0&&wheel.distance(120,~0u,500)==500);
 std::cout<<"PASS: status strip and eighteen dashboard routes (WayLate added) with their own logos (Support Tools folded into Home), workspace commands and nine responsive layouts (with and without recent activity rows) with three Start here cards and their links, four row groups (4/4/4 wide, rows growing with a tall window), and All tools under Workspace\n";
}
