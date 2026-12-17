#define NETWORK_RESCUE_PREVIEW
#include "../src/network_rescue.cpp"
#include <cstdio>

int main(){
 bool ok=true;
 HINSTANCE image=GetModuleHandleW(nullptr);
 INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&controls);
 WNDCLASSW klass{};klass.hInstance=image;klass.lpfnWndProc=wnd;klass.lpszClassName=L"WayNetToolbarFixture";
 RegisterClassW(&klass);
 HWND window=CreateWindowW(klass.lpszClassName,L"",WS_OVERLAPPEDWINDOW,0,0,900,700,nullptr,nullptr,image,nullptr);
 if(!window)return 1;
 networkLayout(window);
 RECT banner{},client{};GetClientRect(window,&client);GetWindowRect(noticeLabel,&banner);
 MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&banner),2);
 if(!GetDlgItem(window,108)||GetDlgItem(window,113)||std::abs(banner.right-client.right+ui::d(24))>1){
  std::puts("WayNet should have one Driver pack control and a full-width banner.");
  ok=false;
 }
 DestroyWindow(window);ui::cleanup();
 return ok?0:1;
}
