#pragma once
#include "../../src/ui_tokens.hpp"
// One neutral light palette and a single muted blue accent (0xRRGGBB). ink, muted, accent, canvas and surface equal the suite's
// (WaymarkSuite native_ui.hpp: ink RGB(24,45,63), muted RGB(71,89,105), accent RGB(20,83,135), ground RGB(242,246,249), white).
struct UiColors {
    unsigned ink=0x182d3f,accent=0x145387,canvas=0xf2f6f9,muted=0x475969;
    unsigned surface=0xffffff,line=0xd0d4d9,tint=0xf0f3f7,hover=0xf2f6f9;
    unsigned hairline=0xdde2e8,danger=waymark_colors::danger,dangerHot=waymark_colors::dangerHot,dangerDown=waymark_colors::dangerDown,dangerOff=waymark_colors::dangerOff,accentHot=waymark_colors::accentHot,accentDown=waymark_colors::accentDown,accentOff=waymark_colors::accentOff;
    unsigned fieldEdge=0xb9c1ca,fieldOff=0xe2e6ea,buttonDown=waymark_colors::buttonDown,buttonEdgeHot=waymark_colors::buttonEdgeHot,buttonEdge=waymark_colors::buttonEdge,textOff=waymark_colors::textOff;
    unsigned buttonHot=waymark_colors::buttonHot,buttonOff=waymark_colors::buttonOff;
    unsigned selection=0xdbe7f3;
    unsigned folder=0xe7b94e;
    unsigned sizeTrack=0xe9edf2;
    unsigned stripe=0xfafbfc,partial=0x626b78,iconTab=0xc49839,iconFile=0x737d8b;
};
inline unsigned ColorRef(unsigned rgb) { return ((rgb&0xff)<<16)|(rgb&0xff00)|((rgb>>16)&0xff); }
#ifdef _WIN32
#include <windows.h>
#include <wchar.h>
#include <commctrl.h>
#pragma comment(lib,"comctl32.lib")
// Tool windows and dialogs: a canvas ground, white rounded cards, flat fields with a rounded frame and rounded
// command buttons (primary in the accent, a permanent delete in red). High contrast keeps the standard controls.
// One font set for every Files window, equal to the suite's native_ui.hpp: body 14 px, strong 13 px semibold, section 16 px
// semibold, caption 12 px, title 24 px semibold; Segoe UI Variable when installed, else Segoe UI; sizes scale with the window's DPI.
enum class UiRole { Body, Strong, Section, Caption, Title };
inline bool UiVariableFont() {
    static int has=-1;
    if (has<0) { has=0; LOGFONTW lf={}; lf.lfCharSet=DEFAULT_CHARSET; wcscpy_s(lf.lfFaceName,L"Segoe UI Variable Text"); HDC dc=GetDC(nullptr);
        EnumFontFamiliesExW(dc,&lf,[](const LOGFONTW*,const TEXTMETRICW*,DWORD,LPARAM p)->int { *reinterpret_cast<int*>(p)=1; return 0; },reinterpret_cast<LPARAM>(&has),0); ReleaseDC(nullptr,dc); }
    return has==1;
}
inline HFONT UiMakeFont(UiRole role,unsigned dpi) {
    const int size=role==UiRole::Body ? 14 : role==UiRole::Strong ? 13 : role==UiRole::Section ? 16 : role==UiRole::Caption ? 12 : 24;
    const int weight=role==UiRole::Body || role==UiRole::Caption ? FW_NORMAL : FW_SEMIBOLD;
    const wchar_t* face=!UiVariableFont() ? L"Segoe UI" : role==UiRole::Title ? L"Segoe UI Variable Display" : L"Segoe UI Variable Text";
    return CreateFontW(-MulDiv(size,static_cast<int>(dpi),96),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,face);
}
// List scrollbar width at the window's own DPI (Per-Monitor v2), not the system DPI.
inline int UiScrollbarWidth(HWND window) {
    using ForDpi=int(WINAPI*)(int,UINT); using WindowDpi=UINT(WINAPI*)(HWND); HMODULE user=GetModuleHandleW(L"user32.dll");
    auto metrics=reinterpret_cast<ForDpi>(reinterpret_cast<void*>(GetProcAddress(user,"GetSystemMetricsForDpi")));
    auto dpi=reinterpret_cast<WindowDpi>(reinterpret_cast<void*>(GetProcAddress(user,"GetDpiForWindow")));
    return metrics && dpi ? metrics(SM_CXVSCROLL,dpi(window)) : GetSystemMetrics(SM_CXVSCROLL);
}
// Every question, notice and error is a TaskDialog (same rules as the suite): a short instruction, plain content, the safe choice
// is the default and Esc/Alt+F4 answer it. Callers pass MessageBox-style flags so each return-value check keeps its meaning:
// MB_OK -> IDOK (default OK), MB_OKCANCEL -> IDOK/IDCANCEL (default Cancel), MB_YESNO -> IDYES/IDNO (default No; Esc returns IDCANCEL,
// which no caller treats as Yes). MB_ICONWARNING/MB_ICONERROR -> warning, others -> information, MB_ICONQUESTION -> none.
// Test seam: fixtures set UiDialogHook; it receives the finished config and returns the pressed id, so no dialog ever blocks.
inline int (*UiDialogHook)(const TASKDIALOGCONFIG&)=nullptr;
inline int UiAsk(HWND owner,const wchar_t* content,const wchar_t* instruction,UINT flags) {
    wchar_t title[96]={}; HWND root=owner ? GetAncestor(owner,GA_ROOT) : nullptr; if (root) GetWindowTextW(root,title,96);
    if (wcsncmp(title,L"Waymark - ",10)!=0) wcscpy_s(title,L"Waymark - WayFile");
    const UINT kind=flags&MB_TYPEMASK,icon=flags&MB_ICONMASK;
    TASKDIALOGCONFIG c={}; c.cbSize=sizeof(c); c.hwndParent=owner; c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT; c.pszWindowTitle=title;
    c.pszMainInstruction=instruction; c.pszContent=content;
    c.pszMainIcon=icon==MB_ICONWARNING || icon==MB_ICONERROR ? TD_WARNING_ICON : icon==MB_ICONQUESTION ? nullptr : TD_INFORMATION_ICON;
    int fallback=IDOK;
    if (kind==MB_YESNO) { c.dwCommonButtons=TDCBF_YES_BUTTON|TDCBF_NO_BUTTON; c.nDefaultButton=IDNO; fallback=IDNO; }
    else if (kind==MB_OKCANCEL) { c.dwCommonButtons=TDCBF_OK_BUTTON|TDCBF_CANCEL_BUTTON; c.nDefaultButton=IDCANCEL; fallback=IDCANCEL; }
    else { c.dwCommonButtons=TDCBF_OK_BUTTON; c.nDefaultButton=IDOK; }
    if (UiDialogHook) return UiDialogHook(c);
    int pressed=fallback; return SUCCEEDED(TaskDialogIndirect(&c,&pressed,nullptr,nullptr)) ? pressed : fallback;
}
inline void FillRound(HDC dc,RECT r,int radius,COLORREF fill,COLORREF edge,int width=1) {
    HBRUSH brush=CreateSolidBrush(fill); HPEN pen=CreatePen(PS_SOLID,width,edge);
    HGDIOBJ oldBrush=SelectObject(dc,brush),oldPen=SelectObject(dc,pen);
    RoundRect(dc,r.left,r.top,r.right,r.bottom,2*radius,2*radius);
    SelectObject(dc,oldBrush); SelectObject(dc,oldPen); DeleteObject(brush); DeleteObject(pen);
}
inline void PaintField(HDC dc,RECT frame,int radius,bool focus,bool enabled,int scale) {
    UiColors c; FillRound(dc,frame,radius,ColorRef(c.surface),focus ? ColorRef(c.accent) : enabled ? ColorRef(c.fieldEdge) : ColorRef(c.fieldOff),focus ? scale : 1);
}
// back: the colour behind the button, painted into its corners.
inline void PaintButton(const DRAWITEMSTRUCT* d,HFONT font,HFONT bold,int radius,COLORREF back,bool primary,bool danger,bool hot) {
    UiColors c; const bool disabled=(d->itemState&ODS_DISABLED)!=0,pressed=(d->itemState&ODS_SELECTED)!=0,focus=(d->itemState&ODS_FOCUS)!=0;
    const bool strong=primary || danger;
    COLORREF fill,edge,text;
    if (strong) {
        fill=disabled ? ColorRef(danger ? c.dangerOff : c.accentOff) : danger ? ColorRef(pressed ? c.dangerDown : hot ? c.dangerHot : c.danger)
            : ColorRef(pressed ? c.accentDown : hot ? c.accentHot : c.accent);
        edge=fill; text=ColorRef(c.surface);
    } else {
        fill=disabled ? ColorRef(c.surface) : pressed ? ColorRef(c.buttonDown) : hot ? ColorRef(c.buttonHot) : ColorRef(c.surface);
        edge=disabled ? ColorRef(c.buttonOff) : hot || pressed ? ColorRef(c.buttonEdgeHot) : ColorRef(c.buttonEdge); text=disabled ? ColorRef(c.textOff) : ColorRef(c.ink);
    }
    RECT r=d->rcItem; HBRUSH ground=CreateSolidBrush(back); FillRect(d->hDC,&r,ground); DeleteObject(ground);
    RECT shape={r.left,r.top,r.right-1,r.bottom-1}; FillRound(d->hDC,shape,radius,fill,edge);
    if (focus && !(d->itemState&ODS_NOFOCUSRECT)) { RECT ring=shape; InflateRect(&ring,-3,-3); HPEN pen=CreatePen(PS_DOT,1,strong ? ColorRef(c.surface) : ColorRef(c.accent));
        HGDIOBJ oldPen=SelectObject(d->hDC,pen),oldBrush=SelectObject(d->hDC,GetStockObject(NULL_BRUSH)); RoundRect(d->hDC,ring.left,ring.top,ring.right,ring.bottom,2*radius-4,2*radius-4);
        SelectObject(d->hDC,oldBrush); SelectObject(d->hDC,oldPen); DeleteObject(pen); }
    wchar_t caption[160]={}; GetWindowTextW(d->hwndItem,caption,160);
    HGDIOBJ oldFont=SelectObject(d->hDC,strong && bold ? bold : font); SetBkMode(d->hDC,TRANSPARENT); SetTextColor(d->hDC,text);
    if (pressed) OffsetRect(&r,0,1);
    DrawTextW(d->hDC,caption,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS); SelectObject(d->hDC,oldFont);
}
// Owner-drawn buttons repaint when the pointer enters or leaves; HotButton() tells PaintButton.
inline LRESULT CALLBACK HoverButtonProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if (m==WM_MOUSEMOVE && !GetPropW(h,L"WaymarkHot")) { SetPropW(h,L"WaymarkHot",reinterpret_cast<HANDLE>(1)); TRACKMOUSEEVENT t={sizeof(t),TME_LEAVE,h,0}; TrackMouseEvent(&t); InvalidateRect(h,nullptr,FALSE); }
    if (m==WM_MOUSELEAVE) { RemovePropW(h,L"WaymarkHot"); InvalidateRect(h,nullptr,FALSE); }
    if (m==WM_NCDESTROY) { RemovePropW(h,L"WaymarkHot"); RemoveWindowSubclass(h,HoverButtonProc,1); }
    return DefSubclassProc(h,m,w,l);
}
inline void TrackHover(HWND button) { SetWindowSubclass(button,HoverButtonProc,1,0); }
inline bool HotButton(HWND button) { return GetPropW(button,L"WaymarkHot")!=nullptr; }
// Report lists: a quiet header (muted semibold names on white over one hairline), as in the suite's apps.
inline LRESULT CALLBACK QuietHeaderProc(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR font) {
    if (m==WM_NOTIFY) { auto c=reinterpret_cast<NMCUSTOMDRAW*>(b); HWND header=reinterpret_cast<HWND>(SendMessageW(w,LVM_GETHEADER,0,0));
        if (c->hdr.hwndFrom==header && c->hdr.code==NM_CUSTOMDRAW) { UiColors colors;
            auto paint=[&](RECT r) { HBRUSH p=CreateSolidBrush(ColorRef(colors.surface)); FillRect(c->hdc,&r,p); DeleteObject(p); RECT l={r.left,r.bottom-1,r.right,r.bottom}; HBRUSH h=CreateSolidBrush(ColorRef(colors.hairline)); FillRect(c->hdc,&l,h); DeleteObject(h); };
            if (c->dwDrawStage==CDDS_PREPAINT) { RECT r={}; GetClientRect(header,&r); paint(r); return CDRF_NOTIFYITEMDRAW|CDRF_NOTIFYPOSTPAINT; }
            if (c->dwDrawStage==CDDS_ITEMPREPAINT) { RECT r=c->rc; paint(r); wchar_t text[128]={}; HDITEMW item={}; item.mask=HDI_TEXT; item.pszText=text; item.cchTextMax=128; SendMessageW(header,HDM_GETITEMW,c->dwItemSpec,reinterpret_cast<LPARAM>(&item));
                HGDIOBJ old=SelectObject(c->hdc,*reinterpret_cast<HFONT*>(font)); SetBkMode(c->hdc,TRANSPARENT); SetTextColor(c->hdc,ColorRef(colors.muted)); r.left+=c->dwItemSpec ? 6 : 8; r.right-=4;
                DrawTextW(c->hdc,text,-1,&r,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX); SelectObject(c->hdc,old); return CDRF_SKIPDEFAULT; }
            if (c->dwDrawStage==CDDS_POSTPAINT) { RECT r={},last={}; GetClientRect(header,&r); const int n=static_cast<int>(SendMessageW(header,HDM_GETITEMCOUNT,0,0)); if (n>0 && SendMessageW(header,HDM_GETITEMRECT,n-1,reinterpret_cast<LPARAM>(&last))) r.left=last.right; if (r.right>r.left) paint(r); return CDRF_DODEFAULT; }
        } }
    if (m==WM_NCDESTROY) RemoveWindowSubclass(w,QuietHeaderProc,8);
    return DefSubclassProc(w,m,a,b);
}
// font: where the semibold face for the column names lives (it may be replaced after a DPI change).
inline void QuietHeader(HWND list,HFONT* font) { SetWindowSubclass(list,QuietHeaderProc,8,reinterpret_cast<DWORD_PTR>(font)); }
// Title bar in the canvas colour (Windows 11; ignored elsewhere and in WinPE), as in the suite's apps.
inline void CanvasFrame(HWND w,bool plain=false) {
    using SetAttribute=HRESULT(WINAPI*)(HWND,DWORD,LPCVOID,DWORD); HMODULE dwm=LoadLibraryExW(L"dwmapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto set=dwm ? reinterpret_cast<SetAttribute>(reinterpret_cast<void*>(GetProcAddress(dwm,"DwmSetWindowAttribute"))) : nullptr;
    if (set) { UiColors colors; COLORREF caption=plain ? 0xffffffffu : ColorRef(colors.canvas),text=plain ? 0xffffffffu : ColorRef(colors.ink); set(w,35,&caption,sizeof(caption)); set(w,36,&text,sizeof(text)); }
    if (dwm) FreeLibrary(dwm);
}
inline bool HighContrastOn() { HIGHCONTRASTW hc={}; hc.cbSize=sizeof(hc); return SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0) && (hc.dwFlags&HCF_HIGHCONTRASTON); }
#endif
