#pragma once
// Registry Viewer's first window: the Windows installations on the connected disks, kept up to date as disks connect.
// Read-only. Include after hive_chooser.hpp.
#include "hive_chooser.hpp"
#include <dbt.h>
namespace registry_start {
enum : int {List=40,Open=41,Other=42};
struct State {
 HWND title=nullptr,intro=nullptr,list=nullptr,empty=nullptr,open=nullptr,other=nullptr;
 std::vector<hive_chooser::Found> found;
 hive_chooser::Found picked;
 bool accepted=false;
};
inline void fill(State& s){
 const int at=int(SendMessageW(s.list,LB_GETCURSEL,0,0));
 const std::wstring keep=at>=0&&size_t(at)<s.found.size()?s.found[size_t(at)].windows:L"";
 s.found=hive_chooser::find(L"SOFTWARE");SendMessageW(s.list,LB_RESETCONTENT,0,0);
 int select=s.found.empty()?-1:0;
 for(size_t i=0;i<s.found.size();++i){
  SendMessageW(s.list,LB_ADDSTRING,0,LPARAM(s.found[i].label.c_str()));
  if(!_wcsicmp(s.found[i].windows.c_str(),keep.c_str()))select=int(i);}
 SendMessageW(s.list,LB_SETCURSEL,WPARAM(select),0);
 ShowWindow(s.list,s.found.empty()?SW_HIDE:SW_SHOWNA);ShowWindow(s.empty,s.found.empty()?SW_SHOWNA:SW_HIDE);
 EnableWindow(s.open,select>=0);}
inline void layout(HWND w,State& s){
 RECT r{};GetClientRect(w,&r);const int width=MulDiv(r.right,96,int(ui::dpi)),height=MulDiv(r.bottom,96,int(ui::dpi)),actions=height-52;
 ui::clearCards(w);
 ui::place(ui::brandControl,24,16,40,40);ui::place(s.title,80,12,width-104,34);ui::place(s.intro,80,48,width-104,22);
 ui::card(w,24,88,width-48,(std::max)(60,actions-88-28));
 ui::place(s.list,36,100,width-72,(std::max)(36,actions-88-52));ui::place(s.empty,44,108,width-88,(std::max)(30,actions-88-68));
 const int openWidth=MulDiv(ui::fitButton(s.open),96,int(ui::dpi))+24;
 ui::place(s.open,24,actions,openWidth,36);ui::place(s.other,24+openWidth+12,actions,180,36);
 ui::actionBar(w,actions-12);ui::laidOut(w);}
inline LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){
 auto s=reinterpret_cast<State*>(GetWindowLongPtrW(w,GWLP_USERDATA));
 if(m==WM_NCCREATE){s=static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams);SetWindowLongPtrW(w,GWLP_USERDATA,LONG_PTR(s));}
 if(LRESULT painted=0;ui::paintSurface(w,m,painted))return painted;
 switch(m){
 case WM_CREATE:
  ui::init(w);ui::brand(w,130);ui::surface(w);
  s->title=ui::canvasText(w,L"Registry Viewer",1,ui::title);
  s->intro=ui::canvasText(w,L"Choose the Windows whose registry to inspect. Opening it changes nothing.",2);ui::secondary(s->intro);
  s->list=CreateWindowExW(0,L"LISTBOX",L"Windows installations",WS_CHILD|WS_TABSTOP|WS_VSCROLL|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,0,0,1,1,w,reinterpret_cast<HMENU>(INT_PTR(List)),GetModuleHandleW(nullptr),nullptr);
  SendMessageW(s->list,WM_SETFONT,WPARAM(ui::body),FALSE);ui::modern(s->list);
  s->empty=ui::text(w,L"No other Windows is on the connected disks.\r\n\r\nConnect its disk and it appears here. For a mounted image, choose Another location.",3);ui::secondary(s->empty);
  s->open=ui::button(w,L"Open registry",Open,true);s->other=ui::button(w,L"Another location...",Other);
  fill(*s);return 0;
 case WM_SIZE:if(s&&s->other)layout(w,*s);return 0;
 case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(b)->ptMinTrackSize={ui::d(560),ui::d(360)};return 0;
 case WM_DPICHANGED:ui::changeDpi(w,a,b);SendMessageW(s->list,WM_SETFONT,WPARAM(ui::body),TRUE);layout(w,*s);return 0;
 case WM_DEVICECHANGE:if(a==DBT_DEVICEARRIVAL||a==DBT_DEVICEREMOVECOMPLETE)SetTimer(w,1,1500,nullptr);return TRUE;
 case WM_TIMER:KillTimer(w,1);fill(*s);return 0;
 case WM_CTLCOLORSTATIC:case WM_CTLCOLORLISTBOX:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
 case WM_DRAWITEM:if(ui::drawButton(b))return TRUE;break;
 case WM_COMMAND:{
  const int id=LOWORD(a),code=HIWORD(a),at=int(SendMessageW(s->list,LB_GETCURSEL,0,0));
  if(id==List&&code==LBN_SELCHANGE)EnableWindow(s->open,at>=0);
  if(((id==List&&code==LBN_DBLCLK)||(id==Open&&code==BN_CLICKED))&&at>=0&&size_t(at)<s->found.size()){s->picked=s->found[size_t(at)];s->accepted=true;DestroyWindow(w);}
  else if(id==Other&&code==BN_CLICKED&&hive_chooser::pickWindows(w,L"SOFTWARE",s->picked)){s->accepted=true;DestroyWindow(w);}
  else if(id==IDCANCEL)DestroyWindow(w);
  return 0;}
 case WM_CLOSE:DestroyWindow(w);return 0;
 }
 return DefWindowProcW(w,m,a,b);}
// One Windows found opens as it is, as before. Otherwise this window waits for a choice; false: it was closed.
inline bool choose(std::wstring& path,std::wstring& windows){
 const auto found=hive_chooser::find(L"SOFTWARE");
 if(found.size()==1){path=found[0].hive;windows=found[0].windows;return true;}
 WNDCLASSW c{};c.lpfnWndProc=proc;c.hInstance=GetModuleHandleW(nullptr);c.hCursor=LoadCursorW(nullptr,IDC_ARROW);
 c.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);c.lpszClassName=L"WaymarkRegistryStart";RegisterClassW(&c);
 State state;
 HWND w=CreateWindowExW(0,c.lpszClassName,L"Waymark - Registry Viewer",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,700,420,nullptr,nullptr,c.hInstance,&state);
 if(!w)return hive_chooser::choose(nullptr,L"Choose the Windows registry to inspect",L"SOFTWARE",path,&windows);
 ui::initialSize(w,700,420);layout(w,state);ShowWindow(w,SW_SHOWNORMAL);
 MSG m{};
 while(IsWindow(w)&&GetMessageW(&m,nullptr,0,0)>0){
  if(m.message==WM_KEYDOWN&&m.wParam==VK_F5){fill(state);continue;}
  if(!IsDialogMessageW(w,&m)){TranslateMessage(&m);DispatchMessageW(&m);}}
 if(!state.accepted)return false;
 path=state.picked.hive;windows=state.picked.windows;return true;}
}
