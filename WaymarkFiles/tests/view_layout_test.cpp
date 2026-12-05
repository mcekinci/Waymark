#include "../src/view_layout.hpp"
#include <cassert>
#include <initializer_list>
#include <cstdio>

static bool Inside(const ViewRect& parent,const ViewRect& child) {
    return child.w>=0 && child.h>=0 && child.x>=parent.x && child.y>=parent.y &&
        child.x+child.w<=parent.x+parent.w && child.y+child.h<=parent.y+parent.h;
}
int main() {
    unsigned cases=0;
    const int widths[]={884,1000,1240,1920},heights[]={580,700,1040};
    const int splits[]={-500,0,100,500,900,1000,1500};
    for (int w:widths) for (int h:heights) for (int split:splits)
    for (int v=0;v<3;++v) for (unsigned active=0;active<2;++active)
    for (int panel=0;panel<2;++panel) for (int trees=0;trees<2;++trees) {
        int preferred[]={-1,500}; auto view=static_cast<WorkspaceView>(v);
        auto a=CalculateWorkspaceLayout(w,h,view,active,split,panel!=0,trees!=0,preferred);
        assert(Inside({0,0,w,h},a.body));
        for (unsigned i=0;i<2;++i) {
            assert(a.visible[i]==(view!=WorkspaceView::Single || i==active));
            if (!a.visible[i]) continue;
            assert(Inside(a.body,a.panes[i]));
            assert(a.panes[i].w>=360 && a.panes[i].h>=150);
            if (trees) {
                assert(a.treeWidths[i]>=130 && a.treeWidths[i]<=280);
                assert(Inside(a.panes[i],a.treeDividers[i]));
                assert(a.panes[i].w-a.treeWidths[i]-18>=200);
            } else assert(a.treeWidths[i]==0 && a.treeDividers[i].w==0);
        }
        if (view!=WorkspaceView::Single) {
            assert(Inside(a.body,a.divider));
            if (view==WorkspaceView::Stacked) {
                assert(a.panes[0].h+a.divider.h+a.panes[1].h==a.body.h);
                assert(a.panes[0].y+a.panes[0].h==a.divider.y);
                assert(a.divider.y+a.divider.h==a.panes[1].y);
            } else {
                assert(a.panes[0].w+a.divider.w+a.panes[1].w==a.body.w);
                assert(a.panes[0].x+a.panes[0].w==a.divider.x);
                assert(a.divider.x+a.divider.w==a.panes[1].x);
            }
        }
        auto b=CalculateWorkspaceLayout(w,h,view,active,split,!panel,trees!=0,preferred);
        assert((panel ? b.body.h-a.body.h : a.body.h-b.body.h)==(TransfersCompact(w,h) ? 70 : 102));
        assert(TransfersCompact(w,h)==(h<640));
        ++cases;
    }
    for (auto orientation:{WorkspaceView::Stacked,WorkspaceView::Columns}) {
        WorkspaceViewState state; state.Select(orientation);
        for (unsigned n=0;n<100;++n) {
            state.ToggleSplit(); assert(state.current==WorkspaceView::Single && state.split==orientation);
            state.ToggleSplit(); assert(state.current==orientation && state.split==orientation);
        }
        state.Select(WorkspaceView::Single); assert(state.split==orientation);
        state.ToggleSplit(); assert(state.current==orientation);
    }
    {
        int preferred[]={-1,500};
        auto shortWindow=CalculateWorkspaceLayout(884,580,WorkspaceView::Stacked,0,500,true,true,preferred);
        assert(shortWindow.panes[0].h>=166 && shortWindow.panes[1].h>=166);
        assert(!TransfersCompact(700,580) && TransfersPanelHeight(700,580,true)==140 && TransfersPanelHeight(884,1040,true)==140);
    }
    assert(ViewContains({10,20,5,6},10,20));
    assert(!ViewContains({10,20,5,6},15,20));
    assert(!ViewContains({10,20,5,6},10,26));
    assert(!ViewContains({},0,0));
    std::printf("PASS: %u layout combinations + split toggle restoration; view visibility, pane bounds, dividers, tree widths, panel space, hit tests\n",cases);
}
