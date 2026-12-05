#include "imaging_ui_inert.hpp"
#define IMAGE_UI_START_TEST
#define WAYMARK_READ_ONLY_UI
#include "../src/disk_image_clone.cpp"
#include <map>
#include <iostream>
namespace {
std::map<HWND,int> paints;bool insideScroll=false;int intermediatePaints=0,copyingMoves=0;
LRESULT CALLBACK countPaint(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR){if(m==WM_PAINT){++paints[w];if(insideScroll)++intermediatePaints;}const auto result=DefSubclassProc(w,m,a,b);if(m==WM_WINDOWPOSCHANGING&&insideScroll){const auto p=reinterpret_cast<WINDOWPOS*>(b);if(!(p->flags&SWP_NOREDRAW)||!(p->flags&SWP_NOCOPYBITS))++copyingMoves;}return result;}
BOOL CALLBACK watch(HWND w,LPARAM){SetWindowSubclass(w,countPaint,77,0);return TRUE;}
}
int main(){const auto fixtureRoot=image_ui_inert::prepare();namingFolder=(fixtureRoot/L"Images").wstring();catalogue::testFile()=(fixtureRoot/L"catalogue.bin").wstring();readHardware=+[]{return std::vector<physical::Disk>{};};keepAwake=image_ui_inert::noAwake;readHardware=+[]{return std::vector<physical::Disk>{};};imageFoldersKey=L"Software\\Waymark\\ImagingScrollTests";bench_log::key()=imageFoldersKey;ui::awareness();INITCOMMONCONTROLSEX common{sizeof(common),ICC_PROGRESS_CLASS};InitCommonControlsEx(&common);WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=window;cls.lpszClassName=L"WaymarkImagingScrollPaintFixture";RegisterClassW(&cls);
 HWND host=CreateWindowW(cls.lpszClassName,L"Waymark imaging scroll regression fixture",WS_OVERLAPPEDWINDOW|WS_VSCROLL|WS_CLIPCHILDREN,20,20,900,520,nullptr,nullptr,cls.hInstance,nullptr);if(!host)return 2;
 EnumChildWindows(host,watch,0);SetWindowSubclass(host,countPaint,77,0);ShowWindow(host,SW_SHOWNOACTIVATE);RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
 int worst=0,total=0,moved=0;
 for(UINT scale:{96u,144u}){RECT bounds{20,20,20+MulDiv(900,scale,96),20+MulDiv(520,scale,96)};SendMessageW(host,WM_DPICHANGED,MAKELONG(scale,scale),LPARAM(&bounds));RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
 for(int i=0;i<20;++i){paints.clear();const int previous=imageScroll;RECT before{},after{};GetWindowRect(sourceLabel,&before);insideScroll=true;SendMessageW(host,WM_VSCROLL,i<10?SB_LINEDOWN:SB_LINEUP,0);insideScroll=false;GetWindowRect(sourceLabel,&after);if(imageScroll!=previous&&before.top!=after.top)++moved;RedrawWindow(host,nullptr,nullptr,RDW_ALLCHILDREN|RDW_UPDATENOW);for(const auto& entry:paints){worst=std::max(worst,entry.second);total+=entry.second;}}
 }
 const bool visible=bool(GetWindowLongPtrW(verifyBox,GWL_STYLE)&WS_VISIBLE)&&!(GetWindowLongPtrW(targetCombo,GWL_STYLE)&WS_VISIBLE);DestroyWindow(host);RegDeleteTreeW(HKEY_CURRENT_USER,imageFoldersKey);
 std::cout<<"Imaging scroll: maximum paints per control per step="<<worst<<", intermediate paints="<<intermediatePaints<<", copying moves="<<copyingMoves<<", moved steps="<<moved<<", total paints="<<total<<'\n';
 if(worst>1||intermediatePaints||copyingMoves||moved!=40||imageScroll!=0||!visible){std::cout<<"FAIL imaging scroll permits intermediate paints/copies or changes visibility\n";return 1;}std::cout<<"PASS imaging scroll paints at most once per control per step; 100/150% DPI, mocked inventory, no imaging\n";return 0;}

