// WayPrivacy: Windows ads and suggestions for this account, one switch each, grouped by where they appear. A switch shows
// the planned setting. Each row also shows what Windows currently uses.
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <commctrl.h>
#include <string>
#include <vector>
#include "native_ui.hpp"
#include "home_model.hpp"
#include "wayprivacy_core.hpp"
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"comctl32.lib")
namespace {
enum {BannerId=4,ApplyId=101,AllOffId=102,UndoId=103,SwitchId=200,DetailId=300,StatusId=500,GroupIconId=600};
struct App {HWND window=nullptr,heading=nullptr,subtitle=nullptr,banner=nullptr,apply=nullptr,allOff=nullptr,undo=nullptr;
 std::vector<HWND> toggles,details,groups,status,groupIcons;std::vector<bool> retry,shown; // shown: what Windows has now (true: the item is shown)
 int bannerLevel=0,scroll=0,content=0,view=0;std::wstring bannerText;home::Wheel wheel;} app;
std::vector<std::wstring> groupNames(){std::vector<std::wstring> g;for(auto& s:wayprivacy::switches())if(g.empty()||g.back()!=s.group)g.push_back(s.group);return g;}
bool wanted(size_t i){return SendMessageW(app.toggles[i],BM_GETCHECK,0,0)==BST_CHECKED;}
bool pending(size_t i){return app.retry[i]||wanted(i)!=app.shown[i];}
size_t changes(){size_t n=0;for(size_t i=0;i<app.toggles.size();++i)n+=pending(i);return n;}
void refreshState(bool keepPending=false){
 app.shown.resize(app.toggles.size());app.retry.resize(app.toggles.size());
 for(size_t i=0;i<app.toggles.size();++i){
  const bool current=!wayprivacy::isOff(wayprivacy::switches()[i]);
  if(!keepPending||!pending(i))SendMessageW(app.toggles[i],BM_SETCHECK,current?BST_CHECKED:BST_UNCHECKED,0);
  if(app.retry[i]&&wayprivacy::matches(wayprivacy::switches()[i],!wanted(i)))app.retry[i]=false;
  app.shown[i]=current;
 }
}
void sync(){const size_t n=changes();size_t off=0;for(bool s:app.shown)off+=!s;
 for(size_t i=0;i<app.toggles.size();++i){
  const bool current=app.shown[i], proposed=wanted(i);
  const wchar_t* text=current==proposed?(app.retry[i]?L"Retry Apply":current?L"On":L"Off"):(proposed?L"Off → On after Apply":L"On → Off after Apply");
  SetWindowTextW(app.status[i],text);
  InvalidateRect(app.status[i],nullptr,FALSE);
 }
 SetWindowTextW(app.apply,n?(L"Apply "+std::to_wstring(n)+(n==1?L" change":L" changes")).c_str():L"Apply changes");EnableWindow(app.apply,n>0);
 const auto undo=wayprivacy::undoRecord();
 EnableWindow(app.undo,undo==wayprivacy::UndoRecord::Ready);bool anyShown=false;for(size_t i=0;i<app.toggles.size();++i)anyShown|=wanted(i);EnableWindow(app.allOff,anyShown);
 if(undo!=wayprivacy::UndoRecord::Legacy&&app.bannerText==wayprivacy::LegacyUndo)app.bannerText.clear();
 if(app.bannerText.empty()||(n&&app.bannerLevel!=3)){app.bannerLevel=off==app.shown.size()?1:0;app.bannerText=n?std::to_wstring(n)+(n==1?L" pending change. ":L" pending changes. ")+L"Apply to save.":off==app.shown.size()?L"Windows shows none of these ads and suggestions for this account.":L"Turn a switch off, then Apply. Nothing changes until you do.";}
 if(undo==wayprivacy::UndoRecord::Legacy&&app.bannerLevel!=3)app.bannerText=wayprivacy::LegacyUndo;
 InvalidateRect(app.banner,nullptr,FALSE);}
// One icon per group (Segoe Fluent/MDL2): where the ads appear.
wchar_t groupGlyph(const std::wstring& g){return g.find(L"Start")==0?wchar_t(0xE721):g.find(L"Lock")==0?wchar_t(0xE72E):g.find(L"File")==0?wchar_t(0xE8B7):wchar_t(0xE789);}
// The summary card: a ring of how many are off, the count in large type, and what to do next.
void drawSummary(HDC dc,RECT r){HBRUSH g=CreateSolidBrush(ui::highContrast?GetSysColor(COLOR_WINDOW):ui::ground);FillRect(dc,&r,g);DeleteObject(g);
 ui::roundRect(dc,r,ui::d(10),ui::tokenColor(ui::white,COLOR_WINDOW),ui::hairline());SetBkMode(dc,TRANSPARENT);
 size_t off=0;for(bool s:app.shown)off+=!s;const size_t all=app.shown.size();COLORREF tint,strong;ui::tone(off==all?1:off?0:2,tint,strong);
 const int size=ui::d(70);RECT box{r.left+ui::d(20),r.top+(r.bottom-r.top-size)/2,r.left+ui::d(20)+size,r.top+(r.bottom-r.top-size)/2+size};
 ui::ring(dc,box,all?double(off)/double(all):0,ui::highContrast?GetSysColor(COLOR_WINDOWTEXT):ui::tintFill(),ui::highContrast?GetSysColor(COLOR_HIGHLIGHT):strong,float(ui::d(7)));
 ui::glyph(dc,box,0xEA18,ui::highContrast?ui::ink:strong,22);
 auto write=[&](const std::wstring& s,RECT at,HFONT f,COLORREF c,UINT more){auto old=SelectObject(dc,f);SetTextColor(dc,c);DrawTextW(dc,s.c_str(),-1,&at,DT_LEFT|DT_NOPREFIX|more);SelectObject(dc,old);};
 const int x=box.right+ui::d(20);
 write(std::to_wstring(off)+L" of "+std::to_wstring(all)+L" currently off",RECT{x,r.top+ui::d(18),r.right-ui::d(16),r.top+ui::d(48)},ui::title,ui::ink,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
 write(app.bannerText,RECT{x,r.top+ui::d(50),r.right-ui::d(16),r.bottom-ui::d(10)},ui::body,app.bannerLevel==3?ui::tokenColor(RGB(184,38,38),COLOR_WINDOWTEXT):ui::muted,DT_WORDBREAK|DT_END_ELLIPSIS);}
void layout(){RECT r{};GetClientRect(app.window,&r);const int width=MulDiv(r.right,96,int(ui::dpi));app.view=MulDiv(r.bottom,96,int(ui::dpi));ui::clearCards(app.window);
 const int y0=-app.scroll;int x=width-24;for(HWND b:{app.apply,app.allOff,app.undo}){const int bw=ui::fitButton(b);x-=bw;ui::place(b,x,14+y0,bw,34);x-=8;}
 ui::place(ui::brandControl,24,16+y0,40,40);ui::place(app.heading,80,14+y0,std::max(40,x-80),36);ui::place(app.subtitle,80,52+y0,width-104,22);ui::place(app.banner,24,88+y0,width-48,104);
 int y=212;size_t i=0;const auto names=groupNames();
 for(size_t g=0;g<names.size();++g){ui::place(app.groupIcons[g],24,y-2+y0,28,28);ui::place(app.groups[g],60,y+y0,width-84,24);y+=30;int rows=0;for(size_t k=i;k<wayprivacy::switches().size()&&names[g]==wayprivacy::switches()[k].group;++k)++rows;
  ui::card(app.window,24,y+y0,width-48,rows*62+12);y+=12;
  for(int k=0;k<rows;++k,++i){
   const int statusX=width-24-20-160;
   ui::place(app.toggles[i],44,y+y0,statusX-52,28);
   ui::place(app.details[i],90,y+30+y0,width-134,22);
   ui::place(app.status[i],statusX,y+y0,160,28);
   y+=62;
  }
  y+=20;}
 app.content=y;app.scroll=std::clamp(app.scroll,0,std::max(0,app.content-app.view));SCROLLINFO si{sizeof(si),SIF_RANGE|SIF_PAGE|SIF_POS,0,app.content-1,UINT(std::max(1,app.view)),app.scroll,0};SetScrollInfo(app.window,SB_VERT,&si,TRUE);ui::laidOut(app.window);}
void scrollTo(int next){next=std::clamp(next,0,std::max(0,app.content-app.view));if(next==app.scroll)return;const int from=app.scroll;app.scroll=next;ui::scrollPage(app.window,from,next);SCROLLINFO si{sizeof(si),SIF_POS};si.nPos=next;SetScrollInfo(app.window,SB_VERT,&si,TRUE);}
void applyChanges(){std::vector<std::pair<size_t,bool>> list;std::wstring what;
 for(size_t i=0;i<app.toggles.size();++i)if(pending(i)){list.push_back({i,!wanted(i)});what+=std::wstring(wanted(i)?L"Turn on: ":L"Turn off: ")+wayprivacy::switches()[i].label+L"\n";}
 if(list.empty())return;
 if(ui::ask(app.window,L"WayPrivacy",(L"Apply "+std::to_wstring(list.size())+(list.size()==1?L" change?":L" changes?")).c_str(),what.c_str(),L"",{ApplyId,L"Apply"},L"Cancel")!=ApplyId)return;
 std::wstring why;const bool ok=wayprivacy::apply(list,why);refreshState(true);
 for(const auto& [i,off]:list)app.retry[i]=!ok&&!wayprivacy::matches(wayprivacy::switches()[i],off);
 app.bannerLevel=ok?1:3;app.bannerText=ok?std::to_wstring(list.size())+(list.size()==1?L" change applied.":L" changes applied.")+L" Start and File Explorer update after you sign out, or when Explorer restarts.":L"Not every change was written: "+why;sync();}
void undoLast(){
 if(ui::ask(app.window,L"WayPrivacy",L"Undo the last Apply?",L"Values that still match the last Apply go back to what they were before.",L"",{UndoId,L"Undo"},L"Cancel")!=UndoId)return;
 std::wstring why;const bool ok=wayprivacy::undo(why);refreshState(true);app.bannerLevel=ok?1:3;app.bannerText=ok?L"The last Apply was undone.":L"Undo did not finish: "+why;sync();}
LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){if(LRESULT painted=0;ui::paintSurface(w,m,painted))return painted;
 switch(m){
 case WM_CREATE:{app.window=w;SetPropW(w,L"WaymarkCanvas",(HANDLE)1);ui::init(w);ui::surface(w);
  app.heading=ui::canvasText(w,L"WayPrivacy",1,ui::title);app.subtitle=ui::canvasText(w,L"Ads and suggestions in Windows for this account. Nothing changes until you apply.",2);ui::secondary(app.subtitle);
  app.apply=ui::button(w,L"Apply changes",ApplyId,true);app.allOff=ui::button(w,L"Turn all off",AllOffId);app.undo=ui::button(w,L"Undo last change",UndoId);
  app.banner=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)BannerId,nullptr,nullptr);
  int id=0;for(auto& name:groupNames()){app.groupIcons.push_back(CreateWindowW(L"STATIC",name.c_str(),WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)(GroupIconId+id),nullptr,nullptr));app.groups.push_back(ui::canvasText(w,name.c_str(),10+id++,ui::section));}
  for(size_t i=0;i<wayprivacy::switches().size();++i){auto& s=wayprivacy::switches()[i];
   HWND t=CreateWindowW(L"BUTTON",s.label,WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)(INT_PTR)(SwitchId+i),nullptr,nullptr);SendMessageW(t,WM_SETFONT,(WPARAM)ui::body,FALSE);ui::toggle(t);app.toggles.push_back(t);
   HWND d=ui::canvasText(w,s.detail,int(DetailId+i),ui::captionFont);ui::secondary(d);app.details.push_back(d);
   app.status.push_back(CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)(StatusId+i),nullptr,nullptr));}
  refreshState();sync();layout();return 0;}
 case WM_SIZE:if(app.banner)layout();return 0;
 case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(b)->ptMinTrackSize={ui::d(640),ui::d(420)};return 0;
 case WM_DPICHANGED:ui::changeDpi(w,a,b);layout();return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(a,b))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:ui::changeDpi(w,MAKELONG(ui::dpi,ui::dpi),0);layout();return 0;
 case WM_VSCROLL:{SCROLLINFO si{sizeof(si),SIF_ALL};GetScrollInfo(w,SB_VERT,&si);int next=app.scroll;switch(LOWORD(a)){case SB_LINEUP:next-=28;break;case SB_LINEDOWN:next+=28;break;case SB_PAGEUP:next-=int(si.nPage);break;case SB_PAGEDOWN:next+=int(si.nPage);break;case SB_THUMBTRACK:next=si.nTrackPos;break;case SB_TOP:next=0;break;case SB_BOTTOM:next=app.content;break;}scrollTo(next);return 0;}
 case WM_MOUSEWHEEL:{UINT lines=3;SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);scrollTo(app.scroll-app.wheel.distance(GET_WHEEL_DELTA_WPARAM(a),lines,app.view));return 0;}
 case WM_NOTIFY:if(LRESULT drawn=0;ui::customDraw(b,drawn))return drawn;break;
 case WM_CTLCOLORSTATIC:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
 case WM_DRAWITEM:{auto p=reinterpret_cast<DRAWITEMSTRUCT*>(b);if(p->CtlID==BannerId){ui::buffered(p,[](DRAWITEMSTRUCT*q){drawSummary(q->hDC,q->rcItem);});return TRUE;}
  if(p->CtlID>=GroupIconId&&p->CtlID<GroupIconId+app.groupIcons.size()){ui::buffered(p,[](DRAWITEMSTRUCT*q){HBRUSH g=CreateSolidBrush(ui::highContrast?GetSysColor(COLOR_WINDOW):ui::ground);FillRect(q->hDC,&q->rcItem,g);DeleteObject(g);
    ui::roundRect(q->hDC,q->rcItem,ui::d(7),ui::tintAccent(),CLR_NONE);wchar_t name[64]{};GetWindowTextW(q->hwndItem,name,64);ui::glyph(q->hDC,q->rcItem,groupGlyph(name),ui::accent,15);});return TRUE;}
  if(p->CtlID>=StatusId&&p->CtlID<StatusId+app.status.size()){const size_t i=p->CtlID-StatusId;ui::buffered(p,[i](DRAWITEMSTRUCT*q){
    HBRUSH g=CreateSolidBrush(ui::tokenColor(ui::white,COLOR_WINDOW));FillRect(q->hDC,&q->rcItem,g);DeleteObject(g);
    wchar_t label[40]{};GetWindowTextW(q->hwndItem,label,40);
    ui::chip(q->hDC,q->rcItem,label,pending(i)?2:app.shown[i]?0:1);
   });return TRUE;}if(ui::drawButton(b))return TRUE;break;}
 case WM_COMMAND:{const int id=LOWORD(a);if(HIWORD(a)!=BN_CLICKED)break;
  if(id>=SwitchId&&id<SwitchId+int(app.toggles.size())){app.retry[id-SwitchId]=false;app.bannerText.clear();sync();return 0;}
  if(id==ApplyId){applyChanges();return 0;}if(id==UndoId){undoLast();return 0;}
  if(id==AllOffId){std::fill(app.retry.begin(),app.retry.end(),false);for(HWND t:app.toggles)SendMessageW(t,BM_SETCHECK,BST_UNCHECKED,0);app.bannerText.clear();sync();return 0;}break;}
 case WM_CLOSE:if(changes()&&ui::ask(w,L"WayPrivacy",L"Close without applying?",L"Closing discards pending edits. Changes already applied stay in Windows.",L"",{IDOK,L"Close"},L"Keep editing")!=IDOK)return 0;DestroyWindow(w);return 0;
 case WM_DESTROY:ui::cleanup();PostQuitMessage(0);return 0;}
 return DefWindowProcW(w,m,a,b);}
}
#ifndef WAYPRIVACY_TEST
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show){ui::awareness();INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);
 WNDCLASSW c{};c.hInstance=instance;c.lpfnWndProc=proc;c.lpszClassName=L"Waymark.WayPrivacy";c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));RegisterClassW(&c);
 HWND w=CreateWindowExW(WS_EX_COMPOSITED,c.lpszClassName,L"Waymark - WayPrivacy",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN|WS_VSCROLL,CW_USEDEFAULT,CW_USEDEFAULT,900,820,nullptr,nullptr,instance,nullptr);if(!w)return 1;ui::initialSize(w,900,820);ShowWindow(w,show);
 MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){if(!IsDialogMessageW(w,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}}return int(msg.wParam);}
#endif
#include "../resources/build_version.hpp"
