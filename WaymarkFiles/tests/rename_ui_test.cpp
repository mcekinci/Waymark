// Exercise the real rename dialog only. No rename is accepted or performed.
#include "../src/waymark.hpp"
#include <cstdio>
static RECT smallWork={0,0,1366,728};
static BOOL WINAPI TestMonitorInfo(HMONITOR,LPMONITORINFO info){info->rcMonitor=smallWork;info->rcWork=smallWork;return TRUE;}
static bool injectedContrast=false;
static COLORREF mainCaption=0,mainText=0;
static BOOL WINAPI TestSettings(UINT action,UINT size,PVOID value,UINT flags){if(action==SPI_GETHIGHCONTRAST){static_cast<HIGHCONTRASTW*>(value)->dwFlags=injectedContrast?HCF_HIGHCONTRASTON:0;return TRUE;}return SystemParametersInfoW(action,size,value,flags);}
static HRESULT WINAPI TestFrame(HWND,DWORD attribute,LPCVOID value,DWORD){if(attribute==35)mainCaption=*static_cast<const COLORREF*>(value);if(attribute==36)mainText=*static_cast<const COLORREF*>(value);return S_OK;}
static FARPROC WINAPI TestProcAddress(HMODULE module,LPCSTR name){return !strcmp(name,"DwmSetWindowAttribute")?reinterpret_cast<FARPROC>(TestFrame):GetProcAddress(module,name);}
#define GetProcAddress TestProcAddress
#define SystemParametersInfoW TestSettings
#define GetMonitorInfoW TestMonitorInfo
#include "../src/app.cpp"
#undef GetMonitorInfoW
#undef SystemParametersInfoW
#undef GetProcAddress
static int failures=0;
static void Check(bool ok,const char* name){std::printf("%s: %s\n",ok?"PASS":"FAIL",name);failures+=!ok;}
static std::wstring seenTitle,seenContent,seenInstruction;static TASKDIALOGCONFIG seen={};static int answer=IDOK,shown=0;
static int RecordDialog(const TASKDIALOGCONFIG& c){++shown;seen=c;seenTitle=c.pszWindowTitle?c.pszWindowTitle:L"";seenContent=c.pszContent?c.pszContent:L"";seenInstruction=c.pszMainInstruction?c.pszMainInstruction:L"";return answer;}
static LOGFONTW FontOf(UiRole role,unsigned dpi){HFONT f=UiMakeFont(role,dpi);LOGFONTW lf={};GetObjectW(f,sizeof(lf),&lf);DeleteObject(f);return lf;}
static bool Inside(RECT a,RECT b){return b.left>=a.left&&b.top>=a.top&&b.right<=a.right&&b.bottom<=a.bottom&&b.right>b.left&&b.bottom>b.top;}
static void CheckControls(HWND h,RenameState& state){
    RECT client={};GetClientRect(h,&client);bool fit=true;
    for(HWND child=GetWindow(h,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)){
        RECT r={};GetWindowRect(child,&r);MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&r),2);fit=fit&&Inside(client,r);
    }
    Check(fit,"all rename fields, preview and actions fit compact client");
    RECT listBox={},button={};GetWindowRect(state.list,&listBox);GetWindowRect(state.ok,&button);Check(listBox.bottom<=button.top,"flexible preview leaves the action row unobscured");
}
int main(){
    INITCOMMONCONTROLSEX common={sizeof(common),ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&common);
    app.instance=GetModuleHandleW(nullptr);app.dpi=144;ReadColors();MakeFonts();app.white=CreateSolidBrush(SURFACE);
    WNDCLASSW c={};c.lpfnWndProc=RenameProc;c.hInstance=app.instance;c.lpszClassName=L"Waymark.RenameRegression";RegisterClassW(&c);
    RenameState state={};state.names={L"one.txt",L"two.txt"};
    HWND h=CreateWindowExW(WS_EX_DLGMODALFRAME,c.lpszClassName,L"",WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME,700,500,1120,850,nullptr,nullptr,app.instance,&state);
    RECT box={};GetWindowRect(h,&box);Check(Inside(smallWork,box),"initial rename window is constrained to simulated 1366x728 work area at 150% DPI");CheckControls(h,state);
    auto originalFont=SendMessageW(state.pattern,WM_GETFONT,0,0);
    RECT proposed={900,500,2020,1400};SendMessageW(h,WM_DPICHANGED,MAKELONG(192,192),reinterpret_cast<LPARAM>(&proposed));
    GetWindowRect(h,&box);Check(Inside(smallWork,box),"DPI change keeps rename window inside the work area");CheckControls(h,state);
    Check(SendMessageW(state.pattern,WM_GETFONT,0,0)!=originalFont,"rename control fonts refresh with dialog DPI");
    Check(app.dpi==144,"moving rename dialog does not change parent DPI");
    // Shared theme: suite palette, suite font spec, TaskDialog helper with its test seam.
    {UiColors c;Check(ColorRef(c.ink)==RGB(24,45,63)&&ColorRef(c.muted)==RGB(71,89,105)&&ColorRef(c.accent)==RGB(20,83,135)&&ColorRef(c.canvas)==RGB(242,246,249)&&ColorRef(c.surface)==RGB(255,255,255),"palette equals the suite's tokens");
     const LOGFONTW body=FontOf(UiRole::Body,192),strong=FontOf(UiRole::Strong,192),caption=FontOf(UiRole::Caption,96);
     Check(body.lfHeight==-28&&body.lfWeight==FW_NORMAL&&strong.lfHeight==-26&&strong.lfWeight==FW_SEMIBOLD&&caption.lfHeight==-12,"shared fonts: body 14 px, strong 13 px semibold, scaled by the window DPI");}
    UiDialogHook=RecordDialog;
    answer=IDYES;int r=UiAsk(nullptr,L"Body",L"Head",MB_YESNO|MB_ICONQUESTION);
    Check(r==IDYES&&shown==1&&seen.dwCommonButtons==(TDCBF_YES_BUTTON|TDCBF_NO_BUTTON)&&seen.nDefaultButton==IDNO&&!seen.pszMainIcon&&seenContent==L"Body"&&seenInstruction==L"Head","Yes/No question keeps its meaning and defaults to No");
    answer=IDCANCEL;r=UiAsk(nullptr,L"Body",L"Head",MB_OKCANCEL|MB_ICONWARNING|MB_DEFBUTTON2);
    Check(r==IDCANCEL&&seen.dwCommonButtons==(TDCBF_OK_BUTTON|TDCBF_CANCEL_BUTTON)&&seen.nDefaultButton==IDCANCEL&&seen.pszMainIcon==TD_WARNING_ICON&&(seen.dwFlags&TDF_ALLOW_DIALOG_CANCELLATION),"OK/Cancel defaults to Cancel and Esc closes it");
    answer=IDOK;r=UiAsk(nullptr,L"Body",L"Head",MB_OK|MB_ICONINFORMATION);Check(r==IDOK&&seen.dwCommonButtons==TDCBF_OK_BUTTON&&seen.pszMainIcon==TD_INFORMATION_ICON,"notice has one OK button");
    Check(seenTitle==L"Waymark - WayFile","dialog without a Waymark owner is titled Waymark - WayFile");
    {HWND owner=CreateWindowExW(0,L"STATIC",L"Waymark - Toolkit",WS_POPUP,0,0,10,10,nullptr,nullptr,app.instance,nullptr);UiAsk(owner,L"Body",L"Head",MB_OK);Check(seenTitle==L"Waymark - Toolkit","dialog takes its title from the owner window");
     SetWindowTextW(owner,L"Compare");UiAsk(owner,L"Body",L"Head",MB_OK);Check(seenTitle==L"Waymark - WayFile","an owner title outside the house pattern falls back");DestroyWindow(owner);}
    shown=0;Alert(L"The folder is unavailable.",0);
    Check(shown==1&&seenContent==L"The folder is unavailable."&&seenInstruction==L"Action not completed","an error without a Windows code shows no 'completed successfully' line");
    Alert(L"The folder is unavailable.",ERROR_ACCESS_DENIED);Check(seenContent.size()>26&&seenContent.find(L"The folder is unavailable.")==0,"an error with a Windows code appends its text");
    UiDialogHook=nullptr;
    DestroyWindow(h);HWND themeWindow=CreateWindowW(L"STATIC",L"Theme fixture",WS_POPUP,0,0,200,100,nullptr,nullptr,app.instance,nullptr);app.card=themeWindow;
    for(bool hc:{false,true,false}){injectedContrast=hc;for(UINT message:{WM_THEMECHANGED,WM_SETTINGCHANGE,WM_SYSCOLORCHANGE}){WindowProc(themeWindow,message,0,0);Check(app.highContrast==hc&&mainCaption==(hc?0xffffffffu:ColorRef(UiColors{}.canvas))&&mainText==(hc?0xffffffffu:ColorRef(UiColors{}.ink)),"Files main refresh reapplies native frame and paired colors");}}
    app.card=nullptr;DestroyWindow(themeWindow);DeleteObject(app.font);DeleteObject(app.bold);DeleteObject(app.small);DeleteObject(app.titleFont);for(HBRUSH brush:{app.background,app.white,app.tint,app.stripe})if(brush)DeleteObject(brush);
    return failures?1:0;
}
