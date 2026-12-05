#include "layout.hpp"
#include <cassert>
#include <iostream>
int main(){using namespace processes_ui;for(int w:{640,720,1000,1400})for(int h:{400,500,680,900}){const auto layout=geometry(w,h);assert(layout[Entries].shown&&layout[Details].shown&&layout[RateCombo].shown&&layout[Close].shown);for(const auto& r:layout)if(r.shown)assert(r.x>=0&&r.y>=0&&r.w>0&&r.h>0&&r.x+r.w<=w&&r.y+r.h<=h);assert(layout[Details].y>=layout[Entries].y+layout[Entries].h||layout[Details].x>=layout[Entries].x+layout[Entries].w);assert(layout[Close].y>=layout[Details].y+layout[Details].h);assert(layout[Filter].w>=180);for(std::size_t a=0;a<layout.size();++a)for(std::size_t b=a+1;b<layout.size();++b){const auto& x=layout[a];const auto& y=layout[b];if(x.shown&&y.shown)assert(x.x+x.w<=y.x||y.x+y.w<=x.x||x.y+x.h<=y.y||y.y+y.h<=x.y);}}
 {const auto wide=geometry(1180,780),small=geometry(760,520);assert(wide[Chart].shown&&wide[Selected].shown&&wide[Notice].shown&&wide[Chart].x>=wide[Entries].x+wide[Entries].w&&wide[Entries].h>=360);assert(!wide[Summary].shown&&wide[TabDisk].shown&&wide[TabNetwork].shown&&wide[TabGpu].x<wide[TabNetwork].x);
 assert(small[TabNetwork].shown&&small[TabNetwork].y<small[Notice].y&&small[TabAll].y<small[Notice].y&&small[Details].y>=small[Entries].y+small[Entries].h);}
 std::cout<<"PASS Processes layouts at640-1400 wide,400-900 high; all controls bounded and nonoverlapping\n";}
