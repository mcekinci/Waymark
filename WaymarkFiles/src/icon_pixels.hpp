#pragma once
#include "ui_theme.hpp"

// Explicit 0xAARRGGBB pixels: Windows GDI drawing does not initialize alpha.
// This renderer is shared by the Windows image-list builder and host tests.
inline bool RenderFileIcon(unsigned int* pixels, unsigned size, unsigned kind) {
    static_assert(sizeof(unsigned int)==4,"32-bit pixels required");
    if (!pixels || size<8 || size>128 || kind>3) return false;
    const UiColors colors;
    for (unsigned y=0;y<size;++y) for (unsigned x=0;x<size;++x) {
        unsigned sx=x*16/size,sy=y*16/size,color=0;
        if (!kind) {
            if (sx>=2 && sx<8 && sy>=2 && sy<6) color=(0xff000000u|colors.iconTab);
            if (sx>=1 && sx<15 && sy>=5 && sy<14) color=(0xff000000u|colors.folder);
        } else if(kind==2) {
            if(sx>=1&&sx<15&&sy>=4&&sy<13)color=0xff718295u;
            if(sx>=2&&sx<14&&sy>=5&&sy<10)color=0xffdce5ecu;
            if(sx>=11&&sx<13&&sy>=11&&sy<12)color=0xff299277u;
        } else if(kind==3) {
            if(sx>=1&&sx<15&&sy>=1&&sy<12)color=0xff456d94u;
            if(sx>=2&&sx<14&&sy>=2&&sy<10)color=0xffdce9f3u;
            if(sx>=6&&sx<10&&sy>=12&&sy<14)color=0xff718295u;
            if(sx>=4&&sx<12&&sy==14)color=0xff718295u;
        } else {
            if (sx>=3 && sx<13 && sy>=1 && sy<15) color=(0xff000000u|colors.iconFile);
            if (sx>=5 && sx<11 && (sy==6 || sy==9)) color=(0xff000000u|colors.surface);
        }
        pixels[y*size+x]=color;
    }
    return true;
}
