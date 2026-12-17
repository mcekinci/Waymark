#define PEB_PREVIEW
#include "../src/pe_builder.cpp"
#include <cstdio>

int main(){
 const auto scratch=fs::temp_directory_path()/(L"astra-pe-layout-"+std::to_wstring(GetCurrentProcessId()));
 SetEnvironmentVariableW(L"LOCALAPPDATA",scratch.c_str());
 SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",nullptr);
 ui::awareness();
 INITCOMMONCONTROLSEX common{sizeof(common),ICC_STANDARD_CLASSES};
 InitCommonControlsEx(&common);
 WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=proc;cls.lpszClassName=L"AstraPeBuilder";
 if(!RegisterClassW(&cls))return 2;
 const auto w=CreateWindowExW(WS_EX_CONTROLPARENT,cls.lpszClassName,L"",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
  0,0,840,780,nullptr,nullptr,cls.hInstance,nullptr);
 if(!w)return 2;
 struct Screen{int width,height;UINT dpi;};
 bool ok=true;
 for(const auto screen:{Screen{1024,768,96},Screen{1366,768,120},Screen{1920,1080,144}}){
  const auto d=[&](int value){return MulDiv(value,screen.dpi,96);};
  const int width=(std::min)(d(840),screen.width-d(20)),height=(std::min)(d(780),screen.height-d(60));
  RECT bounds{0,0,width,height};
  SendMessageW(w,WM_DPICHANGED,MAKELONG(screen.dpi,screen.dpi),reinterpret_cast<LPARAM>(&bounds));
  SetWindowPos(w,nullptr,0,0,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
  const HWND viewport=GetParent(note);
  RECT before{},after{},body{},last{},focused{};
  GetWindowRect(build,&before);
  GetClientRect(viewport,&body);
  MapWindowPoints(viewport,nullptr,reinterpret_cast<POINT*>(&body),2);
  SendMessageW(viewport,WM_VSCROLL,SB_TOP,0);
  SendMessageW(pawnio,WM_SETFOCUS,0,0);
  GetWindowRect(pawnio,&focused);
  SendMessageW(viewport,WM_VSCROLL,SB_BOTTOM,0);
  GetWindowRect(build,&after);GetWindowRect(note,&last);
  ok=ok&&viewport!=w&&EqualRect(&before,&after)&&last.top>=body.top&&last.bottom<=body.bottom&&body.bottom<=after.top&&
   focused.top>=body.top&&focused.bottom<=body.bottom;
 }
 DestroyWindow(w);
 fs::remove_all(scratch);
 if(!ok)std::puts("The last setup note must scroll into the viewport while Build stays fixed.");
 return ok?0:1;
}
