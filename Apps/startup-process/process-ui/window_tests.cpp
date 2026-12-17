#include "window.hpp"
#include "fixture_data.hpp"
#include <cassert>
#include <atomic>
#include <iostream>
#include <chrono>
#include <thread>
using namespace processes_ui;
static void drain(Window& w){const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(10);while(w.controller().busy()&&std::chrono::steady_clock::now()<end){w.pulse();std::this_thread::sleep_for(std::chrono::milliseconds(1));}assert(!w.controller().busy());}
int main(){ui::awareness();unsigned calls=0;std::atomic<unsigned> signatureReads{0};std::wstring copied;Hooks hooks;hooks.sample=[&](const auto&){return syntheticSample(++calls);};hooks.clipboard=[&](const std::wstring& text){copied=text;return true;};hooks.details=syntheticDetails;hooks.search=[](const auto& targets,bool limited,auto scope,const auto& query,const auto& op){
 return searchSnapshot(targets,limited,scope,query,op,[](auto id,auto selected,const auto& control){
  return syntheticDetails(id,searchPane(selected),control);
 });
 };hooks.confirmClose=[](const auto&){return true;};Environment env;env.extras=[](){return syntheticExtras(1);};env.trust=[&](const auto& path){++signatureReads;return syntheticTrust(path);};Window w;assert(w.create(hooks,env)&&w.clipboardGuardInstalled());w.refresh();drain(w);assert(w.controller().count()==8&&!w.controller().canEnd());/* All processes opens on its sections: line 0 is the Apps header (Waymark.exe and the window that hangs), so the first process is line 1 */for(unsigned attempt=0;attempt<100&&!(w.controller().line(0)&&w.controller().line(0)->group==static_cast<int>(sections::Group::Apps));++attempt){w.refresh();drain(w);Sleep(5);}assert(w.controller().lines()>w.controller().count()&&!w.controller().row(0)&&w.controller().line(0)->group==static_cast<int>(sections::Group::Apps)&&w.controller().row(1));ListView_SetItemState(w.control(Entries),1,LVIS_SELECTED,LVIS_SELECTED);w.controller().select(1);w.pulse();assert(w.controller().selected());
 for(auto pane:{Pane::Threads,Pane::Modules,Pane::Services,Pane::Tcp,Pane::Handles}){SendMessageW(w.control(PaneCombo),CB_SETCURSEL,static_cast<WPARAM>(pane),0);SendMessageW(w.hwnd(),WM_COMMAND,MAKEWPARAM(GetDlgCtrlID(w.control(PaneCombo)),CBN_SELCHANGE),0);drain(w);assert(w.controller().pane()==pane&&w.controller().paneData().state==Knowledge::Known&&w.controller().paneData().rows.size()==1);assert(w.controller().details().find(w.controller().paneData().columns[0]+L": ")!=std::wstring::npos);if(pane==Pane::Services){SendMessageW(w.control(Details),EM_SETSEL,0,-1);SendMessageW(w.control(Details),WM_COPY,0,0);assert(!copied.empty()&&copied.find(L"--service")==std::wstring::npos);assert(w.controller().copy()&&copied.find(L"--service")!=std::wstring::npos);}}
 SendMessageW(w.control(FindScope),CB_SETCURSEL,static_cast<WPARAM>(SearchScope::Modules),0);
 SendMessageW(w.hwnd(),WM_COMMAND,MAKEWPARAM(GetDlgCtrlID(w.control(FindScope)),CBN_SELCHANGE),0);
 SetWindowTextW(w.control(Filter),L"example.dll");
 assert(w.controller().count()==8&&IsWindowEnabled(w.control(FindRun)));
 SendMessageW(w.hwnd(),WM_COMMAND,MAKEWPARAM(GetDlgCtrlID(w.control(FindRun)),BN_CLICKED),0);
 drain(w);
 assert(w.controller().showingSearch()&&w.controller().details().find(L"7 matches")!=std::wstring::npos);
 SetWindowTextW(w.control(Filter),L"");
 assert(!w.controller().showingSearch());
 for(int width:{640,1180,1280}){
  SetWindowPos(w.hwnd(),nullptr,0,0,ui::d(width),ui::d(width==640?400:680),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
  const auto list=w.control(Entries);
  RECT viewport{};GetClientRect(list,&viewport);
  int used=0;for(int column=0;column<9;++column)used+=ListView_GetColumnWidth(list,column);
  assert(used<=viewport.right&&!(GetWindowLongW(list,GWL_STYLE)&WS_HSCROLL));
  assert(ListView_GetColumnWidth(list,IoColumn)>=ui::d(88));
  assert(viewport.bottom>=ui::d(68));
  RECT pane{},reveal{},copy{},detail{};
  GetWindowRect(w.control(PaneCombo),&pane);GetWindowRect(w.control(Reveal),&reveal);
  GetWindowRect(w.control(Copy),&copy);GetWindowRect(w.control(Details),&detail);
  assert(pane.right<reveal.left&&reveal.right<copy.left&&copy.right<=detail.right);
  assert(reveal.right-reveal.left>=ui::d(34)-1&&copy.right-copy.left>=ui::d(34)-1);
  assert(GetPropW(w.control(Reveal),L"WaymarkGlyphOnly")&&GetPropW(w.control(Copy),L"WaymarkGlyphOnly"));
 }
 const auto label=[](HWND h){wchar_t value[128]{};GetWindowTextW(h,value,128);return std::wstring(value);};
 const auto click=[&](Control id){SendMessageW(w.control(id),BM_CLICK,0,0);};
 assert((GetWindowLongW(w.control(TabNetwork),GWL_STYLE)&WS_TABSTOP)!=0);
 assert(label(w.control(StatusLegend)).find(L"Status key")!=std::wstring::npos);
 assert(label(w.control(CrashHistory)).find(L"Crash history")!=std::wstring::npos);
 for(int width:{624,800,900,1024,1280,1366})for(int height:{360,460,720})for(int scale:{96,120,144,168,192}){
  const auto boxes=surface(width,height,MulDiv(MulDiv(126,scale,96),96,scale),102).boxes;
  for(auto id:{MeasureLatency,CrashHistory,StatusLegend}){
   const auto& x=boxes[id];if(id==StatusLegend&&!x.shown){assert(height<720);continue;}assert(x.shown&&x.h>=22);
   for(const auto& y:boxes)if(&x!=&y&&y.shown)assert(x.x+x.w<=y.x||y.x+y.w<=x.x||x.y+x.h<=y.y||y.y+y.h<=x.y);
  }
 }
 assert(ListView_GetColumnWidth(w.control(Entries),5)<ListView_GetColumnWidth(w.control(Entries),3));
 assert(ListView_GetColumnWidth(w.control(Entries),1)>=ui::d(48));
 assert(statusKey(StatusUnsigned|StatusAttention)==L"U · Unsigned   A · Needs attention");
 assert(statusKey(StatusStale|StatusSuspended|StatusExited)==L"S · Suspended   O · Out of date   E · Exited");
 {std::map<std::wstring,extras::Crashes> c{{L"a.exe",{1,0,L""}},{L"b.exe",{4,0,L"x.dll"}},{L"c.exe",{0,2,L""}}};
  assert(crashHistoryText(c,L"")==L"b.exe: 4 crashes (most often in x.dll)\nc.exe: closed 2 times after it stopped responding\na.exe: 1 crash\n");
  assert(crashHistoryText(c,L"a.exe").rfind(L"a.exe: 1 crash\n",0)==0);
  for(int i=0;i<20;++i)c[L"p"+std::to_wstring(i)+L".exe"]={1,0,L""};
  assert(crashHistoryText(c,L"").find(L"And 8 more programs")!=std::wstring::npos);}
 assert(followSelection(true,5,50,2,10)&&!followSelection(true,5,50,20,10)&&!followSelection(true,5,-1,2,10));
 assert(statusLetters(StatusUnsigned|StatusAttention)==L"U A");
 assert(statusLetters(StatusExited|StatusStale|StatusSuspended|StatusUnsigned|StatusAttention)==L"S U A O E");
 assert(memoryBarTone(0.099)==0&&memoryBarTone(0.10)==2&&memoryBarTone(0.249)==2&&memoryBarTone(0.25)==3);
 if(!ui::highContrast)for(auto id:{RateCombo,FindScope,PaneCombo}){
  COMBOBOXINFO info{};info.cbSize=sizeof(info);DWORD_PTR data=0;
  assert(GetComboBoxInfo(w.control(id),&info)&&GetWindowSubclass(info.hwndList,ui::comboListProc,11,&data));
 }
 wchar_t heading[64]{};LVCOLUMNW column{};column.mask=LVCF_TEXT;column.pszText=heading;column.cchTextMax=64;
 assert(ListView_GetColumn(w.control(Entries),6,&column)&&std::wstring(heading)==L"Publisher");
 assert(ListView_GetColumnWidth(w.control(Entries),6)>0&&ListView_GetColumnWidth(w.control(Entries),7)==0);
 click(ShowPath);assert(ListView_GetColumnWidth(w.control(Entries),6)==0&&ListView_GetColumnWidth(w.control(Entries),7)>0);
 assert(ListView_GetColumn(w.control(Entries),7,&column)&&std::wstring(heading)==L"Path");
 click(ShowPath);
 for(unsigned attempt=0;signatureReads<7&&attempt<100;++attempt){w.refresh();drain(w);Sleep(5);}
 assert(signatureReads==7);
 for(unsigned i=0;i<4;++i){w.refresh();drain(w);}
 assert(signatureReads==7); // normal refreshes reuse all seven readable paths.
 click(TabNetwork);w.pulse();
 assert(label(w.control(TabAll))==L"All processes");
 wchar_t header[64]{};LVCOLUMNW info{};info.mask=LVCF_TEXT;info.pszText=header;info.cchTextMax=64;
 assert(ListView_GetColumn(w.control(Entries),4,&info)&&std::wstring(header)==L"Connections");
 for(unsigned attempt=0;attempt<100&&w.controller().row(0)->entry.pid!=101;++attempt){w.refresh();drain(w);Sleep(5);}
 assert(w.controller().row(0)->entry.pid==101); // observed established connections lead the Network view
 assert(compactRateCard(TabDisk,true)&&compactRateCard(TabNetwork,true)&&!compactRateCard(TabCpu,true)&&!compactRateCard(TabDisk,false));
 click(TabAll);assert(ListView_GetColumn(w.control(Entries),4,&info)&&std::wstring(header)==L"I/O now");
 assert(w.controller().count()==8);
 click(ShowAttention);
 for(unsigned attempt=0;attempt<100&&w.controller().count()!=2;++attempt){w.refresh();drain(w);Sleep(5);}
 assert(label(w.control(ViewTitle))==L"Needs attention"&&w.controller().count()==2);
 assert(w.attentionCount()==w.controller().count()&&label(w.control(Notice))==L"2 processes need attention");
 for(std::size_t i=0;i<2;++i){const auto pid=w.controller().row(i)->entry.pid;assert(pid==102||pid==105);}
 click(TabAll);assert(w.controller().count()==8&&label(w.control(ViewTitle))==L"All processes");
 click(TabCpu);assert(label(w.control(ViewTitle))!=L"All processes");click(TabCpu);assert(label(w.control(ViewTitle))==L"All processes"&&w.controller().count()==8);
 for(UINT dpi:{96u,120u,144u,192u})for(const auto size:std::array<std::pair<int,int>,3>{{{640,400},{800,560},{1100,800}}}){RECT bounds{0,0,MulDiv(size.first,dpi,96),MulDiv(size.second,dpi,96)};SendMessageW(w.hwnd(),WM_DPICHANGED,MAKEWPARAM(dpi,dpi),reinterpret_cast<LPARAM>(&bounds));assert(w.dpi()==dpi);RECT client{};GetClientRect(w.hwnd(),&client);for(auto id:{Entries,Details,Close,Cancel,Filter}){RECT r{};GetWindowRect(w.control(id),&r);MapWindowPoints(nullptr,w.hwnd(),reinterpret_cast<POINT*>(&r),2);assert(r.left>=0&&r.top>=0&&r.right<=client.right&&r.bottom<=client.bottom&&r.right>r.left&&r.bottom>r.top);}}
 w.controller().rate(Rate::Paused);const auto before=calls;MSG f5{};f5.hwnd=w.control(Filter);f5.message=WM_KEYDOWN;f5.wParam=VK_F5;assert(w.translate(&f5));drain(w);assert(calls==before+1);SendMessageW(w.hwnd(),WM_CLOSE,0,0);assert(!w.hwnd());
 {Environment contrast;contrast.highContrast=[]{return true;};Window hc;assert(hc.create({},contrast)&&hc.highContrast());SendMessageW(hc.hwnd(),WM_CLOSE,0,0);}
 {Environment broken;broken.armTimer=[](HWND){return UINT_PTR(0);};Window failed;assert(!failed.create({},broken)&&!failed.hwnd()&&!failed.controller().busy());}
 {std::atomic<bool> entered{false},release{false};Hooks slow;slow.sample=[&](const auto&){entered=true;while(!release)std::this_thread::yield();return syntheticSample(1);};slow.confirmClose=hooks.confirmClose;Window closing;assert(closing.create(slow));closing.refresh();while(!entered)std::this_thread::yield();SendMessageW(closing.hwnd(),WM_CLOSE,0,0);assert(closing.hwnd()&&closing.controller().closing());release=true;drain(closing);closing.pulse();assert(!closing.hwnd());}
 {Environment preview;preview.preview=true;preview.extras=env.extras;preview.trust=env.trust;
  auto profileHooks=hooks;
  unsigned profileSamples=0;
  profileHooks.sample=[&](const auto&){
   auto sample=syntheticSample(++profileSamples);
   sample.frame.rows[2].image.value=LR"(C:)" LR"(\Users\Fixture User\AppData\Roaming\svch0st.exe)";
   sample.frame.rows[5].image.value=LR"(C:)" LR"(\Users\Fixture User\AppData\Local\Temp\upd31\updater.exe)";
   return sample;
  };
  Window profile;assert(profile.create(profileHooks,preview));
  for(unsigned i=0;i<100&&profile.attentionCount()<2;++i){profile.refresh();drain(profile);Sleep(5);}
  copied.clear();
  SendMessageW(profile.hwnd(),WM_COMMAND,MAKEWPARAM(GetDlgCtrlID(profile.control(SaveReport)),BN_CLICKED),0);
  assert(copied.find(L"Fixture User")==std::wstring::npos&&copied.find(L"%USERPROFILE%")!=std::wstring::npos);
  SendMessageW(profile.hwnd(),WM_CLOSE,0,0);
 }
 {// Crash history before the first extras reading says it is loading, never "could not be read"; then it lists programs.
  static std::atomic<bool> release{false};static std::wstring said;
  Environment slow;slow.preview=true;slow.extras=[]{while(!release)Sleep(5);return syntheticExtras(1);};
  Window crash;assert(crash.create(hooks,slow));
  const auto saved=ui::taskDialog;
  ui::taskDialog=[](const TASKDIALOGCONFIG* c,int* pressed,int*,BOOL*)->HRESULT{said=c->pszMainInstruction;if(pressed)*pressed=IDCANCEL;return S_OK;};
  SendMessageW(crash.control(CrashHistory),BM_CLICK,0,0);
  assert(said==L"Crash history is still loading");
  release=true;
  for(int i=0;i<100&&said==L"Crash history is still loading";++i){Sleep(30);SendMessageW(crash.hwnd(),WM_TIMER,1,0);SendMessageW(crash.control(CrashHistory),BM_CLICK,0,0);}
  assert(said.find(L"crashed or stopped responding")!=std::wstring::npos);
  ui::taskDialog=saved;SendMessageW(crash.hwnd(),WM_CLOSE,0,0);
 }
 {Environment preview;preview.preview=true;Window route;assert(route.create(hooks,preview));
  const auto link=route.control(MeasureLatency);
  wchar_t cls[64]{};GetClassNameW(link,cls,64);assert(!_wcsicmp(cls,L"BUTTON")&&GetPropW(link,L"WaymarkLink")&&GetPropW(route.control(CrashHistory),L"WaymarkLink"));
  {HDC dc=GetDC(route.hwnd());assert(statusLegend(dc,RECT{0,0,ui::d(700),ui::d(28)},false)&&!statusLegend(dc,RECT{0,0,ui::d(200),ui::d(28)},false));ReleaseDC(route.hwnd(),dc);}
  for(auto id:{MeasureLatency,CrashHistory,StatusLegend})assert(GetWindowLongW(route.control(id),GWL_STYLE)&WS_TABSTOP);
  SendMessageW(link,BM_CLICK,0,0);
  route.inspectProcess({102,10002});route.refresh();drain(route);
  assert(route.controller().selected()&&route.controller().selected()->pid==102&&route.controller().selected()->creation==10002);
  route.refresh();drain(route);
  assert(route.controller().selectedRow()&&ListView_GetNextItem(route.control(Entries),-1,LVNI_SELECTED)==static_cast<int>(*route.controller().selectedRow()));
  assert(route.controller().selected()->pid==102&&route.controller().selected()->creation==10002);
  assert(!route.controller().selectIdentity({102,99999}));
  SendMessageW(route.hwnd(),WM_CLOSE,0,0);
 }
 std::cout<<"PASS Processes native window: inert rows, selection, Network ranking, attention filter, 400px/96-192DPI bounds, F5/paused, high contrast, timer failure and close drain\n";
}
