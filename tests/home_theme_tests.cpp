#define UNICODE
#define _UNICODE
#include <windows.h>
#include <string>
static std::wstring aboutText;
static COLORREF recordedCaption=0,recordedText=0;
static HRESULT WINAPI fixtureDwm(HWND,DWORD attribute,LPCVOID value,DWORD){if(attribute==35)recordedCaption=*static_cast<const COLORREF*>(value);if(attribute==36)recordedText=*static_cast<const COLORREF*>(value);return S_OK;}
static FARPROC WINAPI fixtureProc(HMODULE module,LPCSTR name){return !strcmp(name,"DwmSetWindowAttribute")?reinterpret_cast<FARPROC>(fixtureDwm):GetProcAddress(module,name);}
#define GetProcAddress fixtureProc
static int fixtureMessageBox(HWND,LPCWSTR text,LPCWSTR,UINT){aboutText=text;return IDOK;}
#define MessageBoxW fixtureMessageBox
#define wWinMain existingHomeMain
#include "../src/waymark_home.cpp"
#undef wWinMain
#undef MessageBoxW
#undef GetProcAddress
#include <iostream>
int main(){
 ui::awareness();INITCOMMONCONTROLSEX common{sizeof(common),ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&common);preview=true;
 WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"Waymark.ThemeFixture";cls.lpfnWndProc=proc;RegisterClassW(&cls);
 HWND window=CreateWindowW(cls.lpszClassName,L"Waymark",WS_OVERLAPPEDWINDOW,0,0,1100,820,nullptr,nullptr,cls.hInstance,nullptr);int failures=0;
 auto check=[&](bool ok,const char* label){if(!ok){std::cout<<"FAIL "<<label<<'\n';++failures;}};
 wchar_t label[128]{};GetWindowTextW(groups[0],label,128);check(!wcscmp(label,L"Start here"),"Start here labels the priority row");
 HWND next=nullptr;
 check(IsWindow(statusCells[0])&&!(GetWindowLongW(statusCells[0],GWL_STYLE)&WS_TABSTOP),"the Windows version cell is static context");
 for(int i=1;i<int(_countof(statusCells));++i){next=GetNextDlgTabItem(window,next,FALSE);check(next==statusCells[i],"health shortcut keyboard order matches visual order");}
 {const auto& f=home_findings::c;for(HWND h:{f.job,f.label,f.start,f.cancel,f.copy,f.save,f.clear,f.row[0],f.row[1],f.row[2],f.tick}){if(!(GetWindowLongPtrW(h,GWL_STYLE)&WS_VISIBLE))continue;next=GetNextDlgTabItem(window,next,FALSE);check(next==h,"the Findings card follows the status strip in keyboard order");}}
 for(int index:home::cardOrder){if(!IsWindowEnabled(buttons[index]))continue; /* a disabled card (Waymark PE on 32-bit Windows) is skipped by Tab */ next=GetNextDlgTabItem(window,next,FALSE);check(next==buttons[index],"card keyboard order matches visual order");for(size_t l=0;l<home::links.size();++l)if(home::links[l].tool==index){next=GetNextDlgTabItem(window,next,FALSE);check(next==links[l],"each card's links follow it in keyboard order");}}
 for(UINT dpi:{96u,144u,192u}){ui::init(window,dpi);fonts();for(int width:{680,760,1100}){SetWindowPos(window,nullptr,0,0,ui::d(width),ui::d(820),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);layoutHome(window);RECT file{},support{},group{};GetWindowRect(buttons[0],&file);GetWindowRect(buttons[6],&support);GetWindowRect(groups[1],&group);check(file.top<group.top&&support.bottom<=group.top,"both top-group cards precede remaining groups at each DPI");check(file.right<=support.left||file.bottom<=support.top,"top-group cards do not overlap at each DPI");}}
 HIGHCONTRASTW hc{sizeof(hc)};SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0);bool actual=(hc.dwFlags&HCF_HIGHCONTRASTON)!=0;
 ui::highContrast=!actual;SendMessageW(window,WM_THEMECHANGED,0,0);check(ui::highContrast==actual,"Home reloads theme state");
 SendMessageW(window,WM_COMMAND,35,0);check(noticeText==L"Preview: About Waymark selected. No tool was opened.","Help About routes the native page in preview without launching");
 ui::highContrast=true;ui::frame(window);check(recordedCaption==0xffffffff&&recordedText==0xffffffff,"high contrast restores native title bar colors");ui::white=ui::ground=RGB(0,0,0);ui::ink=ui::muted=RGB(255,255,255);ui::accent=RGB(255,255,0);
 HDC dc=CreateCompatibleDC(nullptr);HBITMAP bitmap=CreateBitmap(400,180,1,32,nullptr);auto old=SelectObject(dc,bitmap);DRAWITEMSTRUCT draw{};draw.hDC=dc;draw.hwndItem=buttons[0];draw.rcItem={0,0,400,180};
 for(int state=0;state<5;++state){draw.itemState=state==2?ODS_FOCUS:state==3?ODS_SELECTED:state==4?ODS_DISABLED:0;ui::drawTile(&draw,state==1,state==3,state==4);check(GetPixel(dc,8,80)==ui::white,"high contrast tile keeps paired background in every state");}
 SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);DestroyWindow(window);std::cout<<"Home/theme fixture: "<<failures<<" failures; no OS theme changes or tools launched\n";return failures?1:0;
}
