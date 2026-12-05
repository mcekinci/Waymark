#include "layout.hpp"
#include <cstdio>
int main(){using namespace startup_ui;unsigned failures=0;
 for(int w:{640,800,1000})for(int h:{560,720})for(bool busy:{false,true})for(int mode:{0,1,2}){
  const auto g=geometry(w,h,busy,mode);if(!g[Banner].shown||!g[Entries].shown||g[Close].shown||g[Entries].h<60||!g[busy?Progress:Details].shown||g[busy?Details:Progress].shown)++failures;
  if(!busy&&g[Details].h!=48)++failures;
  if((w>=800)!=(g[Filter].y<g[Card].y)||(w>=800&&(g[Entries].y!=g[Card].y+12||g[Filter].w<160)))++failures; // filter moves onto the tab row once it fits
  if(mode==0&&(!g[Add].shown||!g[Toggle].shown||!g[Delete].shown||g[Undo].shown))++failures;
  if(mode==1&&(g[Add].shown||g[Toggle].shown||g[Delete].shown||g[Undo].shown))++failures;
  if(mode==2&&(g[Add].shown||g[Delete].shown||!g[Undo].shown||!g[Toggle].shown))++failures;
  const auto& card=g[Card];for(const auto id:{Filter,Entries,Details,Progress})if(g[id].shown&&!(id==Filter&&g[id].y<card.y)&&(g[id].x<card.x||g[id].y<card.y||g[id].x+g[id].w>card.x+card.w||g[id].y+g[id].h>card.y+card.h))++failures;
  for(std::size_t i=0;i<g.size();++i)if(g[i].shown&&i!=Card){const auto a=g[i];if(a.x<0||a.y<0||a.w<1||a.h<1||a.x+a.w>w||a.y+a.h>h)++failures;
   for(std::size_t j=0;j<i;++j)if(g[j].shown&&j!=Card){const auto b=g[j];if(a.x<b.x+b.w&&a.x+a.w>b.x&&a.y<b.y+b.h&&a.y+a.h>b.y)++failures;}}
 }
 std::printf("%s layout (%u failures)\n",failures?"FAIL":"PASS",failures);return failures?1:0;
}
