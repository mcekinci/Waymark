#pragma once
#include "native_ui.hpp"
#include <winnetwk.h>
#include <future>
#include <chrono>
#include <array>
#include <string_view>
#pragma comment(lib,"mpr.lib")

namespace network_drives {
inline constexpr wchar_t className[]=L"Waymark.NetworkDrives";
enum Control { Map=100, Browse, Refresh, Disconnect, Mappings };
struct Mapping {std::wstring letter,share;bool disconnected;};
struct Reply {DWORD error=0;std::vector<Mapping> mappings;};
struct State {
 HWND title=nullptr,status=nullptr,driveLabel=nullptr,drive=nullptr,shareLabel=nullptr,share=nullptr,
      remember=nullptr,credentials=nullptr,map=nullptr,browse=nullptr,list=nullptr,refresh=nullptr,disconnect=nullptr,listLabel=nullptr,empty=nullptr;
 std::vector<Mapping> mappings;
 std::future<Reply> pending;
 const wchar_t* action=L"Refresh";
};
inline bool validShare(std::wstring_view share){
 if(share.size()<5||share.size()>=32767||share.substr(0,2)!=L"\\\\")return false;
 size_t first=2;
 while(first<share.size()){
  const auto end=share.find(L'\\',first);
  const auto part=share.substr(first,end==share.npos?share.size()-first:end-first);
  if(part.empty()||part==L"."||part==L".."||part.front()==L' '||part.back()==L' ')return false;
  for(wchar_t c:part)if(c<L' '||c==L'/'||c==L':'||c==L'*'||c==L'?'||c==L'"'||c==L'<'||c==L'>'||c==L'|')return false;
  if(end==share.npos)return first>2;
  first=end+1;
 }
 return first>2&&share.find(L'\\',2)<share.size()-1;
}
inline DWORD connect(HWND owner,std::wstring letter,std::wstring share,bool remember,bool credentials,
                     decltype(&WNetAddConnection3W) add=WNetAddConnection3W){
 if(letter.size()!=2||letter[0]<L'A'||letter[0]>L'Z'||letter[1]!=L':'||!validShare(share))return ERROR_INVALID_PARAMETER;
 NETRESOURCEW resource{};
 resource.dwType=RESOURCETYPE_DISK;resource.lpLocalName=letter.data();resource.lpRemoteName=share.data();
 const DWORD flags=CONNECT_INTERACTIVE|(remember?CONNECT_UPDATE_PROFILE:CONNECT_TEMPORARY)|(credentials?CONNECT_PROMPT:0);
 return add(owner,&resource,nullptr,nullptr,flags);
}
inline DWORD lookup(const std::wstring& letter,std::wstring& share){
 std::vector<wchar_t> buffer(1024);
 DWORD size=DWORD(buffer.size());
 DWORD error=WNetGetConnectionW(letter.c_str(),buffer.data(),&size);
 if(error==ERROR_MORE_DATA&&size>buffer.size()&&size<=32768){
  buffer.assign(size,0);error=WNetGetConnectionW(letter.c_str(),buffer.data(),&size);
 }
 if(error==NO_ERROR)share.assign(buffer.data());
 return error;
}
inline std::array<std::wstring,26> remembered(){
 std::array<std::wstring,26> names{};
 HANDLE enumeration=nullptr;
 if(WNetOpenEnumW(RESOURCE_REMEMBERED,RESOURCETYPE_DISK,0,nullptr,&enumeration)!=NO_ERROR)return names;
 struct Enumeration {HANDLE handle;~Enumeration(){WNetCloseEnum(handle);}} owned{enumeration};
 std::vector<BYTE> buffer(16*1024);
 for(unsigned page=0;page<128;++page){
  DWORD count=MAXDWORD,bytes=DWORD(buffer.size());
  const DWORD error=WNetEnumResourceW(enumeration,&count,buffer.data(),&bytes);
  if(error==ERROR_NO_MORE_ITEMS)return names;
  if(error==ERROR_MORE_DATA&&bytes>buffer.size()&&bytes<=1024*1024){buffer.resize(bytes);continue;}
  if(error!=NO_ERROR||!count||count>buffer.size()/sizeof(NETRESOURCEW))return {};
  const auto resources=reinterpret_cast<const NETRESOURCEW*>(buffer.data());
  for(DWORD i=0;i<count;++i){
   const auto& resource=resources[i];
   const auto local=resource.lpLocalName,remote=resource.lpRemoteName;
   if(!local||wcslen(local)!=2||local[1]!=L':'||!remote||!validShare(remote))continue;
   const auto letter=towupper(local[0]);
   if(letter<L'A'||letter>L'Z')continue;
   auto& name=names[letter-L'A'];
   if(!name.empty()&&_wcsicmp(name.c_str(),remote))return {};
   name=remote;
  }
 }
 return {};
}
inline std::vector<Mapping> list(){
 std::vector<Mapping> result;
 const auto saved=remembered();
 for(wchar_t drive=L'A';drive<=L'Z';++drive){
  Mapping mapping{std::wstring(1,drive)+L":",{},false};
  const auto error=lookup(mapping.letter,mapping.share);
  if(error==ERROR_CONNECTION_UNAVAIL||error==ERROR_NOT_CONNECTED)mapping.share=saved[drive-L'A'];
  mapping.disconnected=error==ERROR_CONNECTION_UNAVAIL||(error==ERROR_NOT_CONNECTED&&!mapping.share.empty());
  if(error==NO_ERROR||mapping.disconnected)result.push_back(std::move(mapping));
 }
 return result;
}
template<class Find,class Cancel> inline DWORD disconnect(const Mapping& expected,Find find,Cancel cancel){
 for(const auto& current:find()){
  if(current.letter==expected.letter&&!current.share.empty()&&!_wcsicmp(current.share.c_str(),expected.share.c_str())
    &&current.disconnected==expected.disconnected)
   return cancel(expected.letter.c_str(),CONNECT_UPDATE_PROFILE,FALSE);
 }
 return ERROR_REVISION_MISMATCH;
}
inline void enable(State& state){
 const bool idle=!state.pending.valid();
 for(HWND control:{state.drive,state.share,state.remember,state.credentials,state.map,state.browse,state.list,state.refresh})EnableWindow(control,idle);
 const auto selected=SendMessageW(state.list,LB_GETCURSEL,0,0);
 EnableWindow(state.disconnect,idle&&selected>=0&&size_t(selected)<state.mappings.size()&&!state.mappings[size_t(selected)].share.empty());
}
template<class Work> inline void begin(HWND window,State& state,const wchar_t* action,Work work){
 if(state.pending.valid())return;
 if(!SetTimer(window,1,100,nullptr)){SetWindowTextW(state.status,L"Could not start the operation. Try again.");return;}
 try{
  state.pending=std::async(std::launch::async,[work=std::move(work)]{
   Reply reply;reply.error=work();reply.mappings=list();return reply;
  });
 }catch(...){KillTimer(window,1);SetWindowTextW(state.status,L"Could not start the operation. Try again.");return;}
 state.action=action;SetWindowTextW(state.status,L"Waiting for Windows networking...");
 enable(state);
}
inline void finish(HWND window,State& state){
 if(!state.pending.valid()||state.pending.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
 KillTimer(window,1);
 try{
  auto reply=state.pending.get();
  state.mappings=std::move(reply.mappings);
  SendMessageW(state.list,LB_RESETCONTENT,0,0);
  for(const auto& mapping:state.mappings){
   const auto label=mapping.letter+L"  "+(mapping.share.empty()?L"Share unavailable":mapping.share)+
     (mapping.disconnected?L"  (saved, disconnected)":L"");
   SendMessageW(state.list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
  }
  std::wstring message;
  if(!reply.error)message=L"Mappings apply to this Windows session.";
  else if(reply.error==ERROR_CANCELLED)message=L"Operation canceled.";
  else if(reply.error==ERROR_OPEN_FILES||reply.error==ERROR_DEVICE_IN_USE)message=L"Close the files or programs using this drive, then try again.";
  else if(reply.error==ERROR_SESSION_CREDENTIAL_CONFLICT)message=L"Windows already has a connection to this server using different credentials.";
  else if(reply.error==ERROR_ALREADY_ASSIGNED||reply.error==ERROR_DEVICE_ALREADY_REMEMBERED)message=L"This drive letter is already in use or remembered. Choose another letter.";
  else if(reply.error==ERROR_REVISION_MISMATCH)message=L"The mapping changed after you selected it. Refresh and review it again.";
  else message=std::wstring(state.action)+L" failed (Windows error "+std::to_wstring(reply.error)+L").";
  SetWindowTextW(state.status,message.c_str());ShowWindow(state.empty,state.mappings.empty()?SW_SHOWNA:SW_HIDE);ShowWindow(state.list,state.mappings.empty()?SW_HIDE:SW_SHOWNA);
 }catch(...){SetWindowTextW(state.status,L"Windows networking did not return a complete result. Refresh to check the current mappings.");}
 enable(state);
}
inline LRESULT CALLBACK proc(HWND window,UINT message,WPARAM value,LPARAM data){
 auto state=reinterpret_cast<State*>(GetWindowLongPtrW(window,GWLP_USERDATA));
 if(message==WM_NCCREATE){
  state=static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(data)->lpCreateParams);
  SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state));
 }
 LRESULT painted=0;if(ui::paintSurface(window,message,painted))return painted;
 switch(message){
 case WM_CREATE:{
  ui::init(window);ui::brand(window,126);ui::surface(window);
  const auto control=[&](const wchar_t* type,const wchar_t* label,DWORD style,int id=0){
   const auto child=CreateWindowExW(0,type,label,WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,0,0,0,0,window,
     reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
   SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),TRUE);return child;
  };
  state->title=ui::text(window,L"Map Network Drive",0,ui::title);
  state->status=ui::text(window,L"Mappings apply to this Windows session.",0);
  state->driveLabel=ui::text(window,L"Drive letter",0);
  state->drive=control(WC_COMBOBOXW,L"",CBS_DROPDOWNLIST);ui::dropdown(state->drive);
  for(wchar_t letter=L'Z';letter>=L'A';--letter){
   wchar_t name[]={letter,L':',0};SendMessageW(state->drive,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
  }
  SendMessageW(state->drive,CB_SETCURSEL,0,0);
  state->shareLabel=ui::text(window,L"Network folder (\\\\server\\share)",0);
  state->share=control(WC_EDITW,L"",ES_AUTOHSCROLL);ui::field(state->share);
  SendMessageW(state->share,EM_SETLIMITTEXT,4095,0);
  state->remember=control(WC_BUTTONW,L"Reconnect at sign-in",BS_AUTOCHECKBOX);
  state->credentials=control(WC_BUTTONW,L"Use different credentials",BS_AUTOCHECKBOX);ui::toggle(state->remember);ui::toggle(state->credentials);
  state->map=ui::button(window,L"Connect",Map,true);
  state->browse=ui::button(window,L"Choose a share...",Browse);
  state->listLabel=ui::text(window,L"Mapped drives",0,ui::section);
  state->empty=ui::text(window,L"No network drives are mapped in this Windows session yet.",0);ui::secondary(state->empty); // created before the list, so it paints above it
  state->list=control(WC_LISTBOXW,L"",WS_VSCROLL|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,Mappings);ui::modern(state->list);
  state->refresh=ui::button(window,L"Refresh mappings",Refresh);
  state->disconnect=ui::button(window,L"Disconnect",Disconnect);
  if(!state->drive||!state->share||!state->list)return -1;
  begin(window,*state,L"Refresh",[]{return DWORD(NO_ERROR);});return 0;
 }
 case WM_SIZE:
  if(state&&state->disconnect){
   const int width=MulDiv(LOWORD(data),96,int(ui::dpi))-48,height=MulDiv(HIWORD(data),96,int(ui::dpi));
   ui::place(ui::brandControl,24,16,40,40);ui::place(state->title,78,18,width-54,36);
   ui::place(state->status,24,62,width,42);ui::place(state->driveLabel,24,110,110,22);
   ui::place(state->shareLabel,146,110,width-122,22);ui::place(state->drive,24,136,110,260);
   ui::place(state->share,146,136,width-122,30);ui::place(state->remember,24,177,205,26);
   ui::place(state->credentials,235,177,260,26);ui::place(state->map,24,210,120,34);
   ui::place(state->browse,154,210,160,34);
   // The mappings are a card: its heading with Refresh and Disconnect, then the list (or a line saying there are none).
   const int top=262,cardH=std::max(120,height-top-20);ui::clearCards(window);ui::card(window,24,top,width,cardH);
   ui::place(state->listLabel,44,top+18,width-360,24);ui::place(state->refresh,width-286,top+12,160,34);ui::place(state->disconnect,width-116,top+12,120,34);
   ui::place(state->list,36,top+58,width-24,std::max(1,cardH-70));ui::place(state->empty,44,top+66,width-40,24);
   const bool none=state->mappings.empty()&&!state->pending.valid();ShowWindow(state->empty,none?SW_SHOWNA:SW_HIDE);ShowWindow(state->list,none?SW_HIDE:SW_SHOWNA);
  }
  return 0;
 case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(data)->ptMinTrackSize={ui::d(560),ui::d(460)};return 0;
 case WM_DPICHANGED:ui::changeDpi(window,value,data);return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(value,data))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:
  ui::changeDpi(window,MAKELONG(ui::dpi,ui::dpi),0);
  ui::laidOut(window);return 0;
 case WM_DRAWITEM:if(ui::drawButton(data))return TRUE;break;
 case WM_NOTIFY:if(LRESULT drawn=0;ui::customDraw(data,drawn))return drawn;break; // paints the switches
 case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:return ui::color(reinterpret_cast<HDC>(value),reinterpret_cast<HWND>(data));
 case WM_TIMER:if(value==1){finish(window,*state);return 0;}break;
 case WM_COMMAND:
  if(state->pending.valid())return 0;
  switch(LOWORD(value)){
  case Mappings:enable(*state);return 0;
  case Refresh:begin(window,*state,L"Refresh",[]{return DWORD(NO_ERROR);});return 0;
  case Map:{
   wchar_t letter[3]{},share[4096]{};
   const auto selected=SendMessageW(state->drive,CB_GETCURSEL,0,0);
   if(selected==CB_ERR)return 0;
   SendMessageW(state->drive,CB_GETLBTEXT,selected,reinterpret_cast<LPARAM>(letter));
   GetWindowTextW(state->share,share,_countof(share));
   if(!validShare(share)){SetWindowTextW(state->status,L"Enter a folder in the form \\\\server\\share.");return 0;}
   const bool remember=SendMessageW(state->remember,BM_GETCHECK,0,0)==BST_CHECKED;
   const bool credentials=SendMessageW(state->credentials,BM_GETCHECK,0,0)==BST_CHECKED;
   begin(window,*state,L"Connect",[window,drive=std::wstring(letter),folder=std::wstring(share),remember,credentials]{
    return connect(window,drive,folder,remember,credentials);
   });return 0;
  }
  case Browse:{
   // Shares this Windows already knows (Explorer's recent list and saved mappings) fill the field; Windows' own network
   // dialog is the last choice, for a share it has never used.
   std::vector<std::wstring> known;const auto add=[&](std::wstring s){if(s.size()>2&&s[0]==L'\\'&&std::none_of(known.begin(),known.end(),[&](const std::wstring& k){return !_wcsicmp(k.c_str(),s.c_str());}))known.push_back(std::move(s));};
   HKEY key{};if(RegOpenKeyExW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Map Network Drive MRU",0,KEY_READ,&key)==ERROR_SUCCESS){wchar_t order[64]{};DWORD n=sizeof(order)-sizeof(wchar_t);
    if(RegQueryValueExW(key,L"MRUList",nullptr,nullptr,reinterpret_cast<BYTE*>(order),&n)==ERROR_SUCCESS)for(const wchar_t* c=order;*c&&known.size()<10;++c){const wchar_t name[]={*c,0};wchar_t value[1024]{};DWORD size=sizeof(value)-sizeof(wchar_t);if(RegQueryValueExW(key,name,nullptr,nullptr,reinterpret_cast<BYTE*>(value),&size)==ERROR_SUCCESS)add(value);}
    RegCloseKey(key);}
   if(RegOpenKeyExW(HKEY_CURRENT_USER,L"Network",0,KEY_READ,&key)==ERROR_SUCCESS){wchar_t sub[8];for(DWORD i=0;known.size()<14;++i){DWORD n=8;if(RegEnumKeyExW(key,i,sub,&n,nullptr,nullptr,nullptr,nullptr)!=ERROR_SUCCESS)break;wchar_t value[1024]{};DWORD size=sizeof(value)-sizeof(wchar_t);if(RegGetValueW(key,sub,L"RemotePath",RRF_RT_REG_SZ,nullptr,value,&size)==ERROR_SUCCESS)add(value);}RegCloseKey(key);}
   HMENU m=CreatePopupMenu();for(size_t i=0;i<known.size();++i)AppendMenuW(m,MF_STRING,UINT(i+1),known[i].c_str());if(known.empty())AppendMenuW(m,MF_STRING|MF_GRAYED,0,L"This Windows has not used a network share yet");
   AppendMenuW(m,MF_SEPARATOR,0,nullptr);AppendMenuW(m,MF_STRING,1000,L"Find one on the network...");RECT r{};GetWindowRect(state->browse,&r);
   const UINT pick=UINT(TrackPopupMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON,r.left,r.bottom,0,window,nullptr));DestroyMenu(m);
   if(pick&&pick<=known.size()){SetWindowTextW(state->share,known[pick-1].c_str());SetFocus(state->map);return 0;}if(pick!=1000)return 0;
   begin(window,*state,L"Browse",[window]{
    NETRESOURCEW resource{};resource.dwType=RESOURCETYPE_DISK;
    CONNECTDLGSTRUCTW dialog{};dialog.cbStructure=sizeof(dialog);dialog.hwndOwner=window;dialog.lpConnRes=&resource;
    const DWORD result=WNetConnectionDialog1W(&dialog);return result==DWORD(-1)?DWORD(ERROR_CANCELLED):result;
   });return 0;}
  case Disconnect:{
   const auto selected=SendMessageW(state->list,LB_GETCURSEL,0,0);
   if(selected<0||size_t(selected)>=state->mappings.size())return 0;
   const auto mapping=state->mappings[size_t(selected)];
   if(mapping.share.empty())return 0;
   const auto instruction=mapping.disconnected?L"Remove the saved mapping for "+mapping.letter+L"?":L"Disconnect "+mapping.letter+L"?";
   const auto content=mapping.disconnected?L"Windows forgets "+mapping.letter+L" → "+mapping.share+L". Files on the share are not touched.":
     L"Waymark disconnects "+mapping.letter+L" from "+mapping.share+L" and removes its saved mapping. Files on the share are not touched.";
   if(ui::ask(window,L"Network drives",instruction.c_str(),content.c_str(),L"",{IDYES,mapping.disconnected?L"Remove mapping":L"Disconnect"},L"Cancel")==IDYES){
    begin(window,*state,L"Disconnect",[mapping]{return disconnect(mapping,list,WNetCancelConnection2W);});
   }
   return 0;
  }
  }
  break;
 case WM_CLOSE:
  if(state->pending.valid()){SetWindowTextW(state->status,L"Finish the Windows networking operation before closing.");return 0;}
  break;
 case WM_DESTROY:KillTimer(window,1);ui::cleanup();PostQuitMessage(0);return 0;
 }
 return DefWindowProcW(window,message,value,data);
}
inline int run(HINSTANCE instance,int show){
 State state;
 WNDCLASSW cls{};cls.hInstance=instance;cls.lpszClassName=className;cls.lpfnWndProc=proc;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
 if(!RegisterClassW(&cls))return 1;
 HWND window=CreateWindowW(className,L"Waymark - Map Network Drive",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
   CW_USEDEFAULT,CW_USEDEFAULT,665,530,nullptr,nullptr,instance,&state);
 if(!window)return 1;
 ui::initialSize(window,665,530);ShowWindow(window,show);
 MSG message{};
 while(GetMessageW(&message,nullptr,0,0)>0){
  if(!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
 }
 return int(message.wParam);
}
}
