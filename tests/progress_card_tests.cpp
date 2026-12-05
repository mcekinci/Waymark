#define UNICODE
#define _UNICODE
#include "../src/progress_card.hpp"
#include <cstdio>
#pragma comment(lib,"gdi32.lib")
using namespace progress_card;
static int failures=0;
static void check(bool ok,const char* what,int width,int figures){if(!ok){++failures;std::printf("FAIL %s (width %d, figures %d)\n",what,width,figures);}}
static bool empty(const Box& b){return b.w<=0||b.h<=0;}
static bool overlap(const Box& a,const Box& b){return !empty(a)&&!empty(b)&&a.x<b.x+b.w&&b.x<a.x+a.w&&a.y<b.y+b.h&&b.y<a.y+a.h;}
static bool inside(const Box& b,int width,int height){return empty(b)||(b.x>=0&&b.y>=0&&b.x+b.w<=width&&b.y+b.h<=height);}
static bool runningDotPainted=false;
static LONG stepRight=0;
static void recordRound(HDC,RECT r,int,COLORREF,COLORREF){
 if(r.bottom-r.top==8&&r.right-r.left==8)runningDotPainted=true;
 if(r.bottom-r.top==24)stepRight=std::max(stepRight,r.right);
}
struct TaskbarFixture : ITaskbarList3 {
 TBPFLAG state=TBPF_NOPROGRESS;
 ULONGLONG done=0,total=0;
 HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void**) override{return E_NOINTERFACE;}
 ULONG STDMETHODCALLTYPE AddRef() override{return 1;}
 ULONG STDMETHODCALLTYPE Release() override{return 1;}
 HRESULT STDMETHODCALLTYPE HrInit() override{return S_OK;}
 HRESULT STDMETHODCALLTYPE AddTab(HWND) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE DeleteTab(HWND) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE ActivateTab(HWND) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE SetActiveAlt(HWND) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE MarkFullscreenWindow(HWND,BOOL) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE SetProgressValue(HWND,ULONGLONG value,ULONGLONG maximum) override{done=value;total=maximum;return S_OK;}
 HRESULT STDMETHODCALLTYPE SetProgressState(HWND,TBPFLAG value) override{state=value;return S_OK;}
 HRESULT STDMETHODCALLTYPE RegisterTab(HWND,HWND) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE UnregisterTab(HWND) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE SetTabOrder(HWND,HWND) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE SetTabActive(HWND,HWND,DWORD) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE ThumbBarAddButtons(HWND,UINT,LPTHUMBBUTTON) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE ThumbBarUpdateButtons(HWND,UINT,LPTHUMBBUTTON) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE ThumbBarSetImageList(HWND,HIMAGELIST) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE SetOverlayIcon(HWND,HICON,LPCWSTR) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE SetThumbnailTooltip(HWND,LPCWSTR) override{return E_NOTIMPL;}
 HRESULT STDMETHODCALLTYPE SetThumbnailClip(HWND,RECT*) override{return E_NOTIMPL;}
};
int main(){
 {
  TaskbarFixture taskbar;taskbarList()=&taskbar;
  taskbarProgress(nullptr,0,0,TBPF_NORMAL);
  check(taskbar.state==TBPF_INDETERMINATE&&taskbar.total==0,"unknown total keeps taskbar indeterminate",0,0);
  taskbarProgress(nullptr,5,20,TBPF_NORMAL);
  check(taskbar.state==TBPF_NORMAL&&taskbar.done==5&&taskbar.total==20,"known total shows taskbar value",0,0);
  taskbarProgress(nullptr,0,0,TBPF_ERROR);
  check(taskbar.state==TBPF_ERROR,"zero total preserves explicit error state",0,0);
  releaseTaskbar();
 }
 {
  HDC dc=CreateCompatibleDC(nullptr);
  Style style;style.caption=static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));style.round=recordRound;
  Card card;card.steps={{L"Completed preparation",L"",Done},{L"Completed review",L"",Done},{L"Running",L"",Running}};
  for(int width:{160,300}){
   runningDotPainted=false;stepRight=0;
   draw(dc,{0,0,width,height(card,width)},card,style);
   check(runningDotPainted,"the running step stays visible",width,0);
   check(stepRight<=width,"the step pills stay inside the row",width,0);
  }
  card.steps.back().name.assign(100,L'W');runningDotPainted=false;stepRight=0;
  draw(dc,{0,0,160,height(card,160)},card,style);
  check(runningDotPainted&&stepRight<=160,"a long running step is kept within the row",160,0);
  DeleteDC(dc);
 }
 for(int width=280;width<=1600;width+=20)for(int figures=0;figures<=4;++figures)for(int extras=0;extras<4;++extras)for(int known=0;known<2;++known){
  Card card;card.permille=known?420:-1;card.title=L"Memory test 4 of 11";card.detail=L"Moving inversions";card.itemPermille=extras&1?610:-1;
  for(int f=0;f<figures;++f)card.figures.push_back({L"Speed",L"212 MB/s",-1});
  if(extras&2)card.steps={{L"CPU",L"passed",Done},{L"Memory",L"4 of 11",Running}};
  const auto g=geometry(card,width);
  std::vector<Box> boxes{g.percent,g.title,g.detail,g.bar,g.item,g.steps};for(auto& f:g.figures)boxes.push_back(f);
  check(int(g.figures.size())==figures,"one rect per figure",width,figures);
  check(g.height==height(card,width),"height() matches geometry",width,figures);
  for(size_t i=0;i<boxes.size();++i){check(inside(boxes[i],width,g.height),"rect inside the card",width,figures);for(size_t j=i+1;j<boxes.size();++j)check(!overlap(boxes[i],boxes[j]),"rects do not overlap",width,figures);}
  check(!empty(g.title)&&!empty(g.bar),"title and bar always shown",width,figures);
  check(empty(g.percent)==!known,"percent only when known",width,figures);
  check(empty(g.item)==!(extras&1),"item bar only when asked",width,figures);
  check(empty(g.steps)==!(extras&2),"steps only when asked",width,figures);
  if(figures)check(g.title.w>=120||width<360,"title keeps a readable width",width,figures);
  for(auto& f:g.figures)check(f.w>=72,"figure readable",width,figures);
 }
 // A wide card keeps the figures beside the text; a narrow one moves them to their own row.
 Card four;four.permille=0;four.title=L"t";for(int f=0;f<4;++f)four.figures.push_back({L"a",L"b",-1});
 check(geometry(four,1000).figures[0].y<geometry(four,1000).bar.y&&geometry(four,1000).figures[0].x>geometry(four,1000).title.x,"wide: figures beside the text",1000,4);
 check(geometry(four,560).figures[0].y>=geometry(four,560).detail.y+geometry(four,560).detail.h,"narrow: figures below the text",560,4);
 // figuresThatFit keeps a card one row tall (File Manager's transfer panel has a fixed height).
 for(int width=280;width<=1600;width+=10)for(int known=0;known<2;++known){const int n=figuresThatFit(width,known!=0);Card c;c.permille=known?0:-1;c.title=L"t";
  for(int f=0;f<n;++f)c.figures.push_back({L"a",L"b",-1});const auto g=geometry(c,width);check(n>=0&&n<=4,"fit count in range",width,n);
  if(n)check(g.figures[0].y<g.bar.y&&g.figures[0].x>g.title.x,"fitted figures stay beside the text",width,n);
  if(n<4){c.figures.push_back({L"a",L"b",-1});const auto more=geometry(c,width);check(more.figures[0].y>=more.detail.y+more.detail.h,"one more figure would need its own row",width,n+1);}}
 // "i of N" counts in FACE progress lines.
 int i=0,n=0;
 check(findCount(L"Batch 2 of 3: Memory test 4 of 11: Walking ones (2048 MiB)",12,i,n)&&i==4&&n==11,"count after the batch prefix",0,0);
 check(findCount(L"Batch 1 of 3: CPU test 15 of 15: AES",0,i,n)&&i==1&&n==3,"first count",0,0);
 check(!findCount(L"Batch 1 of 3: CPU Stress Test: all cores for 60 s",12,i,n),"no count",0,0);
 check(!findCount(L"test 0 of 0",0,i,n)&&!findCount(L"test 5 of 4",0,i,n),"impossible counts rejected",0,0);
 check(!findCount(L"test 4 of",0,i,n)&&!findCount(L"of 4",0,i,n),"half counts rejected",0,0);
 // Indeterminate: the thumb stays inside the bar, moves out and back, and the summary names no percentage.
 {RECT bar{100,10,500,20};RECT first=thumb(bar,0),mid=thumb(bar,499),back=thumb(bar,900);bool inside=true,moves=first.left<mid.left&&back.left<mid.left&&back.left>first.left;
  for(int at=-5;at<1100;at+=7){RECT t=thumb(bar,at);inside=inside&&t.left>=bar.left&&t.right<=bar.right&&t.top==bar.top&&t.bottom==bar.bottom&&t.right>t.left;}
  check(inside,"sweep thumb stays inside the bar",0,0);check(moves,"sweep thumb moves out and back",0,0);
  Card busy;busy.indeterminate=true;busy.title=L"Scanning devices";check(summary(busy).find(L"%")==std::wstring::npos,"indeterminate summary has no percentage",0,0);
  {Card done;done.permille=1000;done.title=L"All batches passed";done.detail=L"Review each result in the list below.";done.figures={{L"Elapsed",L"30 s"}};
   check(summary(done)==L"100%. All batches passed. Review each result in the list below. Elapsed 30 s","a part ending in a full stop gets no second one",0,0);}
  check(geometry(busy,600).percent.w==0&&!empty(geometry(busy,600).bar),"indeterminate card has a bar and no percentage",0,0);}
 // The 40 px percentage font is cached per size and rebuilt when the size (DPI) changes.
 {HFONT a=percentFont(40),b=percentFont(40);LOGFONTW lf{};GetObjectW(a,sizeof(lf),&lf);check(a==b&&lf.lfHeight==-40,"percentage font is reused",0,0);
  HFONT c=percentFont(60);GetObjectW(c,sizeof(lf),&lf);check(lf.lfHeight==-60,"percentage font follows the DPI",0,0);}
 {HFONT owner=CreateFontW(-16,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Arial");LOGFONTW lf{};GetObjectW(percentFont(40,owner),sizeof(lf),&lf);check(!wcscmp(lf.lfFaceName,L"Arial")&&lf.lfHeight==-40,"percentage inherits owner font face",0,0);DeleteObject(owner);}
 std::printf("%s (%d failures)\n",failures?"FAIL":"PASS",failures);return failures?1:0;
}
