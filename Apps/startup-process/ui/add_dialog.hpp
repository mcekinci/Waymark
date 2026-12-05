#pragma once
// "Add startup item": a house window (owned by WayStart) that collects a name, a program, arguments and who it starts for.
// It only collects and checks the input; the caller writes the Run value through the registry actions layer so it gets an undo record.
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include "native_ui.hpp"
#include "controller.hpp"
#include <commdlg.h>
#pragma comment(lib,"comdlg32.lib")
namespace startup_ui {
struct AddOptions {bool allUsersAvailable=false;std::function<bool(const std::wstring&,bool)> nameTaken;};
class AddDialog {
public:
 enum Field {Name,Program,Arguments};
private:
 enum Id {IdName=101,IdProgram,IdArguments,IdBrowse,IdThisUser,IdAllUsers,IdChip,IdProblem,IdHeading,IdIntro,IdLabel=120};
 HWND window_=nullptr,owner_=nullptr,fields_[3]{},browse_=nullptr,thisUser_=nullptr,allUsers_=nullptr,chip_=nullptr,problem_=nullptr,ok_=nullptr,cancel_=nullptr,labels_[4]{},heading_=nullptr,intro_=nullptr;
 AddOptions options_;bool forAll_=false,finished_=false;std::optional<NewItem> result_;std::wstring message_;
 static std::wstring text(HWND w){const int size=GetWindowTextLengthW(w);std::wstring value(static_cast<std::size_t>(size)+1,L'\0');if(size)GetWindowTextW(w,value.data(),size+1);value.resize(static_cast<std::size_t>(size));return value;}
 static std::wstring trim(std::wstring v){const auto a=v.find_first_not_of(L" \t");if(a==v.npos)return {};v.erase(0,a);v.erase(v.find_last_not_of(L" \t")+1);return v;}
 HWND edit(int id,int limit){HWND e=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,0,0,1,1,window_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);ui::field(e);SendMessageW(e,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);SendMessageW(e,EM_SETLIMITTEXT,limit,0);return e;}
 void layout(){ui::clearCards(window_);
  ui::place(heading_,24,18,452,30);ui::place(intro_,24,50,452,22);
  ui::place(labels_[0],24,84,452,20);ui::place(fields_[Name],24,106,452,34);
  ui::place(labels_[1],24,150,452,20);ui::place(fields_[Program],24,172,344,34);ui::place(browse_,376,172,100,34);
  ui::place(labels_[2],24,216,452,20);ui::place(fields_[Arguments],24,238,452,34);
  ui::place(labels_[3],24,284,452,20);ui::place(thisUser_,24,306,180,34);ui::place(allUsers_,210,306,110,34);ui::place(chip_,328,310,148,26);
  ui::place(problem_,24,352,452,40);ui::place(cancel_,268,404,100,34);ui::place(ok_,376,404,100,34);
 }
 void sync(){ui::choose(std::array<HWND,2>{thisUser_,allUsers_}.data(),2,forAll_?1:0);EnableWindow(allUsers_,options_.allUsersAvailable);ShowWindow(chip_,options_.allUsersAvailable?SW_HIDE:SW_SHOWNA);ShowWindow(problem_,message_.empty()?SW_HIDE:SW_SHOWNA);InvalidateRect(problem_,nullptr,TRUE);}
 // Empty when the input can be used; otherwise one plain sentence for the banner.
 std::wstring check(NewItem& item){item.name=trim(text(fields_[Name]));item.program=trim(text(fields_[Program]));item.arguments=trim(text(fields_[Arguments]));item.allUsers=forAll_;
  if(item.program.size()>1&&item.program.front()==L'"'&&item.program.back()==L'"')item.program=item.program.substr(1,item.program.size()-2);
  if(item.name.empty())return L"Enter a name for the startup item.";
  if(item.program.empty())return L"Choose the program to start.";
  const auto attributes=GetFileAttributesW(item.program.c_str());if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_DIRECTORY))return L"Windows cannot find that program. Check the path.";
  if(options_.nameTaken&&options_.nameTaken(item.name,item.allUsers))return L"A startup item named \""+item.name+L"\" already exists. Choose another name.";
  return {};}
 void accept(){NewItem item;message_=check(item);if(message_.empty()){result_=item;finished_=true;}sync();}
 void browse(){wchar_t path[1024]{};OPENFILENAMEW file{sizeof(file)};file.hwndOwner=window_;file.lpstrFilter=L"Programs\0*.exe;*.com;*.bat;*.cmd\0All files\0*.*\0";file.lpstrFile=path;file.nMaxFile=static_cast<DWORD>(std::size(path));file.lpstrTitle=L"Choose the program to start";file.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER|OFN_HIDEREADONLY;
  if(GetOpenFileNameW(&file)){SetWindowTextW(fields_[Program],path);message_.clear();sync();}}
 LRESULT message(UINT m,WPARAM a,LPARAM b){
  if(LRESULT painted=0;ui::paintSurface(window_,m,painted))return painted;
  switch(m){
  case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
  case WM_DRAWITEM:{const auto item=reinterpret_cast<DRAWITEMSTRUCT*>(b);
   if(item->CtlID==IdChip){ui::buffered(item,[](DRAWITEMSTRUCT* d){HBRUSH g=CreateSolidBrush(ui::tokenColor(ui::ground,COLOR_WINDOW));FillRect(d->hDC,&d->rcItem,g);DeleteObject(g);ui::chip(d->hDC,d->rcItem,L"Needs administrator",0,true);});return TRUE;}
   if(item->CtlID==IdProblem){const auto shown=message_;ui::buffered(item,[shown](DRAWITEMSTRUCT* d){if(shown.empty()){HBRUSH g=CreateSolidBrush(ui::tokenColor(ui::ground,COLOR_WINDOW));FillRect(d->hDC,&d->rcItem,g);DeleteObject(g);}else ui::banner(d->hDC,d->rcItem,2,shown,ui::tokenColor(ui::ground,COLOR_WINDOW));});return TRUE;}
   if(ui::drawButton(b))return TRUE;break;}
  case WM_COMMAND:{const int id=LOWORD(a);if(HIWORD(a)==EN_CHANGE&&!message_.empty()){message_.clear();sync();return 0;}if(HIWORD(a)!=BN_CLICKED)return 0;
   if(id==IDOK)accept();else if(id==IDCANCEL)finished_=true;else if(id==IdBrowse)browse();else if(id==IdThisUser||id==IdAllUsers){forAll_=id==IdAllUsers&&options_.allUsersAvailable;sync();}return 0;}
  case WM_CLOSE:finished_=true;return 0;
  }
  return DefWindowProcW(window_,m,a,b);}
 static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b){auto self=reinterpret_cast<AddDialog*>(GetWindowLongPtrW(w,GWLP_USERDATA));if(m==WM_NCCREATE){self=reinterpret_cast<AddDialog*>(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams);self->window_=w;SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
  if(!self||!self->window_)return DefWindowProcW(w,m,a,b);if(m==WM_NCDESTROY){self->window_=nullptr;return DefWindowProcW(w,m,a,b);}
  try{return self->message(m,a,b);}catch(...){self->finished_=true;}return DefWindowProcW(w,m,a,b);}
public:
 AddDialog()=default;AddDialog(const AddDialog&)=delete;AddDialog& operator=(const AddDialog&)=delete;~AddDialog(){if(window_)DestroyWindow(window_);}
 // Not modal: run() below adds the message loop. Needs ui::init to have run for the owner window.
 bool create(HWND owner,const AddOptions& options){if(window_)return true;owner_=owner;options_=options;
  WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=proc;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.lpszClassName=L"Waymark.Startup.AddItem";if(!RegisterClassW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
  RECT frame{0,0,ui::d(500),ui::d(450)};using Adjust=BOOL(WINAPI*)(LPRECT,DWORD,BOOL,DWORD,UINT);const auto adjust=reinterpret_cast<Adjust>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"AdjustWindowRectExForDpi")));const DWORD style=WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN;
  if(adjust)adjust(&frame,style,FALSE,WS_EX_DLGMODALFRAME,ui::dpi);else AdjustWindowRectEx(&frame,style,FALSE,WS_EX_DLGMODALFRAME);
  RECT around{};if(owner)GetWindowRect(owner,&around);else SystemParametersInfoW(SPI_GETWORKAREA,0,&around,0);const int w=frame.right-frame.left,h=frame.bottom-frame.top;
  if(!CreateWindowExW(WS_EX_DLGMODALFRAME|WS_EX_CONTROLPARENT,wc.lpszClassName,L"Add startup item",style,around.left+((around.right-around.left)-w)/2,around.top+((around.bottom-around.top)-h)/2,w,h,owner,nullptr,wc.hInstance,this))return false;
  SetPropW(window_,L"WaymarkCanvas",reinterpret_cast<HANDLE>(1));ui::surface(window_);
  heading_=ui::canvasText(window_,L"Add startup item",IdHeading,ui::section);intro_=ui::canvasText(window_,L"Choose a program that starts when you sign in to Windows.",IdIntro);ui::secondary(intro_);
  const wchar_t* captions[]={L"Name",L"Program",L"Arguments (optional)",L"Starts for"};for(int i=0;i<4;++i)labels_[i]=ui::canvasText(window_,captions[i],IdLabel+i,ui::strong);
  fields_[Name]=edit(IdName,255);fields_[Program]=edit(IdProgram,1024);browse_=ui::button(window_,L"Browse...",IdBrowse);fields_[Arguments]=edit(IdArguments,2048);
  wchar_t account[257]{};DWORD accountSize=static_cast<DWORD>(std::size(account));const std::wstring thisUserLabel=GetUserNameW(account,&accountSize)&&account[0]?L"This user ("+std::wstring(account)+L")":L"This user"; // the profile the item is written to
  thisUser_=ui::button(window_,thisUserLabel.c_str(),IdThisUser);allUsers_=ui::button(window_,L"All users",IdAllUsers);
  chip_=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,window_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdChip)),wc.hInstance,nullptr);
  problem_=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,window_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(IdProblem)),wc.hInstance,nullptr);
  cancel_=ui::button(window_,L"Cancel",IDCANCEL);ok_=ui::button(window_,L"Add",IDOK,true);
  layout();sync();return true;}
 HWND hwnd()const{return window_;}HWND control(Field f)const{return fields_[f];}bool finished()const{return finished_;}const std::optional<NewItem>& result()const{return result_;}const std::wstring& problem()const{return message_;}
 bool allUsersChoiceEnabled()const{return window_&&IsWindowEnabled(allUsers_)!=FALSE;}bool chipShown()const{return window_&&(GetWindowLongPtrW(chip_,GWL_STYLE)&WS_VISIBLE)!=0;}
 void set(Field f,const std::wstring& value){SetWindowTextW(fields_[f],value.c_str());}
 void press(int id){SendMessageW(window_,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),0);} // IDOK adds, IDCANCEL cancels, 105 is This user, 106 is All users
 // Shows the dialog and returns the checked input, or nothing when the user cancels.
 static std::optional<NewItem> run(HWND owner,const AddOptions& options){AddDialog dialog;if(!dialog.create(owner,options))return {};
  if(owner)EnableWindow(owner,FALSE);ShowWindow(dialog.window_,SW_SHOW);SetFocus(dialog.fields_[Name]);
  MSG msg{};while(!dialog.finished_&&dialog.window_&&GetMessageW(&msg,nullptr,0,0)>0){if(!IsDialogMessageW(dialog.window_,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}}
  if(msg.message==WM_QUIT)PostQuitMessage(static_cast<int>(msg.wParam)); // the loop consumed it; hand it on to the owner loop
  if(owner){EnableWindow(owner,TRUE);SetForegroundWindow(owner);}return dialog.result_;}
};
}
