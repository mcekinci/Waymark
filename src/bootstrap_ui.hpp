#pragma once
// The startup window and dialogs shared by both bootstraps (fast_bootstrap.cpp, compact_bootstrap.cpp) and by Setup's
// progress area: the suite palette and fonts (native_ui.hpp) and the shared progress card instead of a stock bar.
// These programs are built with the normal runtime (/MT), so native_ui.hpp is usable; nothing here needs an import
// that the packed launchers' manifest cannot satisfy.
#include "native_ui.hpp"
namespace bootui {
constexpr int viewId=21;
inline HWND window=nullptr,heading=nullptr,sub=nullptr,view=nullptr;
inline progress_card::Card job;
inline bool closeRequested=false; // the window's close button was used; the program turns this into its own cancel
inline void refresh(bool text=false){if(!view)return;if(text)SetWindowTextW(view,progress_card::summary(job).c_str());InvalidateRect(view,nullptr,FALSE);}
inline void say(const std::wstring&title){job.title=title;refresh(true);}
inline void progress(int permille){job.permille=std::clamp(permille,0,1000);refresh();}
inline bool paintJob(DRAWITEMSTRUCT*p){if(!p||p->CtlID!=UINT(viewId))return false;ui::buffered(p,[](DRAWITEMSTRUCT*d){progress_card::draw(d->hDC,d->rcItem,job,ui::progressStyle());});return true;}
// Sizes the client area to a DIP size at the window's own DPI (frame included) and centres it on the work area.
inline void sizeClient(HWND w,int cx,int cy){RECT r{0,0,ui::d(cx),ui::d(cy)};using F=BOOL(WINAPI*)(LPRECT,DWORD,BOOL,DWORD,UINT);static const auto adjust=reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"AdjustWindowRectExForDpi")));
 const DWORD style=DWORD(GetWindowLongPtrW(w,GWL_STYLE));if(adjust)adjust(&r,style,FALSE,0,ui::dpi);else AdjustWindowRectEx(&r,style,FALSE,0);ui::initialSize(w,MulDiv(int(r.right-r.left),96,int(ui::dpi)),MulDiv(int(r.bottom-r.top),96,int(ui::dpi)));}
inline void arrange(){if(!view)return;ui::clearCards(window);ui::place(ui::brandControl,24,20,40,40);ui::place(heading,80,18,416,32);ui::place(sub,80,52,416,22);ui::card(window,24,90,472,96);ui::place(view,40,102,440,progress_card::height(job,440));ui::laidOut(window);}
inline LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){if(LRESULT painted=0;ui::paintSurface(w,m,painted))return painted;
 switch(m){
 case WM_CTLCOLORSTATIC:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
 case WM_DRAWITEM:if(paintJob(reinterpret_cast<DRAWITEMSTRUCT*>(b)))return TRUE;break;
 case WM_DPICHANGED:ui::changeDpi(w,a,b);arrange();return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(a,b))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:if(view){ui::changeDpi(w,MAKELONG(ui::dpi,ui::dpi),0);arrange();}return 0;
 case WM_CLOSE:closeRequested=true;job.title=L"Stopping preparation...";refresh(true);return 0;}
 return DefWindowProcW(w,m,a,b);}
// Creates the window hidden. The caller shows it when the work takes long enough to be seen.
inline bool create(const wchar_t*title,const wchar_t*head,const wchar_t*about){ui::awareness();INITCOMMONCONTROLSEX c{sizeof(c),ICC_STANDARD_CLASSES};InitCommonControlsEx(&c);
 WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=proc;wc.lpszClassName=L"WaymarkStartup";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);
 window=CreateWindowW(wc.lpszClassName,title,WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,100,100,nullptr,nullptr,wc.hInstance,nullptr);if(!window)return false;
 ui::init(window);ui::surface(window);heading=ui::canvasText(window,head,1,ui::title);sub=ui::canvasText(window,about,2);ui::secondary(sub);
 view=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,window,reinterpret_cast<HMENU>(INT_PTR(viewId)),GetModuleHandleW(nullptr),nullptr);
 sizeClient(window,520,210);arrange();refresh(true);return true;}
inline void show(){if(!window)return;ShowWindow(window,SW_SHOW);UpdateWindow(window);}
inline void destroy(){if(window)DestroyWindow(window);window=heading=sub=view=nullptr;ui::cleanup();}
// TaskDialogIndirect exists only in comctl32 v6. The packed launchers carry a manifest without it, so it is looked up at
// run time (no import: the launcher still starts) and the stock message box is the last resort. Fixtures assign dialogHook.
inline HRESULT (WINAPI*dialogHook)(const TASKDIALOGCONFIG*,int*,int*,BOOL*)=nullptr;
inline int dialog(const TASKDIALOGCONFIG&c,UINT fallbackFlags){using F=HRESULT(WINAPI*)(const TASKDIALOGCONFIG*,int*,int*,BOOL*);F f=dialogHook;ui::awareness();
 if(!f){HMODULE m=GetModuleHandleW(L"comctl32.dll");if(!m)m=LoadLibraryW(L"comctl32.dll");f=m?reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m,"TaskDialogIndirect"))):nullptr;}
 int pressed=0;if(f&&SUCCEEDED(f(&c,&pressed,nullptr,nullptr)))return pressed;
 std::wstring text=c.pszMainInstruction?c.pszMainInstruction:L"";if(c.pszContent){if(!text.empty())text+=L"\n\n";text+=c.pszContent;}
 return MessageBoxW(c.hwndParent,text.c_str(),c.pszWindowTitle,fallbackFlags);}
// One OK button; `content` may be null.
inline void notice(const wchar_t*instruction,const wchar_t*content,PCWSTR icon=TD_WARNING_ICON){TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;c.dwCommonButtons=TDCBF_OK_BUTTON;c.nDefaultButton=IDOK;
 c.pszWindowTitle=L"Waymark";c.pszMainIcon=icon;c.pszMainInstruction=instruction;c.pszContent=content;dialog(c,MB_OK|(icon==TD_INFORMATION_ICON?MB_ICONINFORMATION:MB_ICONWARNING));}
// A question with one action and Cancel; Cancel is the default and Esc. True only when the action was chosen.
inline bool confirm(const wchar_t*instruction,const wchar_t*content,const wchar_t*action){TASKDIALOG_BUTTON buttons[]={{IDYES,action},{IDCANCEL,L"Cancel"}};
 TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;c.pszWindowTitle=L"Waymark";c.pszMainIcon=TD_WARNING_ICON;c.pszMainInstruction=instruction;c.pszContent=content;c.cButtons=2;c.pButtons=buttons;c.nDefaultButton=IDCANCEL;
 return dialog(c,MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)==IDYES;}
}
