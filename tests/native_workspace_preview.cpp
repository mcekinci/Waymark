// Interactive visual fixture: all IO stays inert; no profile, clipboard or file access.
#define WAYMARK_JOB_TEST
#include "../src/waymark_job.cpp"
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show){
 job::preferenceHooks.load=[](app_preferences::Snapshot& out){out={};return DWORD(ERROR_SUCCESS);};
 ui::awareness();INITCOMMONCONTROLSEX c{sizeof(c),ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&c);
 WNDCLASSW wc{};wc.hInstance=instance;wc.lpfnWndProc=job::proc;wc.lpszClassName=L"Waymark.InertWorkspacePreview";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);
 HWND window=CreateWindowW(wc.lpszClassName,L"Waymark - Visual fixture",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN|WS_VSCROLL,80,80,1000,780,nullptr,nullptr,instance,nullptr);if(!window)return 1;
 job::setPage(job::LogPage);ShowWindow(window,show);
 MSG m{};while(GetMessageW(&m,nullptr,0,0)>0){if(!IsDialogMessageW(window,&m)){TranslateMessage(&m);DispatchMessageW(&m);}}
 return int(m.wParam);
}
