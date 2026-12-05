#define wWinMain UnusedHomeMain
#include "../src/waymark_home.cpp"
#undef wWinMain
#include <cassert>
#include <condition_variable>
#include <mutex>
#include <iostream>
static app_preferences::Config config;
static DWORD readError=0;
static unsigned reads=0,calls=0;
static DWORD fakePreferences(app_preferences::Snapshot& out){++reads;if(readError)return readError;out.config=config;return 0;}
static desktop_info::Snapshot fakeFacts(std::uint32_t mask,const desktop_info::Cancel&){++calls;desktop_info::Snapshot s;s.platform={desktop_info::Context::Windows,0};for(auto f:desktop_info::fieldOrder)if(mask&static_cast<std::uint32_t>(f))s.facts.push_back(desktop_info::fact(f,desktop_info::Status::Available,L"Fixture fact"));return s;}
struct ThrowCopy {std::shared_ptr<bool> fail;explicit ThrowCopy(std::shared_ptr<bool> p):fail(std::move(p)){}ThrowCopy(const ThrowCopy& other):fail(other.fail){if(*fail)throw 42;}desktop_info::Snapshot operator()(std::uint32_t mask,const desktop_info::Cancel& cancel)const{return fakeFacts(mask,cancel);}};
static void drain(){for(unsigned i=0;desktopPanel&&desktopPanel->controller().busy()&&i<3000;++i){desktopPanel->poll();Sleep(1);}assert(!desktopPanel||!desktopPanel->controller().busy());}
int main(){
 ui::awareness();INITCOMMONCONTROLSEX c{sizeof(c),ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&c);
 WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=proc;wc.lpszClassName=L"Waymark.HomeDesktopFixture";RegisterClassW(&wc);
 preview=true;HWND window=CreateWindowW(wc.lpszClassName,L"Waymark",WS_OVERLAPPEDWINDOW,0,0,1000,800,nullptr,nullptr,wc.hInstance,nullptr);assert(window&&reads==0&&!desktopPanel);
 preview=false;loadWorkspacePrefs=fakePreferences;desktopHooks.collect=fakeFacts;
 loadWorkspacePrefs=[](app_preferences::Snapshot&)->DWORD{throw 42;};bool escaped=false;try{initializeDesktop(window);}catch(...){escaped=true;}assert(!escaped&&desktopStartupAttempted&&!desktopPanel);desktopStartupAttempted=false;loadWorkspacePrefs=fakePreferences;
 auto throwCopy=std::make_shared<bool>(false);desktopHooks.collect=ThrowCopy(throwCopy);*throwCopy=true;try{toggleDesktop(window);}catch(...){escaped=true;}assert(!escaped&&!desktopPanel&&noticeText.find(L"Desktop Information")!=std::wstring::npos);desktopHooks.collect=fakeFacts;
 config.desktopOnStartup=true;readError=ERROR_ACCESS_DENIED;initializeDesktop(window);assert(desktopStartupAttempted&&!desktopPanel&&calls==0);
 readError=0;initializeDesktop(window);refreshWorkspacePreferences(window);assert(!desktopPanel&&calls==0); // a failed initial attempt is never a later automatic popup
 toggleDesktop(window);drain();assert(desktopPanel&&desktopPanel->controller().visible()&&calls==1&&desktopPanel->lastShowCommand()==SW_SHOW);
 toggleDesktop(window);assert(!desktopPanel->controller().visible());
 config.desktopFields=app_preferences::Workgroup|app_preferences::ServicePack;toggleDesktop(window);drain();assert(desktopPanel->controller().mask()==config.desktopFields&&desktopPanel->controller().rows().size()==2);
 config.desktopFields=0;config.desktopOnStartup=false;refreshWorkspacePreferences(window);assert(desktopPanel->controller().mask()==0&&desktopPanel->controller().rows().empty());
 toggleDesktop(window);desktopStartupAttempted=false;config.desktopFields=15;config.desktopOnStartup=true;initializeDesktop(window);drain();assert(desktopPanel->lastShowCommand()==SW_SHOWNOACTIVATE);
 std::mutex mutex;std::condition_variable cv;bool entered=false,released=false;desktopPanel->beginShutdown();drain();desktopPanel.reset();desktopHooks.collect=[&](std::uint32_t mask,const desktop_info::Cancel& cancel){std::unique_lock<std::mutex> lock(mutex);entered=true;cv.notify_all();cv.wait(lock,[&]{return released;});auto s=fakeFacts(mask,cancel);s.canceled=cancel();return s;};
 toggleDesktop(window);{std::unique_lock<std::mutex> lock(mutex);assert(cv.wait_for(lock,std::chrono::seconds(3),[&]{return entered;}));}
 armDesktopClose=[](HWND)->UINT_PTR{return 0;};const auto begin=GetTickCount64();SendMessageW(window,WM_CLOSE,0,0);assert(GetTickCount64()-begin<500&&IsWindow(window)&&homeClosing&&desktopPanel&&IsWindowEnabled(window));assert(noticeText.find(L"Close Waymark again")!=std::wstring::npos);
 {std::lock_guard<std::mutex> lock(mutex);released=true;cv.notify_all();}
 for(unsigned i=0;IsWindow(window)&&i<3000;++i){SendMessageW(window,WM_TIMER,DesktopCloseTimer,0);Sleep(1);}assert(!IsWindow(window)&&!desktopPanel);
 loadWorkspacePrefs=nullptr;std::cout<<"PASS Home Desktop startup once/manual retry, live field refresh, noactivation and pending close; all facts/preferences inert\n";
}
