#pragma once
#include <array>
#include <algorithm>
namespace processes_ui {
enum Control {Heading,Subtitle,SearchLabel,Filter,RateLabel,RateCombo,Refresh,ShowExited,Entries,PaneLabel,PaneCombo,Reveal,Copy,End,EndTree,Reset,ClearHistory,FindScope,FindRun,Details,Chart,Status,Close,Cancel,Summary,Selected,Notice,
 TabAll,TabCpu,TabMemory,TabDisk,TabNetwork,TabGpu,OpenFolder,Properties,SaveReport,AttentionCard,ViewTitle,ViewHint,ShowPath,ShowAttention,MeasureLatency,CrashHistory,StatusLegend,ControlCount};
enum Column {NameColumn,PidColumn,CpuColumn,MemoryColumn,IoColumn,StatusColumn,PublisherColumn,PathColumn,UserColumn,ColumnCount};
inline constexpr int cpuTrendWidth=48,cpuValueWidth=45,cpuGap=5,columnPadding=8;
inline constexpr wchar_t ioWidthSample[]=L"999.9 KB/s";
inline std::array<int,ColumnCount> processColumns(int room,int dpi,int statusWidth,int ioWidth,bool path){
 const auto px=[dpi](int dip){return (dip*dpi+48)/96;};
 std::array<int,ColumnCount> widths{};
 widths[PidColumn]=px(48);
 widths[CpuColumn]=px(cpuTrendWidth)+px(cpuValueWidth)+px(cpuGap)+2*px(columnPadding);
 widths[MemoryColumn]=px(92);
 widths[IoColumn]=std::max(px(88),ioWidth+2*px(columnPadding));
 widths[StatusColumn]=std::max(px(62),statusWidth);
 widths[UserColumn]=room>=px(1250)?px(126):0;
 int remaining=room;for(int width:widths)remaining-=width;
 remaining=std::max(0,remaining);
 widths[NameColumn]=std::min(px(340),remaining*11/20);
 widths[path?PathColumn:PublisherColumn]=remaining-widths[NameColumn];
 return widths;
}
struct Box {int x=0,y=0,w=0,h=0;bool shown=false;};
using Layout=std::array<Box,ControlCount>;
// Compact house layout in DIPs: one toolbar row, the gauge strip, the list card (attention line, active view, list settings,
// rows) and the selected-process rail (identity, history graphs, detail view), right of the list when wide and under it when narrow.
struct Surface {Layout boxes;Box listCard,railCard;int bar=0;bool header=false,wide=false;};
inline constexpr Control resourceCards[]={TabAll,TabCpu,TabMemory,TabDisk,TabGpu,TabNetwork,AttentionCard};
inline Surface surface(int w,int h,int latency=120,int history=98){Surface s;auto& g=s.boxes;const int pad=16,gap=8,row=30;
 const auto at=[&](Control id,int x,int top,int cw,int ch){g[id]={x,top,std::max(1,cw),std::max(1,ch),true};};
 s.wide=w>=900;s.header=h>=560;
 const bool shortWindow=h<500,tight=!s.wide&&h<430;
 const int filterX=s.wide?160:52;if(s.wide)at(Heading,52,10,100,row);
 at(Refresh,w-pad-84,10,84,row);at(FindRun,g[Refresh].x-gap-90,10,90,row);at(FindScope,g[FindRun].x-gap-116,10,116,row);at(Filter,filterX,10,g[FindScope].x-gap-filterX,row);
 // All processes leads the card row at a fixed width; the six resource and attention cards share the rest.
 const int cardHeight=s.header?50:tight?34:40,allWidth=w>=900?120:88,cardWidth=(w-2*pad-allWidth-6*gap)/6;
 int cx=pad;for(auto id:resourceCards){const int cw=id==TabAll?allWidth:cardWidth;at(id,cx,48,id==AttentionCard?w-pad-cx:cw,cardHeight);cx+=cw+gap;}
 const int y=48+cardHeight+(tight?6:10);
 s.bar=h-52;const int buttons=h-42,bottom=s.bar-10;
 at(End,pad,buttons,120,32);at(EndTree,pad+128,buttons,104,32);int next=pad+240;
 if(s.wide){at(OpenFolder,next,buttons,112,32);at(Properties,next+120,buttons,100,32);next+=228;}
 at(SaveReport,next,buttons,112,32);next+=124;
 at(Close,w-pad-90,buttons,90,32);at(Cancel,g[Close].x-gap-90,buttons,90,32);if(g[Cancel].x-12-next>=90)at(Status,next,buttons+2,g[Cancel].x-12-next,28);
 const int rail=s.wide?std::clamp(w/4,240,350):0;
 s.listCard={pad,y,s.wide?w-2*pad-rail-10:w-2*pad,s.wide?bottom-y:tight?bottom-y-66:std::max(124,(bottom-y-10)*56/100),true};
 const int left=s.listCard.x+8,right=s.listCard.x+s.listCard.w-8;int top=y+(tight?6:8);
 const int noticeHeight=shortWindow?22:28,viewHeight=shortWindow?24:30;
 const int links=latency+gap+history;
 const bool inlineLinks=!tight&&right-left>=links+390;
 if(!tight){
  const int end=inlineLinks?right-links-gap:right;
  at(Notice,left,top,end-left-72,noticeHeight);
  at(ShowAttention,end-64,top,64,noticeHeight);
 }
 const int linkX=inlineLinks?right-links:left+8;
 const int linkY=top+(inlineLinks||tight?0:noticeHeight+4);
 at(MeasureLatency,linkX,linkY,latency,inlineLinks?noticeHeight:viewHeight);
 at(CrashHistory,linkX+latency+gap,linkY,history,inlineLinks?noticeHeight:viewHeight);
 if(!tight)top+=noticeHeight+4;
 if(inlineLinks){
  at(ViewTitle,left+8,top,110,viewHeight);
  at(ViewHint,left+122,top,right-256-left,viewHeight);
 }
 at(ShowPath,right-126,top,126,viewHeight);
 top+=viewHeight+(tight?3:4);
 const int settings=shortWindow?28:row;
 at(ShowExited,left+4,top,126,settings);at(RateCombo,left+136,top,96,settings);
 at(ClearHistory,right-106,top,106,settings);
 at(Reset,right-234,top,120,settings);
 top+=settings+(tight?3:6);
 // The Status legend sits under the list when the list keeps room for a few rows; otherwise the list gets the space.
 const int listBottom=s.listCard.y+s.listCard.h-8,legend=listBottom-top>=160?24:0;
 at(Entries,left,top,right-left,listBottom-(legend?legend+4:0)-top);
 at(StatusLegend,left+6,listBottom-legend,right-left-12,legend);s.boxes[StatusLegend].shown=legend>0;
 s.railCard=s.wide?Box{w-pad-rail,y,rail,bottom-y,true}:Box{pad,s.listCard.y+s.listCard.h+10,w-2*pad,bottom-(s.listCard.y+s.listCard.h+10),true};
 const int rl=s.railCard.x+10,rr=s.railCard.x+s.railCard.w-10,rb=s.railCard.y+s.railCard.h-10;int ty=s.railCard.y+10;
 if(s.wide||s.header){at(Selected,rl,ty,rr-rl,46);ty+=52;}
 const int avail=std::max(2,rb-ty),view=tight?32:38;int details=std::max(1,avail-view);
 if(s.wide){const int share=std::max(110,(avail-view)*42/100),chart=avail-view-share-gap;if(chart>=120){at(Chart,rl,ty,rr-rl,chart);ty+=chart+gap;details=share;}}
 else if(avail-view-80-gap>=28){at(Chart,rl,ty,rr-rl,80);ty+=80+gap;details=avail-view-80-gap;}
 const int pane=std::min(130,(rr-rl-2*gap)*40/100);
 const int reveal=std::min(84,(rr-rl-2*gap)*25/100);
 at(PaneCombo,rl,ty,pane,row);at(Reveal,rl+pane+gap,ty,reveal,row);
 at(Copy,rl+pane+reveal+2*gap,ty,std::min(100,rr-rl-pane-reveal-2*gap),row);
 at(Details,rl,ty+view,rr-rl,details);
 s.boxes[Details].shown=details>=22;
 return s;
}
inline Layout geometry(int w,int h){return surface(w,h).boxes;}
}
