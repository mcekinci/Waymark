#pragma once
#include <array>
#include <algorithm>
namespace startup_ui {
// Card is not a window: it is the white panel behind the filter, list and details.
enum Control {Heading,Subtitle,Banner,LocationsTab,SystemTab,AddonsTab,UndoTab,Refresh,Filter,Entries,Details,Progress,Status,Add,Toggle,More,Delete,Undo,Close,Card,ShowWindows,ControlCount};
struct Box {int x=0,y=0,w=0,h=0;bool shown=false;};
using Layout=std::array<Box,ControlCount>;
// Positions in 96-dpi units. mode: 0 startup items (Add, Disable/Enable, More, Delete), 1 add-ons (More), 2 undo history (Recheck, More, Restore). Close is never shown: the window has its own and Esc closes.
inline Layout geometry(int w,int h,bool busy,int mode=0,bool system=false){Layout g;constexpr int pad=24;const int width=std::max(1,w-2*pad);
 const auto at=[&](Control id,int x,int top,int cw,int ch){g[id]={x,top,cw,ch,true};};
 at(Heading,80,12,std::max(1,w-80-pad-104),34);at(Subtitle,80,48,std::max(1,w-80-pad-104),23);at(Refresh,w-pad-96,20,96,36);
 at(Banner,pad,84,width,44);
 constexpr int tabWidths[]={128,96,168,128};int x=pad;for(int i=0;i<4;++i){at(static_cast<Control>(LocationsTab+i),x,136,tabWidths[i],34);x+=tabWidths[i]+6;}
 const int fw=std::min(220,w-pad-570);const bool filterOnTabs=!system&&fw>=160; // the four tabs end at x=562; a narrower window keeps the filter in the card
 const int statusTop=h-36,actionTop=statusTop-8-34,cardTop=182,cardBottom=actionTop-12;
 at(Status,pad,statusTop,width,20);
 const int detailsHeight=busy?84:48; // two lines; the list columns already show name, publisher and command
 const int inner=pad+12,innerWidth=std::max(1,width-24),listTop=filterOnTabs?cardTop+12:cardTop+12+32+8,listBottom=cardBottom-12-(detailsHeight?detailsHeight+8:0);
 at(Card,pad,cardTop,width,std::max(1,cardBottom-cardTop));
 if(filterOnTabs)at(Filter,w-pad-fw,136,fw,34);else at(Filter,inner,cardTop+12,std::min(320,innerWidth),32);
 if(system)at(ShowWindows,inner+g[Filter].w+16,cardTop+12,200,32);
 at(Entries,inner,listTop,innerWidth,std::max(1,listBottom-listTop));
 if(busy)at(Progress,inner,cardBottom-12-detailsHeight,innerWidth,detailsHeight);else if(detailsHeight)at(Details,inner,cardBottom-12-detailsHeight,innerWidth,detailsHeight);
 // Action row, right to left: the primary action, More, then the toggle. Add sits at the left.
 int right=pad+width;const auto back=[&](Control id,int cw){right-=cw;at(id,right,actionTop,cw,34);right-=8;};
 if(mode==0&&!system){back(Delete,96);back(More,88);back(Toggle,104);at(Add,pad,actionTop,112,34);}
 else if(mode==2){back(Undo,104);back(More,88);back(Toggle,104);}
 else back(More,88);
 return g;
}
}
