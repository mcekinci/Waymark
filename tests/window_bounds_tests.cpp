#define UNICODE
#define _UNICODE
#include "../src/native_ui.hpp"
#include <cassert>
#include <cstdio>
int main(){for(RECT work:{RECT{0,0,640,440},RECT{-1280,-100,-640,340},RECT{1920,120,2240,360}}){auto r=ui::fitWindowBounds(RECT{work.left-100,work.top-100,work.right+100,work.bottom+100},work);assert(r.left==work.left&&r.top==work.top&&r.right==work.right&&r.bottom==work.bottom);r=ui::fitWindowBounds(RECT{work.right+10,work.bottom+10,work.right+110,work.bottom+110},work);assert(r.right==work.right&&r.bottom==work.bottom&&r.right-r.left==100&&r.bottom-r.top==100);}puts("PASS shared window bounds: short work areas, negative monitor origins and preserved dimensions");}
