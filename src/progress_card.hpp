#pragma once
// The running-job card shared by FACE, Disk Image and File Manager: a large percentage, the current task,
// up to four figures, a thick bar, an optional bar for the current item and a row of step pills.
// Paint only: each screen keeps its own state and passes a Card; Style carries its fonts and rounded fill.
#include <windows.h>
#include <shobjidl.h>
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#ifndef CLR_NONE
#define CLR_NONE 0xFFFFFFFFL
#endif
#include <algorithm>
#include <string>
#include <vector>
namespace progress_card {
enum Tone {Info,Good,Warn,Bad};
enum StepState {Queued,Running,Done,Warned,Failed,Skipped};
struct Figure {std::wstring label,value;int tone=-1;}; // -1: ink
struct Step {std::wstring name,note;StepState state=Queued;};
// indeterminate: no total is known; the main bar shows a sweeping thumb at sweep (0..999, the caller advances it from a timer).
struct Card {int permille=-1;std::wstring title,detail;std::vector<Figure> figures;int tone=Info;int itemPermille=-1;std::vector<Step> steps;bool indeterminate=false;int sweep=0;bool showPercent=true;};
struct Box {int x=0,y=0,w=0,h=0;};
struct Geometry {Box percent,title,detail,bar,item,steps;std::vector<Box> figures;int height=0;};
// Layout in DIP for a card width in DIP. Figures sit beside the text while it keeps 200 DIP, else on their own row.
inline Geometry geometry(const Card& c,int width){
 Geometry g;const int known=c.permille>=0&&c.showPercent,textX=known?122:0,count=int(std::min<size_t>(c.figures.size(),4)),figureW=124,figuresW=count*figureW;
 if(known)g.percent={0,0,110,56};
 int top=56;
 if(!count||width-textX-figuresW-16>=200){const int textW=width-textX-(count?figuresW+16:0);g.title={textX,4,textW,24};g.detail={textX,30,textW,20};
  for(int i=0;i<count;++i)g.figures.push_back({width-figuresW+i*figureW,6,figureW-8,44});}
 else{g.title={textX,4,width-textX,24};g.detail={textX,30,width-textX,20};const int columns=std::max(1,std::min(count,width/96)),columnW=width/columns,rows=(count+columns-1)/columns;
  for(int i=0;i<count;++i)g.figures.push_back({(i%columns)*columnW,60+(i/columns)*48,columnW-8,44});top=60+rows*48;}
 g.bar={0,top+4,width,10};int y=g.bar.y+g.bar.h;
 if(c.itemPermille>=0){g.item={0,y+6,width,4};y=g.item.y+g.item.h;}
 if(!c.steps.empty()){g.steps={0,y+12,width,24};y=g.steps.y+g.steps.h;}
 g.height=y+2;return g;}
inline int height(const Card& c,int width){return geometry(c,width).height;}
// How many figures still sit beside the text (one-row card) at this width.
inline int figuresThatFit(int width,bool known){return std::clamp((width-(known?122:0)-216)/124,0,4);}
// The first "i of n" at or after from, with 1 <= i <= n ("Memory test 4 of 11").
inline bool findCount(const std::wstring& text,size_t from,int& i,int& n){
 for(size_t p=from;p<text.size();++p){if(!iswdigit(text[p])||(p>from&&iswdigit(text[p-1])))continue;size_t q=p;long a=0,b=0;while(q<text.size()&&iswdigit(text[q])&&a<100000)a=a*10+(text[q++]-L'0');
  if(text.compare(q,4,L" of ")!=0)continue;size_t r=q+4;if(r>=text.size()||!iswdigit(text[r]))continue;while(r<text.size()&&iswdigit(text[r])&&b<100000)b=b*10+(text[r++]-L'0');
  if(a>=1&&a<=b){i=int(a);n=int(b);return true;}}
 return false;}
// One line for screen readers; callers set it as the control's window text.
// Parts are joined as sentences; a part that already ends with a full stop gets no second one.
inline std::wstring summary(const Card& c){std::wstring s;if(c.permille>=0&&c.showPercent)s=std::to_wstring(c.permille/10)+L"%. ";s+=c.title;const auto next=[&s](const std::wstring& part){s+=(!s.empty()&&s.back()==L'.'?L" ":L". ")+part;};
 if(!c.detail.empty())next(c.detail);for(auto& f:c.figures)next(f.label+L" "+f.value);for(auto& t:c.steps)next(t.name+(t.note.empty()?L"":L" "+t.note));return s;}
struct Style {UINT dpi=96;HFONT title=nullptr,body=nullptr,caption=nullptr,strong=nullptr;COLORREF back=RGB(255,255,255),ink=RGB(24,45,63),muted=RGB(71,89,105),track=RGB(229,235,242);bool highContrast=false;
 void(*round)(HDC,RECT,int,COLORREF,COLORREF)=nullptr;}; // round(dc,rect,radius,fill,edge); edge CLR_NONE draws no outline
inline void tone(bool highContrast,int level,COLORREF& tint,COLORREF& strongColor){static const COLORREF t[]={RGB(234,243,251),RGB(231,246,237),RGB(253,244,226),RGB(252,235,235)},k[]={RGB(20,83,135),RGB(22,122,70),RGB(138,84,0),RGB(184,38,38)};
 level=std::clamp(level,0,3);tint=highContrast?GetSysColor(COLOR_WINDOW):t[level];strongColor=highContrast?GetSysColor(COLOR_WINDOWTEXT):k[level];}
inline void tone(const Style& s,int level,COLORREF& tint,COLORREF& strongColor){tone(s.highContrast,level,tint,strongColor);}
inline void fillRound(HDC dc,const Style& s,RECT r,int radius,COLORREF fill,COLORREF edge){if(s.round)s.round(dc,r,radius,fill,edge);else{HBRUSH b=CreateSolidBrush(fill);FillRect(dc,&r,b);DeleteObject(b);}}
// The sweeping thumb inside a bar of rect r; sweep 0..999 goes out and back. Thumb is 30% of the bar, never narrower than the bar is tall.
inline RECT thumb(RECT r,int sweep){const LONG w=r.right-r.left,t=std::max<LONG>(r.bottom-r.top,w*3/10);const int at=std::clamp(sweep,0,999),pos=at<500?at*2:(999-at)*2;const LONG x=r.left+MulDiv(int(std::max<LONG>(w-t,0)),pos,1000);return RECT{x,r.top,x+t,r.bottom};}
// An indeterminate bar on its own (no card): a track with the thumb. strongColor is the thumb outside High Contrast.
inline void sweepBar(HDC dc,RECT r,int sweep,const Style& s,COLORREF strongColor){const int radius=std::max(1,int(r.bottom-r.top)/2);
 fillRound(dc,s,r,radius,s.highContrast?GetSysColor(COLOR_WINDOW):s.track,s.highContrast?GetSysColor(COLOR_WINDOWTEXT):CLR_NONE);
 fillRound(dc,s,thumb(r,sweep),radius,s.highContrast?GetSysColor(COLOR_HIGHLIGHT):strongColor,CLR_NONE);}
// The 40 px percentage font, kept per size and rebuilt when the DPI changes (paint runs often).
inline HFONT percentFont(int px,HFONT owner=nullptr){static int made=0;static HFONT font=nullptr;static std::wstring face;LOGFONTW role{};if(!owner||!GetObjectW(owner,sizeof(role),&role))wcscpy_s(role.lfFaceName,L"Segoe UI");if(!font||made!=px||face!=role.lfFaceName){if(font)DeleteObject(font);font=CreateFontW(-px,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,role.lfFaceName);made=px;face=role.lfFaceName;}return font;}
inline void draw(HDC dc,RECT area,const Card& c,const Style& in){
 Style s=in;if(s.highContrast){s.back=GetSysColor(COLOR_WINDOW);s.ink=s.muted=GetSysColor(COLOR_WINDOWTEXT);s.track=GetSysColor(COLOR_WINDOW);}
 const auto px=[&](int v){return MulDiv(v,int(s.dpi),96);};
 const auto rect=[&](const Box& b){return RECT{area.left+px(b.x),area.top+px(b.y),area.left+px(b.x+b.w),area.top+px(b.y+b.h)};};
 const auto round=[&](RECT r,int radius,COLORREF fill,COLORREF edge){fillRound(dc,s,r,radius,fill,edge);};
 const auto text=[&](const std::wstring& t,const Box& b,HFONT f,COLORREF color,UINT extra=0){if(b.w<=0||t.empty())return;RECT r=rect(b);auto old=SelectObject(dc,f);SetTextColor(dc,color);DrawTextW(dc,t.c_str(),-1,&r,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|(extra?extra:DT_END_ELLIPSIS));SelectObject(dc,old);};
 HBRUSH back=CreateSolidBrush(s.back);FillRect(dc,&area,back);DeleteObject(back);SetBkMode(dc,TRANSPARENT);
 const auto g=geometry(c,MulDiv(area.right-area.left,96,int(s.dpi)));COLORREF tint,strongColor;tone(s,c.tone,tint,strongColor);
 if(c.permille>=0&&c.showPercent)text(std::to_wstring(std::clamp(c.permille,0,1000)/10)+L"%",g.percent,percentFont(px(40),s.title),strongColor,DT_LEFT);
 text(c.title,g.title,s.title,s.ink);text(c.detail,g.detail,s.body,s.muted,c.detail.find(L'\\')!=std::wstring::npos?DT_PATH_ELLIPSIS:0);
 for(size_t i=0;i<g.figures.size();++i){const auto& f=c.figures[i];Box label=g.figures[i],value=label;label.h=18;value.y+=20;value.h=24;COLORREF ft,fs;tone(s,f.tone,ft,fs);
  text(f.label,label,s.caption,s.muted);text(f.value,value,s.strong,f.tone<0?s.ink:fs);}
 const auto bar=[&](const Box& b,int permille,COLORREF fill){RECT r=rect(b);const int radius=std::max(1,int(r.bottom-r.top)/2);round(r,radius,s.track,s.highContrast?GetSysColor(COLOR_WINDOWTEXT):CLR_NONE);
  if(permille>0){RECT f=r;f.right=f.left+std::max<LONG>(2*radius,MulDiv(r.right-r.left,std::min(permille,1000),1000));round(f,radius,s.highContrast?GetSysColor(COLOR_HIGHLIGHT):fill,CLR_NONE);}};
 if(c.indeterminate)sweepBar(dc,rect(g.bar),c.sweep,s,strongColor);
 else bar(g.bar,c.permille,strongColor);if(c.itemPermille>=0)bar(g.item,c.itemPermille,s.highContrast?strongColor:RGB(122,160,196));
 if(!c.steps.empty()){RECT row=rect(g.steps);auto old=SelectObject(dc,s.caption);LONG x=row.left;const size_t n=c.steps.size();
  std::vector<std::wstring> labels;std::vector<LONG> widths;for(auto& t:c.steps){labels.push_back(t.name+(t.note.empty()?L"":L" \u00b7 "+t.note));SIZE size{};GetTextExtentPoint32W(dc,labels.back().c_str(),int(labels.back().size()),&size);widths.push_back(size.cx+px(30));}
  const auto moreWidth=[&](size_t hidden){const auto t=L"+"+std::to_wstring(hidden);SIZE size{};GetTextExtentPoint32W(dc,t.c_str(),int(t.size()),&size);return size.cx;};
  const LONG gap=px(8),rowWidth=row.right-row.left;
  const auto overflow=[&](size_t hidden){return hidden?gap+moreWidth(hidden):0;};
  size_t shown=0;LONG used=0;for(;shown<n;++shown){const LONG next=used+widths[shown]+(shown?gap:0);if(next+overflow(n-shown-1)>rowWidth)break;used=next;}
  const size_t running=size_t(std::find_if(c.steps.begin(),c.steps.end(),[](const Step& step){return step.state==Running;})-c.steps.begin());
  LONG runningWidth=0;
  if(running>=shown&&running<n){
   // Keep the earliest pills that fit before the running step, with room for the hidden count.
   while(shown&&used+gap+widths[running]+overflow(n-shown-1)>rowWidth){
    --shown;used-=widths[shown]+(shown?gap:0);
   }
   const LONG room=rowWidth-used-(shown?gap:0),countWidth=overflow(n-shown-1);
   runningWidth=std::min(widths[running],room-(room>=px(60)+countWidth?countWidth:0));
  }
  const auto drawStep=[&](size_t i,LONG w){const auto& t=c.steps[i];const auto& label=labels[i];
   const int level=t.state==Done?Good:t.state==Warned?Warn:t.state==Failed?Bad:Info;COLORREF pt,ps;tone(s,level,pt,ps);const bool active=t.state!=Queued&&t.state!=Skipped;
   RECT pill{x,row.top,x+w,row.bottom};round(pill,(row.bottom-row.top)/2,active?pt:s.back,active&&!s.highContrast?CLR_NONE:s.highContrast?s.ink:s.track);
   const int dot=px(t.state==Running?8:6),cy=(row.top+row.bottom)/2;RECT d{x+px(10),cy-dot/2,x+px(10)+dot,cy-dot/2+dot};round(d,dot/2,active?ps:s.muted,CLR_NONE);
   RECT tr{x+px(22),row.top,pill.right-px(6),row.bottom};SetTextColor(dc,active?ps:s.muted);DrawTextW(dc,label.c_str(),-1,&tr,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);x=pill.right+gap;};
  for(size_t i=0;i<shown;++i)drawStep(i,widths[i]);
  if(runningWidth>=px(30)){drawStep(running,runningWidth);++shown;}
  if(shown<n&&row.right-x>=moreWidth(n-shown)){const auto more=L"+"+std::to_wstring(n-shown);RECT m{x,row.top,row.right,row.bottom};SetTextColor(dc,s.muted);DrawTextW(dc,more.c_str(),-1,&m,DT_LEFT|DT_VCENTER|DT_SINGLELINE);}
  SelectObject(dc,old);}
}
// Progress on the taskbar button; does nothing where the shell offers no taskbar (WinPE) or COM is not started.
#pragma comment(lib,"ole32.lib")
inline ITaskbarList3*&taskbarList(){static ITaskbarList3*t=nullptr;return t;}
inline void taskbarProgress(HWND w,ULONGLONG done,ULONGLONG total,TBPFLAG state){auto&taskbar=taskbarList();if(!taskbar&&(FAILED(CoCreateInstance(CLSID_TaskbarList,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&taskbar)))||FAILED(taskbar->HrInit()))){if(taskbar)taskbar->Release();taskbar=nullptr;return;}if(state==TBPF_NORMAL){if(total)taskbar->SetProgressValue(w,done,total);else state=TBPF_INDETERMINATE;}taskbar->SetProgressState(w,state);}
inline void releaseTaskbar(){if(auto&t=taskbarList()){t->Release();t=nullptr;}}
// A long job finished while the technician looked elsewhere: flash the taskbar button until the window is used.
inline void flashIfAway(HWND w){if(GetForegroundWindow()!=w){FLASHWINFO flash{sizeof(flash),w,FLASHW_ALL|FLASHW_TIMERNOFG,0,0};FlashWindowEx(&flash);}}
}
