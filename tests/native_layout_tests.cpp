#include "../src/native_layout.hpp"
#include "../src/native_ui.hpp"
#include <cassert>
#include <iostream>
int main(){unsigned n=0;for(auto width:{624,700,860,1100})for(auto height:{430,460,480,520,550,800}){auto g=layout::network(width,height);assert(g.tableHeight>=48);assert(g.detailsY>=g.tableTop+g.tableHeight+12);assert(g.detailsY+28+g.detailHeight<=g.noticeY);assert(g.noticeY+50<=height);assert(g.wrapped?194<=width-184:572<=width-184);assert(g.folderY+36<=g.summaryY);assert(g.summaryY+24<=g.tableTop);n+=8;}for(auto width:{680,900,1040,1400}){auto t=layout::tiles(width,{2,4,1},true);assert(t.tiles.size()==7&&t.labels.size()==3);for(size_t i=0;i<t.tiles.size();++i){auto&a=t.tiles[i];assert(a.x>=24&&a.x+a.w<=width-24);for(size_t j=i+1;j<t.tiles.size();++j){auto&b=t.tiles[j];assert(a.x+a.w<=b.x||b.x+b.w<=a.x||a.y+a.h<=b.y||b.y+b.h<=a.y);}}
 assert((t.tiles[4].y==t.tiles[2].y)==(width>=1000));assert(t.footer>=t.tiles.back().y+t.tiles.back().h&&t.height>=t.footer+36);for(size_t g=0;g<3;++g)assert(g==0||t.labels[g]>t.labels[g-1]);n+=12;}
 std::cout<<"PASS: "<<n<<" layout bounds at compact, normal and enlarged client sizes\n";
 // Shared native helpers: an unchanged place is a no-op, the settings filter, and read-only boxes let Tab leave.
 HWND parent=CreateWindowW(L"STATIC",L"",WS_OVERLAPPED,0,0,400,300,nullptr,nullptr,nullptr,nullptr);ui::init(parent);
 static int moves=0;HWND child=CreateWindowW(L"STATIC",L"",WS_CHILD,0,0,1,1,parent,nullptr,nullptr,nullptr);
 SetWindowSubclass(child,[](HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR)->LRESULT{if(m==WM_WINDOWPOSCHANGING)++moves;return DefSubclassProc(w,m,a,b);},1,0);
 ui::placePx(child,10,20,50,30);assert(moves==1);ui::placePx(child,10,20,50,30);assert(moves==1);ui::place(child,30,40,50,30);const int placed=moves;assert(placed==2);ui::place(child,30,40,50,30);assert(moves==placed);
 RECT r{};GetWindowRect(child,&r);MapWindowPoints(nullptr,parent,reinterpret_cast<POINT*>(&r),2);assert(r.left==ui::d(30)&&r.top==ui::d(40)&&r.right-r.left==ui::d(50));
 assert(!ui::settingsChanged(0,reinterpret_cast<LPARAM>(L"Environment"))&&!ui::settingsChanged(SPI_SETWORKAREA,0)&&ui::settingsChanged(SPI_SETHIGHCONTRAST,0)&&ui::settingsChanged(0,reinterpret_cast<LPARAM>(L"ImmersiveColorSet")));
 HWND box=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_MULTILINE|ES_READONLY|WS_VSCROLL,0,0,200,80,parent,nullptr,nullptr,nullptr);MSG tab{box,WM_KEYDOWN,VK_TAB,0};
 assert(SendMessageW(box,WM_GETDLGCODE,VK_TAB,reinterpret_cast<LPARAM>(&tab))&DLGC_WANTALLKEYS);ui::autoScroll(box);const LRESULT code=SendMessageW(box,WM_GETDLGCODE,VK_TAB,reinterpret_cast<LPARAM>(&tab));assert(!(code&(DLGC_WANTALLKEYS|DLGC_WANTTAB))&&(code&DLGC_HASSETSEL));
 DestroyWindow(parent);std::cout<<"PASS: ui::place skips unchanged rects, settingsChanged filter, read-only box releases Tab\n";}
