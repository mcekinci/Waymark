#pragma once
#include "tool_links.hpp"
#include <iterator>
// The WayLog page: recent Windows errors and warnings, grouped, read only, in two tabs (System events, App events).
// The Job window owns layout and tab switching; this file owns the controls, the background read and the list.
#include "native_ui.hpp"
#include "grouped_list.hpp"
#include "windows_events.hpp"
#include "report_privacy.hpp"
#include "job_findings.hpp"
#include <functional>
#include <future>
#include <memory>
#include <thread>

namespace job_events {
enum : int {SystemTab=489,AppTab=490,List=700,Detail,Refresh,Copy,Save,Banner,SaveTab,FindingsList,FindingAction,DetailAction,DetailTitle,DetailChips,MeaningTitle,Meaning,AdviceTitle,Advice,MessageTitle,FindingsTitle,SearchOnline};
inline constexpr int days=7,cardWidth=270,cardHeight=62; // finding cards, in DIPs
inline HWND tabs[2],list,detail,banner,buttons[4],findingsTitle,findingsList,findingAction;
inline HWND detailTitle,detailChips,meaningTitle,detailMeaning,adviceTitle,detailAdvice,messageTitle,detailAction,searchButton;
inline bool app=false,page=false;
// The detail pane's shape: "What it means" and "What to try" only when the knowledge base explains the selection, and one action row.
// The Job window lays the pane out from these and is asked again (relayout) when they change.
inline bool explained=false,actionRow=false;
inline std::function<void()> relayout;
inline int bannerTone=0;inline std::wstring bannerText,summaryText;
inline std::vector<win_events::Event> events;
inline std::vector<win_events::Finding> findings;
inline std::vector<win_events::Row> rows;
inline constexpr auto wholeRow=std::size_t(-1);
struct VisibleRow {std::size_t group,event;};
inline std::vector<VisibleRow> shown;
inline std::vector<bool> expanded,timelineMembers,highlighted;
inline std::size_t activeTimeline=wholeRow;
inline bool filling=false;
inline const win_events::Finding* timelineSelection(){
 return activeTimeline<findings.size()?&findings[activeTimeline]:nullptr;
}
inline void clearTimeline(){activeTimeline=wholeRow;highlighted.clear();}
inline bool isHighlighted(std::size_t i){return i<highlighted.size()&&highlighted[i];}
inline std::function<bool(const std::wstring&)> clipboard;
inline std::future<std::vector<win_events::Event>> work; // from a promise, so destroying it never blocks
inline bool busy=false,loaded=false,failed=false,truncated=false;
inline constexpr int repeatingGroup=win_events::GroupCount;
inline bool groupClosed[win_events::GroupCount]{},present[win_events::GroupCount]{};
inline bool repeatingClosed[2]{true,true},repeatingPresent=false,filledApp=false;
// Tests supply events here; production reads the Windows logs (set by enableProduction).
inline std::function<bool(std::vector<win_events::Event>&)> reader;
inline void setBanner(const std::wstring& s){bannerText=s;if(banner)InvalidateRect(banner,nullptr,FALSE);}
inline const wchar_t* actionLabel(win_events::Action action){
 switch(action){
 case win_events::Action::DriveHealth:return L"Open Drive Health";
 case win_events::Action::Recovery:return L"Open Windows Recovery";
 case win_events::Action::BlueScreens:return L"Open WayBSOD";
 case win_events::Action::Fix:return L"Open WayFix";
 case win_events::Action::Diagnostics:return L"Open WDIAG";
 case win_events::Action::Network:return L"Open WayNet";
 default:return L"";
 }
}
inline win_events::Action actionForFinding(){
 const auto at=SendMessageW(findingsList,LB_GETCURSEL,0,0);
 return at>=0&&std::size_t(at)<findings.size()?findings[std::size_t(at)].action:win_events::Action::None;
}
inline void actionButton(HWND button,win_events::Action action){
 SetWindowTextW(button,actionLabel(action));ShowWindow(button,page&&action!=win_events::Action::None?SW_SHOWNA:SW_HIDE);
}
inline void syncFindings(){
 SendMessageW(findingsList,LB_RESETCONTENT,0,0);
 if(findings.empty())return;
 for(const auto& finding:findings){
  const auto line=win_events::findingText(finding);
  SendMessageW(findingsList,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(line.c_str()));
 }
 const auto action=std::find_if(findings.begin(),findings.end(),[](const auto& f){return f.action!=win_events::Action::None;});
 const auto position=action==findings.end()?0:WPARAM(action-findings.begin());
 SendMessageW(findingsList,LB_SETCURSEL,position,0);
 SendMessageW(findingsList,LB_SETTOPINDEX,position,0);
}
// Card colour: a timeline finding takes its worst event; the others their tool (crashes, drives and hardware are problems).
inline int findingTone(const win_events::Finding& f){
 if(!f.members.empty()){int worst=4;for(auto i:f.members)if(i<events.size())worst=std::min(worst,events[i].level);return win_events::tone(worst);}
 using A=win_events::Action;
 return f.action==A::BlueScreens||f.action==A::DriveHealth||f.action==A::Recovery||f.action==A::Diagnostics?3:2;
}
// The findings board: each actionable finding (a warning or problem colour, or a tool to try), saved once per
// pattern and first entry. Event messages stay out: only the label, counts, dates and the plain meaning are kept.
inline bool saved(const win_events::Finding& f){return findingTone(f)>=2||f.action!=win_events::Action::None;}
inline std::wstring findingKey(const win_events::Finding& f){return f.label+L"|"+std::to_wstring(f.first);}
inline void saveFindings(){
 for(const auto& f:findings){
  if(!saved(f))continue;
  const int tone=findingTone(f);
  job_findings::record(L"WayLog",L"event-pattern",job_findings::severityOf(tone>=3?2:tone==2?1:0),std::to_wstring(f.times)+(f.times==1?L" entry":L" entries"),
                       win_events::findingText(f)+(f.meaning.empty()?L"":L". "+f.meaning),findingKey(f));
 }
}
// The saved finding behind the selected timeline row, so the tool it opens can link back to it ("" when none).
inline std::wstring selectedFindingId(){
 const auto* f=timelineSelection();
 if(!f||!saved(*f))return {};
 return job_findings::keyId(job_findings::currentJob()+L"|WayLog|event-pattern|"+findingKey(*f));
}
// "12 entries · 2026-12-04 to 2026-12-06"
inline std::wstring findingFacts(const win_events::Finding& f){
 auto first=f.first,last=f.last;
 if(!f.members.empty()){first=last=0;for(auto i:f.members)if(i<events.size()){const auto t=events[i].time;if(!first||t<first)first=t;last=std::max(last,t);}}
 const auto start=first?win_events::timeText(first).substr(0,10):std::wstring(),end=last?win_events::timeText(last).substr(0,10):std::wstring();
 return win_events::entryCount(f.times)+(start.empty()?L"":L" \x00B7 "+start+(end==start||end.empty()?L"":L" to "+end));
}
// Microsoft Learn search for an event the knowledge base does not explain: only the source and event ID leave the PC.
inline std::wstring searchUrl(const win_events::Event& e){
 const auto terms=e.provider+L" event "+std::to_wstring(e.id);
 std::wstring url=L"https://learn.microsoft.com/en-us/search/?terms=";
 for(const wchar_t c:terms){
  if((c<128&&iswalnum(c))||c==L'-'||c==L'.'||c==L'_')url+=c;
  else if(c<128){wchar_t hex[4];swprintf_s(hex,L"%%%02X",unsigned(c));url+=hex;}
 }
 return url;
}
inline std::vector<std::pair<std::wstring,int>> chips;
inline bool draw(LPARAM lp){
 auto p=reinterpret_cast<DRAWITEMSTRUCT*>(lp);if(!p)return false;
 if(p->hwndItem==banner){ui::buffered(p,[](DRAWITEMSTRUCT* d){ui::banner(d->hDC,d->rcItem,bannerTone,bannerText,ui::ground);});return true;}
 if(p->hwndItem==findingsList){
  // One card per finding in a horizontal row: a severity bar, the title, then the count and date range.
  ui::buffered(p,[](DRAWITEMSTRUCT* d){
   const bool selected=(d->itemState&ODS_SELECTED)!=0;
   const auto window=ui::highContrast?GetSysColor(COLOR_WINDOW):ui::white;
   auto brush=CreateSolidBrush(window);FillRect(d->hDC,&d->rcItem,brush);DeleteObject(brush);
   if(d->itemID>=findings.size())return;
   const auto& f=findings[d->itemID];
   RECT box=d->rcItem;InflateRect(&box,-ui::d(4),-ui::d(3));
   const auto fill=ui::highContrast?GetSysColor(selected?COLOR_HIGHLIGHT:COLOR_WINDOW):selected?ui::tintAccent():ui::white;
   ui::roundRect(d->hDC,box,ui::d(6),fill,ui::highContrast?GetSysColor(COLOR_WINDOWTEXT):selected?ui::accent:ui::hairline());
   COLORREF tint{},strong{};ui::tone(findingTone(f),tint,strong);
   RECT bar{box.left+ui::d(5),box.top+ui::d(8),box.left+ui::d(9),box.bottom-ui::d(8)};
   auto barBrush=CreateSolidBrush(strong);FillRect(d->hDC,&bar,barBrush);DeleteObject(barBrush);
   SetBkMode(d->hDC,TRANSPARENT);
   const auto text=ui::highContrast?GetSysColor(selected?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT):ui::ink;
   RECT r{bar.right+ui::d(9),box.top+ui::d(8),box.right-ui::d(10),box.top+ui::d(30)};
   const auto old=SelectObject(d->hDC,ui::strong);SetTextColor(d->hDC,selected&&!ui::highContrast?ui::accent:text);
   DrawTextW(d->hDC,f.label.c_str(),-1,&r,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
   r.top=r.bottom+ui::d(2);r.bottom=box.bottom-ui::d(6);
   SelectObject(d->hDC,ui::captionFont);SetTextColor(d->hDC,ui::highContrast?text:ui::muted);
   const auto facts=findingFacts(f);
   DrawTextW(d->hDC,facts.c_str(),-1,&r,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
   if((d->itemState&ODS_FOCUS)&&!(d->itemState&ODS_NOFOCUSRECT)){RECT focus=box;InflateRect(&focus,-ui::d(2),-ui::d(2));DrawFocusRect(d->hDC,&focus);}
   SelectObject(d->hDC,old);
  });
  return true;
 }
 if(p->hwndItem!=detailChips)return false;
 ui::buffered(p,[](DRAWITEMSTRUCT* d){
  FillRect(d->hDC,&d->rcItem,ui::paper);RECT r=d->rcItem;
  for(const auto& value:chips){
   const auto pill=ui::chip(d->hDC,r,value.first,value.second,true,true);
   if(pill.right<=pill.left)break;
   r.left=pill.right+ui::d(6);
  }
 });return true;
}
inline void enableProduction(){reader=[](std::vector<win_events::Event>& out){return win_events::read(out,days,1000,nullptr,false,&truncated,true);};}

inline LRESULT CALLBACK messageProc(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR){
 if(m==WM_COPY){
  DWORD first=0,last=0;SendMessageW(w,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
  if(last>first&&clipboard){
   std::wstring value(std::size_t(GetWindowTextLengthW(w))+1,L'\0');
   const auto size=GetWindowTextW(w,value.data(),int(value.size()));
   if(first<DWORD(size)){
    const std::wstring_view full(value.data(),std::size_t(size));
    const auto end=std::min(last,DWORD(size));
    const auto picked=report_privacy::redact(full.substr(first,end-first));
    const auto sanitized=report_privacy::redact(full);
    // If the selection cuts through a redacted value, copy the sanitized full message.
    clipboard(report_privacy::redact(full.substr(0,first))+picked+report_privacy::redact(full.substr(end))==sanitized?picked:sanitized);
   }
  }
  return 0;
 }
 if(m==WM_KEYDOWN&&(GetKeyState(VK_CONTROL)&0x8000)&&(a=='C'||a==VK_INSERT)){SendMessageW(w,WM_COPY,0,0);return 0;}
 if(m==WM_CHAR&&a==3)return 0;
 if(m==WM_CONTEXTMENU){
  DWORD first=0,last=0;SendMessageW(w,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
  POINT pt{short(LOWORD(b)),short(HIWORD(b))};if(b==-1){pt={0,0};ClientToScreen(w,&pt);}
  auto menu=CreatePopupMenu();if(!menu)return 0;
  AppendMenuW(menu,MF_STRING|(first==last?MF_GRAYED:0),1,L"Copy");
  AppendMenuW(menu,MF_STRING,2,L"Select all");
  const auto picked=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,pt.x,pt.y,0,w,nullptr);
  DestroyMenu(menu);
  if(picked==1)SendMessageW(w,WM_COPY,0,0);
  if(picked==2)SendMessageW(w,EM_SETSEL,0,-1);
  return 0;
 }
 if(m==WM_NCDESTROY)RemoveWindowSubclass(w,messageProc,17);
 return DefSubclassProc(w,m,a,b);
}

// One glyph per win_events::Group, in order; call again after a DPI change.
// The images are row-tall, so every row has one fixed height with room for the level pill (no clipped or overlapping rows).
inline void rowArrows(){
 const int size=ui::d(16),tall=ui::d(28);
 HIMAGELIST images=ImageList_Create(size,tall,ILC_COLOR24|ILC_MASK,3,0);if(!images)return;
 HDC screen=GetDC(nullptr),mem=CreateCompatibleDC(screen);
 HBITMAP bitmap=CreateCompatibleBitmap(screen,size,tall);
 const COLORREF transparent=RGB(255,0,255);
 const RECT box{0,0,size,tall};
 auto ground=CreateSolidBrush(transparent);
 auto pen=CreatePen(PS_SOLID,1,ui::highContrast?GetSysColor(COLOR_WINDOWTEXT):ui::muted);
 const auto oldPen=SelectObject(mem,pen);
 const int mid=size/2,midY=tall/2,half=ui::d(3);
 const POINT right[]={{mid-half,midY-half},{mid,midY},{mid-half,midY+half}};
 const POINT down[]={{mid-half,midY-half},{mid,midY},{mid+half,midY-half}};
 for(int state=0;state<3;++state){
  const auto old=SelectObject(mem,bitmap);
  FillRect(mem,&box,ground);
  if(state)Polyline(mem,state==1?right:down,3);
  SelectObject(mem,old);
  ImageList_AddMasked(images,bitmap,transparent);
 }
 SelectObject(mem,oldPen);DeleteObject(pen);DeleteObject(ground);DeleteObject(bitmap);
 DeleteDC(mem);ReleaseDC(nullptr,screen);
 if(auto previous=ListView_SetImageList(list,images,LVSIL_STATE))ImageList_Destroy(previous);
}
inline void groupIcons(){rowArrows();grouped::icons(list,{{0xE783,RGB(184,38,38)},{0xE783,RGB(184,38,38)},{0xEDA2,RGB(0,128,128)},{0xE950,RGB(96,108,122)},{0xE895,RGB(196,89,17)},{0xE774,RGB(0,103,192)},{0xE9F5,RGB(96,108,122)},{0xE71D,RGB(20,83,135)},{0xE946,RGB(96,108,122)}});}
inline void create(HWND w){tabs[0]=ui::button(w,L"System events",SystemTab);tabs[1]=ui::button(w,L"App events",AppTab);
 list=CreateWindowExW(0,WC_LISTVIEWW,L"Windows events",WS_CHILD|WS_TABSTOP|LVS_REPORT|LVS_SHOWSELALWAYS,0,0,1,1,w,(HMENU)(INT_PTR)List,nullptr,nullptr);
 ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);grouped::enable(list);groupIcons();
 const wchar_t* columns[]={L"Event",L"Level",L"Count",L"Last seen",L"Source"};for(int c=0;c<5;++c){LVCOLUMNW col{};col.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_FMT;col.fmt=c==2?LVCFMT_RIGHT:LVCFMT_LEFT;col.pszText=const_cast<wchar_t*>(columns[c]);col.cx=100;ListView_InsertColumn(list,c,&col);}ui::modern(list);ui::polishList(list);
 banner=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)Banner,nullptr,nullptr);
 findingsTitle=ui::text(w,L"Findings across both logs",FindingsTitle,ui::strong);
 findingsList=CreateWindowW(L"LISTBOX",L"Findings across both logs",WS_CHILD|WS_TABSTOP|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT|LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_MULTICOLUMN|WS_HSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)FindingsList,nullptr,nullptr);
 findingAction=ui::glyphButton(w,L"",FindingAction,0xE72A);
 buttons[0]=ui::glyphButton(w,L"Refresh",Refresh,0xE72C);
 buttons[1]=ui::glyphButton(w,L"Copy",Copy,0xE8C8);
 buttons[2]=ui::glyphButton(w,L"Save selected",Save,0xE74E);
 buttons[3]=ui::glyphButton(w,L"Save all in tab",SaveTab,0xE78C);
 detailTitle=ui::text(w,L"",DetailTitle,ui::section,SS_ENDELLIPSIS);
 detailChips=ui::text(w,L"",DetailChips,nullptr,SS_OWNERDRAW);
 meaningTitle=ui::text(w,L"What it means",MeaningTitle,ui::strong);
 detailMeaning=ui::text(w,L"",Meaning,ui::captionFont);
 adviceTitle=ui::text(w,L"What to try",AdviceTitle,ui::strong);
 detailAdvice=ui::text(w,L"",Advice,ui::captionFont);
 detailAction=ui::glyphButton(w,L"",DetailAction,0xE72A);
 searchButton=ui::glyphButton(w,L"Search this event online",SearchOnline,0xE721);
 messageTitle=ui::text(w,L"Windows message",MessageTitle,ui::strong);
 detail=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)Detail,nullptr,nullptr);
 ui::autoScroll(detail);SetWindowSubclass(detail,messageProc,17,0);
}
inline void fonts(){
 for(HWND c:{tabs[0],tabs[1],list,detail,findingsList})SendMessageW(c,WM_SETFONT,WPARAM(ui::body),TRUE);
 for(HWND c:{findingsTitle,meaningTitle,adviceTitle,messageTitle})SendMessageW(c,WM_SETFONT,WPARAM(ui::strong),TRUE);
 for(HWND c:{detailMeaning,detailAdvice})SendMessageW(c,WM_SETFONT,WPARAM(ui::captionFont),TRUE);
 SendMessageW(detailTitle,WM_SETFONT,WPARAM(ui::section),TRUE);
 SendMessageW(findingsList,LB_SETITEMHEIGHT,0,ui::d(cardHeight));
 SendMessageW(findingsList,LB_SETCOLUMNWIDTH,WPARAM(ui::d(cardWidth)),0);
}
inline const VisibleRow* currentRow(){
 const auto at=ListView_GetNextItem(list,-1,LVNI_SELECTED);
 return at>=0&&std::size_t(at)<shown.size()?&shown[std::size_t(at)]:nullptr;
}
inline const win_events::Event& eventFor(const VisibleRow& row){
 return events[row.event==wholeRow?rows[row.group].newest:row.event];
}
inline const win_events::Event* selected(){const auto* row=currentRow();return row?&eventFor(*row):nullptr;}
inline std::uint64_t programFilter=0;
inline std::wstring programName(const win_events::Event& e){
 if(!e.appName.empty())return e.appName;
 const std::wstring prefix=L"Faulting application name: ";
 if(e.message.compare(0,prefix.size(),prefix)!=0)return {};
 return e.message.substr(prefix.size(),e.message.find(L',',prefix.size())-prefix.size());
}
// A selected finding offers its tool in the detail card too, next to the advice that names it.
inline win_events::Action actionForSelection(){
 if(const auto* f=timelineSelection())return f->action;
 const auto* e=selected();return e?win_events::help(*e).action:win_events::Action::None;
}
// The event a tool opens on: a finding's first event, else the selected one.
inline const win_events::Event* actionEvent(){
 if(const auto* f=timelineSelection();f&&!f->members.empty())return &events[f->members.front()];
 return selected();
}
// The plain meaning of a Windows Update failure code ("0x80070070" or "2147942512"), or nullptr.
inline const wchar_t* updateCodeMeaning(const win_events::Event& e){
 auto code=e.updateCode.empty()?win_events::updateFailure(e.message).code:e.updateCode;
 if(code.empty())return nullptr;
 wchar_t* end=nullptr;
 const auto value=code.rfind(L"0x",0)==0||code.rfind(L"0X",0)==0?std::wcstoul(code.c_str()+2,&end,16):std::wcstoul(code.c_str(),&end,10);
 return end&&*end==0?knowledge::updateError(std::uint32_t(value)):nullptr;
}
// One event the knowledge base does not explain: offer the online search instead of generic advice.
inline bool searchable(){return !timelineSelection()&&selected()&&!explained;}
inline void detailVisibility(){
 for(HWND c:{meaningTitle,detailMeaning,adviceTitle,detailAdvice})ShowWindow(c,page&&explained?SW_SHOWNA:SW_HIDE);
 ShowWindow(searchButton,page&&searchable()?SW_SHOWNA:SW_HIDE);
 actionButton(detailAction,actionForSelection());
}
inline void show(bool on){
 page=on;
 for(HWND c:{tabs[0],tabs[1],list,detail,banner,buttons[0],buttons[1],buttons[2],buttons[3],detailTitle,detailChips,
             messageTitle})ShowWindow(c,on?SW_SHOWNA:SW_HIDE);
 for(HWND c:{findingsTitle,findingsList})ShowWindow(c,on&&!findings.empty()?SW_SHOWNA:SW_HIDE);
 actionButton(findingAction,actionForFinding());detailVisibility();
}
// Opens the search in the technician's browser: through Explorer when elevated, so the browser never runs as administrator.
inline void openSearch(HWND w){
 const auto* e=selected();if(!e)return;
 const auto url=searchUrl(*e),quoted=L"\""+url+L"\"";
 const bool admin=ui::elevated();
 ShellExecuteW(w,L"open",admin?L"explorer.exe":url.c_str(),admin?quoted.c_str():nullptr,nullptr,SW_SHOWNORMAL);
}
// Plain text of one event, for Copy and Save events.
using win_events::entryCount;
inline std::int64_t currentTime(){
 FILETIME now{};GetSystemTimeAsFileTime(&now);
 return std::int64_t((std::uint64_t(now.dwHighDateTime)<<32)|now.dwLowDateTime);
}
inline int displayGroup(const VisibleRow& row){
 return rows[row.group].folded?repeatingGroup:win_events::classify(eventFor(row));
}
inline std::wstring text(const win_events::Event& e){const auto hint=win_events::hint(e);
 // The message first, then its facts on labelled lines, then what it usually means under its own heading (also the copied text).
 return e.message+L"\r\n\r\n"+win_events::levelName(e.level)+L"  \x00B7  "+e.provider+L"  \x00B7  event "+std::to_wstring(e.id)+L"  \x00B7  "+e.log+L" log\r\nLast seen "+win_events::timeText(e.time)+(e.times>1?L"  ("+entryCount(e.times)+L" in the last 7 days)":L"")+(hint.empty()?L"":L"\r\n\r\nWhat this usually means\r\n"+hint);}
inline void showSelection(){
 const auto* row=currentRow();
 const auto* e=row?&eventFor(*row):nullptr;
 const auto* finding=timelineSelection();
 const bool wasExplained=explained,hadActionRow=actionRow;
 explained=finding||(e&&*win_events::help(*e).meaning);
 chips.clear();
 if(finding){
  chips={{entryCount(finding->times),0}};
  SetWindowTextW(detailTitle,finding->label.c_str());
  SetWindowTextW(detailMeaning,finding->meaning.c_str());
  SetWindowTextW(detailAdvice,finding->advice.c_str());
  SetWindowTextW(messageTitle,L"Timeline");
  constexpr std::size_t visibleLines=8;
  std::wstring message;
  for(std::size_t i=0;i<std::min(visibleLines,finding->lines.size());++i)
   message+=finding->lines[i]+L"\r\n";
  if(finding->lines.size()>visibleLines)
   message+=L"and "+std::to_wstring(finding->lines.size()-visibleLines)+L" more";
  SetWindowTextW(detail,message.c_str());
 }else if(e){
  const auto& group=rows[row->group];
  const bool whole=row->event==wholeRow;
  const auto count=whole?group.times:e->times;
  const auto help=win_events::help(*e);
  auto provider=e->provider;
  if(provider.rfind(L"Microsoft-Windows-",0)==0)provider.erase(0,18);
  chips={{win_events::levelName(e->level),win_events::tone(e->level)},{provider,0},
         {L"ID "+std::to_wstring(e->id),0},{entryCount(count),0}};
  const auto summary=whole?win_events::summarizeRow(group,events):win_events::RowSummary{win_events::title(*e),{},false};
  if(whole&&group.repeatEvery)chips.insert(chips.begin(),{win_events::repeatCadence(group,events,currentTime()),0});
  SetWindowTextW(detailTitle,summary.title.c_str());
  std::wstring meaning=help.meaning;
  if(*help.meaning)if(const auto* code=updateCodeMeaning(*e))meaning+=std::wstring(L" This time ")+code+L".";
  SetWindowTextW(detailMeaning,meaning.c_str());SetWindowTextW(detailAdvice,help.advice);
  SetWindowTextW(messageTitle,summary.mixed?L"Group details":L"Windows message");
  auto message=summary.mixed?(summary.items.empty()?L"Expand the group to read the individual Windows messages.":summary.items):e->message;
  if(whole&&group.repeatEvery&&summary.mixed)message=summary.items.empty()?e->message:summary.items+L"\r\n\r\n"+e->message;
  SetWindowTextW(detail,message.c_str());
 }else{
  SetWindowTextW(detailTitle,L"Select an event");
  SetWindowTextW(messageTitle,L"Windows message");
  for(HWND c:{detailMeaning,detailAdvice,detail})SetWindowTextW(c,L"");
 }
 std::wstring facts;for(const auto& chip:chips){if(!facts.empty())facts+=L", ";facts+=chip.first;}
 SetWindowTextW(detailChips,facts.c_str());InvalidateRect(detailChips,nullptr,FALSE);
 EnableWindow(buttons[1],(e||finding)&&!busy);EnableWindow(buttons[2],(e||finding)&&!busy);
 EnableWindow(buttons[3],!shown.empty()&&!busy);
 actionRow=actionForSelection()!=win_events::Action::None||searchable();
 detailVisibility();
 if((explained!=wasExplained||actionRow!=hadActionRow)&&relayout)relayout();
}
inline void selectFirst(){
 if(selected()||timelineSelection())return;
 for(std::size_t i=0;i<shown.size();++i)if(!grouped::collapsed(list,displayGroup(shown[i]))){
  ListView_SetItemState(list,int(i),LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
  ListView_EnsureVisible(list,int(i),FALSE);return;
 }
}
inline std::wstring groupHeader(int g,std::size_t count,std::size_t errors){
 std::wstring h=std::wstring(win_events::groupName(g))+L"  \x00B7  "+entryCount(count);
 if(errors)h+=L"  \x00B7  "+(errors==count&&count>1?std::wstring(L"all errors"):std::to_wstring(errors)+(errors==1?L" error":L" errors"));
 return h;
}
inline void fill(){
 std::size_t counts[win_events::GroupCount]{},errors[win_events::GroupCount]{};
 bool revealGroup[win_events::GroupCount]{};
 for(int g=0;g<win_events::GroupCount;++g){if(present[g])groupClosed[g]=grouped::collapsed(list,g);present[g]=false;}
 if(repeatingPresent)repeatingClosed[filledApp]=grouped::collapsed(list,repeatingGroup);
 repeatingPresent=false;filledApp=app;
 filling=true;SendMessageW(list,WM_SETREDRAW,FALSE,0);shown.clear();ListView_DeleteAllItems(list);ListView_RemoveAllGroups(list);
 for(const auto& row:rows){
  const auto& e=events[row.newest];const int g=win_events::classify(e);
  if(win_events::appGroup(g)!=app)continue;
  if(row.folded){repeatingPresent=true;continue;}
  revealGroup[g]=revealGroup[g]||std::any_of(row.members.begin(),row.members.end(),isHighlighted);
  counts[g]+=row.times;if(e.level<=2)errors[g]+=row.times;
 }
 const auto now=currentTime();
 for(int g=0;g<win_events::GroupCount;++g)if(counts[g]){
  present[g]=true;grouped::add(list,g,groupHeader(g,counts[g],errors[g]),groupClosed[g]&&!revealGroup[g],g);
 }
 if(repeatingPresent)grouped::add(list,repeatingGroup,L"Repeating events",repeatingClosed[app]);
 const auto insert=[&](VisibleRow row,std::wstring line,std::size_t count){
  const auto& e=eventFor(row);auto when=win_events::whenText(e.time,now),entries=std::to_wstring(count);
  const bool expandable=row.event==wholeRow&&rows[row.group].members.size()>1;
  const bool highlight=!expandable&&isHighlighted(row.event==wholeRow?rows[row.group].newest:row.event);
  LVITEMW item{};item.mask=LVIF_TEXT|LVIF_GROUPID|LVIF_STATE;item.iItem=int(shown.size());item.iGroupId=displayGroup(row);item.pszText=line.data();
  item.stateMask=LVIS_STATEIMAGEMASK;
  item.state=INDEXTOSTATEIMAGEMASK(expandable?(expanded[row.group]?3:2):1);
  const int at=ListView_InsertItem(list,&item);if(at<0)return;
  ListView_SetItemText(list,at,1,const_cast<wchar_t*>(win_events::levelName(e.level)));
  ListView_SetItemText(list,at,2,entries.data());ListView_SetItemText(list,at,3,when.data());
  auto source=e.provider;if(source.rfind(L"Microsoft-Windows-",0)==0)source.erase(0,18);
  ListView_SetItemText(list,at,4,source.data());shown.push_back(row);
  if(highlight)ListView_SetItemState(list,at,LVIS_SELECTED,LVIS_SELECTED);
 };
 for(bool folded:{false,true})for(std::size_t i=0;i<rows.size();++i){
  const auto& row=rows[i];
  if(row.folded!=folded||win_events::appGroup(win_events::classify(events[row.newest]))!=app)continue;
  if(row.members.size()>1&&std::any_of(row.members.begin(),row.members.end(),isHighlighted))expanded[i]=true;
  auto label=win_events::rowTitle(row,events);
  if(row.repeatEvery)label+=L" \x00B7 "+win_events::repeatCadence(row,events,now);
  insert({i,wholeRow},std::move(label),row.times);
  if(expanded[i])for(auto member:row.members)insert({i,member},win_events::title(events[member]),events[member].times);
 }
 filling=false;SendMessageW(list,WM_SETREDRAW,TRUE,0);InvalidateRect(list,nullptr,TRUE);showSelection();
}
inline void revealTimelineMembers(){
 if(!timelineSelection())return;
 const int first=ListView_GetNextItem(list,-1,LVNI_SELECTED);
 if(first<0)return;
 int last=first;
 for(int at=first;(at=ListView_GetNextItem(list,at,LVNI_SELECTED))>=0;)last=at;
 ListView_EnsureVisible(list,last,FALSE);
 ListView_EnsureVisible(list,first,FALSE);
}
inline void pickFinding(){
 const auto position=SendMessageW(findingsList,LB_GETCURSEL,0,0);
 const bool hadTimeline=timelineSelection()!=nullptr;
 clearTimeline();
 if(position>=0&&std::size_t(position)<findings.size()&&!findings[std::size_t(position)].members.empty()){
  activeTimeline=std::size_t(position);
  const auto& members=findings[activeTimeline].members;
  highlighted.assign(events.size(),false);
  for(auto i:members)highlighted[i]=true;
  if(std::none_of(members.begin(),members.end(),[](auto i){return win_events::appGroup(win_events::classify(events[i]))==app;})){
   app=!app;ui::choose(tabs,2,app?1:0);
  }
  fill();
  revealTimelineMembers();
 }else if(hadTimeline){fill();selectFirst();}
 actionButton(findingAction,actionForFinding());
}
inline void toggleRow(int at,int key=0){
 if(at<0||std::size_t(at)>=shown.size())return;
 const auto row=shown[std::size_t(at)];
 if(rows[row.group].members.size()<2||row.event!=wholeRow||
    std::any_of(rows[row.group].members.begin(),rows[row.group].members.end(),isHighlighted)||
    (key==VK_LEFT&&!expanded[row.group])||(key==VK_RIGHT&&expanded[row.group]))return;
 expanded[row.group]=!expanded[row.group];fill();
 ListView_SetItemState(list,at,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
 ListView_EnsureVisible(list,at,FALSE);
}
// Switching tabs only re-fills the list from the events already read.
inline void pick(bool toApp){
 app=toApp;
 if(const auto* f=timelineSelection();f&&std::none_of(f->members.begin(),f->members.end(),[](auto i){
  return win_events::appGroup(win_events::classify(events[i]))==app;
 })){
  clearTimeline();SendMessageW(findingsList,LB_SETCURSEL,WPARAM(-1),0);
  actionButton(findingAction,actionForFinding());
 }
 ui::choose(tabs,2,app?1:0);fill();selectFirst();
}
inline std::wstring exportText(bool all,std::size_t& count){
 std::vector<bool> picked(events.size());
 if(all){
  for(std::size_t i=0;i<events.size();++i)picked[i]=win_events::appGroup(win_events::classify(events[i]))==app;
 }else if(const auto* finding=timelineSelection()){
  for(auto i:finding->members)picked[i]=true;
 }else for(int i=ListView_GetNextItem(list,-1,LVNI_SELECTED);i>=0;i=ListView_GetNextItem(list,i,LVNI_SELECTED)){
  if(std::size_t(i)>=shown.size())continue;
  const auto row=shown[std::size_t(i)];
  if(row.event==wholeRow)for(auto member:rows[row.group].members)picked[member]=true;
  else picked[row.event]=true;
 }
 count=std::count(picked.begin(),picked.end(),true);
 if(!count)return {};
 std::wstring out=std::wstring(app?L"App events":L"System events")+L": "+std::to_wstring(count)+(count==1?L" event":L" events")+L"\r\n";
 if(!all)if(const auto* finding=timelineSelection()){
  out=finding->label+L"\r\n"+finding->meaning+L"\r\n"+finding->advice+L"\r\n\r\nTimeline\r\n";
  for(const auto& line:finding->lines)out+=line+L"\r\n";
 }
 for(std::size_t i=0;i<events.size();++i)if(picked[i])out+=L"\r\n----------------------------------------\r\n"+text(events[i])+L"\r\n";
 return report_privacy::redact(out);
}
// Starts a read unless one is running. say receives the status line.
template<class Say> void load(Say say){if(busy)return;if(!reader){events.clear();rows.clear();findings.clear();clearTimeline();loaded=true;failed=true;bannerTone=0;fill();say(L"Windows events are not available in this build.");return;}
 try{auto read=reader;auto promise=std::make_shared<std::promise<std::vector<win_events::Event>>>();work=promise->get_future(); // a detached thread, so closing the window never waits for a slow read
  std::thread([read,promise]{std::vector<win_events::Event> out;try{if(!read(out))out.assign(1,win_events::Event{-1});}catch(...){out.assign(1,win_events::Event{-1});}promise->set_value(std::move(out));}).detach();busy=true;bannerTone=0;for(HWND b:buttons)EnableWindow(b,FALSE); /* Copy and Save would act on the list being replaced */InvalidateRect(list,nullptr,TRUE);say(L"Reading the Windows event logs...");}
 catch(...){
  busy=false;loaded=true;failed=true;bannerTone=3;for(HWND b:buttons)EnableWindow(b,TRUE);
  InvalidateRect(list,nullptr,TRUE);
  say(L"The Windows event logs could not be read. Choose Refresh to try again.");
 }}
// The tab titles carry how many events each holds, so the App tab says it has the program crashes.
inline void countTabs(){std::size_t n[2]{};for(auto& e:events)n[win_events::appGroup(win_events::classify(e))]+=e.times;
 for(int i=0;i<2;++i){SetWindowTextW(tabs[i],((i?L"App events (":L"System events (")+std::to_wstring(n[i])+L")").c_str());InvalidateRect(tabs[i],nullptr,FALSE);}}
// Called from the window timer; returns true when a read just finished.
template<class Say> bool poll(Say say){if(!busy||work.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return false;std::vector<win_events::Event> out;try{out=work.get();}catch(...){out.assign(1,win_events::Event{-1});}
 busy=false;for(HWND b:buttons)EnableWindow(b,TRUE);failed=out.size()==1&&out[0].time==-1;if(failed)out.clear();if(programFilter){
  std::vector<win_events::Event> matches;
  std::copy_if(out.begin(),out.end(),std::back_inserter(matches),[](const auto& event){
   return win_events::classify(event)==win_events::ProgramCrashes&&
          tool_links::identity(programName(event))==programFilter;
  });
  if(!matches.empty()){out=std::move(matches);app=true;}
 }
 events=std::move(out);clearTimeline();
 findings=win_events::findings(events);
 timelineMembers.assign(events.size(),false);
 for(const auto& finding:findings)for(auto i:finding.members)timelineMembers[i]=true;
 rows=win_events::groupRows(events,timelineMembers);expanded.assign(rows.size(),false);
 syncFindings();saveFindings();fonts();loaded=true;
 if(!findings.empty()&&!findings.front().members.empty())pickFinding();else{fill();selectFirst();}
 show(page);
 countTabs();
 bannerTone=failed?3:1;for(auto& e:events){if(win_events::classify(e)==win_events::Crashes){bannerTone=3;break;}if(e.level<=2)bannerTone=2;}
 summaryText=failed?L"The Windows event logs could not be read. Choose Refresh to try again.":win_events::summary(events,days,&rows)+(events.empty()?L"":L" Newest first.")+(truncated?L" Only the newest 1000 from each log are shown.":L"");say(summaryText);return true;}
// Level pills. Returns false for notifications that are not this list's custom draw.
inline bool notify(LPARAM lp,LRESULT& result){
 auto h=reinterpret_cast<NMHDR*>(lp);if(h->hwndFrom!=list)return false;
 if(grouped::emptyText(lp,result,list,!loaded||busy?L"Reading the Windows event logs...":failed?L"The event logs could not be read. Choose Refresh.":app?L"No app events in the last 7 days.":L"No system events in the last 7 days."))return true;
 if(h->code==LVN_ITEMCHANGED){auto c=reinterpret_cast<NMLISTVIEW*>(lp);if(!filling&&(c->uChanged&LVIF_STATE)&&((c->uNewState^c->uOldState)&LVIS_SELECTED))showSelection();result=0;return true;}
 if(h->code==NM_CLICK||h->code==NM_DBLCLK){
  const auto* hit=reinterpret_cast<NMITEMACTIVATE*>(lp);
  if(h->code==NM_CLICK&&hit->iItem>=0&&timelineSelection()){
   clearTimeline();
   SendMessageW(findingsList,LB_SETCURSEL,WPARAM(-1),0);actionButton(findingAction,actionForFinding());
   filling=true;
   ListView_SetItemState(list,-1,0,LVIS_SELECTED);
   ListView_SetItemState(list,hit->iItem,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
   filling=false;showSelection();
  }
  RECT line{};
  if(hit->iItem>=0&&ListView_GetItemRect(list,hit->iItem,&line,LVIR_BOUNDS)){
   const bool arrow=hit->iSubItem==0&&hit->ptAction.x<line.left+ui::d(20);
   if(arrow==(h->code==NM_CLICK))toggleRow(hit->iItem);
  }
  result=0;return true;
 }
 if(h->code==LVN_KEYDOWN){
  const int key=reinterpret_cast<NMLVKEYDOWN*>(lp)->wVKey;
  if(timelineSelection()&&(key==VK_ESCAPE||key==VK_UP||key==VK_DOWN||key==VK_HOME||key==VK_END||key==VK_PRIOR||key==VK_NEXT)){
   clearTimeline();SendMessageW(findingsList,LB_SETCURSEL,WPARAM(-1),0);
   actionButton(findingAction,actionForFinding());fill();selectFirst();
  }
  if(key==VK_LEFT||key==VK_RIGHT||key==VK_SPACE||key==VK_RETURN){
   toggleRow(ListView_GetNextItem(list,-1,LVNI_FOCUSED),key);result=0;return true;
  }
 }
 return grouped::drawStatus(lp,result,list,1,[](int row){
  return row>=0&&std::size_t(row)<shown.size()?win_events::tone(eventFor(shown[std::size_t(row)]).level):-1;
 });
}
}
