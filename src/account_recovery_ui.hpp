#pragma once
#include "account_recovery.hpp"
#include "hive_chooser.hpp"
#include "native_ui.hpp"
#include "pe_keyboard.hpp"
#include <commdlg.h>
#include <dbt.h>
#include <future>
#pragma comment(lib,"comdlg32.lib")

namespace account_ui {
struct Result {registry_edit::Applied outcome{ERROR_GEN_FAILURE};std::vector<account_recovery::Account> accounts;};
enum class Operation {Read,Export,Apply};
// The Windows list at the top fills itself from the connected disks and opens the first one; its last entry picks another location.
constexpr UINT FillWindows=WM_APP+7;
static HWND title,intro,windowsList,findButton,rows,exportButton,applyButton,status;
static std::wstring source;
static std::vector<hive_chooser::Found> found;
static int shownIndex=-1; // the list entry whose accounts are shown
static std::vector<account_recovery::Account> accounts;
static std::future<Result> work;
static Operation operation=Operation::Read;

static const account_recovery::Account* selected(){
 const int index=ListView_GetNextItem(rows,-1,LVNI_SELECTED);
 return index>=0&&size_t(index)<accounts.size()?&accounts[size_t(index)]:nullptr;
}
static void enabled(){
 const auto account=selected();
 EnableWindow(windowsList,!work.valid());EnableWindow(findButton,!work.valid());
 EnableWindow(rows,!work.valid());
 const bool eligible=!work.valid()&&account&&account_recovery::canEnable(*account);
 EnableWindow(exportButton,eligible);
 if(applyButton)EnableWindow(applyButton,eligible);
}
static void layout(HWND window){
 RECT client{};GetClientRect(window,&client);
 const int width=MulDiv(client.right,96,int(ui::dpi)),height=MulDiv(client.bottom,96,int(ui::dpi));
 ui::place(ui::brandControl,24,18,40,40);ui::place(title,78,20,width-102,34);
 ui::place(intro,24,66,width-48,42);
 ui::place(windowsList,24,116,width-48,300);
 ui::place(rows,24,166,width-48,height-264);
 ui::place(status,24,height-90,width-48,36);ui::place(exportButton,24,height-48,245,34);
 if(applyButton)ui::place(applyButton,281,height-48,200,34);
 const int available=ui::d(width-48)-ui::scrollbarWidth(rows);
 ListView_SetColumnWidth(rows,0,available*50/100);
 ListView_SetColumnWidth(rows,1,available*14/100);
 ListView_SetColumnWidth(rows,2,available*36/100);
 ui::laidOut(window);
}
template<class Task> static void start(HWND window,Operation next,const wchar_t* message,Task task){
 if(work.valid())return;
 if(!SetTimer(window,1,40,nullptr)){SetWindowTextW(status,L"Could not start the operation. Try again.");return;}
 try{work=std::async(std::launch::async,std::move(task));}
 catch(...){KillTimer(window,1);SetWindowTextW(status,L"Could not start the operation. Try again.");return;}
 operation=next;SetWindowTextW(status,message);enabled();
}
static void load(HWND window,std::wstring path){
 if(work.valid()||path.empty())return;
 ListView_DeleteAllItems(rows);accounts.clear();source=std::move(path);enabled();
 start(window,Operation::Read,L"Reading the accounts from a private copy...",[file=source]{
  Result result;offline_windows::HiveCopy hive(file);
  result.outcome.error=hive.key?account_recovery::list(hive.key,result.accounts):hive.error;
  return result;
 });
}
// Lists the found Windows (and "Another location" last) and opens the chosen one.
static void showList(int select){
 SendMessageW(windowsList,CB_RESETCONTENT,0,0);
 for(const auto& f:found)SendMessageW(windowsList,CB_ADDSTRING,0,LPARAM(f.label.c_str()));
 if(found.empty())SendMessageW(windowsList,CB_ADDSTRING,0,LPARAM(L"No offline Windows found on the connected disks"));
 SendMessageW(windowsList,CB_ADDSTRING,0,LPARAM(L"Another location..."));
 SendMessageW(windowsList,CB_SETCURSEL,WPARAM(select),0);shownIndex=select;
}
static void fill(HWND window){
 if(work.valid())return;
 found=hive_chooser::find(L"SAM");showList(0);
 if(!found.empty()){load(window,found[0].hive);return;}
 ListView_DeleteAllItems(rows);accounts.clear();source.clear();InvalidateRect(rows,nullptr,TRUE);
 SetWindowTextW(status,L"For a mounted image, pick Another location in the list.");enabled();
}
static void listChanged(HWND window){
 const int index=int(SendMessageW(windowsList,CB_GETCURSEL,0,0)),count=int(SendMessageW(windowsList,CB_GETCOUNT,0,0));
 if(index<0||index==shownIndex)return;
 if(index<int(found.size())){shownIndex=index;load(window,found[size_t(index)].hive);return;}
 if(index==count-1){hive_chooser::Found picked;
  if(hive_chooser::pickWindows(window,L"SAM",picked)){size_t at=0;while(at<found.size()&&_wcsicmp(found[at].windows.c_str(),picked.windows.c_str()))++at;if(at==found.size())found.push_back(picked);showList(int(at));load(window,found[at].hive);return;}}
 SendMessageW(windowsList,CB_SETCURSEL,WPARAM(shownIndex),0); // cancelled, or the "none found" line: keep what is shown
}
static void save(HWND window,bool apply){
 const auto account=selected();
 if(work.valid()||(apply&&!applyButton)||!account||!account_recovery::canEnable(*account))return;
 const auto reviewed=*account;
 const std::wstring windows=shownIndex>=0&&size_t(shownIndex)<found.size()?found[size_t(shownIndex)].windows:source;
 std::wstring destination;
 if(!apply){
  wchar_t output[32768]=L"Accounts-enabled-copy.hive";
  OPENFILENAMEW dialog{sizeof(dialog)};dialog.hwndOwner=window;dialog.lpstrFile=output;dialog.nMaxFile=_countof(output);
  dialog.lpstrDefExt=L"hive";dialog.lpstrFilter=L"Accounts copy (*.hive)\0*.hive\0All files\0*.*\0\0";
  dialog.Flags=OFN_EXPLORER|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_NOREADONLYRETURN;
  if(!GetSaveFileNameW(&dialog))return;
  destination=output;
 }
 const auto detail=reviewed.name+L" (ID "+std::to_wstring(reviewed.rid)+L")\nDisabled → Enabled\n\nWindows\n"+windows+
  (apply?L"\n\nThe account is turned on in this Windows. Waymark keeps the original files beside them.":
   L"\n\nSave an enabled copy\n"+destination+L"\n\nThe Windows itself stays unchanged.")+
  L"\nThe password and lockout state stay unchanged.";
 if(ui::ask(window,L"Offline Account Recovery",L"Review the account change",detail.c_str(),L"",{IDYES,apply?L"Enable account":L"Save enabled copy"},L"Cancel")!=IDYES)return;
 start(window,apply?Operation::Apply:Operation::Export,apply?L"Turning the account on in the offline Windows...":L"Saving and checking the copy...",
 [file=source,destination,reviewed,apply]{
  Result result;
  if(!apply)result.outcome.error=account_recovery::exportEnabled(file,destination,reviewed);
  else if(!pe_keyboard::isPE())result.outcome.error=ERROR_NOT_SUPPORTED;
  else if(DWORD volume=0;registry_edit::identifyWindowsVolume(volume))result.outcome=account_recovery::applyEnabled(file,reviewed,true,volume);
  else result.outcome.error=ERROR_ACCESS_DENIED;
  return result;
 });
}
static void finish(HWND window){
 if(!work.valid()||work.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
 KillTimer(window,1);Result result;
 try{result=work.get();}catch(...){}
 auto& error=result.outcome.error;
 if(operation==Operation::Apply){
  auto detail=error?L"Windows error "+std::to_wstring(error)+L".":std::wstring{};
  if(error==ERROR_ACCESS_DENIED)detail+=L" Choose an offline Windows on a disk that can be written, not the Windows running now.";
  if(error==ERROR_REGISTRY_CORRUPT)detail+=L" This Windows was not shut down cleanly. Save an enabled copy instead.";
  if(result.outcome.restored)detail+=L" The original files were restored.";
  if(!result.outcome.backup.empty())
   detail+=(result.outcome.logsOnly?L"\n\nOriginal logs remain at this backup name\n":L"\n\nOriginal files backup\n")+result.outcome.backup;
  ui::notify(window,L"Offline Account Recovery",error?L"Could not confirm the account change.":L"Local account enabled.",detail.c_str(),error?TD_ERROR_ICON:TD_INFORMATION_ICON);
  load(window,source);return;
 }
 if(!error&&operation==Operation::Read){
  accounts=std::move(result.accounts);
  for(size_t i=0;i<accounts.size();++i){
   auto& a=accounts[i];auto rid=a.rid?std::to_wstring(a.rid):L"—";
   const bool disabled=(a.flags&account_recovery::disabled)!=0,locked=(a.flags&account_recovery::autoLocked)!=0;
   std::wstring state=a.readError?L"Record unreadable":a.internet?L"Connected identity":
    disabled?(locked?L"Disabled and locked":L"Disabled"):(locked?L"Locked":L"Enabled");
   LVITEMW item{};item.mask=LVIF_TEXT;item.iItem=int(i);item.pszText=a.name.data();
   const int index=ListView_InsertItem(rows,&item);
   if(index<0){ListView_DeleteAllItems(rows);accounts.clear();error=ERROR_NOT_ENOUGH_MEMORY;break;}
   ListView_SetItemText(rows,index,1,rid.data());ListView_SetItemText(rows,index,2,state.data());
  }
 }
 const auto message=error==ERROR_REVISION_MISMATCH?L"The account changed. Choose the Windows again and review it.":
  error==ERROR_ALREADY_EXISTS?L"Choose a new file name for the copy.":
  // An installer image has no accounts yet: they exist only after Windows setup.
  operation==Operation::Read&&error==ERROR_FILE_NOT_FOUND?L"This Windows has no local accounts yet. Its setup may not have finished.":
  error?L"Could not complete the operation (Windows error "+std::to_wstring(error)+L").":
  operation==Operation::Export?L"Enabled copy saved and checked. The Windows itself stayed unchanged.":
  accounts.empty()?L"This Windows has no local accounts.":L"Select a disabled local account to review the available actions.";
 SetWindowTextW(status,message.c_str());enabled();
}
static LRESULT CALLBACK proc(HWND window,UINT message,WPARAM wp,LPARAM lp){
 if(LRESULT painted=0;ui::paintSurface(window,message,painted))return painted;
 switch(message){
 case WM_CREATE:{
  ui::init(window);ui::brand(window,117);ui::surface(window);ui::frame(window);
  title=ui::text(window,L"Offline Account Recovery",0,ui::title);
  const bool pe=pe_keyboard::isPE();
  intro=ui::text(window,pe?L"Lists the local accounts of an offline Windows on a connected disk and turns a disabled account back on, in that Windows or in a saved copy.":
   L"Lists the local accounts of an offline Windows on a connected disk and turns a disabled account back on in a saved copy.",0);
  windowsList=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,0,0,1,1,window,(HMENU)4,nullptr,nullptr);
  SendMessageW(windowsList,WM_SETFONT,(WPARAM)ui::body,FALSE);SetWindowTheme(windowsList,L"CFD",nullptr);SendMessageW(windowsList,CB_SETITEMHEIGHT,(WPARAM)-1,ui::d(22));ui::dropdown(windowsList);
  findButton=ui::button(window,L"Find again",1);ShowWindow(findButton,SW_HIDE); // disks are noticed as they connect; F5 runs it
  rows=CreateWindowW(WC_LISTVIEWW,L"Offline accounts",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS,
   0,0,1,1,window,nullptr,GetModuleHandleW(nullptr),nullptr);
  status=ui::text(window,L"Looking for offline Windows on the connected disks...",0);
  exportButton=ui::button(window,L"Enable in a saved copy...",2,!pe);
  if(pe)applyButton=ui::button(window,L"Enable in this Windows...",3,true);
  if(!title||!intro||!windowsList||!findButton||!rows||!status||!exportButton)return -1;
  for(HWND label:{title,intro,status})SetPropW(label,L"WaymarkCanvas",(HANDLE)1);
  ui::secondary(intro);ui::secondary(status);
  ListView_SetExtendedListViewStyle(rows,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
  const wchar_t* headings[]={L"Account",L"ID",L"Status"};
  for(int i=0;i<3;++i){LVCOLUMNW col{};col.mask=LVCF_TEXT;col.pszText=const_cast<wchar_t*>(headings[i]);ListView_InsertColumn(rows,i,&col);}
  ui::modern(rows);ui::polishList(rows);enabled();PostMessageW(window,FillWindows,0,0);return 0;
 }
 case FillWindows:if(source.empty())fill(window);return 0; // the first look; F5 looks again
 case WM_SIZE:layout(window);return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(wp,lp))return 0;[[fallthrough]];case WM_DPICHANGED:case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:
  ui::changeDpi(window,message==WM_DPICHANGED?wp:MAKELONG(ui::dpi,ui::dpi),message==WM_DPICHANGED?lp:0);
  layout(window);return 0;
 case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize={ui::d(560),ui::d(440)};return 0;
 case WM_CTLCOLORSTATIC:return ui::color(reinterpret_cast<HDC>(wp),reinterpret_cast<HWND>(lp));
 case WM_DRAWITEM:if(ui::drawButton(lp))return TRUE;break;
 case WM_DEVICECHANGE:if(wp==DBT_DEVICEARRIVAL||wp==DBT_DEVICEREMOVECOMPLETE)SetTimer(window,2,1500,nullptr);return TRUE;
 case WM_TIMER:if(wp==2){KillTimer(window,2);if(source.empty())fill(window);return 0;}if(wp==1)finish(window);return 0;
 case WM_NOTIFY:if(reinterpret_cast<NMHDR*>(lp)->hwndFrom==rows&&reinterpret_cast<NMHDR*>(lp)->code==LVN_GETEMPTYMARKUP){ /* the empty table says what to do */
  auto m=reinterpret_cast<NMLVEMPTYMARKUP*>(lp);m->dwFlags=EMF_CENTERED;wcsncpy_s(m->szMarkup,work.valid()?L"Reading the accounts...":source.empty()?L"Connect the disk with the Windows to repair; it appears here by itself.":L"This Windows has no local accounts.",_TRUNCATE);return TRUE;}
  if(reinterpret_cast<NMHDR*>(lp)->hwndFrom==rows&&reinterpret_cast<NMHDR*>(lp)->code==LVN_ITEMCHANGED)enabled();return 0;
 case WM_COMMAND:
  if(LOWORD(wp)==4&&HIWORD(wp)==CBN_SELCHANGE&&!work.valid()){listChanged(window);return 0;}
  if(HIWORD(wp)==BN_CLICKED&&!work.valid()){
   if(LOWORD(wp)==1)fill(window);
   if(LOWORD(wp)==2||LOWORD(wp)==3)save(window,LOWORD(wp)==3);
  }return 0;
 case WM_CLOSE:if(!work.valid())DestroyWindow(window);return 0;
 case WM_DESTROY:applyButton=nullptr;ui::cleanup();PostQuitMessage(0);return 0;
 }
 return DefWindowProcW(window,message,wp,lp);
}
static HWND open(HINSTANCE instance,int show){
 WNDCLASSW c{};c.lpfnWndProc=proc;c.hInstance=instance;c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.lpszClassName=L"WaymarkOfflineAccountRecovery";
 if(!RegisterClassW(&c)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return nullptr;
 const auto window=CreateWindowW(c.lpszClassName,L"Waymark - Offline Account Recovery",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
  CW_USEDEFAULT,CW_USEDEFAULT,760,520,nullptr,nullptr,instance,nullptr);
 if(window){ui::initialSize(window,760,520);ShowWindow(window,show);}
 return window;
}
}
