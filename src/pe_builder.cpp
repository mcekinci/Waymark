// Waymark PE Builder: a Waymark tool (Home, Waymark PE) that builds Waymark recovery media from this PC's own Windows files.
// It runs with the administrator rights Waymark already has and takes the PE files from the Waymark folder it runs in.
// PEB_PREVIEW builds an asInvoker preview with a pretend source and a pretend build, for captures and layout checks.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <memory>
#include <optional>
#include <thread>
#include "native_ui.hpp"
#include "hive_chooser.hpp"
#include "pe_builder_usb.hpp"
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"comctl32.lib")

namespace {
namespace fs=std::filesystem;
enum Id {idHeading=10,idSubtitle,idStep1,idStep2,idStep3,idRecovery,idMedia,idAdk,idSourceText,idFolder,idChange,idName,idDrivers,idPawnio,idDriverChip,idDriverText,idPick,idFound,
 idNote,idSummary,idCard,idBanner,idBuild,idOpen,idAgain,idClose,idIso,idUsb,idStick,idCopy};
enum State {Setup,Running,Finished};
constexpr UINT msgStep=WM_APP+1,msgPermille=WM_APP+2,msgDone=WM_APP+3;
HWND targets[2],stickList,window,bodyWindow,heading,subtitle,steps[3],choices[3],sourceText,folderText,change,nameText,drivers,pawnio,driverChip,driverText,pick,found,note,summary,cardBox,bannerBox,build,openButton,again,closeButton,copyButton;
State state=Setup,bodyState=Setup;int choice=0,bodyScroll=0;bool toUsb=false,resultUsb=false,sourceOk=false,manifestOk=false,closeWhenDone=false;
peb::Source source;peb::Manifest manifest;fs::path kit,output,adk,mediaRoot,picked;std::vector<fs::path> packages;std::wstring sourceStatus,manifestError,reasons[3];
peb::DriverFolder pickedInfo;std::vector<peb::Stick> sticks;peb::Stick resultStick;
std::unique_ptr<peb::UsbConnection> usbConnection;
bool scripted=false; // preview captures run without the erase dialog
progress_card::Card card;peb::Outcome result;std::atomic<bool> cancel{false};std::thread worker;
#ifdef PEB_PREVIEW
bool isPreview(){return true;}
#else
bool isPreview(){return false;}
#endif
// The choice tiles: an icon, the name (window text) and one line that says what it is, or why it cannot be used here.
struct Choice {wchar_t glyph;const wchar_t* about;};
constexpr Choice sourceInfo[3]={{0xE7F4,L"Its own recovery image"},{0xE8B7,L"USB stick, ISO or folder"},{0xE90F,L"An installed ADK"}};
constexpr Choice targetInfo[2]={{0xE8A5,L"For a VM, or to write to a stick later"},{0xE88E,L"Erased and made bootable now"}};

fs::path exeFolder(){wchar_t p[32768]{};const DWORD n=GetModuleFileNameW(nullptr,p,32768);return n&&n<32768?fs::path(p).parent_path():fs::path{};}
// The portable Waymark's own folder (where Waymark.exe is), empty for the installed edition.
fs::path ownerFolder(){const auto data=network_catalog::portableData();return data.empty()?fs::path{}:data.parent_path();}
fs::path defaultOutput(){if(auto owner=ownerFolder();!owner.empty())return owner;PWSTR p=nullptr;fs::path out;if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads,0,nullptr,&p)))out=p;CoTaskMemFree(p);return out;}
std::wstring sourceName(){return choice==0?L"this PC's recovery image":choice==1?L"the Windows media":L"the Windows ADK";}
void detectMedia(const fs::path& root);
void detectSource(){
 if(choice<0){sourceOk=false;return;}
 HCURSOR old=SetCursor(LoadCursorW(nullptr,IDC_WAIT));std::wstring error;
 if(isPreview()&&choice==0){source={};source.kind=peb::Kind::Recovery;source.boot=peb::localBoot(peb::windowsFolder());source.build=source.bootBuild=peb::fileBuild(peb::windowsFolder()/L"Boot"/L"EFI"/L"bootmgfw.efi");sourceOk=peb::checkBoot(source.boot,error);}
 else if(choice==0)sourceOk=peb::recoverySource(peb::runProcess,source,error);
 else if(choice==1){detectMedia(mediaRoot);SetCursor(old);return;}
 else sourceOk=peb::adkSource(adk,source,error);
 if(sourceOk){const auto mismatch=peb::note(source);
  sourceStatus=std::wstring(choice==0?L"Windows Recovery":choice==1?L"Windows media":L"Windows ADK WinPE")+L", build "+(source.build.empty()?L"unknown":source.build)+L", x64. Boot files from "+(choice==0?L"this PC":choice==1?L"the media":L"the ADK")+L"."+(mismatch.empty()?L"":L" "+mismatch);}
 else sourceStatus=error;
 SetCursor(old);}
void detectMedia(const fs::path& root){mediaRoot=root;HCURSOR old=SetCursor(LoadCursorW(nullptr,IDC_WAIT));std::wstring error;sourceOk=peb::mediaSource(root,source,error);
 if(sourceOk){const auto mismatch=peb::note(source);sourceStatus=L"Windows media "+root.wstring()+L", build "+source.build+L", x64. The recovery image inside it is used."+(mismatch.empty()?L"":L" "+mismatch);}else sourceStatus=error;SetCursor(old);}
std::vector<fs::path> keepPaths(){std::vector<fs::path> keep{kit,network_catalog::localData()};for(auto& p:{ownerFolder(),picked})if(!p.empty())keep.push_back(p);if(choice==1)keep.push_back(mediaRoot);return keep;}
// Network drivers: a folder the technician picked wins over the WayNet packs found next to Waymark or on this PC.
bool hasDrivers(){return !picked.empty()||!packages.empty();}
std::vector<fs::path> driverFolders(){return picked.empty()?packages:std::vector<fs::path>{picked};}
std::wstring packPlace(){
 const auto root=[](const fs::path& data){std::error_code ec;return data.empty()?std::wstring{}:peb::lower(fs::weakly_canonical(network_catalog::packRoot(data),ec).wstring());};
 const auto usb=root(network_catalog::portableData()),pc=root(network_catalog::localData());bool onUsb=false,onPc=false;
 for(auto& p:packages){const auto l=peb::lower(p.wstring());onUsb|=!usb.empty()&&l.rfind(usb,0)==0;onPc|=!pc.empty()&&l.rfind(pc,0)==0;}
 if(onUsb&&onPc)return L"WayNet packs next to Waymark and on this PC";
 return onUsb?L"Next to Waymark: "+network_catalog::portableData().wstring():L"On this PC: "+network_catalog::packRoot(network_catalog::localData()).wstring();}
bool usePicked(const fs::path& folder,bool tell){
 HCURSOR old=SetCursor(LoadCursorW(nullptr,IDC_WAIT));peb::DriverFolder info;std::wstring error;const bool ok=peb::pickedDrivers(folder,info,error);SetCursor(old);
 if(!ok){if(tell)ui::notify(window,L"Waymark PE Builder",error.c_str(),folder.wstring().c_str());return false;}
 picked=folder;pickedInfo=std::move(info);SendMessageW(drivers,BM_SETCHECK,BST_CHECKED,0);return true;}
void refreshSticks(){
 std::optional<peb::Stick> previous;if(const auto at=SendMessageW(stickList,CB_GETCURSEL,0,0);at>=0&&size_t(at)<sticks.size())previous=sticks[size_t(at)]; // a device change keeps the technician's pick
 sticks.clear();
 if(isPreview())sticks={{2,L"SanDisk Ultra USB 3.0",L"4C530001",30752636928ull,true},{3,L"Kingston DataTraveler 3.0",L"E0D55E",15502147584ull,true}};
 else{const auto busy=peb::realUsb(keepPaths()).busy();const auto attached=peb::listDisks();
  for(const auto& d:attached)if(peb::refusal(d,busy,attached).empty())sticks.push_back(d);}
 SendMessageW(stickList,CB_RESETCONTENT,0,0);size_t keep=0;
 for(size_t i=0;i<sticks.size();++i){SendMessageW(stickList,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(peb::describe(sticks[i]).c_str()));if(previous&&previous->number==sticks[i].number&&previous->serial==sticks[i].serial)keep=i;}
 SendMessageW(stickList,CB_SETCURSEL,sticks.empty()?WPARAM(-1):WPARAM(keep),0);}
bool checked(HWND toggle){return SendMessageW(toggle,BM_GETCHECK,0,0)==BST_CHECKED;}
std::wstring summaryText(){
 if(!sourceOk)return L"Choose where to start from.";
 std::wstring s=std::wstring(choice==0?L"Recovery image":choice==1?L"Windows media":L"Windows ADK")+L" build "+(source.build.empty()?L"unknown":source.build)+L"  \x2192  ";
 if(!toUsb)s+=manifestOk?peb::isoName(manifest.version):L"ISO file";
 else{const auto at=SendMessageW(stickList,CB_GETCURSEL,0,0);s+=at>=0&&size_t(at)<sticks.size()?sticks[size_t(at)].model:L"USB stick";}
 if(checked(drivers))s+=L"  \x00B7  network drivers";if(checked(pawnio))s+=L"  \x00B7  CPU temperatures";
 return s;}
void refresh(){
 ui::choose(choices,3,choice);for(int i=0;i<3;++i)EnableWindow(choices[i],reasons[i].empty());
 SetWindowTextW(sourceText,sourceStatus.c_str());SetWindowTextW(folderText,output.wstring().c_str());
 ui::choose(targets,2,toUsb?1:0);SetWindowTextW(change,toUsb?L"Refresh":L"Change...");
 SetWindowTextW(nameText,!manifestOk?manifestError.c_str():!toUsb?(L"File name: "+peb::isoName(manifest.version)).c_str():
  sticks.empty()?L"No eligible USB stick. Use one with a unique serial number that doesn't hold Windows or Waymark.":L"Everything on the stick is erased. Up to 32 GB of it is used (FAT32).");
 SetWindowTextW(driverText,!picked.empty()?picked.wstring().c_str():packages.empty()?L"WayNet has no driver pack here yet. Download one in WayNet, or choose a folder.":packPlace().c_str());
 InvalidateRect(driverChip,nullptr,FALSE);ShowWindow(found,state==Setup&&!picked.empty()&&!packages.empty()?SW_SHOWNA:SW_HIDE);
 EnableWindow(drivers,hasDrivers());if(!hasDrivers())SendMessageW(drivers,BM_SETCHECK,BST_UNCHECKED,0);
 EnableWindow(pawnio,manifestOk&&peb::hasPawnio(manifest));if(!IsWindowEnabled(pawnio))SendMessageW(pawnio,BM_SETCHECK,BST_UNCHECKED,0);
 SetWindowTextW(summary,summaryText().c_str());
 EnableWindow(build,state==Setup&&sourceOk&&manifestOk&&(toUsb?!sticks.empty():!output.empty()));
 InvalidateRect(window,nullptr,FALSE);}
std::wstring bannerHeadline(){return result.ok?(resultUsb?L"The USB stick is ready":L"The ISO is ready"):result.cancelled?L"The build was cancelled":L"The build stopped";}
std::wstring bannerDetail(){
 if(result.ok&&resultUsb)return peb::describe(resultStick)+L"\nStarts with Secure Boot (UEFI) and on older BIOS PCs.\nBuilt from "+sourceName()+L" for your own use on your own PCs. Do not share or redistribute the image.";
 if(result.ok)return L"Saved as "+result.iso.filename().wstring()+L" in "+result.iso.parent_path().wstring()+L"\nSHA-256 "+peb::widen(result.sha256)+L"\nStarts with Secure Boot (UEFI) and on older BIOS PCs.\nBuilt from "+sourceName()+L" for your own use on your own PCs. Do not share or redistribute the image.";
 return result.error;}
constexpr UINT detailFormat=DT_LEFT|DT_WORDBREAK|DT_EDITCONTROL|DT_NOPREFIX;
int bannerHeight(int width){HDC dc=GetDC(window);auto old=SelectObject(dc,ui::body);RECT t{0,0,ui::d(width-64),0};DrawTextW(dc,bannerDetail().c_str(),-1,&t,DT_CALCRECT|detailFormat);SelectObject(dc,old);ReleaseDC(window,dc);return 50+MulDiv(t.bottom,96,int(ui::dpi));}
void layout(){
 if(!bodyWindow)return;
 RECT r{};GetClientRect(window,&r);
 const int width=MulDiv(r.right,96,int(ui::dpi)),height=MulDiv(r.bottom,96,int(ui::dpi));
 constexpr int bodyTop=88,footerHeight=64;
 const int view=std::max(1,height-bodyTop-footerHeight);
 ui::place(bodyWindow,0,bodyTop,width,view);
 const bool setup=state==Setup;
 if(bodyState!=state){bodyState=state;bodyScroll=0;}
 const auto extent=[&](int wide){
  constexpr int setupHeight=524;
  if(setup)return setupHeight;
  const int banner=state==Finished?bannerHeight(wide-48)+16:0;
  return banner+progress_card::height(card,wide-80)+40;
 };
 const int bodyWidth=width-(extent(width)>view?MulDiv(ui::scrollbarWidth(bodyWindow),96,int(ui::dpi)):0);
 const int content=extent(bodyWidth),inner=bodyWidth-80;
 bodyScroll=std::clamp(bodyScroll,0,std::max(0,content-view));
 SCROLLINFO scroll{sizeof(scroll),SIF_RANGE|SIF_PAGE|SIF_POS,0,content-1,UINT(view),bodyScroll};
 SetScrollInfo(bodyWindow,SB_VERT,&scroll,TRUE);
 ui::place(ui::brandControl,24,16,40,40);ui::place(heading,80,12,width-104,34);ui::place(subtitle,80,48,width-104,23);ui::clearCards(bodyWindow);
 for(HWND c:{steps[0],steps[1],steps[2],choices[0],choices[1],choices[2],sourceText,change,nameText,drivers,pawnio,driverChip,driverText,pick,note,summary,targets[0],targets[1]})ShowWindow(c,setup?SW_SHOWNA:SW_HIDE);
 ShowWindow(found,setup&&!picked.empty()&&!packages.empty()?SW_SHOWNA:SW_HIDE);
 ShowWindow(folderText,setup&&!toUsb?SW_SHOWNA:SW_HIDE);ShowWindow(stickList,setup&&toUsb?SW_SHOWNA:SW_HIDE);
 ShowWindow(cardBox,setup?SW_HIDE:SW_SHOWNA);ShowWindow(bannerBox,state==Finished?SW_SHOWNA:SW_HIDE);
 ShowWindow(build,state!=Finished?SW_SHOWNA:SW_HIDE);for(HWND c:{again,closeButton})ShowWindow(c,state==Finished?SW_SHOWNA:SW_HIDE);
 for(HWND c:{openButton,copyButton})ShowWindow(c,state==Finished&&result.ok&&!resultUsb?SW_SHOWNA:SW_HIDE);
 int y=-bodyScroll;
 if(setup){
  // 1 Start from: three tiles and what was found.
  ui::card(bodyWindow,24,y,bodyWidth-48,144);ui::place(steps[0],40,y+12,inner,28);
  const int w3=(inner-16)/3;for(int i=0;i<3;++i)ui::place(choices[i],40+i*(w3+8),y+44,w3,56);ui::place(sourceText,40,y+106,inner,34);y+=154;
  // 2 Make: an ISO file or a USB stick, then where it goes.
  ui::card(bodyWindow,24,y,bodyWidth-48,168);ui::place(steps[1],40,y+12,inner,28);
  const int w2=(inner-8)/2;for(int i=0;i<2;++i)ui::place(targets[i],40+i*(w2+8),y+44,w2,56);
  ui::place(folderText,40,y+114,inner-140,24);ui::place(stickList,40,y+110,inner-140,300);ui::place(change,bodyWidth-40-128,y+108,128,34);ui::place(nameText,40,y+142,inner,22);y+=178;
  // 3 Add to the image: network drivers (found or picked) and CPU temperatures.
  ui::card(bodyWindow,24,y,bodyWidth-48,140);ui::place(steps[2],40,y+12,inner,28);
  const int buttonsLeft=bodyWidth-40-136-((GetWindowLongW(found,GWL_STYLE)&WS_VISIBLE)?144:0);
  ui::place(drivers,40,y+48,190,28);ui::place(driverChip,236,y+48,std::max(40,buttonsLeft-236-8),28);ui::place(found,bodyWidth-40-136-144,y+45,136,34);ui::place(pick,bodyWidth-40-136,y+45,136,34);
  ui::place(driverText,40,y+80,inner,22);ui::place(pawnio,40,y+104,inner,28);y+=150;
  ui::place(note,28,y,bodyWidth-56,34);
 }else{
  int top=y;if(state==Finished){const int bh=bannerHeight(bodyWidth-48);ui::place(bannerBox,24,top,bodyWidth-48,bh);top+=bh+16;}
  const int ch=progress_card::height(card,bodyWidth-80)+32;ui::card(bodyWindow,24,top,bodyWidth-48,ch);ui::place(cardBox,40,top+16,bodyWidth-80,ch-32);}
 ui::actionBar(window,height-footerHeight);
 SetWindowTextW(build,state==Running?(cancel?L"Stopping...":L"Cancel"):toUsb?L"Make USB stick":L"Build ISO");
 const int bx=width-24-std::max(120,ui::fitButton(build));
 if(state!=Finished){ui::place(build,bx,height-50,width-24-bx,36);ui::place(summary,24,height-48,bx-36,32);}
 else{int x=width-24;for(HWND c:{closeButton,again,openButton,copyButton}){if(!IsWindowVisible(c))continue;const int bw=std::max(110,ui::fitButton(c));x-=bw;ui::place(c,x,height-50,bw,36);x-=8;}}
 ui::laidOut(bodyWindow);ui::laidOut(window);}
LRESULT CALLBACK bodyProc(HWND w,UINT m,WPARAM a,LPARAM b){
 if(LRESULT painted=0;ui::paintSurface(w,m,painted))return painted;
 switch(m){
 case WM_COMMAND:case WM_NOTIFY:case WM_DRAWITEM:case WM_CTLCOLORSTATIC:case WM_CTLCOLORBTN:
  return SendMessageW(GetParent(w),m,a,b);
 case WM_MOUSEWHEEL:
  if(!(GetKeyState(VK_CONTROL)&0x8000)){
   bodyScroll-=MulDiv(GET_WHEEL_DELTA_WPARAM(a),48,WHEEL_DELTA);
   layout();
  }
  return 0;
 case WM_VSCROLL:{
  SCROLLINFO info{sizeof(info),SIF_ALL};
  if(!GetScrollInfo(w,SB_VERT,&info))return 0;
  switch(LOWORD(a)){
   case SB_LINEUP:bodyScroll-=24;break;
   case SB_LINEDOWN:bodyScroll+=24;break;
   case SB_PAGEUP:bodyScroll-=int(info.nPage);break;
   case SB_PAGEDOWN:bodyScroll+=int(info.nPage);break;
   case SB_TOP:bodyScroll=0;break;
   case SB_BOTTOM:bodyScroll=info.nMax;break;
   case SB_THUMBTRACK:case SB_THUMBPOSITION:bodyScroll=info.nTrackPos;break;
   default:return 0;
  }
  layout();return 0;
 }
 case WM_DESTROY:ui::clearCards(w);break;
 }
 return DefWindowProcW(w,m,a,b);
}
LRESULT CALLBACK revealFocus(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR){
 if(m==WM_SETFOCUS){
  RECT control{},view{};
  GetWindowRect(w,&control);
  MapWindowPoints(nullptr,bodyWindow,reinterpret_cast<POINT*>(&control),2);
  GetClientRect(bodyWindow,&view);
  if(control.top<0||control.bottom>view.bottom){
   const int shift=control.top<0?control.top:control.bottom-view.bottom;
   bodyScroll+=MulDiv(shift,96,int(ui::dpi))+(shift<0?-1:1);
   layout();
  }
 }
 if(m==WM_NCDESTROY)RemoveWindowSubclass(w,revealFocus,6);
 return DefSubclassProc(w,m,a,b);
}
POINT minimumSize(HWND w){
 RECT pixels{0,0,ui::d(680),ui::d(360)};
 const auto style=DWORD(GetWindowLongPtrW(w,GWL_STYLE)),ex=DWORD(GetWindowLongPtrW(w,GWL_EXSTYLE));
 using Adjust=BOOL(WINAPI*)(LPRECT,DWORD,BOOL,DWORD,UINT);
 static const auto adjust=reinterpret_cast<Adjust>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"AdjustWindowRectExForDpi"));
 if(!adjust||!adjust(&pixels,style,FALSE,ex,ui::dpi))AdjustWindowRectEx(&pixels,style,FALSE,ex);
 POINT min{pixels.right-pixels.left,pixels.bottom-pixels.top};
 RECT work{};
 if(ui::workArea(w,work)){
  min.x=std::min(min.x,work.right-work.left);
  min.y=std::min(min.y,work.bottom-work.top);
 }
 return min;
}
void post(UINT message,WPARAM a,LPARAM b){if(!PostMessageW(window,message,a,b)&&message==msgStep)delete reinterpret_cast<std::wstring*>(b);}
void stepText(int phase,const std::wstring& text){post(msgStep,WPARAM(phase),reinterpret_cast<LPARAM>(new std::wstring(text)));}
peb::Outcome runBuild(peb::Source chosen,fs::path folder,std::vector<fs::path> driverRoots,bool withPawnio,bool usb,peb::Stick stick,std::vector<fs::path> keep){
 peb::Outcome o;std::wstring error;
 if(isPreview()){for(int p=0;p<peb::PhaseCount;++p){if(cancel){o.cancelled=true;o.error=L"The build was cancelled. Nothing was written.";return o;}stepText(p,p==peb::Prepare?L"Preparing the working copy":p==peb::Service?L"Adding network drivers (1 of 2)":p==peb::Write?(usb?L"Copying files to the stick":L"Writing the ISO"):(usb?L"Reading the stick back":L"Checking the ISO"));Sleep(700);}
  o.ok=true;o.iso=folder/L"Waymark-PE-0.9.8.5-x64.iso";o.sha256="3f6b0c9a1e2d4f5a6b7c8d9e0f1a2b3c4d5e6f708192a3b4c5d6e7f8091a2b3c";return o;}
 stepText(peb::Prepare,L"Checking the Waymark files");
 peb::Job job;job.source=std::move(chosen);
 if(!peb::verifyPayload(kit,withPawnio,job.payload,error)){o.error=error;return o;}
 const auto target=folder/peb::isoName(job.payload.version);
 if(!usb&&peb::attributes(target)!=INVALID_FILE_ATTRIBUTES){o.error=L"The ISO already exists: "+target.wstring()+L". Choose another folder.";return o;}
 if(!driverRoots.empty()){stepText(peb::Prepare,L"Checking the network drivers");
  for(auto& p:driverRoots){auto f=peb::inspectDrivers(p);for(auto& i:f.inputs)job.drivers.push_back(i);}
  if(job.drivers.empty()){o.error=L"No signed x64 network driver was found. Turn off network drivers, choose another folder, or download the pack again in WayNet.";return o;}}
 const auto logRoot=peb::localFolder({L"Logs",L"PEBuilder"},error);if(logRoot.empty()){o.error=error;return o;}
 peb::RemoveEmptyWorkRoot cleanup;
 const auto& workRoot=cleanup.path;
 cleanup.path=peb::workRoot(peb::workDrive(),job.source.dism,peb::runProcess,error,peb::ownedByAdministrators,&cleanup.pin);
 if(workRoot.empty()){o.error=error;return o;}
 if(peb::freeBytes(workRoot)<peb::workSpace){o.error=L"The build needs 8 GB free on the drive that holds "+workRoot.wstring()+L".";return o;}
 SYSTEMTIME t{};GetLocalTime(&t);wchar_t stamp[32];swprintf_s(stamp,L"%04u%02u%02u-%02u%02u%02u-%lu",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,GetCurrentProcessId());
 job.work=workRoot/(std::wstring(L"work-")+stamp);job.logs=logRoot/(std::wstring(L"build-")+stamp);
 if(!CreateDirectoryW(job.logs.c_str(),nullptr)){o.error=L"Could not create the log folder "+job.logs.wstring()+L".";return o;}
 peb::appendLog(job.logs/L"build.log","Waymark PE Builder "+job.payload.version+", source "+peb::narrow(job.source.image.wstring())+", build "+peb::narrow(job.source.build));
 const peb::Report report=[](int phase,const std::wstring& text){stepText(phase,text);};
 o=peb::service(job,peb::Platform{},cancel,report);
 const auto permille=[](int p){PostMessageW(window,msgPermille,WPARAM(p),0);};
 if(o.ok){const bool wlan=o.wlan;keep.push_back(workRoot);if(job.source.kind==peb::Kind::Media)keep.push_back(job.source.image);
  if(usb){
   if(usbConnection)o=peb::writeUsb(job.work,stick,job.logs,peb::realUsb(keep),*usbConnection,cancel,report,permille);
   else{o.ok=false;o.error=L"The USB confirmation is missing. Choose and confirm the stick again.";}
  }else o=peb::makeIso(o.media,job.source.boot,target,cancel,report,permille);
  o.wlan=wlan;peb::removeTree(job.work);}
 peb::appendLog(job.logs/L"build.log",!o.ok?"Stopped: "+peb::narrow(o.error):usb?"USB stick "+peb::narrow(peb::describe(stick)):"ISO "+peb::narrow(o.iso.wstring())+"\r\nSHA-256: "+o.sha256);
 if(!o.ok&&!o.workKept)o.error+=L"\n\nThe log is in "+job.logs.wstring()+L".";
 return o;}
void start(){
 if(state!=Setup||!sourceOk||!manifestOk)return;
 peb::Stick stick;
 if(toUsb){const auto at=SendMessageW(stickList,CB_GETCURSEL,0,0);if(at<0||size_t(at)>=sticks.size())return;stick=sticks[size_t(at)];
  if(!isPreview()){
   usbConnection=std::make_unique<peb::UsbConnection>(window,stick);
   if(!usbConnection->attached()){
    const bool unsupported=usbConnection->cannotProtectMedia();
    usbConnection.reset();
    ui::notify(window,L"Waymark PE Builder",unsupported?L"The reader cannot protect or verify the removable media.":L"The selected USB connection could not be checked.",
     unsupported?L"Choose another USB stick.":L"Reconnect the stick, then choose and confirm it again.");
    return;
   }
  }
  const auto what=L"Erase "+peb::describe(stick)+L"?";
  if(!scripted&&ui::ask(window,L"Waymark PE Builder",what.c_str(),L"Everything on this disk is deleted. Waymark checks that it is the same disk right before erasing it.",L"",{IDOK,L"Erase and build"},L"Cancel")!=IDOK){usbConnection.reset();return;}}
 else if(GetFileAttributesW(output.c_str())==INVALID_FILE_ATTRIBUTES){ui::notify(window,L"Waymark PE Builder",L"The output folder is not available.",L"Reconnect the drive or choose another folder.");return;}
 resultUsb=toUsb;resultStick=stick;
 state=Running;cancel=false;card={};card.title=L"Building Waymark PE";card.detail=L"Starting";card.indeterminate=true;card.showPercent=false;
 for(auto name:{L"Prepare",L"Service image",toUsb?L"Write stick":L"Write ISO",toUsb?L"Check stick":L"Check ISO"})card.steps.push_back({name,L"",progress_card::Queued});
 layout();
 worker=std::thread([chosen=source,folder=output,d=checked(drivers)?driverFolders():std::vector<fs::path>{},p=checked(pawnio),usb=toUsb,stick,keep=keepPaths()]{
  const HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);auto* o=new peb::Outcome(runBuild(chosen,folder,d,p,usb,stick,keep));if(SUCCEEDED(com))CoUninitialize();
  if(usbConnection)usbConnection->close();
  if(!PostMessageW(window,msgDone,0,reinterpret_cast<LPARAM>(o)))delete o;});}
void finish(peb::Outcome* o){
 if(worker.joinable())worker.join();usbConnection.reset();result=std::move(*o);delete o;state=Finished;card.indeterminate=false;card.itemPermille=-1;
 for(auto& s:card.steps)if(s.state==progress_card::Running)s.state=result.ok?progress_card::Done:progress_card::Failed;
 card.tone=result.ok?progress_card::Good:result.cancelled?progress_card::Warn:progress_card::Bad;card.title=L"Steps";card.detail=result.ok?L"All four steps finished.":L"Nothing was published.";card.permille=result.ok?1000:-1;card.showPercent=false;
 progress_card::flashIfAway(window);if(closeWhenDone){DestroyWindow(window);return;}layout();}
void showPreviewState(const std::wstring& which){
 if(which==L"running")start();
 else if(which==L"done"||which==L"error"){start();if(worker.joinable())worker.join();MSG m;while(PeekMessageW(&m,window,msgStep,msgDone,PM_REMOVE))if(m.message==msgStep)delete reinterpret_cast<std::wstring*>(m.lParam);else if(m.message==msgDone)delete reinterpret_cast<peb::Outcome*>(m.lParam);
  for(auto& s:card.steps)s.state=progress_card::Done;auto* o=new peb::Outcome;
  if(which==L"done"){o->ok=true;resultUsb=toUsb;if(toUsb)resultStick=sticks.front();o->iso=output/L"Waymark-PE-0.9.8.5-x64.iso";o->sha256="3f6b0c9a1e2d4f5a6b7c8d9e0f1a2b3c4d5e6f708192a3b4c5d6e7f8091a2b3c";}
  else{card.steps[1].state=progress_card::Failed;card.steps[2].state=card.steps[3].state=progress_card::Skipped;o->error=L"Adding a network driver failed (DISM exit code 2). The log is in %LOCALAPPDATA%\\Waymark\\Logs\\PEBuilder\\build-20261209-101500-1234.";}
  finish(o);}}
void fill(DRAWITEMSTRUCT* q){HBRUSH b=CreateSolidBrush(ui::surfaceBack(q->hwndItem));FillRect(q->hDC,&q->rcItem,b);DeleteObject(b);SetBkMode(q->hDC,TRANSPARENT);}
// A numbered step title: the number in an accent circle, then the step's name (the control's text).
void drawStep(DRAWITEMSTRUCT* q,int number){fill(q);RECT r=q->rcItem;const int s=ui::d(24),top=(r.top+r.bottom-s)/2;RECT c{r.left,top,r.left+s,top+s};ui::roundRect(q->hDC,c,s/2,ui::accent,CLR_NONE);
 const auto digit=std::to_wstring(number);auto old=SelectObject(q->hDC,ui::strong);SetTextColor(q->hDC,ui::highContrast?GetSysColor(COLOR_HIGHLIGHTTEXT):RGB(255,255,255));DrawTextW(q->hDC,digit.c_str(),-1,&c,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
 wchar_t name[64]{};GetWindowTextW(q->hwndItem,name,64);RECT t{c.right+ui::d(10),r.top,r.right,r.bottom};SelectObject(q->hDC,ui::section);SetTextColor(q->hDC,ui::ink);DrawTextW(q->hDC,name,-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(q->hDC,old);}
// A choice tile: the chosen one gets the accent outline, a tinted fill and a check mark; an unavailable one says why.
void drawChoice(DRAWITEMSTRUCT* q,wchar_t g,const std::wstring& about){
 const bool disabled=(q->itemState&ODS_DISABLED)!=0,chosen=GetPropW(q->hwndItem,L"WaymarkSelected")!=nullptr,hot=!disabled&&GetPropW(q->hwndItem,L"WaymarkHover")!=nullptr,focus=(q->itemState&ODS_FOCUS)&&!(q->itemState&ODS_NOFOCUSRECT);
 fill(q);RECT r=q->rcItem;ui::roundRect(q->hDC,r,ui::d(8),chosen?ui::tintAccent():ui::white,chosen?ui::accent:hot?ui::ruleStrong():ui::hairline(),chosen?1.6f:1.f);
 ui::glyph(q->hDC,RECT{r.left+ui::d(12),r.top,r.left+ui::d(40),r.bottom},g,disabled?ui::ruleStrong():ui::accent,18);
 wchar_t name[64]{};GetWindowTextW(q->hwndItem,name,64);const int mid=(r.top+r.bottom)/2;RECT n{r.left+ui::d(50),mid-ui::d(21),r.right-ui::d(30),mid};
 auto old=SelectObject(q->hDC,ui::strong);SetTextColor(q->hDC,disabled?ui::muted:ui::ink);DrawTextW(q->hDC,name,-1,&n,DT_LEFT|DT_BOTTOM|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
 RECT a{n.left,mid+ui::d(1),n.right,mid+ui::d(21)};SelectObject(q->hDC,ui::captionFont);SetTextColor(q->hDC,ui::muted);DrawTextW(q->hDC,about.c_str(),-1,&a,DT_LEFT|DT_TOP|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(q->hDC,old);
 if(chosen)ui::glyph(q->hDC,RECT{r.right-ui::d(30),r.top,r.right-ui::d(8),r.bottom},0xE73E,ui::accent,14);
 if(focus){RECT f=r;InflateRect(&f,-ui::d(3),-ui::d(3));DrawFocusRect(q->hDC,&f);}}
// The network drivers status: how many were found or picked, or that none were.
void drawDriverChip(DRAWITEMSTRUCT* q){fill(q);const auto count=!picked.empty()?pickedInfo.accepted:packages.size();
 const auto label=!picked.empty()?std::to_wstring(count)+(count==1?L" driver in your folder":L" drivers in your folder"):packages.empty()?std::wstring(L"None found"):std::to_wstring(count)+(count==1?L" WayNet pack":L" WayNet packs");
 ui::chip(q->hDC,q->rcItem,label,hasDrivers()?1:2,true);}

LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){if(LRESULT painted=0;ui::paintSurface(w,m,painted))return painted;switch(m){
 case WM_CREATE:{window=w;ui::init(w);ui::surface(w);
  heading=ui::canvasText(w,L"Waymark PE Builder",idHeading,ui::title);subtitle=ui::canvasText(w,L"Make a Waymark recovery USB stick or ISO from this PC's own Windows files.",idSubtitle);ui::secondary(subtitle);
  WNDCLASSW bodyClass{};bodyClass.hInstance=GetModuleHandleW(nullptr);
  bodyClass.lpszClassName=L"WaymarkPEBuilderBody";bodyClass.lpfnWndProc=bodyProc;
  bodyClass.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&bodyClass);
  bodyWindow=CreateWindowExW(WS_EX_CONTROLPARENT,bodyClass.lpszClassName,L"",
   WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN|WS_VSCROLL,0,0,1,1,w,nullptr,bodyClass.hInstance,nullptr);
  if(!bodyWindow)return -1;
  ui::surface(bodyWindow);
  const wchar_t* names[]={L"Start from",L"Make",L"Add to the image"};for(int i=0;i<3;++i)steps[i]=CreateWindowW(L"STATIC",names[i],WS_CHILD|SS_OWNERDRAW,0,0,1,1,bodyWindow,(HMENU)INT_PTR(idStep1+i),nullptr,nullptr);
  choices[0]=ui::button(bodyWindow,L"This PC",idRecovery);choices[1]=ui::button(bodyWindow,L"Windows media...",idMedia);choices[2]=ui::button(bodyWindow,L"Windows ADK",idAdk);
  sourceText=ui::text(bodyWindow,L"",idSourceText);ui::secondary(sourceText);
  targets[0]=ui::button(bodyWindow,L"ISO file",idIso);targets[1]=ui::button(bodyWindow,L"USB stick",idUsb);
  stickList=CreateWindowExW(0,WC_COMBOBOXW,L"",WS_CHILD|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,0,0,1,1,bodyWindow,(HMENU)idStick,nullptr,nullptr);SendMessageW(stickList,WM_SETFONT,(WPARAM)ui::body,FALSE);ui::dropdown(stickList);
  folderText=ui::text(bodyWindow,L"",idFolder,nullptr,SS_PATHELLIPSIS);change=ui::button(bodyWindow,L"Change...",idChange);nameText=ui::text(bodyWindow,L"",idName);ui::secondary(nameText);
  for(HWND* t:{&drivers,&pawnio}){*t=CreateWindowExW(0,L"BUTTON",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,bodyWindow,(HMENU)INT_PTR(t==&drivers?idDrivers:idPawnio),nullptr,nullptr);SendMessageW(*t,WM_SETFONT,(WPARAM)ui::body,FALSE);ui::toggle(*t);}
  SetWindowTextW(drivers,L"Network drivers");SetWindowTextW(pawnio,L"CPU temperatures (PawnIO, installed only inside Waymark PE when it starts)");
  driverChip=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,bodyWindow,(HMENU)idDriverChip,nullptr,nullptr);
  driverText=ui::text(bodyWindow,L"",idDriverText,ui::captionFont,SS_PATHELLIPSIS);ui::secondary(driverText);pick=ui::button(bodyWindow,L"Choose folder...",idPick);found=ui::button(bodyWindow,L"Use found pack",idFound);
  note=ui::canvasText(bodyWindow,L"Waymark never ships Windows files. The image is built from your own Windows for your own use. Do not share or redistribute it.",idNote,ui::captionFont);ui::secondary(note);
  summary=ui::canvasText(w,L"",idSummary,ui::captionFont,SS_ENDELLIPSIS);ui::secondary(summary);
  cardBox=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,bodyWindow,(HMENU)idCard,nullptr,nullptr);bannerBox=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,bodyWindow,(HMENU)idBanner,nullptr,nullptr);
  for(HWND control:{choices[0],choices[1],choices[2],targets[0],targets[1],stickList,change,drivers,found,pick,pawnio})
   SetWindowSubclass(control,revealFocus,6,0);
  build=ui::button(w,L"Build ISO",idBuild,true);openButton=ui::button(w,L"Open folder",idOpen,true);again=ui::button(w,L"Build another",idAgain);closeButton=ui::button(w,L"Close",idClose);copyButton=ui::button(w,L"Copy SHA-256",idCopy);
  kit=peb::kitFromBuilder(exeFolder());output=defaultOutput();adk=peb::adkRoot();packages=peb::catalogPackages();if(!packages.empty())SendMessageW(drivers,BM_SETCHECK,BST_CHECKED,0);
  // A removed folder is forgotten.
  if(const auto remembered=peb::rememberedDrivers();!remembered.empty()&&!usePicked(remembered,false))peb::rememberDrivers({});
  manifestOk=peb::readManifest(kit,manifest,manifestError);
  if(!manifestOk&&isPreview()){manifest={"0.9.8.5",{}};for(auto& n:peb::requiredFiles())manifest.files.push_back({n,""});for(auto& p:peb::pawnioPins())manifest.files.push_back({p.first,p.second});manifestOk=true;}
  // A PC without a recovery image starts on no choice; its tile says why, like the ADK tile when no ADK is installed.
  detectSource();if(!sourceOk){reasons[0]=L"No recovery image here";choice=-1;}
  if(adk.empty())reasons[2]=L"Not installed";
  refresh();layout();return 0;}
 case WM_SIZE:layout();return 0;
 case WM_MOUSEWHEEL:return SendMessageW(bodyWindow,m,a,b);
 case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(b)->ptMinTrackSize=minimumSize(w);return 0;
 case WM_DPICHANGED:ui::changeDpi(w,a,b);layout();return 0;
 case WM_COMMAND:switch(LOWORD(a)){
  case idRecovery:case idAdk:if(state==Setup){choice=LOWORD(a)==idRecovery?0:2;detectSource();refresh();}return 0;
  case idMedia:if(std::wstring folder;state==Setup&&hive_chooser::pickFolder(w,L"Choose a Windows 10 or 11 x64 USB stick, mounted ISO or its folder",folder)){choice=1;detectMedia(folder);refresh();}return 0;
  case idIso:case idUsb:if(state==Setup){toUsb=LOWORD(a)==idUsb;if(toUsb)refreshSticks();refresh();layout();}return 0;
  case idChange:if(toUsb){if(state==Setup){refreshSticks();refresh();}return 0;}if(std::wstring folder;state==Setup&&hive_chooser::pickFolder(w,L"Choose where to save the ISO",folder)){output=folder;refresh();}return 0;
  case idPick:if(std::wstring folder;state==Setup&&hive_chooser::pickFolder(w,L"Choose a folder with network drivers (a WayNet pack or your own .inf drivers)",folder)&&usePicked(folder,true)){peb::rememberDrivers(picked);refresh();layout();}return 0;
  case idFound:if(state==Setup){picked.clear();pickedInfo={};peb::rememberDrivers({});refresh();layout();}return 0;
  case idDrivers:case idPawnio:refresh();return 0;
  case idStick:if(HIWORD(a)==CBN_SELCHANGE)refresh();return 0;
  case idBuild:if(state==Setup)start();else if(state==Running&&!cancel){cancel=true;layout();}return 0;
  case idOpen:if(result.ok){const auto args=L"/select,\""+result.iso.wstring()+L"\"";ShellExecuteW(w,nullptr,L"explorer.exe",args.c_str(),nullptr,SW_SHOWNORMAL);}return 0;
  case idCopy:if(result.ok&&OpenClipboard(w)){EmptyClipboard();const auto text=peb::widen(result.sha256);if(HGLOBAL g=GlobalAlloc(GMEM_MOVEABLE,(text.size()+1)*sizeof(wchar_t))){if(void* p=GlobalLock(g)){memcpy(p,text.c_str(),(text.size()+1)*sizeof(wchar_t));GlobalUnlock(g);if(!SetClipboardData(CF_UNICODETEXT,g))GlobalFree(g);}else GlobalFree(g);}CloseClipboard();SetWindowTextW(copyButton,L"Copied");}return 0;
  case idAgain:state=Setup;result={};SetWindowTextW(copyButton,L"Copy SHA-256");detectSource();if(toUsb)refreshSticks();refresh();layout();return 0;
  case idClose:PostMessageW(w,WM_CLOSE,0,0);return 0;}
  break;
 case msgStep:{std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(b));if(state!=Running)return 0;const int phase=int(a);
  for(int i=0;i<int(card.steps.size());++i)card.steps[i].state=i<phase?progress_card::Done:i==phase?progress_card::Running:progress_card::Queued;
  card.detail=*text;card.indeterminate=true;card.itemPermille=-1;InvalidateRect(cardBox,nullptr,FALSE);SetWindowTextW(cardBox,progress_card::summary(card).c_str());return 0;}
 case msgPermille:card.indeterminate=false;card.permille=int(a);card.showPercent=true;InvalidateRect(cardBox,nullptr,FALSE);return 0;
 case msgDone:finish(reinterpret_cast<peb::Outcome*>(b));return 0;
 case WM_TIMER:if(a==1&&state==Running&&card.indeterminate){card.sweep=(card.sweep+12)%1000;InvalidateRect(cardBox,nullptr,FALSE);}return 0;
 case WM_CLOSE:if(state==Running){cancel=true;closeWhenDone=true;layout();ui::notify(w,L"Waymark PE Builder",L"The build stops after the current step.",L"The window closes when the working copy is cleaned up. Nothing is published.",TD_INFORMATION_ICON);return 0;}break;
 case WM_DEVICECHANGE:
  if(usbConnection)usbConnection->deviceChange(a,b);
  if(state==Setup&&toUsb&&!usbConnection){refreshSticks();refresh();}
  return TRUE;
 case WM_CTLCOLORSTATIC:case WM_CTLCOLORBTN:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
 case WM_NOTIFY:if(LRESULT drawn=0;ui::customDraw(b,drawn))return drawn;break;
 case WM_DRAWITEM:{auto d=reinterpret_cast<DRAWITEMSTRUCT*>(b);const int id=int(d->CtlID);
  if(id>=idStep1&&id<=idStep3){ui::buffered(d,[id](DRAWITEMSTRUCT* q){drawStep(q,id-idStep1+1);});return TRUE;}
  if(id>=idRecovery&&id<=idAdk){const int i=id-idRecovery;ui::buffered(d,[i](DRAWITEMSTRUCT* q){drawChoice(q,sourceInfo[i].glyph,reasons[i].empty()?sourceInfo[i].about:reasons[i]);});return TRUE;}
  if(id==idIso||id==idUsb){const int i=id-idIso;ui::buffered(d,[i](DRAWITEMSTRUCT* q){drawChoice(q,targetInfo[i].glyph,targetInfo[i].about);});return TRUE;}
  if(id==idDriverChip){ui::buffered(d,drawDriverChip);return TRUE;}
  if(id==idCard){ui::buffered(d,[](DRAWITEMSTRUCT* q){progress_card::draw(q->hDC,q->rcItem,card,ui::progressStyle());});return TRUE;}
  if(id==idBanner){ui::buffered(d,[](DRAWITEMSTRUCT* q){RECT r=q->rcItem;ui::banner(q->hDC,r,result.ok?1:result.cancelled?2:3,bannerHeadline(),ui::ground,ui::d(40));
   RECT t{r.left+ui::d(50),r.top+ui::d(38),r.right-ui::d(14),r.bottom-ui::d(8)};auto old=SelectObject(q->hDC,ui::body);SetTextColor(q->hDC,ui::muted);SetBkMode(q->hDC,TRANSPARENT);
   DrawTextW(q->hDC,bannerDetail().c_str(),-1,&t,detailFormat);SelectObject(q->hDC,old);});return TRUE;}
  if(ui::drawButton(b))return TRUE;break;}
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(a,b))return 0;[[fallthrough]];
 case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:ui::changeDpi(w,MAKELONG(ui::dpi,ui::dpi),0);ui::surface(bodyWindow);layout();return 0;
 case WM_DESTROY:cancel=true;if(worker.joinable())worker.join();usbConnection.reset();ui::cleanup();PostQuitMessage(0);return 0;}
 return DefWindowProcW(w,m,a,b);}
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
 // Runs as administrator: never load a DLL from beside the exe.
 SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
 int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);std::wstring previewState;bool previewUsb=false;
 if(argv){for(int i=1;i<argc;++i){if(i+1<argc&&!wcscmp(argv[i],L"--show"))previewState=argv[i+1];if(!wcscmp(argv[i],L"--usb"))previewUsb=true;}LocalFree(argv);}
 ui::awareness();INITCOMMONCONTROLSEX c{sizeof(c),ICC_STANDARD_CLASSES};InitCommonControlsEx(&c);
 // asInvoker: started from Waymark it shares Waymark's one administrator prompt; started any other way it explains and stops.
 if(!isPreview()&&!ui::elevated()){ui::notify(nullptr,L"Waymark PE Builder",L"Start the PE Builder from Waymark.",L"It needs the administrator rights Waymark already has. Open Waymark and choose Waymark PE.");return 1;}
 WNDCLASSW wc{};wc.hInstance=instance;wc.lpszClassName=L"WaymarkPEBuilder";wc.lpfnWndProc=proc;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);
 HWND w=CreateWindowExW(WS_EX_COMPOSITED|WS_EX_CONTROLPARENT,wc.lpszClassName,L"Waymark PE Builder",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,840,780,nullptr,nullptr,instance,nullptr);
 if(!w)return 1;
 ui::initialSize(w,840,780);SetTimer(w,1,30,nullptr);ShowWindow(w,show);
 scripted=isPreview()&&!previewState.empty();
 if(isPreview()&&previewUsb)SendMessageW(w,WM_COMMAND,idUsb,0);
 if(isPreview()&&!previewState.empty())showPreviewState(previewState);
 MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){if(!IsDialogMessageW(w,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}}
 return int(msg.wParam);}
