#define wWinMain UnusedHomeEntry
#include "../src/waymark_home.cpp"
#undef wWinMain
#include <map>
#include <iostream>
namespace {
std::map<HWND,int> paints;
bool insideScroll=false;int intermediatePaints=0,copyingMoves=0;
LRESULT CALLBACK countPaint(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR){if(m==WM_PAINT){++paints[w];if(insideScroll)++intermediatePaints;}if(m==WM_WINDOWPOSCHANGING&&insideScroll){const auto pos=reinterpret_cast<WINDOWPOS*>(b);if(!(pos->flags&SWP_NOREDRAW)||!(pos->flags&SWP_NOCOPYBITS))++copyingMoves;}return DefSubclassProc(w,m,a,b);}
BOOL CALLBACK watch(HWND w,LPARAM){SetWindowSubclass(w,countPaint,77,0);return TRUE;}
}
int wmain(){
 preview=true;ui::awareness();INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&controls);
 WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"Waymark.ScrollFixture";cls.lpfnWndProc=proc;RegisterClassW(&cls);
 HWND window=CreateWindowExW(WS_EX_COMPOSITED,cls.lpszClassName,L"Waymark scroll regression fixture",WS_OVERLAPPEDWINDOW|WS_VSCROLL|WS_CLIPCHILDREN,20,20,700,520,nullptr,nullptr,cls.hInstance,nullptr);if(!window)return 2;
 EnumChildWindows(window,watch,0);SetWindowSubclass(window,countPaint,77,0);ShowWindow(window,SW_SHOWNOACTIVATE);RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
 int worst=0,total=0,moved=0;const auto begin=GetTickCount64();
 for(int i=0;i<20;++i){paints.clear();const int previous=scrollPosition;RECT before{},after{};GetWindowRect(buttons[0],&before);insideScroll=true;SendMessageW(window,WM_VSCROLL,i<10?SB_LINEDOWN:SB_LINEUP,0);insideScroll=false;GetWindowRect(buttons[0],&after);if(scrollPosition!=previous&&before.top!=after.top)++moved;RedrawWindow(window,nullptr,nullptr,RDW_ALLCHILDREN|RDW_UPDATENOW);for(const auto& entry:paints){worst=std::max(worst,entry.second);total+=entry.second;}}
 const auto elapsed=GetTickCount64()-begin;DestroyWindow(window);
 std::cout<<"Scroll paints: maximum per control per step="<<worst<<", intermediate paints="<<intermediatePaints<<", copying moves="<<copyingMoves<<", moved steps="<<moved<<", total="<<total<<", 20 steps in "<<elapsed<<" ms\n";
 bool rounding=true;for(UINT test:{96u,120u,144u,168u,192u}){ui::dpi=test;for(int y=-20;y<500;++y)for(int from:{0,28,57})for(int to:{3,28,91})rounding=rounding&&ui::scrolled(ui::d(y-from),from,to)==ui::d(y-to);}ui::dpi=96; // a scroll step lands every child where a fresh layout would put it, at every DPI
 if(!rounding){std::cout<<"FAIL: ui::scrolled differs from a fresh layout by a pixel\n";return 1;}
 if(worst>1||intermediatePaints||copyingMoves||moved!=20||scrollPosition!=0){std::cout<<"FAIL: scrolling failed or permits intermediate child-pixel copies or paint\n";return 1;}
 std::cout<<"PASS: each control painted at most once per scroll step; no tools launched\n";return 0;
}
