#pragma once
#include "view_layout.hpp"
#include <initializer_list>
struct PaneGeometry {
    ViewRect label,tabs,plus,close,back,forward,up,drive,path,go,treeLabel,tree,filter,list,summary,space,spaceBar;
    bool driveVisible;
    int columns[9];
};
// tabs: a tab strip row above the address row; without it the pane letter, address row and "+" share one row.
// footer: the per-pane summary and capacity line; the main window moves them into its status bar when no transfer panel hides it.
inline PaneGeometry CalculatePaneGeometry(ViewRect box,int treeWidth,bool trees,bool tabs=true,bool footer=true) {
    PaneGeometry g={}; int x=box.x,y=box.y,w=box.w,h=box.h;
    const int row=tabs ? 33 : 3,filterY=row+31,listY=row+55,reserve=footer ? 28 : 8;
    g.label={x+8,y+7,tabs ? 58 : 20,20}; g.tabs={x+74,y+3,w-118,28}; g.plus={x+w-36,y+3,28,25}; g.close={};
    int pathStart=108,goX=w-36;
    if(!tabs){g.back={x+32,y+row,28,28};g.forward={x+64,y+row,28,28};g.up={x+96,y+row,28,28};pathStart=132;goX=w-68;}
    else{g.back={x+8,y+row,28,28};g.forward={x+40,y+row,28,28};g.up={x+72,y+row,28,28};}
    g.driveVisible=false; g.drive={x+pathStart-4,y+row,136,26};
    // No Go button since 0.9.2 (Enter in the path box goes there): the path box takes its place.
    g.path={x+pathStart,y+row,goX+28-pathStart,26}; g.go={};
    int left=x+8+(trees ? treeWidth+8 : 0),listWidth=x+w-8-left;
    g.treeLabel={x+8,y+filterY,treeWidth,20}; g.tree={x+8,y+listY,treeWidth,h-listY-reserve};
    g.filter={left,y+filterY,listWidth,22}; g.list={left,y+listY,listWidth,h-listY-reserve};
    // Keep capacity in one compact footer group: meter, then percentage/free text.
    if(footer){
    int textWidth=w>=700 ? 310 : w>=500 ? 260 : 200;
    int meterWidth=w>=900 ? 160 : w>=700 ? 120 : w>=500 ? 80 : 48;
    int right=x+w-8,footerY=y+h-23;
    g.space={right-textWidth,footerY,textWidth,19};
    g.spaceBar={g.space.x-8-meterWidth,footerY+6,meterWidth,7};
    g.summary={x+8,footerY,g.spaceBar.x-x-24,19};
    }
    g.columns[1]=72;
    if(listWidth>=900){g.columns[2]=100;g.columns[3]=142;g.columns[4]=92;g.columns[8]=118;}
    else if(listWidth>=620){g.columns[2]=88;g.columns[3]=134;g.columns[4]=92;}
    else if(listWidth>=420){g.columns[2]=76;g.columns[4]=88;}
    else if(listWidth>=270)g.columns[2]=72;
    if(listWidth>=420)g.columns[5]=g.columns[6]=g.columns[7]=28;
    g.columns[0]=listWidth-18;for(unsigned i=1;i<9;++i)g.columns[0]-=g.columns[i];
    if(g.columns[0]<60)g.columns[0]=60;
    if(!tabs)g.tabs={};
    return g;
}

// Explorer command bands. Button widths come from the measured label (text DIP width + the 36 DIP glyph slot + 8 DIP right pad),
// so a label never clips at any DPI; the caller measures with the real font. Row 1 captions sit above their buttons and row 2 captions
// below theirs, so a caption is next to one row only.
enum BandCommand { BandNewFolder,BandCopy,BandCut,BandPaste,BandRename,BandDelete,BandRefresh,
    BandToolkit,BandComputer,BandSplit,BandTrees,BandTransfers,BandFavorites,BandCopyRight,BandCopyLeft,BandColumns,BandSingle,BandSupportToolkit,BandSupportFavorites,BandSupportMenu,BandCount };
// nullptr: icon-only button. BandToolkit and BandFavorites are the ribbon's "System" and "New tab" buttons.
inline constexpr const wchar_t* BandLabels[BandCount]={L"New folder",L"Copy",L"Cut",L"Paste",L"Rename",L"Delete",L"Refresh",L"System",L"This PC",nullptr,L"Trees",L"Transfers",L"New tab",
    L"Copy A to B",L"Copy B to A",nullptr,nullptr,L"Waymark Home",L"Favorites",L"Waymark"};
// Typical 14 px label widths in DIP, used when the caller does not measure (layout tests without a font).
inline constexpr int BandTextDefault[BandCount]={70,32,22,36,50,38,50,46,50,0,34,62,54,80,80,0,0,62,58,46};
struct CommandBandGeometry { ViewRect buttons[BandCount],view,separators[6],labels[8]; };
// text: measured label widths in DIP per BandCommand (0 for icon-only), or nullptr for BandTextDefault.
inline CommandBandGeometry CalculateCommandBand(int width,const int* text=nullptr,bool waymarkHome=true) {
    CommandBandGeometry g={};
    const int row1=16,row2=52,caption1=0,caption2=84,gap=4,group=8;
    if(!text)text=BandTextDefault;
    auto size=[&](int b){return BandLabels[b]?text[b]+44:32;};
    // Places buttons left to right on one row and returns the right edge.
    auto run=[&](int x,int y,std::initializer_list<int> list){bool first=true;for(int b:list){if(!first)x+=gap;first=false;g.buttons[b]={x,y,size(b),32};x+=size(b);}return x;};
    // Workspace / Clipboard, Location / Organize, then Transfers on two rows, then Waymark Home. Refresh is F5 (no button), as in
    // the other Waymark tools; New folder sits with Rename and Delete; System and Favorites are places, so they join This PC.
    int end1=run(8,row1,{BandFavorites,BandSplit,BandColumns,BandSingle,BandTrees});
    int end2=run(8,row2,{BandCopy,BandCut,BandPaste});
    int col2=(end1>end2?end1:end2)+group;
    end1=run(col2,row1,{BandComputer,BandSupportFavorites,BandToolkit});
    int org=run(col2,row2,{BandNewFolder,BandRename,BandDelete});
    int col3=(end1>org?end1:org)+group;
    int copies=run(col3,row1,{BandCopyRight,BandCopyLeft});
    int queue=run(col3,row2,{BandTransfers});
    g.labels[4]={8,caption1,g.buttons[BandTrees].x+g.buttons[BandTrees].w-8,16};
    g.labels[1]={8,caption2,g.buttons[BandPaste].x+g.buttons[BandPaste].w-8,16};
    g.labels[5]={col2,caption1,end1-col2,16};
    g.labels[2]={col2,caption2,org-col2,16};
    g.labels[6]={col3,caption1,(copies>queue?copies:queue)-col3,16};
    g.separators[0]={col2-group/2,4,1,44};g.separators[3]={col2-group/2,56,1,40};
    g.separators[1]={col3-group/2,4,1,92};
    if(!waymarkHome)return g;
    int supportX=(copies>queue?copies:queue)+group;
    int tool=size(BandSupportToolkit);
    if(supportX+tool+8<=width){
        g.buttons[BandSupportToolkit]={supportX,row1,tool,32};
        g.labels[7]={supportX,caption1,tool,16};g.separators[5]={supportX-group/2,4,1,44};
    } else {
        const int menuX=queue+group; // narrow: the Waymark menu takes row 2 beside Transfers, where there is room
        g.buttons[BandSupportMenu]={menuX,row2,size(BandSupportMenu),32};g.labels[7]={menuX,caption2,size(BandSupportMenu),16};g.separators[5]={menuX-group/2,56,1,40};
    }
    return g;
}
