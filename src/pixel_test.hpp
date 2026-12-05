#pragma once
#include "native_ui.hpp"

namespace pixel_test {
inline constexpr COLORREF colors[]={RGB(0,0,0),RGB(255,255,255),RGB(255,0,0),RGB(0,255,0),RGB(0,0,255)};
inline constexpr wchar_t pickerClass[]=L"Waymark.PixelTest";
inline constexpr wchar_t screenClass[]=L"Waymark.PixelTest.Screen";
inline constexpr wchar_t instructions[]=L"Select a display. Click, press Space or press the arrow keys to change colors. Press Esc or right-click to exit full screen.";
struct Display { HMONITOR handle; RECT area; std::wstring device; };
struct State {
 HWND heading=nullptr,instructions=nullptr,display=nullptr,start=nullptr,screen=nullptr;
 std::vector<Display> displays;
 unsigned color=0;
};
inline BOOL CALLBACK collect(HMONITOR monitor,HDC,LPRECT,LPARAM parameter){
 MONITORINFOEXW info{};info.cbSize=sizeof(info);
 if(GetMonitorInfoW(monitor,&info)){
  auto& displays=*reinterpret_cast<std::vector<Display>*>(parameter);
  try{displays.push_back({monitor,info.rcMonitor,info.szDevice});}
  catch(...){return FALSE;}
 }
 return TRUE;
}
inline void refresh(State& state){
 const auto selected=SendMessageW(state.display,CB_GETCURSEL,0,0);
 const auto previous=selected>=0&&size_t(selected)<state.displays.size()?state.displays[size_t(selected)].device:L"";
 state.displays.clear();
 if(!EnumDisplayMonitors(nullptr,nullptr,collect,reinterpret_cast<LPARAM>(&state.displays)))state.displays.clear();
 SendMessageW(state.display,CB_RESETCONTENT,0,0);
 int active=0;
 for(size_t i=0;i<state.displays.size();++i){
  const auto& display=state.displays[i];
  const auto label=L"Display "+std::to_wstring(i+1)+L"  |  "+std::to_wstring(display.area.right-display.area.left)+
    L" × "+std::to_wstring(display.area.bottom-display.area.top)+L"  |  "+display.device;
  SendMessageW(state.display,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
  if(display.device==previous)active=int(i);
 }
 SendMessageW(state.display,CB_SETCURSEL,active,0);
 EnableWindow(state.start,!state.displays.empty());
}
inline LRESULT CALLBACK screenProc(HWND window,UINT message,WPARAM key,LPARAM data){
 auto state=reinterpret_cast<State*>(GetWindowLongPtrW(window,GWLP_USERDATA));
 if(message==WM_NCCREATE){
  state=static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(data)->lpCreateParams);
  SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state));
 }
 switch(message){
 case WM_ERASEBKGND:return 1;
 case WM_PAINT:{
  PAINTSTRUCT paint{};const HDC dc=BeginPaint(window,&paint);
  const auto brush=CreateSolidBrush(colors[state->color]);
  if(brush){FillRect(dc,&paint.rcPaint,brush);DeleteObject(brush);}
  EndPaint(window,&paint);return 0;
 }
 case WM_LBUTTONUP:
 case WM_KEYDOWN:
  if(message==WM_KEYDOWN&&key==VK_ESCAPE){DestroyWindow(window);return 0;}
  if(message==WM_LBUTTONUP||key==VK_RIGHT||key==VK_SPACE||key==VK_LEFT){
   const unsigned count=unsigned(_countof(colors));
   state->color=(state->color+(message==WM_KEYDOWN&&key==VK_LEFT?count-1:1))%count;
   InvalidateRect(window,nullptr,FALSE);return 0;
  }
  break;
 case WM_RBUTTONUP:case WM_DISPLAYCHANGE:case WM_CLOSE:DestroyWindow(window);return 0;
 case WM_ACTIVATE:if(LOWORD(key)==WA_INACTIVE&&IsWindowVisible(window)){DestroyWindow(window);return 0;}break;
 case WM_NCDESTROY:if(state)state->screen=nullptr;break;
 }
 return DefWindowProcW(window,message,key,data);
}
inline void start(HWND picker,State& state){
 if(state.screen)return;
 const auto selected=SendMessageW(state.display,CB_GETCURSEL,0,0);
 if(selected<0||size_t(selected)>=state.displays.size())return;
 const auto expected=state.displays[size_t(selected)];
 MONITORINFOEXW current{};current.cbSize=sizeof(current);
 if(!GetMonitorInfoW(expected.handle,&current)||expected.device!=current.szDevice||!EqualRect(&expected.area,&current.rcMonitor)){
  refresh(state);SetWindowTextW(state.instructions,L"The displays changed. Select a display again before starting.");return;
 }
 state.color=0;const auto area=current.rcMonitor;
 state.screen=CreateWindowExW(WS_EX_TOPMOST,screenClass,L"Waymark - Pixel test",WS_POPUP,
  area.left,area.top,area.right-area.left,area.bottom-area.top,picker,nullptr,GetModuleHandleW(nullptr),&state);
 if(!state.screen){SetWindowTextW(state.instructions,L"The full-screen test could not open. Try again.");return;}
 SetWindowTextW(state.instructions,instructions);
 ShowWindow(state.screen,SW_SHOW);
 if(state.screen)SetFocus(state.screen);
}
inline LRESULT CALLBACK pickerProc(HWND window,UINT message,WPARAM key,LPARAM data){
 auto state=reinterpret_cast<State*>(GetWindowLongPtrW(window,GWLP_USERDATA));
 if(message==WM_NCCREATE){
  state=static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(data)->lpCreateParams);
  SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state));
 }
 LRESULT painted=0;if(ui::paintSurface(window,message,painted))return painted;
 switch(message){
 case WM_CREATE:
  ui::init(window);ui::brand(window,128);ui::surface(window);
  state->heading=ui::text(window,L"LCD Dead Pixel Test",0,ui::title);
  state->instructions=ui::text(window,instructions,0);
  state->display=CreateWindowExW(0,WC_COMBOBOXW,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST,
    0,0,0,0,window,nullptr,GetModuleHandleW(nullptr),nullptr);
  if(!state->display)return -1;
  SendMessageW(state->display,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);
  state->start=ui::button(window,L"Start full-screen test",100,true);
  refresh(*state);return 0;
 case WM_SIZE:
  if(state&&state->start){
   const int width=MulDiv(LOWORD(data),96,int(ui::dpi))-48;
   ui::place(ui::brandControl,24,16,40,40);ui::place(state->heading,78,18,width-54,36);
   ui::place(state->instructions,24,62,width,62);
   ui::place(state->display,24,130,width,240);ui::place(state->start,24,182,220,36);
  }
  return 0;
 case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(data)->ptMinTrackSize={ui::d(460),ui::d(285)};return 0;
 case WM_DPICHANGED:
  ui::changeDpi(window,key,data);return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(key,data))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:
  ui::changeDpi(window,MAKELONG(ui::dpi,ui::dpi),0);
  ui::laidOut(window);return 0;
 case WM_CTLCOLORSTATIC:return ui::color(reinterpret_cast<HDC>(key),reinterpret_cast<HWND>(data));
 case WM_DRAWITEM:if(ui::drawButton(data))return TRUE;break;
 case WM_COMMAND:if(LOWORD(key)==100&&HIWORD(key)==BN_CLICKED){start(window,*state);return 0;}break;
 case WM_DISPLAYCHANGE:if(state->screen)DestroyWindow(state->screen);refresh(*state);return 0;
 case WM_DESTROY:ui::cleanup();PostQuitMessage(0);return 0;
 }
 return DefWindowProcW(window,message,key,data);
}
inline int run(HINSTANCE instance,int show){
 State state;
 WNDCLASSW cls{};cls.hInstance=instance;cls.lpszClassName=screenClass;cls.lpfnWndProc=screenProc;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
 if(!RegisterClassW(&cls))return 1;
 cls.lpszClassName=pickerClass;cls.lpfnWndProc=pickerProc;
 if(!RegisterClassW(&cls))return 1;
 HWND window=CreateWindowW(pickerClass,L"Waymark - LCD Dead Pixel Test",WS_OVERLAPPEDWINDOW,
   CW_USEDEFAULT,CW_USEDEFAULT,560,320,nullptr,nullptr,instance,&state);
 if(!window)return 1;
 ui::initialSize(window,560,320);ShowWindow(window,show);SetFocus(state.display);
 MSG message{};
 while(GetMessageW(&message,nullptr,0,0)>0){
  if(state.screen||!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
 }
 return int(message.wParam);
}
}
