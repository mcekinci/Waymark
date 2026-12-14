#pragma once
#include "native_layout.hpp"
#include <array>
#include <cstdint>
#include <cwchar>

namespace home {
struct Tool {const wchar_t* name;const wchar_t* about;const wchar_t* x64;const wchar_t* x86;int icon;unsigned command;const wchar_t* args=nullptr;};
// Start here (WayFile, WayDisk, Windows Recovery); System maintenance (WayStart, WayClean, WayRemove, WayPrivacy); Diagnostics (WDIAG, Drive Health,
// WaySense, WayMon); Troubleshoot and repair (WayFix, WayLate, WayBSOD, WayNet, Waymark PE); Workspace (All tools, WayLog, Preferences).
inline constexpr std::array<int,19> cardOrder={0,10,6,1,2,3,15,4,11,14,17,5,16,13,12,18,7,8,9};
inline constexpr std::array<int,4> groupCounts={4,4,5,3};
// Tools that carry a "New" chip on their Home row for one release: Waymark PE (the PE Builder, 0.9.8.5).
inline constexpr std::array<int,1> newTools={18};
inline constexpr unsigned Catalog=0xffff;
inline constexpr const wchar_t* arm64ToolPath(int index){
 switch(index){
 case 0:return L"..\\..\\Files\\ARM64\\WaymarkFileManager.exe";
 case 1:return L"WaymarkWayStart.exe";
 case 2:return L"..\\..\\Support\\ARM64\\WaymarkWayClean.exe";
 case 5:return L"..\\..\\Support\\ARM64\\WaymarkWayFix.exe";
 case 7:return L"";
 case 8:case 9:return L"..\\..\\Workspace\\ARM64\\WaymarkJob.exe";
 case 10:case 11:return L"..\\..\\Support\\ARM64\\WaymarkDiskImageClone.exe";
 case 17:return L"Processes\\WaymarkProcesses.exe"; // the same path as its All tools entry
 default:return nullptr;
 }
}
inline constexpr std::array<Tool,19> tools={{
 {L"WayFile",L"Copy and compare files.",L"..\\..\\Files\\X64\\WaymarkFileManager.exe",L"..\\..\\Files\\X86\\WaymarkFileManager.exe",102,0},
 {L"WayStart",L"Review programs and services that start with Windows.",L"WaymarkWayStart.exe",L"WaymarkWayStart.exe",113,0},
 {L"WayClean",L"Review temporary files before cleaning.",L"..\\..\\Support\\X64\\WaymarkWayClean.exe",L"..\\..\\Support\\X86\\WaymarkWayClean.exe",115,0},
 {L"WayRemove",L"Uninstall programs and review leftover files and settings.",L"..\\..\\Support\\X64\\WaymarkWayRemove.exe",L"..\\..\\Support\\X86\\WaymarkWayRemove.exe",118,0},
 {L"WDIAG",L"Test CPU, memory, disks and heat.",L"WaymarkWdiag.exe",L"WaymarkWdiag.exe",110,0},
 {L"WayFix",L"Review and apply Windows repairs with undo.",L"..\\..\\Support\\X64\\WaymarkWayFix.exe",L"..\\..\\Support\\X86\\WaymarkWayFix.exe",122,0},
 {L"Windows Recovery",L"Repair unbootable Windows.",L"..\\..\\Support\\X64\\WaymarkWindowsRecovery.exe",L"..\\..\\Support\\X86\\WaymarkWindowsRecovery.exe",108,0},
 {L"All tools",L"Find every workspace tool and Windows shortcut.",L"",L"",116,Catalog},
 {L"WayLog",L"See what Windows recorded: crashes, disk and driver errors.",L"..\\..\\Workspace\\X64\\WaymarkJob.exe",L"..\\..\\Workspace\\X86\\WaymarkJob.exe",123,0,L"--page log"},
 {L"Preferences",L"Review workspace and tool settings.",L"..\\..\\Workspace\\X64\\WaymarkJob.exe",L"..\\..\\Workspace\\X86\\WaymarkJob.exe",112,0,L"--page preferences"},
 {L"WayDisk",L"Image, restore and clone disks.",L"..\\..\\Support\\X64\\WaymarkDiskImageClone.exe",L"..\\..\\Support\\X86\\WaymarkDiskImageClone.exe",107,0},
 {L"Drive Health",L"Check SMART health, temperature and errors on every drive.",L"..\\..\\Support\\X64\\WaymarkDiskImageClone.exe",L"..\\..\\Support\\X86\\WaymarkDiskImageClone.exe",124,0,L"--drive-health"},
 {L"WayNet",L"Fix network adapters with drivers from Windows or Waymark.",L"..\\..\\Support\\X64\\WaymarkNetworkRescue.exe",L"..\\..\\Support\\X86\\WaymarkNetworkRescue.exe",106,0},
 {L"WayBSOD",L"See why this PC blue-screened, which driver it points at and what to try.",L"..\\..\\Support\\X64\\WaymarkWayBSOD.exe",L"..\\..\\Support\\X86\\WaymarkWayBSOD.exe",111,0},
 {L"WaySense",L"Watch temperatures, clocks, load, power and battery wear live.",L"..\\..\\Support\\X64\\WaymarkWaySense.exe",L"..\\..\\Support\\X86\\WaymarkWaySense.exe",132,0},
 {L"WayPrivacy",L"Turn off ads and suggestions in Windows.",L"..\\..\\Support\\X64\\WaymarkWayPrivacy.exe",L"..\\..\\Support\\X86\\WaymarkWayPrivacy.exe",135,0},
 {L"WayLate",L"Find the driver behind dropouts, lag and micro-freezes.",L"..\\..\\Support\\X64\\WaymarkWayLate.exe",L"..\\..\\Support\\X86\\WaymarkWayLate.exe",136,0},
 {L"WayMon",L"See what slows this PC: processes, services, handles and network.",L"Processes\\WaymarkProcesses.exe",L"Processes\\WaymarkProcesses.exe",114,0},
 // The PE Builder is x64 only: no 32-bit path, so the tile says why on 32-bit Windows.
 {L"Waymark PE",L"Make a Waymark recovery USB stick or ISO from this PC's own Windows.",L"..\\..\\Support\\X64\\WaymarkPEBuilder.exe",nullptr,121,0}
}};
// Leave the retired button IDs unused so a stale notification cannot run another tool.
inline constexpr int controlId(int index){return 100+index+(index>=13?2:0);}
inline int action(int id){
 if(id<100||id>controlId(int(tools.size())-1)||id==113||id==114)return -1;
 return id-100-(id>=115?2:0);
}
// Direct links on the Start here cards. WayDisk takes "--mode <name>"; Windows Recovery opens its other pages by argument.
struct Link {int tool;const wchar_t* label;wchar_t glyph;const wchar_t* args;const wchar_t* x64=nullptr;const wchar_t* x86=nullptr;};
inline constexpr unsigned FirstLink=160;
// WayFile's links open its Profile backup (customer data) and Home's own Map Network Drive.
inline constexpr std::array<Link,8> links={{
 {0,L"Profile backup",0xE77B,L"--profile-backup"},
 {0,L"Map network drive",0xE8CE,L"--network-drives",L"WaymarkHome.exe",L"WaymarkHome.exe"},
 {10,L"Capture",0xE722,L"--mode capture"},{10,L"Restore",0xE777,L"--mode restore"},{10,L"Verify",0xE9D5,L"--mode verify"},{10,L"Clone",0xE8C8,L"--mode clone"},
 {6,L"Account Recovery",0xE8D7,L"--account-recovery"},{6,L"Registry Viewer",0xE8F1,L"--registry-viewer"}
}};
inline int link(int id){return id>=int(FirstLink)&&id<int(FirstLink)+int(links.size())?id-int(FirstLink):-1;}
inline int linkWidth(const wchar_t* label,bool glyph){return glyph?40+8*int(wcslen(label)):26+7*int(wcslen(label));} // a generous estimate of the label at 9 pt (plus its glyph), so nothing is cut
struct Wheel {int remainder=0;int distance(int delta,unsigned lines,int page){if(!lines){remainder=0;return 0;}const int scale=lines==~0u?std::max(1,page):int(std::min(lines,100u))*18;const auto units=int64_t(remainder)+int64_t(delta)*scale;remainder=int(units%120);return int(units/120);}};
// strip: the This PC figures; recent: the bench log card (h 0 when hidden); cards: the three Start here cards (body.tiles holds
// the open button inside each); links: the direct links under a card's hairline; the other fifteen tools are 56 DIP rows.
struct Layout {layout::Box strip,notice,findings,recent;layout::Tiles body;std::array<layout::Box,groupCounts.size()+1> groups;std::array<layout::Box,3> cards;std::array<layout::Box,links.size()> links;bool linkGlyphs=false;};
inline constexpr int TileHeight=100,RowHeight=60,MaxRowHeight=88,LinkHeight=28;
inline Layout geometry(int width,bool notice=false,int recentRows=0,int viewHeight=0,int noticeHeight=44,int findingsHeight=0){
 Layout result;constexpr int gap=14,rowGap=8;
 result.strip={24,76,width-48,80};
 int y=result.strip.y+result.strip.h+14;
 result.notice={24,y,width-48,noticeHeight};if(notice)y+=noticeHeight+12;
 result.findings={24,y,width-48,findingsHeight};if(findingsHeight>0)y+=findingsHeight+14;
 result.recent={24,y,width-48,recentRows>0?44+recentRows*28:0};if(recentRows>0)y+=result.recent.h+14;
 result.groups[0]={28,y,width-56,24};result.body.labels.push_back(y);result.body.tiles.resize(tools.size());
 const bool stacked=width<760,wide=width>=1000;
 const int cell=(width-48-2*gap)/3,cardWidth=stacked?width-48:cell;
 // Link buttons flow left to right under the card's hairline and wrap inside it; side-by-side cards share the tallest card's height.
 // Glyphs show only when every card's links fit one line with them, so all cards look alike.
 bool& glyphs=result.linkGlyphs;glyphs=true;for(size_t card=0;card<3;++card){int x=-8;for(const auto& l:links)if(l.tool==cardOrder[card])x+=linkWidth(l.label,true)+8;if(x>cardWidth-32)glyphs=false;}
 std::array<int,3> lines{};
 for(size_t card=0;card<3;++card){int x=0,n=0;for(const auto& l:links)if(l.tool==cardOrder[card]){const int w=linkWidth(l.label,glyphs);if(!n)n=1;else if(x+w>cardWidth-32){++n;x=0;}x+=w+8;}lines[card]=n;}
 const auto area=[&](size_t card){const int n=stacked?lines[card]:std::max({lines[0],lines[1],lines[2]});return n?12+n*(LinkHeight+4):0;};
 int top=y+32;
 for(size_t card=0;card<3;++card){
  const int index=cardOrder[card],x=stacked?24:24+int(card)*(cell+gap),h=TileHeight+area(card);
  result.cards[card]={x,top,cardWidth,h};
  const bool hasLinks=lines[card]>0;
  result.body.tiles[size_t(index)]={x+3,top+3,cardWidth-6,(hasLinks?TileHeight:h)-6};
  int lx=0,line=0;for(size_t i=0;i<links.size();++i)if(links[i].tool==index){const int w=linkWidth(links[i].label,glyphs);if(lx&&lx+w>cardWidth-32){++line;lx=0;}
   result.links[i]={x+16+lx,top+TileHeight+8+line*(LinkHeight+4),w,LinkHeight};lx+=w+8;}
  if(stacked)top+=h+gap;
 }
 const auto& last=result.cards[2];
 const int lowerTop=last.y+last.h+24;
 const int half=(width-48-gap)/2;
 // Wide: the first three groups sit side by side and Workspace is one row of three under them.
 const auto lower=[&](int rowHeight){
  result.body.labels.resize(1);size_t position=3;int bottom=0,groupTop=lowerTop,rowTop=lowerTop;
  for(size_t group=0;group<groupCounts.size();++group){
   if(wide&&group%3==0&&group)rowTop=bottom+20;
   const int left=24+int(group%3)*(cell+gap),label=wide?rowTop:groupTop;const bool across=wide&&group==3;
   result.body.labels.push_back(label);result.groups[group+1]={wide?left+4:28,label,wide?cell-8:width-56,24};
   for(int i=0;i<groupCounts[group];++i,++position){
    const layout::Box box=across?layout::Box{24+i*(cell+gap),label+32,cell,rowHeight}:wide?layout::Box{left,label+32+i*(rowHeight+rowGap),cell,rowHeight}:layout::Box{24+(i%2)*(half+gap),label+32+(i/2)*(rowHeight+rowGap),half,rowHeight};
    result.body.tiles[size_t(cardOrder[position])]=box;bottom=std::max(bottom,box.y+box.h);
   }
   groupTop=bottom+20;
  }
  return bottom;
 };
 int bottom=lower(RowHeight);
 // A window taller than the page grows the wide rows (up to MaxRowHeight) so the tiles spread evenly instead of leaving space below.
 if(wide&&viewHeight>bottom+24){const int rows=std::max({groupCounts[0],groupCounts[1],groupCounts[2]})+1;bottom=lower(std::min(MaxRowHeight,RowHeight+(viewHeight-bottom-24)/rows));}
 result.body.footer=bottom+20;result.body.height=bottom+24;
 return result;
}
}
