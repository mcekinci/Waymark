#include "../resources/build_version.hpp"
#pragma once
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <shellapi.h>
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#include <algorithm>
#include <string>
#include <vector>
#include <type_traits>
#include "native_layout.hpp"
#include "ui_tokens.hpp"
#include "progress_card.hpp"
#pragma comment(lib,"comctl32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"uxtheme.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"advapi32.lib")
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
namespace ui {
inline UINT dpi=96;
inline HFONT body=nullptr, title=nullptr, section=nullptr, captionFont=nullptr, strong=nullptr, glyphs=nullptr;
inline std::vector<std::pair<int,HFONT>> glyphFonts;
inline HBRUSH paper=nullptr, canvas=nullptr;
inline bool highContrast=false;
inline HWND brandControl=nullptr;inline int brandId=1; // the header logo and window icon; tools that share a program set their own with brand()
inline COLORREF ink=RGB(24,45,63), muted=RGB(71,89,105), accent=RGB(20,83,135), ground=RGB(242,246,249), white=RGB(255,255,255);
inline int d(int n){return MulDiv(n,(int)dpi,96);}
// Tint and rule tokens: soft fills and hairlines; High Contrast maps them to system colours.
inline COLORREF tokenColor(COLORREF normal,int system){return highContrast?GetSysColor(system):normal;}
inline COLORREF tintSoft(){return tokenColor(RGB(247,249,251),COLOR_WINDOW);}   // card and panel fill
inline COLORREF tintFill(){return tokenColor(RGB(234,239,244),COLOR_BTNFACE);}  // tracks, markers
inline COLORREF tintAccent(){return tokenColor(RGB(234,243,251),COLOR_BTNFACE);} // selected row, selected button
inline COLORREF hairline(){return tokenColor(RGB(221,227,233),COLOR_WINDOWTEXT);}    // card edge, divider
inline COLORREF rule(){return tokenColor(RGB(190,200,210),COLOR_WINDOWTEXT);}         // outline of an empty control
inline COLORREF ruleStrong(){return tokenColor(RGB(150,165,180),COLOR_WINDOWTEXT);}   // tree lines, quiet icons
inline void awareness(){using F=BOOL(WINAPI*)(HANDLE);auto f=(F)GetProcAddress(GetModuleHandleW(L"user32.dll"),"SetProcessDpiAwarenessContext");if(f)f((HANDLE)-4);else SetProcessDPIAware();}
inline UINT windowDpi(HWND w){using F=UINT(WINAPI*)(HWND);auto f=(F)GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetDpiForWindow");return f?f(w):96;}
inline bool variableFont(){static int has=-1;if(has<0){has=0;LOGFONTW lf{};lf.lfCharSet=DEFAULT_CHARSET;wcscpy_s(lf.lfFaceName,L"Segoe UI Variable Text");HDC dc=GetDC(nullptr);EnumFontFamiliesExW(dc,&lf,[](const LOGFONTW*,const TEXTMETRICW*,DWORD,LPARAM p)->int{*reinterpret_cast<int*>(p)=1;return 0;},reinterpret_cast<LPARAM>(&has),0);ReleaseDC(nullptr,dc);}return has==1;}
// Windows line-icon font (Segoe Fluent Icons on 11, Segoe MDL2 Assets on 10); none in WinPE, so callers fall back to text.
inline const wchar_t* glyphFace(){static int which=-1;if(which<0){which=0;HDC dc=GetDC(nullptr);for(int i:{1,2}){LOGFONTW lf{};lf.lfCharSet=DEFAULT_CHARSET;wcscpy_s(lf.lfFaceName,i==1?L"Segoe Fluent Icons":L"Segoe MDL2 Assets");int found=0;EnumFontFamiliesExW(dc,&lf,[](const LOGFONTW*,const TEXTMETRICW*,DWORD,LPARAM p)->int{*reinterpret_cast<int*>(p)=1;return 0;},reinterpret_cast<LPARAM>(&found),0);if(found){which=i;break;}}ReleaseDC(nullptr,dc);}return which==1?L"Segoe Fluent Icons":which==2?L"Segoe MDL2 Assets":nullptr;}
inline HFONT makeFont(int size,int weight,bool display=false){return CreateFontW(-d(size),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,!variableFont()?L"Segoe UI":display?L"Segoe UI Variable Display":L"Segoe UI Variable Text");}
// Smooth (anti-aliased) rounded shapes through the GDI+ flat API. It is loaded at run time, so a
// WinPE image without gdiplus.dll still starts and simply draws with plain GDI.
struct Gdip {bool tried=false,ok=false;
 int(WINAPI*Startup)(ULONG_PTR*,const void*,void*)=nullptr;int(WINAPI*FromHDC)(HDC,void**)=nullptr;int(WINAPI*DeleteGraphics)(void*)=nullptr;int(WINAPI*Smoothing)(void*,int)=nullptr;
 int(WINAPI*CreatePath)(int,void**)=nullptr;int(WINAPI*DeletePath)(void*)=nullptr;int(WINAPI*AddArc)(void*,float,float,float,float,float,float)=nullptr;int(WINAPI*ClosePath)(void*)=nullptr;
 int(WINAPI*SolidFill)(DWORD,void**)=nullptr;int(WINAPI*DeleteBrush)(void*)=nullptr;int(WINAPI*Pen)(DWORD,float,int,void**)=nullptr;int(WINAPI*DeletePen)(void*)=nullptr;int(WINAPI*FillPath)(void*,void*,void*)=nullptr;int(WINAPI*DrawPath)(void*,void*,void*)=nullptr;
 int(WINAPI*DrawLinesI)(void*,void*,const POINT*,int)=nullptr;int(WINAPI*FillPolygonI)(void*,void*,const POINT*,int,int)=nullptr;int(WINAPI*DashStyle)(void*,int)=nullptr;
 int(WINAPI*DrawCurve2I)(void*,void*,const POINT*,int,float)=nullptr;int(WINAPI*LineJoin)(void*,int)=nullptr;}; // optional: smooth (dashed) graph lines; callers check them before use
inline Gdip&gdip(){static Gdip g;if(g.tried)return g;g.tried=true;HMODULE m=LoadLibraryExW(L"gdiplus.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);if(!m)return g;
 auto get=[m](auto&f,const char*name){f=reinterpret_cast<std::remove_reference_t<decltype(f)>>(reinterpret_cast<void*>(GetProcAddress(m,name)));return f!=nullptr;};
 bool all=get(g.Startup,"GdiplusStartup")&&get(g.FromHDC,"GdipCreateFromHDC")&&get(g.DeleteGraphics,"GdipDeleteGraphics")&&get(g.Smoothing,"GdipSetSmoothingMode")&&get(g.CreatePath,"GdipCreatePath")&&get(g.DeletePath,"GdipDeletePath")&&get(g.AddArc,"GdipAddPathArc")&&get(g.ClosePath,"GdipClosePathFigure")&&get(g.SolidFill,"GdipCreateSolidFill")&&get(g.DeleteBrush,"GdipDeleteBrush")&&get(g.Pen,"GdipCreatePen1")&&get(g.DeletePen,"GdipDeletePen")&&get(g.FillPath,"GdipFillPath")&&get(g.DrawPath,"GdipDrawPath");
 if(all){get(g.DrawLinesI,"GdipDrawLinesI");get(g.FillPolygonI,"GdipFillPolygonI");get(g.DashStyle,"GdipSetPenDashStyle");get(g.DrawCurve2I,"GdipDrawCurve2I");get(g.LineJoin,"GdipSetPenLineJoin");}
 struct Input{UINT32 version=1;void*callback=nullptr;BOOL noThread=FALSE,noCodecs=FALSE;}input;ULONG_PTR token=0;g.ok=all&&g.Startup(&token,&input,nullptr)==0;return g;}
inline DWORD argb(COLORREF c){return 0xff000000u|(DWORD(GetRValue(c))<<16)|(DWORD(GetGValue(c))<<8)|GetBValue(c);}
// edge==CLR_NONE draws no outline.
inline void roundRect(HDC dc,RECT r,int radius,COLORREF fill,COLORREF edge,float edgeWidth=1.f){
 auto&g=gdip();void*gr=nullptr;
 if(g.ok&&g.FromHDC(dc,&gr)==0){g.Smoothing(gr,4);void*path=nullptr;g.CreatePath(0,&path);float x=r.left+.5f,y=r.top+.5f,w=float(r.right-r.left)-1.f,h=float(r.bottom-r.top)-1.f,dd=std::min({2.f*radius,w,h});
  g.AddArc(path,x,y,dd,dd,180,90);g.AddArc(path,x+w-dd,y,dd,dd,270,90);g.AddArc(path,x+w-dd,y+h-dd,dd,dd,0,90);g.AddArc(path,x,y+h-dd,dd,dd,90,90);g.ClosePath(path);
  void*brush=nullptr;g.SolidFill(argb(fill),&brush);g.FillPath(gr,brush,path);g.DeleteBrush(brush);if(edge!=CLR_NONE){void*pen=nullptr;g.Pen(argb(edge),edgeWidth,2,&pen);g.DrawPath(gr,pen,path);g.DeletePen(pen);}
  g.DeletePath(path);g.DeleteGraphics(gr);return;}
 HBRUSH b=CreateSolidBrush(fill);HPEN pen=edge==CLR_NONE?(HPEN)GetStockObject(NULL_PEN):CreatePen(PS_SOLID,std::max(1,int(edgeWidth)),edge);auto oldPen=SelectObject(dc,pen);auto oldBrush=SelectObject(dc,b);RoundRect(dc,r.left,r.top,r.right,r.bottom,2*radius,2*radius);SelectObject(dc,oldBrush);SelectObject(dc,oldPen);if(edge!=CLR_NONE)DeleteObject(pen);DeleteObject(b);}
// Title bar in the window's own ground colour (Windows 11; ignored elsewhere and in WinPE).
inline void frame(HWND w){using F=HRESULT(WINAPI*)(HWND,DWORD,LPCVOID,DWORD);static HMODULE m=LoadLibraryExW(L"dwmapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);auto f=m?reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m,"DwmSetWindowAttribute"))):nullptr;if(!f)return;COLORREF caption=highContrast?0xffffffff:ground,label=highContrast?0xffffffff:ink;f(w,35,&caption,sizeof(caption));f(w,36,&label,sizeof(label));}
inline void cleanup(){for(auto& g:glyphFonts)DeleteObject(g.second);glyphFonts.clear();for(auto f:{body,title,section,captionFont,strong,glyphs})if(f)DeleteObject(f);body=title=section=captionFont=strong=glyphs=nullptr;if(paper)DeleteObject(paper);if(canvas)DeleteObject(canvas);paper=canvas=nullptr;}
inline HICON icon(int id,int size){return (HICON)LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(id),IMAGE_ICON,d(size),d(size),LR_SHARED);}
inline HWND symbol(HWND w,int resource,int id,int size=32){auto c=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_ICON|SS_REALSIZECONTROL,0,0,d(size),d(size),w,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);SendMessageW(c,STM_SETICON,(WPARAM)icon(resource,size),0);SetPropW(c,L"WaymarkIconId",(HANDLE)(INT_PTR)resource);return c;}
inline void symbolSize(HWND c,int size);
inline void brand(HWND w,int id){brandId=id;SendMessageW(w,WM_SETICON,ICON_BIG,(LPARAM)icon(id,32));SendMessageW(w,WM_SETICON,ICON_SMALL,(LPARAM)icon(id,16));if(IsWindow(brandControl)){SetPropW(brandControl,L"WaymarkIconId",(HANDLE)(INT_PTR)id);symbolSize(brandControl,40);}}
inline void symbolSize(HWND c,int size){auto id=(int)(INT_PTR)GetPropW(c,L"WaymarkIconId");if(id)SendMessageW(c,STM_SETICON,(WPARAM)icon(id,size),0);}
inline int notify(HWND owner,const wchar_t*caption,const wchar_t*instruction,const wchar_t*content=L"",PCWSTR icon=TD_WARNING_ICON); // defined with the other dialog helpers below
inline LRESULT CALLBACK buildAboutProc(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
 if(m==WM_SYSCOMMAND&&(wp&0xfff0)==0x1fe0){wchar_t name[256]{};GetWindowTextW(w,name,256);notify(w,L"About Waymark",name,L"Version " WAYMARK_VERSION_TEXT,TD_INFORMATION_ICON);return 0;}
 if(m==WM_NCDESTROY){RemovePropW(w,L"WaymarkBuildInfo");RemoveWindowSubclass(w,buildAboutProc,91);}return DefSubclassProc(w,m,wp,lp);
}
inline void init(HWND w,UINT requestedDpi=0){if(!GetPropW(w,L"WaymarkBuildInfo")){auto menu=GetSystemMenu(w,FALSE);if(menu){AppendMenuW(menu,MF_SEPARATOR,0,nullptr);AppendMenuW(menu,MF_STRING,0x1fe0,L"About Waymark...");}SetWindowSubclass(w,buildAboutProc,91,0);SetPropW(w,L"WaymarkBuildInfo",(HANDLE)1);}cleanup();dpi=requestedDpi?requestedDpi:windowDpi(w);ink=RGB(24,45,63);muted=RGB(71,89,105);accent=RGB(20,83,135);ground=RGB(242,246,249);white=RGB(255,255,255);HIGHCONTRASTW hc{sizeof(hc)};SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0);highContrast=(hc.dwFlags&HCF_HIGHCONTRASTON)!=0;
#ifdef WAYMARK_FORCE_HC
 highContrast=true; // preview captures only: draws every screen on the High Contrast path without touching the system theme
#endif
 if(highContrast){ink=GetSysColor(COLOR_WINDOWTEXT);muted=ink;accent=GetSysColor(COLOR_HIGHLIGHT);ground=white=GetSysColor(COLOR_WINDOW);}
 SendMessageW(w,WM_SETICON,ICON_BIG,(LPARAM)icon(brandId,32));SendMessageW(w,WM_SETICON,ICON_SMALL,(LPARAM)icon(brandId,16));
 if(!IsWindow(brandControl))brandControl=symbol(w,brandId,9000,40);else symbolSize(brandControl,40);
 frame(w);body=makeFont(14,FW_NORMAL);title=makeFont(24,FW_SEMIBOLD,true);section=makeFont(16,FW_SEMIBOLD);captionFont=makeFont(12,FW_NORMAL);strong=makeFont(13,FW_SEMIBOLD);glyphs=glyphFace()?CreateFontW(-d(16),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,glyphFace()):nullptr;paper=CreateSolidBrush(white);canvas=CreateSolidBrush(ground);
}
inline LRESULT CALLBACK listProc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
inline void reportListColors(HWND list){ListView_SetBkColor(list,white);ListView_SetTextBkColor(list,white);ListView_SetTextColor(list,ink);}
inline void changeDpi(HWND w,WPARAM value,LPARAM bounds){
 init(w,HIWORD(value));
 EnumChildWindows(w,[](HWND c,LPARAM)->BOOL{const auto role=(INT_PTR)GetPropW(c,L"WaymarkFont");SendMessageW(c,WM_SETFONT,(WPARAM)(role==1?title:role==2?section:role==3?captionFont:role==4?strong:body),TRUE);DWORD_PTR data=0;if(GetWindowSubclass(c,listProc,8,&data))reportListColors(c);return TRUE;},0);
 if(bounds){auto r=reinterpret_cast<RECT*>(bounds);SetWindowPos(w,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);}
}
inline HWND text(HWND w,const wchar_t* value,int id,HFONT font=nullptr,DWORD extra=0){HWND c=CreateWindowExW(0,L"STATIC",value,WS_CHILD|WS_VISIBLE|SS_NOPREFIX|extra,0,0,1,1,w,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);SendMessageW(c,WM_SETFONT,(WPARAM)(font?font:body),FALSE);if(font)SetPropW(c,L"WaymarkFont",(HANDLE)(INT_PTR)(font==title?1:font==section?2:font==captionFont?3:font==strong?4:0));return c;}
inline LRESULT CALLBACK buttonProc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){if(msg==WM_ERASEBKGND)return 1;if(msg==WM_MOUSEMOVE){if(!GetPropW(w,L"WaymarkHover")){SetPropW(w,L"WaymarkHover",(HANDLE)1);TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,w,0};TrackMouseEvent(&t);InvalidateRect(w,nullptr,FALSE);}}if(msg==WM_MOUSELEAVE){RemovePropW(w,L"WaymarkHover");InvalidateRect(w,nullptr,FALSE);}if(msg==WM_NCDESTROY){RemovePropW(w,L"WaymarkHover");RemovePropW(w,L"WaymarkPrimary");RemovePropW(w,L"WaymarkDanger");RemovePropW(w,L"WaymarkSelected");RemovePropW(w,L"WaymarkGlyph");RemovePropW(w,L"WaymarkGlyphColor");RemovePropW(w,L"WaymarkGlyphOutline");RemovePropW(w,L"WaymarkNav");for(auto p:{L"WaymarkGlyphOnly",L"WaymarkTile",L"WaymarkTileIcon",L"WaymarkTileText",L"WaymarkTileState",L"WaymarkTileLevel",L"WaymarkTileFlat",L"WaymarkTileRow",L"WaymarkTileBadge",L"WaymarkLink",L"WaymarkLargeTileIcons"})RemovePropW(w,p);RemoveWindowSubclass(w,buttonProc,1);}return DefSubclassProc(w,msg,wp,lp);}
inline HWND button(HWND w,const wchar_t* value,int id,bool primary=false){HWND c=CreateWindowExW(0,L"BUTTON",value,WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW|BS_NOTIFY,0,0,1,1,w,(HMENU)(INT_PTR)id,GetModuleHandleW(nullptr),nullptr);SendMessageW(c,WM_SETFONT,(WPARAM)body,FALSE);if(primary)SetPropW(c,L"WaymarkPrimary",(HANDLE)1);SetWindowSubclass(c,buttonProc,1,0);return c;}
// Surface windows: a light ground with white rounded cards (rects registered by the layout code)
// and flat text fields whose rounded frame is painted by the parent.
inline std::vector<std::pair<HWND,RECT>>&cardList(){static std::vector<std::pair<HWND,RECT>> v;return v;}
inline std::vector<std::pair<HWND,RECT>>&fieldList(){static std::vector<std::pair<HWND,RECT>> v;return v;}
// Windows fills a newly exposed strip (resize, maximise) with the class brush until WM_PAINT runs: make it the ground, never black (no brush) or white.
inline void surface(HWND w){SetPropW(w,L"WaymarkSurface",(HANDLE)1);static COLORREF colour=CLR_INVALID;static HBRUSH brush=nullptr;if(colour!=ground){colour=ground;brush=CreateSolidBrush(ground);}SetClassLongPtrW(w,GCLP_HBRBACKGROUND,(LONG_PTR)brush);} // shortcut: an old brush is kept (classes may still point at it) when ground changes, e.g. High Contrast
inline void clearCards(HWND w){auto&v=cardList();v.erase(std::remove_if(v.begin(),v.end(),[w](const std::pair<HWND,RECT>&c){return c.first==w;}),v.end());}
inline void card(HWND w,int x,int y,int width,int height){cardList().push_back({w,RECT{d(x),d(y),d(x+width),d(y+height)}});}
// The action bar: a white band from y (DIP) to the window's bottom edge with a hairline on top, holding a tool's main buttons as WayDisk's footer does. A negative y removes it.
inline std::vector<std::pair<HWND,int>>& barList(){static std::vector<std::pair<HWND,int>> v;return v;}
inline void actionBar(HWND w,int y){auto&v=barList();v.erase(std::remove_if(v.begin(),v.end(),[w](const std::pair<HWND,int>&b){return b.first==w;}),v.end());if(y>=0)v.push_back({w,d(y)});}
inline bool onCard(HWND c){HWND parent=GetParent(c);RECT r{};GetWindowRect(c,&r);MapWindowPoints(nullptr,parent,reinterpret_cast<POINT*>(&r),2);POINT mid{(r.left+r.right)/2,(r.top+r.bottom)/2};for(auto&entry:cardList())if(entry.first==parent&&PtInRect(&entry.second,mid))return true;for(auto&bar:barList())if(bar.first==parent&&mid.y>=bar.second)return true;return false;}
inline COLORREF surfaceBack(HWND c){HWND parent=GetParent(c);if(highContrast)return GetSysColor(COLOR_WINDOW);if(GetPropW(parent,L"WaymarkSurface"))return onCard(c)?white:ground;return GetPropW(parent,L"WaymarkCanvas")?ground:white;}
inline LRESULT CALLBACK fieldProc(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){if(m==WM_SETFOCUS||m==WM_KILLFOCUS||m==WM_ENABLE){for(auto&f:fieldList())if(f.first==w){RECT r=f.second;InflateRect(&r,d(2),d(2));InvalidateRect(GetParent(w),&r,FALSE);}}if(m==WM_NCDESTROY){auto&v=fieldList();v.erase(std::remove_if(v.begin(),v.end(),[w](const std::pair<HWND,RECT>&f){return f.first==w;}),v.end());RemovePropW(w,L"WaymarkField");RemoveWindowSubclass(w,fieldProc,7);}return DefSubclassProc(w,m,wp,lp);}
// A single-line edit without the sunken 3D border; ui::place() then treats its rect as the frame.
inline void field(HWND c){SetWindowLongPtrW(c,GWL_EXSTYLE,GetWindowLongPtrW(c,GWL_EXSTYLE)&~WS_EX_CLIENTEDGE);SetWindowLongPtrW(c,GWL_STYLE,GetWindowLongPtrW(c,GWL_STYLE)&~WS_BORDER);SetWindowPos(c,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED);SetPropW(c,L"WaymarkField",(HANDLE)1);SetWindowSubclass(c,fieldProc,7,0);}
inline void plain(HWND c){SetWindowLongPtrW(c,GWL_EXSTYLE,GetWindowLongPtrW(c,GWL_EXSTYLE)&~WS_EX_CLIENTEDGE);SetWindowPos(c,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED);}
// Outline of a text field: accent while focused, the rule colour when enabled, the hairline when disabled (system colours in High Contrast).
inline COLORREF fieldEdge(bool focus,bool on){return focus?accent:on?rule():hairline();}
inline bool paintSurface(HWND w,UINT m,LRESULT&result){
 if(!GetPropW(w,L"WaymarkSurface")||(m!=WM_PAINT&&m!=WM_ERASEBKGND))return false;result=1;if(m==WM_ERASEBKGND)return true;
 PAINTSTRUCT ps;HDC dc=BeginPaint(w,&ps);RECT c{};GetClientRect(w,&c);HDC mem=CreateCompatibleDC(dc);HBITMAP bitmap=CreateCompatibleBitmap(dc,std::max<LONG>(c.right,1),std::max<LONG>(c.bottom,1));auto oldBitmap=SelectObject(mem,bitmap);
 HBRUSH g=CreateSolidBrush(highContrast?GetSysColor(COLOR_WINDOW):ground);FillRect(mem,&c,g);DeleteObject(g);
 for(auto&entry:cardList())if(entry.first==w)roundRect(mem,entry.second,d(8),white,hairline());
 for(auto&bar:barList())if(bar.first==w&&!highContrast){RECT band{0,bar.second,c.right,c.bottom};FillRect(mem,&band,paper);RECT rule{0,bar.second,c.right,bar.second+1};HBRUSH line=CreateSolidBrush(hairline());FillRect(mem,&rule,line);DeleteObject(line);}
 for(auto&f:fieldList())if(GetParent(f.first)==w&&IsWindowVisible(f.first)){bool focus=GetFocus()==f.first,on=IsWindowEnabled(f.first)!=FALSE;roundRect(mem,f.second,d(5),white,fieldEdge(focus,on),focus?float(d(2)):1.f);}
 BitBlt(dc,0,0,c.right,c.bottom,mem,0,0,SRCCOPY);SelectObject(mem,oldBitmap);DeleteObject(bitmap);DeleteDC(mem);EndPaint(w,&ps);result=0;return true;}
// Status tones: 0 information, 1 success, 2 warning, 3 error. tint is the soft fill, strongColor the icon and accent.
inline void tone(int level,COLORREF&tint,COLORREF&strongColor){progress_card::tone(highContrast,level,tint,strongColor);}
inline wchar_t toneGlyph(int level){static const wchar_t g[]={0xE946,0xE73E,0xE7BA,0xE783};return g[std::clamp(level,0,3)];}
// One icon-font glyph at any size; without the font (WinPE) a small dot stands in.
inline void glyph(HDC dc,RECT r,wchar_t g,COLORREF c,int size){if(auto face=glyphFace()){HFONT f=nullptr;for(auto& e:glyphFonts)if(e.first==size)f=e.second;if(!f){f=CreateFontW(-d(size),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,face);glyphFonts.push_back({size,f});}auto old=SelectObject(dc,f);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,c);DrawTextW(dc,&g,1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);SelectObject(dc,old);return;}
 int s=d(std::max(4,size/2)),cx=(r.left+r.right)/2,cy=(r.top+r.bottom)/2;roundRect(dc,RECT{cx-s/2,cy-s/2,cx+s/2,cy+s/2},s/2,c,CLR_NONE);}
// A pill label at the right or left of r; with fitWidth, an empty rect means the label did not fit.
inline RECT chip(HDC dc,RECT r,const std::wstring&label,int level,bool left=false,bool fitWidth=false){auto old=SelectObject(dc,captionFont);SIZE s{};GetTextExtentPoint32W(dc,label.c_str(),int(label.size()),&s);int h=d(22),w=s.cx+d(22),top=(r.top+r.bottom-h)/2;
 if(fitWidth&&w>r.right-r.left){SelectObject(dc,old);return {};}
 COLORREF tint,strongColor;tone(level,tint,strongColor);RECT p=left?RECT{r.left,top,r.left+w,top+h}:RECT{r.right-w,top,r.right,top+h};
 roundRect(dc,p,h/2,tint,highContrast?strongColor:CLR_NONE);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,strongColor);DrawTextW(dc,label.c_str(),-1,&p,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);SelectObject(dc,old);return p;}
// The status banner: a soft tinted strip with an accent bar, the tone's icon and one headline. With a headline height,
// the headline stays in that top band and the caller puts body text in the rest of the strip.
inline void banner(HDC dc,RECT r,int level,const std::wstring&headline,COLORREF back,int headlineHeight=0){COLORREF tint,strongColor;tone(level,tint,strongColor);HBRUSH b=CreateSolidBrush(back);FillRect(dc,&r,b);DeleteObject(b);roundRect(dc,r,d(8),tint,highContrast?strongColor:CLR_NONE);
 roundRect(dc,RECT{r.left+d(8),r.top+d(9),r.left+d(11),r.bottom-d(9)},d(2),strongColor,CLR_NONE);const LONG band=headlineHeight>0?std::min<LONG>(r.bottom,r.top+headlineHeight):r.bottom;glyph(dc,RECT{r.left+d(18),r.top,r.left+d(42),band},toneGlyph(level),strongColor,16);
 RECT text{r.left+d(50),r.top,r.right-d(12),band};auto old=SelectObject(dc,strong);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ink);DrawTextW(dc,headline.c_str(),-1,&text,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(dc,old);}
inline bool elevated(){HANDLE t{};TOKEN_ELEVATION e{};DWORD n=0;bool yes=OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&t)&&GetTokenInformation(t,TokenElevation,&e,sizeof(e),&n)&&e.TokenIsElevated;if(t)CloseHandle(t);return yes;}
// Starts this program again through the normal Windows UAC prompt; true when the new copy started.
inline bool restartElevated(){wchar_t path[32768]{};if(!GetModuleFileNameW(nullptr,path,32768))return false;SHELLEXECUTEINFOW s{sizeof(s)};s.lpVerb=L"runas";s.lpFile=path;s.nShow=SW_SHOWNORMAL;return ShellExecuteExW(&s)!=FALSE;}
// A launcher tile: the whole card is one button with its icon, name, two-line description, state pill and arrow.
inline void tile(HWND button,HICON icon,const wchar_t*about){SetPropW(button,L"WaymarkTile",(HANDLE)1);SetPropW(button,L"WaymarkTileIcon",icon);SetPropW(button,L"WaymarkTileText",(HANDLE)about);}
inline void tileState(HWND button,const wchar_t*state,int level){SetPropW(button,L"WaymarkTileState",(HANDLE)state);SetPropW(button,L"WaymarkTileLevel",(HANDLE)(INT_PTR)level);InvalidateRect(button,nullptr,FALSE);}
inline void drawTile(DRAWITEMSTRUCT*p,bool hot,bool pressed,bool disabled){RECT r=p->rcItem;
 // WaymarkTileFlat: the open area of a card the parent paints (1; 2 adds a hairline under it, above the card's links). WaymarkTileRow: a 56 DIP row.
 const auto flat=highContrast?0:(INT_PTR)GetPropW(p->hwndItem,L"WaymarkTileFlat");const bool row=GetPropW(p->hwndItem,L"WaymarkTileRow")!=nullptr;
 HBRUSH b=CreateSolidBrush(highContrast?GetSysColor(COLOR_WINDOW):flat?white:ground);FillRect(p->hDC,&r,b);DeleteObject(b);const bool focus=(p->itemState&ODS_FOCUS)&&!(p->itemState&ODS_NOFOCUSRECT),lit=!disabled&&(hot||focus);
 if(flat){if(lit||pressed)roundRect(p->hDC,r,d(7),pressed?RGB(239,244,250):RGB(247,250,253),CLR_NONE);if(flat==2){RECT rule{r.left+d(13),r.bottom-1,r.right-d(13),r.bottom};HBRUSH line=CreateSolidBrush(hairline());FillRect(p->hDC,&rule,line);DeleteObject(line);}}
 else roundRect(p->hDC,r,d(10),highContrast?white:pressed?RGB(239,244,250):lit?RGB(251,253,255):white,highContrast?GetSysColor(COLOR_WINDOWTEXT):lit?RGB(140,172,204):RGB(221,227,233),lit?1.6f:1.f);
 if(lit&&!highContrast)roundRect(p->hDC,row?RECT{r.left+d(1),r.top+d(14),r.left+d(4),r.bottom-d(14)}:RECT{r.left+d(1),r.top+d(14),r.left+d(4),r.top+d(58)},d(2),accent,CLR_NONE);
 if(row){const int size=GetPropW(p->hwndItem,L"WaymarkLargeTileIcons")?32:24;SetBkMode(p->hDC,TRANSPARENT);
  if(auto icon=(HICON)GetPropW(p->hwndItem,L"WaymarkTileIcon"))DrawIconEx(p->hDC,r.left+d(16),(r.top+r.bottom-d(size))/2,icon,d(size),d(size),0,nullptr,DI_NORMAL);
  int right=r.right-d(38);if(auto state=(const wchar_t*)GetPropW(p->hwndItem,L"WaymarkTileState"))if(*state)right=chip(p->hDC,RECT{r.left,r.top,right,r.bottom},state,(int)(INT_PTR)GetPropW(p->hwndItem,L"WaymarkTileLevel")).left-d(8);
  if(!disabled)glyph(p->hDC,RECT{r.right-d(34),r.top,r.right-d(12),r.bottom},0xE72A,highContrast?ink:lit?accent:RGB(150,165,180),12);
  wchar_t caption[128]{};GetWindowTextW(p->hwndItem,caption,128);const auto about=(const wchar_t*)GetPropW(p->hwndItem,L"WaymarkTileText");
  auto old=SelectObject(p->hDC,captionFont);TEXTMETRICW line{};GetTextMetricsW(p->hDC,&line);RECT measure{r.left+d(size+28),0,right,0};if(about)DrawTextW(p->hDC,about,-1,&measure,DT_CALCRECT|DT_WORDBREAK|DT_EDITCONTROL|DT_NOPREFIX);
  const int lines=about?std::clamp(int((measure.bottom+line.tmHeight-1)/std::max(1L,line.tmHeight)),1,2):0,nameHeight=d(20),block=nameHeight+(about?2:0)*line.tmHeight,top=int(r.top)+std::max(d(4),(int(r.bottom-r.top)-block)/2);
  RECT n{r.left+d(size+28),top,right,top+nameHeight};SelectObject(p->hDC,strong);SetTextColor(p->hDC,disabled?muted:ink);DrawTextW(p->hDC,caption,-1,&n,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
  // WaymarkTileBadge: a small chip after the name (Home's "New"); it is left out when it does not fit.
  if(auto badge=disabled?nullptr:(const wchar_t*)GetPropW(p->hwndItem,L"WaymarkTileBadge")){SIZE s{};GetTextExtentPoint32W(p->hDC,caption,int(wcslen(caption)),&s);chip(p->hDC,RECT{n.left+s.cx+d(8),n.top,right,n.bottom},badge,0,true,true);}
  if(about){RECT a{n.left,n.bottom,right,n.bottom+lines*line.tmHeight};SelectObject(p->hDC,captionFont);SetTextColor(p->hDC,muted);DrawTextW(p->hDC,about,-1,&a,DT_LEFT|DT_TOP|DT_WORDBREAK|DT_EDITCONTROL|DT_END_ELLIPSIS|DT_NOPREFIX);}
  SelectObject(p->hDC,old);if(focus){RECT f=r;InflateRect(&f,-d(3),-d(3));DrawFocusRect(p->hDC,&f);}return;}
 const int iconSize=GetPropW(p->hwndItem,L"WaymarkLargeTileIcons")?48:40;
 if(auto icon=(HICON)GetPropW(p->hwndItem,L"WaymarkTileIcon"))DrawIconEx(p->hDC,r.left+d(18),r.top+d(18),icon,d(iconSize),d(iconSize),0,nullptr,DI_NORMAL);
 SetBkMode(p->hDC,TRANSPARENT);wchar_t caption[128]{};GetWindowTextW(p->hwndItem,caption,128);RECT t{r.left+d(iconSize+34),r.top+d(14),r.right-d(16),r.top+d(40)};auto old=SelectObject(p->hDC,section);SetTextColor(p->hDC,disabled?muted:ink);DrawTextW(p->hDC,caption,-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
 if(auto about=(const wchar_t*)GetPropW(p->hwndItem,L"WaymarkTileText")){RECT a{t.left,t.bottom,t.right,r.bottom-d(36)};SelectObject(p->hDC,captionFont);SetTextColor(p->hDC,muted);DrawTextW(p->hDC,about,-1,&a,DT_LEFT|DT_WORDBREAK|DT_END_ELLIPSIS|DT_NOPREFIX|DT_EDITCONTROL);}
 SelectObject(p->hDC,old);RECT foot{t.left,r.bottom-d(34),r.right-d(16),r.bottom-d(10)};
 if(auto state=(const wchar_t*)GetPropW(p->hwndItem,L"WaymarkTileState"))if(*state)chip(p->hDC,foot,state,(int)(INT_PTR)GetPropW(p->hwndItem,L"WaymarkTileLevel"),true);
 if(!disabled)glyph(p->hDC,RECT{foot.right-d(24),foot.top,foot.right,foot.bottom},0xE72A,highContrast?ink:lit?accent:RGB(150,165,180),14);
 if(focus){RECT f=r;InflateRect(&f,-d(4),-d(4));DrawFocusRect(p->hDC,&f);}}
// Owner-drawn statics paint into a memory bitmap that is copied in one step: no half-drawn frames, no flicker.
template<class Draw> inline void buffered(DRAWITEMSTRUCT*p,Draw draw){const RECT out=p->rcItem;const int w=std::max<int>(1,out.right-out.left),h=std::max<int>(1,out.bottom-out.top);HDC mem=CreateCompatibleDC(p->hDC);HBITMAP bitmap=CreateCompatibleBitmap(p->hDC,w,h);auto old=SelectObject(mem,bitmap);
 DRAWITEMSTRUCT copy=*p;copy.hDC=mem;copy.rcItem={0,0,w,h};draw(&copy);BitBlt(p->hDC,out.left,out.top,w,h,mem,0,0,SRCCOPY);SelectObject(mem,old);DeleteObject(bitmap);DeleteDC(mem);}
inline bool drawButtonDirect(LPARAM lp){auto p=(DRAWITEMSTRUCT*)lp;if(!p||p->CtlType!=ODT_BUTTON)return false;bool disabled=(p->itemState&ODS_DISABLED)!=0,primary=GetPropW(p->hwndItem,L"WaymarkPrimary")!=nullptr,hot=GetPropW(p->hwndItem,L"WaymarkHover")!=nullptr,pressed=(p->itemState&ODS_SELECTED)!=0,danger=primary&&GetPropW(p->hwndItem,L"WaymarkDanger")!=nullptr,chosen=!primary&&GetPropW(p->hwndItem,L"WaymarkSelected")!=nullptr; // WaymarkSelected: the chosen one of a group (accent outline, tinted fill); WaymarkPrimary stays the main action
 if(GetPropW(p->hwndItem,L"WaymarkTile")){drawTile(p,hot,pressed,disabled);return true;}
 // Rounded buttons: hover and press deepen the fill; disabled buttons fade instead of turning grey and heavy.
 COLORREF back=surfaceBack(p->hwndItem);
 // WaymarkLink: a quiet accent text action (a card's direct link); hover and press tint it.
 if(GetPropW(p->hwndItem,L"WaymarkLink")){HBRUSH b=CreateSolidBrush(back);FillRect(p->hDC,&p->rcItem,b);DeleteObject(b);RECT r=p->rcItem;
  const auto linkGlyph=(wchar_t)(INT_PTR)GetPropW(p->hwndItem,L"WaymarkLinkGlyph");
  if(linkGlyph||GetPropW(p->hwndItem,L"WaymarkLinkPill"))roundRect(p->hDC,r,d(8),highContrast?GetSysColor(COLOR_WINDOW):disabled?white:pressed?RGB(214,230,245):hot?tintAccent():RGB(248,250,252),highContrast?GetSysColor(COLOR_WINDOWTEXT):!disabled&&hot?RGB(140,172,204):hairline());
  else if(!disabled&&(hot||pressed)&&!highContrast)roundRect(p->hDC,r,d(6),pressed?RGB(214,230,245):tintAccent(),CLR_NONE);
  const COLORREF linkInk=highContrast?GetSysColor(disabled?COLOR_GRAYTEXT:COLOR_HOTLIGHT):disabled?RGB(146,157,168):accent;
  SetBkMode(p->hDC,TRANSPARENT);SetTextColor(p->hDC,linkInk);auto old=SelectObject(p->hDC,strong);wchar_t caption[128]{};GetWindowTextW(p->hwndItem,caption,128);
  if(linkGlyph){RECT g{r.left+d(8),r.top,r.left+d(30),r.bottom};glyph(p->hDC,g,linkGlyph,linkInk,14);SetTextColor(p->hDC,linkInk);SelectObject(p->hDC,strong);RECT t{g.right+d(4),r.top,r.right-d(8),r.bottom};DrawTextW(p->hDC,caption,-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);}
  else DrawTextW(p->hDC,caption,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);SelectObject(p->hDC,old);
  if((p->itemState&ODS_FOCUS)&&!(p->itemState&ODS_NOFOCUSRECT)){RECT focus=r;InflateRect(&focus,-d(2),-d(2));DrawFocusRect(p->hDC,&focus);}return true;}
 if(auto glyph=(wchar_t)(INT_PTR)GetPropW(p->hwndItem,L"WaymarkGlyph")){HBRUSH b=CreateSolidBrush(back);FillRect(p->hDC,&p->rcItem,b);DeleteObject(b);RECT r=p->rcItem;
  const bool outlined=GetPropW(p->hwndItem,L"WaymarkGlyphOutline")!=nullptr;
  const bool filled=outlined&&primary;
  const auto buttonInk=highContrast?GetSysColor(disabled?COLOR_GRAYTEXT:filled?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT):
      disabled?RGB(146,157,168):filled?RGB(255,255,255):ink;
  if(filled&&!disabled)roundRect(p->hDC,r,d(6),highContrast?GetSysColor(COLOR_HIGHLIGHT):pressed?RGB(12,54,92):hot?RGB(19,69,116):accent,CLR_NONE);
  else if(outlined||(!disabled&&(hot||pressed)))roundRect(p->hDC,r,d(6),
      highContrast?GetSysColor(COLOR_WINDOW):disabled?back:pressed?RGB(220,228,236):hot?tintAccent():white,
      highContrast?GetSysColor(COLOR_WINDOWTEXT):outlined?hairline():CLR_NONE);SetBkMode(p->hDC,TRANSPARENT);wchar_t caption[128]{};GetWindowTextW(p->hwndItem,caption,128);RECT t=r;t.left+=d(8);
  const bool bare=glyphs&&GetPropW(p->hwndItem,L"WaymarkGlyphOnly"); // icon only; a tooltip names it
  if(glyphs){auto old=SelectObject(p->hDC,glyphs);SetTextColor(p->hDC,highContrast||filled||disabled?buttonInk:GetPropW(p->hwndItem,L"WaymarkGlyphColor")?COLORREF((UINT_PTR)GetPropW(p->hwndItem,L"WaymarkGlyphColor")&0xffffff):accent);RECT g=bare?r:t;if(!bare)g.right=g.left+d(20);DrawTextW(p->hDC,&glyph,1,&g,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);SelectObject(p->hDC,old);t.left+=d(26);}if(bare)caption[0]=0;
  auto old=SelectObject(p->hDC,body);SetTextColor(p->hDC,buttonInk);DrawTextW(p->hDC,caption,-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);SelectObject(p->hDC,old);
  if((p->itemState&ODS_FOCUS)&&!(p->itemState&ODS_NOFOCUSRECT)){RECT focus=r;InflateRect(&focus,-d(2),-d(2));DrawFocusRect(p->hDC,&focus);}return true;}
 if(GetPropW(p->hwndItem,L"WaymarkNav")){bool selected=primary;HBRUSH b=CreateSolidBrush(back);FillRect(p->hDC,&p->rcItem,b);DeleteObject(b);RECT r=p->rcItem;
  if(highContrast){if(selected){HBRUSH s=CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));FillRect(p->hDC,&r,s);DeleteObject(s);}}
  else if(selected||hot||pressed)roundRect(p->hDC,r,d(6),selected?white:pressed?RGB(222,229,236):RGB(230,236,242),selected?RGB(218,225,232):CLR_NONE);
  if(selected&&!highContrast){RECT bar{r.left+d(1),r.top+(r.bottom-r.top-d(18))/2,r.left+d(4),r.top+(r.bottom-r.top+d(18))/2};roundRect(p->hDC,bar,d(2),accent,CLR_NONE);}
  SetBkMode(p->hDC,TRANSPARENT);SetTextColor(p->hDC,highContrast?GetSysColor(selected?COLOR_HIGHLIGHTTEXT:disabled?COLOR_GRAYTEXT:COLOR_WINDOWTEXT):disabled?RGB(146,157,168):selected?ink:muted);auto oldFont=SelectObject(p->hDC,body);wchar_t caption[256]{};GetWindowTextW(p->hwndItem,caption,256);RECT t=r;t.left+=d(44);t.right-=d(8);DrawTextW(p->hDC,caption,-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);SelectObject(p->hDC,oldFont);
  if((p->itemState&ODS_FOCUS)&&!(p->itemState&ODS_NOFOCUSRECT)){RECT focus=r;InflateRect(&focus,-d(3),-d(3));DrawFocusRect(p->hDC,&focus);}return true;}
 // Danger (red) marks primary actions that erase data.
 COLORREF fill=danger?(disabled?waymark_colors::ref(waymark_colors::dangerOff):pressed?waymark_colors::ref(waymark_colors::dangerDown):hot?waymark_colors::ref(waymark_colors::dangerHot):waymark_colors::ref(waymark_colors::danger)):primary?(disabled?waymark_colors::ref(waymark_colors::accentOff):pressed?waymark_colors::ref(waymark_colors::accentDown):hot?waymark_colors::ref(waymark_colors::accentHot):accent):(disabled?white:pressed?waymark_colors::ref(waymark_colors::buttonDown):hot?waymark_colors::ref(waymark_colors::buttonHot):white);
 COLORREF fg=primary?white:disabled?waymark_colors::ref(waymark_colors::textOff):ink;COLORREF edge=primary?fill:disabled?waymark_colors::ref(waymark_colors::buttonOff):hot||pressed?waymark_colors::ref(waymark_colors::buttonEdgeHot):waymark_colors::ref(waymark_colors::buttonEdge);
 if(chosen){fill=disabled?tintAccent():pressed?RGB(214,230,245):hot?RGB(222,236,249):tintAccent();fg=disabled?RGB(146,157,168):accent;edge=disabled?RGB(156,178,198):accent;}
 if(highContrast){back=GetSysColor(COLOR_WINDOW);fill=GetSysColor(disabled?COLOR_BTNFACE:primary?COLOR_HIGHLIGHT:COLOR_WINDOW);fg=GetSysColor(disabled?COLOR_GRAYTEXT:primary?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT);edge=GetSysColor(chosen?COLOR_HIGHLIGHT:COLOR_WINDOWTEXT);}
 HBRUSH b=CreateSolidBrush(back);FillRect(p->hDC,&p->rcItem,b);DeleteObject(b);roundRect(p->hDC,p->rcItem,d(6),fill,edge,chosen?float(d(highContrast?3:2)):1.f);
 SetBkMode(p->hDC,TRANSPARENT);SetTextColor(p->hDC,fg);auto oldFont=SelectObject(p->hDC,body);wchar_t caption[256]{};GetWindowTextW(p->hwndItem,caption,256);RECT r=p->rcItem;InflateRect(&r,-d(8),0);DrawTextW(p->hDC,caption,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);SelectObject(p->hDC,oldFont);if((p->itemState&ODS_FOCUS)&&!(p->itemState&ODS_NOFOCUSRECT)){RECT focus=p->rcItem;InflateRect(&focus,-d(4),-d(4));SetTextColor(p->hDC,fg);DrawFocusRect(p->hDC,&focus);}return true;
}
// Every owner-drawn button (tiles included) paints into a memory bitmap and is copied in one step, so a repaint while the page moves never shows a half-drawn button.
inline bool drawButton(LPARAM lp){auto p=(DRAWITEMSTRUCT*)lp;if(!p||p->CtlType!=ODT_BUTTON)return false;bool drawn=false;COLORREF lastText=CLR_INVALID;buffered(p,[&](DRAWITEMSTRUCT* q){drawn=drawButtonDirect(reinterpret_cast<LPARAM>(q));lastText=GetTextColor(q->hDC);});if(lastText!=CLR_INVALID)SetTextColor(p->hDC,lastText);return drawn;} // the text colour stays set on the caller's DC, as before
// ---- shared kit (Fable review batch 0) ----
// One chosen segment in a row of tab buttons: accent outline and tinted fill, never the primary style.
inline void choose(HWND* group,int n,int chosen){for(int i=0;i<n;++i){if(!group[i])continue;if(i==chosen)SetPropW(group[i],L"WaymarkSelected",(HANDLE)1);else RemovePropW(group[i],L"WaymarkSelected");InvalidateRect(group[i],nullptr,FALSE);}}
// Quiet icon + label button (no outline); the glyph takes `colour`. bare: icon only, name it with a tooltip.
inline HWND glyphButton(HWND w,const wchar_t* label,int id,wchar_t g,COLORREF colour=RGB(20,83,135),bool bare=false){HWND c=button(w,label,id);SetPropW(c,L"WaymarkGlyph",(HANDLE)(INT_PTR)g);SetPropW(c,L"WaymarkGlyphColor",(HANDLE)(UINT_PTR)(colour|0x1000000));if(bare)SetPropW(c,L"WaymarkGlyphOnly",(HANDLE)1);return c;}
// A key figure: the value large in the tone colour (level -1: ink), its label small and muted underneath.
inline void stat(HDC dc,RECT r,const std::wstring& value,const std::wstring& label,int level){COLORREF tint,strongColor;tone(std::max(level,0),tint,strongColor);SetBkMode(dc,TRANSPARENT);
 RECT top=r,bottom=r;top.bottom=r.top+(r.bottom-r.top)*3/5;bottom.top=top.bottom;auto old=SelectObject(dc,section);SetTextColor(dc,level<0?ink:strongColor);DrawTextW(dc,value.c_str(),-1,&top,DT_LEFT|DT_BOTTOM|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
 SelectObject(dc,captionFont);SetTextColor(dc,muted);DrawTextW(dc,label.c_str(),-1,&bottom,DT_LEFT|DT_TOP|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(dc,old);}
inline void cue(HWND edit,const wchar_t* text){SendMessageW(edit,EM_SETCUEBANNER,TRUE,LPARAM(text));}
// Scroll a surface window's content up by dy pixels without a layout pass or an erase: every child moves by dy in one
// batch (no redraw), then the window repaints once. The painted card and field rects move too, so no stale outline is
// left behind (the ghosting seen when scrolling up). Use with WS_EX_COMPOSITED so the repaint reaches the screen whole.
// A layout that places at d(y-scroll) puts a child at d(y-from); the same child at `to` is at d(y-to), which can differ from
// pixel+d(from)-d(to) by one pixel at 125% and 175%. d() is one-to-one, so recover y-from from the pixel and place it again.
inline int scrolled(int pixel,int from,int to){const int guess=MulDiv(pixel,96,(int)dpi);for(int k=guess-1;k<=guess+1;++k)if(d(k)==pixel)return d(k+from-to);return pixel+d(from)-d(to);}
inline void scrollBy(HWND w,int dy,bool(*pinned)(HWND)=nullptr,int from=0,int to=0){if(!w||(!dy&&from==to))return;
 auto moved=[&](LONG v)->LONG{return from==to?v-dy:scrolled(v,from,to);};
 for(auto& e:cardList())if(e.first==w){e.second.top=moved(e.second.top);e.second.bottom=moved(e.second.bottom);}
 for(auto& f:fieldList())if(GetParent(f.first)==w){f.second.top=moved(f.second.top);f.second.bottom=moved(f.second.bottom);}
 // A full repaint per glide step takes 10-30 ms, longer than a DWM frame, so DWM shows half-painted steps (doubled headings, cut cards).
 // Without pinned children or WS_EX_COMPOSITED, shift the pixels in one blit and repaint only the exposed strip and the children d() rounding puts 1 px off.
 if(!pinned&&!(GetWindowLongW(w,GWL_EXSTYLE)&WS_EX_COMPOSITED)){const int D=from==to?dy:d(to)-d(from);std::vector<std::pair<HWND,LONG>> off;
  for(HWND c=GetWindow(w,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT)){RECT r{};GetWindowRect(c,&r);MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&r),2);if(moved(r.top)!=r.top-D)off.push_back({c,moved(r.top)});}
  ScrollWindowEx(w,0,-D,nullptr,nullptr,nullptr,nullptr,SW_SCROLLCHILDREN|SW_INVALIDATE);
  for(auto&e:off){RECT r{};GetWindowRect(e.first,&r);MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&r),2);SetWindowPos(e.first,nullptr,r.left,e.second,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);}
  RedrawWindow(w,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);return;} // shortcut: card outlines are blitted by D, so one may sit 1 px off until the next full paint
 int n=0;for(HWND c=GetWindow(w,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT))++n;
 HDWP batch=BeginDeferWindowPos(std::max(n,1));
 for(HWND c=GetWindow(w,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT)){if(pinned&&pinned(c))continue;RECT r{};GetWindowRect(c,&r);MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&r),2);if(batch)batch=DeferWindowPos(batch,c,nullptr,r.left,moved(r.top),0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|SWP_NOCOPYBITS);else SetWindowPos(c,nullptr,r.left,moved(r.top),0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW);}
 if(batch)EndDeferWindowPos(batch);
 RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|((GetWindowLongW(w,GWL_EXSTYLE)&WS_EX_COMPOSITED)?0:RDW_UPDATENOW));} // one repaint, no erase; a composited window paints it in its own pass, as a single frame
// A composited window re-renders itself whenever any child repaints, and a list view's header (hot tracking, focus) then blanks now and
// then, even when nothing is touched. So a window turns WS_EX_COMPOSITED on only while no list is showing; scrollBy repaints either way.
inline void composite(HWND w,bool on){const LONG_PTR ex=GetWindowLongPtrW(w,GWL_EXSTYLE),want=on?(ex|WS_EX_COMPOSITED):(ex&~LONG_PTR(WS_EX_COMPOSITED));if(want!=ex)SetWindowLongPtrW(w,GWL_EXSTYLE,want);}
// Page scroll for layouts that place at d(y-scroll): from and to are the old and new scroll positions in DIPs.
inline void scrollPage(HWND w,int from,int to,bool(*pinned)(HWND)=nullptr){scrollBy(w,d(to)-d(from),pinned,from,to);}
// Wheel glide: each tick moves a third of the remaining distance (at least one unit) toward the target; when Windows'
// client-area animation is off, or the wheel is a precision touchpad (deltas not multiples of WHEEL_DELTA, already smooth),
// the move is applied at once. glideStep() returns the next position.
inline bool glideOn(){BOOL on=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&on,0);return on!=FALSE;}
inline int glideStep(int current,int target){const int left=target-current;if(!left)return current;const int move=left/3;return current+(move?move:(left>0?1:-1));}
// A window with no page scroll hands the wheel to its list wherever the pointer is; the guard stops a list that passes it back up.
inline LRESULT forwardWheel(HWND list,UINT m,WPARAM a,LPARAM b){static bool in=false;if(!in){in=true;SendMessageW(list,m,a,b);in=false;}return 0;}
// Checkboxes drawn as switches through comctl6 custom draw. The control stays a real checkbox, so the
// keyboard, BM_GETCHECK / BM_SETCHECK and screen readers work as before.
inline void toggle(HWND c){SetPropW(c,L"WaymarkToggle",(HANDLE)1);}
inline bool customDraw(LPARAM lp,LRESULT&result){auto c=reinterpret_cast<NMCUSTOMDRAW*>(lp);if(c->hdr.code!=NM_CUSTOMDRAW||!GetPropW(c->hdr.hwndFrom,L"WaymarkToggle"))return false;result=CDRF_DODEFAULT;if(c->dwDrawStage!=CDDS_PREPAINT)return true;
 HWND b=c->hdr.hwndFrom;RECT r{};GetClientRect(b,&r);HDC dc=c->hdc;const bool on=SendMessageW(b,BM_GETCHECK,0,0)==BST_CHECKED,disabled=!IsWindowEnabled(b),hot=(c->uItemState&CDIS_HOT)!=0,focus=(c->uItemState&CDIS_FOCUS)!=0&&!(SendMessageW(b,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS);
 HBRUSH back=CreateSolidBrush(surfaceBack(b));FillRect(dc,&r,back);DeleteObject(back);
 const int h=d(20),w=d(36),top=(r.top+r.bottom-h)/2;const RECT track{r.left+d(1),top,r.left+d(1)+w,top+h};
 COLORREF fill=on?(disabled?RGB(168,188,206):hot?RGB(15,69,114):accent):white,edge=on?fill:disabled?RGB(214,220,226):hot?RGB(96,114,132):RGB(134,150,166);
 if(highContrast){fill=GetSysColor(on?COLOR_HIGHLIGHT:COLOR_WINDOW);edge=GetSysColor(COLOR_WINDOWTEXT);}
 roundRect(dc,track,h/2,fill,edge,1.3f);const int k=on?d(12):d(10),kt=top+(h-k)/2;const RECT knob=on?RECT{track.right-d(4)-k,kt,track.right-d(4),kt+k}:RECT{track.left+d(5),kt,track.left+d(5)+k,kt+k};
 roundRect(dc,knob,k/2,highContrast?GetSysColor(on?COLOR_HIGHLIGHTTEXT:disabled?COLOR_GRAYTEXT:COLOR_WINDOWTEXT):on?white:disabled?RGB(200,208,216):edge,CLR_NONE);
 wchar_t caption[256]{};GetWindowTextW(b,caption,256);RECT t{track.right+d(10),r.top,r.right,r.bottom};auto old=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(b,WM_GETFONT,0,0)));SetBkMode(dc,TRANSPARENT);SetTextColor(dc,highContrast?GetSysColor(disabled?COLOR_GRAYTEXT:COLOR_WINDOWTEXT):disabled?RGB(146,157,168):ink);
 const UINT lines=(GetWindowLongW(b,GWL_STYLE)&BS_MULTILINE)?DT_WORDBREAK:DT_SINGLELINE|DT_END_ELLIPSIS; // BS_MULTILINE: a long label wraps beside the switch instead of being cut
 RECT f=t;DrawTextW(dc,caption,-1,&f,DT_LEFT|DT_CALCRECT|DT_NOPREFIX|(lines&~DT_END_ELLIPSIS));f.right=std::min(f.right,t.right);OffsetRect(&f,0,std::max<LONG>(0,(r.bottom-r.top-(f.bottom-f.top))/2));if(lines&DT_SINGLELINE)f=t;
 DrawTextW(dc,caption,-1,&f,DT_LEFT|DT_NOPREFIX|lines|((lines&DT_SINGLELINE)?DT_VCENTER:0));
 if(focus){RECT fr=t;DrawTextW(dc,caption,-1,&fr,DT_LEFT|DT_CALCRECT|DT_NOPREFIX|(lines&~DT_END_ELLIPSIS));fr.right=std::min(fr.right,t.right);OffsetRect(&fr,0,std::max<LONG>(0,(r.bottom-r.top-(fr.bottom-fr.top))/2));InflateRect(&fr,d(3),d(1));DrawFocusRect(dc,&fr);}
 SelectObject(dc,old);result=CDRF_SKIPDEFAULT;return true;}
// Report lists: a quiet header (muted semibold text on white, one hairline under it) instead of the stock chrome.
inline LRESULT CALLBACK listProc(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR){
 if(m==WM_NOTIFY){auto c=reinterpret_cast<NMCUSTOMDRAW*>(b);HWND header=reinterpret_cast<HWND>(SendMessageW(w,LVM_GETHEADER,0,0));if(c->hdr.hwndFrom==header&&c->hdr.code==NM_CUSTOMDRAW){
  auto paint=[&](RECT r){HBRUSH p=CreateSolidBrush(white);FillRect(c->hdc,&r,p);DeleteObject(p);RECT l{r.left,r.bottom-1,r.right,r.bottom};HBRUSH h=CreateSolidBrush(highContrast?GetSysColor(COLOR_WINDOWTEXT):RGB(222,228,234));FillRect(c->hdc,&l,h);DeleteObject(h);};
  if(c->dwDrawStage==CDDS_PREPAINT){RECT r{};GetClientRect(header,&r);paint(r);return CDRF_NOTIFYITEMDRAW|CDRF_NOTIFYPOSTPAINT;}
  if(c->dwDrawStage==CDDS_ITEMPREPAINT){RECT r=c->rc;paint(r);wchar_t text[128]{};HDITEMW item{};item.mask=HDI_TEXT|HDI_FORMAT;item.pszText=text;item.cchTextMax=128;SendMessageW(header,HDM_GETITEMW,c->dwItemSpec,reinterpret_cast<LPARAM>(&item));
   const bool right=(item.fmt&HDF_JUSTIFYMASK)==HDF_RIGHT; // a number column's title sits over its right-aligned values
   auto old=SelectObject(c->hdc,strong);SetBkMode(c->hdc,TRANSPARENT);SetTextColor(c->hdc,muted);r.left+=d(right?4:c->dwItemSpec?8:10);r.right-=d(right?7:4);DrawTextW(c->hdc,text,-1,&r,(right?DT_RIGHT:DT_LEFT)|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(c->hdc,old);return CDRF_SKIPDEFAULT;}
  if(c->dwDrawStage==CDDS_POSTPAINT){RECT r{},last{};GetClientRect(header,&r);const int n=int(SendMessageW(header,HDM_GETITEMCOUNT,0,0));if(n>0&&SendMessageW(header,HDM_GETITEMRECT,n-1,reinterpret_cast<LPARAM>(&last)))r.left=last.right;if(r.right>r.left)paint(r);return CDRF_DODEFAULT;}}}
 if(m==WM_NCDESTROY)RemoveWindowSubclass(w,listProc,8);return DefSubclassProc(w,m,a,b);}
inline void polishList(HWND list){SetWindowSubclass(list,listProc,8,0);reportListColors(list);InvalidateRect(list,nullptr,TRUE);}
inline std::wstring comboItem(HWND combo,int index){
 const auto length=SendMessageW(combo,CB_GETLBTEXTLEN,index,0);
 if(length<=0)return {};
 std::wstring text(std::size_t(length)+1,L'\0');
 SendMessageW(combo,CB_GETLBTEXT,index,reinterpret_cast<LPARAM>(text.data()));
 text.resize(std::size_t(length));return text;
}
// Paint the native ComboLBox without changing its items, navigation, notifications or accessibility provider.
inline void paintComboList(HWND list,HWND combo,HDC dc){
 RECT client{};GetClientRect(list,&client);FillRect(dc,&client,paper);
 const auto chosen=INT_PTR(GetPropW(list,L"WaymarkOpeningSelection"))-2;
 const auto focus=SendMessageW(list,LB_GETCARETINDEX,0,0);
 const auto count=SendMessageW(combo,CB_GETCOUNT,0,0);
 const auto saved=SaveDC(dc);
 SelectObject(dc,body);SetBkMode(dc,TRANSPARENT);
 for(auto i=SendMessageW(combo,CB_GETTOPINDEX,0,0);i>=0&&i<count;++i){
  RECT row{};if(SendMessageW(list,LB_GETITEMRECT,WPARAM(i),reinterpret_cast<LPARAM>(&row))==LB_ERR||row.top>=client.bottom)break;
  RECT tint=row;InflateRect(&tint,-d(3),-1);
  if(i==focus||i==chosen)roundRect(dc,tint,d(5),i==focus?tintAccent():tintSoft(),i==focus?hairline():CLR_NONE);
  if(i==chosen){
   RECT tick{row.left+d(7),row.top,row.left+d(25),row.bottom};
   glyph(dc,tick,0xE73E,accent,12);
  }
  RECT label=row;label.left+=d(30);label.right-=d(8);
  SetTextColor(dc,i==focus?accent:ink);
  const auto text=comboItem(combo,int(i));
  DrawTextW(dc,text.c_str(),-1,&label,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
 }
 RestoreDC(dc,saved);
}
inline constexpr UINT comboShowAll=WM_APP+15;
inline LRESULT CALLBACK comboListProc(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
 const auto combo=reinterpret_cast<HWND>(data);
 if(m==WM_NCDESTROY){RemovePropW(w,L"WaymarkOpeningSelection");RemoveWindowSubclass(w,comboListProc,11);}
 if(m==comboShowAll){
  if(!highContrast&&IsWindowVisible(w)){
   RECT client{};GetClientRect(w,&client);
   const auto height=SendMessageW(combo,CB_GETITEMHEIGHT,0,0);
   const auto count=SendMessageW(combo,CB_GETCOUNT,0,0);
   if(height>0&&count>0&&count<=client.bottom/height)SendMessageW(combo,CB_SETTOPINDEX,0,0);
  }
  return 0;
 }
 if(!highContrast){
  if(m==WM_WINDOWPOSCHANGED&&(reinterpret_cast<WINDOWPOS*>(lp)->flags&SWP_SHOWWINDOW))
   PostMessageW(w,comboShowAll,0,0);
  if(m==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(w,&ps);paintComboList(w,combo,dc);EndPaint(w,&ps);return 0;}
  if(m==WM_ERASEBKGND)return 1;
  if(m==WM_PRINTCLIENT){paintComboList(w,combo,reinterpret_cast<HDC>(wp));return 0;}
  if(m==WM_NCPAINT){
   const auto result=DefSubclassProc(w,m,wp,lp);
   auto dc=GetWindowDC(w);if(!dc)return result;
   RECT bounds{};GetWindowRect(w,&bounds);OffsetRect(&bounds,-bounds.left,-bounds.top);
   auto edge=CreateSolidBrush(accent);FrameRect(dc,&bounds,edge);DeleteObject(edge);ReleaseDC(w,dc);
   return result;
  }
 }
 const auto result=DefSubclassProc(w,m,wp,lp);
 if(!highContrast&&(m==WM_MOUSEMOVE||m==WM_MOUSEWHEEL||m==WM_VSCROLL||m==LB_SETCARETINDEX||m==LB_SETCURSEL||m==WM_KEYDOWN))
  InvalidateRect(w,nullptr,FALSE);
 return result;
}
inline LRESULT CALLBACK comboProc(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
 if(highContrast&&(m==WM_PAINT||m==WM_ERASEBKGND))return DefSubclassProc(w,m,wp,lp);
 switch(m){
 case WM_PAINT:{PAINTSTRUCT ps;HDC dc=BeginPaint(w,&ps);RECT r{};GetClientRect(w,&r);HDC mem=CreateCompatibleDC(dc);HBITMAP bmp=CreateCompatibleBitmap(dc,r.right,r.bottom);auto oldBitmap=SelectObject(mem,bmp);
  HBRUSH back=CreateSolidBrush(surfaceBack(w));FillRect(mem,&r,back);DeleteObject(back);const bool on=IsWindowEnabled(w)!=FALSE,focus=GetFocus()==w;RECT box=r;InflateRect(&box,-1,-1);
  roundRect(mem,box,d(6),on?white:RGB(245,247,249),focus?accent:RGB(196,206,216),focus?1.6f:1.f);
  const auto t=comboItem(w,int(SendMessageW(w,CB_GETCURSEL,0,0)));
  auto oldFont=SelectObject(mem,(HFONT)SendMessageW(w,WM_GETFONT,0,0));SetBkMode(mem,TRANSPARENT);SetTextColor(mem,on?ink:muted);RECT text{r.left+d(10),r.top,r.right-d(30),r.bottom};DrawTextW(mem,t.c_str(),-1,&text,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(mem,oldFont);
  glyph(mem,RECT{r.right-d(30),r.top,r.right-d(8),r.bottom},0xE70D,on?muted:RGB(170,180,190),10);BitBlt(dc,0,0,r.right,r.bottom,mem,0,0,SRCCOPY);SelectObject(mem,oldBitmap);DeleteObject(bmp);DeleteDC(mem);EndPaint(w,&ps);return 0;}
 case WM_ERASEBKGND:return 1;
 case WM_SETFOCUS:case WM_KILLFOCUS:case WM_ENABLE:case CB_SETCURSEL:{const LRESULT result=DefSubclassProc(w,m,wp,lp);InvalidateRect(w,nullptr,FALSE);return result;}
 case WM_KEYDOWN:case WM_CHAR:case WM_SYSKEYDOWN:{
  const auto result=DefSubclassProc(w,m,wp,lp);COMBOBOXINFO info{};info.cbSize=sizeof(info);
  if(SendMessageW(w,CB_GETDROPPEDSTATE,0,0)&&GetComboBoxInfo(w,&info))InvalidateRect(info.hwndList,nullptr,FALSE);
  return result;}
 case WM_NCDESTROY:RemoveWindowSubclass(w,comboProc,10);break;}
 return DefSubclassProc(w,m,wp,lp);}
inline LRESULT CALLBACK comboOwnerProc(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
 if(m==WM_COMMAND&&lp){
  const auto combo=reinterpret_cast<HWND>(lp);DWORD_PTR unused=0;
  const auto event=HIWORD(wp);
  if((event==CBN_DROPDOWN||event==CBN_CLOSEUP||event==CBN_SELCHANGE)&&GetWindowSubclass(combo,comboProc,10,&unused)){
   COMBOBOXINFO info{};info.cbSize=sizeof(info);
   if(GetComboBoxInfo(combo,&info)){
    if(event==CBN_DROPDOWN&&!highContrast){
     const auto count=SendMessageW(combo,CB_GETCOUNT,0,0);
     const auto stockWidth=SendMessageW(combo,CB_GETDROPPEDWIDTH,0,0);
     if(count>0&&stockWidth>0){
      auto dc=GetDC(combo);
      if(dc){
       auto font=SelectObject(dc,body);LONG longest=0;
       for(LRESULT i=0;i<count;++i){
        const auto text=comboItem(combo,int(i));SIZE size{};
        GetTextExtentPoint32W(dc,text.c_str(),int(text.size()),&size);longest=std::max(longest,size.cx);
       }
       SelectObject(dc,font);ReleaseDC(combo,dc);
       const auto needed=longest+d(56);
       if(needed>stockWidth&&SendMessageW(combo,CB_SETDROPPEDWIDTH,WPARAM(needed),0)!=CB_ERR)
        SetPropW(info.hwndList,L"WaymarkStockDropWidth",reinterpret_cast<HANDLE>(stockWidth));
      }
     }
     SetPropW(info.hwndList,L"WaymarkOpeningSelection",reinterpret_cast<HANDLE>(SendMessageW(combo,CB_GETCURSEL,0,0)+2));
     if(count>0){
      const auto height=SendMessageW(combo,CB_GETITEMHEIGHT,0,0);
      if(height>0&&SendMessageW(combo,CB_SETITEMHEIGHT,0,d(28))!=CB_ERR)
       SetPropW(info.hwndList,L"WaymarkStockRowHeight",reinterpret_cast<HANDLE>(height));
     }
    }else if(event==CBN_CLOSEUP){
     const auto width=RemovePropW(info.hwndList,L"WaymarkStockDropWidth");
     if(width)SendMessageW(combo,CB_SETDROPPEDWIDTH,reinterpret_cast<WPARAM>(width),0);
     const auto height=GetPropW(info.hwndList,L"WaymarkStockRowHeight");
     if(height)SendMessageW(combo,CB_SETITEMHEIGHT,0,reinterpret_cast<LPARAM>(height));
     RemovePropW(info.hwndList,L"WaymarkStockRowHeight");
     RemovePropW(info.hwndList,L"WaymarkOpeningSelection");
    }
    InvalidateRect(info.hwndList,nullptr,FALSE);InvalidateRect(combo,nullptr,FALSE);
   }
  }
 }
 if(m==WM_NCDESTROY)RemoveWindowSubclass(w,comboOwnerProc,12);
 return DefSubclassProc(w,m,wp,lp);
}
inline void dropdown(HWND c){
 if((GetWindowLongW(c,GWL_STYLE)&CBS_DROPDOWNLIST)!=CBS_DROPDOWNLIST)return;
 COMBOBOXINFO info{};info.cbSize=sizeof(info);
 if(!GetComboBoxInfo(c,&info))return;
 if(SetWindowSubclass(c,comboProc,10,0)&&SetWindowSubclass(GetParent(c),comboOwnerProc,12,0))
  SetWindowSubclass(info.hwndList,comboListProc,11,reinterpret_cast<DWORD_PTR>(c));
}
// Read-only text boxes show their scroll bar only when the text does not fit.
inline void fitScroll(HWND e){RECT r{};GetClientRect(e,&r);HDC dc=GetDC(e);auto old=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(e,WM_GETFONT,0,0)));TEXTMETRICW tm{};GetTextMetricsW(dc,&tm);SelectObject(dc,old);ReleaseDC(e,dc);ShowScrollBar(e,SB_VERT,LONG(SendMessageW(e,EM_GETLINECOUNT,0,0))*tm.tmHeight>r.bottom);}
// They are read-only, so Tab, Enter and Esc go to the window (next control, default button, close) instead of being trapped.
inline LRESULT CALLBACK scrollProc(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR){const LRESULT result=DefSubclassProc(w,m,a,b);if(m==WM_GETDLGCODE)return result&~(DLGC_WANTALLKEYS|DLGC_WANTTAB);if((m==WM_SETTEXT||m==WM_SIZE||m==EM_REPLACESEL)&&!GetPropW(w,L"WaymarkFitting")){SetPropW(w,L"WaymarkFitting",(HANDLE)1);fitScroll(w);RemovePropW(w,L"WaymarkFitting");}
 if(m==WM_NCDESTROY){RemovePropW(w,L"WaymarkFitting");RemoveWindowSubclass(w,scrollProc,9);}return result;}
inline void autoScroll(HWND e){SetWindowSubclass(e,scrollProc,9,0);fitScroll(e);}
// Explorer theme: slim Windows 11 scroll bars, row hover and soft selection for lists, trees and text boxes.
inline void modern(HWND c){SetWindowTheme(c,L"Explorer",nullptr);}
inline LRESULT color(HDC dc,HWND control){SetBkMode(dc,TRANSPARENT);auto role=(INT_PTR)GetPropW(control,L"WaymarkTextRole");SetTextColor(dc,role==1?muted:role==2?accent:ink);if(GetPropW(control,L"WaymarkField")&&!highContrast){SetBkColor(dc,white);return (LRESULT)paper;}if(GetPropW(GetParent(control),L"WaymarkSurface"))return (LRESULT)(onCard(control)?paper:canvas);return (LRESULT)(GetPropW(control,L"WaymarkCanvas")?canvas:paper);}
// Moves a child only when its rectangle changes, without copying its old pixels: a layout pass repaints only what moved.
// Immediate, not deferred: layouts read a child's size back straight after placing it.
inline void placePx(HWND c,int x,int y,int w,int h){w=std::max(w,1);h=std::max(h,1);RECT r{};GetWindowRect(c,&r);MapWindowPoints(nullptr,GetAncestor(c,GA_PARENT),reinterpret_cast<POINT*>(&r),2);if(r.left==x&&r.top==y&&r.right-r.left==w&&r.bottom-r.top==h)return;SetWindowPos(c,nullptr,x,y,w,h,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS);}
// For a ui::field the rect is the visible frame; the borderless edit sits inside it, vertically centred.
inline void place(HWND c,int x,int y,int w,int h){if(GetPropW(c,L"WaymarkField")){RECT frameRect{d(x),d(y),d(x+std::max(w,1)),d(y+std::max(h,1))};HWND p=GetParent(c);auto repaint=[&](RECT r){InflateRect(&r,d(2),d(2));InvalidateRect(p,&r,FALSE);};
  auto f=std::find_if(fieldList().begin(),fieldList().end(),[c](const std::pair<HWND,RECT>&e){return e.first==c;});if(f==fieldList().end()){fieldList().push_back({c,frameRect});repaint(frameRect);}else if(!EqualRect(&f->second,&frameRect)){repaint(f->second);repaint(frameRect);f->second=frameRect;}
  int line=d(20);placePx(c,frameRect.left+d(9),frameRect.top+(frameRect.bottom-frameRect.top-line)/2,std::max(1,int(frameRect.right-frameRect.left)-d(18)),line);return;}placePx(c,d(x),d(y),d(std::max(w,1)),d(std::max(h,1)));}
// The list ends on a whole row or group header: when it must scroll, its height is trimmed to the bottom of the last element that fits, so nothing is cut in half.
inline void wholeRows(HWND list,int groups){RECT c{},r{};GetClientRect(list,&c);int bottom=0;bool cut=false;
 auto seen=[&](const RECT&e){if(e.bottom<=e.top)return;if(e.bottom<=c.bottom)bottom=std::max<int>(bottom,e.bottom);else if(e.top<c.bottom)cut=true;};
 for(int i=0,n=ListView_GetItemCount(list);i<n;++i)if(ListView_GetItemRect(list,i,&r,LVIR_BOUNDS))seen(r);
 for(int g=0;g<groups;++g){r={};if(ListView_GetGroupRect(list,g,LVGGR_HEADER,&r))seen(r);}
 const int slack=c.bottom-bottom;if(!cut||bottom<=0||slack<=0)return;
 RECT w{};GetWindowRect(list,&w);MapWindowPoints(nullptr,GetParent(list),reinterpret_cast<POINT*>(&w),2);placePx(list,w.left,w.top,w.right-w.left,w.bottom-w.top-slack);}
// Home-style group heading (accent glyph and section title) for an owner-drawn static.
inline void drawGroup(DRAWITEMSTRUCT*d,wchar_t glyph){ui::buffered(d,[glyph](DRAWITEMSTRUCT*q){RECT r=q->rcItem;HBRUSH b=CreateSolidBrush(ui::ground);FillRect(q->hDC,&r,b);DeleteObject(b);RECT g=r;g.right=g.left+ui::d(22);ui::glyph(q->hDC,g,glyph,ui::accent,16);wchar_t name[64]{};GetWindowTextW(q->hwndItem,name,64);RECT x=r;x.left=g.right+ui::d(6);
  auto old=SelectObject(q->hDC,ui::section);SetBkMode(q->hDC,TRANSPARENT);SetTextColor(q->hDC,ui::ink);DrawTextW(q->hDC,name,-1,&x,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);SelectObject(q->hDC,old);});}
// Last line of a layout pass: repaint the window ground (cards, field frames) and every child that moved before WM_SIZE
// returns, so a newly exposed strip is never left black (paintSurface swallows WM_ERASEBKGND).
inline void laidOut(HWND w){InvalidateRect(w,nullptr,FALSE);RedrawWindow(w,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);}
// WM_SETTINGCHANGE is broadcast for many unrelated things (environment, taskbar, policy); only these change how we draw.
inline bool settingsChanged(WPARAM wp,LPARAM lp){const auto s=reinterpret_cast<const wchar_t*>(lp);return wp==SPI_SETHIGHCONTRAST||wp==SPI_SETNONCLIENTMETRICS||wp==SPI_SETCLIENTAREAANIMATION||(s&&(!lstrcmpW(s,L"ImmersiveColorSet")||!lstrcmpW(s,L"WindowsThemeElement")));}
inline void secondary(HWND c){SetPropW(c,L"WaymarkTextRole",(HANDLE)1);}
inline progress_card::Style progressStyle(){progress_card::Style s;s.dpi=dpi;s.title=section;s.body=body;s.caption=captionFont;s.strong=strong;s.back=white;s.ink=ink;s.muted=muted;s.highContrast=highContrast;s.round=[](HDC dc,RECT r,int radius,COLORREF fill,COLORREF edge){roundRect(dc,r,radius,fill,edge);};return s;}
inline bool workArea(HWND w,RECT& work){MONITORINFO info{sizeof(info)};if(GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&info)){work=info.rcWork;return true;}return SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0)!=FALSE;}
inline RECT fitWindowBounds(RECT wanted,const RECT& work){const LONG width=std::max(1L,std::min(wanted.right-wanted.left,work.right-work.left)),height=std::max(1L,std::min(wanted.bottom-wanted.top,work.bottom-work.top));const LONG x=std::max(work.left,std::min(wanted.left,work.right-width)),y=std::max(work.top,std::min(wanted.top,work.bottom-height));return {x,y,x+width,y+height};}
inline void initialSize(HWND w,int width,int height,UINT localDpi){RECT work{};if(!workArea(w,work))return;const int margin=MulDiv(20,static_cast<int>(localDpi),96),ww=std::max(1,std::min(MulDiv(width,static_cast<int>(localDpi),96),static_cast<int>(work.right-work.left)-margin)),hh=std::max(1,std::min(MulDiv(height,static_cast<int>(localDpi),96),static_cast<int>(work.bottom-work.top)-margin));SetWindowPos(w,nullptr,work.left+(work.right-work.left-ww)/2,work.top+(work.bottom-work.top-hh)/2,ww,hh,SWP_NOZORDER|SWP_NOACTIVATE);}
inline void initialSize(HWND w,int width,int height){initialSize(w,width,height,dpi);}
// ---- shared screen helpers (one copy for every screen) ----
// Test seam: a fixture assigns its own function here instead of showing real dialogs.
inline HRESULT (WINAPI*taskDialog)(const TASKDIALOGCONFIG*,int*,int*,BOOL*)=TaskDialogIndirect;
// A ring (anti-aliased through GDI+ when it is there): the track, then `share` of it from the top, clockwise.
inline void ring(HDC dc,RECT box,double share,COLORREF track,COLORREF fill,float width,float start=-90.f){auto&g=gdip();void*gr=nullptr;if(!g.ok||g.FromHDC(dc,&gr)!=0)return;g.Smoothing(gr,4);
 const float x=box.left+width/2,y=box.top+width/2,w=float(box.right-box.left)-width,h=float(box.bottom-box.top)-width;
 const auto arc=[&](float start,float sweep,COLORREF c){void*path=nullptr;void*pen=nullptr;g.CreatePath(0,&path);g.AddArc(path,x,y,w,h,start,sweep);g.Pen(argb(c),width,2,&pen);g.DrawPath(gr,pen,path);g.DeletePen(pen);g.DeletePath(path);};
 arc(0,360,track);if(share>0)arc(start,float(360*std::min(share,1.0)),fill);g.DeleteGraphics(gr);}
// Shows a prepared TaskDialog and returns the pressed button; IDCANCEL when the dialog could not be shown.
inline int askConfig(const TASKDIALOGCONFIG& c){int pressed=IDCANCEL;return SUCCEEDED(taskDialog(&c,&pressed,nullptr,nullptr))?pressed:IDCANCEL;}
// Question with one action button and a safe Cancel: Cancel is the default and Esc. `yes` is {id,text}; `no` is the Cancel caption; `expanded` (optional) is the details text.
// Returns yes.nButtonID or IDCANCEL. Pass the window as `owner` and the tool name as `caption` ("WayFix").
inline int ask(HWND owner,const wchar_t*caption,const wchar_t*instruction,const wchar_t*content,const std::wstring&expanded,TASKDIALOG_BUTTON yes,const wchar_t*no){TASKDIALOG_BUTTON buttons[]={yes,{IDCANCEL,no}};
 TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=owner;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;c.pszWindowTitle=caption;c.pszMainIcon=TD_WARNING_ICON;c.pszMainInstruction=instruction;c.pszContent=content;
 if(!expanded.empty())c.pszExpandedInformation=expanded.c_str();c.cButtons=2;c.pButtons=buttons;c.nDefaultButton=IDCANCEL;return askConfig(c);}
// One-button notice (OK is the default and Esc closes it). `icon` is a TD_*_ICON; `content` may be empty.
inline int notify(HWND owner,const wchar_t*caption,const wchar_t*instruction,const wchar_t*content,PCWSTR icon){TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=owner;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;c.dwCommonButtons=TDCBF_OK_BUTTON;c.nDefaultButton=IDOK;c.pszWindowTitle=caption;c.pszMainIcon=icon;c.pszMainInstruction=instruction;if(content&&*content)c.pszContent=content;return askConfig(c);}
// Width in pixels of `s` in `f`, measured on window `w` (call after ui::init so fonts are scaled).
inline int textPx(HWND w,HFONT f,const wchar_t*s){HDC dc=GetDC(w);if(!dc)return 0;HGDIOBJ old=SelectObject(dc,f);SIZE z{};GetTextExtentPoint32W(dc,s,int(wcslen(s)),&z);SelectObject(dc,old);ReleaseDC(w,dc);return z.cx;}
// Pixels a list column needs: its header (semibold) or its widest cell, plus padding. `w` is any window of the screen.
inline int fitColumn(HWND w,const wchar_t*head,std::initializer_list<const wchar_t*> cells){int n=textPx(w,strong,head);for(auto c:cells)n=std::max(n,textPx(w,body,c));return n+d(14);}
// Columns as wide as their content or header; the first gives way so nothing scrolls sideways; the last takes the rest.
// Call after the list has its final size and items.
inline void fitColumns(HWND list){
 const int n=Header_GetItemCount(ListView_GetHeader(list));if(n<2)return;RECT rc{};GetClientRect(list,&rc);int used=0;
 const HWND header=ListView_GetHeader(list);
 int tail=d(60);{wchar_t t[64]{};HDITEMW h{};h.mask=HDI_TEXT;h.pszText=t;h.cchTextMax=64;if(SendMessageW(header,HDM_GETITEMW,n-1,reinterpret_cast<LPARAM>(&h)))tail=textPx(list,strong,t)+d(22);} // the last column gives way to the header first, so names stay readable
 for(int c=0;c<n-1;++c){ListView_SetColumnWidth(list,c,LVSCW_AUTOSIZE_USEHEADER);wchar_t t[64]{};HDITEMW h{};h.mask=HDI_TEXT;h.pszText=t;h.cchTextMax=64;SendMessageW(header,HDM_GETITEMW,c,reinterpret_cast<LPARAM>(&h));
  const int w=(std::max)(ListView_GetColumnWidth(list,c),textPx(list,strong,t)+d(22)); // the header is painted semibold, wider than Windows measures it
  ListView_SetColumnWidth(list,c,w);used+=w;}
 if(used+tail>rc.right){const int first=ListView_GetColumnWidth(list,0),fitted=(std::min)(first,(std::max)(d(160),first-(used+tail-int(rc.right))));ListView_SetColumnWidth(list,0,fitted);used-=first-fitted;}
 ListView_SetColumnWidth(list,n-1,(std::max)(tail,int(rc.right)-used));
}
// DIP a button needs for its caption plus padding (the unit ui::place takes).
inline int fitButton(HWND b){wchar_t t[64]{};GetWindowTextW(b,t,64);return MulDiv(textPx(b,body,t)+d(28)+(GetPropW(b,L"WaymarkGlyph")?d(26):0),96,int(dpi));}
// Width of a list's vertical scrollbar for the window's own DPI (Per-Monitor v2), not the system DPI.
inline int scrollbarWidth(HWND w){static const auto forDpi=reinterpret_cast<int(WINAPI*)(int,UINT)>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetSystemMetricsForDpi"));return forDpi?forDpi(SM_CXVSCROLL,windowDpi(w)):GetSystemMetrics(SM_CXVSCROLL);}
// Static text drawn straight on the window canvas (no own background); `extra` adds STATIC styles such as SS_ENDELLIPSIS.
inline HWND canvasText(HWND parent,const wchar_t*value,int id,HFONT font=nullptr,DWORD extra=0){HWND c=text(parent,value,id,font,extra);SetPropW(c,L"WaymarkCanvas",(HANDLE)1);return c;}
}

