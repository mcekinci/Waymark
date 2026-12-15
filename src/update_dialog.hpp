#pragma once
#include "native_ui.hpp"
#include "update_install.hpp"
#include <memory>

namespace updater {
enum class Screen { Available, Downloading, Failed, Restart, Installing };
struct Dialog {
 Result release;
 Target target;
 std::wstring notes,date;
 bool preview=false;
 bool (*open)(HWND,const std::wstring&)=nullptr;
 Screen screen=Screen::Available;
 HWND w{},title{},detail{},heading{},body{},bar{},status{},primary{},page{},later{},skip{};
 std::unique_ptr<Job> job;
 std::thread worker;
 std::atomic<bool> done{false};
 bool success=false;
 int last=-1;
 ~Dialog(){if(worker.joinable()){job->transfer.cancel=true;worker.join();}}
 void layout(){
  if(!later)return;
  RECT r{};GetClientRect(w,&r);
  int width=MulDiv(r.right,96,ui::dpi),height=MulDiv(r.bottom,96,ui::dpi);
  int content=width-48;
  ui::place(title,24,20,content,34);
  ui::place(detail,24,56,content,44);
  ui::place(heading,24,103,content,22);
  ui::place(body,24,129,content,height-271);
  ui::place(status,24,height-132,content,46);
  ui::place(bar,24,height-103,content,12);
  ui::place(skip,14,height-83,160,29);
  ui::place(later,width-110,height-49,86,32);
  ui::place(page,width-278,height-49,158,32);
  ui::place(primary,width-(screen==Screen::Restart?305:466),height-49,178,32);
 }
 void progress(){
  int percent=job->transfer.percent;
  if(last==percent)return;
  last=percent;
  if(percent)SendMessageW(bar,PBM_SETPOS,percent+1,0);
  SendMessageW(bar,PBM_SETPOS,percent,0);
  auto text=L"Downloading Waymark \x00b7 "+std::to_wstring(percent)+L"%";
  SetWindowTextW(status,text.c_str());
  NotifyWinEvent(EVENT_OBJECT_NAMECHANGE,status,OBJID_CLIENT,CHILDID_SELF);
 }
 void render(){
  bool busy=screen==Screen::Downloading,installing=screen==Screen::Installing;
  bool restartNow=screen==Screen::Restart;
  bool available=screen==Screen::Available;
  bool offer=available&&target.reason.empty();
  std::wstring caption=restartNow?L"Restart Waymark to finish":installing?L"Installing Waymark":
     screen==Screen::Failed?L"Update stopped":release.version.empty()?L"Waymark updates":
     L"Waymark "+wide(release.version)+L" is available";
  SetWindowTextW(title,caption.c_str());
  std::wstring sub=date.empty()?L"":L"Released "+date+L". ";
  sub+=L"You have " WAYMARK_VERSION_TEXT L".";
  sub+=L"\r\nYou are using: "+target.distribution;
  SetWindowTextW(detail,sub.c_str());
  SetWindowTextW(primary,restartNow?L"Restart now":L"Download and install");
  SetWindowTextW(later,busy?L"Cancel":L"Later");
  auto show=[](HWND control,bool visible){ShowWindow(control,visible?SW_SHOWNA:SW_HIDE);};
  show(primary,offer||restartNow);show(page,!busy&&!installing&&!restartNow);
  show(skip,offer&&!release.version.empty());show(bar,busy);show(later,!installing);
  if(busy){last=-1;progress();}
  else{
   LPCWSTR message=restartNow?L"Save your work and close all other Waymark tool windows before restarting.":
    installing?L"Please keep Waymark open while the update finishes.":
    screen==Screen::Failed?target.reason.c_str():offer?L"Waymark will verify the download before asking you to restart.":target.reason.c_str();
   SetWindowTextW(status,message);
  }
  layout();
  SendMessageW(w,DM_SETDEFID,offer||restartNow?IDOK:busy?IDCANCEL:installing?0:17,0);
  SetFocus(offer||restartNow?primary:busy?later:installing?body:page);
  NotifyWinEvent(EVENT_OBJECT_NAMECHANGE,status,OBJID_CLIENT,CHILDID_SELF);
  InvalidateRect(w,nullptr,TRUE);
 }
 void create(){
  SetWindowTextW(w,L"Waymark update");
  title=ui::text(w,L"",10,ui::title);
  detail=ui::text(w,L"",11);ui::secondary(detail);
  heading=ui::text(w,L"What's new",12,ui::section);
  body=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",notes.empty()?L"See the release page for details.":notes.c_str(),
   WS_CHILD|WS_TABSTOP|WS_VISIBLE|ES_MULTILINE|ES_READONLY|WS_VSCROLL|ES_AUTOVSCROLL,0,0,1,1,w,(HMENU)13,GetModuleHandleW(nullptr),nullptr);
  SendMessageW(body,WM_SETFONT,(WPARAM)ui::body,0);
  SendMessageW(body,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(ui::d(10),ui::d(10)));
  status=ui::text(w,L"",14,ui::body,SS_NOTIFY);
  bar=CreateWindowExW(0,PROGRESS_CLASSW,L"Download progress",WS_CHILD|PBS_SMOOTH,0,0,1,1,w,(HMENU)15,GetModuleHandleW(nullptr),nullptr);
  skip=ui::button(w,L"Skip this version",16);SetPropW(skip,L"WaymarkLink",(HANDLE)1);
  primary=ui::button(w,L"",IDOK,true);
  page=ui::button(w,L"Open release page",17);
  later=ui::button(w,L"Later",IDCANCEL);
  RECT parent{};GetWindowRect(GetParent(w)?GetParent(w):GetDesktopWindow(),&parent);
  int width=ui::d(616),height=ui::d(506);
  SetWindowPos(w,nullptr,(parent.left+parent.right-width)/2,(parent.top+parent.bottom-height)/2,width,height,SWP_NOZORDER);
  render();
 }
 void fail(std::wstring reason){
  job.reset();target.reason=std::move(reason);screen=Screen::Failed;render();
 }
 void begin(bool install){
  try{
   if(!install)job=std::make_unique<Job>();
   screen=install?Screen::Installing:Screen::Downloading;
   done=false;success=false;render();
   if(!SetTimer(w,1,100,nullptr)){fail(L"Waymark could not start the update.");return;}
   worker=std::thread([this,install]{
    try{success=install?job->install(target,release.version):job->fetch(release,target);}
    catch(...){success=false;}
    done=true;
   });
  }catch(...){KillTimer(w,1);fail(L"Waymark could not start the update.");}
 }
 void tick(){
  if(!worker.joinable())return;
  if(!done){if(screen==Screen::Downloading)progress();return;}
  KillTimer(w,1);worker.join();
  if(job->transfer.cancel){EndDialog(w,IDCANCEL);return;}
  if(!success){fail(job->failure.empty()?L"Waymark could not complete the update. Check folder access and try again.":job->failure);return;}
  if(screen==Screen::Installing){EndDialog(w,IDOK);return;}
  screen=Screen::Restart;render();
 }
 void command(int id){
  if(id==IDCANCEL){
   if(worker.joinable()){
    if(screen==Screen::Downloading){
     job->transfer.cancel=true;SetWindowTextW(later,L"Stopping\x2026");
    }
   }else EndDialog(w,IDCANCEL);
   return;
  }
  if(preview||worker.joinable())return;
  if(id==17&&open){
   auto url=home_updates::safeUrl(release.url)?wide(release.url):std::wstring(L"" WAYMARK_RELEASE_URL);
   if(!open(w,url))SetWindowTextW(status,L"Could not open the release page. Check your browser settings.");
  }else if(id==16&&screen==Screen::Available){
   portable_settings::Lock guard;
   if(!guard.error&&skipped(waymark_local::settingsFile(),release.version,true))EndDialog(w,16);
   else SetWindowTextW(status,L"Could not save this choice. Check access to Waymark settings.");
  }else if(id==IDOK){
   if(screen==Screen::Restart)begin(true);
   else if(screen==Screen::Available&&target.reason.empty())begin(false);
   else command(17);
  }
 }
 static INT_PTR CALLBACK proc(HWND window,UINT msg,WPARAM a,LPARAM b){
  auto self=reinterpret_cast<Dialog*>(GetWindowLongPtrW(window,DWLP_USER));
  if(msg==WM_INITDIALOG){
   self=reinterpret_cast<Dialog*>(b);self->w=window;
   SetWindowLongPtrW(window,DWLP_USER,b);
   self->create();return FALSE;
  }
  if(!self)return FALSE;
  switch(msg){
  case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(b)->ptMinTrackSize={ui::d(522),ui::d(414)};return TRUE;
  case WM_SIZE:self->layout();return TRUE;
  case WM_CTLCOLORDLG:return (INT_PTR)ui::paper;
  case WM_CTLCOLORSTATIC:return ui::color((HDC)a,(HWND)b);
  case WM_DRAWITEM:return ui::drawButton(b);
  case WM_CLOSE:self->command(IDCANCEL);return TRUE;
  case WM_COMMAND:if(HIWORD(a)==BN_CLICKED){self->command(LOWORD(a));return TRUE;}break;
  case WM_TIMER:if(a==1)self->tick();return TRUE;
  }
  return FALSE;
 }
 struct Template {DLGTEMPLATE dlg{};WORD menu=0,cls=0,caption=0;};
 static Template form(){
  Template t{};
  t.dlg.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|DS_MODALFRAME|WS_CLIPCHILDREN;
  t.dlg.cx=300;t.dlg.cy=225;return t;
 }
 INT_PTR show(HWND owner){
  if(target.reason.empty()&&!preview){
   if(publicKey().size()!=72)target.reason=L"This copy cannot verify updates. Download Waymark from the release page.";
   else if(!plan(release,target.mode).ready())target.reason=L"This release lacks the matching package or its verification files. Use the release page.";
  }
  auto t=form();
  return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&t.dlg,owner,proc,(LPARAM)this);
 }
};
}
