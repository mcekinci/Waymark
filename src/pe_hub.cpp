// Native PE entry point. Opening this hub never initiates a repair.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <cstdio>
#include "native_ui.hpp"
#include "checked_tool_launch.hpp"
#include "home_model.hpp"
#include "pe_keyboard.hpp"
#include "hive_chooser.hpp"
#include <winsock2.h>
#include <iphlpapi.h>
#pragma comment(lib,"iphlpapi.lib")
#include <shlobj.h>
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"advapi32.lib")
struct Tool {const wchar_t* name;const wchar_t* description;const wchar_t* path;int icon;};
#if defined(_M_ARM64)
#define WAYMARK_PE_ARCH L"ARM64"
#else
#define WAYMARK_PE_ARCH L"X64"
#endif
enum {FilesTool,CrashTool,HardwareTool,NetworkTool,DiskTool,RecoveryTool,SensorsTool,ToolCount};
static const Tool tools[]={
 {L"WayFile",L"Browse disks and copy files between the two explorer panes.",L"Apps\\Files\\" WAYMARK_PE_ARCH L"\\WaymarkFileManager.exe",102},
#if defined(_M_ARM64)
 {L"WayBSOD",L"WayBSOD has no native ARM64 build yet.",nullptr,111},
#else
 {L"WayBSOD",L"See which driver the offline Windows' blue screens point at and what to try.",L"Apps\\Support\\" WAYMARK_PE_ARCH L"\\WaymarkWayBSOD.exe",111},
#endif
#if defined(_M_ARM64)
 {L"Test hardware",L"WDIAG has no native ARM64 build.",nullptr,110},
#else
 {L"Test hardware",L"Check CPU, memory and disks to tell hardware faults from Windows faults.",L"Apps\\Legacy\\X64\\WaymarkWdiag.exe",110},
#endif
 {L"WayNet",L"Review adapters and load a matching signed driver into this PE session.",L"Apps\\Support\\" WAYMARK_PE_ARCH L"\\WaymarkNetworkRescue.exe",106},
 {L"WayDisk",L"Capture SD cards and disks, restore and verify images, clone disks.",L"Apps\\Support\\" WAYMARK_PE_ARCH L"\\WaymarkDiskImageClone.exe",107},
 {L"Windows Recovery",L"Review the target offline Windows installation before choosing an operation.",L"Apps\\Support\\" WAYMARK_PE_ARCH L"\\WaymarkWindowsRecovery.exe",108},
#if defined(_M_ARM64)
 {L"WaySense",L"WaySense has no native ARM64 build.",nullptr,132}
#else
 {L"WaySense",L"Monitor live sensors available in Windows PE.",L"Apps\\Support\\X64\\WaymarkWaySense.exe",132}
#endif
};
#undef WAYMARK_PE_ARCH
static_assert(sizeof(tools)/sizeof(tools[0])==ToolCount);
#ifdef _M_ARM64
static constexpr bool accountRecoveryAvailable=false;
#else
static constexpr bool accountRecoveryAvailable=true;
#endif
static HWND heading,subtitle,groups[2],buttons[ToolCount],footer,notice;static std::wstring noticeText;static int noticeLevel=0;
// The status strip: disks the PE sees, offline Windows found on them, whether the network is up, and free space on the PE drive.
enum class NetworkState { Unknown, Offline, Connected };
static NetworkState readNetwork(decltype(&GetAdaptersAddresses) adapters=GetAdaptersAddresses){
 const ULONG flags=GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_SKIP_DNS_SERVER;
 ULONG size=16384;
 std::vector<BYTE> buffer(size);
 ULONG result=ERROR_BUFFER_OVERFLOW;
 for(int retry=0;retry<3&&result==ERROR_BUFFER_OVERFLOW;++retry){
  buffer.resize(size);
  result=adapters(AF_INET,flags,nullptr,reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()),&size);
 }
 if(result==ERROR_NO_DATA)return NetworkState::Offline;
 if(result!=NO_ERROR)return NetworkState::Unknown;
 for(auto adapter=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());adapter;adapter=adapter->Next){
  if(adapter->OperStatus!=IfOperStatusUp||adapter->IfType==IF_TYPE_SOFTWARE_LOOPBACK)continue;
  for(auto address=adapter->FirstUnicastAddress;address;address=address->Next){
   const auto& socket=address->Address;
   if(socket.lpSockaddr&&socket.iSockaddrLength>=sizeof(SOCKADDR_IN)&&socket.lpSockaddr->sa_family==AF_INET&&
      reinterpret_cast<const SOCKADDR_IN*>(socket.lpSockaddr)->sin_addr.s_addr!=0)return NetworkState::Connected;
  }
 }
 return NetworkState::Offline;
}
struct HubFacts {int disks=-1,windows=-1;NetworkState network=NetworkState::Unknown;ULONGLONG freeBytes=0;wchar_t drive=L'X';};static HubFacts facts;static HWND strip;
static void readFacts(){HubFacts f;f.disks=0;for(int n=0;n<32;++n){const auto path=L"\\\\.\\PhysicalDrive"+std::to_wstring(n);HANDLE h=CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(h!=INVALID_HANDLE_VALUE){++f.disks;CloseHandle(h);}}
 f.windows=int(hive_chooser::find(L"SYSTEM").size());
 f.network=readNetwork();
 wchar_t windowsDir[MAX_PATH]{};if(GetWindowsDirectoryW(windowsDir,MAX_PATH))f.drive=windowsDir[0];const wchar_t root[]={f.drive,L':',L'\\',0};ULARGE_INTEGER available{};if(GetDiskFreeSpaceExW(root,&available,nullptr,nullptr))f.freeBytes=available.QuadPart;
 facts=f;if(strip)InvalidateRect(strip,nullptr,FALSE);}
static void drawStrip(DRAWITEMSTRUCT* d){const RECT r=d->rcItem;HBRUSH back=CreateSolidBrush(ui::white);FillRect(d->hDC,&r,back);DeleteObject(back);
 wchar_t space[32]{};const double gb=double(facts.freeBytes)/1e9;swprintf_s(space,gb>=10?L"%.0f GB free":L"%.1f GB free",gb);
 const struct {std::wstring value,label;int tone;} cells[]={{facts.disks<0?L"-":std::to_wstring(facts.disks)+(facts.disks==1?L" disk":L" disks"),L"connected",facts.disks==0?2:-1},
  {facts.windows<=0?L"None":std::to_wstring(facts.windows),facts.windows==1?L"offline Windows found":L"offline Windows found",facts.windows==0?2:facts.windows>0?1:-1},
  {facts.network==NetworkState::Connected?L"Connected":facts.network==NetworkState::Offline?L"Offline":L"Unknown",L"network",facts.network==NetworkState::Connected?1:-1},{facts.freeBytes?std::wstring(space):L"-",std::wstring(L"on ")+facts.drive+(facts.drive==L'X'?L": (temporary)":L":"),-1}};
 const int cell=(r.right-r.left)/4;for(int i=0;i<4;++i){RECT c{r.left+i*cell,r.top,r.left+(i+1)*cell,r.bottom};if(i){RECT line{c.left,c.top+ui::d(6),c.left+1,c.bottom-ui::d(6)};HBRUSH rule=CreateSolidBrush(ui::hairline());FillRect(d->hDC,&line,rule);DeleteObject(rule);}
  c.left+=ui::d(18);c.right-=ui::d(10);ui::stat(d->hDC,c,cells[i].value,cells[i].label,cells[i].tone);}}
static int keyboardSelection=0;
static int scrollPosition=0,hubContent=0,hubView=0,hubGlide=0;static bool hubGliding=false;static home::Wheel wheel;static bool pe=false;
static std::wstring root(){wchar_t p[32768]{};DWORD n=GetModuleFileNameW(nullptr,p,32768);if(!n||n>=32768)return {};std::wstring s(p,n);return s.substr(0,s.find_last_of(L"\\/")+1);}
static bool inPE(){return pe_keyboard::isPE();}
static bool exists(const std::wstring& p){DWORD a=GetFileAttributesW(p.c_str());return a!=INVALID_FILE_ATTRIBUTES&&!(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));}
// Group heading in the Home style: accent glyph, ink text.
static void layoutHub(HWND w){RECT r{};GetClientRect(w,&r);int width=MulDiv(r.right,96,(int)ui::dpi),height=MulDiv(r.bottom,96,(int)ui::dpi);const auto g=layout::tiles(width,{3,4},!noticeText.empty(),76);
 hubContent=g.height;hubView=height;scrollPosition=std::max(0,std::min(scrollPosition,std::max(0,g.height-height)));SCROLLINFO s{sizeof(s),SIF_RANGE|SIF_PAGE|SIF_POS,0,g.height-1,(UINT)height,scrollPosition,0};SetScrollInfo(w,SB_VERT,&s,TRUE);
 ui::place(ui::brandControl,24,16-scrollPosition,40,40);ui::place(heading,80,12-scrollPosition,width-104,34);ui::place(subtitle,80,48-scrollPosition,width-104,23);ui::clearCards(w);if(!noticeText.empty())ui::place(notice,24,84-scrollPosition,width-48,44);{const int sy=84+(noticeText.empty()?0:60);ui::card(w,24,sy-scrollPosition,width-48,64);ui::place(strip,25,sy+8-scrollPosition,width-50,48);}
 for(size_t i=0;i<2;++i)ui::place(groups[i],28,g.labels[i]-scrollPosition,width-56,24);for(size_t i=0;i<ToolCount;++i)ui::place(buttons[i],g.tiles[i].x,g.tiles[i].y-scrollPosition,g.tiles[i].w,g.tiles[i].h);
 ui::place(footer,28,g.footer+6-scrollPosition,width-56,36);ui::laidOut(w);
}
// Wheel, scrollbar and focus move the page with ui::scrollPage (no relayout per step); layoutHub still places at y-scroll on size and DPI changes.
static void hubScrollTo(HWND w,int next){next=std::clamp(next,0,std::max(0,hubContent-hubView));if(next==scrollPosition)return;const int from=scrollPosition;scrollPosition=next;ui::scrollPage(w,from,next);SCROLLINFO s{sizeof(s),SIF_POS};s.nPos=next;SetScrollInfo(w,SB_VERT,&s,TRUE);}
static void hubStop(HWND w){KillTimer(w,21);hubGliding=false;}
static bool toolLaunched=false; // after the first tool opens, the Hub no longer pulls itself in front
static HWND lastFocus=nullptr; // the tile that had focus when the Hub was left, given back on return
// PhoenixPE starts PE Network Manager after the Hub, so it covers the Hub on every boot. Until a tool is opened, the Hub
// looks for that window for five minutes (boot is slow on some machines). Once it shows, the Hub comes in front and stays
// there for the next few checks (the manager can raise itself again while it starts), then stops. The z-order toggle
// works without the foreground right, which Windows can refuse; the foreground switch then moves the keyboard focus too.
static bool networkManagerAbove(HWND w,HWND& manager){manager=nullptr;EnumWindows([](HWND h,LPARAM out)->BOOL{wchar_t title[64]{};if(IsWindowVisible(h)&&GetWindowTextW(h,title,64)&&!wcsncmp(title,L"PE Network Manager",18)){*reinterpret_cast<HWND*>(out)=h;return FALSE;}return TRUE;},LPARAM(&manager));
 if(!manager)return false;for(HWND h=GetWindow(w,GW_HWNDPREV);h;h=GetWindow(h,GW_HWNDPREV))if(h==manager)return true;return GetForegroundWindow()==manager;}
static void frontAfterNetworkManager(HWND w){static int checks=0,after=-1;HWND manager=nullptr;
 if(toolLaunched||++checks>=150||after>=3){KillTimer(w,22);return;}
 const bool above=networkManagerAbove(w,manager);if(manager&&after<0)after=0;if(after>=0)++after;if(!above)return;
 SetWindowPos(w,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);SetWindowPos(w,HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE);
 HWND top=GetForegroundWindow();const DWORD theirs=top?GetWindowThreadProcessId(top,nullptr):0,ours=GetCurrentThreadId();const bool attach=theirs&&theirs!=ours&&AttachThreadInput(theirs,ours,TRUE);SetForegroundWindow(w);if(attach)AttachThreadInput(theirs,ours,FALSE);
 if(GetForegroundWindow()!=w)SwitchToThisWindow(w,TRUE);} // WinPE refused the request (seen in the VM): switch the way Alt+Tab does
static void launch(HWND w,int i,const wchar_t* args=nullptr){
 if(!pe||i<0||i>=ToolCount||!tools[i].path)return;
 const auto path=root()+tools[i].path;
 std::wstring parameters=args?args:L"";
 if(i==CrashTool&&!args)for(const auto& found:hive_chooser::find(L"SYSTEM")){
  const auto dumps=found.windows+L"\\Minidump";const DWORD a=GetFileAttributesW(dumps.c_str());
  if(a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_DIRECTORY)){parameters=L"--windows \""+found.windows+L"\"";break;}
 }
 const auto error=checked_tools::start(checked_tools::root(),path,parameters.c_str());
 if(!error){toolLaunched=true;return;}
 const std::wstring name=tools[i].name,instruction=L"Could not open "+name+L".";
 const auto message=error==ERROR_INVALID_IMAGE_HASH?checked_tools::blocked(name):
    L"Windows error "+std::to_wstring(error)+L". Check that the complete Waymark PE payload is present.";
 ui::notify(w,L"Recovery Hub",instruction.c_str(),message.c_str(),TD_ERROR_ICON);
}
static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){if(LRESULT painted=0;ui::paintSurface(w,m,painted))return painted;switch(m){
 case WM_CREATE:{ui::init(w);ui::surface(w);pe=inPE();if(pe)SetTimer(w,22,2000,nullptr);heading=ui::text(w,L"Recovery Hub",1,ui::title);subtitle=ui::text(w,L"Recovery tools for offline Windows.",2);ui::secondary(subtitle);SetPropW(heading,L"WaymarkCanvas",(HANDLE)1);SetPropW(subtitle,L"WaymarkCanvas",(HANDLE)1);groups[0]=ui::text(w,L"Browse and inspect",10,ui::section,SS_OWNERDRAW);groups[1]=ui::text(w,L"Restore access and recover",11,ui::section,SS_OWNERDRAW);int missing=0;for(int i=0;i<ToolCount;++i){buttons[i]=ui::button(w,tools[i].name,100+i);ui::tile(buttons[i],ui::icon(tools[i].icon,40),tools[i].description);const bool supported=tools[i].path!=nullptr;const bool present=supported&&exists(root()+tools[i].path);missing+=supported&&!present;ui::tileState(buttons[i],!supported?L"Unavailable on ARM64":!present?L"Files missing":pe?L"Ready":L"Opens in PE",supported&&!present?2:present&&pe?1:0);EnableWindow(buttons[i],present&&pe);}
 noticeText=!pe?L"Preview outside Windows PE. The tools open only inside Waymark PE.":missing?std::to_wstring(missing)+(missing==1?L" tool is":L" tools are")+L" missing files. Copy the complete Waymark PE payload.":L"";noticeLevel=pe?2:0;notice=CreateWindowW(L"STATIC",noticeText.c_str(),WS_CHILD|(noticeText.empty()?0:WS_VISIBLE)|SS_OWNERDRAW,0,0,1,1,w,(HMENU)4,nullptr,nullptr);footer=ui::text(w,L"Save recovered files and reports to another drive. X: is temporary.",3,ui::captionFont);ui::secondary(footer);strip=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW|SS_NOTIFY,0,0,1,1,w,(HMENU)12,nullptr,nullptr);readFacts();
 if(pe)if(HMENU menu=CreateMenu();menu&&(!AppendMenuW(menu,MF_STRING,200,L"Keyboard layout...")||
   !AppendMenuW(menu,MF_STRING|(IsWindowEnabled(buttons[RecoveryTool])?0:MF_GRAYED),201,L"Offline Registry Viewer...")||
   (accountRecoveryAvailable&&!AppendMenuW(menu,MF_STRING|(IsWindowEnabled(buttons[RecoveryTool])?0:MF_GRAYED),202,L"Offline Account Recovery..."))||
   !AppendMenuW(menu,MF_STRING|(IsWindowEnabled(buttons[DiskTool])?0:MF_GRAYED),203,L"Drive Health...")||
   !SetMenu(w,menu)))DestroyMenu(menu);
 return 0;}
 case WM_SIZE:layoutHub(w);return 0;
 case WM_DPICHANGED:{auto r=reinterpret_cast<RECT*>(b);ui::init(w,HIWORD(a));SendMessageW(heading,WM_SETFONT,(WPARAM)ui::title,TRUE);SendMessageW(subtitle,WM_SETFONT,(WPARAM)ui::body,TRUE);SendMessageW(footer,WM_SETFONT,(WPARAM)ui::captionFont,TRUE);for(auto c:groups)SendMessageW(c,WM_SETFONT,(WPARAM)ui::section,TRUE);
  for(int i=0;i<ToolCount;++i){SendMessageW(buttons[i],WM_SETFONT,(WPARAM)ui::body,TRUE);SetPropW(buttons[i],L"WaymarkTileIcon",ui::icon(tools[i].icon,40));}SetWindowPos(w,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);layoutHub(w);return 0;}
 case WM_GETMINMAXINFO:((MINMAXINFO*)b)->ptMinTrackSize={ui::d(680),ui::d(440)};return 0;
 case WM_VSCROLL:{SCROLLINFO s{sizeof(s),SIF_ALL};GetScrollInfo(w,SB_VERT,&s);int next=scrollPosition;switch(LOWORD(a)){case SB_LINEUP:next-=28;break;case SB_LINEDOWN:next+=28;break;case SB_PAGEUP:next-=(int)s.nPage;break;case SB_PAGEDOWN:next+=(int)s.nPage;break;case SB_THUMBTRACK:next=s.nTrackPos;break;}hubStop(w);hubScrollTo(w,next);return 0;}
 case WM_MOUSEWHEEL:{UINT lines=3;SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);RECT r{};GetClientRect(w,&r);hubGlide=std::clamp((hubGliding?hubGlide:scrollPosition)-wheel.distance(GET_WHEEL_DELTA_WPARAM(a),lines,MulDiv(r.bottom,96,int(ui::dpi))),0,std::max(0,hubContent-hubView));if(GET_WHEEL_DELTA_WPARAM(a)%WHEEL_DELTA==0&&ui::glideOn()){hubGliding=true;SetTimer(w,21,15,nullptr);}else hubScrollTo(w,hubGlide);}return 0;
 case WM_ACTIVATE:if(LOWORD(a)==WA_INACTIVE){HWND f=GetFocus();if(f&&IsChild(w,f))lastFocus=f;}else{readFacts();if(lastFocus&&IsWindow(lastFocus)){SetFocus(lastFocus);return 0;}}break; // back from a tool: the strip reads again
 case WM_TIMER:if(a==22){frontAfterNetworkManager(w);return 0;}if(a==21){const int before=scrollPosition;hubScrollTo(w,ui::glideStep(scrollPosition,hubGlide));if(scrollPosition==hubGlide||scrollPosition==before)hubStop(w);return 0;}break;
 case WM_COMMAND:if(LOWORD(a)==12&&HIWORD(a)==STN_CLICKED){POINT at{};GetCursorPos(&at);ScreenToClient(strip,&at);RECT r{};GetClientRect(strip,&r);const int cell=r.right>0?std::clamp(int(at.x*4/r.right),0,3):0;static const int targets[]={DiskTool,RecoveryTool,NetworkTool,FilesTool};launch(w,targets[cell]);return 0;}
 if(LOWORD(a)==200){pe_keyboard::show(w,keyboardSelection,pe,pe_keyboard::apply,&keyboardSelection);return 0;}if(LOWORD(a)==201){launch(w,RecoveryTool,L"--registry-viewer");return 0;}if(accountRecoveryAvailable&&LOWORD(a)==202){launch(w,RecoveryTool,L"--account-recovery");return 0;}if(LOWORD(a)==203){launch(w,DiskTool,L"--drive-health");return 0;}if(LOWORD(a)>=100&&LOWORD(a)<100+ToolCount){if(HIWORD(a)==BN_CLICKED)launch(w,LOWORD(a)-100);if(HIWORD(a)==BN_SETFOCUS){RECT c{},r{};GetWindowRect((HWND)b,&c);GetClientRect(w,&r);MapWindowPoints(nullptr,w,(POINT*)&c,2);int next=scrollPosition;if(c.top<0)next+=MulDiv(c.top-8,96,(int)ui::dpi);else if(c.bottom>r.bottom)next+=MulDiv(c.bottom-r.bottom+12,96,(int)ui::dpi);hubStop(w);hubScrollTo(w,next);}return 0;}break;
 case WM_CTLCOLORSTATIC:return ui::color((HDC)a,(HWND)b);
 case WM_DEVICECHANGE:readFacts();break; // a disk connected or removed
 case WM_DRAWITEM:if(auto p=reinterpret_cast<DRAWITEMSTRUCT*>(b);p->CtlID==12){ui::buffered(p,drawStrip);return TRUE;}else if(p->CtlID==10||p->CtlID==11){ui::drawGroup(p,p->CtlID==10?0xE9D9:0xE90F);return TRUE;}else if(p->CtlID==4){ui::buffered(p,[](DRAWITEMSTRUCT*d){ui::banner(d->hDC,d->rcItem,noticeLevel,noticeText,ui::ground);});return TRUE;}if(ui::drawButton(b))return TRUE;break;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(a,b))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:ui::changeDpi(w,MAKELONG(ui::dpi,ui::dpi),0);for(int i=0;i<ToolCount;++i)SetPropW(buttons[i],L"WaymarkTileIcon",ui::icon(tools[i].icon,40));layoutHub(w);return 0;
 case WM_DESTROY:ui::cleanup();PostQuitMessage(0);return 0;
 }return DefWindowProcW(w,m,a,b);}
// Windows PE starts the hub as SYSTEM with no LOCALAPPDATA variable, so %LOCALAPPDATA%\Waymark (hive copies, reports,
// settings) was unavailable to every tool. The hub sets it once; the tools it starts inherit it.
static void localAppData(){
 if(GetEnvironmentVariableW(L"LOCALAPPDATA",nullptr,0))return;
 PWSTR path=nullptr;
 if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_CREATE,nullptr,&path)))SetEnvironmentVariableW(L"LOCALAPPDATA",path);
 CoTaskMemFree(path);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){int n{};auto args=CommandLineToArgvW(GetCommandLineW(),&n);if(args&&n==3&&!wcscmp(args[1],L"--self-test")){FILE* f{};if(_wfopen_s(&f,args[2],L"wb")){LocalFree(args);return 2;}int failures=0,checked=0;for(auto& t:tools){if(!t.path){fprintf(f,"SKIP %ls (no native payload)\n",t.name);continue;}++checked;bool ok=exists(root()+t.path);if(!ok)++failures;fprintf(f,"%s %ls\n",ok?"PASS":"FAIL",t.name);}fprintf(f,"%d payload routes, %d failures; no tools launched.\n",checked,failures);fclose(f);LocalFree(args);return failures?1:0;}if(args)LocalFree(args);localAppData();SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",nullptr);SetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",nullptr);ui::awareness();INITCOMMONCONTROLSEX c{sizeof(c),ICC_STANDARD_CLASSES};InitCommonControlsEx(&c);WNDCLASSW wc{};wc.hInstance=instance;wc.lpszClassName=L"WaymarkPEHub";wc.lpfnWndProc=proc;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);HWND w=CreateWindowExW(WS_EX_COMPOSITED,wc.lpszClassName,L"Waymark - Recovery Hub",WS_OVERLAPPEDWINDOW|WS_VSCROLL|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,900,720,nullptr,nullptr,instance,nullptr);if(!w)return 1;ui::initialSize(w,1040,720);ShowWindow(w,show);MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){if(!IsDialogMessageW(w,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}}return(int)msg.wParam;}

