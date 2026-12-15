// Main landing shell; every Home and catalog command opens a native tool or a Windows shortcut.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <memory>
#include <thread>
#include <cstdio>
#include <atomic>
#include "home_update_check.hpp"
#include "checked_tool_launch.hpp"
#include "network_catalog_runtime.hpp"
#include "native_ui.hpp"
#include "home_model.hpp"
#include "app_preferences.hpp"
#include "workspace_ui.hpp"
#include "home_status.hpp"
#include "desktop_info_ui.hpp"
#include "pixel_test.hpp"
#include "window_identifier.hpp"
#include "network_drives.hpp"
#include "product_keys.hpp"
#include "pe_keyboard.hpp"
#include "packed_runtime.hpp"
#include "runtime_home.hpp"
#include "update_dialog.hpp"
#pragma comment(lib,"user32.lib")

namespace {
#if defined(_M_ARM64)
constexpr bool nativeArm64=true;
#else
constexpr bool nativeArm64=false;
#endif
constexpr UINT StatusReady=WM_APP+52; // the This PC figures arrive from the worker
constexpr int FirstStatusControl=49;
constexpr int DriveHealthCell=-2;
constexpr int statusTools[]={-1,DriveHealthCell,8,5}; // Windows version is context; drive space opens Drive Health, the others their Home tool.
constexpr unsigned DriveHealthCommand=60024;
constexpr int RecentControl=48,MoreControl=37,FindControl=620,BenchLogControl=621,CopyContextControl=622; // Find a tool (header) and Open bench log (Recent card)
std::thread statusWorker;
home_status::Figures collectedStatus; // read on the UI thread after joining the collector
bool statusDirty=false,statusRefreshRequested=false;
bool firstPaintPending=false,packedToolsPending=false;
runtime_home::StartupTiming startupTiming;
HWND heading,subtitle,groups[home::groupCounts.size()+1],statusCells[_countof(statusTools)],buttons[home::tools.size()],links[home::links.size()],notice,recentCard,moreButton,findBox,benchLink,copyContext;
HMENU moreMenu=nullptr; // the ⋯ button's commands (the old menu bar)
std::wstring noticeText;int noticeLevel=0;int scrollPosition=0,homeContent=0,homeView=0,homeGlide=0;bool homeGliding=false;bool previewBlocked=false;bool preview=false,catalogOpen=false;
home::Wheel wheel;
bool homeLargeIcons=false;DWORD workspacePrefsError=0;
void message(HWND window,const std::wstring& text,int level=0);
constexpr int UpdateControl=623,UpdateAction=624,LaterCommand=625;
constexpr UINT UpdateTimer=104,UpdateAnimationTimer=105,UpdateRetryTimer=106;
HWND updateButton,updateTip,updatePanel,updateTitle,updateDetail,updateMore,updateAction,later;
std::array<HWND,4> updateLines{};
home_updates::Highlights releaseHighlights;
bool offeredWayNet=false;
std::wstring updateTipText,previewUpdate;
std::string dismissedUpdate;
home_updates::Result updateResult;
bool updatePe=false,automaticUpdates=true,manualResult=false,checkingUpdate=false,followWithManual=false;
ULONGLONG pulseStarted=0;
struct UpdateWork {
 std::atomic<bool> ready{false};
 std::optional<home_updates::Result> result;
 bool manual=false;
};
std::shared_ptr<UpdateWork> updateWork;
bool updateAllowed(){return !updater::peSession();}
void closeUpdatePanel(bool restoreFocus=false);
std::wstring updateText(const std::string& text){
 if(text.empty())return {};
 const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0);
 std::wstring result(size_t(count),L'\0');
 if(count)MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),result.data(),count);
 return result;
}
DWORD (*loadWorkspacePrefs)(app_preferences::Snapshot&)=nullptr;
constexpr UINT DesktopCloseTimer=103;
constexpr int DesktopCommand=36;
desktop_info_ui::Hooks desktopHooks;
std::unique_ptr<desktop_info_ui::Panel> desktopPanel;
bool desktopStartupAttempted=false,homeClosing=false;
void updateDesktopMenu(HWND window){if(auto menu=moreMenu?moreMenu:GetMenu(window))CheckMenuItem(menu,DesktopCommand,MF_BYCOMMAND|(desktopPanel&&desktopPanel->controller().visible()?MF_CHECKED:MF_UNCHECKED));}
UINT_PTR (*armDesktopClose)(HWND)=[](HWND window){return SetTimer(window,DesktopCloseTimer,40,nullptr);};
void desktopFailure(HWND window,const wchar_t* text)noexcept{try{message(window,text);}catch(...){SetWindowTextW(subtitle,text);}}
void showDesktop(HWND window,const app_preferences::Config& config,bool activate)noexcept{try{
 if(homeClosing)return;
 if(!desktopPanel){auto panel=std::make_unique<desktop_info_ui::Panel>(desktopHooks);if(!panel->create(window)){message(window,L"Desktop Information could not open. Try again from Tools.");return;}desktopPanel=std::move(panel);}
 desktopPanel->show(config.desktopFields,activate);updateDesktopMenu(window);
 }catch(...){desktopFailure(window,L"Desktop Information could not open or refresh. Try again from Tools.");}
}
void initializeDesktop(HWND window)noexcept{
 if(desktopStartupAttempted)return;desktopStartupAttempted=true;if(preview||!loadWorkspacePrefs)return;
 try{app_preferences::Snapshot saved;const DWORD error=loadWorkspacePrefs(saved);if(error)desktopFailure(window,L"Desktop Information preferences could not be read. Review Preferences and retry from Tools.");else if(saved.config.desktopOnStartup)showDesktop(window,saved.config,false);}catch(...){desktopFailure(window,L"Desktop Information preferences could not be read. Review Preferences and retry from Tools.");}
}
void toggleDesktop(HWND window)noexcept{try{
 if(homeClosing)return;
 if(desktopPanel&&desktopPanel->controller().visible()){desktopPanel->hide();updateDesktopMenu(window);return;}
 app_preferences::Snapshot saved;const DWORD error=loadWorkspacePrefs?loadWorkspacePrefs(saved):ERROR_NOT_READY;
 if(error){message(window,L"Desktop Information preferences could not be read (Windows error "+std::to_wstring(error)+L"). Review Preferences and retry from Tools.");return;}
 showDesktop(window,saved.config,true);
 }catch(...){desktopFailure(window,L"Desktop Information could not open or refresh. Try again from Tools.");}
}
void closeHome(HWND window){
 homeClosing=true;
 if(desktopPanel&&!desktopPanel->beginShutdown()){EnableWindow(window,FALSE);if(!armDesktopClose(window)){EnableWindow(window,TRUE);desktopFailure(window,L"Waiting for Desktop Information to finish its refresh. Close Waymark again in a moment.");}return;}
 desktopPanel.reset();KillTimer(window,DesktopCloseTimer);DestroyWindow(window);
}
inline constexpr wchar_t workspacePreferenceWarning[]=L"Saved workspace preferences could not be read. The current Home appearance is retained. Review Preferences before saving changes.";
void showCatalog(HWND window,bool show);
void fonts();
void dispatchFeature(HWND window,const workspace::Feature& feature);
const wchar_t* homeSubtitle(){return preview?L"Interface preview: tool launching is disabled.":L"Repair, diagnostics and workspace tools.";}
std::wstring folder(){wchar_t path[32768]{};const DWORD n=GetModuleFileNameW(nullptr,path,32768);if(!n||n>=32768)return {};std::wstring value(path,n);return value.substr(0,value.find_last_of(L"\\/")+1);}
std::wstring fullPath(const wchar_t* relative){wchar_t path[32768]{};const auto input=folder()+relative;const DWORD n=GetFullPathNameW(input.c_str(),32768,path,nullptr);return n&&n<32768?path:L"";}
bool exists(const std::wstring& path){const DWORD attributes=GetFileAttributesW(path.c_str());return attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));}
constexpr int PowerButton=100;std::wstring failures;
bool shellReal(SHELLEXECUTEINFOW& launch){return ShellExecuteExW(&launch)!=FALSE;}
bool requestPower(workspace::Power power){
 const DWORD reason=SHTDN_REASON_MAJOR_OTHER|SHTDN_REASON_FLAG_PLANNED;
 if(power==workspace::Power::SignOut)return ExitWindowsEx(EWX_LOGOFF,reason)!=FALSE; // signing out needs no shutdown privilege
 if(power==workspace::Power::None)return false;
 HANDLE token=nullptr;TOKEN_PRIVILEGES privileges{};privileges.PrivilegeCount=1;privileges.Privileges[0].Attributes=SE_PRIVILEGE_ENABLED;
 if(!OpenProcessToken(GetCurrentProcess(),TOKEN_ADJUST_PRIVILEGES|TOKEN_QUERY,&token))return false;
 const bool enabled=LookupPrivilegeValueW(nullptr,SE_SHUTDOWN_NAME,&privileges.Privileges[0].Luid)&&AdjustTokenPrivileges(token,FALSE,&privileges,0,nullptr,nullptr)&&GetLastError()==ERROR_SUCCESS;
 const DWORD error=enabled?ERROR_SUCCESS:GetLastError();CloseHandle(token);if(!enabled){SetLastError(error);return false;}
 const DWORD result=InitiateShutdownW(nullptr,nullptr,0,power==workspace::Power::Restart?SHUTDOWN_RESTART:SHUTDOWN_POWEROFF,reason);SetLastError(result);return result==ERROR_SUCCESS;
}
bool (*shellRun)(SHELLEXECUTEINFOW&)=shellReal;
bool (*powerRun)(workspace::Power)=requestPower;
int (*askUser)(TASKDIALOGCONFIG&)=[](TASKDIALOGCONFIG& dialog){return ui::askConfig(dialog);};
// An open WayFix window (its window class) is brought forward instead of starting a second copy.
HWND findFixesReal(){return FindWindowW(L"WaymarkWindowsFixes",nullptr);}
void forwardReal(HWND w){if(IsIconic(w))ShowWindow(w,SW_RESTORE);SetForegroundWindow(w);}
HWND (*findFixes)()=findFixesReal;
/* The window found by class name is trusted only when its process runs the Waymark Fixes exe we would launch: any program can register that window class. */
bool sameImageReal(HWND w,const std::wstring& expected){DWORD pid=0;GetWindowThreadProcessId(w,&pid);if(!pid||expected.empty())return false;HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!p)return false;wchar_t image[32768]{};DWORD n=32768;const bool got=QueryFullProcessImageNameW(p,0,image,&n)!=FALSE;CloseHandle(p);return got&&_wcsicmp(image,expected.c_str())==0;}
bool (*sameImage)(HWND,const std::wstring&)=sameImageReal;
void (*bringForward)(HWND)=forwardReal; /* WM_COPYDATA "WFX1" with the UTF-16 arguments ("--fix 3289") tells the open window which fix to tick; a hung window is not waited for */ bool sendFixReal(HWND w,const wchar_t* text){COPYDATASTRUCT c{0x57465831,DWORD((wcslen(text)+1)*sizeof(wchar_t)),const_cast<wchar_t*>(text)};DWORD_PTR result=0;return SendMessageTimeoutW(w,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&c),SMTO_ABORTIFHUNG,2000,&result)&&result;} bool (*sendFix)(HWND,const wchar_t*)=sendFixReal; /* false: WayFix did not take the fix (busy, hung or refused) */
const wchar_t* toolPath(int index){
 if constexpr(nativeArm64)return home::arm64ToolPath(index);
#ifdef _WIN64
 return home::tools[size_t(index)].x64;
#else
 return home::tools[size_t(index)].x86;
#endif
}
const wchar_t* linkPath(const home::Link& link){
 if(!link.x64)return toolPath(link.tool); // a WayDisk mode
 if constexpr(nativeArm64)return nullptr;
#ifdef _WIN64
 return link.x64;
#else
 return link.x86;
#endif
}
// The Fixes and WayLog figures live in the status strip only; cards show availability.
// Waymark PE (the PE Builder) builds recovery media from Windows: it is x64 only and is not offered inside Waymark PE.
constexpr int PeBuilderTool=18;
bool (*isPEEnvironment)()=nullptr;
bool insidePE(){return isPEEnvironment&&isPEEnvironment();}
void refreshAvailability(){for(int i=0;i<int(home::tools.size());++i){const auto& t=home::tools[size_t(i)];const auto path=i==PeBuilderTool&&insidePE()?nullptr:toolPath(i);const bool available=path&&(preview||packedToolsPending||t.command==home::Catalog||exists(fullPath(path)));
 ui::tileState(buttons[i],!path?(i==PeBuilderTool&&insidePE()?L"Not inside Waymark PE":i==PeBuilderTool&&!nativeArm64?L"Needs 64-bit Windows":L"Unavailable on ARM64"):!available?L"Files missing":!nativeArm64&&t.command&&t.command!=home::Catalog?L"Original screen":nullptr,available?1:2);EnableWindow(buttons[i],available);}
 for(size_t i=0;i<home::links.size();++i){const auto path=linkPath(home::links[i]);EnableWindow(links[i],path&&(preview||packedToolsPending||exists(fullPath(path))));}
 for(int i=1;i<int(_countof(statusTools));++i)EnableWindow(statusCells[i],IsWindowEnabled(buttons[statusTools[i]==DriveHealthCell?10:statusTools[i]]));}
const wchar_t* statusName(int cell){return statusTools[cell]==DriveHealthCell?L"Drive Health":home::tools[size_t(statusTools[cell])].name;}
std::wstring headerText(){const auto context=home_status::context();if(preview)return std::wstring(homeSubtitle())+(context.empty()?L"":L"  \x00B7  "+context);return context.empty()?homeSubtitle():context;}
void labelStatus(){
 for(int i=0;i<int(_countof(statusTools));++i){
  const auto figure=home_status::cell(i);
  const auto name=(i?std::wstring(statusName(i))+L": ":L"")+home_status::displayValue(figure)+(i?L" ":L". ")+figure.label; // screen readers: "81 GB free of 86 GB on C:"; the Windows cell is two sentences
  SetWindowTextW(statusCells[i],name.c_str());InvalidateRect(statusCells[i],nullptr,FALSE);
 }
 if(!catalogOpen)SetWindowTextW(subtitle,headerText().c_str());
}
void refreshStatus(HWND window){
 if(firstPaintPending||!statusRefreshRequested||statusWorker.joinable()||!home_status::collector||homeClosing)return;
 const auto collect=home_status::collector;
 try{statusWorker=std::thread([window,collect]{
  const auto gathering=startupTiming.clock();
  home_status::Figures result;
  try{collect(result);}catch(...){result.ready=false;}
  startupTiming.record(L"collect system status",gathering);
  collectedStatus=std::move(result);
  PostMessageW(window,StatusReady,0,0);
 });statusRefreshRequested=false;}catch(...){}
}
// Explicit production boundary: Home previews and included-source GUI fixtures never probe HKLM.
// A Windows shortcut is offered only when this Windows has its program: GPEdit is not part of Home editions, and
// Waymark PE has few of them. Settings links (ms-settings:, windowsdefender:) need the full Windows shell.
bool windowsToolMissing(const workspace::Feature& feature){
#ifdef _WIN64
 const wchar_t* file=feature.x64;
#else
 const wchar_t* file=feature.x86;
#endif
 if(!feature.windows||!file||!*file)return false;
 if(wcschr(file,L':'))return isPEEnvironment&&isPEEnvironment();
 wchar_t found[MAX_PATH]{};if(SearchPathW(nullptr,file,nullptr,MAX_PATH,found,nullptr))return false;
 // A 32-bit Waymark on 64-bit Windows sees SysWOW64 as System32; Sysnative is the real one.
 wchar_t windows[MAX_PATH]{};const UINT n=GetWindowsDirectoryW(windows,MAX_PATH);if(!n||n>=MAX_PATH)return true;const auto native=std::wstring(windows)+L"\\Sysnative\\"+file;
 return GetFileAttributesW(native.c_str())==INVALID_FILE_ATTRIBUTES;
}
const wchar_t* blockedFeature(const workspace::Feature& feature){
 if(feature.unavailable)return feature.unavailable;
 if(windowsToolMissing(feature))return L"This Windows does not include this tool.";
 if(feature.peOnly&&(!isPEEnvironment||!isPEEnvironment()))return L"Available only while running Waymark PE.";
 if constexpr(nativeArm64)if(workspace::powerAction(feature.command)==workspace::Power::None&&!workspace::arm64Path(feature))return L"A native ARM64 build of this tool is unavailable.";
 if(preview||packedToolsPending||feature.windows||workspace::powerAction(feature.command)!=workspace::Power::None)return nullptr;
 const wchar_t* path=nativeArm64?workspace::arm64Path(feature):feature.tool>=0?toolPath(feature.tool):
#ifdef _WIN64
 feature.x64;
#else
 feature.x86;
#endif
 return !exists(fullPath(path?path:L"Waymark.exe"))?L"Tool files are missing. Use the complete Waymark folder.":nullptr;
}
void layoutHome(HWND window){
 RECT r{};GetClientRect(window,&r);const int width=MulDiv(r.right,96,int(ui::dpi)),height=MulDiv(r.bottom,96,int(ui::dpi));
 if(catalogOpen){ui::symbolSize(ui::brandControl,40);ui::place(ui::brandControl,24,16,40,40);ui::place(heading,80,12,width-288,34);ui::place(subtitle,80,48,width-288,23);catalog::layout(window,width,height);return;}
 const int recentRows=int(home_status::now.recent.size());
 const int noticeHeight=noticeText.empty()?0:44;
 auto& board=home_status::now.board;const int findingsHeight=home_findings::height(board,width);
 const auto g=home::geometry(width,noticeHeight>0,recentRows,height,noticeHeight,findingsHeight);
 // With the scrollbar showing, the page may fit in one view at the full width (wide rows grow to fill it): hide the bar and
 // lay out again, so a window reaches the same layout whichever way it was resized.
 if(GetWindowLongPtrW(window,GWL_STYLE)&WS_VSCROLL){const int bar=MulDiv(GetSystemMetricsForDpi(SM_CXVSCROLL,UINT(ui::dpi)),96,int(ui::dpi));
  if(home::geometry(width+bar,noticeHeight>0,recentRows,height,noticeHeight,findingsHeight).body.height<=height){scrollPosition=0;SCROLLINFO hide{sizeof(hide),SIF_RANGE|SIF_PAGE|SIF_POS,0,0,UINT(height),0,0};SetScrollInfo(window,SB_VERT,&hide,TRUE);
   if(!(GetWindowLongPtrW(window,GWL_STYLE)&WS_VSCROLL)){layoutHome(window);return;}}}
 scrollPosition=std::clamp(scrollPosition,0,std::max(0,g.body.height-height));homeContent=g.body.height;homeView=height;
 SCROLLINFO s{sizeof(s),SIF_RANGE|SIF_PAGE|SIF_POS,0,g.body.height-1,UINT(height),scrollPosition,0};SetScrollInfo(window,SB_VERT,&s,TRUE);
 RECT current{};GetClientRect(window,&current);if(current.right!=r.right){layoutHome(window);return;}
 std::vector<std::pair<HWND,layout::Box>> positions;positions.reserve(26);
 const auto place=[&](HWND control,int x,int y,int w,int h){positions.push_back({control,{ui::d(x),ui::d(y-scrollPosition),ui::d(w),ui::d(h)}});};
 // Slim header: the mark, "Waymark", one context line (model, serial) and the ⋯ menu button.
 const int findWidth=std::clamp(width/4,180,280);
 const int headerRoom=width-148-findWidth-(updateButton?40:0);
 if(updateButton)place(updateButton,width-108-findWidth,18,32,32);
 ui::symbolSize(ui::brandControl,32);place(ui::brandControl,24,18,32,32);place(heading,68,14,headerRoom,24);place(subtitle,68,38,headerRoom,20);place(moreButton,width-60,18,36,32);
 ui::clearCards(window);
 ui::card(window,g.strip.x,g.strip.y-scrollPosition,g.strip.w,g.strip.h);
 const int cellWidth=g.strip.w/int(_countof(statusTools));
 for(int i=0;i<int(_countof(statusTools));++i)
  place(statusCells[i],g.strip.x+i*cellWidth+1,g.strip.y+8,cellWidth-2,g.strip.h-16); // a 1 DIP gap each side: rounded positions never cover a neighbour's divider
 if(bool(GetWindowLongPtrW(recentCard,GWL_STYLE)&WS_VISIBLE)!=(recentRows>0))ShowWindow(recentCard,recentRows>0?SW_SHOWNA:SW_HIDE);
 if(bool(GetWindowLongPtrW(benchLink,GWL_STYLE)&WS_VISIBLE)!=(recentRows>0))ShowWindow(benchLink,recentRows>0?SW_SHOWNA:SW_HIDE);
 ui::card(window,g.findings.x,g.findings.y-scrollPosition,g.findings.w,g.findings.h);home_findings::layout(g.findings,board,place);
 if(recentRows>0){ui::card(window,g.recent.x,g.recent.y-scrollPosition,g.recent.w,g.recent.h);place(recentCard,g.recent.x+1,g.recent.y+8,g.recent.w-2,g.recent.h-16); /* square child, clear of the rounded corners */ place(benchLink,g.recent.x+g.recent.w-188,g.recent.y+6,172,28);}
 for(const auto& c:g.cards)ui::card(window,c.x,c.y-scrollPosition,c.w,c.h);
 for(size_t i=0;i<_countof(groups);++i){const auto& b=g.groups[i];place(groups[i],b.x,b.y,b.w,b.h);}
 for(int i=0;i<int(home::tools.size());++i){const auto& b=g.body.tiles[size_t(i)];place(buttons[i],b.x,b.y,b.w,b.h);}
 for(size_t i=0;i<home::links.size();++i){const auto& b=g.links[i];place(links[i],b.x,b.y,b.w,b.h);if(g.linkGlyphs)SetPropW(links[i],L"WaymarkLinkGlyph",(HANDLE)(INT_PTR)home::links[i].glyph);else RemovePropW(links[i],L"WaymarkLinkGlyph");}
 const bool showNotice=!noticeText.empty();if(bool(GetWindowLongPtrW(notice,GWL_STYLE)&WS_VISIBLE)!=showNotice)ShowWindow(notice,showNotice?SW_SHOWNA:SW_HIDE);
 place(notice,g.notice.x,g.notice.y,g.notice.w,noticeHeight);
 constexpr UINT flags=SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|SWP_NOCOPYBITS;
 HDWP batch=BeginDeferWindowPos(int(positions.size()));for(const auto& entry:positions){if(!batch)break;const auto& b=entry.second;batch=DeferWindowPos(batch,entry.first,nullptr,b.x,b.y,b.w,b.h,flags);}
 const bool placed=batch&&EndDeferWindowPos(batch);if(!placed)for(const auto& entry:positions){const auto& b=entry.second;SetWindowPos(entry.first,nullptr,b.x,b.y,b.w,b.h,flags);}
 ui::place(findBox,width-68-findWidth,20-scrollPosition,findWidth,30); // ui::place gives a field its frame and padding
 {const auto shown=home_status::context();const bool copyable=!shown.empty();if(bool(GetWindowLongPtrW(copyContext,GWL_STYLE)&WS_VISIBLE)!=copyable)ShowWindow(copyContext,copyable?SW_SHOWNA:SW_HIDE);
  if(copyable){const auto line=headerText();HDC dc=GetDC(subtitle);const auto old=SelectObject(dc,ui::body);SIZE extent{};GetTextExtentPoint32W(dc,line.c_str(),int(line.size()),&extent);SelectObject(dc,old);ReleaseDC(subtitle,dc);
   const int room=headerRoom,textWidth=MulDiv(extent.cx,96,int(ui::dpi));ui::place(subtitle,68,38-scrollPosition,std::min(room-32,textWidth+4),20);ui::place(copyContext,68+std::min(room-32,textWidth+4)+4,34-scrollPosition,28,28);}}
 ui::laidOut(window);
}
void showCatalog(HWND window,bool show){if(show&&!catalog::list){catalog::create(window,blockedFeature);fonts();}ui::composite(window,!show);KillTimer(window,19);homeGliding=false;refreshAvailability();catalogOpen=show;for(HWND c:statusCells)ShowWindow(c,show?SW_HIDE:SW_SHOWNA);for(HWND c:buttons)ShowWindow(c,show?SW_HIDE:SW_SHOWNA);for(HWND c:groups)ShowWindow(c,show?SW_HIDE:SW_SHOWNA);for(HWND c:links)ShowWindow(c,show?SW_HIDE:SW_SHOWNA);ShowWindow(moreButton,show?SW_HIDE:SW_SHOWNA);ShowWindow(findBox,show?SW_HIDE:SW_SHOWNA);ShowWindow(copyContext,SW_HIDE);ShowWindow(notice,SW_HIDE);closeUpdatePanel();if(updateButton)ShowWindow(updateButton,show?SW_HIDE:SW_SHOWNA);ShowWindow(recentCard,SW_HIDE);ShowWindow(benchLink,SW_HIDE);if(show)home_findings::hide();else home_findings::sync(home_status::now.board);catalog::visible(show);fonts();SetWindowTextW(heading,show?L"All tools":L"Waymark");SetWindowTextW(subtitle,preview&&show?homeSubtitle():show?L"Find tools by name or category. Select one to see its details.":headerText().c_str());ShowScrollBar(window,SB_VERT,show?FALSE:TRUE);if(show)catalog::fill();layoutHome(window);SetFocus(show?catalog::search:buttons[7]);}
// All tools is grouped, so display order is not item order: a row is visible when its rectangle lies inside the list.
bool rowVisible(int row){RECT item{},view{};if(row<0||!ListView_GetItemRect(catalog::list,row,&item,LVIR_BOUNDS))return false;GetClientRect(catalog::list,&view);return item.top>=0&&item.bottom<=view.bottom;}
// Wheel and scrollbar move the page with ui::scrollBy (no relayout per step); layoutHome still places at y-scroll on size and content changes.
void homeScrollTo(HWND window,int next){next=std::clamp(next,0,std::max(0,homeContent-homeView));if(next==scrollPosition)return;closeUpdatePanel();const int from=scrollPosition;scrollPosition=next;ui::scrollPage(window,from,next);SCROLLINFO s{sizeof(s),SIF_POS};s.nPos=scrollPosition;SetScrollInfo(window,SB_VERT,&s,TRUE);}
void message(HWND window,const std::wstring& text,int level){if(catalogOpen&&!level){SetWindowTextW(catalog::status,text.c_str());return;}if(catalogOpen)showCatalog(window,false);noticeLevel=level;noticeText=text;SetWindowTextW(notice,text.c_str());scrollPosition=0;layoutHome(window);}
using home_updates::Dot;
using home_updates::State;

bool hasUpdateResult(){return updateResult.checkedMs&&(automaticUpdates||manualResult);}
Dot updateDot(){return home_updates::dot(updatePe,checkingUpdate,updateResult.checkedMs!=0,automaticUpdates||manualResult,updateResult.state);}

std::wstring updateTime(const wchar_t* format){
 if(!updateResult.checkedMs)return L"";
 constexpr std::int64_t epoch=11644473600000LL;
 if(updateResult.checkedMs>INT64_MAX/10000-epoch)return L"";
 ULARGE_INTEGER ticks{};ticks.QuadPart=static_cast<ULONGLONG>(updateResult.checkedMs+epoch)*10000;
 FILETIME utc{ticks.LowPart,ticks.HighPart},local{};
 SYSTEMTIME time{};
 wchar_t text[64]{};
 if(FileTimeToLocalFileTime(&utc,&local)&&FileTimeToSystemTime(&local,&time))
  GetTimeFormatW(LOCALE_USER_DEFAULT,0,&time,format,text,_countof(text));
 return text;
}

std::wstring releaseDateText(const std::string& date){
 if(!home_updates::releaseDate(date))return {};
 SYSTEMTIME time{};
 time.wYear=WORD(std::stoi(date.substr(0,4)));
 time.wMonth=WORD(std::stoi(date.substr(5,2)));
 time.wDay=WORD(std::stoi(date.substr(8,2)));
 wchar_t formatted[64]{};
 return GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,0,&time,L"d MMM yyyy",formatted,_countof(formatted),nullptr)
        ?L"Released "+std::wstring(formatted):L"";
}

const wchar_t* updateDownload(){
 if(exists(fullPath(L"..\\..\\..\\waymark-install.ini")))return L"Setup";
 return PackedMaintenance()?L"Portable":L"Portable Plain";
}

int wrapUpdateLine(HWND control,std::wstring text,int width){
 HDC dc=GetDC(control);
 if(!dc)return 0;
 const auto old=SelectObject(dc,ui::body);
 TEXTMETRICW metric{};
 GetTextMetricsW(dc,&metric);
 const int limit=2*metric.tmHeight;
 const auto height=[&](const std::wstring& line){
  RECT area{0,0,ui::d(width),0};
  DrawTextW(dc,line.c_str(),int(line.size()),&area,DT_WORDBREAK|DT_CALCRECT|DT_NOPREFIX);
  return int(area.bottom);
 };
 if(height(text)>limit){
  size_t begin=0,end=text.size();
  while(begin+1<end){
   const auto middle=begin+(end-begin)/2;
   if(height(text.substr(0,middle)+L"\x2026")<=limit)begin=middle;else end=middle;
  }
  if(begin&&text[begin-1]>=0xd800&&text[begin-1]<=0xdbff)--begin;
  text=text.substr(0,begin)+L"\x2026";
 }
 const int pixels=(std::min)(height(text),limit);
 SelectObject(dc,old);
 ReleaseDC(control,dc);
 SetWindowTextW(control,text.c_str());
 return (pixels*96+int(ui::dpi)-1)/int(ui::dpi);
}

std::wstring availableTitle(){return L"Waymark "+updateText(updateResult.version)+L" is available";}

void closeUpdatePanel(bool restoreFocus){
 if(!updatePanel||!IsWindowVisible(updatePanel))return;
 ShowWindow(updatePanel,SW_HIDE);
 if(restoreFocus&&IsWindowVisible(updateButton))SetFocus(updateButton);
}

void paintIndicator(HDC dc,int x,int y,bool pulse,COLORREF back=ui::ground){
 const auto dot=updateDot();
 if(dot==Dot::Hidden)return;
 if(dot==Dot::Spinner){
  // A turning arc on a faint track (one turn a second), like the Windows busy ring; it stands still when animations are off.
  const int r=ui::d(6);
  const float turn=ui::glideOn()?float(GetTickCount64()%1000)*0.36f:0.f;
  ui::ring(dc,{x-r,y-r,x+r,y+r},0.3,ui::tintFill(),ui::accent,float(std::max(2,ui::d(2))),turn-90.f);
  return;
 }
 const bool dark=299*GetRValue(back)+587*GetGValue(back)+114*GetBValue(back)<128000;
 const COLORREF color=dark?RGB(76,207,135):RGB(20,128,65);
 const auto elapsed=GetTickCount64()-pulseStarted;
 if(pulse&&pulseStarted&&elapsed<1000&&ui::glideOn()&&!ui::highContrast){
  const int radius=ui::d(4+int(elapsed*4/1000));
  const auto fade=static_cast<BYTE>(195+elapsed*50/1000);
  ui::roundRect(dc,{x-radius,y-radius,x+radius,y+radius},radius,RGB(fade,245,fade),CLR_NONE);
 }
 const int r=ui::d(pulse?5:4);
 if(pulse){const int ring=r+std::max(1,ui::d(1));ui::roundRect(dc,{x-ring,y-ring,x+ring,y+ring},ring,back,CLR_NONE);}
 ui::roundRect(dc,{x-r,y-r,x+r,y+r},r,ui::highContrast?ui::ink:color,CLR_NONE);
}

LRESULT CALLBACK updatePanelProc(HWND panel,UINT msg,WPARAM a,LPARAM b){
 switch(msg){
 case WM_PAINT:case WM_PRINTCLIENT:{
  PAINTSTRUCT ps{};HDC dc=msg==WM_PAINT?BeginPaint(panel,&ps):reinterpret_cast<HDC>(a);
  RECT area{};GetClientRect(panel,&area);FillRect(dc,&area,ui::canvas);
  RECT card=area;card.right-=ui::d(7);card.bottom-=ui::d(8);
  if(!ui::highContrast)for(int i=6;i>0;--i){
   RECT shadow=card;shadow.right+=ui::d(i);shadow.bottom+=ui::d(i+1);shadow.top+=ui::d(3);
   const int shade=218+i*4;
   ui::roundRect(dc,shadow,ui::d(9),RGB(shade,shade+3,shade+6),CLR_NONE);
  }
  ui::roundRect(dc,card,ui::d(8),ui::white,ui::hairline());
  if(checkingUpdate||(hasUpdateResult()&&updateResult.state==State::Newer))
   paintIndicator(dc,ui::d(20),ui::d(25),false);
  if(msg==WM_PAINT)EndPaint(panel,&ps);
  return 0;}
 case WM_CTLCOLORSTATIC:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
 case WM_DRAWITEM:if(ui::drawButton(b))return TRUE;break;
 case WM_COMMAND:return SendMessageW(GetParent(panel),msg,a,b);
 }
 return DefWindowProcW(panel,msg,a,b);
}

TOOLINFOW updateTool(){
 TOOLINFOW tool{sizeof(tool),TTF_IDISHWND|TTF_SUBCLASS};
 tool.hwnd=GetParent(updateButton);tool.uId=reinterpret_cast<UINT_PTR>(updateButton);
 tool.lpszText=updateTipText.data();
 return tool;
}

void updateFonts(){
 if(!updatePanel)return;
 SendMessageW(updateTitle,WM_SETFONT,reinterpret_cast<WPARAM>(ui::section),TRUE);
 for(auto control:{updateDetail,updateMore,updateLines[0],updateLines[1],updateLines[2],updateLines[3]})
  SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);
}

void refreshUpdatePanel(){
 if(!updateButton)return;
 const bool checked=hasUpdateResult();
 const bool newer=checked&&updateResult.state==State::Newer&&!checkingUpdate;
 const bool failed=checked&&(updateResult.state==State::Offline||updateResult.state==State::Error)&&!checkingUpdate;
 const auto time=updateTime(L"h:mm tt");
 const auto checkedTime=time.empty()?L"":L"Checked "+time;
 std::wstring title=updatePe?L"Waymark release page":L"Check for updates",detail=L"Version " WAYMARK_VERSION_TEXT,tip,action=L"Check again";
 if(checkingUpdate)title=L"Checking\x2026";
 else if(newer){title=availableTitle();detail=L"Download: "+std::wstring(updateDownload());
  if(const auto date=releaseDateText(updateResult.published);!date.empty())detail=date+L"  \x00b7  "+detail;action=L"Review update";}
 else if(failed){title=L"Couldn't check for updates";detail=updateResult.state==State::Offline?L"You're offline.":L"GitHub didn't answer.";action=L"Try again";}
 else if(checked&&updateResult.state==State::NoReleases){title=L"No releases published yet";detail=checkedTime;}
 else if(checked){title=L"You're up to date";detail=WAYMARK_VERSION_TEXT L" \x00b7 checked "+time;tip=L"You have the latest version (" WAYMARK_VERSION_TEXT L")";}
 updateTipText=tip.empty()?title:tip;
 updateTipText+=checkedTime.empty()?L"\nLast check: Never":L"\n"+checkedTime;
 auto tool=updateTool();SendMessageW(updateTip,TTM_UPDATETIPTEXTW,0,reinterpret_cast<LPARAM>(&tool));
 SetWindowTextW(updateButton,(tip.empty()?title:tip).c_str());
 InvalidateRect(updateButton,nullptr,FALSE);
 if(!IsWindowVisible(updatePanel))return;
 SetWindowTextW(updateTitle,title.c_str());
 SetWindowTextW(updateDetail,detail.c_str());
 ShowWindow(updateDetail,checkingUpdate?SW_HIDE:SW_SHOWNA);
 RECT anchor{},client{};GetWindowRect(updateButton,&anchor);GetClientRect(GetParent(updateButton),&client);
 MapWindowPoints(nullptr,GetParent(updateButton),reinterpret_cast<POINT*>(&anchor),2);
 const int width=std::min(newer?500:327,MulDiv(client.right,96,int(ui::dpi))-16);
 ui::place(updateTitle,checkingUpdate||newer?32:16,15,width-56,23);
 ui::place(updateDetail,16,43,width-39,22);
 int next=72;
 for(size_t i=0;i<updateLines.size();++i){
  const bool visible=newer&&!releaseHighlights.items[i].empty();
  if(visible){
   const int height=wrapUpdateLine(updateLines[i],L"\x2022  "+updateText(releaseHighlights.items[i]),width-40);
   ui::place(updateLines[i],16,next,width-40,height);next+=height+5;
  }
  ShowWindow(updateLines[i],visible?SW_SHOWNA:SW_HIDE);
 }
 const bool more=newer&&releaseHighlights.more;
 ShowWindow(updateMore,more?SW_SHOWNA:SW_HIDE);
 if(more){
  const auto label=L"+ "+std::to_wstring(releaseHighlights.more)+(releaseHighlights.more==1?L" more change":L" more changes");
  SetWindowTextW(updateMore,label.c_str());ui::place(updateMore,16,next,width-40,22);next+=26;
 }
 SetWindowTextW(updateAction,action.c_str());
 if(newer){SetPropW(updateAction,L"WaymarkPrimary",(HANDLE)1);RemovePropW(updateAction,L"WaymarkLink");}
 else{RemovePropW(updateAction,L"WaymarkPrimary");SetPropW(updateAction,L"WaymarkLink",(HANDLE)1);}
 const int actionY=newer?next+6:73;
 const int actionWidth=ui::fitButton(updateAction);
 ui::place(updateAction,newer?16:8,actionY,actionWidth,30);
 ui::place(later,24+actionWidth,actionY,ui::fitButton(later),30);
 if(checkingUpdate&&(GetFocus()==updateAction||GetFocus()==later))SetFocus(updateButton);
 ShowWindow(updateAction,checkingUpdate?SW_HIDE:SW_SHOWNA);ShowWindow(later,newer?SW_SHOWNA:SW_HIDE);
 const int x=std::max(ui::d(8),std::min<int>(anchor.left,client.right-ui::d(width+8)));
 SetWindowPos(updatePanel,HWND_TOP,x,anchor.bottom+ui::d(6),ui::d(width),
              ui::d(checkingUpdate?62:actionY+52),SWP_NOACTIVATE);
 RedrawWindow(updatePanel,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}

void createUpdateControls(HWND window){
  updateButton=ui::glyphButton(window,L"Check for updates",UpdateControl,0xE896,ui::ink,true);
  updateTip=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_NOPREFIX|TTS_ALWAYSTIP,
                            CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,window,nullptr,nullptr,nullptr);
  SendMessageW(updateTip,TTM_SETMAXTIPWIDTH,0,ui::d(360));
  auto tool=updateTool();SendMessageW(updateTip,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
  const auto image=reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(window,GWLP_HINSTANCE));
  WNDCLASSW cls{};cls.hInstance=image;cls.lpszClassName=L"Waymark.HomeUpdatePanel";cls.lpfnWndProc=updatePanelProc;
  cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);
  updatePanel=CreateWindowExW(WS_EX_CONTROLPARENT,cls.lpszClassName,L"Waymark updates",WS_CHILD|WS_CLIPCHILDREN,
                             0,0,0,0,window,nullptr,image,nullptr);
  updateTitle=ui::text(updatePanel,L"",0,ui::section,SS_ENDELLIPSIS|SS_NOPREFIX);
  updateDetail=ui::text(updatePanel,L"",0,ui::body,SS_ENDELLIPSIS|SS_NOPREFIX);ui::secondary(updateDetail);
  for(auto& line:updateLines)line=ui::text(updatePanel,L"",0,ui::body,SS_LEFT|SS_NOPREFIX);
  updateMore=ui::text(updatePanel,L"",0,ui::body);ui::secondary(updateMore);
  updateAction=ui::button(updatePanel,L"Check again",UpdateAction);
  later=ui::button(updatePanel,L"Later",LaterCommand);SetPropW(later,L"WaymarkLink",(HANDLE)1);
}

void presentUpdate(HWND window,home_updates::Result result,bool manual){
 if(!manual&&!preview&&result.state==State::Newer&&updater::skipped(waymark_local::settingsFile(),result.version)){
  updateResult={};refreshUpdatePanel();return;
 }
 if(!result.checkedMs)result.checkedMs=home_updates::nowMs();
 if(!manual&&automaticUpdates&&result.state==State::Newer&&result.version!=updateResult.version&&
     result.version!=dismissedUpdate&&ui::glideOn()){
  pulseStarted=GetTickCount64();SetTimer(window,UpdateAnimationTimer,40,nullptr);
 }
 updateResult=std::move(result);
 manualResult=manual;
 releaseHighlights=home_updates::highlights(updateResult.notes);
 refreshUpdatePanel();
}

void refreshUpdatePreference(){
 if(preview||updatePe)return;
 home_updates::Preferences preferences;
 if(!home_updates::readPreferences(waymark_local::settingsFile(),preferences))return;
 if(preferences.automatic!=automaticUpdates){
  automaticUpdates=preferences.automatic;
  if(!automaticUpdates)KillTimer(GetParent(updateButton),UpdateRetryTimer);
  manualResult=false;
  pulseStarted=0;
  if(!automaticUpdates&&!followWithManual&&(!updateWork||!updateWork->manual))checkingUpdate=false;
  refreshUpdatePanel();
 }
}

void startUpdate(HWND window,bool manual){
 if(updatePe||(!manual&&!automaticUpdates))return;
 if(updateWork){followWithManual|=manual&&!updateWork->manual;return;}
 if(preview)return;
 KillTimer(window,UpdateRetryTimer);
 try{
  auto work=std::make_shared<UpdateWork>();work->manual=manual;
  if(!SetTimer(window,UpdateTimer,75,nullptr)){presentUpdate(window,{},manual);return;}
  std::thread([work,manual]{
   try{work->result=home_updates::checkWindows(manual,false);}
   catch(...){work->result=home_updates::Result{};}
   work->ready.store(true,std::memory_order_release);
  }).detach();
  updateWork=std::move(work);
  checkingUpdate=true;
  SetTimer(window,UpdateAnimationTimer,40,nullptr);
  refreshUpdatePanel();
 }catch(...){KillTimer(window,UpdateTimer);presentUpdate(window,{},manual);}
}

void finishUpdate(HWND window){
 if(!updateWork||!updateWork->ready.load(std::memory_order_acquire))return;
 KillTimer(window,UpdateTimer);
 auto checked=std::move(updateWork->result);
 const bool manual=updateWork->manual;
 updateWork.reset();
 checkingUpdate=false;
 refreshUpdatePreference();
 const bool follow=std::exchange(followWithManual,false);
 if(checked&&(manual||automaticUpdates)){
  const bool failed=!home_updates::onlineSuccess(checked->state);
  presentUpdate(window,std::move(*checked),manual||follow);
  if(failed&&automaticUpdates)SetTimer(window,UpdateRetryTimer,UINT(home_updates::retryInterval),nullptr);
  return;
 }
 if(follow){startUpdate(window,true);return;}
 if(!manual&&automaticUpdates){
  const auto path=waymark_local::settingsFile();
  const auto now=home_updates::nowMs();
  home_updates::Preferences saved;
  auto delay=home_updates::reservationDelay(path,now);
  if(home_updates::readPreferences(path,saved)&&!home_updates::onlineSuccess(saved.result))
   delay=(std::max)(delay,home_updates::automaticDelay(saved,now));
  if(delay)SetTimer(window,UpdateRetryTimer,static_cast<UINT>(delay),nullptr);
 }

 refreshUpdatePanel();
}

bool openDocument(HWND,const std::wstring&);
void reviewUpdate(HWND window){
 closeUpdatePanel(true);
 updater::Dialog dialog;
 dialog.release=updateResult;
 dialog.target=updater::currentTarget(updatePe);
 dialog.preview=preview;
 dialog.open=openDocument;
 dialog.notes=updateText(home_updates::reviewNotes(updateResult.notes));
 dialog.date=releaseDateText(updateResult.published);
 auto result=dialog.show(window);
 if(result==IDOK)PostMessageW(window,WM_CLOSE,0,0);
 if(result==16){
  updateResult={};pulseStarted=0;
  refreshUpdatePanel();
 }
}
void toggleUpdatePanel(HWND window){
 if(catalogOpen)return;
 if(updatePe){reviewUpdate(window);return;}
 if(IsWindowVisible(updatePanel)){closeUpdatePanel(true);return;}
 refreshUpdatePreference();
 if(!checkingUpdate&&hasUpdateResult()&&updateResult.state==State::Newer){reviewUpdate(window);return;}
 if(!hasUpdateResult()&&!checkingUpdate)startUpdate(window,true);
 SetWindowPos(updatePanel,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
 refreshUpdatePanel();
 SetFocus(checkingUpdate?updateButton:updateAction);
}

bool updateInput(const MSG& msg){
 if(msg.message==WM_KEYDOWN&&msg.wParam==VK_RETURN&&
    (msg.hwnd==updateButton||msg.hwnd==updateAction||msg.hwnd==later)){
  SendMessageW(msg.hwnd,BM_CLICK,0,0);return true;
 }
 if(!updatePanel||!IsWindowVisible(updatePanel))return false;
 if(msg.message==WM_KEYDOWN&&msg.wParam==VK_ESCAPE){closeUpdatePanel(true);return true;}
 switch(msg.message){
 case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:case WM_MBUTTONDOWN:
 case WM_NCLBUTTONDOWN:case WM_NCRBUTTONDOWN:case WM_NCMBUTTONDOWN:
  if(msg.hwnd!=updatePanel&&msg.hwnd!=updateButton&&!IsChild(updatePanel,msg.hwnd))closeUpdatePanel();
  break;
 }
 return false;
}
bool start(HWND window,const std::wstring& path,const wchar_t* args=nullptr,int show=SW_SHOWNORMAL,const wchar_t* display=nullptr){
 if(packedToolsPending){
  if(!PortableEdition()||!EnsurePackedComponent(window,L"prepare-tools")){
   message(window,L"Waymark could not prepare the selected tool. Try again or reopen Waymark.");
   return false;
  }
  packedToolsPending=false;
  refreshAvailability();
  if(catalogOpen)catalog::fill(true);
 }
 const wchar_t* leaf=wcsrchr(path.c_str(),L'\\');
 const bool opensFixes=leaf&&!_wcsicmp(leaf+1,L"WaymarkWayFix.exe");
 const bool changesStatus=opensFixes||(leaf&&(!_wcsicmp(leaf+1,L"WaymarkWayClean.exe")||!_wcsicmp(leaf+1,L"WaymarkDiskImageClone.exe")||!_wcsicmp(leaf+1,L"WaymarkWindowsRecovery.exe"))); /* tools that write Recent activity rows */
 if(shellRun==shellReal){
  std::vector<secure_launch::Pin> held;
  std::wstring image;
  const bool verified=checked_tools::pin(fullPath(L"..\\..\\.."),path,held,image);
  if(verified&&opensFixes)if(HWND open=findFixes();open&&sameImage(open,path)){
   statusDirty=true;
   const bool taken=!(args&&*args)||sendFix(open,args);
   bringForward(open);
   if(!taken)message(window,L"WayFix is busy and did not select that fix. Choose it there, or try again when the current repair ends.");
   return true;
  }
  const auto error=verified?secure_launch::create(image,args?args:L"",show):ERROR_INVALID_IMAGE_HASH;
  if(error==ERROR_INVALID_IMAGE_HASH){
   message(window,checked_tools::blocked(display?display:leaf?leaf+1:path),3);
   return false;
  }
  if(error){
   if(error!=ERROR_CANCELLED)message(window,L"Could not open "+std::wstring(leaf?leaf+1:path)+
      L". Windows error "+std::to_wstring(error)+L".");
   return false;
  }
  statusDirty|=changesStatus;
  return true;
 }
 if(opensFixes)if(HWND open=findFixes();open&&sameImage(open,path)){statusDirty=true;const bool taken=!(args&&*args)||sendFix(open,args);bringForward(open);if(!taken)message(window,L"WayFix is busy and did not select that fix. Choose it there, or try again when the current repair ends.");return true;} // the fix to tick goes to the open window first
 if(!exists(path)){message(window,L"Tool files are missing. Use the complete Waymark folder or repair its files.");return false;}
 const auto dir=path.substr(0,path.find_last_of(L"\\/"));SHELLEXECUTEINFOW launch{sizeof(launch)};launch.hwnd=window;launch.fMask=SEE_MASK_NOASYNC;launch.lpFile=path.c_str();launch.lpParameters=args;launch.lpDirectory=dir.c_str();launch.nShow=SW_SHOWNORMAL;
 if(!shellRun(launch)){const DWORD error=GetLastError();if(error!=ERROR_CANCELLED)message(window,L"The tool could not open. Windows error "+std::to_wstring(error)+L". Check the Waymark files.");return false;}
 statusDirty|=changesStatus;
 return true;
}
bool openWindowsTool(HWND window,const workspace::Feature& feature){
 // Windows resolves the command itself, so a missing tool is reported by its error, not by a file check.
#ifdef _WIN64
 const wchar_t* file=feature.x64;
#else
 const wchar_t* file=feature.x86;
#endif
 std::wstring parameters;const wchar_t* args=feature.args;
 if(feature.command==2817){parameters=L"/e,/root,\""+fullPath(L"..\\..")+L"\"";args=parameters.c_str();}
 SHELLEXECUTEINFOW launch{sizeof(launch)};launch.hwnd=window;launch.fMask=SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;launch.lpFile=file;launch.lpParameters=args;launch.nShow=SW_SHOWNORMAL;
 if(shellRun(launch))return true;
 const DWORD error=GetLastError();
 if(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND)message(window,L"This Windows edition does not include "+std::wstring(feature.name)+L".");
 else if(error!=ERROR_CANCELLED)message(window,std::wstring(feature.name)+L" could not open. Windows error "+std::to_wstring(error)+L".");
 return false;
}
bool confirmed(HWND window,const workspace::Feature& feature,const wchar_t* label){
 TASKDIALOG_BUTTON button{PowerButton,label};TASKDIALOGCONFIG dialog{sizeof(dialog)};dialog.hwndParent=window;dialog.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;dialog.dwCommonButtons=TDCBF_CANCEL_BUTTON;dialog.pszWindowTitle=L"Waymark";dialog.pszMainIcon=TD_WARNING_ICON;dialog.pszMainInstruction=feature.name;dialog.pszContent=feature.detail;dialog.cButtons=1;dialog.pButtons=&button;dialog.nDefaultButton=IDCANCEL;
 return askUser(dialog)==PowerButton;
}
void activate(HWND window,int index){
 if(index<0||index>=int(home::tools.size()))return;const auto& tool=home::tools[size_t(index)];
 if(tool.command==home::Catalog){showCatalog(window,true);return;}
 if(preview){message(window,L"Preview: "+std::wstring(tool.name)+L" selected. No tool was opened.");return;}
 const auto path=toolPath(index);
 if(!path){message(window,L"A native ARM64 build of this tool is unavailable.");return;}
 start(window,fullPath(path),tool.args,SW_SHOWNORMAL,tool.name);
}
// A Start here card's direct link: WayDisk on one page, or one Support tool.
void activateLink(HWND window,int index){
 if(index<0||index>=int(home::links.size()))return;const auto& link=home::links[size_t(index)];
 const std::wstring name=link.args&&!link.x64?std::wstring(home::tools[size_t(link.tool)].name)+L" "+link.label:link.label;
 if(preview){message(window,L"Preview: "+name+L" selected. No tool was opened.");return;}
 const auto path=linkPath(link);
 if(!path){message(window,L"A native ARM64 build of "+name+L" is unavailable.");return;}
 start(window,fullPath(path),link.args,SW_SHOWNORMAL,link.x64?link.label:home::tools[size_t(link.tool)].name);
}
// Typing in Find a tool opens All tools with the text already in its search box.
void findTool(HWND window){const int n=GetWindowTextLengthW(findBox);if(n<=0)return;std::wstring text(size_t(n)+1,L'\0');GetWindowTextW(findBox,text.data(),n+1);text.resize(size_t(n));SetWindowTextW(findBox,L"");showCatalog(window,true);SendMessageW(catalog::category,CB_SETCURSEL,0,0);/* All categories: a filter left from an earlier visit would hide the match */SetWindowTextW(catalog::search,text.c_str());SendMessageW(catalog::search,EM_SETSEL,WPARAM(n),LPARAM(n));}
// Open bench log: the CSV in its default program (read only from Home's side).
// A document (the activity log CSV, the offline guide) opens in its default program. When Home runs as administrator it is
// handed to Explorer, which opens it as the signed-in user: Excel or the browser never run elevated on a file from a user folder.
bool openDocument(HWND window,const std::wstring& file){const bool admin=ui::elevated();const std::wstring quoted=L"\""+file+L"\"";SHELLEXECUTEINFOW launch{sizeof(launch)};
 launch.hwnd=window;launch.fMask=SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;launch.lpVerb=admin?nullptr:L"open";launch.lpFile=admin?L"explorer.exe":file.c_str();launch.lpParameters=admin?quoted.c_str():nullptr;launch.nShow=SW_SHOWNORMAL;return shellRun(launch);}
void openBenchLog(HWND window){if(preview){message(window,L"Preview: activity log selected. No tool was opened.");return;}const auto log=bench_log::lastLog();if(log.empty()){message(window,L"No activity log has been written yet.");return;}if(!openDocument(window,log))message(window,L"The activity log could not open. Its file is "+log+L".");}
// Copy the model and serial line (as shown under Waymark) for a ticket or a label.
void copyContextLine(HWND window){const auto line=home_status::context();if(line.empty())return;bool copied=false;const SIZE_T bytes=(line.size()+1)*sizeof(wchar_t);
 if(HGLOBAL memory=GlobalAlloc(GMEM_MOVEABLE,bytes)){if(void* to=GlobalLock(memory)){memcpy(to,line.c_str(),bytes);GlobalUnlock(memory);if(OpenClipboard(window)){if(EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,memory)){memory=nullptr;copied=true;}CloseClipboard();}}if(memory)GlobalFree(memory);}
 message(window,copied?L"Copied: "+line:std::wstring(L"The clipboard is busy. Try again."));}
// The Findings card's hooks: the notice line, a task dialog, a finding's tool and a fresh layout after a job change.
home_findings::Host findingsHost(HWND window){
 home_findings::Host host;host.window=window;host.preview=preview;
 host.say=[window](const std::wstring& text){message(window,text);};
 host.confirm=[window](const wchar_t* instruction,const wchar_t* content,const wchar_t* action){
  TASKDIALOG_BUTTON button{IDYES,action};TASKDIALOGCONFIG dialog{sizeof(dialog)};dialog.hwndParent=window;dialog.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;
  dialog.dwCommonButtons=TDCBF_CANCEL_BUTTON;dialog.pszWindowTitle=L"Waymark";dialog.pszMainIcon=TD_WARNING_ICON;dialog.pszMainInstruction=instruction;dialog.pszContent=content;
  dialog.cButtons=1;dialog.pButtons=&button;dialog.nDefaultButton=IDCANCEL;
  return askUser(dialog)==IDYES;};
 host.open=[window](const std::wstring& tool){for(size_t i=0;i<home::tools.size();++i)if(tool==home::tools[i].name){activate(window,int(i));return;}};
 host.changed=[window]{home_findings::sync(home_status::now.board);layoutHome(window);InvalidateRect(window,nullptr,FALSE);};
 return host;
}
void showMore(HWND window){RECT r{};GetWindowRect(moreButton,&r);updateDesktopMenu(window);
 const UINT align=GetSystemMetrics(SM_MENUDROPALIGNMENT)?TPM_LEFTALIGN:TPM_RIGHTALIGN;TrackPopupMenu(moreMenu,align|TPM_TOPALIGN|TPM_RIGHTBUTTON,r.right,r.bottom+ui::d(4),0,window,nullptr);}
void dispatchFeature(HWND window,const workspace::Feature& feature){
 if(const auto reason=blockedFeature(feature)){message(window,reason);return;}
 if(preview){message(window,L"Preview: "+std::wstring(feature.name)+L" selected. No tool was opened.");return;}
 if(const auto power=workspace::powerAction(feature.command);power!=workspace::Power::None){
  if(!confirmed(window,feature,power==workspace::Power::ShutDown?L"Shut down":power==workspace::Power::Restart?L"Restart":L"Sign out"))return;
  if(!powerRun(power)){const DWORD error=GetLastError();message(window,std::wstring(feature.name)+L" was not accepted by Windows. Windows error "+std::to_wstring(error)+L". Save your work and try again.");}
  return;
 }
 if(feature.confirm&&!confirmed(window,feature,L"Continue to original tool"))return;
 if(feature.windows){openWindowsTool(window,feature);return;}
 if(feature.tool>=0){activate(window,feature.tool);return;}
#ifdef _WIN64
 const auto path=nativeArm64?workspace::arm64Path(feature):feature.x64;
#else
 const auto path=feature.x86;
#endif
 if(path)start(window,fullPath(path),feature.args,SW_SHOWNORMAL,feature.name);else message(window,std::wstring(feature.name)+L" is not included in this Waymark build.");
}
// Ctrl+K moves to Find a tool from anywhere on Home.
bool findKey(const MSG& message){if(catalogOpen||message.message!=WM_KEYDOWN||message.wParam!='K'||!(GetKeyState(VK_CONTROL)&0x8000))return false;SetFocus(findBox);return true;}
bool catalogKey(HWND window,const MSG& message){if(catalogOpen&&message.message==WM_KEYDOWN&&message.wParam==VK_RETURN&&message.hwnd==catalog::list){if(auto feature=catalog::selected())dispatchFeature(window,*feature);return true;}return false;}
bool statusKey(HWND window,const MSG& message){
 if(catalogOpen||message.message!=WM_KEYDOWN||message.wParam!=VK_RETURN)return false;
 for(int i=1;i<int(_countof(statusCells));++i)if(message.hwnd==statusCells[i]){
  if(IsWindowEnabled(message.hwnd)&&!(message.lParam&(1L<<30)))SendMessageW(window,WM_COMMAND,MAKEWPARAM(FirstStatusControl+i,BN_CLICKED),LPARAM(message.hwnd));
  return true;
 }
 return false;
}
// Section labels: a small accent glyph, then the name (ids 10-14 = System maintenance, Diagnostics, Workspace, Start here, Troubleshoot and repair).
void drawSection(DRAWITEMSTRUCT* d){ui::buffered(d,[](DRAWITEMSTRUCT* q){RECT r=q->rcItem;HBRUSH b=CreateSolidBrush(ui::ground);FillRect(q->hDC,&r,b);DeleteObject(b);static const wchar_t glyphs[]={0xE90F,0xE9D9,0xE713,0xE768,0xE777};
  RECT g=r;g.right=g.left+ui::d(22);ui::glyph(q->hDC,g,glyphs[std::clamp(int(GetDlgCtrlID(q->hwndItem))-10,0,4)],ui::accent,16);wchar_t name[64]{};GetWindowTextW(q->hwndItem,name,64);RECT x=r;x.left=g.right+ui::d(6);
  auto old=SelectObject(q->hDC,ui::section);SetBkMode(q->hDC,TRANSPARENT);SetTextColor(q->hDC,ui::ink);DrawTextW(q->hDC,name,-1,&x,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);SelectObject(q->hDC,old);});}
// The catalog keeps the large page title; Home's slim header uses the section font.
void fonts(){SendMessageW(heading,WM_SETFONT,(WPARAM)(catalogOpen?ui::title:ui::section),TRUE);SetPropW(heading,L"WaymarkFont",(HANDLE)(INT_PTR)(catalogOpen?1:2));SendMessageW(subtitle,WM_SETFONT,(WPARAM)ui::body,TRUE);for(HWND group:groups)SendMessageW(group,WM_SETFONT,(WPARAM)ui::section,TRUE);for(HWND cell:statusCells)SendMessageW(cell,WM_SETFONT,(WPARAM)ui::body,TRUE);
 for(int i=0;i<int(home::tools.size());++i){const bool row=std::find(home::cardOrder.begin()+3,home::cardOrder.end(),i)!=home::cardOrder.end();SendMessageW(buttons[i],WM_SETFONT,(WPARAM)ui::body,TRUE);if(homeLargeIcons)SetPropW(buttons[i],L"WaymarkLargeTileIcons",(HANDLE)1);else RemovePropW(buttons[i],L"WaymarkLargeTileIcons");SetPropW(buttons[i],L"WaymarkTileIcon",ui::icon(home::tools[size_t(i)].icon,row?(homeLargeIcons?32:24):(homeLargeIcons?48:40)));}
 for(HWND link:links)SendMessageW(link,WM_SETFONT,(WPARAM)ui::strong,TRUE);SendMessageW(findBox,WM_SETFONT,(WPARAM)ui::body,TRUE);SendMessageW(benchLink,WM_SETFONT,(WPARAM)ui::strong,TRUE);home_findings::fonts();updateFonts();catalog::fonts();}
void refreshWorkspacePreferences(HWND window){
 if(!loadWorkspacePrefs)return;app_preferences::Snapshot saved;const DWORD error=loadWorkspacePrefs(saved);
 if(error){if(workspacePrefsError!=error){
  std::wstring existing=noticeText;if(catalogOpen){existing.resize(size_t(GetWindowTextLengthW(catalog::status)));if(!existing.empty())GetWindowTextW(catalog::status,existing.data(),int(existing.size()+1));}
  if(!existing.empty()&&existing!=workspacePreferenceWarning&&(!catalogOpen||existing!=catalog::countStatus))return;
  workspacePrefsError=error;message(window,workspacePreferenceWarning);}return;}
 if(workspacePrefsError){
  wchar_t previous[1024]{};GetWindowTextW(catalog::status,previous,1024);if(!wcscmp(previous,workspacePreferenceWarning))SetWindowTextW(catalog::status,catalog::countStatus.c_str());
  if(noticeText==workspacePreferenceWarning){noticeText.clear();SetWindowTextW(notice,L"");if(!catalogOpen)layoutHome(window);}
 }
 workspacePrefsError=0;if(desktopPanel&&desktopPanel->controller().visible()&&desktopPanel->controller().mask()!=saved.config.desktopFields)showDesktop(window,saved.config,false);if(homeLargeIcons==saved.config.largeWorkspaceIcons)return;
 homeLargeIcons=saved.config.largeWorkspaceIcons;fonts();InvalidateRect(window,nullptr,TRUE);
}
struct Probe {int shell=0,power=0,ask=0,defaultButton=0;std::wstring file,params,label;DWORD shellError=0;workspace::Power lastPower=workspace::Power::None;int answer=IDCANCEL;HWND found=nullptr,forwarded=nullptr;int forwards=0,copies=0;std::wstring copied,imageChecked;bool sameImage=true;} probe;
bool fakeShell(SHELLEXECUTEINFOW& launch){++probe.shell;probe.file=launch.lpFile?launch.lpFile:L"";probe.params=launch.lpParameters?launch.lpParameters:L"";if(probe.shellError){SetLastError(probe.shellError);return false;}return true;}
bool fakePower(workspace::Power power){++probe.power;probe.lastPower=power;return true;}
HWND fakeFind(){return probe.found;}
bool fakeSameImage(HWND,const std::wstring& expected){probe.imageChecked=expected;return probe.sameImage;}
void fakeForward(HWND w){++probe.forwards;probe.forwarded=w;} bool fakeSend(HWND,const wchar_t* text){++probe.copies;probe.copied=text;return true;}
int fakeAsk(TASKDIALOGCONFIG& dialog){++probe.ask;probe.defaultButton=dialog.nDefaultButton;probe.label=dialog.cButtons&&dialog.pButtons?dialog.pButtons[0].pszButtonText:L"";return probe.answer;}
// Runs real dispatch with preview off, but every launch, power call and dialog goes to the recorders above.
bool checkNative(HWND window){
 bool ok=true;const auto check=[&](bool good,const wchar_t* what){if(!good){ok=false;failures+=L"FAIL: ";failures+=what;failures+=L"\r\n";}};
 const auto savedShell=shellRun;const auto savedPower=powerRun;const auto savedAsk=askUser;const auto savedFind=findFixes;const auto savedSame=sameImage;const auto savedForward=bringForward;const auto savedSend=sendFix;const bool savedPreview=preview;
 shellRun=fakeShell;powerRun=fakePower;askUser=fakeAsk;findFixes=fakeFind;sameImage=fakeSameImage;bringForward=fakeForward;sendFix=fakeSend;preview=false;
 const auto guide=fullPath(L"Waymark-Help.html");
 probe=Probe{};noticeText.clear();SendMessageW(window,WM_COMMAND,31,0);
 check(probe.shell==1&&(ui::elevated()?probe.file==L"explorer.exe"&&probe.params==L"\""+guide+L"\"":probe.file==guide)&&noticeText.empty(),L"the offline guide did not open through the shell (through Explorer when elevated)");
 probe.shellError=ERROR_NO_ASSOCIATION;SendMessageW(window,WM_COMMAND,31,0);
 check(probe.shell==2&&noticeText.find(L"could not open")!=std::wstring::npos&&noticeText.find(guide)!=std::wstring::npos,L"the offline guide launch failure did not show its path");
 probe=Probe{};noticeText.clear();
#ifdef _WIN64
 const wchar_t* arch=L"X64";
#else
 const wchar_t* arch=L"X86";
#endif
 const auto fixes=fullPath((std::wstring(L"..\\..\\Support\\")+arch+L"\\WaymarkWayFix.exe").c_str());
 const auto fixesDir=fixes.substr(0,fixes.find_last_of(L'\\')),supportDir=fixesDir.substr(0,fixesDir.find_last_of(L'\\'));
 const bool madeSupport=CreateDirectoryW(supportDir.c_str(),nullptr)!=FALSE,madeDir=CreateDirectoryW(fixesDir.c_str(),nullptr)!=FALSE;
 HANDLE made=CreateFileW(fixes.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);const bool madeFile=made!=INVALID_HANDLE_VALUE;if(madeFile)CloseHandle(made);
 const auto cleaner=fixesDir+L"\\WaymarkWayClean.exe";
 HANDLE madeCleaner=CreateFileW(cleaner.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);const bool madeCleanerFile=madeCleaner!=INVALID_HANDLE_VALUE;if(madeCleanerFile)CloseHandle(madeCleaner);
 const auto reset=[&](int answer=IDCANCEL,DWORD shellError=0){probe=Probe{};probe.answer=answer;probe.shellError=shellError;noticeText.clear();};
 reset();dispatchFeature(window,*workspace::find(3172));
 check(probe.shell==1&&probe.file==L"devmgmt.msc",L"Device Manager did not open as one native devmgmt.msc launch");
 reset(IDCANCEL,ERROR_FILE_NOT_FOUND);dispatchFeature(window,*workspace::find(3209));
 check(noticeText==L"This Windows edition does not include Group Policy Editor."||noticeText==L"This Windows does not include this tool.",L"missing gpedit.msc did not show the edition notice");
 reset(IDCANCEL,ERROR_CANCELLED);dispatchFeature(window,*workspace::find(3172));
 check(noticeText.empty(),L"a cancelled Windows tool launch showed a notice");
 reset();dispatchFeature(window,*workspace::find(3356));
 check(probe.ask==1&&probe.power==0&&probe.defaultButton==IDCANCEL&&probe.label==L"Shut down",L"Shut Down confirmation was not Cancel-by-default with a Shut down button, or Cancel still powered off");
 reset(PowerButton);dispatchFeature(window,*workspace::find(3356));
 check(probe.power==1&&probe.lastPower==workspace::Power::ShutDown,L"Shut down did not make exactly one ShutDown power call");
 reset();dispatchFeature(window,*workspace::find(3352));
 check(probe.ask==1&&probe.power==0&&probe.label==L"Restart",L"Restart confirmation was not cancellable with a Restart button");
 reset(PowerButton);dispatchFeature(window,*workspace::find(3357));
 check(probe.power==1&&probe.lastPower==workspace::Power::SignOut&&probe.label==L"Sign out",L"Sign out did not make one SignOut power call");
 reset();dispatchFeature(window,*workspace::find(3289));
 check(probe.shell==1&&probe.ask==0&&probe.file==fixes&&probe.params==L"--fix 3289"&&probe.copies==0,L"File Association Fix did not launch WaymarkWayFix.exe --fix 3289 without a dialog");
 reset();probe.found=window;dispatchFeature(window,*workspace::find(3289));
 check(probe.shell==0&&probe.forwards==1&&probe.forwarded==window,L"an open WayFix window was not brought forward instead of starting a second copy");
 check(probe.copies==1&&probe.copied==L"--fix 3289"&&probe.imageChecked==fixes,L"an open WayFix window was not sent --fix 3289 after its process image was checked");
 reset();probe.found=window;probe.sameImage=false;dispatchFeature(window,*workspace::find(3289)); /* some other program owns a window of that class: nothing is sent to it, Fixes is launched normally */
 check(probe.shell==1&&probe.file==fixes&&probe.params==L"--fix 3289"&&probe.forwards==0&&probe.copies==0,L"a window of the Fixes class owned by another program was trusted");
 reset();dispatchFeature(window,*workspace::find(2817));
 check(probe.shell==1&&probe.file==L"explorer.exe"&&probe.params==L"/e,/root,\""+fullPath(L"..\\..")+L"\"",L"Browse Waymark did not open Explorer rooted at the Waymark folder");
 reset();activate(window,2);
 check(probe.shell==1&&probe.file==cleaner&&probe.params.empty()&&probe.ask==0,L"the WayClean tile did not launch WaymarkWayClean.exe natively");
 const auto disk=fixesDir+L"\\WaymarkDiskImageClone.exe";
 HANDLE madeDisk=CreateFileW(disk.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);const bool madeDiskFile=madeDisk!=INVALID_HANDLE_VALUE;if(madeDiskFile)CloseHandle(madeDisk);
 reset();activateLink(window,3); // links 2-5 are WayDisk's four pages
 check(probe.shell==1&&probe.file==disk&&probe.params==L"--mode restore"&&probe.ask==0,L"the WayDisk Restore link did not launch WaymarkDiskImageClone.exe --mode restore");
 reset();dispatchFeature(window,*workspace::find(DriveHealthCommand));
 check(probe.shell==1&&probe.file==disk&&probe.params==L"--drive-health",L"the drive space cell's Drive Health route did not launch WayDisk --drive-health");
 if(madeDiskFile)DeleteFileW(disk.c_str());
 reset();dispatchFeature(window,*workspace::find(2838));
 check(probe.shell==1&&probe.file==cleaner,L"the WayClean catalog row did not launch WaymarkWayClean.exe natively");
 reset();activate(window,5);
 check(probe.shell==1&&probe.file==fixes&&probe.params.empty()&&probe.ask==0,L"the WayFix tile did not launch WaymarkWayFix.exe natively");
 home_status::collector=[](home_status::Figures& figures){static int readings=0;figures.ready=true;figures.problems=++readings;};
 home_status::now={};statusDirty=statusRefreshRequested=false;
 reset();dispatchFeature(window,*workspace::find(3226));
 check(probe.shell==1&&probe.file==fixes,L"the WayFix catalog row did not launch WaymarkWayFix.exe natively");
 SendMessageW(window,WM_ACTIVATE,WA_ACTIVE,0);
 // Keep the first result queued while Home returns from a second tool.
 activate(window,2);SendMessageW(window,WM_ACTIVATE,WA_ACTIVE,0);
 SendMessageW(window,WM_ACTIVATE,WA_ACTIVE,0);
 const auto waitForStatus=[&](int reading){
  const auto deadline=GetTickCount64()+2000;
  MSG ready{};while(!PeekMessageW(&ready,window,StatusReady,StatusReady,PM_REMOVE)&&GetTickCount64()<deadline)Sleep(10);
  if(ready.message==StatusReady)DispatchMessageW(&ready);
  return home_status::now.ready&&home_status::now.problems==reading;
 };
 check(waitForStatus(1),L"returning to Home after opening WayFix did not refresh the status snapshot");
 check(waitForStatus(2),L"returning from WayClean during a scan did not queue a follow-up snapshot");
 SendMessageW(window,WM_ACTIVATE,WA_ACTIVE,0);
 check(!statusWorker.joinable(),L"activating Home again without launching a tool started another status scan");
 home_status::collector=nullptr;
 if(madeCleanerFile)DeleteFileW(cleaner.c_str());
 if(madeFile)DeleteFileW(fixes.c_str());if(madeDir)RemoveDirectoryW(fixesDir.c_str());if(madeSupport)RemoveDirectoryW(supportDir.c_str());
 shellRun=savedShell;powerRun=savedPower;askUser=savedAsk;findFixes=savedFind;sameImage=savedSame;bringForward=savedForward;sendFix=savedSend;preview=savedPreview;noticeText.clear();
 return ok;
}
bool checkControls(HWND window){
 bool ok=true;HWND next=nullptr;
 using home_status::resultTone;
 if(resultTone(L"Capture complete")!=1||resultTone(L"3 intact, 0 failed")!=1||resultTone(L"1 intact, 2 failed")!=3||resultTone(L"Verification failed")!=3||resultTone(L"Cancelled")!=2||resultTone(L"freed 12 MB")!=1||resultTone(L"exit code 5")!=0){ok=false;failures+=L"FAIL: a bench log result has the wrong tone.\r\n";}
 {const auto rows=home_status::recentRows(L"Date,Operation,Image,Source serial,Disk size,SHA-256,Result\r\n2026-11-17 09:15:02,WayDisk Capture,a.wimg,,,,Capture complete\r\n2026-11-18 10:20:30,WayClean,\"x, y\",,,,freed 3 MB\r\n2026-11-18 11:00:00,Drive Health,,,,,exit code 5\r\n2026-11-18 11:05:00,Drive Health,,,,,exit code 5\r\n");
  if(rows.size()!=3||rows[0].when!=L"2026-11-18 11:05"||rows[0].count!=2||rows[1].image!=L"x, y"||rows[2].operation!=L"WayDisk Capture"||home_status::plainResult(L"exit code 5")!=L"exit code 5"||home_status::plainResult(L"exit code 3010")!=L"Restart needed (exit code 3010)"){ok=false;failures+=L"FAIL: the activity log rows were not read newest first, or a repeated failure was not one line with its count.\r\n";}
  home_status::now.recent=rows;layoutHome(window);RECT card{},start{};GetWindowRect(recentCard,&card);GetWindowRect(groups[0],&start);
  if(!(GetWindowLongPtrW(recentCard,GWL_STYLE)&WS_VISIBLE)||card.bottom>start.top){ok=false;failures+=L"FAIL: the Recent card is hidden or overlaps Start here.\r\n";}
  home_status::now.recent.clear();layoutHome(window);if(GetWindowLongPtrW(recentCard,GWL_STYLE)&WS_VISIBLE){ok=false;failures+=L"FAIL: the Recent card stays without bench rows.\r\n";}}
 // Findings card: loading, three findings with the unassigned tick, and the empty state, at a wide and a narrow width.
 {auto& board=home_status::now.board;const auto saved=board;const auto& f=home_findings::c;RECT outer{};GetWindowRect(window,&outer);
  const auto visible=[](HWND h){return (GetWindowLongPtrW(h,GWL_STYLE)&WS_VISIBLE)!=0;};
  if(home_findings::state(board)!=L"Loading findings..."||!visible(f.card)||visible(f.row[0])){ok=false;failures+=L"FAIL: the Findings card does not say it is loading.\r\n";}
  {bool under=true;for(HWND control:{f.job,f.copy,f.save,f.clear,f.tick,f.row[0]}){bool above=false;for(HWND h=GetWindow(f.card,GW_HWNDPREV);h;h=GetWindow(h,GW_HWNDPREV))above=above||h==control;under=under&&above;}
   if(!under){ok=false;failures+=L"FAIL: the Findings card background covers its own controls.\r\n";}}
  board.ready=true;board.job=L"0123456789abcdef0123456789abcdef";board.name=L"Ticket 4471";board.unassigned=2;board.total=3;
  for(int i=0;i<3;++i)board.top.push_back({board.job,L"",1000ull*i+1,L"WDIAG",L"diagnostic-run",i?L"info":L"problem",L"passed",L"Quick check"});
  home_status::now.recent=home_status::recentRows(L"Date,Operation,Image,Source serial,Disk size,SHA-256,Result\r\n2026-11-17 09:15:02,WayDisk Capture,a.wimg,,,,Capture complete\r\n");
  for(int width:{1100,700}){SetWindowPos(window,nullptr,0,0,width,900,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);home_findings::sync(board);layoutHome(window);
   RECT card{},recent{},start{},tick{},last{},job{},copyRect{};GetWindowRect(f.card,&card);GetWindowRect(recentCard,&recent);GetWindowRect(groups[0],&start);GetWindowRect(f.tick,&tick);GetWindowRect(f.row[2],&last);GetWindowRect(f.job,&job);GetWindowRect(f.copy,&copyRect);
   RECT overlap{};
   if(!visible(f.row[2])||!visible(f.tick)||card.bottom>recent.top||recent.bottom>start.top||last.bottom>tick.top||tick.bottom>card.bottom||IntersectRect(&overlap,&job,&copyRect)){ok=false;failures+=L"FAIL: the Findings card overlaps Recent, Start here or itself.\r\n";}
   wchar_t name[128]{};GetWindowTextW(f.job,name,128);if(std::wstring(name)!=L"Job: Ticket 4471"){ok=false;failures+=L"FAIL: the job button does not name the job.\r\n";}}
  {home_findings::Board stale;stale.generation=home_findings::changes;stale.name=L"Old job";++home_findings::changes;board.generation=home_findings::changes;
   home_findings::arrived(stale,board);if(stale.name!=L"Ticket 4471"){ok=false;failures+=L"FAIL: a board read before a job change replaced the newer one.\r\n";}
   home_findings::Board fresh;fresh.generation=home_findings::changes;fresh.name=L"New";home_findings::arrived(fresh,board);if(fresh.name!=L"New"){ok=false;failures+=L"FAIL: a current board was dropped.\r\n";}}
  board.top.clear();home_findings::sync(board);layoutHome(window);
  if(visible(f.row[0])||home_findings::state(board).find(L"No findings yet for this job")!=0){ok=false;failures+=L"FAIL: the empty Findings card has no plain message.\r\n";}
  home_status::now.recent.clear();board=saved;home_findings::sync(board);SetWindowPos(window,nullptr,0,0,outer.right-outer.left,outer.bottom-outer.top,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);layoutHome(window);}
 for(int i=1;i<int(_countof(statusTools));++i){
  HWND button=statusCells[i];next=GetNextDlgTabItem(window,next,FALSE);
  if(!button||next!=button||GetWindowTextLengthW(button)==0){ok=false;failures+=L"FAIL: a status shortcut was missing from the tab order or had no name.\r\n";break;}
  const MSG enter{button,WM_KEYDOWN,VK_RETURN};
  if(!statusKey(window,enter)||noticeText.find(statusName(i))==std::wstring::npos){
   ok=false;failures+=L"FAIL: Enter on a status shortcut did not route to its tool.\r\n";
  }
 }
 // The Findings card sits between the strip and Start here, so its visible controls come next.
 {const auto& f=home_findings::c;for(HWND h:{f.job,f.label,f.start,f.cancel,f.copy,f.save,f.clear,f.row[0],f.row[1],f.row[2],f.tick}){
   if(!(GetWindowLongPtrW(h,GWL_STYLE)&WS_VISIBLE))continue;next=GetNextDlgTabItem(window,next,FALSE);
   if(next!=h){ok=false;failures+=L"FAIL: the Findings card's controls are out of tab order.\r\n";break;}}}
 // Tab skips a disabled card (Waymark PE on x86 needs 64-bit Windows).
 for(int index:home::cardOrder){if(!IsWindowEnabled(buttons[index]))continue;next=GetNextDlgTabItem(window,next,FALSE);ok=ok&&next==buttons[index];for(size_t l=0;l<home::links.size();++l)if(home::links[l].tool==index){next=GetNextDlgTabItem(window,next,FALSE);if(next!=links[l]){ok=false;failures+=L"FAIL: a card link is not next in the tab order after its card.\r\n";}}}
 if(updateButton){next=GetNextDlgTabItem(window,next,FALSE);if(next!=updateButton){
  ok=false;failures+=L"FAIL: Update does not follow the cards in the tab order.\r\n";
 }}
 next=GetNextDlgTabItem(window,next,FALSE);if(next!=findBox){ok=false;failures+=L"FAIL: Find a tool does not follow the cards in the tab order.\r\n";}
 next=GetNextDlgTabItem(window,next,FALSE);if(next!=moreButton||GetWindowTextLengthW(moreButton)==0){ok=false;failures+=L"FAIL: the More button does not follow Find a tool in the tab order or has no name.\r\n";}
 SetWindowTextW(findBox,L"Prefer");{wchar_t typed[64]{};GetWindowTextW(catalog::search,typed,64);if(!catalogOpen||wcscmp(typed,L"Prefer")||GetWindowTextLengthW(findBox)||ListView_GetItemCount(catalog::list)!=1){ok=false;failures+=L"FAIL: typing in Find a tool did not open All tools filtered by the text.\r\n";}}
 SendMessageW(window,WM_COMMAND,MAKEWPARAM(605,BN_CLICKED),(LPARAM)catalog::back);SetWindowTextW(catalog::search,L"");
 for(int i=0;i<int(home::tools.size());++i){if(i==7)continue;activate(window,i);const auto expected=noticeText;noticeText.clear();SendMessageW(window,WM_COMMAND,MAKEWPARAM(home::controlId(i),BN_CLICKED),(LPARAM)buttons[i]);ok=ok&&noticeText==expected;if(noticeText!=expected)failures+=L"FAIL: "+std::wstring(home::tools[size_t(i)].name)+L" opened differently from its row and its button.\r\n";}
 for(size_t l=0;l<home::links.size();++l){noticeText.clear();SendMessageW(window,WM_COMMAND,MAKEWPARAM(home::FirstLink+l,BN_CLICKED),(LPARAM)links[l]);if(noticeText.find(home::links[l].label)==std::wstring::npos||noticeText.find(L"No tool was opened")==std::wstring::npos){ok=false;failures+=L"FAIL: a card link did not route to its preview notice.\r\n";}}
 for(int width:{700,900,1100,1400}){SetWindowPos(window,nullptr,0,0,ui::d(width),ui::d(520),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);layoutHome(window);
  for(size_t l=0;l<home::links.size();++l){RECT link{},card{},overlap{};GetWindowRect(links[l],&link);GetWindowRect(buttons[home::links[l].tool],&card);if(IntersectRect(&overlap,&link,&card)||link.top<card.bottom||link.left<card.left||link.right>card.right){ok=false;failures+=L"FAIL: a card link overlaps or leaves its card.\r\n";break;}}}
 for(int width:{700,900,1100,1400}){SetWindowPos(window,nullptr,0,0,ui::d(width),ui::d(520),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);layoutHome(window);
  for(HWND control:buttons){RECT r{};GetClientRect(control,&r);ok=ok&&r.right>0&&r.bottom>0;}}
 SetWindowPos(window,nullptr,0,0,ui::d(1100),ui::d(820),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);layoutHome(window);
 SendMessageW(window,WM_COMMAND,MAKEWPARAM(107,BN_CLICKED),(LPARAM)buttons[7]);ok=ok&&catalogOpen&&ListView_GetTopIndex(catalog::list)==0;SetWindowTextW(catalog::search,L"FIELD NOTES");ok=ok&&ListView_GetItemCount(catalog::list)==0&&!IsWindowEnabled(catalog::open);SetWindowTextW(catalog::search,L"Preferences");ok=ok&&ListView_GetItemCount(catalog::list)==1&&catalog::selected()->command==2915;{wchar_t shown[512]{};GetWindowTextW(catalog::status,shown,512);ok=ok&&!wcsncmp(shown,L"1 tool shown.",13);}
 SendMessageW(window,WM_COMMAND,MAKEWPARAM(604,BN_CLICKED),(LPARAM)catalog::open);wchar_t status[512]{};GetWindowTextW(catalog::status,status,512);ok=ok&&wcsstr(status,L"No tool was opened");
 SetWindowTextW(catalog::status,L"");MSG enter{};enter.hwnd=catalog::list;enter.message=WM_KEYDOWN;enter.wParam=VK_RETURN;ok=ok&&catalogKey(window,enter);GetWindowTextW(catalog::status,status,512);ok=ok&&wcsstr(status,L"Preferences");enter.hwnd=catalog::search;ok=ok&&!catalogKey(window,enter);
 SetWindowTextW(catalog::search,L"zz-no-such-feature-zz");ok=ok&&ListView_GetItemCount(catalog::list)==0&&!IsWindowEnabled(catalog::open);SetWindowTextW(catalog::search,L"");
 const auto shortcuts=SendMessageW(catalog::category,CB_FINDSTRINGEXACT,WPARAM(-1),(LPARAM)L"Windows shortcuts");SendMessageW(catalog::category,CB_SETCURSEL,shortcuts,0);catalog::fill();
 for(int row=0;row<ListView_GetItemCount(catalog::list);++row){LVITEMW item{};item.mask=LVIF_PARAM;item.iItem=row;ListView_GetItem(catalog::list,&item);if(item.lParam==3175)ListView_SetItemState(catalog::list,row,LVIS_SELECTED,LVIS_SELECTED);}
 SendMessageW(catalog::category,CB_SETCURSEL,0,0);catalog::fill();const int selected=ListView_GetNextItem(catalog::list,-1,LVNI_SELECTED);ok=ok&&catalog::selected()&&catalog::selected()->command==3175&&rowVisible(selected);if(!(catalog::selected()&&catalog::selected()->command==3175&&rowVisible(selected))){const auto reason=blockedFeature(*workspace::find(3175));failures+=L"FAIL: the System Restore row was not selected and visible"+(reason?std::wstring(L" (")+reason+L")":std::wstring())+L".\r\n";}
 for(const auto& feature:workspace::features){dispatchFeature(window,feature);GetWindowTextW(catalog::status,status,512);const bool fine=blockedFeature(feature)||wcsstr(status,L"No tool was opened");ok=ok&&fine;if(!fine)failures+=L"FAIL: "+std::wstring(feature.name)+L" neither opened in preview nor explained why not.\r\n";}
 SetWindowTextW(catalog::search,L"Offline Account Recovery");
 SetWindowPos(window,nullptr,0,0,ui::d(727),ui::d(814),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);layoutHome(window);
 RECT compactTitle{},compactChips{},compactList{};GetWindowRect(catalog::detailTitle,&compactTitle);GetWindowRect(catalog::chips,&compactChips);GetWindowRect(catalog::list,&compactList);
 wchar_t compactName[64]{};GetWindowTextW(catalog::detailTitle,compactName,_countof(compactName));
 if(wcscmp(compactName,L"Offline Account Recovery")||compactTitle.bottom>compactChips.top||compactTitle.right-compactTitle.left<compactList.right-compactList.left){
  ok=false;failures+=L"FAIL: compact catalog title does not occupy its own full-width line above the badges.\r\n";
 }
 SetWindowTextW(catalog::search,L"");
 for(int width:{700,1100})for(int height:{520,820}){SetWindowPos(window,nullptr,0,0,ui::d(width),ui::d(height),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);layoutHome(window);RECT titleRect{},detailsRect{},openRect{},overlap{};GetWindowRect(catalog::detailTitle,&titleRect);GetWindowRect(catalog::details,&detailsRect);GetWindowRect(catalog::open,&openRect);const int row=ListView_GetNextItem(catalog::list,-1,LVNI_SELECTED);ok=ok&&titleRect.bottom<=detailsRect.top&&!IntersectRect(&overlap,&detailsRect,&openRect)&&rowVisible(row);}
 SendMessageW(window,WM_COMMAND,MAKEWPARAM(605,BN_CLICKED),(LPARAM)catalog::back);ok=ok&&!catalogOpen;const bool native=checkNative(window);return ok&&native;
}
LRESULT CALLBACK proc(HWND window,UINT m,WPARAM a,LPARAM b){
 if(LRESULT painted=0;ui::paintSurface(window,m,painted))return painted;
 switch(m){
 case WM_APP+76:{
  KillTimer(window,76);
  const auto settings=network_catalog::settings();
  const bool hasCatalog=network_catalog::hasPack(network_catalog::packRoot(network_catalog::portableData()))||
                        network_catalog::hasPack(network_catalog::packRoot(network_catalog::localData()))||
                        (!updatePe&&network_catalog::hasPack(network_catalog::sharedSource()));
  if(offeredWayNet||!network_catalog::shouldPrompt(updatePe,a!=0,hasCatalog,
       network_catalog::suppressFirstStart(network_catalog::firstStartChoice(settings).value,home_updates::nowMs())))return 0;
  const auto runtime=network_catalog::runtime();
  const auto folder=runtime/L"Apps"/L"Support"/network_catalog::imagePath().parent_path().filename();
  const auto waynet=folder/L"WaymarkNetworkCatalog.exe";
  std::error_code error;
  const auto estimate=std::filesystem::is_regular_file(waynet,error)?network_catalog::estimateMB(runtime):0;
  if(!estimate){
   // The packed launcher can open Home while it is still extracting the core tools.
   if(packedToolsPending&&b<240)SetTimer(window,76,500,nullptr);
   return 0;
  }
  const auto details=L"About "+std::to_wstring(estimate)+L" MB from Microsoft's Update Catalog. Recommended for technicians.";
  const TASKDIALOG_BUTTON choices[]={{IDYES,L"Download"},{IDNO,L"Not now"}};
  TASKDIALOGCONFIG prompt{};prompt.cbSize=sizeof(prompt);prompt.hwndParent=window;
  prompt.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;
  prompt.pszWindowTitle=L"Waymark";prompt.pszMainInstruction=L"Download network drivers for offline use?";
  prompt.pszContent=details.c_str();prompt.pszVerificationText=L"Don't ask again";
  prompt.cButtons=_countof(choices);prompt.pButtons=choices;prompt.nDefaultButton=IDNO;
  offeredWayNet=true;
  int choice=IDCANCEL;BOOL never=FALSE;
  if(FAILED(ui::taskDialog(&prompt,&choice,nullptr,&never)))return 0;
  const auto retry=L"retry:"+std::to_wstring(home_updates::nowMs()+home_updates::retryInterval);
  if((never||choice==IDYES||choice==IDNO)&&!network_catalog::savePreference(settings,never?L"never":retry.c_str()))
   ui::notify(window,L"Waymark",L"WayNet preference could not be saved",
              L"The local settings could not be written.",TD_WARNING_ICON);
  if(choice==IDYES){
   const bool opened=start(window,waynet.wstring(),L"--build-driver-pack",SW_SHOWMINNOACTIVE,L"WayNet");
   if(!opened)ui::notify(window,L"Waymark",L"WayNet did not start",L"Open WayNet and choose Build offline driver pack.",TD_WARNING_ICON);
  }
  return 0;}
 case WM_CREATE:{ui::init(window);ui::surface(window);heading=ui::text(window,L"Waymark",1,ui::section);subtitle=ui::text(window,homeSubtitle(),2,nullptr,SS_ENDELLIPSIS);ui::secondary(subtitle);SetPropW(heading,L"WaymarkCanvas",(HANDLE)1);SetPropW(subtitle,L"WaymarkCanvas",(HANDLE)1);
  groups[0]=ui::text(window,L"Start here",13,ui::section,SS_OWNERDRAW);groups[1]=ui::text(window,L"System maintenance",10,ui::section,SS_OWNERDRAW);groups[2]=ui::text(window,L"Diagnostics",11,ui::section,SS_OWNERDRAW);groups[3]=ui::text(window,L"Troubleshoot and repair",14,ui::section,SS_OWNERDRAW);groups[4]=ui::text(window,L"Workspace",12,ui::section,SS_OWNERDRAW);for(HWND group:groups)SetPropW(group,L"WaymarkTextRole",(HANDLE)2);
  statusCells[0]=ui::text(window,L"",FirstStatusControl,ui::body,SS_OWNERDRAW);
  for(int i=1;i<int(_countof(statusTools));++i)statusCells[i]=ui::button(window,L"",FirstStatusControl+i);
  home_findings::create(window);home_findings::sync(home_status::now.board);
  labelStatus();statusRefreshRequested=true;
  // Creation order is tab order: each Start here card, then its links; then the compact rows.
  for(size_t position=0;position<home::cardOrder.size();++position){const int i=home::cardOrder[position];const auto& t=home::tools[size_t(i)];buttons[i]=ui::button(window,t.name,home::controlId(i));ui::tile(buttons[i],ui::icon(t.icon,40),t.about);
   if(position>=3){SetPropW(buttons[i],L"WaymarkTileRow",(HANDLE)1);if(std::find(home::newTools.begin(),home::newTools.end(),i)!=home::newTools.end())SetPropW(buttons[i],L"WaymarkTileBadge",(HANDLE)L"New");continue;}
   bool linked=false;for(size_t l=0;l<home::links.size();++l)if(home::links[l].tool==i){links[l]=ui::button(window,home::links[l].label,int(home::FirstLink+l));SetPropW(links[l],L"WaymarkLink",(HANDLE)1);SetPropW(links[l],L"WaymarkLinkPill",(HANDLE)1);linked=true;}
   SetPropW(buttons[i],L"WaymarkTileFlat",(HANDLE)(INT_PTR)(linked?2:1));}
  createUpdateControls(window);
  findBox=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,0,0,1,1,window,(HMENU)(INT_PTR)FindControl,nullptr,nullptr);ui::field(findBox);SendMessageW(findBox,EM_SETLIMITTEXT,256,0);ui::cue(findBox,L"Find a tool  (Ctrl+K)");
  moreButton=ui::glyphButton(window,L"More",MoreControl,0xE712,ui::ink,true);
  benchLink=ui::glyphButton(window,L"Open activity log",BenchLogControl,0xE8E5);ShowWindow(benchLink,SW_HIDE);
  copyContext=ui::glyphButton(window,L"Copy model and serial",CopyContextControl,0xE8C8,ui::muted,true);ShowWindow(copyContext,SW_HIDE);
  recentCard=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,window,(HMENU)(INT_PTR)RecentControl,nullptr,nullptr); // created after Open bench log, so the card paints under it
  notice=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,window,(HMENU)4,nullptr,nullptr);
  // The All tools catalogue is built after the first frame (WinMain): nobody sees it before a search, and it costs 30-50 ms.
  refreshAvailability();fonts();refreshWorkspacePreferences(window);return 0;}
 case WM_ACTIVATE:if(LOWORD(a)!=WA_INACTIVE&&!firstPaintPending){
  if(statusDirty){statusDirty=false;statusRefreshRequested=true;}refreshStatus(window);
  refreshAvailability();if(catalogOpen)catalog::fill(true);refreshWorkspacePreferences(window);refreshUpdatePreference();
 }else closeUpdatePanel();break; // DefWindowProc still gives the window keyboard focus
 case WM_MOVE:closeUpdatePanel(true);break;
 case WM_SIZE:closeUpdatePanel(true);layoutHome(window);return 0;
 case WM_DPICHANGED:{ui::init(window,HIWORD(a));fonts();const auto r=reinterpret_cast<RECT*>(b);SetWindowPos(window,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);layoutHome(window);return 0;}
 case WM_SETTINGCHANGE:case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:if(m==WM_SETTINGCHANGE&&!ui::settingsChanged(a,b))return 0;ui::init(window);fonts();layoutHome(window);RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);return 0;
 case WM_GETMINMAXINFO:((MINMAXINFO*)b)->ptMinTrackSize={ui::d(680),ui::d(520)};return 0;
 case WM_VSCROLL:{SCROLLINFO s{sizeof(s),SIF_ALL};GetScrollInfo(window,SB_VERT,&s);int next=scrollPosition;switch(LOWORD(a)){case SB_LINEUP:next-=28;break;case SB_LINEDOWN:next+=28;break;case SB_PAGEUP:next-=int(s.nPage);break;case SB_PAGEDOWN:next+=int(s.nPage);break;case SB_THUMBTRACK:next=s.nTrackPos;break;}KillTimer(window,19);homeGliding=false;homeScrollTo(window,next);return 0;}
 case WM_MOUSEWHEEL:if(catalogOpen)ui::forwardWheel(catalog::list,WM_MOUSEWHEEL,a,b);else{UINT lines=3;SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);RECT client{};GetClientRect(window,&client);const int shift=wheel.distance(GET_WHEEL_DELTA_WPARAM(a),lines,MulDiv(client.bottom,96,int(ui::dpi)));if(shift){homeGlide=std::clamp((homeGliding?homeGlide:scrollPosition)-shift,0,std::max(0,homeContent-homeView));if(GET_WHEEL_DELTA_WPARAM(a)%WHEEL_DELTA==0&&ui::glideOn()){homeGliding=true;SetTimer(window,19,15,nullptr);}else homeScrollTo(window,homeGlide);}}return 0;
 case WM_NOTIFY:{auto header=reinterpret_cast<NMHDR*>(b);if(header->hwndFrom==catalog::list){if(LRESULT drawn=0;grouped::drawStatus(b,drawn,catalog::list,1,[](int row){wchar_t t[24]{};ListView_GetItemText(catalog::list,row,1,t,24);return !*t?-1:!wcscmp(t,L"Asks first")?2:0;}))return drawn;if(header->code==LVN_ITEMCHANGED)catalog::selection();if(header->code==NM_DBLCLK||(header->code==LVN_KEYDOWN&&reinterpret_cast<NMLVKEYDOWN*>(b)->wVKey==VK_RETURN))if(auto feature=catalog::selected())dispatchFeature(window,*feature);return 0;}break;}
 case WM_COMMAND:{if(homeClosing&&LOWORD(a)!=32)return 0;if(catalog::list&&((LOWORD(a)==600&&HIWORD(a)==EN_CHANGE)||(LOWORD(a)==601&&HIWORD(a)==CBN_SELCHANGE))){catalog::fill();return 0;}
  if(LOWORD(a)==604&&HIWORD(a)==BN_CLICKED){if(auto feature=catalog::selected())dispatchFeature(window,*feature);return 0;}
  if(LOWORD(a)==605&&HIWORD(a)==BN_CLICKED){showCatalog(window,false);return 0;}
  if(LOWORD(a)==34){showCatalog(window,true);return 0;}
  if(LOWORD(a)==workspace::ProcessesCommand){dispatchFeature(window,*workspace::find(workspace::ProcessesCommand));return 0;}
  if(LOWORD(a)==UpdateControl){
   if(HIWORD(a)==BN_SETFOCUS){KillTimer(window,19);homeGliding=false;homeScrollTo(window,0);}
   if(HIWORD(a)==BN_CLICKED)toggleUpdatePanel(window);
   return 0;
  }
  if(LOWORD(a)==LaterCommand&&HIWORD(a)==BN_CLICKED&&IsWindowVisible(updatePanel)){
   dismissedUpdate=updateResult.version;pulseStarted=0;
   if(!preview)home_updates::dismissVersion(waymark_local::settingsFile(),dismissedUpdate);
   closeUpdatePanel(true);refreshUpdatePanel();return 0;
  }
  if(LOWORD(a)==UpdateAction&&HIWORD(a)==BN_CLICKED&&IsWindowVisible(updatePanel)&&!checkingUpdate){
   if(hasUpdateResult()&&updateResult.state==State::Newer){
    reviewUpdate(window);
   }else startUpdate(window,true);
   return 0;
  }
  if(LOWORD(a)==35){dispatchFeature(window,*workspace::find(57664));return 0;}
  if(LOWORD(a)==workspace::offlineRegistryPe.command){dispatchFeature(window,workspace::offlineRegistryPe);return 0;}
  if(LOWORD(a)==33){dispatchFeature(window,*workspace::find(2915));return 0;}
  if(home_findings::command(LOWORD(a),HIWORD(a),home_status::now.board,findingsHost(window)))return 0;
  if(LOWORD(a)==MoreControl){if(HIWORD(a)==BN_CLICKED)showMore(window);return 0;}
  if(LOWORD(a)==FindControl){if(HIWORD(a)==EN_CHANGE&&!catalogOpen)findTool(window);return 0;}
  if(LOWORD(a)==BenchLogControl){if(HIWORD(a)==BN_CLICKED)openBenchLog(window);return 0;}
  if(LOWORD(a)==CopyContextControl){if(HIWORD(a)==BN_CLICKED)copyContextLine(window);return 0;}
  const int cell=LOWORD(a)-FirstStatusControl,link=home::link(LOWORD(a));
  const int index=cell>0&&cell<int(_countof(statusTools))?statusTools[cell]:link>=0?link:home::action(LOWORD(a));
  if(index>=0||index==DriveHealthCell){if(HIWORD(a)==BN_CLICKED){if(index==DriveHealthCell)dispatchFeature(window,*workspace::find(DriveHealthCommand));else if(link>=0)activateLink(window,link);else activate(window,index);}if(HIWORD(a)==BN_SETFOCUS){RECT c{},r{};GetWindowRect((HWND)b,&c);GetClientRect(window,&r);MapWindowPoints(nullptr,window,(POINT*)&c,2);int next=scrollPosition;if(c.top<0)next+=MulDiv(c.top-8,96,int(ui::dpi));else if(c.bottom>r.bottom)next+=MulDiv(c.bottom-r.bottom+12,96,int(ui::dpi));KillTimer(window,19);homeGliding=false;homeScrollTo(window,next);}return 0;}
  if(LOWORD(a)==31){
   if(preview)message(window,L"Preview: offline guide selected.");
   else{
    const auto guide=fullPath(L"Waymark-Help.html");
    if(!openDocument(window,guide))message(window,L"The offline guide could not open. Its file is "+guide+L".");
   }
   return 0;
  }
  if(LOWORD(a)==DesktopCommand){toggleDesktop(window);return 0;}
  if(LOWORD(a)==32){SendMessageW(window,WM_CLOSE,0,0);return 0;}break;}
 case WM_CTLCOLORSTATIC:return ui::color((HDC)a,(HWND)b);
 case StatusReady:if(statusWorker.joinable()){statusWorker.join();if(collectedStatus.ready){home_findings::arrived(collectedStatus.board,home_status::now.board);home_status::now=std::move(collectedStatus);if(!catalogOpen)home_findings::sync(home_status::now.board);labelStatus();refreshAvailability();if(!catalogOpen){layoutHome(window); /* the context line, its copy button and the Recent card follow the new figures */InvalidateRect(recentCard,nullptr,FALSE);}}refreshStatus(window);}return 0;
 case WM_DRAWITEM:if(home_findings::draw(reinterpret_cast<DRAWITEMSTRUCT*>(b),home_status::now.board))return TRUE;
  if(auto d=reinterpret_cast<DRAWITEMSTRUCT*>(b);d->hwndItem==updateButton&&updateButton){
  ui::buffered(d,[](DRAWITEMSTRUCT* item){
   ui::drawButtonDirect(reinterpret_cast<LPARAM>(item));
   const bool hot=GetPropW(item->hwndItem,L"WaymarkHover")!=nullptr;
   const bool pressed=(item->itemState&ODS_SELECTED)!=0;
   const auto back=ui::highContrast?GetSysColor(COLOR_WINDOW):pressed?RGB(220,228,236):hot?RGB(232,238,244):ui::surfaceBack(item->hwndItem);
   paintIndicator(item->hDC,item->rcItem.right-ui::d(8),item->rcItem.top+ui::d(8),true,back);
  });return TRUE;
 }else if(d->CtlID==610){catalog::draw(d);return TRUE;}else if(d->CtlID>=10&&d->CtlID<=14){drawSection(d);return TRUE;}else if(d->CtlID>=FirstStatusControl&&d->CtlID<FirstStatusControl+_countof(statusTools)){ui::buffered(d,[](DRAWITEMSTRUCT* item){const int index=int(item->CtlID)-FirstStatusControl;home_status::draw(item,index,index?statusName(index):nullptr);});return TRUE;}else if(d->CtlID==4){ui::buffered(d,[](DRAWITEMSTRUCT* item){if(!noticeLevel){ui::banner(item->hDC,item->rcItem,noticeLevel,noticeText,ui::ground);return;}
   const auto dc=item->hDC;
   ui::banner(dc,item->rcItem,noticeLevel,L"",ui::ground);
   auto area=item->rcItem;area.left+=ui::d(50);area.right-=ui::d(12);
   const auto font=SelectObject(dc,ui::strong);
   SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ui::ink);
   auto measured=area;
   const UINT flags=DT_WORDBREAK|DT_NOPREFIX;
   DrawTextW(dc,noticeText.c_str(),-1,&measured,flags|DT_CALCRECT);
   area.top+=std::max<LONG>(0,(area.bottom-measured.bottom)/2);
   DrawTextW(dc,noticeText.c_str(),-1,&area,flags);
   SelectObject(dc,font);});return TRUE;}else if(d->CtlID==RecentControl){ui::buffered(d,[](DRAWITEMSTRUCT* item){home_status::drawRecent(item);});return TRUE;}if(ui::drawButton(b))return TRUE;break;
 case WM_CLOSE:closeHome(window);return 0;
 case WM_TIMER:if(a==76){
  static unsigned retries=0;
  return SendMessageW(window,WM_APP+76,1,++retries);
 }if(a==UpdateAnimationTimer){
  if(pulseStarted&&GetTickCount64()-pulseStarted>=1000)pulseStarted=0;
  if(!pulseStarted&&!checkingUpdate)KillTimer(window,UpdateAnimationTimer);
  InvalidateRect(updateButton,nullptr,FALSE);
  if(checkingUpdate&&IsWindowVisible(updatePanel))InvalidateRect(updatePanel,nullptr,FALSE);
  return 0;
 }if(a==UpdateRetryTimer){KillTimer(window,UpdateRetryTimer);startUpdate(window,false);return 0;}if(a==UpdateTimer){finishUpdate(window);return 0;}if(a==19){const int before=scrollPosition;homeScrollTo(window,ui::glideStep(scrollPosition,homeGlide));if(scrollPosition==homeGlide||scrollPosition==before){KillTimer(window,19);homeGliding=false;}return 0;}if(a==DesktopCloseTimer&&homeClosing){if(desktopPanel)desktopPanel->poll();if(!desktopPanel||desktopPanel->readyToDestroy())closeHome(window);return 0;}break;
 case WM_INITMENUPOPUP:updateDesktopMenu(window);return 0;
 case WM_SYSCOMMAND:if((a&0xFFF0)==SC_KEYMENU&&b==0&&!catalogOpen&&moreMenu){showMore(window);return 0;}break; // Alt or F10 opens the ⋯ menu, as it opened the old menu bar
 case WM_DESTROY:desktopPanel.reset();ui::cleanup();PostQuitMessage(0);return 0;
 }return DefWindowProcW(window,m,a,b);
}
}
int WINAPI wWinMain(HINSTANCE image,HINSTANCE,PWSTR,int show){
 SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
 struct Join{~Join(){if(statusWorker.joinable())statusWorker.join();}} joinStatus;
 int count=0;auto args=CommandLineToArgvW(GetCommandLineW(),&count);bool compact=false,uiTest=false;std::wstring report,packedRoot,packedOwner;
 int (*diagnostic)(HINSTANCE,int)=nullptr;bool keyboard=false;int layout=-1;
 std::wstring afterUpdate;
 if(args){for(int i=1;i<count;++i){
  if(!wcscmp(args[i],L"--after-update")&&i+1<count){afterUpdate=args[++i];continue;}
  if(!wcscmp(args[i],L"--preview"))preview=true;if(!wcscmp(args[i],L"--preview-blocked-launch"))previewBlocked=preview=true;if(!wcscmp(args[i],L"--plain-runtime"))SetEnvironmentVariableW(L"WAYMARK_EDITION",L"Plain");if(!wcscmp(args[i],L"--preview-update")){
  previewUpdate=L"newer";
  if(i+1<count&&wcsncmp(args[i+1],L"--",2))previewUpdate=args[++i];
 }if(!wcscmp(args[i],L"--compact"))compact=true;if(!wcscmp(args[i],L"--pixel-test"))diagnostic=pixel_test::run;if(!wcscmp(args[i],L"--window-identifier"))diagnostic=window_identifier::run;if(!wcscmp(args[i],L"--network-drives"))diagnostic=network_drives::run;if(!wcscmp(args[i],L"--product-keys"))diagnostic=product_keys::run;if(!wcscmp(args[i],L"--pe-keyboard")){keyboard=true;if(i+1<count)layout=pe_keyboard::preset(args[++i]);}if(!wcscmp(args[i],L"--ui-test")&&i+1<count){uiTest=preview=true;report=args[++i];}
  if(!wcscmp(args[i],L"--packed-runtime")&&i+1<count){packedRoot=args[++i];continue;}
  if(!wcscmp(args[i],L"--packed-owner")&&i+1<count){packedOwner=args[++i];continue;}
  if(!wcscmp(args[i],L"--pending-runtime")&&i+1<count){
   const std::wstring root=args[++i];
   if(!_wcsicmp(root.c_str(),fullPath(L"..\\..\\..").c_str())){
    SetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",root.c_str());
    packedToolsPending=true;
   }
  }
 }LocalFree(args);}
 if(!packedRoot.empty()||!packedOwner.empty())
  packed_runtime::restoreElevationContext(packedRoot,packedOwner,fullPath(L"..\\..\\.."));
 if(keyboard&&!preview)return layout<0?ERROR_INVALID_PARAMETER:pe_keyboard::show(nullptr,layout,pe_keyboard::isPE());
 if(diagnostic&&!preview){ui::awareness();return diagnostic(image,show);}
 firstPaintPending=!uiTest;
 packedToolsPending&=!preview;
 if(startupTiming.enabled&&PortableEdition()){
  wchar_t root[32768]{};
  runtime_home::Fact startupStampFact;
  const auto len=GetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",root,_countof(root));
  if(len&&len<_countof(root)&&runtime_home::facts(std::wstring(root)+L"\\.waymark-verified",startupStampFact))
   startupTiming.open(root);
 }
 if(!preview){loadWorkspacePrefs=app_preferences::load;isPEEnvironment=pe_keyboard::isPE;desktopHooks.collect=desktop_info::collect;desktopHooks.allowClipboard=true;}
 updatePe=preview?previewUpdate==L"pe":!updateAllowed();
 if(!uiTest&&previewUpdate.empty())home_status::collector=home_status::collect;
 if(!uiTest&&preview&&!previewUpdate.empty()){
  auto& figures=home_status::now;
  figures.ready=true;figures.windows=L"Windows 11 Pro";figures.version=L"24H2";
  figures.model=L"Preview workstation";figures.totalBytes=512ULL<<30;figures.freeBytes=218ULL<<30;
  figures.storage=0;figures.problems=0;
  figures.recent.push_back({L"2026-12-03 08:30",L"Export WayLog report",L"",L"Completed"});
  auto& board=figures.board;board.ready=true;board.canPick=true;board.job=L"0123456789abcdef0123456789abcdef";board.name=L"Ticket 4471";board.total=5;board.unassigned=2;
  const auto at=job_findings::detail::nowMs();
  board.top={{board.job,L"",at-3600000,L"Drive Health",L"disk-health",L"problem",L"Replace",L"Disk 1 WDC WD10EZEX (SATA, 1.0 TB): Replace. 16 sectors are waiting to be remapped."},
             {board.job,L"",at-5400000,L"WDIAG",L"diagnostic-run",L"warning",L"warnings",L"Stability: Finished with warnings (9 tests, 0 failed, 1 with warnings)"},
             {board.job,L"",at-7200000,L"WayFix",L"repair",L"info",L"done",L"Reset network settings: done."}};
 }
 ui::awareness();INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES|ICC_BAR_CLASSES|ICC_PROGRESS_CLASS};InitCommonControlsEx(&controls);
 WNDCLASSW cls{};cls.hInstance=image;cls.lpszClassName=L"Waymark.MainHome";cls.lpfnWndProc=proc;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);
 // The ⋯ button's menu replaces the old Waymark / Tools / Help menu bar (same commands and ids).
 moreMenu=CreatePopupMenu();AppendMenuW(moreMenu,MF_STRING,34,L"All tools...");
 AppendMenuW(moreMenu,MF_STRING,workspace::ProcessesCommand,L"WayMon");
 AppendMenuW(moreMenu,MF_STRING,DesktopCommand,L"Desktop Information");AppendMenuW(moreMenu,MF_STRING,33,L"Preferences...");AppendMenuW(moreMenu,MF_SEPARATOR,0,nullptr);if(exists(fullPath(L"Waymark-Help.html")))AppendMenuW(moreMenu,MF_STRING,31,L"Quick guide (offline)");AppendMenuW(moreMenu,MF_STRING,35,L"About Waymark...");AppendMenuW(moreMenu,MF_SEPARATOR,0,nullptr);AppendMenuW(moreMenu,MF_STRING,32,L"Exit");
 struct MenuOwner{~MenuOwner(){if(moreMenu)DestroyMenu(moreMenu);moreMenu=nullptr;}} ownMenu;
 const auto creating=startupTiming.clock();
 HWND window=CreateWindowExW(WS_EX_COMPOSITED,cls.lpszClassName,preview?L"Waymark - Interface preview (tools disabled)":L"Waymark",WS_OVERLAPPEDWINDOW|WS_VSCROLL|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1040,800,nullptr,nullptr,image,nullptr);if(!window)return 1;
 if(uiTest){catalog::create(window,blockedFeature);fonts();const bool ok=checkControls(window);FILE* file=nullptr;const bool opened=_wfopen_s(&file,report.c_str(),L"wb")==0;
  if(opened){fprintf(file,"%s: 18-tool Home order with the update button, Find a tool, card links and the More button, card link routes, status keyboard shortcuts and refresh, four UI widths, compact catalog details, catalog search/empty state/back, Enter routing, filtered selection visibility and all feature dispatches; preview launched no tools; Windows tools and power open natively\n",ok?"PASS":"FAIL");if(!failures.empty()){const int n=WideCharToMultiByte(CP_UTF8,0,failures.c_str(),-1,nullptr,0,nullptr,nullptr);std::string utf8(size_t(n>1?n:1),'\0');WideCharToMultiByte(CP_UTF8,0,failures.c_str(),-1,utf8.data(),n,nullptr,nullptr);fputs(utf8.c_str(),file);}fclose(file);}DestroyWindow(window);return ok&&opened?0:1;}
 ui::initialSize(window,compact?700:1100,compact?520:820);
 startupTiming.record(L"create window",creating);
 const auto paint=startupTiming.clock();
 ShowWindow(window,show);
 startupTiming.record(L"show",paint);
 // The first WM_SIZE layout has already painted everything (ui::laidOut); paint only what is still invalid.
 RedrawWindow(window,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
 if(!preview)updater::homeReady(afterUpdate);
 startupTiming.record(L"paint",paint);
 startupTiming.record(L"first paint",startupTiming.start);
 if(!catalog::list){const auto building=startupTiming.clock();catalog::create(window,blockedFeature);fonts();startupTiming.record(L"catalogue",building);}
 firstPaintPending=false;
 refreshStatus(window);
 initializeDesktop(window);
 if(preview){
  if(previewBlocked)start(window,fullPath(L"..\\..\\Support\\WaymarkWayFix.exe"),nullptr,SW_SHOWNORMAL,L"WayFix");
  if(previewUpdate==L"newer"){
   presentUpdate(window,home_updates::parse(
    R"({"tag_name":"v0.9.8.0","html_url":")" WAYMARK_RELEASE_URL R"(tag/v0.9.8.0","body":"### What's new\n- WayFile preserves downloaded-file marks when technicians copy files to another disk.\n- WayMon refreshes process details in place and keeps the selected process visible.\n- WayNet reports driver import results.\n- Home keeps tool search in the header.\n- Drive Health exports partial serial numbers by default.","published_at":"2026-12-05T18:25:46Z","draft":false,"prerelease":false})",
    WAYMARK_VERSION_ASCII),true);
  }else if(previewUpdate==L"current")presentUpdate(window,{State::Current},true);
  else if(previewUpdate==L"none")presentUpdate(window,{State::NoReleases},true);
  else if(previewUpdate==L"error")presentUpdate(window,{State::Error},true);
  else if(previewUpdate==L"offline")presentUpdate(window,{State::Offline},true);
  else if(previewUpdate==L"off"){
   automaticUpdates=false;
   updateResult={State::Newer,"0.9.7.6",{},{},home_updates::nowMs()};
  }
  else if(previewUpdate==L"checking"){checkingUpdate=true;SetTimer(window,UpdateAnimationTimer,40,nullptr);}
  refreshUpdatePanel();
 }else if(!updatePe){
  const auto waynetChoice=network_catalog::firstStartChoice(network_catalog::settings());
  if(waynetChoice.saveFailed){
   message(window,L"WayNet preference could not be saved. Using the preference from the portable drive.");
  }
  if(!network_catalog::suppressFirstStart(waynetChoice.value,home_updates::nowMs())){
   try{std::thread([window]{if(home_updates::windowsOnline())PostMessageW(window,WM_APP+76,1,0);}).detach();}catch(...){}
  }
  const auto path=waymark_local::settingsFile();
  home_updates::Preferences preferences;
  if(home_updates::readPreferences(path,preferences)){
   automaticUpdates=preferences.automatic;
   dismissedUpdate=home_updates::dismissedVersion(path);
   if(automaticUpdates&&preferences.checkedMs&&!preferences.legacyResult){
    // Only a saved newer release is shown before this start's own check: a saved "up to date" may be another version's.
    const auto order=home_updates::compare(preferences.version,WAYMARK_VERSION_ASCII);
    if(preferences.result==State::Newer&&order&&*order>0&&!updater::skipped(path,preferences.version))
     presentUpdate(window,{preferences.result,preferences.version,
                           preferences.url,preferences.notes,preferences.checkedMs,preferences.published},true);
    manualResult=false;
   }
  }
  refreshUpdatePanel();
  const auto now=home_updates::nowMs();
  if(automaticUpdates){
   const auto delay=home_updates::automaticDelay(preferences,now);
   if(!delay)startUpdate(window,false);
   else if(!home_updates::onlineSuccess(preferences.result))SetTimer(window,UpdateRetryTimer,UINT(delay),nullptr);
  }
 }
 MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){if(!(desktopPanel&&desktopPanel->translate(&message))&&!updateInput(message)&&!statusKey(window,message)&&!findKey(message)&&!catalogKey(window,message)&&!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}}return int(message.wParam);
}

