#define UNICODE
#define _UNICODE
#include <windows.h>
static HGDIOBJ watchedFont=nullptr;static int fontDeletes=0;static BOOL fontDeleteResult=FALSE;
static BOOL WINAPI watchDeleteObject(HGDIOBJ object){const BOOL result=DeleteObject(object);if(object==watchedFont){++fontDeletes;fontDeleteResult=result;}return result;}
#define DeleteObject watchDeleteObject
#include "../src/windows_recovery.cpp"
#undef DeleteObject
#include <cstdio>
#include <cmath>
static TASKDIALOGCONFIG seen{};static int shown=0,answer=IDCANCEL;
static HRESULT WINAPI probe(const TASKDIALOGCONFIG*c,int*pressed,int*,BOOL*){seen=*c;++shown;*pressed=answer;return S_OK;}
static int nativeComboPaint=0,nativeComboErase=0;
static LRESULT CALLBACK comboPaintProbe(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR){if(m==WM_PAINT){++nativeComboPaint;ValidateRect(w,nullptr);return 73;}if(m==WM_ERASEBKGND){++nativeComboErase;return 74;}return DefSubclassProc(w,m,a,b);}
int main(){INITCOMMONCONTROLSEX common{sizeof(common),ICC_PROGRESS_CLASS};InitCommonControlsEx(&common);WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=proc;cls.lpszClassName=L"WaymarkRecoveryDpiFixture";RegisterClassW(&cls);auto host=CreateWindowW(cls.lpszClassName,L"Fixture",WS_OVERLAPPEDWINDOW,0,0,880,770,nullptr,nullptr,cls.hInstance,nullptr);bool ok=host!=nullptr;child=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 for(UINT scale:{96,144,192,96}){RECT bounds{0,0,MulDiv(880,scale,96),MulDiv(770,scale,96)};SendMessageW(host,WM_DPICHANGED,MAKELONG(scale,scale),(LPARAM)&bounds);LOGFONTW font{};GetObjectW(ui::body,sizeof(font),&font);ok=ok&&ui::dpi==scale&&font.lfHeight==-MulDiv(14,scale,96)&&child!=nullptr&&SendMessageW(modeCombo,CB_GETITEMHEIGHT,(WPARAM)-1,0)==MulDiv(22,scale,96);}
 {wchar_t t[64]{};if(modeLabel)GetWindowTextW(modeLabel,t,64);const bool labelled=modeLabel&&IsWindow(modeLabel)&&!wcscmp(t,L"What is wrong with this Windows?");if(!labelled)puts("DETAIL: the problem label was never created, or the combo height ignored the DPI");ok=ok&&labelled;}
 {ui::taskDialog=probe;answer=IDOK;const bool yes=confirm(host,L"Start this repair?",L"details",L"Start repair");const bool warned=seen.nDefaultButton==IDCANCEL&&seen.hwndParent==host&&seen.pszMainIcon==TD_WARNING_ICON&&!wcscmp(seen.pszWindowTitle,L"Windows Recovery")&&(seen.dwFlags&TDF_ALLOW_DIALOG_CANCELLATION);
  answer=IDCANCEL;const bool no=!confirm(host,L"Start this repair?",L"details",L"Start repair");answer=IDOK;const bool diagnostic=confirm(host,L"Run this diagnostic?",L"details",L"Run diagnostic",false)&&seen.pszMainIcon==TD_INFORMATION_ICON&&seen.nDefaultButton==IDCANCEL;
  notify(host,L"The result could not be exported",L"Choose a new filename.");const bool single=seen.dwCommonButtons==TDCBF_OK_BUTTON&&seen.pszMainIcon==TD_WARNING_ICON&&shown==4;ui::taskDialog=TaskDialogIndirect;
  const bool was=ui::highContrast;ui::highContrast=false;const bool tints=soften(0)==ui::white&&soften(100)==ui::muted&&soften(50)!=ui::white;ui::highContrast=true;const bool contrast=soften(20)==GetSysColor(COLOR_WINDOWTEXT);ui::highContrast=was;
  const bool good=yes&&warned&&no&&diagnostic&&single&&tints&&contrast;if(!good)puts("DETAIL: review dialogs default to Cancel through the TaskDialog seam, or the soft tones ignore High Contrast");ok=ok&&good;}
 {size_t listed=0;bool ok=true;
  for(int p=0;p<ProblemCount;++p){
   const auto all=tasksFor(p,true,true,-1);ok=ok&&!all.empty();listed+=all.size();
   for(int i:tasksFor(p,false,false,-1))ok=ok&&!peOnly(choices[i].op);}
  for(const auto&c:choices)ok=ok&&peOnly(c.op)==(wcsstr(c.label,L"WinPE only")!=nullptr);
  if(!ok||listed!=std::size(choices)){puts("FAIL: every repair is reachable under one problem, and only PE-only repairs are collapsed");return 1;}}
 {auto pick=[](int op){SendMessageW(modeCombo,CB_SETCURSEL,choiceOf(op),0);};pick(-7);bool routes=bootChoice()&&bcdEditChoice()&&repairChoice()&&!registryChoice();pick(-9);routes=routes&&bootChoice()&&!bcdEditChoice()&&!uefiChoice();pick(-4);routes=routes&&bootChoice()&&uefiChoice()&&!bcdEditChoice();pick(-3);routes=routes&&registryChoice()&&!bootChoice();pick(int(Operation::VerifyFiles));routes=routes&&!repairChoice();
  if(!routes)puts("DETAIL: repair choice routing");ok=ok&&routes;}
 {setStep(host,2);journal::Entry e;e.kind=journal::Files;session.push_back(e);sessionReport.savedPath=L"x";bool apart=true;
  for(int width:{920,980})for(bool pending:{false,true}){
   sessionReport.pending=pending;
   RECT r{0,0,width,700};AdjustWindowRect(&r,WS_OVERLAPPEDWINDOW,FALSE);SetWindowPos(host,nullptr,0,0,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOMOVE);recoveryLayout(host);std::vector<RECT> placed;
   for(int id:{206,202,203,204,208,217,201}){HWND c=GetDlgItem(host,id);if(!(GetWindowLongW(c,GWL_STYLE)&WS_VISIBLE))continue;RECT b;GetWindowRect(c,&b);for(auto&o:placed){RECT x;if(IntersectRect(&x,&o,&b))apart=false;}placed.push_back(b);}apart=apart&&placed.size()==6;
   auto at=[&](int id){RECT b;GetWindowRect(GetDlgItem(host,id),&b);MapWindowPoints(nullptr,host,reinterpret_cast<POINT*>(&b),2);return b;};
   const auto exportOrCopy=at(pending?204:217);
   const bool ordered=at(206).left<at(201).left&&at(201).left<at(202).left&&at(202).left<at(203).left&&
     (pending?(at(203).left<exportOrCopy.left&&exportOrCopy.left<at(208).left):(at(203).left<at(208).left&&at(208).left<exportOrCopy.left))&&GetPropW(GetDlgItem(host,201),L"WaymarkPrimary")&&at(206).left==ui::d(24)&&
     (std::max)(at(208).right,exportOrCopy.right)<=ui::d(width-24);
   if(!ordered)puts("DETAIL: repair actions must fit in one row in workflow order for a saved or failed report");apart=apart&&ordered;}
  wchar_t name[64]{};GetWindowTextW(stepper,name,64);SendMessageW(checkList,LB_ADDSTRING,0,(LPARAM)L"check");const bool named=!wcscmp(name,L"Step 3 of 3: Repair"),keyboard=SendMessageW(checkList,LB_SETCURSEL,0,0)!=LB_ERR;
  if(!apart)puts("DETAIL: repair buttons overlap");if(!named)puts("DETAIL: stepper name");if(!keyboard)puts("DETAIL: checks list keyboard");ok=ok&&apart&&named&&keyboard;session.clear();sessionReport={};}
 // Waymark has no job number: Recovery carries no job field, shown or hidden.
 {bool good=true;
  for(int current:{0,1,2}){step=current;recoveryLayout(host);good=good&&!GetDlgItem(host,216);}
  if(!good)puts("DETAIL: Recovery has a job field");ok=ok&&good;}
 {auto lum=[](COLORREF c){auto f=[](double v){v/=255;return v<=0.03928?v/12.92:std::pow((v+0.055)/1.055,2.4);};return 0.2126*f(GetRValue(c))+0.7152*f(GetGValue(c))+0.0722*f(GetBValue(c));};bool readable=true;
  for(int level=0;level<4;++level){COLORREF tint,strong;ui::tone(level,tint,strong);const double a=lum(tint),b=lum(strong);readable=readable&&(std::max(a,b)+0.05)/(std::min(a,b)+0.05)>=4.5;}
  const bool was=ui::highContrast;ui::highContrast=true;COLORREF t2,s2;ui::tone(2,t2,s2);readable=readable&&s2==GetSysColor(COLOR_WINDOWTEXT);ui::highContrast=was;if(!readable)puts("DETAIL: status colour contrast");ok=ok&&readable;}
 // C1 shared template pieces: ui::notify, tint and rule tokens, the selected button style, and the indeterminate bar that replaced the stock marquee.
 {ui::taskDialog=probe;shown=0;ui::notify(host,L"Cap",L"Instruction");const bool bare=shown==1&&!seen.pszContent&&seen.pszMainIcon==TD_WARNING_ICON&&!wcscmp(seen.pszWindowTitle,L"Cap")&&seen.dwCommonButtons==TDCBF_OK_BUTTON&&seen.nDefaultButton==IDOK&&seen.hwndParent==host&&seen.cButtons==0;
  ui::notify(host,L"Cap",L"Instruction",L"More",TD_ERROR_ICON);const bool full=seen.pszContent&&!wcscmp(seen.pszContent,L"More")&&seen.pszMainIcon==TD_ERROR_ICON;ui::taskDialog=TaskDialogIndirect;
  const bool was=ui::highContrast;ui::highContrast=false;const bool normal=ui::hairline()==RGB(221,227,233)&&ui::tintSoft()!=ui::white&&ui::tintAccent()!=ui::tintFill();ui::highContrast=true;
  const bool contrast=ui::hairline()==GetSysColor(COLOR_WINDOWTEXT)&&ui::rule()==GetSysColor(COLOR_WINDOWTEXT)&&ui::ruleStrong()==GetSysColor(COLOR_WINDOWTEXT)&&ui::tintSoft()==GetSysColor(COLOR_WINDOW)&&ui::tintFill()==GetSysColor(COLOR_BTNFACE);ui::highContrast=was;
  const auto pixel=[&](bool primary,bool selected){HWND b=CreateWindowW(L"BUTTON",L"",WS_CHILD|BS_OWNERDRAW,0,0,120,36,host,nullptr,nullptr,nullptr);if(primary)SetPropW(b,L"WaymarkPrimary",(HANDLE)1);if(selected)SetPropW(b,L"WaymarkSelected",(HANDLE)1);
   BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),120,-36,1,32,BI_RGB,0,0,0,0,0};void*bits=nullptr;HDC dc=CreateCompatibleDC(nullptr);HBITMAP bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);auto old=SelectObject(dc,bmp);
   DRAWITEMSTRUCT item{};item.CtlType=ODT_BUTTON;item.hwndItem=b;item.hDC=dc;item.rcItem={0,0,120,36};ui::drawButton(reinterpret_cast<LPARAM>(&item));GdiFlush();const DWORD v=static_cast<const DWORD*>(bits)[18*120+30];const COLORREF c=RGB((v>>16)&255,(v>>8)&255,v&255);SelectObject(dc,old);DeleteObject(bmp);DeleteDC(dc);DestroyWindow(b);return c;};
  const COLORREF plain=pixel(false,false),main=pixel(true,false),chosen=pixel(false,true);const bool paint=plain==ui::white&&main==ui::accent&&chosen==ui::tintAccent()&&chosen!=main&&chosen!=plain&&pixel(true,true)==main;
  HWND busy=progress;wchar_t barClass[64]{};GetClassNameW(busy,barClass,64);const bool owner=!_wcsicmp(barClass,L"STATIC")&&GetDlgCtrlID(busy)==230;bool stock=false;for(HWND c=GetWindow(host,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT)){GetClassNameW(c,barClass,64);if(!_wcsicmp(barClass,PROGRESS_CLASSW))stock=true;}
  busyBar(host,true);const bool shownBar=(GetWindowLongW(busy,GWL_STYLE)&WS_VISIBLE)!=0;const int before=busySweep;SendMessageW(host,WM_TIMER,4,0);const bool swept=busySweep!=before;busyBar(host,false);const bool hidden=!(GetWindowLongW(busy,GWL_STYLE)&WS_VISIBLE);
  ui::highContrast=true;const bool edges=ui::fieldEdge(false,true)==GetSysColor(COLOR_WINDOWTEXT)&&ui::fieldEdge(false,false)==GetSysColor(COLOR_WINDOWTEXT)&&ui::fieldEdge(true,true)==ui::accent;ui::highContrast=false;const bool softEdges=ui::fieldEdge(false,true)==RGB(190,200,210)&&ui::fieldEdge(false,false)==RGB(221,227,233);
  const bool good=edges&&softEdges&&bare&&full&&normal&&contrast&&paint&&owner&&!stock&&shownBar&&swept&&hidden;if(!good)printf("DETAIL: C1 notify=%d%d tokens=%d%d paint=%d (plain %06lx main %06lx chosen %06lx) bar owner=%d stock=%d shown=%d swept=%d hidden=%d\n",bare,full,normal,contrast,paint,plain,main,chosen,owner,stock,shownBar,swept,hidden);ok=ok&&good;}
 // The registry viewer must preserve the owner's ui:: fonts: theme and DPI messages must never delete them.
 {const bool opened=viewer::open(host,L"Z:\\NoSuchWaymarkFixture\\Windows",L"Fixture");const HFONT mine=ui::body;HFONT label=modeLabel?reinterpret_cast<HFONT>(SendMessageW(modeLabel,WM_GETFONT,0,0)):nullptr;
  if(opened){SendMessageW(viewer::win,WM_THEMECHANGED,0,0);SendMessageW(viewer::win,WM_SETTINGCHANGE,0,0);SendMessageW(viewer::win,WM_DPICHANGED,MAKELONG(144,144),0);}
  if(opened){bool own=true;for(UINT scale:{96,144,192,96}){SendMessageW(viewer::win,WM_DPICHANGED,MAKELONG(scale,scale),0);const HFONT f=reinterpret_cast<HFONT>(SendMessageW(viewer::tree,WM_GETFONT,0,0));LOGFONTW lf{};own=GetObjectW(f,sizeof(lf),&lf)&&lf.lfHeight==-MulDiv(14,scale,96)&&f!=ui::body&&own;
    for(UINT message:{WM_THEMECHANGED,WM_SETTINGCHANGE,WM_SYSCOLORCHANGE})SendMessageW(viewer::win,message,0,0);
    own=own&&viewer::dpi==scale&&reinterpret_cast<HFONT>(SendMessageW(viewer::tree,WM_GETFONT,0,0))==f;}
   if(!own)puts("DETAIL: viewer body font must follow its own DPI and survive theme changes");ok=ok&&own;}
  HFONT after=modeLabel?reinterpret_cast<HFONT>(SendMessageW(modeLabel,WM_GETFONT,0,0)):nullptr;
  const bool kept=opened&&after==label&&GetObjectType(after)==OBJ_FONT&&ui::body==mine&&GetObjectType(ui::body)==OBJ_FONT;if(!kept)puts("DETAIL: the registry viewer deleted or replaced the shared ui fonts");ok=ok&&kept;HFONT owned=viewer::win?reinterpret_cast<HFONT>(SendMessageW(viewer::tree,WM_GETFONT,0,0)):nullptr;watchedFont=owned;fontDeletes=0;if(viewer::win)DestroyWindow(viewer::win);const bool released=owned&&fontDeletes==1&&fontDeleteResult&&viewer::body==nullptr&&GetObjectType(mine)==OBJ_FONT;watchedFont=nullptr;if(!released)printf("DETAIL: viewer font deletion count=%d result=%d\n",fontDeletes,fontDeleteResult);ok=ok&&released;}
 {HWND c=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|CBS_DROPDOWNLIST,0,0,160,30,host,nullptr,nullptr,nullptr);const bool was=ui::highContrast;ui::highContrast=false;SetWindowSubclass(c,comboPaintProbe,99,0);ui::dropdown(c);EnableWindow(c,FALSE);nativeComboPaint=nativeComboErase=0;ui::highContrast=true;
  SendMessageW(c,WM_PAINT,0,0);SendMessageW(c,WM_ERASEBKGND,0,0);const bool delegated=nativeComboPaint==1&&nativeComboErase==1;if(!delegated)puts("DETAIL: High Contrast combo paint and erase must reach the native control");ok=ok&&delegated;DestroyWindow(c);ui::highContrast=was;}
 if(child)CloseHandle(child);child=nullptr;if(host)DestroyWindow(host);
 {
  const std::wstring firstHive=L"Z:\\WaymarkMissingFixture\\first.hive",secondHive=L"Z:\\WaymarkMissingFixture\\second.hive";
  bool switched=viewer::openFile(firstHive);
  if(switched){
   while(viewer::reading&&!viewer::reading->done.load(std::memory_order_acquire))Sleep(1);
   viewer::finish();
   const auto sameWindow=viewer::win;
   switched=viewer::openButton&&IsWindowVisible(viewer::openButton)&&IsWindowEnabled(viewer::openButton)&&!IsWindowVisible(viewer::hiveCombo);
   viewer::switchFile(secondHive);
   switched=switched&&viewer::win==sameWindow&&viewer::reading&&viewer::reading->file==secondHive&&!IsWindowEnabled(viewer::openButton);
   while(viewer::reading&&!viewer::reading->done.load(std::memory_order_acquire))Sleep(1);
   viewer::finish();
   switched=switched&&IsWindowEnabled(viewer::openButton)&&viewer::installLabel==secondHive;
   DestroyWindow(sameWindow);
  }
  if(!switched)puts("DETAIL: open a second hive in the same standalone viewer window");
  ok=ok&&switched;
 }
 wchar_t temporary[32768]{};GetTempPathW(32768,temporary);auto root=std::filesystem::path(temporary)/(L"Waymark-recovery-identity-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));auto selected=root/L"Windows",retained=root/L"Retained";
 bool created=CreateDirectoryW(root.c_str(),nullptr)&&CreateDirectoryW(selected.c_str(),nullptr);NativeFS native;std::wstring before,after;
 bool first=created&&native.Identity(selected.wstring(),before);DWORD firstError=GetLastError();bool moved=first&&MoveFileW(selected.c_str(),retained.c_str());DWORD moveError=GetLastError();bool replacement=moved&&CreateDirectoryW(selected.c_str(),nullptr)&&native.Identity(selected.wstring(),after);
 if(!first||!moved||!replacement||before==after)printf("DETAIL: create=%d first=%d error=%lu move=%d error=%lu replace=%d before=%ls after=%ls\n",created,first,firstError,moved,moveError,replacement,before.c_str(),after.c_str());
 ok=ok&&first&&moved&&replacement&&before!=after;
 {ReviewedDirectory pin(selected.wstring());bool movedPinned=MoveFileW(selected.c_str(),(root/L"ShouldNotMove").c_str())!=FALSE;if(pin.identity.empty()||movedPinned)printf("DETAIL: pin identity=%ls moved=%d error=%lu\n",pin.identity.c_str(),movedPinned,GetLastError());ok=ok&&!pin.identity.empty()&&!movedPinned;}
 RemoveDirectoryW(retained.c_str());
 std::filesystem::create_directories(selected/L"Boot"/L"EFI");
 const auto efiFile=selected/L"Boot"/L"EFI"/L"bootmgfw.efi";
 HANDLE efi=CreateFileW(efiFile.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
 if(efi!=INVALID_HANDLE_VALUE){DWORD written=0;WriteFile(efi,"fixture",7,&written,nullptr);CloseHandle(efi);}
 struct DiskFixture:NativeFS {
  DiskFixture(bool supplied,bool isMbr):known(supplied),mbr(isMbr){}
  bool known,mbr;
  bool DiskOf(const std::wstring&,unsigned long& disk,bool& isMbr,std::wstring&)override{disk=3;isMbr=mbr;return known;}
 } mbr(true,true),gpt(true,false),unverified(false,false);
 {using offline_windows::Check;auto set=[](int boot,int files,int hives,int pendingState,int disk){return std::vector<Check>{{L"boot",L"",boot},{L"files",L"",files},{L"hives",L"",hives},{L"pending",L"",pendingState},{L"disk",L"",disk}};};using namespace offline_windows;
  const bool suggests=suggestion(set(Good,Good,Good,Warn,Good),L"Z:\\Windows")==int(Operation::RevertPending)&&suggestion(set(Good,Good,Good,Warn,Warn),L"Z:\\Windows")==int(Operation::CheckDisk)&&suggestion(set(Good,Bad,Good,Warn,Good),L"Z:\\Windows")==int(Operation::RepairFiles)
   &&suggestion(set(Warn,Good,Good,Good,Good),L"Z:\\Windows")==int(Operation::VerifyFiles)&&suggestion(set(Good,Good,Bad,Good,Good),L"Z:\\Windows")==int(Operation::RepairFiles)&&choices[choiceOf(-3)].op==-3&&choices[choiceOf(int(Operation::RevertPending))].op==int(Operation::RevertPending);
  const auto boot=set(Bad,Bad,Good,Warn,Warn);
  const int biosResult=suggestion(boot,selected.wstring(),mbr);
  const int uefiResult=suggestion(boot,selected.wstring(),gpt);
  const int manualResult=suggestion(boot,selected.wstring(),unverified);
  const bool bios=biosResult==-2,uefi=uefiResult==-1,manual=manualResult==SelectBootMode;
  if(!suggests||!bios||!uefi||!manual)printf("DETAIL: order=%d BIOS result=%d UEFI result=%d manual result=%d\n",suggests,biosResult,uefiResult,manualResult);
  ok=ok&&suggests&&bios&&uefi&&manual&&offline_windows::fileSize(efiFile.wstring())==7;}
 std::filesystem::remove_all(root);
 puts(ok?"PASS: Recovery DPI lifecycle, native same-path directory replacement detection and repair suggestions":"FAIL: Recovery DPI lifecycle / native directory identity");return ok?0:1;}
