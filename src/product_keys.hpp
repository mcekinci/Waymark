#pragma once
#include "native_ui.hpp"
#include "hive_chooser.hpp"
#include <array>
#include <chrono>
#include <cstring>
#include <future>

namespace product_keys {
inline constexpr wchar_t className[]=L"Waymark.ProductKeys";
inline constexpr wchar_t alphabet[]=L"BCDFGHJKMPQRTVWXY2346789";
inline constexpr wchar_t windowsVersion[]=L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
inline constexpr wchar_t offlineVersion[]=L"Microsoft\\Windows NT\\CurrentVersion";
using Key=std::array<wchar_t,30>;
struct Keys {
 Key firmware{},installed{};
 ~Keys(){SecureZeroMemory(firmware.data(),sizeof(firmware));SecureZeroMemory(installed.data(),sizeof(installed));}
};
inline bool valid(const Key& key){
 for(size_t i=0;i<29;++i){
  if(i%6==5){if(key[i]!=L'-')return false;}
  else if(!key[i]||(key[i]!=L'N'&&!wcschr(alphabet,key[i])))return false;
 }
 return key[29]==0;
}
inline bool parseFirmware(const BYTE* table,size_t size,Key& result){
 result.fill(0);
 constexpr size_t payload=56;
 if(size<payload||memcmp(table,"MSDM",4))return false;
 DWORD length=0,type=0,keyLength=0;
 memcpy(&length,table+4,sizeof(length));
 memcpy(&type,table+44,sizeof(type));
 memcpy(&keyLength,table+52,sizeof(keyLength));
 if(length!=size||type!=1||keyLength!=29||keyLength>size-payload)return false;
 BYTE checksum=0;for(size_t i=0;i<length;++i)checksum=BYTE(checksum+table[i]);
 if(checksum)return false;
 for(size_t i=0;i<keyLength;++i)result[i]=table[payload+i];
 if(valid(result))return true;
 result.fill(0);return false;
}
inline bool decodeInstalled(const BYTE* data,size_t size,Key& result){
 result.fill(0);
 if(size<67||std::all_of(data+52,data+67,[](BYTE value){return value==0;}))return false;
 std::array<BYTE,15> bytes{};
 std::copy_n(data+52,bytes.size(),bytes.begin());
 const bool modern=((bytes.back()/6)&1)!=0;
 if(modern)bytes.back()&=0xf7;
 wchar_t digits[25]{};
 unsigned remainder=0;
 for(size_t i=25;i>0;--i){
  remainder=0;
  for(auto it=bytes.rbegin();it!=bytes.rend();++it){
   const unsigned value=remainder*256+*it;
   *it=BYTE(value/24);remainder=value%24;
  }
  digits[i-1]=alphabet[remainder];
 }
 if(modern){
  std::copy(digits+1,digits+1+remainder,digits);
  digits[remainder]=L'N';
 }
 for(size_t i=0,j=0;i<29;++i)result[i]=i%6==5?L'-':digits[j++];
 SecureZeroMemory(bytes.data(),bytes.size());SecureZeroMemory(digits,sizeof(digits));
 return true;
}
inline DWORD readInstalled(HKEY hive,const wchar_t* version,DWORD view,Key& result,
                           decltype(&RegGetValueW) readValue=RegGetValueW){
 result.fill(0);
 std::array<BYTE,1024> buffer{};
 DWORD bytes=DWORD(buffer.size());
 DWORD error=readValue(hive,version,L"DigitalProductId",RRF_RT_REG_BINARY|view,nullptr,buffer.data(),&bytes);
 if(error==ERROR_SUCCESS&&(bytes>buffer.size()||!decodeInstalled(buffer.data(),bytes,result)))error=ERROR_INVALID_DATA;
 SecureZeroMemory(buffer.data(),buffer.size());return error;
}
inline void read(Keys& keys){
 constexpr DWORD acpi=0x41435049,msdm=0x4d44534d;
 std::array<BYTE,1024> buffer{};
 const UINT size=GetSystemFirmwareTable(acpi,msdm,buffer.data(),UINT(buffer.size()));
 if(size&&size<=buffer.size())parseFirmware(buffer.data(),size,keys.firmware);
 SecureZeroMemory(buffer.data(),buffer.size());
 readInstalled(HKEY_LOCAL_MACHINE,windowsVersion,RRF_SUBKEY_WOW6464KEY,keys.installed);
}
struct OfflineResult {Keys keys;DWORD error=ERROR_SUCCESS;bool cleaned=true;};
inline OfflineResult readOffline(const std::wstring& path){
 OfflineResult result;
 offline_windows::HiveCopy hive(path);
 result.error=hive.key?readInstalled(hive.key,offlineVersion,0,result.keys.installed):hive.error;
 result.cleaned=hive.close();
 return result;
}
inline bool copy(HWND window,const Key& key){
 const auto memory=GlobalAlloc(GMEM_MOVEABLE,sizeof(key));
 if(!memory)return false;
 const auto data=GlobalLock(memory);
 if(data){memcpy(data,key.data(),sizeof(key));GlobalUnlock(memory);}
 bool copied=false;
 if(data&&OpenClipboard(window)){
  copied=EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,memory);
  CloseClipboard();
 }
 if(!copied){
  if(const auto clear=GlobalLock(memory)){SecureZeroMemory(clear,sizeof(key));GlobalUnlock(memory);}
  GlobalFree(memory);
 }
 return copied;
}
struct State {
 Keys keys;
 HWND title=nullptr,status=nullptr,load=nullptr,offline=nullptr,reveal=nullptr,labels[2]{},values[2]{},copies[2]{};
 bool read=false,revealed=false,offlineSource=false;
 std::future<OfflineResult> pending;
};
inline HFONT keyFont=nullptr;inline UINT keyFontDpi=0; // a revealed key shows in a fixed-width font; words (Hidden, Not read) keep the body font
inline void display(State& state){
 const Key* keys[]={&state.keys.firmware,&state.keys.installed};
 for(size_t i=0;i<2;++i){
  const bool available=keys[i]->front()!=0;
  SetWindowTextW(state.values[i],available?(state.revealed?keys[i]->data():L"Hidden"):
    state.pending.valid()?L"Reading...":state.read?L"Unavailable":L"Not read");
  EnableWindow(state.copies[i],available);SendMessageW(state.values[i],WM_SETFONT,WPARAM(available&&state.revealed&&keyFont?keyFont:ui::strong),TRUE);
 }
 EnableWindow(state.reveal,state.keys.firmware.front()||state.keys.installed.front());
 SetWindowTextW(state.reveal,state.revealed?L"Hide keys":L"Reveal keys");
 SetWindowTextW(state.labels[1],state.offlineSource?L"Offline Windows key":L"Installed Windows key");
 SetWindowTextW(state.copies[1],state.offlineSource?L"Copy offline key":L"Copy installed key");
 EnableWindow(state.load,!state.pending.valid());EnableWindow(state.offline,!state.pending.valid());
}
inline void beginOffline(HWND window,State& state){
 std::wstring path;if(!hive_chooser::choose(window,L"Choose the Windows to read its keys",L"SOFTWARE",path))return;
 const std::wstring shown=path; /* the path moves into the read below */
 if(!SetTimer(window,1,100,nullptr)){SetWindowTextW(state.status,L"Could not start the offline read.");return;}
 try{state.pending=std::async(std::launch::async,[path=std::move(path)]{return readOffline(path);});}
 catch(...){KillTimer(window,1);SetWindowTextW(state.status,L"Could not start the offline read.");return;}
 state.keys.firmware.fill(0);state.keys.installed.fill(0);
 state.offlineSource=true;state.revealed=false;display(state);
 SetWindowTextW(state.status,(L"Reading a private copy of "+shown+L"...").c_str());
}
inline void finishOffline(HWND window,State& state){
 if(!state.pending.valid()||state.pending.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
 KillTimer(window,1);
 std::wstring status;
 try{
  const auto result=state.pending.get();
  state.keys.installed=result.keys.installed;
  status=result.error?L"Could not read an installed key from that Windows (Windows error "+std::to_wstring(result.error)+L").":
    L"Offline Windows key read. Firmware keys belong to the physical PC.";
  if(!result.cleaned)status+=L" A private temporary copy could not be removed.";
 }catch(...){status=L"The offline read did not complete.";}
 state.read=true;display(state);SetWindowTextW(state.status,status.c_str());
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
  ui::init(window);ui::brand(window,125);ui::surface(window);
  state->title=ui::text(window,L"Product Key Finder",0,ui::title);
  state->status=ui::text(window,L"Read firmware and installed Windows keys from this PC. Keys start hidden. A decoded key does not show whether Windows is activated.",0);
  state->load=ui::button(window,L"Read this PC",100,true);
  state->offline=ui::button(window,L"Read offline Windows",104);
  state->reveal=ui::button(window,L"Reveal keys",101);
  const wchar_t* labels[]={L"Firmware OEM key",L"Installed Windows key"};
  const wchar_t* buttons[]={L"Copy firmware key",L"Copy installed key"};
  for(unsigned i=0;i<2;++i){
   state->labels[i]=ui::text(window,labels[i],0,ui::section);
   state->values[i]=ui::text(window,L"",0);
   state->copies[i]=ui::button(window,buttons[i],102+i);
  }
  display(*state);return 0;
 }
 case WM_SIZE:
  if(state&&state->load){
   const int width=MulDiv(LOWORD(data),96,int(ui::dpi))-48;
   ui::place(ui::brandControl,24,16,40,40);ui::place(state->title,78,18,width-54,36);
   ui::place(state->status,24,62,width,54);ui::place(state->load,24,122,130,34);
   ui::place(state->offline,164,122,176,34);ui::place(state->reveal,350,122,130,34);
   // Each key is a card: its name, the key in a fixed-width font, and its copy button inside the card.
   if(keyFontDpi!=ui::dpi){if(keyFont)DeleteObject(keyFont);keyFont=CreateFontW(-ui::d(17),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,FIXED_PITCH,L"Consolas");keyFontDpi=ui::dpi;display(*state);}
   ui::clearCards(window);
   for(unsigned i=0;i<2;++i){
    const int y=176+int(i)*96;ui::card(window,24,y,width,84);
    ui::place(state->labels[i],44,y+14,width-220,22);ui::place(state->values[i],44,y+44,width-220,26);
    ui::place(state->copies[i],width-159,y+25,163,34);
   }
  }
  return 0;
 case WM_GETMINMAXINFO:reinterpret_cast<MINMAXINFO*>(data)->ptMinTrackSize={ui::d(550),ui::d(440)};return 0;
 case WM_DPICHANGED:ui::changeDpi(window,value,data);return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(value,data))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:
  ui::changeDpi(window,MAKELONG(ui::dpi,ui::dpi),0);ui::laidOut(window);return 0;
 case WM_CTLCOLORSTATIC:return ui::color(reinterpret_cast<HDC>(value),reinterpret_cast<HWND>(data));
 case WM_DRAWITEM:if(ui::drawButton(data))return TRUE;break;
 case WM_TIMER:if(value==1){finishOffline(window,*state);return 0;}break;
 case WM_COMMAND:
  if(HIWORD(value)!=BN_CLICKED||state->pending.valid())break;
  if(LOWORD(value)==100){
   state->keys.firmware.fill(0);state->keys.installed.fill(0);
   read(state->keys);state->read=true;state->revealed=false;state->offlineSource=false;display(*state);
   SetWindowTextW(state->status,L"Local results. A decoded key does not show whether Windows is activated.");return 0;
  }
  if(LOWORD(value)==104){beginOffline(window,*state);return 0;}
  if(LOWORD(value)==101&&IsWindowEnabled(state->reveal)){state->revealed=!state->revealed;display(*state);return 0;}
  if(LOWORD(value)==102||LOWORD(value)==103){
   const auto& key=LOWORD(value)==102?state->keys.firmware:state->keys.installed;
   if(key.front())SetWindowTextW(state->status,copy(window,key)?L"Key copied to the clipboard.":L"Could not open the clipboard. Try again.");
   return 0;
  }
  break;
 case WM_ACTIVATE:
  if(LOWORD(value)==WA_INACTIVE&&state->revealed){state->revealed=false;display(*state);}break;
 case WM_CLOSE:
  if(state->pending.valid()){SetWindowTextW(state->status,L"Wait for the offline read to finish before closing.");return 0;}break;
 case WM_DESTROY:KillTimer(window,1);ui::cleanup();PostQuitMessage(0);return 0;
 }
 return DefWindowProcW(window,message,value,data);
}
inline int run(HINSTANCE instance,int show){
 const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
 if(FAILED(com))return 1;
 struct Apartment {~Apartment(){CoUninitialize();}} apartment;
 State state;
 WNDCLASSW cls{};cls.hInstance=instance;cls.lpszClassName=className;cls.lpfnWndProc=proc;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
 if(!RegisterClassW(&cls))return 1;
 HWND window=CreateWindowW(className,L"Waymark - Product Key Finder",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
   CW_USEDEFAULT,CW_USEDEFAULT,615,430,nullptr,nullptr,instance,&state);
 if(!window)return 1;
 ui::initialSize(window,640,470);ShowWindow(window,show);SetFocus(state.load);
 MSG message{};
 while(GetMessageW(&message,nullptr,0,0)>0){
  if(!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
 }
 return int(message.wParam);
}
}
