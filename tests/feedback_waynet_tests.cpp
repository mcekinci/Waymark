#define NETWORK_RESCUE_PREVIEW
#include "../src/network_rescue.cpp"
#include <cassert>
static HRESULT WINAPI cancelShared(const TASKDIALOGCONFIG* config,int* button,int*,BOOL*){
 assert(config->nDefaultButton==IDNO&&config->dwCommonButtons==(TDCBF_YES_BUTTON|TDCBF_NO_BUTTON));
 *button=IDCANCEL;return S_OK;
}
int main(){
 inventory.pack={{{},network_catalog::PackState::Verified,network_catalog::sharedRoot()/L"x64"/L"test",false},
                 {{},network_catalog::PackState::Verified,{},true}};
 SYSTEMTIME checkDate{2026,12,0,13};assert(SystemTimeToFileTime(&checkDate,&inventory.checkedAt));
 const auto summary=packSummary(true);
 assert(packSummary(false)==L"Pack 2 of 2 verified"&&summary.find(L"verified")==std::wstring::npos);
 assert(summary.find(L"Shared")!=std::wstring::npos&&summary.find(L"Toolkit")!=std::wstring::npos&&summary.find(L"Checked 2026-12-13")!=std::wstring::npos);
 inventory={};
 using network_catalog::Where;
 PackPlace a{2001,Where::Usb,L"USB",L"",LR"(C:\usb)",{246920470,1283487916},204050000000};
 PackPlace b{2003,Where::Shared,L"Shared",L"",LR"(C:\shared)",a.space,a.free};
 auto text=placeText({a,b});
 assert(text.heading==L"Download 246.9 MB · Allow 1.28 GB for download and extraction\nC: has 204.05 GB available"&&text.preferred==2001);
 b.path=LR"(D:\shared)";b.space.download=0;b.free=UINT64_MAX;a.free=1;
 text=placeText({a,b});assert(text.heading.empty()&&text.preferred==IDCANCEL&&text.labels[1].find(L"Free space unknown")!=std::wstring::npos&&!a.fits());
 a.readOnly=true;b.free=2000000000;assert(!a.fits()&&placeText({a,b}).preferred==IDCANCEL);
 ui::awareness();INITCOMMONCONTROLSEX ic{sizeof(ic),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES};InitCommonControlsEx(&ic);
 const auto previousDialog=ui::taskDialog;ui::taskDialog=cancelShared;
 assert(!confirmShared(nullptr,b.path,1)&&!confirmShared(nullptr,b.path,0,true));
 ui::taskDialog=previousDialog;
 WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=wnd;wc.lpszClassName=L"NetFixture";assert(RegisterClassW(&wc));
 HWND w=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW,0,0,900,700,nullptr,nullptr,wc.hInstance,nullptr);assert(w);
 const auto visible=[](HWND h){return (GetWindowLongW(h,GWL_STYLE)&WS_VISIBLE)!=0;};
 const auto caption=[](HWND h){wchar_t b[512]{};GetWindowTextW(h,b,512);return std::wstring(b);};
 SendMessageW(w,WM_COMMAND,100,0);assert(rows.size()==1);
 for(bool on:{true,false,true}){
  SendMessageW(virtualButton,BM_SETCHECK,on?BST_CHECKED:BST_UNCHECKED,0);SendMessageW(w,WM_COMMAND,105,0);
  assert(rows.size()==(on?2u:1u)&&caption(virtualButton)==L"Virtual adapters (1)"&&visible(virtualButton));
 }
 openPack(w,true);assert(!visible(virtualButton));openPack(w,false);assert(visible(virtualButton)&&rows.size()==2);
 onlyProblems=true;renderRows();assert(rows.empty()&&caption(virtualButton)==L"Virtual adapters (1)");
 inventory.devices.back().problem=CM_PROB_FAILED_INSTALL;showVirtual=false;renderRows();assert(rows.size()==1&&caption(virtualButton)==L"Virtual adapters (0)");
 inventory.devices.pop_back();onlyProblems=false;renderRows();assert(caption(virtualButton)==L"Virtual adapters (0)");
 for(bool updating:{false,true}){
  scanning=showDownload=true;checkingUpdates=updating;working(true,L"Checking");assert(!visible(progressCard)&&visible(catalogProgress));
  openPack(w,true);SendMessageW(w,WM_COMMAND,114,0);assert(visible(progressCard)==!updating&&!visible(catalogProgress));
  openPack(w,false);scanning=false;working(false);assert(!visible(progressCard));
 }
 showDownload=true;networkLayout(w);SendMessageW(w,WM_COMMAND,114,0);assert(!visible(progressCard)&&!visible(catalogProgress));
 const auto inventoryText=caption(noticeLabel);
 catalogRun=std::make_unique<CatalogRun>();catalogRun->choosePlace=true;catalogRun->cancel=true;catalogRun->done=true;
 pollCatalog(w);assert(!inventoryText.empty()&&caption(noticeLabel)==inventoryText);
 for(bool cancelled:{false,true}){
  showDownload=true;catalogRun=std::make_unique<CatalogRun>();catalogRun->cancel=cancelled;
  catalogRun->error="download failed";catalogRun->done=true;pollCatalog(w);
  SendMessageW(w,WM_COMMAND,114,0);
  assert(!scanning&&!visible(progressCard)&&caption(noticeLabel).find(cancelled?L"cancelled":L"stopped")!=std::wstring::npos);
 }
 inventory.complete=false;inventory.note=L"Scan failed. Try again.";renderRows();assert(caption(noticeLabel).find(inventory.note)==0);
 DestroyWindow(w);
}
