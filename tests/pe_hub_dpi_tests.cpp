// The PE hub follows a monitor DPI change: new fonts on its tiles and the window takes the suggested rect.
#include "../src/pe_hub.cpp"
#include <iostream>
static TASKDIALOGCONFIG seen{};static int shown=0;static std::wstring seenContent;
static HRESULT WINAPI probe(const TASKDIALOGCONFIG*c,int*pressed,int*,BOOL*){seen=*c;seenContent=c->pszContent?c->pszContent:L"";++shown;*pressed=IDOK;return S_OK;}
int main(){static_assert(sizeof(tools)/sizeof(tools[0])==7);
 {wchar_t before[MAX_PATH]{},after[MAX_PATH]{};GetEnvironmentVariableW(L"LOCALAPPDATA",before,MAX_PATH);SetEnvironmentVariableW(L"LOCALAPPDATA",nullptr);localAppData();
  GetEnvironmentVariableW(L"LOCALAPPDATA",after,MAX_PATH);SetEnvironmentVariableW(L"LOCALAPPDATA",before);
  if(!*after||_wcsicmp(before,after)){std::cerr<<"FAIL the hub sets LOCALAPPDATA when Windows PE leaves it unset\n";return 1;}}
 const auto routed=[](int at,const wchar_t* part){return !tools[at].path||wcsstr(tools[at].path,part)!=nullptr;}; // the strip and the menu open by index
 if(!routed(FilesTool,L"WaymarkFileManager")||!routed(CrashTool,L"WaymarkWayBSOD")||!routed(HardwareTool,L"Apps\\Legacy\\X64\\WaymarkWdiag.exe")||!routed(NetworkTool,L"NetworkRescue")||!routed(DiskTool,L"DiskImageClone")||!routed(RecoveryTool,L"WindowsRecovery")||!routed(SensorsTool,L"WaymarkWaySense.exe")){std::cerr<<"FAIL hub routes\n";return 1;}for(const auto& tool:tools)if(!wcscmp(tool.name,L"Data Recovery")||!wcscmp(tool.name,L"Partition Recovery"))return 1;
 ui::awareness();WNDCLASSW c{};c.lpfnWndProc=proc;c.hInstance=GetModuleHandleW(nullptr);c.lpszClassName=L"WaymarkHubDpiFixture";if(!RegisterClassW(&c))return 1;
 HWND w=CreateWindowW(c.lpszClassName,L"Fixture",WS_OVERLAPPEDWINDOW|WS_VSCROLL,0,0,900,700,nullptr,nullptr,c.hInstance,nullptr);if(!w)return 1;
 RECT target{10,10,10+1350,10+1050};SendMessageW(w,WM_DPICHANGED,MAKEWPARAM(144,144),reinterpret_cast<LPARAM>(&target));RECT now{};GetWindowRect(w,&now);
 SetWindowPos(w,nullptr,0,0,600,260,SWP_NOZORDER|SWP_NOMOVE);scrollPosition=0;layoutHub(w);for(int i=0;i<4;++i)SendMessageW(w,WM_MOUSEWHEEL,MAKEWPARAM(0,WORD(short(-30))),0);const bool scrolled=scrollPosition>0;if(!scrolled)std::cerr<<"FAIL touchpad-sized wheel steps scroll the PE hub\n";
 wchar_t head[64]{};GetWindowTextW(heading,head,64);const bool named=!wcscmp(head,L"Recovery Hub");if(!named)std::cerr<<"FAIL header is Recovery Hub\n";
 HIGHCONTRASTW hc{sizeof(hc)};SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0);const bool system=(hc.dwFlags&HCF_HIGHCONTRASTON)!=0;ui::highContrast=!system;SendMessageW(w,WM_THEMECHANGED,0,0);const bool reread=ui::highContrast==system;if(!reread)std::cerr<<"FAIL a theme or High Contrast change is re-read while the hub is open\n";
 ui::taskDialog=probe;pe=true;launch(w,0);pe=false;ui::taskDialog=TaskDialogIndirect;
 const bool dialog=shown==1&&seen.pszMainIcon==TD_ERROR_ICON&&seen.dwCommonButtons==TDCBF_OK_BUTTON&&!wcscmp(seen.pszWindowTitle,L"Recovery Hub")&&seenContent==checked_tools::blocked(tools[FilesTool].name);if(!dialog)std::cerr<<"FAIL a launch error is a TaskDialog titled Recovery Hub\n";
 const bool ok=dialog&&named&&reread&&scrolled&&ui::dpi==144&&reinterpret_cast<HFONT>(SendMessageW(buttons[0],WM_GETFONT,0,0))==ui::body&&now.right-now.left==1350&&now.bottom-now.top==1050;DestroyWindow(w);
 if(!ok){std::cerr<<"FAIL hub DPI change\n";return 1;}std::cout<<"PASS hub follows a DPI change: tile fonts and window rect\n";return 0;}
