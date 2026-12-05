// Paints sample progress cards to BMP files for visual review: progress-card-preview.exe <folder> [dpi]
#define UNICODE
#define _UNICODE
#include "../src/native_ui.hpp"
#include "../src/progress_card.hpp"
#include <cstdio>
#pragma comment(lib,"user32.lib")
using namespace progress_card;
static void round(HDC dc,RECT r,int radius,COLORREF fill,COLORREF edge){ui::roundRect(dc,r,radius,fill,edge);}
static bool save(HDC dc,HBITMAP bitmap,int w,int h,const std::wstring& path){
 BITMAPINFOHEADER info{sizeof(info),w,-h,1,32,BI_RGB};std::vector<unsigned char> pixels(size_t(w)*h*4);
 if(!GetDIBits(dc,bitmap,0,h,pixels.data(),reinterpret_cast<BITMAPINFO*>(&info),DIB_RGB_COLORS))return false;
 BITMAPFILEHEADER file{0x4d42,DWORD(sizeof(BITMAPFILEHEADER)+sizeof(info)+pixels.size()),0,0,DWORD(sizeof(BITMAPFILEHEADER)+sizeof(info))};
 FILE* f=nullptr;if(_wfopen_s(&f,path.c_str(),L"wb")||!f)return false;fwrite(&file,sizeof(file),1,f);fwrite(&info,sizeof(info),1,f);fwrite(pixels.data(),1,pixels.size(),f);return fclose(f)==0;}
int wmain(int argc,wchar_t** argv){
 if(argc<2)return 2;const std::wstring folder=argv[1];ui::dpi=argc>2?UINT(_wtoi(argv[2])):144;
 Style style;style.dpi=ui::dpi;style.title=ui::makeFont(16,FW_SEMIBOLD);style.body=ui::makeFont(14,FW_NORMAL);style.caption=ui::makeFont(12,FW_NORMAL);style.strong=ui::makeFont(13,FW_SEMIBOLD);style.round=round;
 struct Sample {const wchar_t* name;int width;Card card;};
 Card face;face.permille=424;face.title=L"Memory test 4 of 11";face.detail=L"Moving inversions (2048 MiB) \u00b7 batch 2 of 3";face.figures={{L"Elapsed",L"3 min 12 s"},{L"Tests done",L"18 of 33"},{L"Problems so far",L"None",Good}};
 face.steps={{L"CPU",L"passed",Done},{L"Memory",L"4 of 11",Running},{L"Storage",L"queued",Queued}};
 Card faceDone=face;faceDone.permille=1000;faceDone.tone=Warn;faceDone.title=L"Finished with warnings";faceDone.detail=L"Review each warning in the list below.";faceDone.figures={{L"Elapsed",L"9 min 40 s"},{L"Tests done",L"33 of 33"},{L"Problems",L"1 warning",Warn}};
 faceDone.steps={{L"CPU",L"passed",Done},{L"Memory",L"passed",Done},{L"Storage",L"1 warning",Warned}};
 Card clone;clone.permille=631;clone.title=L"Copying";clone.detail=L"301.4 GB of 476.9 GB";clone.figures={{L"Speed",L"412 MB/s"},{L"Time left",L"7 min"},{L"Elapsed",L"12 min"}};
 Card vss=clone;vss.permille=0;vss.title=L"Locking volumes and taking a VSS snapshot";vss.detail=L"";
 Card files;files.permille=671;files.title=L"Copying 1,204 of 1,830 files";files.detail=L"D:\\Customer\\Pictures\\2024\\Holiday\\IMG_4471.HEIC";files.itemPermille=610;
 files.figures={{L"Speed",L"212 MB/s"},{L"Time left",L"about 2 min"},{L"Data",L"31.2 of 46.5 GB"},{L"Skipped \u00b7 errors",L"3 \u00b7 1",Bad}};
 const Sample samples[]={{L"face-running",820,face},{L"face-running-narrow",520,face},{L"face-finished",820,faceDone},{L"clone-wide",776,clone},{L"clone-narrow",576,clone},{L"clone-vss-narrow",576,vss},{L"files",900,files},{L"files-narrow",480,files}};
 HDC screen=GetDC(nullptr);int failed=0;
 for(auto& s:samples){const int w=ui::d(s.width),h=ui::d(height(s.card,s.width));HDC dc=CreateCompatibleDC(screen);HBITMAP b=CreateCompatibleBitmap(screen,w,h);auto old=SelectObject(dc,b);
  draw(dc,RECT{0,0,w,h},s.card,style);SelectObject(dc,old);if(!save(dc,b,w,h,folder+L"\\"+s.name+L".bmp"))++failed;DeleteObject(b);DeleteDC(dc);}
 ReleaseDC(nullptr,screen);std::printf("%d of %d saved\n",int(std::size(samples))-failed,int(std::size(samples)));return failed?1:0;}
