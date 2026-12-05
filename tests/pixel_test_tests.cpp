#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../src/pixel_test.hpp"
#include <cassert>
#include <cstdio>

int main(){
 WNDCLASSW cls{};
 cls.hInstance=GetModuleHandleW(nullptr);
 cls.lpszClassName=pixel_test::screenClass;
 cls.lpfnWndProc=pixel_test::screenProc;
 assert(RegisterClassW(&cls));
 pixel_test::State state;
 const auto open=[&]{
  state.color=0;
  state.screen=CreateWindowW(cls.lpszClassName,L"",WS_POPUP,-800,-600,320,240,nullptr,nullptr,cls.hInstance,&state);
  assert(state.screen&&!IsWindowVisible(state.screen));
  RECT bounds{};
  assert(GetWindowRect(state.screen,&bounds)&&bounds.left==-800&&bounds.top==-600&&bounds.right==-480&&bounds.bottom==-360);
 };
 open();
 const COLORREF expected[]={RGB(0,0,0),RGB(255,255,255),RGB(255,0,0),RGB(0,255,0),RGB(0,0,255)};
 for(unsigned i=0;i<5;++i){
  assert(state.color==i&&pixel_test::colors[state.color]==expected[i]);
  SendMessageW(state.screen,WM_KEYDOWN,VK_RIGHT,0);
 }
 assert(state.color==0);
 SendMessageW(state.screen,WM_KEYDOWN,VK_LEFT,0);
 assert(state.color==4);
 SendMessageW(state.screen,WM_LBUTTONUP,0,0);
 assert(state.color==0);
 SendMessageW(state.screen,WM_KEYDOWN,VK_ESCAPE,0);
 assert(!state.screen);
 open();SendMessageW(state.screen,WM_RBUTTONUP,0,0);assert(!state.screen);
 open();SendMessageW(state.screen,WM_DISPLAYCHANGE,0,0);assert(!state.screen);
 open();SendMessageW(state.screen,WM_CLOSE,0,0);assert(!state.screen);
 cls.lpszClassName=pixel_test::pickerClass;
 cls.lpfnWndProc=pixel_test::pickerProc;
 assert(RegisterClassW(&cls));
 HWND picker=CreateWindowW(cls.lpszClassName,L"",WS_OVERLAPPEDWINDOW,0,0,560,320,nullptr,nullptr,cls.hInstance,&state);
 assert(picker&&state.heading&&state.instructions&&state.display&&state.start);
 assert(SendMessageW(state.display,CB_GETCOUNT,0,0)==LRESULT(state.displays.size()));
 assert((IsWindowEnabled(state.start)!=FALSE)==!state.displays.empty());
 DestroyWindow(picker);
 std::puts("PASS native LCD test window bounds, color cycle, reverse, Escape, right-click, display change and close");
}
