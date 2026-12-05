// Inert interactive preview: no production Main, preference IO, collectors or clipboard.
#define wWinMain UnusedHomeMain
#include "../src/waymark_home.cpp"
#undef wWinMain
static DWORD previewPreferences(app_preferences::Snapshot& out){out.config.desktopFields=app_preferences::allDesktopFields;return 0;}
int WINAPI wWinMain(HINSTANCE image,HINSTANCE,PWSTR,int show){
 preview=true;loadWorkspacePrefs=previewPreferences;desktopHooks.collect=[](std::uint32_t mask,const desktop_info::Cancel&){desktop_info::Snapshot s;s.platform={desktop_info::Context::Windows,0};const wchar_t* values[]={L"Windows 11 Pro / build 26100 / x64",L"None reported",L"Normal",L"146 observed in snapshot",L"WAYMARK-DEMO",L"WORKGROUP",L"DEMO\\Technician",L"Ethernet: 192.0.2.10 (synthetic)",L"Direct connection (synthetic)",L"Demo processor / 8 logical processors",L"16.00 GB / 7.20 GB available",L"System volume: 476 GB / 240 GB available",L"Demo workstation / serial: FIXTURE-ONLY"};unsigned i=0;for(auto f:desktop_info::fieldOrder){if(mask&static_cast<std::uint32_t>(f))s.facts.push_back(desktop_info::fact(f,desktop_info::Status::Available,values[i]));++i;}return s;};
 ui::awareness();INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&cc);WNDCLASSW cls{};cls.hInstance=image;cls.lpszClassName=L"Waymark.DesktopMigrationPreview";cls.lpfnWndProc=proc;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);
 HMENU menu=CreateMenu(),tools=CreatePopupMenu();AppendMenuW(tools,MF_STRING,DesktopCommand,L"Desktop Information");AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(tools),L"Tools");
 HWND window=CreateWindowW(cls.lpszClassName,L"Waymark — Desktop migration preview (synthetic data)",WS_OVERLAPPEDWINDOW|WS_VSCROLL|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1100,820,nullptr,menu,image,nullptr);if(!window)return 1;ShowWindow(window,show);
 MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){if(!(desktopPanel&&desktopPanel->translate(&msg))&&!IsDialogMessageW(window,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}}return 0;
}
