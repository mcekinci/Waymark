#pragma once
// Drive Health: read-only queries with local visit history. Opened as `WaymarkDiskImageClone.exe
// --drive-health`; the host fills `collect`. Reading runs on a worker thread so a slow USB bridge never freezes the window.
#include "native_ui.hpp"
#include "home_model.hpp"
#include "drive_health_history.hpp"
#include "drive_history.hpp"
#include "atomic_text_save.hpp"
#include "job_findings.hpp"
#include <commdlg.h>
#include <dbt.h>
#include <functional>
#include <thread>
#pragma comment(lib,"comdlg32.lib")
#pragma comment(lib,"ole32.lib")
namespace drive_health_ui {
using drive_health::Drive;
inline std::function<std::vector<Drive>()> collect; // test seam: the host or a fixture supplies the drives
inline std::function<drive_history::History()> historyReader;
inline bool(*elevated)()=ui::elevated;
// The findings board: one finding per drive that gave a verdict. The same drive with the same verdict is saved once.
// The serial number and mount points stay out; model, bus and size say which drive it was.
inline void saveFindings(const std::vector<Drive>& drives){
 for(const auto& d:drives){
  if(d.health.level<0)continue;
  const auto which=report_privacy::maskKnown((d.model.empty()?d.name:d.name+L" "+d.model)+L" ("+d.bus+L", "+d.size+L")",d.serial);
  auto reason=d.health.reason;
  auto hot=reason.find(L"Running hot:");
  if(hot!=reason.npos){
   auto end=reason.find(L'.',hot);
   reason.replace(hot,end==reason.npos?end:end-hot,L"Running hot");
  }
  auto summary=which+L": "+drive_health::word(d.health.level)+L".";
  if(!d.changes.empty()||!d.trend.empty()||!d.notice.empty()){
   summary+=L" "+d.since+L".";
   if(!d.changes.empty())summary+=L" "+d.changes+L".";
   if(d.newErrors)summary+=L" Back up important files.";
  }
  summary+=L" "+d.health.reason;
  if(!d.trend.empty())summary+=L" "+d.trend+L".";
  if(!d.notice.empty())summary+=L" "+d.notice;
  auto safe=[&](const std::wstring& value){return report_privacy::redact(report_privacy::maskKnown(value,d.serial));};
  job_findings::record(L"Drive Health",L"disk-health",job_findings::severityOf(d.health.level),drive_health::word(d.health.level),
                       safe(summary),safe(which+L"|"+std::to_wstring(d.health.level)+L"|"+reason+L"|"+std::to_wstring(d.newErrors)));
 }
}
enum {BannerId=4,SaveId=101,CopyId=102,RefreshId=103,ClearId=107,FullSerialId=104,CardId=300,ResultMessage=WM_APP+1,GlideTimer=21,CaptionTimer=22,ExitTimer=23,HotplugTimer=24};
struct State {
 drive_health_history::Visit visit;
 bool pe=pe_keyboard::isPE(),confirming=false;
 HWND clear=nullptr;
 drive_history::History history,incomingHistory;
 HWND historyTitle=nullptr;
 std::vector<HWND> historyRows;
 HWND heading=nullptr,subtitle=nullptr,banner=nullptr,save=nullptr,copy=nullptr,refresh=nullptr,fullSerial=nullptr;std::vector<HWND> cards;std::vector<Drive> drives,incoming;std::wstring error,incomingError;std::thread worker;
 unsigned routeVolume=0;bool admin=false,read=false,closing=false,gliding=false;int bannerLevel=0,scroll=0,content=0,view=0,glide=0;std::wstring bannerText=L"Reading drives...";home::Wheel wheel;};
inline State* state(HWND w){return reinterpret_cast<State*>(GetWindowLongPtrW(w,GWLP_USERDATA));}
inline std::wstring reportFilename(const SYSTEMTIME& time){
 wchar_t name[64]{};
 swprintf_s(name,L"Waymark-drive-health-%04u%02u%02u.txt",time.wYear,time.wMonth,time.wDay);
 return name;
}
inline std::wstring report(const State&s){SYSTEMTIME t{};GetLocalTime(&t);wchar_t stamp[32]{};swprintf_s(stamp,L"%04u-%02u-%02u %02u:%02u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute);return drive_health::reportText(s.drives,s.admin,stamp,s.pe);}
inline bool copyText(HWND w,const std::wstring&t){bool open=false;for(int i=0;i<20&&!(open=OpenClipboard(w)!=FALSE);++i)Sleep(25);if(!open)return false;EmptyClipboard();bool ok=false;if(HGLOBAL g=GlobalAlloc(GMEM_MOVEABLE,(t.size()+1)*sizeof(wchar_t))){if(void*p=GlobalLock(g)){memcpy(p,t.c_str(),(t.size()+1)*sizeof(wchar_t));GlobalUnlock(g);ok=SetClipboardData(CF_UNICODETEXT,g)!=nullptr;}if(!ok)GlobalFree(g);}CloseClipboard();return ok;}
// The banner names every drive to replace; without administrator rights (or a token Windows refuses) no drive can answer, so that comes first.
inline void judge(State&s){size_t good=0,partial=0,denied=0;std::wstring replace;const Drive*watch=nullptr;for(auto&d:s.drives){partial+=d.health.reason==drive_health::noAtaStatus;denied+=d.health.reason==drive_health::needsAdmin;good+=d.health.level==0;if(d.health.level==2)replace+=(replace.empty()?L"":L", ")+d.name;if(d.health.level==1&&!watch)watch=&d;}
 // A drive to replace outranks another drive that refused to answer: the refusal is shown on that drive's own card.
 if(!s.admin){s.bannerLevel=2;s.bannerText=L"Health needs administrator. Model, serial and size are shown.";}
 else if(s.drives.empty()){s.bannerLevel=2;s.bannerText=s.error.empty()?L"No disks found. Connect the drive, then press Refresh.":L"Could not read the disk list. "+s.error;}
 else if(!replace.empty()){if(auto p=replace.rfind(L", ");p!=std::wstring::npos)replace.replace(p,2,L" and ");s.bannerLevel=3;s.bannerText=replace+L" should be replaced. Image it before any repair.";}
 else if(denied){s.bannerLevel=2;s.bannerText=L"Health needs administrator. Model, serial and size are shown.";}
 else if(watch){s.bannerLevel=2;s.bannerText=watch->name+L" needs watching. "+watch->health.reason;}
 else if(!good){s.bannerLevel=0;s.bannerText=partial?L"Overall health is unavailable. Available measurements are shown.":L"No drive returned health data.";}
 else if(good==s.drives.size()){s.bannerLevel=1;s.bannerText=good==1?L"The drive reports Good.":L"All "+std::to_wstring(good)+L" drives report Good.";}
 else{s.bannerLevel=1;s.bannerText=std::to_wstring(good)+L" of "+std::to_wstring(s.drives.size())+L" drives report Good. Overall health is unavailable for the remaining drives.";}}
// Six figures in one row, or two rows of three when narrow; a drive that returned no health data shows only its reason.
inline int bodyHeight(const Drive& d){return drive_health::hasFigures(d.health)?272:124;}
inline int cardHeight(int,const Drive&d){
 return bodyHeight(d)+(d.since.empty()?0:44+22*int(!d.changes.empty()+!d.trend.empty()+!d.notice.empty()));
} // two rows of three tiles beside the ring, then the reason
inline void layout(HWND w,State&s){RECT r{};GetClientRect(w,&r);const int width=MulDiv(r.right,96,int(ui::dpi));
 s.view=MulDiv(r.bottom,96,int(ui::dpi));s.content=194+46+int(s.historyRows.size())*68;for(size_t i=0;i<s.cards.size();++i)s.content+=cardHeight(width,s.drives[i])+12;s.scroll=std::clamp(s.scroll,0,std::max(0,s.content-s.view));
 SCROLLINFO si{sizeof(si),SIF_RANGE|SIF_PAGE|SIF_POS,0,s.content-1,UINT(s.view),s.scroll,0};SetScrollInfo(w,SB_VERT,&si,TRUE);const int y=-s.scroll;
 ui::place(ui::brandControl,24,16+y,40,40);int x=width-24;for(HWND b:{s.refresh,s.copy,s.save}){const int bw=ui::fitButton(b);x-=bw;ui::place(b,x,14+y,bw,34);x-=8;}
 ui::place(s.heading,80,14+y,std::max(40,x-80),36);ui::place(s.subtitle,24,54+y,width-48,22);
 ui::place(s.fullSerial,24,82+y,width-240,26);
 if(s.clear)ui::place(s.clear,width-184,78+y,160,32);ui::place(s.banner,24,118+y,width-48,44);
 int top=182;for(size_t i=0;i<s.cards.size();++i){const int h=cardHeight(width,s.drives[i]);ui::place(s.cards[i],24,top+y,width-48,h);top+=h+12;}
 ui::place(s.historyTitle,24,top+6+y,width-48,30);
 top+=46;
 for(auto row:s.historyRows){ui::place(row,24,top+y,width-48,62);top+=68;}
 ui::laidOut(w);}
inline void scrollTo(HWND w,State&s,int next){next=std::clamp(next,0,std::max(0,s.content-s.view));if(next==s.scroll)return;const int from=s.scroll;s.scroll=next;ui::scrollPage(w,from,next);SCROLLINFO si{sizeof(si),SIF_POS};si.nPos=next;SetScrollInfo(w,SB_VERT,&si,TRUE);}
inline void selectVolume(HWND w,State& s){
 if(!s.routeVolume)return;
 const wchar_t letter=static_cast<wchar_t>(L'A'+s.routeVolume-1);
 for(std::size_t i=0;i<s.drives.size();++i){
  const auto& mounts=s.drives[i].mounts;
  for(std::size_t at=0;at+1<mounts.size();++at){
   if((at&&iswalnum(mounts[at-1]))||towupper(mounts[at])!=letter||mounts[at+1]!=L':')continue;
   int top=182;
   for(std::size_t j=0;j<i;++j)top+=cardHeight(0,s.drives[j])+12;
   scrollTo(w,s,top-118);
   s.bannerText=std::wstring(L"Selected volume ")+letter+L": on "+s.drives[i].name+L". "+s.bannerText;
   SetWindowTextW(s.banner,s.bannerText.c_str());InvalidateRect(s.banner,nullptr,FALSE);
   s.routeVolume=0;return;
  }
 }
 s.routeVolume=0;
}
inline void show(HWND w,State&s){for(HWND c:s.cards)DestroyWindow(c);s.cards.clear();judge(s);SetWindowTextW(s.banner,s.bannerText.c_str());InvalidateRect(s.banner,nullptr,FALSE);
 for(size_t i=0;i<s.drives.size();++i)s.cards.push_back(CreateWindowExW(0,L"STATIC",drive_health::driveBlock(s.drives[i],SendMessageW(s.fullSerial,BM_GETCHECK,0,0)!=BST_CHECKED).c_str(),WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)(CardId+i),GetModuleHandleW(nullptr),nullptr));
 for(HWND row:s.historyRows)DestroyWindow(row);
 s.historyRows.clear();
 auto add=[&](const std::wstring& value){
  auto row=CreateWindowW(L"STATIC",value.c_str(),WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)105,nullptr,nullptr);
  s.historyRows.push_back(row);
 };
 for(auto& row:drive_history::seen(s.history)){
  const auto count=s.history.systemAvailable&&!s.history.partial?std::to_wstring(row.count):L"unknown";
  add(drive_history::label(row.device)+L"\nFirst "+win_events::timeText(row.first)+L"    Last "+win_events::timeText(row.last)+
      L"    Unexpected disconnects: "+count);
 }
 SetWindowTextW(s.historyTitle,s.history.offline?L"Drives seen on offline Windows    /    Last 7 days":L"Drives seen on this PC    /    Last 7 days");
 if(s.history.noTarget)add(L"Drive history unavailable.\nWaymark PE could not identify a single Windows installation.");
 else if(s.read&&(!s.history.partitionAvailable||s.history.partial||s.historyRows.empty()))
  add(s.history.partial?L"Some records could not be read.\nDisconnect counts are unavailable.":
      L"No matching partition records in the last 7 days.\nEarlier connections may be missing.");
 EnableWindow(s.save,s.read);EnableWindow(s.copy,s.read);layout(w,s);}
inline void refresh(HWND w,State&s){if(s.worker.joinable()||s.confirming||!collect)return;if(s.clear)EnableWindow(s.clear,FALSE);EnableWindow(s.refresh,FALSE);s.bannerLevel=0;s.bannerText=L"Reading drives...";SetWindowTextW(s.banner,s.bannerText.c_str());InvalidateRect(s.banner,nullptr,FALSE);
 // The worker owns the visit until join. Save before reading events, even if the window is closing.
 s.worker=std::thread([w,&s,read=collect]{std::vector<Drive> found;std::wstring error;s.incomingHistory={};if(!s.pe)try{s.visit.start();}catch(...){}
 try{found=read();}catch(const std::exception&e){error.assign(e.what(),e.what()+strlen(e.what()));}catch(...){}try{s.visit.update(found,s.pe);}catch(...){for(auto& d:found)drive_health_history::status(d,drive_health_history::unavailable);}
 if(historyReader)try{s.incomingHistory=historyReader();}catch(...){s.incomingHistory.partial=true;}s.incoming=std::move(found);s.incomingError=std::move(error);PostMessageW(w,ResultMessage,0,0);});}
using ui::ring;
// Card: the life-left ring, then name and verdict pill, bus/size/serial/mounts, six figures each in its own tone, and the
// reason in one plain sentence.
inline std::wstring powerHours(HDC dc,const std::wstring& hours,unsigned long long days,int available){
 const auto value=hours+L"  ("+std::to_wstring(days)+L" days)";
 SIZE size{};
 return GetTextExtentPoint32W(dc,value.c_str(),int(value.size()),&size)&&size.cx<=available?value:hours;
}
inline void drawCard(DRAWITEMSTRUCT*p,const Drive&d,bool full){ui::buffered(p,[&](DRAWITEMSTRUCT*q){HDC dc=q->hDC;const RECT r=q->rcItem;HBRUSH g=CreateSolidBrush(ui::highContrast?GetSysColor(COLOR_WINDOW):ui::ground);FillRect(dc,&r,g);DeleteObject(g);
 ui::roundRect(dc,r,ui::d(8),ui::white,ui::hairline());SetBkMode(dc,TRANSPARENT);const int level=d.health.level,size=ui::d(level<0?84:96),pad=ui::d(16),left=r.left+pad+size+ui::d(22);
 {COLORREF tint,strong;ui::tone(level<0?0:level+1,tint,strong);const RECT box{r.left+pad,r.top+ui::d(16),r.left+pad+size,r.top+ui::d(16)+size};
  const double life=d.health.used>=0?std::max(0,100-d.health.used)/100.0:level>=0?1.0:0.0;
  ring(dc,box,life,ui::highContrast?GetSysColor(COLOR_WINDOWTEXT):ui::tintFill(),ui::highContrast?GetSysColor(COLOR_HIGHLIGHT):strong,float(ui::d(9)));
  const std::wstring big=level<0?L"?":d.health.used>=0?std::to_wstring(std::max(0,100-d.health.used))+L"%":drive_health::word(level),caption=level<0?(drive_health::hasFigures(d.health)?L"partial":L"no data"):d.health.used>=0?L"life left":L"";
  RECT a=box,b2=box;a.bottom=box.top+(box.bottom-box.top)/2+ui::d(caption.empty()?9:6);a.top=a.bottom-ui::d(26);b2.top=a.bottom;b2.bottom=b2.top+ui::d(18);
  auto was=SelectObject(dc,ui::section);SetTextColor(dc,level<0?ui::muted:ui::ink);DrawTextW(dc,big.c_str(),-1,&a,DT_CENTER|DT_BOTTOM|DT_SINGLELINE|DT_NOPREFIX);
  SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);DrawTextW(dc,caption.c_str(),-1,&b2,DT_CENTER|DT_TOP|DT_SINGLELINE|DT_NOPREFIX);SelectObject(dc,was);}
 RECT row{left,r.top+ui::d(14),r.right-pad,r.top+ui::d(40)};const RECT pill=ui::chip(dc,row,drive_health::word(level),level<0?0:level+1);row.right=pill.left-ui::d(12);
 auto old=SelectObject(dc,ui::section);SetTextColor(dc,ui::ink);const std::wstring title=d.model.empty()?d.name:d.name+L"  "+d.model;DrawTextW(dc,title.c_str(),-1,&row,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
 const std::wstring detail=d.bus+L"  ·  "+d.size+(d.serial.empty()?L"":L"  ·  Serial "+(full?d.serial:report_privacy::maskedSerial(d.serial)))+(d.mounts.empty()?L"":L"  ·  "+d.mounts);RECT second{left,r.top+ui::d(42),r.right-pad,r.top+ui::d(62)};
 SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);DrawTextW(dc,detail.c_str(),-1,&second,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
 const auto figures=drive_health::hasFigures(d.health)?drive_health::stats(d,true):std::vector<drive_health::Stat>{};const int inner=r.right-pad-left,columns=3,cell=inner/columns,tileH=ui::d(64);
 // A tile per figure: an icon in the figure's tone, the value, its name; temperature adds a gauge, hours add days.
 const auto glyphFor=[](const std::wstring& l){return l==L"Temperature"?wchar_t(0xE9CA):l==L"Power-on hours"?wchar_t(0xE823):l==L"Wear"?wchar_t(0xE9D9):l==L"Spare / threshold"?wchar_t(0xE74E):l==L"Critical warning"||l==L"Pending"?wchar_t(0xE7BA):wchar_t(0xE783);};
 for(size_t i=0;i<figures.size();++i){const int c=int(i)%columns,line=int(i)/columns;const RECT f{left+c*cell,r.top+ui::d(70)+line*(tileH+ui::d(8)),left+(c+1)*cell-ui::d(8),r.top+ui::d(70)+line*(tileH+ui::d(8))+tileH};
  const auto& s=figures[i];COLORREF tint,strong;ui::tone(s.level<0?0:s.level+1,tint,strong);if(s.level<0)strong=ui::muted;
  ui::roundRect(dc,f,ui::d(8),ui::highContrast?GetSysColor(COLOR_WINDOW):ui::tintSoft(),ui::hairline());
  RECT icon{f.left+ui::d(8),f.top+ui::d(8),f.left+ui::d(36),f.top+ui::d(36)};ui::roundRect(dc,icon,ui::d(6),ui::highContrast?GetSysColor(COLOR_WINDOW):tint,CLR_NONE);ui::glyph(dc,icon,glyphFor(s.label),strong,15);
  RECT v{icon.right+ui::d(10),f.top+ui::d(6),f.right-ui::d(8),f.top+ui::d(28)},n{v.left,v.bottom,v.right,v.bottom+ui::d(18)};
  SelectObject(dc,ui::strong);
  const auto value=s.label==std::wstring(L"Power-on hours")&&d.health.hours>=48?
   powerHours(dc,s.value,d.health.hours/24,v.right-v.left):s.value;
  SetTextColor(dc,s.level<0?ui::muted:s.level==0?ui::ink:strong);DrawTextW(dc,value.c_str(),-1,&v,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
  SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);DrawTextW(dc,cell<ui::d(165)&&!wcscmp(s.label,L"Spare / threshold")?L"Spare / limit":s.label,-1,&n,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
  if(s.label==std::wstring(L"Temperature")&&d.health.celsius>0){ // gauge 20-80 C: green, amber from 50, red from the hot limit
   RECT gauge{v.left,f.bottom-ui::d(12),f.right-ui::d(10),f.bottom-ui::d(7)};const int w=gauge.right-gauge.left;const auto at=[&](int c){return gauge.left+MulDiv(w,(std::clamp)(c,20,80)-20,60);};
   COLORREF okT,okS,warnT,warnS,badT,badS;ui::tone(1,okT,okS);ui::tone(2,warnT,warnS);ui::tone(3,badT,badS);
   ui::roundRect(dc,RECT{gauge.left,gauge.top,at(50),gauge.bottom},ui::d(2),okS,CLR_NONE);ui::roundRect(dc,RECT{at(50),gauge.top,at(drive_health::HotCelsius),gauge.bottom},ui::d(2),warnS,CLR_NONE);ui::roundRect(dc,RECT{at(drive_health::HotCelsius),gauge.top,gauge.right,gauge.bottom},ui::d(2),badS,CLR_NONE);
   const int x=at(d.health.celsius);ui::roundRect(dc,RECT{x-ui::d(2),gauge.top-ui::d(4),x+ui::d(2),gauge.bottom+ui::d(4)},ui::d(2),ui::ink,CLR_NONE);}}
 RECT why{left,r.top+ui::d(figures.empty()?70:78)+int((figures.size()+columns-1)/columns)*(tileH+ui::d(8)),r.right-pad,r.top+ui::d(bodyHeight(d)-6)};SelectObject(dc,ui::body);SetTextColor(dc,ui::ink);
 DrawTextW(dc,d.health.reason.c_str(),-1,&why,DT_LEFT|DT_WORDBREAK|DT_END_ELLIPSIS|DT_NOPREFIX|DT_EDITCONTROL);
 if(!d.since.empty()){
  RECT line{r.left+pad,r.top+ui::d(bodyHeight(d)),r.right-pad,r.top+ui::d(bodyHeight(d)+22)};
  auto draw=[&](const std::wstring& value,bool strong){
   if(value.empty())return;
   SelectObject(dc,strong?ui::strong:ui::body);
   DrawTextW(dc,value.c_str(),-1,&line,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
   OffsetRect(&line,0,ui::d(22));
  };
  draw(d.since,true);draw(d.changes,d.newErrors>0);
  draw(d.trend,false);draw(d.notice,false);
 }
 SelectObject(dc,old);});}
inline void flashCaption(HWND w,HWND b,const wchar_t*text){SetWindowTextW(b,text);InvalidateRect(b,nullptr,FALSE);SetTimer(w,CaptionTimer,2000,nullptr);}
inline void save(HWND w,State&s){SYSTEMTIME t{};GetLocalTime(&t);wchar_t path[32768]{};wcscpy_s(path,reportFilename(t).c_str());
 OPENFILENAMEW o{sizeof(o)};o.hwndOwner=w;o.lpstrFile=path;o.nMaxFile=32768;o.lpstrFilter=L"Text report (*.txt)\0*.txt\0\0";o.lpstrDefExt=L"txt";o.Flags=OFN_EXPLORER|OFN_PATHMUSTEXIST|OFN_OVERWRITEPROMPT|OFN_NOCHANGEDIR;if(!GetSaveFileNameW(&o))return;
 if(atomic_text_save::save(path,report(s)))flashCaption(w,s.save,L"Saved");else{const std::wstring why=L"Windows error "+std::to_wstring(GetLastError())+L". Choose another folder or drive.";ui::notify(w,L"Drive Health",L"The report could not be saved.",why.c_str(),TD_ERROR_ICON);}}
inline LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){auto s=state(w);
 if(m==WM_NCCREATE){s=static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams);SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(s));}
 if(LRESULT painted=0;ui::paintSurface(w,m,painted))return painted;
 switch(m){
 case WM_CREATE:ui::init(w);ui::surface(w);ui::brand(w,124); /* its own icon, not WayDisk's */s->admin=elevated();s->heading=ui::canvasText(w,L"Drive Health",1,ui::title);s->subtitle=ui::canvasText(w,s->pe?L"Drive settings stay unchanged. History is not saved in Waymark PE.":L"Drive settings stay unchanged. Health readings are saved locally on this PC.",2);ui::secondary(s->subtitle);
  s->save=ui::button(w,L"Save report...",SaveId);s->copy=ui::button(w,L"Copy report",CopyId);s->refresh=ui::button(w,L"Refresh",RefreshId,true);s->fullSerial=CreateWindowW(L"BUTTON",L"Show full serials on screen only",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)FullSerialId,nullptr,nullptr);
  s->historyTitle=ui::canvasText(w,L"Drives seen on this PC    /    Last 7 days",106,ui::section);
  if(!s->pe)s->clear=ui::button(w,L"Clear history...",ClearId);
  ui::toggle(s->fullSerial);
  SendMessageW(s->fullSerial,WM_SETFONT,WPARAM(ui::body),FALSE);
  s->banner=CreateWindowW(L"STATIC",s->bannerText.c_str(),WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)BannerId,nullptr,nullptr);
  show(w,*s);refresh(w,*s);return 0;
 case WM_SIZE:if(s&&s->banner)layout(w,*s);return 0;
 case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(b)->ptMinTrackSize={ui::d(680),ui::d(440)};return 0;
 case WM_DPICHANGED:ui::changeDpi(w,a,b);layout(w,*s);return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(a,b))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:ui::changeDpi(w,MAKELONG(ui::dpi,ui::dpi),0);layout(w,*s);return 0;
 case WM_VSCROLL:{SCROLLINFO si{sizeof(si),SIF_ALL};GetScrollInfo(w,SB_VERT,&si);int next=s->scroll;switch(LOWORD(a)){case SB_LINEUP:next-=28;break;case SB_LINEDOWN:next+=28;break;case SB_PAGEUP:next-=int(si.nPage);break;case SB_PAGEDOWN:next+=int(si.nPage);break;case SB_THUMBTRACK:next=si.nTrackPos;break;case SB_TOP:next=0;break;case SB_BOTTOM:next=s->content;break;}KillTimer(w,GlideTimer);s->gliding=false;scrollTo(w,*s,next);return 0;}
 case WM_MOUSEWHEEL:{UINT lines=3;SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);s->glide=std::clamp((s->gliding?s->glide:s->scroll)-s->wheel.distance(GET_WHEEL_DELTA_WPARAM(a),lines,s->view),0,std::max(0,s->content-s->view));
  if(GET_WHEEL_DELTA_WPARAM(a)%WHEEL_DELTA==0&&ui::glideOn()){s->gliding=true;SetTimer(w,GlideTimer,15,nullptr);}else scrollTo(w,*s,s->glide);return 0;}
 case WM_DEVICECHANGE:if(a==DBT_DEVICEARRIVAL||a==DBT_DEVICEREMOVECOMPLETE)SetTimer(w,HotplugTimer,1500,nullptr);return TRUE;
 case WM_TIMER:if(a==HotplugTimer){if(s->confirming||s->worker.joinable())return 0; /* a read is running: the timer fires again, so a drive plugged in mid-scan is still picked up */KillTimer(w,HotplugTimer);SendMessageW(w,WM_COMMAND,MAKEWPARAM(RefreshId,BN_CLICKED),0);return 0;}if(a==ExitTimer)ExitProcess(0); // read-only tool: a bridge that never answers must not leave a hidden process behind
  if(a==GlideTimer){const int before=s->scroll;scrollTo(w,*s,ui::glideStep(s->scroll,s->glide));if(s->scroll==s->glide||s->scroll==before){KillTimer(w,GlideTimer);s->gliding=false;}return 0;}
  if(a==CaptionTimer){KillTimer(w,CaptionTimer);SetWindowTextW(s->save,L"Save report...");SetWindowTextW(s->copy,L"Copy report");InvalidateRect(s->save,nullptr,FALSE);InvalidateRect(s->copy,nullptr,FALSE);return 0;}break;
 case ResultMessage:if(s->worker.joinable())s->worker.join();if(s->closing){DestroyWindow(w);return 0;}s->history=std::move(s->incomingHistory);s->drives=std::move(s->incoming);s->error=std::move(s->incomingError);s->read=true;saveFindings(s->drives);show(w,*s);selectVolume(w,*s);EnableWindow(s->refresh,TRUE);if(s->clear)EnableWindow(s->clear,TRUE);if(!GetFocus()||GetFocus()==w)SetFocus(s->refresh);return 0;
 case WM_COMMAND:if(HIWORD(a)!=BN_CLICKED)break;if(LOWORD(a)==FullSerialId){for(size_t i=0;i<s->cards.size();++i){
   SetWindowTextW(s->cards[i],drive_health::driveBlock(s->drives[i],SendMessageW(s->fullSerial,BM_GETCHECK,0,0)!=BST_CHECKED).c_str());
   InvalidateRect(s->cards[i],nullptr,FALSE);
  }return 0;}if(LOWORD(a)==RefreshId){refresh(w,*s);return 0;}if(!s->read)break;
  if(LOWORD(a)==ClearId&&!s->pe&&!s->worker.joinable()&&!s->confirming){
   s->confirming=true;
   const int answer=ui::ask(w,L"Drive Health",L"Clear saved drive health readings?",
    L"This removes local health readings for all drives. Existing job reports and Windows events are kept. New readings will be saved on refresh.",L"",{IDYES,L"Clear history"},L"Cancel");
   if(answer==IDYES){
    if(waymark_local::clearHealth()){
     s->visit={};
     for(auto& d:s->drives)drive_health_history::status(d,L"History cleared. Refresh to save a new reading.");
     show(w,*s);
    }else ui::notify(w,L"Drive Health",L"Could not clear health history.",L"Close other Drive Health windows and try again.",TD_ERROR_ICON);
   }
   s->confirming=false;return 0;
  }
  if(LOWORD(a)==CopyId){if(copyText(w,report(*s)))flashCaption(w,s->copy,L"Copied");else ui::notify(w,L"Drive Health",L"Could not open the clipboard.",L"Another program is using it. Try again.");return 0;}
  if(LOWORD(a)==SaveId){save(w,*s);return 0;}break;
 case WM_NOTIFY:{LRESULT result=0;if(ui::customDraw(b,result))return result;break;}
 case WM_CTLCOLORSTATIC:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
 case WM_DRAWITEM:{auto p=reinterpret_cast<DRAWITEMSTRUCT*>(b);if(p->CtlID==BannerId){ui::buffered(p,[&](DRAWITEMSTRUCT*q){ui::banner(q->hDC,q->rcItem,s->bannerLevel,s->bannerText,ui::highContrast?GetSysColor(COLOR_WINDOW):ui::ground);});return TRUE;}
  if(p->CtlID==105){
   ui::buffered(p,[](DRAWITEMSTRUCT* q){
    auto dc=q->hDC;RECT r=q->rcItem;
    auto background=CreateSolidBrush(ui::highContrast?GetSysColor(COLOR_WINDOW):ui::ground);
    FillRect(dc,&r,background);DeleteObject(background);
    ui::roundRect(dc,r,ui::d(8),ui::white,ui::hairline());
    std::wstring value(size_t(GetWindowTextLengthW(q->hwndItem))+1,0);
    GetWindowTextW(q->hwndItem,value.data(),int(value.size()));
    auto split=value.find(L'\n');
    if(split==value.npos)return;
    r.left+=ui::d(14);r.right-=ui::d(14);r.top+=ui::d(9);
    auto old=SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);SetBkMode(dc,TRANSPARENT);
    DrawTextW(dc,value.c_str(),int(split),&r,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    r.top+=ui::d(24);SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);
    DrawTextW(dc,value.c_str()+split+1,-1,&r,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    SelectObject(dc,old);
   });return TRUE;
  }
  if(p->CtlType==ODT_STATIC&&p->CtlID>=CardId&&p->CtlID-CardId<s->drives.size()){drawCard(p,s->drives[p->CtlID-CardId],SendMessageW(s->fullSerial,BM_GETCHECK,0,0)==BST_CHECKED);return TRUE;}if(ui::drawButton(b))return TRUE;break;}
 case WM_CLOSE:if(s->worker.joinable()){s->closing=true;ShowWindow(w,SW_HIDE);SetTimer(w,ExitTimer,10000,nullptr);return 0;}break; // closes when the read in progress finishes, or exits after 10 s
 case WM_DESTROY:KillTimer(w,ExitTimer);KillTimer(w,GlideTimer);KillTimer(w,CaptionTimer);if(s->worker.joinable())s->worker.join();ui::cleanup();PostQuitMessage(0);return 0;
 }
 return DefWindowProcW(w,m,a,b);}
// Page keys scroll the cards, which are not focusable; the arrows only when no button has the focus (they move between buttons otherwise).
inline bool key(HWND w,WPARAM vk){const bool arrows=!GetFocus()||GetFocus()==w;const int code=vk==VK_PRIOR?SB_PAGEUP:vk==VK_NEXT?SB_PAGEDOWN:vk==VK_HOME?SB_TOP:vk==VK_END?SB_BOTTOM:arrows&&vk==VK_UP?SB_LINEUP:arrows&&vk==VK_DOWN?SB_LINEDOWN:-1;if(code<0)return false;SendMessageW(w,WM_VSCROLL,code,0);return true;}
inline HWND create(HINSTANCE instance,State&s){WNDCLASSW c{};c.hInstance=instance;c.lpfnWndProc=proc;c.lpszClassName=L"Waymark.DriveHealth";c.hCursor=LoadCursorW(nullptr,IDC_ARROW);if(!RegisterClassW(&c)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return nullptr;
 HWND w=CreateWindowExW(WS_EX_COMPOSITED,c.lpszClassName,L"Waymark - Drive Health",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN|WS_VSCROLL,CW_USEDEFAULT,CW_USEDEFAULT,900,720,nullptr,nullptr,instance,&s);if(w)ui::initialSize(w,900,720);return w;}
inline int run(HINSTANCE instance,int show,unsigned volume=0){
 if(!historyReader)historyReader=[]{
  std::wstring root;
  if(!drive_history::source(root)){drive_history::History h;h.noTarget=true;return h;}
  return drive_history::read(root);
 };
 if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE)))return 1;struct Apartment {~Apartment(){CoUninitialize();}} apartment; // Save dialog
 INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);State s;s.routeVolume=volume;HWND w=create(instance,s);if(!w)return 1;ShowWindow(w,show);
 MSG m{};while(GetMessageW(&m,nullptr,0,0)>0){if(m.message==WM_KEYDOWN&&m.wParam==VK_F5){SendMessageW(w,WM_COMMAND,MAKEWPARAM(RefreshId,BN_CLICKED),0);continue;}if(m.message==WM_KEYDOWN&&key(w,m.wParam))continue;if(!IsDialogMessageW(w,&m)){TranslateMessage(&m);DispatchMessageW(&m);}}return int(m.wParam);}
}
