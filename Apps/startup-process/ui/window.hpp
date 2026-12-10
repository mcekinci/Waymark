#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include "native_ui.hpp"
#include "grouped_list.hpp"
#include "controller.hpp"
#include "layout.hpp"
#include "add_dialog.hpp"
namespace startup_ui {
struct Environment {
 std::function<bool()> highContrast;
 std::function<UINT_PTR(HWND)> armPoll; // optional timer-failure fixture
 std::function<std::optional<NewItem>(HWND)> addDialog; // optional: stands in for the Add startup item window
 std::function<bool()> elevated;
};
// The entries of the More menu.
enum class Item {CopyDetails=1,ShowValues,OpenLocation,CheckFile,StartAutomatic,StartDelayed,StartManual,StartDisabled};
class Window {
 HWND window_=nullptr;std::array<HWND,ControlCount> controls_{};std::unique_ptr<Controller> controller_;
 Environment environment_;std::function<bool(const std::wstring&)> clipboard_;
 bool updating_=false,timer_=false,pollFailed_=false,counted_=false;unsigned sweep_=0;DWORD createError_=0;
 std::vector<std::size_t> rowOf_;std::vector<std::wstring> groupNames_;std::map<std::wstring,bool> collapsed_; // list item -> controller row (NoRow: a "could not be read" line)
 int bannerTone_=0;std::wstring bannerText_;
 static inline int live_=0;
 static constexpr UINT PollTimer=1;static constexpr int Base=100;static constexpr std::size_t NoRow=static_cast<std::size_t>(-1);
 static std::wstring text(HWND w){const int size=GetWindowTextLengthW(w);std::wstring value(static_cast<std::size_t>(size)+1,L'\0');if(size)GetWindowTextW(w,value.data(),size+1);value.resize(static_cast<std::size_t>(size));return value;}
 HWND make(Control id,const wchar_t* type,DWORD style,DWORD ex=0){const auto w=CreateWindowExW(ex,type,L"",WS_CHILD|style,0,0,1,1,window_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(Base+id)),GetModuleHandleW(nullptr),nullptr);if(!w)throw std::bad_alloc{};controls_[id]=w;return w;}
 HWND button(Control id,const wchar_t* label,bool primary=false){const auto w=ui::button(window_,label,Base+id,primary);if(!w)throw std::bad_alloc{};controls_[id]=w;return w;}
 // High contrast comes from Windows; the tests can substitute it.
 void contrast(){if(!environment_.highContrast)return;const bool want=environment_.highContrast();if(want==ui::highContrast)return;ui::highContrast=want;
  if(want){ui::ink=GetSysColor(COLOR_WINDOWTEXT);ui::muted=ui::ink;ui::accent=GetSysColor(COLOR_HIGHLIGHT);ui::ground=ui::white=GetSysColor(COLOR_WINDOW);}
  else{ui::ink=RGB(24,45,63);ui::muted=RGB(71,89,105);ui::accent=RGB(20,83,135);ui::ground=RGB(242,246,249);ui::white=RGB(255,255,255);}
  if(ui::paper)DeleteObject(ui::paper);if(ui::canvas)DeleteObject(ui::canvas);ui::paper=CreateSolidBrush(ui::white);ui::canvas=CreateSolidBrush(ui::ground);}
 void fonts(){if(controls_[Details])SendMessageW(controls_[Details],WM_SETFONT,reinterpret_cast<WPARAM>(ui::captionFont),TRUE);}
 void arm(){if(!controller_->busy()){if(timer_)KillTimer(window_,PollTimer);timer_=false;pollFailed_=false;return;}if(timer_)return;
  timer_=(environment_.armPoll?environment_.armPoll(window_):SetTimer(window_,PollTimer,40,nullptr))!=0;pollFailed_=!timer_;}
 int mode()const{return controller_->view()==View::System?0:static_cast<int>(slot(controller_->view()));}
 void layout(){if(!window_||!controls_[Entries])return;RECT client{};GetClientRect(window_,&client);const int w=MulDiv(client.right,96,static_cast<int>(ui::dpi)),h=MulDiv(client.bottom,96,static_cast<int>(ui::dpi));
  const bool progress=controller_->busy()&&controller_->workingView()==controller_->view();const auto g=geometry(w,h,progress,mode(),controller_->view()==View::System);
  ui::clearCards(window_);if(ui::brandControl)ui::place(ui::brandControl,24,16,40,40);
  for(int n=0;n<ControlCount;++n){const auto& b=g[static_cast<std::size_t>(n)];if(n==Card){if(b.shown)ui::card(window_,b.x,b.y,b.w,b.h);continue;}if(!controls_[n])continue;ShowWindow(controls_[n],b.shown?SW_SHOWNA:SW_HIDE);if(b.shown)ui::place(controls_[n],b.x,b.y,b.w,b.h);}
  {RECT wr{},ri{};GetWindowRect(controls_[Entries],&wr);const int tall=int(wr.bottom-wr.top);int fit=0;bool cut=false;for(int n=0,c=ListView_GetItemCount(controls_[Entries]);n<c;++n)if(ListView_GetItemRect(controls_[Entries],n,&ri,LVIR_BOUNDS)&&ri.top<tall){if(ri.bottom<=tall)fit=std::max(fit,int(ri.bottom));else cut=true;}if(cut&&fit>0)SetWindowPos(controls_[Entries],nullptr,0,0,wr.right-wr.left,fit,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);} // whole rows: no half row at the bottom
  RECT list{};GetClientRect(controls_[Entries],&list);const int width=std::max(4,static_cast<int>(list.right)),state=std::max(ui::d(controller_->startup()?234:110),width*15/100),name=(width-state)*30/100,publisher=(width-state)*22/100;
  ListView_SetColumnWidth(controls_[Entries],0,name);ListView_SetColumnWidth(controls_[Entries],1,publisher);ListView_SetColumnWidth(controls_[Entries],2,width-state-name-publisher);ListView_SetColumnWidth(controls_[Entries],3,state);
  RedrawWindow(window_,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
 }
 // Rebuilds the grouped list from the controller (view, filter or data changed).
 void fill(){if(!window_)return;updating_=true;struct Guard{bool& flag;~Guard(){flag=false;}} guard{updating_};const auto list=controls_[Entries];
  for(std::size_t i=0;i<groupNames_.size();++i)collapsed_[groupNames_[i]]=grouped::collapsed(list,static_cast<int>(i));
  SendMessageW(list,WM_SETREDRAW,FALSE,0);ListView_DeleteAllItems(list);ListView_RemoveAllGroups(list);rowOf_.clear();groupNames_.clear();
  static const wchar_t* const heads[3][4]={{L"Name",L"Publisher",L"Command",L"State"},{L"Name",L"Publisher",L"Path",L"State"},{L"Change",L"When",L"",L"State"}};
  for(int c=0;c<4;++c){LVCOLUMNW col{};col.mask=LVCF_TEXT;col.pszText=const_cast<wchar_t*>(heads[mode()][c]);ListView_SetColumn(list,c,&col);}
  int index=0;const auto add=[&](std::size_t row,const std::wstring& name,const std::wstring& b,const std::wstring& c,const std::wstring& state,int group){LVITEMW item{};item.mask=LVIF_TEXT|LVIF_PARAM|LVIF_GROUPID;item.iItem=index;item.iGroupId=group;item.lParam=static_cast<LPARAM>(row);item.pszText=const_cast<wchar_t*>(name.c_str());
   ListView_InsertItem(list,&item);ListView_SetItemText(list,index,1,const_cast<wchar_t*>(b.c_str()));ListView_SetItemText(list,index,2,const_cast<wchar_t*>(c.c_str()));ListView_SetItemText(list,index,3,const_cast<wchar_t*>(state.c_str()));rowOf_.push_back(row);++index;};
  int id=0;for(const auto& group:controller_->groups()){const bool unread=group.unreadable>0;const auto it=collapsed_.find(group.name);
   grouped::add(list,id,grouped::header(group.name,group.rows.size(),unread?group.unreadable:group.flagged,unread?L"could not be read":L"need attention"),it!=collapsed_.end()&&it->second);groupNames_.push_back(group.name);
   for(const auto row:group.rows)add(row,controller_->cell(row,0),controller_->cell(row,1),controller_->cell(row,2),controller_->cell(row,3),id);
   if(group.rows.empty())add(NoRow,L"Could not read this location",L"",L"",group.unreadableState,id); // an empty group is not drawn, so it keeps one line that says why
   ++id;}
  if(const auto row=controller_->selectedRow()){const auto found=std::find(rowOf_.begin(),rowOf_.end(),*row);if(found!=rowOf_.end())ListView_SetItemState(list,static_cast<int>(found-rowOf_.begin()),LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);}
  SendMessageW(list,WM_SETREDRAW,TRUE,0);InvalidateRect(list,nullptr,TRUE);
 }
 std::wstring summary(int& tone)const{const auto& c=*controller_;const auto bad=c.unreadableCount();const std::wstring trouble=bad?L" \x00B7 Could not read "+c.unreadableLocations():std::wstring{};
  if(!c.scanned()){tone=0;return L"Reading startup items...";}
  const auto total=c.totalCount();
  if(c.view()==View::System){tone=1;if(!c.showingWindowsItems())return std::to_wstring(c.hiddenWindowsCount())+L" Windows items hidden";
   return std::to_wstring(total)+(total==1?L" Windows item":L" Windows items")+L" ("+std::to_wstring(c.disabledCount())+L" disabled)";}
  if(c.view()==View::Locations){tone=bad?2:1;
   std::wstring text=std::to_wstring(total)+(total==1?L" startup item (":L" startup items (")+std::to_wstring(c.disabledCount())+L" disabled)";
   if(c.windowsCount()){
    text+=L" \x00B7 "+std::to_wstring(c.windowsCount());
    text+=c.showingWindowsItems()?L" Windows items on the System tab":L" Windows items hidden";
   }
   return text+trouble;}
  if(c.view()==View::Addons){tone=bad?2:1;return (total?std::to_wstring(total)+(total==1?L" add-on or device found.":L" add-ons and devices found."):std::wstring(L"No add-ons or devices found."))+trouble;}
  tone=bad?2:0;if(!total)return L"No changes yet. Anything you change here can be undone from this page."+trouble;return std::to_wstring(total)+(total==1?L" change saved, ":L" changes saved, ")+std::to_wstring(c.availableCount())+L" can be undone."+trouble;}
 void banner(){const auto& c=*controller_;
  if(pollFailed_){bannerTone_=2;bannerText_=c.closing()?L"Waiting for the worker. Close again when it finishes; the timer is unavailable.":L"Polling timer unavailable. Refresh checks completion; Close remains available.";}
  else if(c.busy()){bannerTone_=0;bannerText_=c.message();}
  else if(const auto message=c.message();!message.empty()){bannerTone_=c.messageTone();bannerText_=message;}
  else bannerText_=summary(bannerTone_);
  InvalidateRect(controls_[Banner],nullptr,FALSE);}
 // Updates everything except the list rows: texts, button states, banner, layout.
 void sync(){if(!window_)return;updating_=true;struct Guard{bool& flag;~Guard(){flag=false;}} guard{updating_};const auto& c=*controller_;const auto view=c.view();const bool ready=!c.closing();
  SetWindowTextW(controls_[Heading],view==View::Locations||view==View::System?L"WayStart":view==View::Addons?L"Add-ons and devices":L"Undo history");
  SetWindowTextW(controls_[Subtitle],view==View::System?L"Windows services and scheduled tasks. These items are read-only.":view==View::Locations?L"Apps, folders, services and tasks that start with Windows.":view==View::Addons?L"Shell add-ons and devices found on this PC. This page only shows them.":L"Every change made here is saved, so you can put it back.");
  if(text(controls_[Filter])!=c.filterText())SetWindowTextW(controls_[Filter],c.filterText().c_str());
  HWND tabs[]={controls_[LocationsTab],controls_[SystemTab],controls_[AddonsTab],controls_[UndoTab]};ui::choose(tabs,4,view==View::Locations?0:view==View::System?1:view==View::Addons?2:3);for(const auto t:tabs)EnableWindow(t,ready);
  EnableWindow(controls_[Filter],ready);EnableWindow(controls_[Refresh],ready);
  EnableWindow(controls_[ShowWindows],ready);SendMessageW(controls_[ShowWindows],BM_SETCHECK,c.showingWindowsItems()?BST_CHECKED:BST_UNCHECKED,0);
  SetWindowTextW(controls_[Details],c.details().c_str());
  const bool undoView=view==View::Undo,deletable=c.canDelete();
  SetWindowTextW(controls_[Toggle],undoView?L"Recheck":c.selectedIsDisabled()?L"Enable":L"Disable");EnableWindow(controls_[Toggle],undoView?(ready&&c.canReconcile()):c.selectedIsDisabled()?c.canEnable():c.canApply());
  EnableWindow(controls_[Add],c.canAdd());
  EnableWindow(controls_[Delete],deletable);if(deletable){SetPropW(controls_[Delete],L"WaymarkPrimary",reinterpret_cast<HANDLE>(1));SetPropW(controls_[Delete],L"WaymarkDanger",reinterpret_cast<HANDLE>(1));}else{RemovePropW(controls_[Delete],L"WaymarkPrimary");RemovePropW(controls_[Delete],L"WaymarkDanger");}InvalidateRect(controls_[Delete],nullptr,FALSE);
  SetWindowTextW(controls_[Undo],c.isCopyResolution()?L"Resolve":L"Restore");EnableWindow(controls_[Undo],c.canUndo());if(c.canUndo())SetPropW(controls_[Undo],L"WaymarkPrimary",reinterpret_cast<HANDLE>(1));else RemovePropW(controls_[Undo],L"WaymarkPrimary");InvalidateRect(controls_[Undo],nullptr,FALSE);
  EnableWindow(controls_[More],ready);EnableWindow(controls_[Close],TRUE);
  const auto shown=c.visibleCount(),total=c.totalCount();const wchar_t* noun=view==View::System?L" Windows items":view==View::Locations?L" startup items":view==View::Addons?L" add-ons and devices":L" changes";
  std::wstring caption=shown==total?std::to_wstring(total):std::to_wstring(shown)+L" of "+std::to_wstring(total);caption+=noun;SetWindowTextW(controls_[Status],caption.c_str());
  arm();banner();layout();InvalidateRect(controls_[Progress],nullptr,FALSE);
 }
 void render(){fill();sync();}
 void copyVisibleSelection(HWND target){if(!clipboard_)return;DWORD start=0,end=0;SendMessageW(target,EM_GETSEL,reinterpret_cast<WPARAM>(&start),reinterpret_cast<LPARAM>(&end));const auto value=text(target);const auto a=std::min<std::size_t>(start,value.size()),b=std::min<std::size_t>(end,value.size());if(b>a)clipboard_(value.substr(a,b-a));}
 // The details box shows values only after Show values; it never cuts or pastes, and Copy only takes what is on screen.
 static LRESULT CALLBACK editGuard(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR id,DWORD_PTR data){auto self=reinterpret_cast<Window*>(data);try{if(m==WM_COPY){self->copyVisibleSelection(w);return 0;}if(m==WM_CUT||m==WM_PASTE||m==WM_CLEAR||m==WM_CONTEXTMENU)return 0;if(m==WM_KEYDOWN&&((GetKeyState(VK_CONTROL)&0x8000)&&(a=='C'||a==VK_INSERT))){self->copyVisibleSelection(w);return 0;}if(m==WM_CHAR&&(a==3||a==22||a==24))return 0;if(m==WM_NCDESTROY)RemoveWindowSubclass(w,editGuard,id);}catch(...){self->controller_->recordFailure(Error::Worker);}return DefSubclassProc(w,m,a,b);}
 void drawProgress(DRAWITEMSTRUCT* item){progress_card::Card card;card.title=controller_->committed()?L"Finishing the change - waiting for Windows to confirm":controller_->reading()?(controller_->inspecting()?L"Checking the program file":L"Reading startup items"):L"Saving an undo record and making the change";card.detail=controller_->message();card.indeterminate=true;card.sweep=static_cast<int>(sweep_%1000);
  ui::buffered(item,[&](DRAWITEMSTRUCT* d){HBRUSH brush=CreateSolidBrush(ui::white);FillRect(d->hDC,&d->rcItem,brush);DeleteObject(brush);progress_card::draw(d->hDC,d->rcItem,card,ui::progressStyle());});}
 void controls(){
  SetPropW(window_,L"WaymarkCanvas",reinterpret_cast<HANDLE>(1));ui::init(window_);contrast();ui::surface(window_);
  controls_[Heading]=ui::canvasText(window_,L"WayStart",Base+Heading,ui::title);controls_[Subtitle]=ui::canvasText(window_,L"",Base+Subtitle);ui::secondary(controls_[Subtitle]);
  make(Banner,L"STATIC",WS_VISIBLE|SS_OWNERDRAW);
  button(LocationsTab,L"Startup items");button(SystemTab,L"System");button(AddonsTab,L"Add-ons and devices");button(UndoTab,L"Undo history");
  controls_[Refresh]=ui::glyphButton(window_,L"Refresh",Base+Refresh,0xE72C);
  make(Filter,L"EDIT",WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL);ui::field(controls_[Filter]);SendMessageW(controls_[Filter],WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);SendMessageW(controls_[Filter],EM_SETLIMITTEXT,256,0);ui::cue(controls_[Filter],L"Find a startup item");
  const auto showWindows=make(ShowWindows,L"BUTTON",WS_TABSTOP|BS_AUTOCHECKBOX);
  SetWindowTextW(showWindows,L"Show Windows items");SendMessageW(showWindows,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);ui::toggle(showWindows);
  make(Entries,WC_LISTVIEWW,WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS);const auto list=controls_[Entries];
  ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);SendMessageW(list,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);ui::modern(list);grouped::enable(list);
  for(int c=0;c<4;++c){LVCOLUMNW col{};col.mask=LVCF_TEXT|LVCF_WIDTH;col.cx=120;col.pszText=const_cast<wchar_t*>(L"");ListView_InsertColumn(list,c,&col);}ui::polishList(list);
  make(Details,L"EDIT",WS_VISIBLE|WS_TABSTOP|ES_READONLY|ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL);ui::plain(controls_[Details]);SendMessageW(controls_[Details],EM_SETLIMITTEXT,0x7ffffffe,0);SetWindowSubclass(controls_[Details],editGuard,1,reinterpret_cast<DWORD_PTR>(this));ui::autoScroll(controls_[Details]);ui::modern(controls_[Details]);fonts();
  make(Progress,L"STATIC",SS_OWNERDRAW);
  controls_[Status]=ui::canvasText(window_,L"",Base+Status,ui::captionFont);ui::secondary(controls_[Status]);
  controls_[Add]=ui::glyphButton(window_,L"Add item",Base+Add,0xE710);button(Toggle,L"Disable");button(More,L"More");button(Delete,L"Delete");button(Undo,L"Restore");button(Close,L"Close");
 }
 bool enabled(Item item)const{const auto& c=*controller_;const bool ready=!c.closing();switch(item){
  case Item::CopyDetails:return ready&&c.selectedRow()&&c.hasClipboard();
  case Item::ShowValues:return ready&&c.selectedRow();
  case Item::OpenLocation:return ready&&c.hasLocation();
  case Item::CheckFile:return ready&&c.canInspect();
  default:{const auto kind=c.selectedKind();return c.canApply()&&kind&&*kind==3;}}}
 void more(){const HMENU menu=CreatePopupMenu(),start=startupView(controller_->view())?CreatePopupMenu():nullptr;if(!menu||(startupView(controller_->view())&&!start)){if(menu)DestroyMenu(menu);if(start)DestroyMenu(start);return;}
  const auto entry=[&](HMENU into,Item item,const wchar_t* label){AppendMenuW(into,MF_STRING|(enabled(item)?0:MF_GRAYED),static_cast<UINT_PTR>(item),label);};
  entry(menu,Item::CopyDetails,L"Copy details");entry(menu,Item::ShowValues,controller_->revealed()?L"Hide values":L"Show values");entry(menu,Item::OpenLocation,L"Open location");entry(menu,Item::CheckFile,controller_->isServiceSelection()?L"Check service":L"Check file");
  if(start){entry(start,Item::StartAutomatic,L"Automatic");entry(start,Item::StartDelayed,L"Automatic (delayed)");entry(start,Item::StartManual,L"Manual");entry(start,Item::StartDisabled,L"Disabled");
   AppendMenuW(menu,MF_STRING|MF_POPUP|(enabled(Item::StartManual)?0:MF_GRAYED),reinterpret_cast<UINT_PTR>(start),L"Set start type");}
  RECT r{};GetWindowRect(controls_[More],&r);const int chosen=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTALIGN|TPM_BOTTOMALIGN,r.right,r.top,0,window_,nullptr);DestroyMenu(menu); // the submenu goes with its parent
  if(chosen)run(static_cast<Item>(chosen));}
 void addClicked(){if(!controller_->canAdd())return;AddOptions options;options.allUsersAvailable=environment_.elevated?environment_.elevated():ui::elevated();const auto controller=controller_.get();options.nameTaken=[controller](const std::wstring& name,bool all){return controller->nameTaken(name,all);};
  const auto item=environment_.addDialog?environment_.addDialog(window_):AddDialog::run(window_,options);if(item)controller_->addItem(*item);render();}
 LRESULT message(UINT m,WPARAM a,LPARAM b){switch(m){
  case WM_CREATE:controls();counted_=true;++live_;render();return 0;
  case WM_SIZE:layout();return 0;
  case WM_DPICHANGED:ui::changeDpi(window_,a,b);contrast();fonts();layout();return 0;
  case WM_THEMECHANGED:case WM_SETTINGCHANGE:case WM_SYSCOLORCHANGE:ui::changeDpi(window_,MAKELONG(ui::dpi,ui::dpi),0);contrast();fonts();layout();RedrawWindow(window_,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);return 0;
  case WM_GETMINMAXINFO:{auto info=reinterpret_cast<MINMAXINFO*>(b);RECT work{};info->ptMinTrackSize={ui::d(640),ui::d(560)};if(ui::workArea(window_,work)){info->ptMinTrackSize.x=std::min(info->ptMinTrackSize.x,work.right-work.left);info->ptMinTrackSize.y=std::min(info->ptMinTrackSize.y,work.bottom-work.top);}return 0;}
  case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
  case WM_DRAWITEM:{const auto item=reinterpret_cast<DRAWITEMSTRUCT*>(b);
   if(item->CtlID==static_cast<UINT>(Base+Banner)){ui::buffered(item,[this](DRAWITEMSTRUCT* d){
    const auto note=bannerText_.find(L" \x00B7 Could not read ");
    const int band=note==std::wstring::npos?0:ui::d(23);
    ui::banner(d->hDC,d->rcItem,bannerTone_,bannerText_.substr(0,note),ui::tokenColor(ui::ground,COLOR_WINDOW),band);
    if(band){
     RECT text=d->rcItem;text.left+=ui::d(50);text.right-=ui::d(12);text.top+=band;
     const auto font=SelectObject(d->hDC,ui::body);SetBkMode(d->hDC,TRANSPARENT);SetTextColor(d->hDC,ui::ink);
     DrawTextW(d->hDC,bannerText_.c_str()+note+3,-1,&text,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
     SelectObject(d->hDC,font);
    }
   });return TRUE;}
   if(item->CtlID==static_cast<UINT>(Base+Progress)){drawProgress(item);return TRUE;}
   if(ui::drawButton(b))return TRUE;break;}
  case WM_NOTIFY:{LRESULT result=0;if(ui::customDraw(b,result))return result;
   auto hdr=reinterpret_cast<NMHDR*>(b);if(hdr->hwndFrom!=controls_[Entries])break;
   if(grouped::emptyText(b,result,controls_[Entries],controller_->view()==View::System&&!controller_->showingWindowsItems()?L"Turn on Show Windows items to see this list.":startupView(controller_->view())?(controller_->filterText().empty()?(controller_->scanned()?L"No startup items were found.":L"Reading startup items..."):L"No startup items match your search."):controller_->view()==View::Addons?L"No add-ons or devices were found.":L"No changes have been made here yet."))return result;
   if(grouped::drawStatus(b,result,controls_[Entries],3,[this](int row){return row>=0&&static_cast<std::size_t>(row)<rowOf_.size()?(rowOf_[static_cast<std::size_t>(row)]==NoRow?-1:controller_->tone(rowOf_[static_cast<std::size_t>(row)])):-1;}))return result;
   if(hdr->code==LVN_ITEMCHANGED&&!updating_){const auto change=reinterpret_cast<NMLISTVIEW*>(b);if(change->iItem>=0&&static_cast<std::size_t>(change->iItem)<rowOf_.size()&&(change->uChanged&LVIF_STATE)&&(change->uNewState&LVIS_SELECTED)&&!(change->uOldState&LVIS_SELECTED)&&rowOf_[static_cast<std::size_t>(change->iItem)]!=NoRow){controller_->select(rowOf_[static_cast<std::size_t>(change->iItem)]);sync();}return 0;}
   break;}
  case WM_COMMAND:{if(updating_)return 0;const int id=LOWORD(a)-Base,event=HIWORD(a);if(id==Filter&&event==EN_CHANGE){controller_->setFilter(text(controls_[Filter]));render();return 0;}if(event!=BN_CLICKED)return 0;
   if(id>=LocationsTab&&id<=UndoTab){controller_->setView(id==LocationsTab?View::Locations:id==SystemTab?View::System:id==AddonsTab?View::Addons:View::Undo);render();return 0;}
   switch(id){
   case ShowWindows:controller_->showWindowsItems(SendMessageW(controls_[ShowWindows],BM_GETCHECK,0,0)==BST_CHECKED);render();break;
   case Refresh:pulse();if(window_){controller_->refresh();render();}break;
   case Toggle:if(controller_->view()==View::Undo)controller_->reconcile();else controller_->action(controller_->selectedIsDisabled()?startup_core::Action::Enable:startup_core::Action::Disable);render();break;
   case Delete:controller_->action(startup_core::Action::DeleteEntry);render();break;
   case Undo:controller_->undo();render();break;
   case Add:addClicked();break;
   case More:more();break;
   case Close:SendMessageW(window_,WM_CLOSE,0,0);break;}
   return 0;}
  case WM_TIMER:if(a==PollTimer){sweep_=(sweep_+23)%1000;pulse();if(window_)InvalidateRect(controls_[Progress],nullptr,FALSE);return 0;}break;
  case WM_CLOSE:pulse();if(window_){if(controller_->requestClose())DestroyWindow(window_);else render();}return 0;
  case WM_NCDESTROY:{const auto w=window_;KillTimer(w,PollTimer);timer_=false;window_=nullptr;if(counted_){counted_=false;if(--live_==0)ui::cleanup();}return DefWindowProcW(w,m,a,b);}
 }return DefWindowProcW(window_,m,a,b);}
 static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){auto self=reinterpret_cast<Window*>(GetWindowLongPtrW(w,GWLP_USERDATA));if(m==WM_NCCREATE){self=reinterpret_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams);self->window_=w;SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}if(!self)return DefWindowProcW(w,m,a,b);
  if(LRESULT painted=0;self->window_&&ui::paintSurface(w,m,painted))return painted;
  try{return self->message(m,a,b);}catch(const std::bad_alloc&){if(self->controller_)self->controller_->recordFailure(Error::Allocation);}catch(...){if(self->controller_)self->controller_->recordFailure(Error::Worker);}if(self->controls_[Banner]){self->bannerTone_=3;self->bannerText_=L"WayStart hit a problem. The list was kept. Close it or try Refresh.";InvalidateRect(self->controls_[Banner],nullptr,FALSE);}return m==WM_CREATE?-1:m==WM_NCCREATE?FALSE:0;}
public:
 Window()=default;Window(const Window&)=delete;Window& operator=(const Window&)=delete;
 ~Window(){if(controller_&&controller_->busy())std::terminate();if(window_)DestroyWindow(window_);}
 bool create(const Hooks& hooks={},const Environment& environment={},HWND owner=nullptr)noexcept{try{if(window_)return true;controller_=std::make_unique<Controller>(hooks);environment_=environment;clipboard_=hooks.clipboard;INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES};InitCommonControlsEx(&cc);WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=proc;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(wc.hInstance,MAKEINTRESOURCEW(1));wc.lpszClassName=L"Waymark.Startup.NativePrototype";if(!RegisterClassW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS){createError_=GetLastError();return false;}
   if(!CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,L"WayStart",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,960,720,owner,nullptr,wc.hInstance,this)){createError_=GetLastError();return false;}ui::initialSize(window_,960,720,ui::dpi);layout();return true;
  }catch(const std::bad_alloc&){createError_=ERROR_NOT_ENOUGH_MEMORY;}catch(...){createError_=ERROR_UNHANDLED_EXCEPTION;}return false;}
 HWND hwnd()const{return window_;}HWND control(Control id)const{return controls_[id];}Controller& controller(){return *controller_;}HFONT bodyFont()const{return ui::body;}UINT dpi()const{return ui::dpi;}DWORD createError()const{return createError_;}bool highContrast()const{return ui::highContrast;}
 const std::wstring& bannerText()const{return bannerText_;}int bannerTone()const{return bannerTone_;}
 void show(){if(window_)ShowWindow(window_,SW_SHOW);}void refresh(){controller_->refresh();render();}
 void pulse(){if(!window_)return;const bool changed=controller_->poll();if(controller_->closing()&&controller_->readyToDestroy()){DestroyWindow(window_);return;}if(changed)render();else{arm();banner();}}
 bool menuEnabled(Item item)const{return enabled(item);}
 // The More menu entries, callable without opening the menu.
 void run(Item item){switch(item){
  case Item::CopyDetails:controller_->copy();break;
  case Item::ShowValues:controller_->reveal(!controller_->revealed());break;
  case Item::OpenLocation:controller_->openLocation();break;
  case Item::CheckFile:controller_->inspectSelected();break;
  default:{const int kind=static_cast<int>(item)-static_cast<int>(Item::StartAutomatic);controller_->action(startup_core::Action::ServiceStart,kind<2?startup_core::Start::Automatic:kind==2?startup_core::Start::Manual:startup_core::Start::Disabled,kind==1);}}
  render();}
 void add(){addClicked();}
 bool translate(MSG* msg){if(!window_)return false;if(msg->message==WM_KEYDOWN&&(msg->hwnd==window_||IsChild(window_,msg->hwnd))){if(msg->wParam==VK_ESCAPE){if(controller_->busy()){controller_->cancel();render();}else SendMessageW(window_,WM_CLOSE,0,0);return true;}if(msg->wParam==VK_F5){SendMessageW(window_,WM_COMMAND,MAKEWPARAM(Base+Refresh,BN_CLICKED),0);return true;}}return IsDialogMessageW(window_,msg)!=FALSE;}
};
}
