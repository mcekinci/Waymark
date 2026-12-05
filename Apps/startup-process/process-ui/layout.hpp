#pragma once
#include <array>
#include <algorithm>
namespace processes_ui {
enum Control {Heading,Subtitle,SearchLabel,Filter,RateLabel,RateCombo,Refresh,ShowExited,Entries,PaneLabel,PaneCombo,Reveal,Copy,End,EndTree,Reset,ClearHistory,FindScope,FindRun,Details,Chart,Status,Close,Cancel,Summary,Selected,Notice,
 TabAll,TabCpu,TabMemory,TabDisk,TabNetwork,TabGpu,OpenFolder,Properties,SaveReport,AttentionCard,ViewTitle,ViewHint,ShowPath,ShowAttention,MeasureLatency,ControlCount};
struct Box {int x=0,y=0,w=0,h=0;bool shown=false;};
using Layout=std::array<Box,ControlCount>;
// Compact house layout in DIPs: one toolbar row, the gauge strip, the list card (attention line, active view, list settings,
// rows) and the selected-process rail (identity, history graphs, detail view), right of the list when wide and under it when narrow.
struct Surface {Layout boxes;Box listCard,railCard;int bar=0;bool header=false,wide=false;};
inline constexpr Control resourceCards[]={TabAll,TabCpu,TabMemory,TabDisk,TabGpu,TabNetwork,AttentionCard};
inline Surface surface(int w,int h){Surface s;auto& g=s.boxes;const int pad=16,gap=8,row=30;
 const auto at=[&](Control id,int x,int top,int cw,int ch){g[id]={x,top,std::max(1,cw),std::max(1,ch),true};};
 s.wide=w>=900;s.header=h>=560;
 const int filterX=s.wide?160:52;if(s.wide)at(Heading,52,10,100,row);
 at(Refresh,w-pad-84,10,84,row);at(FindRun,g[Refresh].x-gap-90,10,90,row);at(FindScope,g[FindRun].x-gap-116,10,116,row);at(Filter,filterX,10,g[FindScope].x-gap-filterX,row);
 // All processes leads the card row at a fixed width; the six resource and attention cards share the rest.
 const int cardHeight=h>=560?50:40,allWidth=w>=900?120:88,cardWidth=(w-2*pad-allWidth-6*gap)/6;
 int cx=pad;for(auto id:resourceCards){const int cw=id==TabAll?allWidth:cardWidth;at(id,cx,48,id==AttentionCard?w-pad-cx:cw,cardHeight);cx+=cw+gap;}
 const int y=48+cardHeight+10;
 s.bar=h-52;const int buttons=h-42,bottom=s.bar-10;
 at(End,pad,buttons,120,32);at(EndTree,pad+128,buttons,104,32);int next=pad+240;
 if(s.wide){at(OpenFolder,next,buttons,112,32);at(Properties,next+120,buttons,100,32);next+=228;}
 at(SaveReport,next,buttons,112,32);next+=124;
 at(Close,w-pad-90,buttons,90,32);at(Cancel,g[Close].x-gap-90,buttons,90,32);if(g[Cancel].x-12-next>=90)at(Status,next,buttons+2,g[Cancel].x-12-next,28);
 const int rail=s.wide?std::min(380,std::max(350,w*30/100)):0;
 s.listCard={pad,y,s.wide?w-2*pad-rail-10:w-2*pad,s.wide?bottom-y:std::max(124,(bottom-y-10)*56/100),true};
 const int left=s.listCard.x+8,right=s.listCard.x+s.listCard.w-8;int top=y+8;
 const bool shortWindow=h<500;const int noticeHeight=shortWindow?22:28,viewHeight=shortWindow?24:30;
 at(Notice,left,top,right-left-192,noticeHeight);
 at(ShowAttention,right-184,top,64,noticeHeight);
 at(MeasureLatency,right-108,top+3,108,noticeHeight-3);top+=noticeHeight+4;
 at(ViewTitle,left+8,top,110,viewHeight);
 const int pathWidth=136;
 at(ViewHint,left+122,top,right-pathWidth-130-left,viewHeight);at(ShowPath,right-pathWidth,top,pathWidth,viewHeight);top+=viewHeight+4;
 const int settings=shortWindow?26:row;
 at(ShowExited,left+8,top,136,settings);at(RateCombo,left+152,top,104,settings);
 at(ClearHistory,right-104,top,104,settings);at(Reset,g[ClearHistory].x-gap-116,top,116,settings);top+=settings+6;
 at(Entries,left,top,right-left,s.listCard.y+s.listCard.h-8-top);
 s.railCard=s.wide?Box{w-pad-rail,y,rail,bottom-y,true}:Box{pad,s.listCard.y+s.listCard.h+10,w-2*pad,bottom-(s.listCard.y+s.listCard.h+10),true};
 const int rl=s.railCard.x+10,rr=s.railCard.x+s.railCard.w-10,rb=s.railCard.y+s.railCard.h-10;int ty=s.railCard.y+10;
 if(s.wide||s.header){at(Selected,rl,ty,rr-rl,46);ty+=52;}
 const int avail=std::max(2,rb-ty),view=38;int details=std::max(1,avail-view);
 if(s.wide){const int share=std::max(110,(avail-view)*42/100),chart=avail-view-share-gap;if(chart>=120){at(Chart,rl,ty,rr-rl,chart);ty+=chart+gap;details=share;}}
 else if(avail-view-80-gap>=28){at(Chart,rl,ty,rr-rl,80);ty+=80+gap;details=avail-view-80-gap;}
 at(PaneCombo,rl,ty,130,row);at(Reveal,rl+138,ty,84,row);at(Copy,rl+230,ty,100,row);
 at(Details,rl,ty+view,rr-rl,details);return s;
}
inline Layout geometry(int w,int h){return surface(w,h).boxes;}
}
