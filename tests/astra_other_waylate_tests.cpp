#include "../src/waylate.cpp"
#include <cstdio>

int main(){
 ui::awareness();
 INITCOMMONCONTROLSEX common{sizeof(common),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES|ICC_LINK_CLASS};
 InitCommonControlsEx(&common);
 WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=windowProc;cls.lpszClassName=L"AstraWayLate";
 if(!RegisterClassW(&cls))return 2;
 const auto window=CreateWindowExW(WS_EX_CONTROLPARENT,cls.lpszClassName,L"",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
  0,0,1100,760,nullptr,nullptr,cls.hInstance,nullptr);
 if(!window)return 2;
 KillTimer(window,1);
 const auto shown=[](HWND link){return (GetWindowLongW(link,GWL_STYLE)&WS_VISIBLE)!=0;};
 bool ok=!shown(app.driveLink);
 app.run.phase=RunPhase::Stopped;
 SendMessageW(window,WM_SIZE,0,0);
 RECT link{},footer{};GetWindowRect(app.driveLink,&link);GetWindowRect(app.close,&footer);
 ok=ok&&shown(app.driveLink)&&link.bottom<footer.top;
 app.preview=true;
 SendMessageW(window,WM_SIZE,0,0);
 ok=ok&&!shown(app.driveLink);
 DestroyWindow(window);
 if(!ok)std::puts("Drive Health must stay in the fault card and be unavailable in replay preview.");
 return ok?0:1;
}
