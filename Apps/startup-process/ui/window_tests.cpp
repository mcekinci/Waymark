#include "window.hpp"
#include "fixture_data.hpp"
#include <cstdio>
#include <thread>
using namespace startup_ui;
static int failures=0;
#define CHECK(x) do{if(!(x)){std::printf("FAIL %d: %s\n",__LINE__,#x);++failures;}}while(false)
static void click(Window& w,Control id){SendMessageW(w.hwnd(),WM_COMMAND,MAKEWPARAM(100+id,BN_CLICKED),reinterpret_cast<LPARAM>(w.control(id)));}
static std::wstring value(HWND w){std::wstring text(static_cast<std::size_t>(GetWindowTextLengthW(w))+1,L'\0');GetWindowTextW(w,text.data(),static_cast<int>(text.size()));text.resize(wcslen(text.c_str()));return text;}
static void drain(Window& w){for(unsigned i=0;w.hwnd()&&w.controller().busy()&&i<3000;++i){w.pulse();Sleep(1);}CHECK(!w.controller().busy());}
static void client(Window& w,int width,int height,UINT dpi){RECT outer{},inner{};GetWindowRect(w.hwnd(),&outer);GetClientRect(w.hwnd(),&inner);outer.right=outer.left+MulDiv(width,static_cast<int>(dpi),96)+(outer.right-outer.left-inner.right);outer.bottom=outer.top+MulDiv(height,static_cast<int>(dpi),96)+(outer.bottom-outer.top-inner.bottom);SendMessageW(w.hwnd(),WM_DPICHANGED,MAKELONG(dpi,dpi),reinterpret_cast<LPARAM>(&outer));}
static bool tidy(Window& w){RECT clientRect{};GetClientRect(w.hwnd(),&clientRect);std::vector<RECT> seen;
 for(int n=0;n<ControlCount;++n){const auto child=w.control(static_cast<Control>(n));if(!child||!(GetWindowLongPtrW(child,GWL_STYLE)&WS_VISIBLE))continue;RECT r{};GetWindowRect(child,&r);MapWindowPoints(nullptr,w.hwnd(),reinterpret_cast<POINT*>(&r),2);
  if(r.left<0||r.top<0||r.right>clientRect.right+1||r.bottom>clientRect.bottom+1||r.right<=r.left||r.bottom<=r.top)return false;for(const auto& other:seen){RECT intersection{};if(IntersectRect(&intersection,&r,&other))return false;}seen.push_back(r);
 }return true;
}
static std::wstring cellText(HWND list,int row,int column){wchar_t text[256]{};ListView_GetItemText(list,row,column,text,256);return text;}
static std::wstring groupHeader(HWND list,int id){wchar_t text[256]{};LVGROUP g{};g.cbSize=sizeof(g);g.mask=LVGF_HEADER;g.pszHeader=text;g.cchHeader=256;ListView_GetGroupInfo(list,id,&g);return text;}
static int rowNamed(HWND list,const wchar_t* name){for(int i=0;i<ListView_GetItemCount(list);++i)if(cellText(list,i,0)==name)return i;return -1;}
static bool shown(HWND w){return (GetWindowLongPtrW(w,GWL_STYLE)&WS_VISIBLE)!=0;}
struct ThrowCopy {std::shared_ptr<bool> enabled;explicit ThrowCopy(std::shared_ptr<bool> p):enabled(std::move(p)){}ThrowCopy(const ThrowCopy& old):enabled(old.enabled){if(*enabled)throw 9;}Inventory operator()(const std::shared_ptr<Operation>&)const{return syntheticInventory();}};
int main(){
 SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);ui::awareness();
 Window inert;CHECK(inert.create());inert.refresh();CHECK(inert.controller().error(View::Locations)==Error::NotConnected&&!inert.controller().busy());CHECK(inert.bannerTone()==2&&inert.bannerText().find(L"not connected")!=std::wstring::npos);SendMessageW(inert.control(Details),WM_COPY,0,0);SendMessageW(inert.control(Filter),WM_COPY,0,0);SendMessageW(inert.hwnd(),WM_CLOSE,0,0);CHECK(!inert.hwnd());
 auto throwing=std::make_shared<bool>(false);Hooks bad;bad.inventory=ThrowCopy(throwing);*throwing=true;Window failed;CHECK(!failed.create(bad)&&failed.createError()==ERROR_UNHANDLED_EXCEPTION&&!failed.hwnd());
 auto data=syntheticInventory();unsigned writes=0,questions=0,copies=0,adds=0;std::wstring copied;Hooks hooks;hooks.inventory=[&](const std::shared_ptr<Operation>&){return data;};hooks.confirm=[&](const std::wstring& text){++questions;CHECK(text.find(L"REG")!=std::wstring::npos||text.find(L"Raw")!=std::wstring::npos||text.find(L"raw")!=std::wstring::npos);return true;};hooks.clipboard=[&](const std::wstring& text){++copies;copied=text;return true;};hooks.confirmClose=[](const std::wstring&){return true;};
 hooks.apply=[&](const startup_core::ReviewPlan& plan,std::uint64_t,const std::shared_ptr<Operation>& op){++writes;CHECK(op->beginCommit());data.entries[0].snapshot.raw=plan.intended;return Result{Outcome::AppliedVerified,L"Synthetic backend verified the change",data};};hooks.restore=[&](const Recovery& record,const std::shared_ptr<Operation>& op){++writes;CHECK(record.id==0x200000001ull&&record.revision==9&&op->beginCommit());data.recovery[0].state=RecoveryState::Applied;return Result{Outcome::AppliedVerified,L"Synthetic recovery verified",data};};
 NewItem offered{L"Brand new",L"C:/tool.exe",L"/quiet",false},received;hooks.add=[&](const NewItem& item,const std::shared_ptr<Operation>& op){++adds;received=item;CHECK(op->beginCommit());return Result{Outcome::AppliedVerified,L"Synthetic add verified",data};};
 bool hc=false,admin=false,dialogShown=false;Environment environment;environment.highContrast=[&]{return hc;};environment.elevated=[&]{return admin;};environment.addDialog=[&](HWND owner)->std::optional<NewItem>{dialogShown=IsWindow(owner)!=FALSE;return offered;};
 Window w;CHECK(w.create(hooks,environment));w.refresh();drain(w);const auto list=w.control(Entries);
 // 2 entries in one group plus one line for the location that could not be read (the deliberate change from the old flat list)
 CHECK(w.controller().visibleCount()==2&&ListView_GetItemCount(list)==3&&ListView_GetGroupCount(list)==2);CHECK(groupHeader(list,1).find(L"could not be read")!=std::wstring::npos);CHECK(w.bannerTone()==2&&w.bannerText().find(L"Could not read Machine Run64")!=std::wstring::npos);
 ListView_SetItemState(list,0,LVIS_SELECTED,LVIS_SELECTED);CHECK(IsWindowEnabled(w.control(Toggle))&&value(w.control(Toggle))==L"Disable");CHECK(value(w.control(Details)).find(L"hidden")!=std::wstring::npos);
 CHECK(w.menuEnabled(Item::ShowValues)&&w.menuEnabled(Item::CopyDetails)&&!w.menuEnabled(Item::OpenLocation)&&!w.menuEnabled(Item::StartManual));w.run(Item::ShowValues);CHECK(value(w.control(Details)).find(L" tail")!=std::wstring::npos);w.run(Item::CopyDetails);CHECK(copies==1&&copied.find(L"after")!=std::wstring::npos&&copied.find(wchar_t(0))==std::wstring::npos);
 SendMessageW(w.control(Details),EM_SETSEL,0,4);SendMessageW(w.control(Details),WM_COPY,0,0);CHECK(copies==2&&copied==L"Same");SetWindowTextW(w.control(Filter),L"NOT FOUND");CHECK(ListView_GetItemCount(list)==0&&!IsWindowEnabled(w.control(Toggle)));SetWindowTextW(w.control(Filter),L"SAME NAME");CHECK(w.controller().visibleCount()==2);SetWindowTextW(w.control(Filter),L"");CHECK(ListView_GetItemCount(list)==3);
 click(w,Toggle);drain(w);CHECK(writes==1&&questions==1&&w.bannerTone()==1);
 // Add startup item: the window hands the dialog result to the add hook and reports the outcome
 CHECK(IsWindowEnabled(w.control(Add)));click(w,Add);drain(w);CHECK(dialogShown&&adds==1&&received.name==L"Brand new"&&received.program==L"C:/tool.exe"&&!received.allUsers&&w.bannerTone()==1);
 click(w,AddonsTab);CHECK(ListView_GetItemCount(list)==1&&!IsWindowEnabled(w.control(Toggle))&&!shown(w.control(Toggle))&&!shown(w.control(Add)));ListView_SetItemState(list,0,LVIS_SELECTED,LVIS_SELECTED);CHECK(value(w.control(Details)).find(L"Full addon detail")!=std::wstring::npos);
 click(w,UndoTab);ListView_SetItemState(list,0,LVIS_SELECTED,LVIS_SELECTED);CHECK(IsWindowEnabled(w.control(Undo))&&value(w.control(Toggle))==L"Recheck"&&value(w.control(Undo))==L"Restore");click(w,Undo);drain(w);CHECK(writes==2&&!IsWindowEnabled(w.control(Undo)));
 data.recovery[0].state=RecoveryState::Incomplete;data.recovery[0].resolveCopy=true;
 w.refresh();drain(w);ListView_SetItemState(list,0,LVIS_SELECTED,LVIS_SELECTED);
 CHECK(IsWindowEnabled(w.control(Undo))&&value(w.control(Undo))==L"Resolve");
 click(w,LocationsTab);for(UINT dpi:{96u,120u,144u,192u})for(int width:{640,800,1000})for(int height:{560,640,760}){client(w,width,height,dpi);CHECK(tidy(w));LOGFONTW font{};CHECK(GetObjectW(w.bodyFont(),sizeof(font),&font)&&font.lfHeight==-MulDiv(14,static_cast<int>(dpi),96));}hc=true;SendMessageW(w.hwnd(),WM_THEMECHANGED,0,0);CHECK(w.highContrast()&&(GetWindowLongPtrW(w.control(Close),GWL_STYLE)&BS_TYPEMASK)==BS_OWNERDRAW);CHECK(tidy(w));hc=false;SendMessageW(w.hwnd(),WM_THEMECHANGED,0,0);CHECK(!w.highContrast());
 // The Add startup item window: checks the input, keeps All users for administrators, and returns what was typed
 {wchar_t self[MAX_PATH]{};GetModuleFileNameW(nullptr,self,MAX_PATH);AddOptions options;options.nameTaken=[](const std::wstring& name,bool){return name==L"Taken";};AddDialog dialog;CHECK(dialog.create(w.hwnd(),options)&&dialog.hwnd());
  CHECK(!dialog.allUsersChoiceEnabled()&&dialog.chipShown());dialog.press(106);dialog.set(AddDialog::Name,L"");dialog.press(IDOK);CHECK(!dialog.result()&&dialog.problem().find(L"name")!=std::wstring::npos);
  dialog.set(AddDialog::Name,L"Taken");dialog.set(AddDialog::Program,self);dialog.press(IDOK);CHECK(!dialog.result()&&dialog.problem().find(L"already exists")!=std::wstring::npos);
  dialog.set(AddDialog::Name,L"New one");dialog.set(AddDialog::Program,L"C:/definitely/missing/program.exe");dialog.press(IDOK);CHECK(!dialog.result()&&dialog.problem().find(L"cannot find")!=std::wstring::npos);
  dialog.set(AddDialog::Program,std::wstring(L"\"")+self+L"\"");dialog.set(AddDialog::Arguments,L"/quiet");dialog.press(IDOK);CHECK(dialog.result()&&dialog.finished()&&dialog.result()->name==L"New one"&&dialog.result()->program==self&&dialog.result()->arguments==L"/quiet"&&!dialog.result()->allUsers);
  AddOptions elevated=options;elevated.allUsersAvailable=true;AddDialog second;CHECK(second.create(w.hwnd(),elevated)&&second.allUsersChoiceEnabled()&&!second.chipShown());second.press(106);second.set(AddDialog::Name,L"Everyone");second.set(AddDialog::Program,self);second.press(IDOK);CHECK(second.result()&&second.result()->allUsers);
  AddDialog cancelled;CHECK(cancelled.create(w.hwnd(),options));cancelled.press(IDCANCEL);CHECK(cancelled.finished()&&!cancelled.result());}
 Window second;CHECK(second.create({},environment));const auto retained=w.bodyFont();SendMessageW(second.hwnd(),WM_CLOSE,0,0);LOGFONTW font{};CHECK(GetObjectW(retained,sizeof(font),&font)!=0);CHECK(GetNextDlgTabItem(w.hwnd(),w.control(Filter),FALSE)==w.control(Entries));MSG f5{};f5.hwnd=w.control(Entries);f5.message=WM_KEYDOWN;f5.wParam=VK_F5;CHECK(w.translate(&f5));drain(w);SendMessageW(w.hwnd(),WM_CLOSE,0,0);CHECK(!w.hwnd());
 // Grouped list on the fuller preview data: five groups, state pills, publisher, banner summary
 {auto preview=previewInventory();Hooks h;h.inventory=[&](const std::shared_ptr<Operation>&){return preview;};h.apply=[](const startup_core::ReviewPlan&,std::uint64_t,const std::shared_ptr<Operation>&){return Result{};};Window g;CHECK(g.create(h));g.refresh();drain(g);const auto view=g.control(Entries);
  CHECK(ListView_GetItemCount(view)==14&&ListView_GetGroupCount(view)==5&&groupHeader(view,0).find(L"Apps for this user")==0&&groupHeader(view,1).find(L"1 could not be read")!=std::wstring::npos&&groupHeader(view,2).find(L"Startup folders")==0&&groupHeader(view,3).find(L"Services")==0&&groupHeader(view,4).find(L"Scheduled tasks")==0);
  CHECK(g.bannerText()==L"14 startup items (3 disabled) \x00B7 3 Windows items hidden \x00B7 Could not read Machine RunOnce / 64-bit"&&g.bannerTone()==2);
  const int discord=rowNamed(view,L"Discord"),onedrive=rowNamed(view,L"Spotify");CHECK(discord>=0&&onedrive>=0&&rowNamed(view,L"OneDrive")>=0&&rowNamed(view,L"RtkAudUService")>=0&&rowNamed(view,L"SecurityHealth")>=0&&cellText(view,discord,3)==L"Disabled"&&cellText(view,onedrive,3)==L"Enabled"&&cellText(view,onedrive,1)==L"Spotify AB"&&cellText(view,onedrive,2).find(L"Spotify.exe")!=std::wstring::npos);
  ListView_SetItemState(view,discord,LVIS_SELECTED,LVIS_SELECTED);CHECK(value(g.control(Toggle))==L"Enable"&&IsWindowEnabled(g.control(Delete))&&GetPropW(g.control(Delete),L"WaymarkPrimary")&&GetPropW(g.control(Delete),L"WaymarkDanger"));
  ListView_SetItemState(view,onedrive,LVIS_SELECTED,LVIS_SELECTED);CHECK(value(g.control(Toggle))==L"Disable");CHECK(!IsWindowEnabled(g.control(Add))); // no add hook on this window
  CHECK(GetPropW(g.control(LocationsTab),L"WaymarkSelected")&&!GetPropW(g.control(LocationsTab),L"WaymarkPrimary")&&!GetPropW(g.control(AddonsTab),L"WaymarkSelected"));
  click(g,UndoTab);ListView_SetItemState(view,0,LVIS_SELECTED,LVIS_SELECTED);const auto undoKey=g.controller().selectedKey();
  click(g,SystemTab);CHECK(ListView_GetItemCount(view)==0&&shown(g.control(ShowWindows))&&g.bannerText()==L"3 Windows items hidden");
  CHECK(SendMessageW(g.control(ShowWindows),BM_GETCHECK,0,0)==BST_UNCHECKED&&GetPropW(g.control(ShowWindows),L"WaymarkToggle"));
  SendMessageW(g.control(ShowWindows),BM_CLICK,0,0);
  const int service=rowNamed(view,L"Windows Trigger Service");
  CHECK(ListView_GetItemCount(view)==3&&service>=0&&rowNamed(view,L"SecurityHealth")<0&&rowNamed(view,L"Acme Update Service")<0);
  CHECK(g.bannerText()==L"3 Windows items (1 disabled)"&&cellText(view,service,3)==L"Started by Windows when needed");
  ListView_SetItemState(view,service,LVIS_SELECTED,LVIS_SELECTED);
  CHECK(!IsWindowEnabled(g.control(Toggle))&&!g.menuEnabled(Item::StartManual));
  SendMessageW(g.control(ShowWindows),BM_CLICK,0,0);CHECK(ListView_GetItemCount(view)==0);
  SendMessageW(g.control(ShowWindows),BM_CLICK,0,0);
  CHECK(ListView_GetNextItem(view,-1,LVNI_SELECTED)==rowNamed(view,L"Windows Trigger Service"));
  for(UINT dpi:{96u,144u}){client(g,640,560,dpi);CHECK(tidy(g));}
  click(g,LocationsTab);
  CHECK(ListView_GetNextItem(view,-1,LVNI_SELECTED)==rowNamed(view,L"Spotify")&&g.bannerText()==L"14 startup items (3 disabled) \x00B7 3 Windows items on the System tab \x00B7 Could not read Machine RunOnce / 64-bit");
  click(g,UndoTab);CHECK(ListView_GetItemCount(view)==1&&g.controller().availableCount()==1&&g.controller().selectedKey()==undoKey);
  SendMessageW(g.hwnd(),WM_CLOSE,0,0);CHECK(!g.hwnd());}
 std::promise<void> entered,release;auto gate=release.get_future().share();auto started=entered.get_future();bool allowClose=false;Hooks gated;gated.inventory=[&](const std::shared_ptr<Operation>& op){entered.set_value();gate.wait();CHECK(op->cancelled());return syntheticInventory();};gated.confirmClose=[&](const std::wstring&){return allowClose;};Environment noTimer;noTimer.armPoll=[](HWND)->UINT_PTR{return 0;};Window waiting;CHECK(waiting.create(gated,noTimer));waiting.refresh();CHECK(started.wait_for(std::chrono::seconds(3))==std::future_status::ready);CHECK(waiting.bannerText().find(L"timer unavailable")!=std::wstring::npos);SendMessageW(waiting.hwnd(),WM_CLOSE,0,0);CHECK(waiting.hwnd()&&!waiting.controller().closing());allowClose=true;SendMessageW(waiting.hwnd(),WM_CLOSE,0,0);CHECK(waiting.hwnd()&&waiting.controller().closing()&&IsWindowEnabled(waiting.control(Close)));release.set_value();for(unsigned i=0;waiting.hwnd()&&i<3000;++i){waiting.pulse();Sleep(1);}CHECK(!waiting.hwnd());
 std::printf("%s native Startup UI (%d failures)\n",failures?"FAIL":"PASS",failures);return failures?1:0;
}
