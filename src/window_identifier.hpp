#pragma once
#include "native_ui.hpp"

namespace window_identifier {
inline constexpr wchar_t className[]=L"Waymark.WindowIdentifier";
inline constexpr wchar_t ready[]=L"Choose Pick window to inspect a window. Details stay visible after the target closes.";
struct State {
 HWND heading=nullptr,status=nullptr,details=nullptr,pick=nullptr,copy=nullptr;
 bool picking=false;
};
inline std::wstring oneLine(std::wstring text){
 for(auto& character:text)if(character<L' '||character==0x7f)character=L' ';
 return text;
}
inline std::wstring snapshot(HWND target,HWND owner,POINT point){
 if(!target||!IsWindow(target)||(owner&&GetAncestor(target,GA_ROOT)==owner))return {};
 DWORD pid=0;
 const DWORD thread=GetWindowThreadProcessId(target,&pid);
 if(!thread||!pid)return {};
 HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid);
 wchar_t title[2048]{},type[256]{},handle[32]{};
 GetWindowTextW(target,title,_countof(title));
 GetClassNameW(target,type,_countof(type));
 swprintf_s(handle,L"%p",target);
 RECT rect{};
 const bool haveBounds=GetWindowRect(target,&rect)!=FALSE;
 using DpiProbe=UINT(WINAPI*)(HWND);
 const auto dpiProbe=reinterpret_cast<DpiProbe>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetDpiForWindow")));
 const UINT dpi=dpiProbe?dpiProbe(target):0;
 std::wstring image=L"Unavailable";
 if(process){
  wchar_t path[32768];
  DWORD size=_countof(path);
  if(QueryFullProcessImageNameW(process,0,path,&size))image.assign(path,size);
 }
 DWORD finalPid=0;
 const bool stillRunning=!process||WaitForSingleObject(process,0)==WAIT_TIMEOUT;
 if(process)CloseHandle(process);
 if(!stillRunning||GetWindowThreadProcessId(target,&finalPid)!=thread||finalPid!=pid)return {};
 auto line=[](const wchar_t* label,const std::wstring& value){
  return std::wstring(label)+L"  "+value+L"\r\n";
 };
 return line(L"Title",title[0]?oneLine(title):L"(none)")+
  line(L"Class",type[0]?oneLine(type):L"Unavailable")+
  line(L"Process ID",std::to_wstring(pid))+line(L"Thread ID",std::to_wstring(thread))+
  line(L"Image path",image)+line(L"Window handle",handle)+
  line(L"Bounds",haveBounds?std::to_wstring(rect.right-rect.left)+L" × "+std::to_wstring(rect.bottom-rect.top)+
       L" at "+std::to_wstring(rect.left)+L", "+std::to_wstring(rect.top):L"Unavailable")+
  line(L"DPI",dpi?std::to_wstring(dpi):L"Unavailable")+
  line(L"Cursor",std::to_wstring(point.x)+L", "+std::to_wstring(point.y));
}
inline void stop(HWND window,State& state,const wchar_t* message){
 state.picking=false;
 if(GetCapture()==window)ReleaseCapture();
 SetCursor(LoadCursorW(nullptr,IDC_ARROW));
 SetWindowTextW(state.status,message);
 SetWindowTextW(state.pick,L"Pick window");
}
inline void select(HWND window,State& state){
 POINT point{};
 const bool located=GetCursorPos(&point)!=FALSE;
 const auto target=located?WindowFromPoint(point):nullptr;
 stop(window,state,L"Reading window details...");
 const auto details=snapshot(target,window,point);
 if(details.empty()){
  SetWindowTextW(state.status,L"No inspectable window was selected. Try Pick window again.");
  return;
 }
 SetWindowTextW(state.details,details.c_str());EnableWindow(state.copy,TRUE);
 SetWindowTextW(state.status,L"Details captured. Pick again to inspect another window.");
}
inline LRESULT CALLBACK proc(HWND window,UINT message,WPARAM value,LPARAM data){
 auto state=reinterpret_cast<State*>(GetWindowLongPtrW(window,GWLP_USERDATA));
 if(message==WM_NCCREATE){
  state=static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(data)->lpCreateParams);
  SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state));
 }
 LRESULT painted=0;
 if(ui::paintSurface(window,message,painted))return painted;
 switch(message){
 case WM_CREATE:
  ui::init(window);ui::brand(window,127);ui::surface(window);
  state->heading=ui::text(window,L"Window Identifier",0,ui::title);
  state->status=ui::text(window,ready,0);
  state->pick=ui::button(window,L"Pick window",100,true);
  state->copy=ui::button(window,L"Copy details",101);
  state->details=CreateWindowExW(0,WC_EDITW,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|ES_READONLY|ES_MULTILINE|ES_AUTOVSCROLL,
   0,0,0,0,window,nullptr,GetModuleHandleW(nullptr),nullptr);
  if(!state->details)return -1;
  SetWindowTextW(state->details,L"Nothing picked yet.\r\n\r\n1. Choose Pick window.\r\n2. Click the window to identify. Its title, program and size appear here.");
  SendMessageW(state->details,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);ui::autoScroll(state->details); // a white card; its scrollbar shows only when the details overflow
  EnableWindow(state->copy,FALSE);return 0;
 case WM_SIZE:
  if(state&&state->details){
   const int width=MulDiv(LOWORD(data),96,int(ui::dpi))-48,height=MulDiv(HIWORD(data),96,int(ui::dpi));
   ui::place(ui::brandControl,24,16,40,40);ui::place(state->heading,78,18,width-54,36);
   ui::place(state->status,24,62,width,48);ui::place(state->pick,24,112,142,34);
   ui::place(state->copy,176,112,142,34);const int cardH=std::max(60,height-182);ui::clearCards(window);ui::card(window,24,158,width,cardH);ui::place(state->details,40,172,width-28,std::max(1,cardH-28));
  }
  return 0;
 case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(data)->ptMinTrackSize={ui::d(460),ui::d(355)};return 0;
 case WM_DPICHANGED:ui::changeDpi(window,value,data);return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(value,data))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:
  ui::changeDpi(window,MAKELONG(ui::dpi,ui::dpi),0);
  ui::laidOut(window);return 0;
 case WM_CTLCOLORSTATIC:
  return ui::color(reinterpret_cast<HDC>(value),reinterpret_cast<HWND>(data)); // the details sit on a card, so they paint white like it
 case WM_DRAWITEM:if(ui::drawButton(data))return TRUE;break;
 case WM_COMMAND:
  if(LOWORD(value)==100&&HIWORD(value)==BN_CLICKED){
   if(state->picking){stop(window,*state,L"Picking canceled.");return 0;}
   SetFocus(window);SetCapture(window);
   state->picking=GetCapture()==window;
   if(state->picking){
    SetCursor(LoadCursorW(nullptr,IDC_CROSS));
    SetWindowTextW(state->pick,L"Cancel picking");
    SetWindowTextW(state->status,L"Point at a window and click or press Enter. Press Esc to cancel.");
   }else SetWindowTextW(state->status,L"Could not start picking. Try again.");
   return 0;
  }
  if(LOWORD(value)==101&&HIWORD(value)==BN_CLICKED&&IsWindowEnabled(state->copy)){
   SendMessageW(state->details,EM_SETSEL,0,-1);
   SendMessageW(state->details,WM_COPY,0,0);
   SendMessageW(state->details,EM_SETSEL,0,0);return 0;
  }
  break;
 case WM_SETCURSOR:if(state->picking){SetCursor(LoadCursorW(nullptr,IDC_CROSS));return TRUE;}break;
 case WM_KEYDOWN:
  if(state->picking&&value==VK_RETURN){select(window,*state);return 0;}
  if(state->picking&&value==VK_ESCAPE){stop(window,*state,L"Picking canceled.");return 0;}
  break;
 case WM_LBUTTONUP:
  if(state->picking){select(window,*state);return 0;}break;
 case WM_RBUTTONUP:case WM_CANCELMODE:case WM_CAPTURECHANGED:
  if(state->picking){stop(window,*state,L"Picking canceled.");return 0;}break;
 case WM_ACTIVATE:
  if(LOWORD(value)==WA_INACTIVE&&state->picking)stop(window,*state,L"Picking canceled.");
  break;
 case WM_DESTROY:
  state->picking=false;if(GetCapture()==window)ReleaseCapture();
  ui::cleanup();PostQuitMessage(0);return 0;
 }
 return DefWindowProcW(window,message,value,data);
}
inline int run(HINSTANCE instance,int show){
 State state;
 WNDCLASSW cls{};cls.hInstance=instance;cls.lpszClassName=className;cls.lpfnWndProc=proc;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
 if(!RegisterClassW(&cls))return 1;
 HWND window=CreateWindowW(className,L"Waymark - Window Identifier",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
   CW_USEDEFAULT,CW_USEDEFAULT,650,470,nullptr,nullptr,instance,&state);
 if(!window)return 1;
 ui::initialSize(window,650,470);ShowWindow(window,show);SetFocus(state.pick);
 MSG message{};
 while(GetMessageW(&message,nullptr,0,0)>0){
  if(state.picking||!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
 }
 return int(message.wParam);
}
}
