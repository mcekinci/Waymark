#pragma once

// Original vector artwork shared by native GDI and the development preview.
// Coordinates use a 24-unit grid; no icon fonts, image files or runtime libraries.
enum class ToolbarIcon { CopyRight,CopyLeft,Split,NewFolder,Rename,Refresh,Favorites,Log,Trees,Transfers,Sizes,Warning,Computer,Copy,Cut,Paste,Delete,Toolkit,Search,Properties,History,Settings,NewTab,Back,Forward,Up,Stacked,Single,Close,Compare,Checksum,Open,OpenWith,Folder,Eject,Compress,Extract,Count };
template<class Canvas> void RenderToolbarIcon(Canvas& c,ToolbarIcon icon) {
    auto path=[&](const auto& points,bool close=false) {
        c.Path(points,static_cast<unsigned>(sizeof(points)/sizeof(points[0])/2),close);
    };
    switch (icon) {
    case ToolbarIcon::CopyRight: {
        c.Rect(3,4,12,20); c.Line(6,8,9,8); c.Line(6,12,9,12);
        const int arrow[]={14,7,20,12,14,17}; path(arrow); c.Line(10,12,20,12); break;
    }
    case ToolbarIcon::CopyLeft: {
        c.Rect(12,4,21,20); c.Line(15,8,18,8); c.Line(15,12,18,12);
        const int arrow[]={10,7,4,12,10,17}; path(arrow); c.Line(4,12,14,12); break;
    }
    case ToolbarIcon::Split: c.Rect(3,4,21,20); c.Line(12,4,12,20); break;
    case ToolbarIcon::NewFolder: {
        const int folder[]={3,20,3,5,9,5,12,8,21,8,21,20}; path(folder,true);
        c.Line(12,11,12,17); c.Line(9,14,15,14); break;
    }
    case ToolbarIcon::Rename: {
        const int pencil[]={5,15,16,4,20,8,9,19,4,20}; path(pencil,true);
        c.Line(14,6,18,10); c.Line(12,21,21,21); break;
    }
    case ToolbarIcon::Refresh: {
        const int curve[]={20,10,18,6,14,4,9,4,5,7,3,11,4,16,7,19,12,20,17,18}; path(curve);
        const int tip[]={20,4,20,10,14,10}; path(tip); break;
    }
    case ToolbarIcon::Favorites: {
        const int star[]={12,3,15,9,21,10,17,15,18,21,12,18,6,21,7,15,3,10,9,9}; path(star,true); break;
    }
    case ToolbarIcon::Log: {
        const int page[]={5,3,15,3,20,8,20,21,5,21}; path(page,true);
        const int fold[]={15,3,15,8,20,8}; path(fold);
        c.Line(8,11,16,11); c.Line(8,15,16,15); c.Line(8,18,13,18); break;
    }
    case ToolbarIcon::Trees:
        c.Rect(3,3,10,9); c.Rect(14,14,21,21); c.Line(6,10,6,18); c.Line(6,18,14,18); break;
    case ToolbarIcon::Transfers: {
        const int right[]={16,3,21,8,16,13}; path(right); c.Line(3,8,21,8);
        const int left[]={8,11,3,16,8,21}; path(left); c.Line(3,16,21,16); break;
    }
    case ToolbarIcon::Sizes:
        c.Rect(3,14,7,21); c.Rect(10,9,14,21); c.Rect(17,3,21,21); break;
    case ToolbarIcon::Warning: {
        const int triangle[]={12,3,22,21,2,21}; path(triangle,true);
        c.Line(12,9,12,14); c.Circle(12,18,1); break;
    }
    case ToolbarIcon::Computer:
        c.Rect(3,3,21,16); c.Line(12,16,12,21); c.Line(7,21,17,21); c.Line(3,12,21,12); break;
    case ToolbarIcon::Copy: {
        c.Rect(8,8,20,21); const int back[]={5,16,3,16,3,3,15,3,15,5}; path(back); break;
    }
    case ToolbarIcon::Cut:
        c.Circle(6,17,3); c.Circle(18,17,3); c.Line(8,15,18,3); c.Line(16,15,6,3); break;
    case ToolbarIcon::Paste:
        c.Rect(4,5,20,21); c.Rect(8,3,16,8); c.Line(8,12,16,12); c.Line(8,16,14,16); break;
    case ToolbarIcon::Delete:
        c.Rect(6,7,18,21); c.Line(3,7,21,7); c.Line(9,3,15,3); c.Line(9,3,9,7); c.Line(15,3,15,7);
        c.Line(10,11,10,17); c.Line(14,11,14,17); break;
    case ToolbarIcon::NewTab:{const int tab[]={3,21,3,4,10,4,13,7,21,7,21,21};path(tab,true);c.Line(12,10,12,18);c.Line(8,14,16,14);break;}
    case ToolbarIcon::Search:c.Circle(10,10,7);c.Line(15,15,22,22);break;
    case ToolbarIcon::Properties:c.Circle(12,12,9);c.Circle(12,7,1);c.Line(12,11,12,17);break;
    case ToolbarIcon::History:c.Circle(12,12,9);c.Line(12,6,12,12);c.Line(12,12,17,15);break;
    case ToolbarIcon::Settings:c.Line(3,6,21,6);c.Rect(7,3,11,9);c.Line(3,18,21,18);c.Rect(14,15,18,21);break;
    case ToolbarIcon::Toolkit:
        c.Rect(3,7,21,21); c.Rect(8,3,16,7); c.Line(3,13,21,13); c.Rect(10,11,14,16); break;
    case ToolbarIcon::Back:{const int a[]={13,5,6,12,13,19};path(a);c.Line(6,12,21,12);break;}
    case ToolbarIcon::Forward:{const int a[]={11,5,18,12,11,19};path(a);c.Line(3,12,18,12);break;}
    case ToolbarIcon::Up:{const int a[]={5,11,12,4,19,11};path(a);c.Line(12,4,12,21);break;}
    case ToolbarIcon::Stacked:c.Rect(3,3,21,21);c.Line(3,12,21,12);break;
    case ToolbarIcon::Single:c.Rect(3,3,21,21);break;
    case ToolbarIcon::Close:c.Line(6,6,18,18);c.Line(6,18,18,6);break;
    case ToolbarIcon::Compare:{c.Rect(2,4,9,20);c.Rect(15,4,22,20);const int r[]={12,7,14,9,12,11};path(r);c.Line(10,9,14,9);const int l[]={12,13,10,15,12,17};path(l);c.Line(10,15,14,15);break;}
    case ToolbarIcon::Checksum:{const int shield[]={12,3,20,6,20,12,12,21,4,12,4,6};path(shield,true);const int tick[]={8,12,11,15,16,9};path(tick);break;}
    case ToolbarIcon::Folder: {const int folder[]={3,20,3,5,9,5,12,8,21,8,21,20};path(folder,true);break;}
    case ToolbarIcon::Open: {const int folder[]={3,20,3,5,9,5,12,8,21,8,21,11};path(folder);const int flap[]={3,20,7,12,23,12,19,20};path(flap,true);break;}
    case ToolbarIcon::OpenWith:c.Rect(3,3,12,15);c.Rect(14,3,21,10);c.Rect(14,13,21,20);c.Line(6,18,6,21);c.Line(6,21,11,21);c.Line(9,19,11,21);c.Line(9,23,11,21);break;
    case ToolbarIcon::Eject:{const int triangle[]={12,4,21,15,3,15};path(triangle,true);c.Rect(3,19,21,22);break;}
    case ToolbarIcon::Compress:case ToolbarIcon::Extract:{c.Rect(4,3,20,21);c.Line(9,3,9,21);for(int y=5;y<20;y+=4)c.Line(9,y,12,y);bool compress=icon==ToolbarIcon::Compress;c.Line(16,compress?8:16,16,compress?16:8);const int down[]={13,13,16,16,19,13},up[]={13,11,16,8,19,11};if(compress)path(down);else path(up);break;}
    case ToolbarIcon::Count: break;
    }
}
#ifdef _WIN32
// The 24-unit artwork drawn with the selected GDI pen into a size x size square at (x, y).
struct GdiLineIcon {
    HDC dc; int x,y,size;
    int X(int value) const { return x+MulDiv(size,value,24); }
    int Y(int value) const { return y+MulDiv(size,value,24); }
    void Line(int a,int b,int c,int d) { MoveToEx(dc,X(a),Y(b),nullptr); LineTo(dc,X(c),Y(d)); }
    void Rect(int a,int b,int c,int d) { RoundRect(dc,X(a),Y(b),X(c),Y(d),size/10,size/10); }
    void Circle(int a,int b,int radius) { Ellipse(dc,X(a-radius),Y(b-radius),X(a+radius),Y(b+radius)); }
    void Path(const int* coordinates,unsigned count,bool close) {
        POINT points[24]; if (!count || count>24) return;
        for (unsigned i=0;i<count;++i) points[i]={X(coordinates[2*i]),Y(coordinates[2*i+1])};
        Polyline(dc,points,static_cast<int>(count));
        if (close) Line(coordinates[2*count-2],coordinates[2*count-1],coordinates[0],coordinates[1]);
    }
};
inline void DrawLineIcon(HDC dc,ToolbarIcon icon,int x,int y,int size,COLORREF color,int width) {
    LOGBRUSH brush={BS_SOLID,color,0};
    HPEN pen=ExtCreatePen(PS_GEOMETRIC|PS_SOLID|PS_ENDCAP_ROUND|PS_JOIN_ROUND,static_cast<DWORD>(width),&brush,0,nullptr); if (!pen) return;
    HGDIOBJ oldPen=SelectObject(dc,pen),oldBrush=SelectObject(dc,GetStockObject(NULL_BRUSH));
    GdiLineIcon canvas={dc,x,y,size}; RenderToolbarIcon(canvas,icon);
    SelectObject(dc,oldBrush); SelectObject(dc,oldPen); DeleteObject(pen);
}
#endif
