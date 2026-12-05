#pragma once

enum class WorkspaceView { Stacked, Columns, Single };
struct WorkspaceViewState {
    WorkspaceView current=WorkspaceView::Stacked,split=WorkspaceView::Stacked;
    void Select(WorkspaceView view) { current=view; if (view!=WorkspaceView::Single) split=view; }
    void ToggleSplit() { Select(current==WorkspaceView::Single ? split : WorkspaceView::Single); }
};
struct ViewRect { int x=0,y=0,w=0,h=0; };
struct WorkspaceLayout {
    ViewRect body,panes[2],divider,treeDividers[2];
    int treeWidths[2]={};
    bool visible[2]={};
};
inline int ViewClamp(int value,int low,int high) {
    if (high<low) low=high;
    return value<low ? low : value>high ? high : value;
}
// On a short window the open Transfers panel puts its options beside the progress card, leaving 32 DIP more for the files.
inline bool TransfersCompact(int width,int height) { return height<640 && width>=760; }
inline int TransfersPanelHeight(int width,int height,bool transfers) {
    return !transfers ? 38 : TransfersCompact(width,height) ? 108 : 140;
}
inline WorkspaceLayout CalculateWorkspaceLayout(int width,int height,WorkspaceView view,
        unsigned active,int split,bool transfers,bool trees,const int* preferredTrees) {
    WorkspaceLayout out;
    int w=width>16 ? width-16 : 0;
    const int top=132;
    int h=height-top-TransfersPanelHeight(width,height,transfers);
    if (h<0) h=0;
    out.body={8,top,w,h};
    if (view==WorkspaceView::Single) {
        active=active ? 1u : 0u;
        out.panes[active]=out.body; out.visible[active]=true;
    } else {
        bool stacked=view==WorkspaceView::Stacked;
        int total=(stacked ? h : w)-8;
        if (total<0) total=0;
        int minimum=stacked ? 150 : 360;
        if (minimum>total/2) minimum=total/2;
        int first=ViewClamp(total*ViewClamp(split,0,1000)/1000,minimum,total-minimum);
        out.visible[0]=out.visible[1]=true;
        if (stacked) {
            out.panes[0]={8,top,w,first}; out.divider={8,top+first,w,8};
            out.panes[1]={8,top+8+first,w,total-first};
        } else {
            out.panes[0]={8,top,first,h}; out.divider={8+first,top,8,h};
            out.panes[1]={16+first,top,total-first,h};
        }
    }
    for (unsigned i=0;i<2;++i) if (out.visible[i] && trees) {
        const auto& p=out.panes[i];
        int maximum=p.w/3;
        if (maximum<130 && p.w>=348) maximum=130;
        if (maximum>280) maximum=280;
        out.treeWidths[i]=ViewClamp(preferredTrees[i],130,maximum);
        int treeHeight=p.h>128 ? p.h-128 : 0;
        out.treeDividers[i]={p.x+8+out.treeWidths[i],p.y+88,6,treeHeight};
    }
    return out;
}
inline bool ViewContains(const ViewRect& r,int x,int y) {
    return r.w>0 && r.h>0 && x>=r.x && y>=r.y && x<r.x+r.w && y<r.y+r.h;
}
