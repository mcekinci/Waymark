#define UNICODE
#define _UNICODE
#define NOMINMAX
#include "window.hpp"
#include "native_sample.hpp"
#include "fixture_data.hpp"
#include "process_details.hpp"
#include "process_action.hpp"
#include "../native_clipboard.hpp"
#pragma comment(lib,"ole32.lib")
namespace {
bool confirmation(HWND owner,const wchar_t* title,const std::wstring& message){TASKDIALOGCONFIG config{sizeof(config)};config.hwndParent=owner;config.dwCommonButtons=TDCBF_YES_BUTTON|TDCBF_CANCEL_BUTTON;config.nDefaultButton=IDCANCEL;config.pszWindowTitle=L"Waymark";config.pszMainInstruction=title;config.pszContent=message.c_str();int chosen=IDCANCEL;return SUCCEEDED(TaskDialogIndirect(&config,&chosen,nullptr,nullptr))&&chosen==IDYES;}
INT_PTR CALLBACK treeReviewDialog(HWND dialog,UINT message,WPARAM command,LPARAM parameter){
 if(message==WM_INITDIALOG){
  const auto& review=*reinterpret_cast<const std::wstring*>(parameter);
  SetWindowTextW(dialog,L"Waymark - Review End tree");
  RECT client{};GetClientRect(dialog,&client);
  RECT margins{8,8,80,24};MapDialogRect(dialog,&margins);
  const int x=margins.left,y=margins.top,width=margins.right,height=margins.bottom;
  const auto child=[&](const wchar_t* kind,const wchar_t* text,DWORD style,int left,int top,int w,int h,int id){
   return CreateWindowExW(kind[0]==L'E'?WS_EX_CLIENTEDGE:0,kind,text,WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,
       left,top,w,h,dialog,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
  };
  const int footer=client.bottom-y-height;
  const auto details=child(L"EDIT",L"",ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|WS_VSCROLL,
      x,y,client.right-2*x,footer-2*y,100);
  const auto accept=child(L"BUTTON",L"&End reviewed tree",BS_PUSHBUTTON,
      client.right-2*(width+x),footer,width,height,IDOK);
  const auto cancel=child(L"BUTTON",L"&Cancel",BS_DEFPUSHBUTTON,client.right-width-x,footer,width,height,IDCANCEL);
  if(!details||!accept||!cancel){EndDialog(dialog,IDCANCEL);return TRUE;}
  const auto font=GetStockObject(DEFAULT_GUI_FONT);
  for(auto control:{details,accept,cancel})SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
  SendMessageW(details,EM_SETLIMITTEXT,static_cast<WPARAM>(review.size()),0);
  if(!SetWindowTextW(details,review.c_str())||static_cast<std::size_t>(GetWindowTextLengthW(details))!=review.size()){
   EndDialog(dialog,IDCANCEL);return TRUE;
  }
  SendMessageW(dialog,DM_SETDEFID,IDCANCEL,0);
  SetFocus(cancel);
  return FALSE;
 }
 if(message==WM_CLOSE||(message==WM_COMMAND&&(LOWORD(command)==IDOK||LOWORD(command)==IDCANCEL))){
  EndDialog(dialog,message==WM_CLOSE?IDCANCEL:LOWORD(command));return TRUE;
 }
 return FALSE;
}
bool confirmTreeReview(HWND owner,const std::wstring& review){
 struct alignas(DWORD) Template {DLGTEMPLATE dialog;WORD menu=0,windowClass=0,title=0;};
 const Template layout{{WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER,0,0,0,0,360,218}};
 return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.dialog,owner,treeReviewDialog,
     reinterpret_cast<LPARAM>(&review))==IDOK;
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){try{
 int count=0;auto args=CommandLineToArgvW(GetCommandLineW(),&count);if(!args)return ERROR_NOT_ENOUGH_MEMORY;
 bool preview=count==2&&!wcscmp(args[1],L"--preview");
 const auto target=count==4&&!wcscmp(args[1],home::InspectProcess)?home::inspectProcess(args[2],args[3]):std::nullopt;
 const bool valid=count==1||preview||target.has_value();
 LocalFree(args);
 if(!valid){MessageBoxW(nullptr,L"Use --preview for synthetic observations or --inspect-process with a PID and creation time.",L"Waymark",MB_OK|MB_ICONERROR);return ERROR_INVALID_PARAMETER;}
#ifdef PROCESSES_FORCE_PREVIEW
 preview=true;
#endif
 ui::awareness();processes_ui::Environment environment;environment.preview=preview;const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);struct ComScope{bool on;~ComScope(){if(on)CoUninitialize();}} comScope{SUCCEEDED(com)};processes_ui::Window window;processes_ui::Hooks hooks;
 if(preview){auto sequence=std::make_shared<std::atomic<unsigned>>(0);hooks.sample=[sequence](const std::shared_ptr<processes_ui::Operation>&){return processes_ui::syntheticSample(++*sequence);};hooks.details=processes_ui::syntheticDetails;environment.extras=[sequence]{return processes_ui::syntheticExtras(sequence->load());};environment.trust=processes_ui::syntheticTrust;hooks.clipboard=[&window](const std::wstring& text){return native_clipboard::copy(window.hwnd(),text);};
  hooks.search=[](const auto& targets,bool limited,auto scope,const auto& query,const auto& operation){
   return processes_ui::searchSnapshot(targets,limited,scope,query,operation,[](auto id,auto selected,const auto& control){
    return processes_ui::syntheticDetails(id,processes_ui::searchPane(selected),control);
   });
  };}
 else{auto sampler=std::make_shared<processes_ui::NativeSampler>();hooks.sample=[sampler](const std::shared_ptr<processes_ui::Operation>& operation){auto sample=sampler->read([](unsigned fields,const process_provider::Cancel& cancel){return process_provider::capture(fields|process_provider::ActionSafety,cancel);},operation);
  if(!operation||!operation->cancelled())sample.system.network=processes_ui::extras::readAdapters();
  return sample;};hooks.details=processes_ui::nativeDetails;{auto reader=std::make_shared<processes_ui::extras::Reader>();environment.extras=[reader]{return reader->read();};}environment.trust=processes_ui::extras::trust;hooks.clipboard=[&window](const std::wstring& text){return native_clipboard::copy(window.hwnd(),text);};
  hooks.end=processes_ui::endNativeProcess;
  hooks.endTree=processes_ui::endNativeTree;
  hooks.search=processes_ui::nativeSearch;
  hooks.confirmTree=[&window](const std::wstring& message){return confirmTreeReview(window.hwnd(),message);};
  hooks.confirm=[&window](const std::wstring& message){return confirmation(window.hwnd(),L"End process?",message);};}
 hooks.confirmClose=[&window](const std::wstring& message){return confirmation(window.hwnd(),L"Close WayMon?",message);};
 if(!window.create(hooks,environment))return 1;
 if(target)window.inspectProcess({target->pid,target->created});
 SetWindowTextW(window.hwnd(),preview?L"Waymark - WayMon (synthetic preview)":L"Waymark - WayMon");window.refresh();window.show();MSG message{};while(window.hwnd()&&GetMessageW(&message,nullptr,0,0)>0){if(!window.translate(&message)){TranslateMessage(&message);DispatchMessageW(&message);}}return 0;
}catch(...){MessageBoxW(nullptr,L"WayMon could not open. No process action was requested.",L"Waymark",MB_OK|MB_ICONERROR);return ERROR_UNHANDLED_EXCEPTION;}}
