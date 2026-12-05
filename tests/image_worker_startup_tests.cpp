#include "imaging_ui_inert.hpp"
#define IMAGE_UI_START_TEST
#include "../src/disk_image_clone.cpp"
#include <cstdio>
int main(){const auto fixtureRoot=image_ui_inert::prepare();namingFolder=(fixtureRoot/L"Images").wstring();catalogue::testFile()=(fixtureRoot/L"catalogue.bin").wstring();readHardware=+[]{return std::vector<physical::Disk>{};};keepAwake=image_ui_inert::noAwake;bool ok=TestImageWorkerStartup()&&TestImageWorkerNotification();INITCOMMONCONTROLSEX common{sizeof(common),ICC_PROGRESS_CLASS};InitCommonControlsEx(&common);WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=window;cls.lpszClassName=L"WaymarkImageDpiFixture";RegisterClassW(&cls);auto host=CreateWindowW(cls.lpszClassName,L"Fixture",WS_OVERLAPPEDWINDOW,0,0,880,690,nullptr,nullptr,cls.hInstance,nullptr);ok=ok&&host;
 job=std::make_unique<Job>();for(UINT scale:{96,144,192,96}){RECT bounds{0,0,MulDiv(880,scale,96),MulDiv(690,scale,96)};SendMessageW(host,WM_DPICHANGED,MAKELONG(scale,scale),(LPARAM)&bounds);LOGFONTW font{};GetObjectW(ui::body,sizeof(font),&font);ok=ok&&ui::dpi==scale&&font.lfHeight==-MulDiv(14,scale,96)&&job!=nullptr;}job.reset();if(host)DestroyWindow(host);
 std::puts(ok?"PASS: thread-start rollback, failed notification fallback and active-job DPI lifecycle":"FAIL: image worker lifecycle");return ok?0:1;}

