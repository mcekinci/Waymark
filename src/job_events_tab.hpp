#pragma once
// The Event Log page: recent Windows errors and warnings, grouped, read only, in two tabs (System events, App events).
// The Job window owns layout and tab switching; this file owns the controls, the background read and the list.
#include "native_ui.hpp"
#include "grouped_list.hpp"
#include "windows_events.hpp"
#include <functional>
#include <future>
#include <memory>
#include <thread>

namespace job_events {
enum : int {SystemTab=489,AppTab=490,List=700,Detail,Refresh,Copy,Save,Banner,DriveHealth,SaveTab};
inline constexpr int days=7;
inline HWND tabs[2],list,detail,banner,buttons[4],healthLink;inline bool app=false; // healthLink: Open Drive Health, shown while a disk event is selected
 inline bool page=false; // app: the App events tab is showing
inline int bannerTone=0;inline std::wstring bannerText,summaryText; // the result of the read, as a banner like WayFix and WayClean
inline std::vector<win_events::Event> events;inline std::vector<std::size_t> shown; // shown: list row -> events index
inline std::future<std::vector<win_events::Event>> work; // from a promise, so destroying it never blocks
inline bool busy=false,loaded=false,failed=false,truncated=false;
inline bool groupClosed[win_events::GroupCount]{},present[win_events::GroupCount]{}; // group open/closed state kept across tab switches; every group starts open
// Tests supply events here; production reads the Windows logs (set by enableProduction).
inline std::function<bool(std::vector<win_events::Event>&)> reader;
inline void setBanner(const std::wstring& s){bannerText=s;if(banner)InvalidateRect(banner,nullptr,FALSE);}
inline bool draw(LPARAM lp){auto p=reinterpret_cast<DRAWITEMSTRUCT*>(lp);if(!p||p->CtlID!=UINT(Banner))return false;ui::buffered(p,[](DRAWITEMSTRUCT* d){ui::banner(d->hDC,d->rcItem,bannerTone,bannerText,ui::ground);});return true;}
inline void enableProduction(){reader=[](std::vector<win_events::Event>& out){const bool ok=win_events::read(out,days,1000,nullptr,false,&truncated);win_events::collapse(out);return ok;};}

// One glyph per win_events::Group, in order; call again after a DPI change.
inline void groupIcons(){grouped::icons(list,{{0xE783,RGB(184,38,38)},{0xE783,RGB(184,38,38)},{0xEDA2,RGB(0,128,128)},{0xE950,RGB(96,108,122)},{0xE895,RGB(196,89,17)},{0xE774,RGB(0,103,192)},{0xE9F5,RGB(96,108,122)},{0xE71D,RGB(20,83,135)},{0xE946,RGB(96,108,122)}});}
inline void create(HWND w){tabs[0]=ui::button(w,L"System events",SystemTab);tabs[1]=ui::button(w,L"App events",AppTab);
 list=CreateWindowExW(0,WC_LISTVIEWW,L"Windows events",WS_CHILD|WS_TABSTOP|LVS_REPORT|LVS_SHOWSELALWAYS,0,0,1,1,w,(HMENU)(INT_PTR)List,nullptr,nullptr);
 ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);grouped::enable(list);groupIcons();
 const wchar_t* columns[]={L"Event",L"Level",L"Times",L"Last seen",L"Source"};for(int c=0;c<5;++c){LVCOLUMNW col{};col.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_FMT;col.fmt=c==2?LVCFMT_RIGHT:LVCFMT_LEFT;col.pszText=const_cast<wchar_t*>(columns[c]);col.cx=100;ListView_InsertColumn(list,c,&col);}ui::modern(list);ui::polishList(list);
 detail=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)Detail,nullptr,nullptr);ui::autoScroll(detail);banner=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)Banner,nullptr,nullptr);
 buttons[0]=ui::glyphButton(w,L"Refresh",Refresh,0xE72C);
 buttons[1]=ui::glyphButton(w,L"Copy",Copy,0xE8C8);
 buttons[2]=ui::glyphButton(w,L"Save selected",Save,0xE74E);
 buttons[3]=ui::glyphButton(w,L"Save all in tab",SaveTab,0xE78C);
 healthLink=ui::glyphButton(w,L"Open Drive Health",DriveHealth,0xEDA2);ShowWindow(healthLink,SW_HIDE);}
inline void fonts(){for(HWND c:{tabs[0],tabs[1],list,detail})SendMessageW(c,WM_SETFONT,WPARAM(ui::body),TRUE);}
inline void showHealthLink();
inline void show(bool on){page=on;for(HWND c:{tabs[0],tabs[1],list,detail,banner,buttons[0],buttons[1],buttons[2],buttons[3]})ShowWindow(c,on?SW_SHOWNA:SW_HIDE);showHealthLink();}

inline const win_events::Event* selected(){const int row=ListView_GetNextItem(list,-1,LVNI_SELECTED);
 if(row<0||std::size_t(row)>=shown.size())return nullptr;
 const auto index=shown[std::size_t(row)];
 return index<events.size()?&events[index]:nullptr;
}
// Plain text of one event, for Copy and Save events.
inline std::wstring text(const win_events::Event& e){const auto hint=win_events::hint(e);
 // The message first, then its facts on labelled lines, then what it usually means under its own heading (also the copied text).
 return e.message+L"\r\n\r\n"+win_events::levelName(e.level)+L"  \x00B7  "+e.provider+L"  \x00B7  event "+std::to_wstring(e.id)+L"  \x00B7  "+e.log+L" log\r\nLast seen "+win_events::timeText(e.time)+(e.times>1?L"  ("+std::to_wstring(e.times)+L" times in the last 7 days)":L"")+(hint.empty()?L"":L"\r\n\r\nWhat this usually means\r\n"+hint);}
inline void showHealthLink(){const auto e=page?selected():nullptr;ShowWindow(healthLink,e&&win_events::classify(*e)==win_events::Storage?SW_SHOWNA:SW_HIDE);} // a disk error leads straight to Drive Health
inline void showSelection(){const auto e=selected();SetWindowTextW(detail,e?text(*e).c_str():events.empty()?L"":L"Select an event to read it in full.");EnableWindow(buttons[1],e!=nullptr);EnableWindow(buttons[2],e!=nullptr);EnableWindow(buttons[3],!shown.empty());showHealthLink();}
// After a read the first row of the first open group is selected, so the pane shows an event instead of an instruction.
inline void selectFirst(){if(selected()||shown.empty())return;for(int g=0;g<win_events::GroupCount;++g){if(grouped::collapsed(list,g))continue;
  for(std::size_t i=0;i<shown.size();++i)if(win_events::classify(events[shown[i]])==g){ListView_SetItemState(list,int(i),LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);ListView_EnsureVisible(list,int(i),FALSE);return;}}}
// "Windows Update  ·  4 events, 8 times  ·  all errors": rows and occurrences are told apart (a row is one event repeated).
inline std::wstring groupHeader(int g,std::size_t rows,std::size_t times,std::size_t errorRows){
 std::wstring h=std::wstring(win_events::groupName(g))+L"  \x00B7  "+std::to_wstring(rows)+(rows==1?L" event":L" events")+(times>rows?L", "+std::to_wstring(times)+L" times":L"");
 if(errorRows)h+=L"  \x00B7  "+(errorRows==rows&&rows>1?std::wstring(L"all errors"):std::to_wstring(errorRows)+(errorRows==1?L" error":L" errors"));return h;}
inline void fill(){std::size_t counts[win_events::GroupCount]{},rows[win_events::GroupCount]{},badRows[win_events::GroupCount]{};
 for(int g=0;g<win_events::GroupCount;++g){if(present[g])groupClosed[g]=grouped::collapsed(list,g);present[g]=false;}
 SendMessageW(list,WM_SETREDRAW,FALSE,0);ListView_DeleteAllItems(list);ListView_RemoveAllGroups(list);shown.clear();
 for(auto& e:events){const int g=win_events::classify(e);if(win_events::appGroup(g)!=app)continue;counts[g]+=e.times;++rows[g];if(e.level<=2)++badRows[g];}
 FILETIME nowFt{};GetSystemTimeAsFileTime(&nowFt);const std::int64_t now=std::int64_t((std::uint64_t(nowFt.dwHighDateTime)<<32)|nowFt.dwLowDateTime);
 for(int g=0;g<win_events::GroupCount;++g)if(counts[g]){present[g]=true;grouped::add(list,g,groupHeader(g,rows[g],counts[g],badRows[g]),groupClosed[g],g);}
 for(std::size_t i=0;i<events.size();++i){const auto& e=events[i];if(win_events::appGroup(win_events::classify(e))!=app)continue;std::wstring line=win_events::title(e),when=win_events::whenText(e.time,now),times=std::to_wstring(e.times);
  LVITEMW item{};item.mask=LVIF_TEXT|LVIF_GROUPID;item.iItem=int(shown.size());item.iGroupId=win_events::classify(e);item.pszText=line.data();const int at=ListView_InsertItem(list,&item);
  ListView_SetItemText(list,at,1,const_cast<wchar_t*>(win_events::levelName(e.level)));ListView_SetItemText(list,at,2,times.data());ListView_SetItemText(list,at,3,when.data());std::wstring source=e.provider;if(source.rfind(L"Microsoft-Windows-",0)==0)source.erase(0,18); /* the prefix every second source shares; the detail keeps the full name */
  ListView_SetItemText(list,at,4,source.data());shown.push_back(i);}
 SendMessageW(list,WM_SETREDRAW,TRUE,0);InvalidateRect(list,nullptr,TRUE);showSelection();}
// Switching tabs only re-fills the list from the events already read.
inline void pick(bool toApp){app=toApp;HWND pair[]={tabs[0],tabs[1]};ui::choose(pair,2,app?1:0);fill();selectFirst();}
inline std::wstring exportText(bool all,std::size_t& count){
 std::vector<const win_events::Event*> pick;
 if(all){for(auto i:shown)pick.push_back(&events[i]);}
 else for(int i=ListView_GetNextItem(list,-1,LVNI_SELECTED);i>=0;i=ListView_GetNextItem(list,i,LVNI_SELECTED))
  if(std::size_t(i)<shown.size())pick.push_back(&events[shown[std::size_t(i)]]);
 count=pick.size();if(pick.empty())return L"";
 std::wstring out=std::wstring(app?L"App events":L"System events")+L": "+std::to_wstring(pick.size())+(pick.size()==1?L" event":L" events")+L"\r\n";for(auto e:pick)out+=L"\r\n----------------------------------------\r\n"+text(*e)+L"\r\n";return out;}
// Starts a read unless one is running. say receives the status line.
template<class Say> void load(Say say){if(busy)return;if(!reader){events.clear();loaded=true;failed=true;bannerTone=0;fill();say(L"Windows events are not available in this build.");return;}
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
 busy=false;for(HWND b:buttons)EnableWindow(b,TRUE);failed=out.size()==1&&out[0].time==-1;if(failed)out.clear();events=std::move(out);loaded=true;fill();selectFirst();
 countTabs();
 bannerTone=failed?3:1;for(auto& e:events){if(win_events::classify(e)==win_events::Crashes){bannerTone=3;break;}if(e.level<=2)bannerTone=2;}
 summaryText=failed?L"The Windows event logs could not be read. Choose Refresh to try again.":win_events::summary(events,days)+(events.empty()?L"":L" Newest first.")+(truncated?L" Only the newest 1000 from each log are shown.":L"");say(summaryText);return true;}
// Level pills. Returns false for notifications that are not this list's custom draw.
inline bool notify(LPARAM lp,LRESULT& result){auto h=reinterpret_cast<NMHDR*>(lp);if(h->hwndFrom!=list)return false;
 if(grouped::emptyText(lp,result,list,!loaded||busy?L"Reading the Windows event logs...":failed?L"The event logs could not be read. Choose Refresh.":app?L"No app events in the last 7 days.":L"No system events in the last 7 days."))return true;
 if(h->code==LVN_ITEMCHANGED){auto c=reinterpret_cast<NMLISTVIEW*>(lp);if((c->uChanged&LVIF_STATE)&&((c->uNewState^c->uOldState)&LVIS_SELECTED))showSelection();result=0;return true;}
 return grouped::drawStatus(lp,result,list,1,[](int row){return row>=0&&std::size_t(row)<shown.size()?win_events::tone(events[shown[std::size_t(row)]].level):-1;});}
}
