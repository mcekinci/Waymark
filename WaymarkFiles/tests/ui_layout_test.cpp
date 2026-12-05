#include "../src/ui_layout.hpp"
#include "../src/ui_theme.hpp"
#include <cassert>
#include <initializer_list>
#include <cmath>
#include <cstdio>
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")
static bool Inside(ViewRect a,ViewRect b) { return b.w>=0 && b.h>=0 && b.x>=a.x && b.y>=a.y && b.x+b.w<=a.x+a.w && b.y+b.h<=a.y+a.h; }
static bool Overlap(ViewRect a,ViewRect b) { return a.w && a.h && b.w && b.h && a.x<b.x+b.w && b.x<a.x+a.w && a.y<b.y+b.h && b.y<a.y+a.h; }
static double Channel(unsigned c) { double n=c/255.; return n<=0.04045 ? n/12.92 : std::pow((n+0.055)/1.055,2.4); }
static double Luminance(unsigned rgb) { return .2126*Channel(rgb>>16)+.7152*Channel((rgb>>8)&255)+.0722*Channel(rgb&255); }
static double Contrast(unsigned a,unsigned b) { double x=Luminance(a),y=Luminance(b); if (x<y) { double swap=x;x=y;y=swap; } return (x+.05)/(y+.05); }
int main() {
    unsigned count=0;
    for (int w:{884,1000,1240,1920}) for (int h:{580,700,1040}) for (int view=0;view<3;++view)
    for (unsigned active=0;active<2;++active) for (bool panel:{false,true}) for (bool trees:{false,true}) for (int split:{0,100,500,900,1000}) for(bool strip:{false,true}) for(bool footer:{false,true}) {
        int widths[]={130,280}; auto layout=CalculateWorkspaceLayout(w,h,static_cast<WorkspaceView>(view),active,split,panel,trees,widths);
        for (unsigned p=0;p<2;++p) if (layout.visible[p]) {
            auto box=layout.panes[p]; auto g=CalculatePaneGeometry(box,layout.treeWidths[p],trees,strip,footer);
            ViewRect controls[]={g.label,g.tabs,g.plus,g.close,g.back,g.forward,g.up,g.path,g.filter,g.list,g.summary,g.space,g.spaceBar};
            for (auto control:controls) if(control.w || control.h)assert(Inside(box,control));
            assert(g.list.y==box.y+(strip?88:58) && g.filter.y==box.y+(strip?64:34) && g.list.y+g.list.h==box.y+box.h-(footer?28:8));
            if(!strip)assert(!g.tabs.w && !g.close.w && g.label.w==20 && g.back.x==box.x+32 && g.plus.y==g.path.y);
            assert(footer==(g.summary.w>0 && g.space.w>0 && g.spaceBar.w>0));
            assert(g.plus.w==28 && g.plus.h==25 && g.plus.x+g.plus.w==box.x+box.w-8);
            for (unsigned a=0;a<14;++a) for (unsigned b=a+1;b<14;++b) assert(!Overlap(controls[a],controls[b]));
            assert(g.path.w>=140 && g.list.w>=200);
            if(footer){assert(g.spaceBar.w>=48 && g.spaceBar.w<=160);
            assert(g.spaceBar.x+g.spaceBar.w+8==g.space.x);
            assert(g.spaceBar.y==g.space.y+6 && g.spaceBar.h==7);
            assert(g.space.y+g.space.h<box.y+box.h);}
            assert(g.columns[0]>=60 && g.columns[1]==72);
            int total=0; for (int width:g.columns) { assert(width>=0);total+=width; } assert(total+18<=g.list.w);
            if (g.driveVisible) { assert(Inside(box,g.drive)); assert(!Overlap(g.drive,g.path)); assert(!Overlap(g.drive,g.up)); }
            if (trees) { assert(Inside(box,g.tree)); assert(Inside(box,g.treeLabel)); assert(!Overlap(g.tree,g.list)); assert(!Overlap(g.treeLabel,g.filter)); }
            ++count;
        }
    }
    // Label text is measured with the real fonts at 96, 120 and 144 DPI (bold for the primary Copy A to B / B to A), so no label clips
    // at the minimum client width (884 DIP) or any wider one. A bar built from the typical widths must also hold together.
    int fitChecks=0;
    for(unsigned dpi:{96u,120u,144u}) {
        HDC dc=CreateCompatibleDC(nullptr);HFONT body=UiMakeFont(UiRole::Body,dpi),strong=UiMakeFont(UiRole::Strong,dpi);int text[BandCount]={};
        for(int b=0;b<BandCount;++b) if(BandLabels[b]) {
            int most=0;for(HFONT f:{body,strong}){SelectObject(dc,f);SIZE size={};GetTextExtentPoint32W(dc,BandLabels[b],lstrlenW(BandLabels[b]),&size);if(size.cx>most)most=size.cx;}
            text[b]=(most*96+static_cast<int>(dpi)-1)/static_cast<int>(dpi);
        }
        for(int width:{884,900,1000,1096,1240,1536,1920}) {
            auto band=CalculateCommandBand(width,text);ViewRect bounds{0,0,width,104};
            for(int a=0;a<BandCount;++a) {
                if(!band.buttons[a].w)continue;
                assert(Inside(bounds,band.buttons[a]) && band.buttons[a].h==32);
                if(BandLabels[a]){assert(band.buttons[a].w-44>=text[a]);++fitChecks;} else assert(band.buttons[a].w==32);
                for(int b=a+1;b<BandCount;++b)assert(!Overlap(band.buttons[a],band.buttons[b]));
                for(auto line:band.separators)assert(!Overlap(band.buttons[a],line));
                for(auto label:band.labels)assert(!Overlap(band.buttons[a],label));
            }
            for(int i=0;i<8;++i)assert(i==0||i==3 ? band.labels[i].w==0 : band.labels[i].w>0 && Inside(bounds,band.labels[i])); // Create and System are folded into Organize and Location
            assert((band.buttons[BandSupportToolkit].w>0)!=(band.buttons[BandSupportMenu].w>0));
            assert(width>=1240 ? band.buttons[BandSupportToolkit].w>0 : true);
        }
        DeleteObject(body);DeleteObject(strong);DeleteDC(dc);
    }
    for(int width:{884,900,1000,1240,1536,1920}) {
        const auto standalone=CalculateCommandBand(width,nullptr,false);
        assert(!standalone.buttons[BandSupportToolkit].w && !standalone.buttons[BandSupportMenu].w);
        assert(!standalone.labels[7].w && !standalone.separators[5].h && standalone.buttons[BandTransfers].w);
        auto band=CalculateCommandBand(width);ViewRect bounds{0,0,width,104};
        for(int a=0;a<BandCount;++a) {
            if(!band.buttons[a].w)continue;
            assert(Inside(bounds,band.buttons[a]) && band.buttons[a].h==32);
            assert(band.buttons[a].w>=32);
            for(int b=a+1;b<BandCount;++b)assert(!Overlap(band.buttons[a],band.buttons[b]));
            for(auto line:band.separators)assert(!Overlap(band.buttons[a],line));
            for(auto label:band.labels)assert(!Overlap(band.buttons[a],label));
        }
        assert(!band.view.w && !band.view.h);
        assert(band.buttons[BandCopy].x==band.buttons[BandFavorites].x && band.buttons[BandFavorites].x==8);
        // Six groups: Refresh is F5 only; Location holds This PC, Favorites and System; Organize starts with New folder.
        assert(!band.buttons[BandRefresh].w && band.buttons[BandNewFolder].x==band.buttons[BandComputer].x && band.buttons[BandTransfers].x==band.buttons[BandCopyRight].x);
        assert(band.buttons[BandSupportFavorites].y==band.buttons[BandComputer].y && band.buttons[BandToolkit].x>band.buttons[BandSupportFavorites].x);
        assert(band.separators[3].x==band.separators[0].x && !band.separators[4].w && band.separators[1].h==92);
        assert(band.buttons[BandSplit].x==band.buttons[BandFavorites].x+band.buttons[BandFavorites].w+4);
        assert(band.buttons[BandColumns].x==band.buttons[BandSplit].x+36 && band.buttons[BandSingle].x==band.buttons[BandColumns].x+36);
        // Captions: row 1 above its buttons, row 2 below its buttons, each starting at its first button and spanning the group.
        assert(band.labels[4].x==band.buttons[BandFavorites].x && band.labels[4].x+band.labels[4].w==band.buttons[BandTrees].x+band.buttons[BandTrees].w);
        assert(band.labels[1].x==band.buttons[BandCopy].x && band.labels[1].x+band.labels[1].w==band.buttons[BandPaste].x+band.buttons[BandPaste].w);
        assert(band.labels[2].x==band.buttons[BandNewFolder].x && band.labels[6].x==band.buttons[BandTransfers].x);
        assert(band.labels[6].x+band.labels[6].w==band.buttons[BandCopyLeft].x+band.buttons[BandCopyLeft].w);
        assert(band.labels[4].y+band.labels[4].h<=band.buttons[BandFavorites].y && band.labels[1].y>=band.buttons[BandCopy].y+band.buttons[BandCopy].h);
    }
    UiColors c;
    assert(Contrast(c.ink,c.surface)>=4.5 && Contrast(c.muted,c.surface)>=4.5);
    assert(Contrast(c.surface,c.accent)>=4.5 && Contrast(c.ink,c.hover)>=4.5);
    assert(Contrast(c.accent,c.tint)>=4.5 && Contrast(c.partial,c.surface)>=4.5);
    // Both complete and partial bars remain distinct on their pale track.
    assert(Contrast(c.accent,c.sizeTrack)>=3.0 && Contrast(c.partial,c.sizeTrack)>=3.0);
    assert(ColorRef(0x123456)==0x563412);
    std::printf("PASS: %d measured ribbon label fits at 96/120/144 DPI, no clipping at 884 DIP or wider\n",fitChecks);
    std::printf("PASS: %u pane geometry combinations, non-overlap, column fit, addresses, text contrast >=4.5, size-bar contrast >=3 and color conversion\n",count);
}
