#define wWinMain UnusedHomeMain
#include "../src/waymark_home.cpp"
#undef wWinMain
#include <cassert>
#include <iostream>
static DWORD result=ERROR_SUCCESS;static bool large=false;static int reads=0;
static DWORD loadFixture(app_preferences::Snapshot& out){++reads;if(result)return result;out.config.largeWorkspaceIcons=large;return ERROR_SUCCESS;}
int main(){
 ui::awareness();INITCOMMONCONTROLSEX c{sizeof(c),ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&c);
 WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=proc;wc.lpszClassName=L"Waymark.HomePreferenceFixture";RegisterClassW(&wc);
 preview=true;HWND window=CreateWindowW(wc.lpszClassName,L"Waymark",WS_OVERLAPPEDWINDOW,0,0,1000,800,nullptr,nullptr,wc.hInstance,nullptr);assert(window&&reads==0);
 loadWorkspacePrefs=loadFixture;
 refreshWorkspacePreferences(window);assert(reads==1&&!homeLargeIcons&&!GetPropW(buttons[0],L"WaymarkLargeTileIcons"));
 large=true;SendMessageW(window,WM_ACTIVATE,WA_ACTIVE,0);for(HWND b:buttons)assert(GetPropW(b,L"WaymarkLargeTileIcons"));
 auto icon=GetPropW(buttons[0],L"WaymarkTileIcon");
 result=ERROR_ACCESS_DENIED;refreshWorkspacePreferences(window);assert(homeLargeIcons&&GetPropW(buttons[0],L"WaymarkTileIcon")==icon&&noticeText.find(L"preferences")!=std::wstring::npos);
 noticeText=L"A different launch error";refreshWorkspacePreferences(window);assert(noticeText==L"A different launch error");
 result=ERROR_SUCCESS;large=false;refreshWorkspacePreferences(window);for(HWND b:buttons)assert(!GetPropW(b,L"WaymarkLargeTileIcons"));
 // Catalog activation must preserve its error channel and must not consume a warning it immediately erases.
 result=ERROR_SUCCESS;noticeText.clear();showCatalog(window,true);
 result=ERROR_ACCESS_DENIED;SendMessageW(window,WM_ACTIVATE,WA_ACTIVE,0);
 wchar_t status[1024]{};GetWindowTextW(catalog::status,status,1024);assert(std::wstring(status)==workspacePreferenceWarning);
 SendMessageW(window,WM_ACTIVATE,WA_ACTIVE,0);GetWindowTextW(catalog::status,status,1024);assert(std::wstring(status)==workspacePreferenceWarning);
 SetWindowTextW(catalog::status,L"A different launch error");workspacePrefsError=0;
 SendMessageW(window,WM_ACTIVATE,WA_ACTIVE,0);GetWindowTextW(catalog::status,status,1024);assert(std::wstring(status)==L"A different launch error"&&workspacePrefsError==0);
 SetWindowTextW(catalog::status,catalog::countStatus.c_str());SendMessageW(window,WM_ACTIVATE,WA_ACTIVE,0);GetWindowTextW(catalog::status,status,1024);assert(std::wstring(status)==workspacePreferenceWarning);
 result=ERROR_SUCCESS;SendMessageW(window,WM_ACTIVATE,WA_ACTIVE,0);GetWindowTextW(catalog::status,status,1024);assert(std::wstring(status)==catalog::countStatus);
 // A Home warning recovered while the catalog is open must not reappear on returning Home.
 showCatalog(window,false);result=ERROR_ACCESS_DENIED;refreshWorkspacePreferences(window);assert(noticeText==workspacePreferenceWarning);
 showCatalog(window,true);result=ERROR_SUCCESS;refreshWorkspacePreferences(window);assert(noticeText.empty());
 showCatalog(window,false);assert(noticeText.empty());
 assert(!isPEEnvironment); // Production Main is the only place enabling the real environment probe.
 loadWorkspacePrefs=nullptr;DestroyWindow(window);
 std::cout<<"PASS Home preference refresh, visible large-icon state, read failure retention and scoped warning; no real registry access\n";
}
