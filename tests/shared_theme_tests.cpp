#define UNICODE
#define _UNICODE
#include "../src/native_ui.hpp"
#include "../WaymarkFiles/src/ui_theme.hpp"
#include <cstdio>
int main(){int failures=0;auto check=[&](bool ok,const char* name){std::printf("%s %s\n",ok?"PASS":"FAIL",name);failures+=!ok;};
 UiColors colors;check(ColorRef(colors.accentHot)==RGB(15,69,114)&&ColorRef(colors.buttonDown)==RGB(222,230,238)&&ColorRef(colors.danger)==RGB(176,40,40),"Suite and Files button state palette");
 HWND parent=CreateWindowW(L"STATIC",L"",WS_OVERLAPPED,0,0,320,120,nullptr,nullptr,nullptr,nullptr);ui::init(parent);ui::highContrast=true;
 HWND button=ui::button(parent,L"Navigation",1);SetPropW(button,L"WaymarkNav",(HANDLE)1);
 HDC dc=CreateCompatibleDC(nullptr);HBITMAP bitmap=CreateBitmap(320,100,1,32,nullptr);auto old=SelectObject(dc,bitmap);DRAWITEMSTRUCT draw{};draw.CtlType=ODT_BUTTON;draw.hwndItem=button;draw.hDC=dc;draw.rcItem={0,0,320,40};
 for(bool selected:{false,true})for(bool disabled:{false,true})for(bool focus:{false,true}){if(selected)SetPropW(button,L"WaymarkPrimary",(HANDLE)1);else RemovePropW(button,L"WaymarkPrimary");draw.itemState=(disabled?ODS_DISABLED:0)|(focus?ODS_FOCUS:0);ui::drawButton((LPARAM)&draw);check(GetTextColor(dc)==GetSysColor(selected?COLOR_HIGHLIGHTTEXT:disabled?COLOR_GRAYTEXT:COLOR_WINDOWTEXT),"navigation uses OS text pairs");}
 DestroyWindow(button);button=CreateWindowW(L"BUTTON",L"Toggle",WS_CHILD|BS_AUTOCHECKBOX,0,0,320,40,parent,nullptr,nullptr,nullptr);SendMessageW(button,WM_SETFONT,(WPARAM)ui::body,0);ui::toggle(button);for(bool disabled:{false,true})for(bool on:{false,true})for(bool focus:{false,true}){EnableWindow(button,!disabled);SendMessageW(button,BM_SETCHECK,on?BST_CHECKED:BST_UNCHECKED,0);NMCUSTOMDRAW cd{};cd.hdr.hwndFrom=button;cd.hdr.code=NM_CUSTOMDRAW;cd.dwDrawStage=CDDS_PREPAINT;cd.hdc=dc;cd.uItemState=focus?CDIS_FOCUS:0;LRESULT result=0;ui::customDraw((LPARAM)&cd,result);check(GetTextColor(dc)==GetSysColor(disabled?COLOR_GRAYTEXT:COLOR_WINDOWTEXT),"toggle uses OS text pair");check(GetPixel(dc,on?27:11,20)==GetSysColor(on?COLOR_HIGHLIGHTTEXT:disabled?COLOR_GRAYTEXT:COLOR_WINDOWTEXT),"toggle knob uses OS track pair");}
 for(unsigned dpi:{96u,144u,192u}){HFONT owner=UiMakeFont(UiRole::Section,dpi);HFONT percent=progress_card::percentFont(MulDiv(40,dpi,96),owner);auto prior=SelectObject(dc,percent);SIZE size{};GetTextExtentPoint32W(dc,L"100%",4,&size);check(size.cx<=MulDiv(110,dpi,96)&&size.cy<=MulDiv(56,dpi,96),"100 percent fits at each DPI");SelectObject(dc,prior);DeleteObject(owner);}
 SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);DestroyWindow(parent);ui::cleanup();return failures?1:0;
}
