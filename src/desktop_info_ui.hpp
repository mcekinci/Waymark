#pragma once
// Home polls shutdown to readiness before destroying this owner.
#include "desktop_info_core.hpp"
#include "native_ui.hpp"
#include <atomic>
#include <future>
#include <memory>
#include <chrono>
#include <limits>
namespace desktop_info_ui {
using namespace desktop_info;
inline RECT fitBounds(RECT wanted,const RECT& work){
 const LONG width=std::max(1L,std::min(wanted.right-wanted.left,work.right-work.left)),height=std::max(1L,std::min(wanted.bottom-wanted.top,work.bottom-work.top));
 const LONG x=std::max(work.left,std::min(wanted.left,work.right-width)),y=std::max(work.top,std::min(wanted.top,work.bottom-height));return {x,y,x+width,y+height};
}
inline POINT minimumTrack(const RECT& work,UINT dpi){return {std::min<LONG>(MulDiv(280,static_cast<int>(dpi),96),work.right-work.left),std::min<LONG>(MulDiv(350,static_cast<int>(dpi),96),work.bottom-work.top)};}
inline RECT initialBounds(const RECT& work,UINT dpi){const LONG width=std::min<LONG>(MulDiv(760,static_cast<int>(dpi),96),work.right-work.left),height=std::min<LONG>(MulDiv(620,static_cast<int>(dpi),96),work.bottom-work.top);const LONG x=work.left+(work.right-work.left-width)/2,y=work.top+(work.bottom-work.top-height)/2;return {x,y,x+width,y+height};}
inline RECT workArea(HMONITOR monitor){MONITORINFO info{sizeof(info)};if(monitor&&GetMonitorInfoW(monitor,&info))return info.rcWork;RECT fallback{0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};return fallback;}
struct Hooks {
 std::function<Snapshot(std::uint32_t,const Cancel&)> collect; // empty = inert, never implicit host collection
 std::function<ULONGLONG()> now=[] {return GetTickCount64();};
 std::function<std::wstring()> stamp=[] {SYSTEMTIME t{};GetLocalTime(&t);wchar_t b[48]{};swprintf_s(b,L"%04u-%02u-%02u %02u:%02u:%02u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond);return std::wstring(b);};
 std::function<bool()> highContrast; // optional synthetic UI-environment hook; never a collector
 bool allowClipboard=false; // production owner may opt in explicitly; inert default guards native EDIT
};
struct Row {
 Field field=Field::Windows;std::wstring label,text,sampled,attemptText;Status status=Status::Unavailable;
 DWORD error=0;ErrorKind errorKind=ErrorKind::Win32;bool stale=false,hasGood=false;
};
inline const wchar_t* statusText(const Row& r){return r.stale?L"Stale":r.status==Status::Available?L"Current":r.status==Status::NotApplicable?L"Not applicable":r.status==Status::Partial?L"Partial":L"Unavailable";}
// Main-thread model. The worker captures only immutable input, collector and cancellation state.
class Controller {
 Hooks hooks_;std::vector<Row> rows_;std::future<Snapshot> worker_;std::shared_ptr<std::atomic<bool>> cancel_;
 std::uint32_t mask_=0;std::uint64_t generation_=0,workerGeneration_=0;ULONGLONG next_=0;
 bool visible_=false,stopping_=false,queued_=false;std::wstring notice_;DWORD lastError_=0;
 void placeholders(){std::vector<Row> next;for(auto f:fieldOrder)if(mask_&static_cast<std::uint32_t>(f)){auto i=std::find_if(rows_.begin(),rows_.end(),[&](const Row& r){return r.field==f;});Row r;if(i!=rows_.end())r=*i;r.field=f;r.label=label(f);next.push_back(std::move(r));}rows_=std::move(next);}
 void accept(Snapshot s){
  const auto time=hooks_.stamp();std::vector<Row> next;
  auto add=[&](Field f){if(s.platform.context==Context::PE&&(f==Field::ServicePack||f==Field::BootMode))return;
   auto old=std::find_if(rows_.begin(),rows_.end(),[&](const Row& r){return r.field==f;});Row r;if(old!=rows_.end())r=*old;
   r.field=f;r.label=label(f,s.platform.context);auto found=std::find_if(s.facts.begin(),s.facts.end(),[&](const Fact& v){return v.field==f;});
   Fact value=found==s.facts.end()?failed(f,s.error?s.error:ERROR_INVALID_DATA):*found;
   if(s.error){value.status=Status::Unavailable;value.error=s.error;value.errorKind=ErrorKind::Win32;}
   if(value.status==Status::Available&&value.text.empty()){value.status=Status::Unavailable;value.error=ERROR_INVALID_DATA;}
   r.status=value.status;r.error=value.error;r.errorKind=value.errorKind;r.attemptText=value.text;
   const bool good=value.status==Status::Available||value.status==Status::NotApplicable;
   r.stale=!good&&r.hasGood;
   if(good){r.text=value.text;r.sampled=time;r.hasGood=true;}else if(!r.stale){r.text=value.text;r.sampled.clear();}
   next.push_back(std::move(r));};
  for(auto f:fieldOrder)if(mask_&static_cast<std::uint32_t>(f))add(f);
  if(s.platform.context==Context::PE){auto ram=std::find_if(s.facts.begin(),s.facts.end(),[](const Fact& v){return v.field==Field::RamDrive;});if(ram!=s.facts.end()&&ram->status!=Status::NotApplicable)add(Field::RamDrive);}
  auto notice=s.platform.context==Context::Unknown?L"Platform context unavailable (error "+std::to_wstring(s.platform.error)+L"). ":std::wstring{};rows_=std::move(next);notice_=std::move(notice);lastError_=0;
 }
 void start()noexcept{if(!visible_||stopping_||!mask_||busy())return;queued_=false;
  try{next_=hooks_.now()+3000;if(!hooks_.collect){notice_=L"Collector not connected. No machine facts collected.";lastError_=0;return;}
   auto cancel=std::make_shared<std::atomic<bool>>(false);auto fn=hooks_.collect;const auto mask=mask_;workerGeneration_=generation_;
   worker_=std::async(std::launch::async,[cancel,fn=std::move(fn),mask]{try{return fn(mask,[cancel]{return cancel->load();});}catch(const std::bad_alloc&){Snapshot s;s.error=ERROR_NOT_ENOUGH_MEMORY;return s;}catch(...){Snapshot s;s.error=ERROR_UNHANDLED_EXCEPTION;return s;}});cancel_=std::move(cancel);
  }catch(const std::bad_alloc&){recordFailure(ERROR_NOT_ENOUGH_MEMORY);}catch(...){recordFailure(ERROR_UNHANDLED_EXCEPTION);}
 }
public:
 explicit Controller(Hooks h={}):hooks_(std::move(h)){}
 Controller(const Controller&)=delete;Controller& operator=(const Controller&)=delete;
 // An owned worker must be drained by poll; silently blocking or detaching here is unsafe.
 ~Controller(){if(busy()){if(worker_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)std::terminate();try{worker_.get();}catch(...){}}}
 bool visible()const{return visible_;}bool busy()const{return worker_.valid();}bool readyToDestroy()const{return !busy();}std::uint32_t mask()const{return mask_;}
 const std::vector<Row>& rows()const{return rows_;}
 DWORD lastError()const noexcept{return lastError_;}
 void recordFailure(DWORD error)noexcept{lastError_=error;notice_.clear();for(auto& r:rows_){r.error=error;r.errorKind=ErrorKind::Win32;r.status=Status::Unavailable;r.stale=r.hasGood;r.attemptText.clear();if(!r.hasGood){r.text.clear();r.sampled.clear();}}}
 void show(std::uint32_t mask,bool /*activate*/)noexcept{try{if(stopping_)return;mask&=allFields;const bool change=mask!=mask_||!visible_;visible_=true;if(change){++generation_;if(cancel_)cancel_->store(true);mask_=mask;placeholders();notice_.clear();if(busy())queued_=true;else start();}}catch(const std::bad_alloc&){recordFailure(ERROR_NOT_ENOUGH_MEMORY);}catch(...){recordFailure(ERROR_UNHANDLED_EXCEPTION);}}
 void hide(){visible_=false;++generation_;queued_=false;if(cancel_)cancel_->store(true);}
 void beginShutdown(){stopping_=true;hide();}
 void refresh()noexcept{if(!visible_||stopping_||!mask_)return;if(busy())queued_=true;else start();}
 void tick()noexcept{try{if(visible_&&!stopping_&&mask_&&hooks_.now()>=next_)refresh();}catch(const std::bad_alloc&){recordFailure(ERROR_NOT_ENOUGH_MEMORY);}catch(...){recordFailure(ERROR_UNHANDLED_EXCEPTION);}}
 bool poll()noexcept{try{if(!busy()||worker_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;Snapshot s;try{s=worker_.get();}catch(const std::bad_alloc&){s.error=ERROR_NOT_ENOUGH_MEMORY;}catch(...){s.error=ERROR_UNHANDLED_EXCEPTION;}cancel_.reset();const bool current=workerGeneration_==generation_&&visible_&&!stopping_;if(current){if(s.canceled)s.error=ERROR_CANCELLED;accept(std::move(s));}const bool again=queued_&&visible_&&!stopping_;queued_=false;if(again)start();return true;}catch(const std::bad_alloc&){recordFailure(ERROR_NOT_ENOUGH_MEMORY);}catch(...){recordFailure(ERROR_UNHANDLED_EXCEPTION);}return true;}
 std::wstring summary()const{if(!mask_)return L"Choose fields in Preferences to display Desktop Information.";std::size_t current=0,stale=0,unavailable=0;for(const auto& r:rows_){if(r.stale)++stale;else if(r.status==Status::Available||r.status==Status::NotApplicable)++current;else ++unavailable;}std::size_t selected=0;for(auto f:fieldOrder)if(mask_&static_cast<std::uint32_t>(f))++selected;return (lastError_?L"Refresh failed (Windows error "+std::to_wstring(lastError_)+L"). ":notice_)+(busy()?L"Refreshing. ":L"")+std::to_wstring(selected)+L" selected; "+std::to_wstring(current)+L" current, "+std::to_wstring(stale)+L" stale, "+std::to_wstring(unavailable)+L" unavailable / partial.";}
 std::wstring details(std::size_t index)const{if(index>=rows_.size())return L"Select a field to read its full value and sample status.";const auto& r=rows_[index];std::wstring text=r.label+L"\r\n"+statusText(r);if(r.error)text+=L" / "+std::wstring(r.errorKind==ErrorKind::NtStatus?L"NTSTATUS":r.errorKind==ErrorKind::Winsock?L"Winsock":L"Windows error")+L" "+std::to_wstring(r.error);text+=L"\r\n"+(r.sampled.empty()?std::wstring(L"No successful sample yet."):L"Last successful sample: "+r.sampled)+L"\r\n\r\n"+r.text;if(r.stale&&!r.attemptText.empty()&&r.attemptText!=r.text)text+=L"\r\n\r\nLatest partial result:\r\n"+r.attemptText;return text;}
};
class Panel {
 Controller controller_;bool clipboard_=false;std::function<bool()> contrastHook_;HWND window_=nullptr,list_=nullptr,details_=nullptr,status_=nullptr,heading_=nullptr,detailLabel_=nullptr,refresh_=nullptr,hide_=nullptr;
 UINT dpi_=96;HFONT body_=nullptr,title_=nullptr;HBRUSH paper_=nullptr,ground_=nullptr;bool contrast_=false;COLORREF ink_=RGB(24,45,63),muted_=RGB(71,89,105),bg_=RGB(242,246,249),white_=RGB(255,255,255);int lastShow_=0;int selected_=-1;Field selectedField_=Field::Windows;bool hasSelection_=false;
 static constexpr UINT refreshTimer=100,pollTimer=101;bool refreshArmed_=false,pollArmed_=false;
 int d(int n)const{return MulDiv(n,static_cast<int>(dpi_),96);}
 static LRESULT CALLBACK guardedEdit(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
  if(m==WM_COPY||m==WM_CUT||m==WM_PASTE||m==WM_CLEAR||m==WM_CONTEXTMENU)return 0;
  if(m==WM_KEYDOWN&&(((GetKeyState(VK_CONTROL)&0x8000)&&(wp=='C'||wp=='X'||wp=='V'||wp==VK_INSERT))||((GetKeyState(VK_SHIFT)&0x8000)&&(wp==VK_INSERT||wp==VK_DELETE))))return 0;
  if(m==WM_CHAR&&(wp==3||wp==22||wp==24))return 0;
  if(m==WM_NCDESTROY)RemoveWindowSubclass(w,guardedEdit,id);
  return DefSubclassProc(w,m,wp,lp);
 }
 void theme(){HIGHCONTRASTW hc{sizeof(hc)};contrast_=contrastHook_?contrastHook_():(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0)&&(hc.dwFlags&HCF_HIGHCONTRASTON));ink_=contrast_?GetSysColor(COLOR_WINDOWTEXT):RGB(24,45,63);muted_=contrast_?ink_:RGB(71,89,105);bg_=contrast_?GetSysColor(COLOR_WINDOW):RGB(242,246,249);white_=contrast_?GetSysColor(COLOR_WINDOW):RGB(255,255,255);
  if(paper_)DeleteObject(paper_);if(ground_)DeleteObject(ground_);paper_=CreateSolidBrush(white_);ground_=CreateSolidBrush(bg_);
  if(list_){ListView_SetBkColor(list_,white_);ListView_SetTextBkColor(list_,white_);ListView_SetTextColor(list_,ink_);}if(window_)InvalidateRect(window_,nullptr,TRUE);
 }
 void fonts(){auto oldBody=body_,oldTitle=title_;body_=CreateFontW(-d(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");title_=CreateFontW(-d(24),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");for(auto w:{list_,details_,status_,detailLabel_,refresh_,hide_})if(w)SendMessageW(w,WM_SETFONT,reinterpret_cast<WPARAM>(body_),TRUE);if(heading_)SendMessageW(heading_,WM_SETFONT,reinterpret_cast<WPARAM>(title_),TRUE);if(oldBody)DeleteObject(oldBody);if(oldTitle)DeleteObject(oldTitle);}
 HWND control(const wchar_t* cls,const wchar_t* text,int id,DWORD styles,DWORD ex=0){return CreateWindowExW(ex,cls,text,WS_CHILD|WS_VISIBLE|styles,0,0,1,1,window_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);}
 void sizeColumns(){RECT client{};if(!list_||!GetClientRect(list_,&client))return;const int width=std::max(3,static_cast<int>(client.right-client.left));const int field=std::min(d(190),std::max(1,width/3)),state=std::min(d(116),std::max(1,width/4));ListView_SetColumnWidth(list_,0,field);ListView_SetColumnWidth(list_,2,state);ListView_SetColumnWidth(list_,1,width-field-state);}
 void layout(){RECT r{};GetClientRect(window_,&r);const int pad=std::min(d(12),std::max(2,static_cast<int>(r.right)/20)),gap=std::min(d(8),std::max(2,static_cast<int>(r.bottom)/60));const int width=std::max(1,static_cast<int>(r.right)-2*pad),height=std::max(1,static_cast<int>(r.bottom)-2*pad);const bool compact=height<d(400);const int header=compact?0:d(38),labelHeight=compact?0:d(20),buttonHeight=std::min(d(32),std::max(d(20),height/6)),statusHeight=std::min(d(38),std::max(d(18),height/8));const int body=std::max(2,height-header-labelHeight-buttonHeight-statusHeight-4*gap),listHeight=body*2/3,detailHeight=body-listHeight;
  ShowWindow(heading_,compact?SW_HIDE:SW_SHOW);ShowWindow(detailLabel_,compact?SW_HIDE:SW_SHOW);
  int y=pad;if(!compact){MoveWindow(heading_,pad,y,width,d(32),TRUE);y+=header;}
  MoveWindow(list_,pad,y,width,listHeight,TRUE);y+=listHeight+gap;
  if(!compact){MoveWindow(detailLabel_,pad,y,width,labelHeight,TRUE);y+=labelHeight;}
  MoveWindow(details_,pad,y,width,detailHeight,TRUE);y+=detailHeight+gap;
  MoveWindow(status_,pad,y,width,statusHeight,TRUE);y+=statusHeight+gap;
  const int buttonWidth=std::max(1,std::min(d(112),(width-gap)/2));SetWindowTextW(refresh_,width<d(360)?L"&Refresh":L"&Refresh now");MoveWindow(refresh_,pad,y,buttonWidth,buttonHeight,TRUE);MoveWindow(hide_,pad+buttonWidth+gap,y,buttonWidth,buttonHeight,TRUE);
  sizeColumns();
 }
 void fitCurrent(){if(!window_||IsIconic(window_))return;RECT current{};if(!GetWindowRect(window_,&current))return;const auto fit=fitBounds(current,workArea(MonitorFromWindow(window_,MONITOR_DEFAULTTONEAREST)));SetWindowPos(window_,nullptr,fit.left,fit.top,fit.right-fit.left,fit.bottom-fit.top,SWP_NOZORDER|SWP_NOACTIVATE);}
 void timers(){if(!window_)return;
  if(controller_.visible()){if(!refreshArmed_)refreshArmed_=SetTimer(window_,refreshTimer,3000,nullptr)!=0;}else if(refreshArmed_){KillTimer(window_,refreshTimer);refreshArmed_=false;}
  if(controller_.busy()){if(!pollArmed_)pollArmed_=SetTimer(window_,pollTimer,40,nullptr)!=0;}else if(pollArmed_){KillTimer(window_,pollTimer);pollArmed_=false;}
 }
 void update(){if(!window_)return;
  selected_=-1;if(hasSelection_){auto it=std::find_if(controller_.rows().begin(),controller_.rows().end(),[&](const Row& r){return r.field==selectedField_;});if(it!=controller_.rows().end())selected_=static_cast<int>(it-controller_.rows().begin());else hasSelection_=false;}
  const int restore=selected_;ListView_SetItemState(list_,-1,0,LVIS_SELECTED|LVIS_FOCUSED);ListView_SetItemCountEx(list_,static_cast<int>(controller_.rows().size()),LVSICF_NOSCROLL);sizeColumns();if(restore>=0)ListView_SetItemState(list_,restore,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
  SetWindowTextW(details_,controller_.details(selected_<0?std::numeric_limits<std::size_t>::max():static_cast<std::size_t>(selected_)).c_str());SetWindowTextW(status_,controller_.summary().c_str());EnableWindow(refresh_,controller_.visible()&&controller_.mask()!=0);InvalidateRect(list_,nullptr,FALSE);timers();
 }
 void drawButton(const DRAWITEMSTRUCT& item){const bool focus=(item.itemState&ODS_FOCUS)!=0,down=(item.itemState&ODS_SELECTED)!=0,disabled=(item.itemState&ODS_DISABLED)!=0,hot=GetPropW(item.hwndItem,L"WaymarkHover")!=nullptr;COLORREF fill=contrast_?GetSysColor(COLOR_BTNFACE):waymark_colors::ref(down?waymark_colors::buttonDown:hot?waymark_colors::buttonHot:0xffffff);COLORREF edge=contrast_?GetSysColor(COLOR_BTNTEXT):waymark_colors::ref(waymark_colors::buttonEdge);HBRUSH b=CreateSolidBrush(bg_);FillRect(item.hDC,&item.rcItem,b);DeleteObject(b);ui::roundRect(item.hDC,item.rcItem,d(6),fill,edge);SetBkMode(item.hDC,TRANSPARENT);SetTextColor(item.hDC,disabled?GetSysColor(COLOR_GRAYTEXT):contrast_?GetSysColor(COLOR_BTNTEXT):ink_);auto old=SelectObject(item.hDC,body_);wchar_t text[64]{};GetWindowTextW(item.hwndItem,text,64);RECT r=item.rcItem;DrawTextW(item.hDC,text,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);SelectObject(item.hDC,old);if(focus){InflateRect(&r,-d(3),-d(3));DrawFocusRect(item.hDC,&r);}}
 LRESULT message(UINT m,WPARAM wp,LPARAM lp){switch(m){
  case WM_CREATE:{INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&cc);heading_=control(L"STATIC",L"Desktop Information",1,SS_NOPREFIX);list_=control(WC_LISTVIEWW,L"Selected Desktop Information fields",2,WS_TABSTOP|WS_BORDER|LVS_REPORT|LVS_OWNERDATA|LVS_SINGLESEL|LVS_SHOWSELALWAYS);ListView_SetExtendedListViewStyle(list_,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);LVCOLUMNW col{};col.mask=LVCF_TEXT|LVCF_WIDTH;col.cx=150;wchar_t a[]=L"Field",b[]=L"Value (select for full details)",c[]=L"Sample status";col.pszText=a;ListView_InsertColumn(list_,0,&col);col.pszText=b;ListView_InsertColumn(list_,1,&col);col.pszText=c;ListView_InsertColumn(list_,2,&col);
   detailLabel_=control(L"STATIC",L"Selected field details (read only)",3,SS_NOPREFIX);details_=control(L"EDIT",L"Select a field to read its full value and sample status.",4,WS_TABSTOP|WS_VSCROLL|ES_READONLY|ES_MULTILINE|ES_AUTOVSCROLL,WS_EX_CLIENTEDGE);SendMessageW(details_,EM_SETLIMITTEXT,1024*1024,0);status_=control(L"STATIC",L"Choose fields in Preferences.",5,SS_NOPREFIX);refresh_=control(L"BUTTON",L"&Refresh now",6,WS_TABSTOP|BS_OWNERDRAW|BS_NOTIFY);hide_=control(L"BUTTON",L"&Hide",7,WS_TABSTOP|BS_OWNERDRAW|BS_NOTIFY);
   if(!list_||!details_||!heading_||!detailLabel_||!status_||!refresh_||!hide_)return -1;
   if(!clipboard_&&!SetWindowSubclass(details_,guardedEdit,81,0))return -1;ui::autoScroll(details_); // Tab leaves the read-only box
   SetWindowSubclass(refresh_,ui::buttonProc,1,0);SetWindowSubclass(hide_,ui::buttonProc,1,0);dpi_=ui::windowDpi(window_);theme();fonts();layout();return 0;}
  case WM_SIZE:layout();return 0;
  case WM_DPICHANGED:{dpi_=HIWORD(wp);if(!dpi_)dpi_=96;fonts();if(lp){auto suggested=reinterpret_cast<const RECT*>(lp);auto r=fitBounds(*suggested,workArea(MonitorFromRect(suggested,MONITOR_DEFAULTTONEAREST)));SetWindowPos(window_,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);}layout();return 0;}
  case WM_SETTINGCHANGE:if(wp==SPI_SETWORKAREA)fitCurrent();else if(!ui::settingsChanged(wp,lp))return 0;theme();layout();return 0;
  case WM_DISPLAYCHANGE:fitCurrent();layout();return 0;
  case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:theme();layout();return 0;
  case WM_GETMINMAXINFO:{auto p=reinterpret_cast<MINMAXINFO*>(lp);p->ptMinTrackSize=minimumTrack(workArea(MonitorFromWindow(window_,MONITOR_DEFAULTTONEAREST)),dpi_);return 0;}
  case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:{auto dc=reinterpret_cast<HDC>(wp);SetTextColor(dc,ink_);const bool edit=reinterpret_cast<HWND>(lp)==details_;SetBkColor(dc,edit?white_:bg_);return reinterpret_cast<LRESULT>(edit?paper_:ground_);}
  case WM_ERASEBKGND:{RECT r{};GetClientRect(window_,&r);FillRect(reinterpret_cast<HDC>(wp),&r,ground_);return 1;}
  case WM_DRAWITEM:drawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;
  case WM_NOTIFY:{auto n=reinterpret_cast<NMHDR*>(lp);if(n->hwndFrom==list_&&n->code==LVN_GETDISPINFOW){auto info=reinterpret_cast<NMLVDISPINFOW*>(lp);if((info->item.mask&LVIF_TEXT)&&info->item.iItem>=0&&static_cast<std::size_t>(info->item.iItem)<controller_.rows().size()){const auto& row=controller_.rows()[static_cast<std::size_t>(info->item.iItem)];const wchar_t* text=info->item.iSubItem==0?row.label.c_str():info->item.iSubItem==1?row.text.c_str():statusText(row);if(info->item.pszText&&info->item.cchTextMax>0)wcsncpy_s(info->item.pszText,static_cast<std::size_t>(info->item.cchTextMax),text,_TRUNCATE);}return 0;}if(n->hwndFrom==list_&&n->code==LVN_ITEMCHANGED){selected_=ListView_GetNextItem(list_,-1,LVNI_SELECTED);hasSelection_=selected_>=0&&static_cast<std::size_t>(selected_)<controller_.rows().size();if(hasSelection_)selectedField_=controller_.rows()[static_cast<std::size_t>(selected_)].field;SetWindowTextW(details_,controller_.details(selected_<0?std::numeric_limits<std::size_t>::max():static_cast<std::size_t>(selected_)).c_str());return 0;}break;}
  case WM_COMMAND:if(LOWORD(wp)==6){controller_.refresh();update();return 0;}if(LOWORD(wp)==7||LOWORD(wp)==IDCANCEL){hide();return 0;}break;
  case WM_TIMER:if(wp==refreshTimer){controller_.refresh();update();return 0;}if(wp==pollTimer){poll();return 0;}break;
  case WM_CLOSE:hide();return 0;
  case WM_NCDESTROY:{auto w=window_;KillTimer(w,refreshTimer);KillTimer(w,pollTimer);refreshArmed_=pollArmed_=false;window_=nullptr;return DefWindowProcW(w,m,wp,lp);}
 }return DefWindowProcW(window_,m,wp,lp);}
 static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM wp,LPARAM lp){auto self=reinterpret_cast<Panel*>(GetWindowLongPtrW(w,GWLP_USERDATA));if(m==WM_NCCREATE){self=reinterpret_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);self->window_=w;SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}if(!self)return DefWindowProcW(w,m,wp,lp);try{return self->message(m,wp,lp);}catch(const std::bad_alloc&){self->controller_.recordFailure(ERROR_NOT_ENOUGH_MEMORY);}catch(...){self->controller_.recordFailure(ERROR_UNHANDLED_EXCEPTION);}if(self->status_)SetWindowTextW(self->status_,L"Desktop Information failed. Hide or retry Refresh.");self->timers();return m==WM_CREATE?-1:m==WM_NCCREATE?FALSE:0;}
public:
 explicit Panel(Hooks h={}):controller_(h),clipboard_(h.allowClipboard),contrastHook_(std::move(h.highContrast)){}
 Panel(const Panel&)=delete;Panel& operator=(const Panel&)=delete;
 ~Panel(){if(controller_.busy())std::terminate();destroy();if(body_)DeleteObject(body_);if(title_)DeleteObject(title_);if(paper_)DeleteObject(paper_);if(ground_)DeleteObject(ground_);}
 bool create(HWND home){if(window_)return true;WNDCLASSEXW c{sizeof(c)};c.lpfnWndProc=proc;c.hInstance=GetModuleHandleW(nullptr);c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.lpszClassName=L"WaymarkOwnedDesktopInformationPrototype";if(!RegisterClassExW(&c)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
  // An ordinary non-topmost window, lifecycle-owned by Home, not forced above Home by HWND ownership.
  const auto work=workArea(MonitorFromWindow(home,MONITOR_DEFAULTTONEAREST));const auto initial=initialBounds(work,home?ui::windowDpi(home):96);
  if(!CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_CONTROLPARENT,c.lpszClassName,L"Desktop Information — Waymark",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,initial.left,initial.top,initial.right-initial.left,initial.bottom-initial.top,nullptr,nullptr,c.hInstance,this))return false;
  const auto actual=initialBounds(work,dpi_);SetWindowPos(window_,nullptr,actual.left,actual.top,actual.right-actual.left,actual.bottom-actual.top,SWP_NOZORDER|SWP_NOACTIVATE);return true;
 }
 HWND hwnd()const{return window_;}HWND listWindow()const{return list_;}HWND detailsWindow()const{return details_;}UINT dpi()const{return dpi_;}bool highContrast()const{return contrast_;}int lastShowCommand()const{return lastShow_;}Controller& controller(){return controller_;}
 bool clipboardGuardInstalled()const{DWORD_PTR ref=0;return details_&&GetWindowSubclass(details_,guardedEdit,81,&ref);}
 void show(std::uint32_t selected,bool activate){if(!window_)return;controller_.show(selected,activate);if(!controller_.visible())return;update();lastShow_=activate?(IsIconic(window_)?SW_RESTORE:SW_SHOW):SW_SHOWNOACTIVATE;ShowWindow(window_,lastShow_);fitCurrent();if(activate){SetForegroundWindow(window_);SetFocus(list_);}}
 void hide(){controller_.hide();if(window_){ShowWindow(window_,SW_HIDE);}timers();}
 void poll(){if(controller_.poll())update();else timers();}
 bool beginShutdown(){controller_.beginShutdown();if(window_)ShowWindow(window_,SW_HIDE);timers();return controller_.readyToDestroy();}
 bool readyToDestroy()const{return controller_.readyToDestroy();}
 bool destroy(){if(!controller_.readyToDestroy())return false;if(window_)DestroyWindow(window_);return true;}
 bool translate(MSG* msg){if(!window_||!controller_.visible()||!(msg->hwnd==window_||IsChild(window_,msg->hwnd)))return false;if(msg->message==WM_KEYDOWN&&msg->wParam==VK_ESCAPE){hide();return true;}return IsDialogMessageW(window_,msg)!=FALSE;}
};
}
