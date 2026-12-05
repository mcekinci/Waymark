// Shared kit checks plus a glyph contact sheet: every category/action glyph in the visual system is drawn with its
// code point so a capture confirms none renders as an empty box. Usage: glyph_sheet-tests.exe [sheet.bmp]
#define UNICODE
#define _UNICODE
#include "../src/native_ui.hpp"
#include <cassert>
#include <cstdio>
struct G {wchar_t code;const wchar_t* name;};
static const G glyphs[]={{0xE774,L"Network / Browsers"},{0xE895,L"Windows Update"},{0xEA18,L"Security"},{0xE8B7,L"Files / Startup folders"},{0xEDA2,L"Disks"},{0xE9F5,L"Services"},
 {0xE772,L"Hardware"},{0xE950,L"CPU / Memory"},{0xE83F,L"Battery"},{0xE749,L"Printing"},{0xE7F4,L"Display"},{0xE71D,L"Apps / Run keys"},{0xE823,L"Scheduled tasks"},
 {0xEB90,L"Windows crashes"},{0xE783,L"Error"},{0xE7BA,L"Warning"},{0xE7E8,L"Power"},{0xE713,L"Windows shortcuts"},{0xE9D9,L"Diagnostics"},
 {0xE72B,L"Back"},{0xE72C,L"Refresh"},{0xE712,L"More"},{0xE710,L"Add"},{0xE8C8,L"Copy"},{0xE74E,L"Save"},{0xE74D,L"Delete"},{0xE721,L"Find"},{0xE71C,L"Filter"},
 {0xE7A7,L"Undo"},{0xE81C,L"History"},{0xE838,L"Open folder"},{0xE7EF,L"Administrator"},{0xE768,L"Start"},{0xE71A,L"Stop"},{0xE916,L"Time"},{0xE90F,L"Repair"},{0xE73E,L"OK"},{0xE946,L"Info"}};
static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){
 if(m==WM_PAINT){PAINTSTRUCT ps;HDC dc=BeginPaint(w,&ps);RECT c;GetClientRect(w,&c);HBRUSH white=CreateSolidBrush(RGB(255,255,255));FillRect(dc,&c,white);DeleteObject(white);
  const int cols=3,cw=ui::d(300),rh=ui::d(34);for(int i=0;i<int(sizeof(glyphs)/sizeof(*glyphs));++i){const int x=ui::d(12)+(i%cols)*cw,y=ui::d(12)+(i/cols)*rh;
   ui::glyph(dc,RECT{x,y,x+ui::d(28),y+rh},glyphs[i].code,ui::accent,18);wchar_t label[96];swprintf_s(label,L"%04X  %s",unsigned(glyphs[i].code),glyphs[i].name);RECT t{x+ui::d(36),y,x+cw,y+rh};
   auto old=SelectObject(dc,ui::body);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ui::ink);DrawTextW(dc,label,-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE);SelectObject(dc,old);}
  RECT s{ui::d(12),ui::d(12)+14*rh,ui::d(320),ui::d(12)+14*rh+ui::d(56)};ui::stat(dc,s,L"1.2 GB",L"can be freed",3);EndPaint(w,&ps);return 0;}
 return DefWindowProcW(w,m,a,b);}
int wmain(int argc,wchar_t** argv){ui::awareness();INITCOMMONCONTROLSEX icc{sizeof(icc),ICC_STANDARD_CLASSES};InitCommonControlsEx(&icc);
 WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=proc;wc.lpszClassName=L"WaymarkGlyphSheet";RegisterClassW(&wc);
 HWND w=CreateWindowW(wc.lpszClassName,L"Glyph sheet",WS_OVERLAPPEDWINDOW,0,0,1000,640,nullptr,nullptr,wc.hInstance,nullptr);assert(w);ui::init(w);
 HWND tabs[3]={ui::button(w,L"A",1),ui::button(w,L"B",2),ui::button(w,L"C",3)};ui::choose(tabs,3,1);int chosen=0;for(HWND t:tabs)chosen+=GetPropW(t,L"WaymarkSelected")!=nullptr;assert(chosen==1&&GetPropW(tabs[1],L"WaymarkSelected"));
 ui::choose(tabs,3,2);assert(!GetPropW(tabs[1],L"WaymarkSelected")&&GetPropW(tabs[2],L"WaymarkSelected"));
 HWND q=ui::glyphButton(w,L"Refresh",9,0xE72C,RGB(0,122,128));assert(GetPropW(q,L"WaymarkGlyph")&&((UINT_PTR)GetPropW(q,L"WaymarkGlyphColor")&0xffffff)==RGB(0,122,128));
 HWND black=ui::glyphButton(w,L"Black",10,0xE72C,RGB(0,0,0));assert(GetPropW(black,L"WaymarkGlyphColor")!=nullptr); // black still counts as set
 DestroyWindow(q);for(HWND t:tabs)ShowWindow(t,SW_HIDE);ShowWindow(black,SW_HIDE);
 if(argc>1){ShowWindow(w,SW_SHOWNOACTIVATE);UpdateWindow(w);RECT r;GetClientRect(w,&r);HDC screen=GetDC(w),mem=CreateCompatibleDC(screen);HBITMAP bmp=CreateCompatibleBitmap(screen,r.right,r.bottom);auto old=SelectObject(mem,bmp);
  PrintWindow(w,mem,PW_CLIENTONLY|2);BITMAPINFO bi{};bi.bmiHeader={sizeof(BITMAPINFOHEADER),r.right,-r.bottom,1,32,BI_RGB};std::vector<BYTE> px(size_t(r.right)*r.bottom*4);GetDIBits(mem,bmp,0,r.bottom,px.data(),&bi,DIB_RGB_COLORS);
  BITMAPFILEHEADER fh{0x4d42,DWORD(sizeof(fh)+sizeof(BITMAPINFOHEADER)+px.size()),0,0,DWORD(sizeof(fh)+sizeof(BITMAPINFOHEADER))};FILE* f=nullptr;_wfopen_s(&f,argv[1],L"wb");assert(f);fwrite(&fh,sizeof(fh),1,f);fwrite(&bi.bmiHeader,sizeof(BITMAPINFOHEADER),1,f);fwrite(px.data(),1,px.size(),f);fclose(f);
  SelectObject(mem,old);DeleteObject(bmp);DeleteDC(mem);ReleaseDC(w,screen);}
 DestroyWindow(w);puts("PASS shared kit: choose keeps one selected segment, glyph button colour props; glyph sheet drawn");return 0;}
