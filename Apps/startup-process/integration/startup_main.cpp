#define UNICODE
#define _UNICODE
#define NOMINMAX
#include "../ui/window.hpp"
#include "../ui/fixture_data.hpp"
#include "../ui/publisher.hpp"
#include "startup_sources.hpp"
#include "app_options.hpp"
#include "startup_native_inspection.hpp"
#include "../native_clipboard.hpp"
namespace {
bool confirm(HWND owner,const std::wstring& message,const wchar_t* instruction){TASKDIALOGCONFIG config{sizeof(config)};config.hwndParent=owner;config.dwCommonButtons=TDCBF_YES_BUTTON|TDCBF_CANCEL_BUTTON;config.nDefaultButton=IDCANCEL;config.pszWindowTitle=L"Waymark";config.pszMainInstruction=instruction;config.pszContent=message.c_str();int chosen=IDCANCEL;return SUCCEEDED(TaskDialogIndirect(&config,&chosen,nullptr,nullptr))&&chosen==IDYES;}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
 try{
  int count=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&count);if(!argv)return ERROR_NOT_ENOUGH_MEMORY;
  std::vector<std::wstring> args;try{for(int i=1;i<count;++i)args.emplace_back(argv[i]);}catch(...){LocalFree(argv);throw;}LocalFree(argv);
  startup_app::Options options;if(!startup_app::options(args,options)){MessageBoxW(nullptr,L"Use --page startup, addons or undo; --preview uses synthetic data only.",L"Waymark",MB_OK|MB_ICONERROR);return ERROR_INVALID_PARAMETER;}
#ifdef STARTUP_FORCE_PREVIEW
  options.preview=true;
#endif
  ui::awareness();startup_ui::Window window;startup_ui::Hooks hooks;
  if(options.preview){hooks.inventory=[](const std::shared_ptr<startup_ui::Operation>&){return startup_ui::previewInventory();};
   hooks.add=[](const startup_ui::NewItem&,const std::shared_ptr<startup_ui::Operation>&){return startup_ui::Result{startup_ui::Outcome::NoChange,L"Preview: nothing is changed",{}};};} // enables Add item; no registry write
  else {
   startup_sources::Readers readers;readers.registry=startup_registry::enumerate;readers.folders=startup_folders::enumerate;readers.tasks=startup_tasks::enumerate;readers.services=startup_services::enumerate;
   const auto resolve=[](startup_owner::Scope scope,startup_registry_actions::Context& context){
    auto checked=startup_owner::resolve(scope,context);
    if(checked.ok){
     context.policy.localLogonTasks=scope==startup_owner::Scope::Machine;
     context.policy.localServices=scope==startup_owner::Scope::Machine;
     auto folder=startup_folders::knownPath(scope==startup_owner::Scope::User?startup_folders::Scope::User:startup_folders::Scope::Common);
     if(!folder.empty())context.policy.startupFolders.push_back(std::move(folder));
    }
    return checked;
   };
   auto coordinator=std::make_shared<startup_owner::Coordinator>(std::move(readers),startup_owner::nativeInspection,resolve);
   // Publisher names come from the program files' version information (read only), added on the same worker thread.
   const auto publishers=[](startup_ui::Inventory& data,const std::shared_ptr<startup_ui::Operation>& operation){startup_sources::fillPublishers(data,[&]{return operation&&operation->cancelled();},startup_ui::companyOf);};
   const auto withPublishers=[publishers](startup_ui::Result result,const std::shared_ptr<startup_ui::Operation>& operation){if(result.refreshed)publishers(*result.refreshed,operation);return result;};
   hooks.inventory=[coordinator,publishers](const std::shared_ptr<startup_ui::Operation>& operation){auto data=coordinator->read(operation);publishers(data,operation);return data;};
   hooks.apply=[coordinator,withPublishers](const startup_core::ReviewPlan& plan,std::uint64_t review,const std::shared_ptr<startup_ui::Operation>& operation){return withPublishers(coordinator->apply(plan,review,operation),operation);};
   hooks.restore=[coordinator,withPublishers](const startup_ui::Recovery& selected,const std::shared_ptr<startup_ui::Operation>& operation){return withPublishers(coordinator->undo(selected,operation),operation);};
   hooks.reconcile=[coordinator,withPublishers](const startup_ui::Recovery& selected,const std::shared_ptr<startup_ui::Operation>& operation){return withPublishers(coordinator->reconcile(selected,operation),operation);};
   hooks.add=[coordinator,withPublishers](const startup_ui::NewItem& item,const std::shared_ptr<startup_ui::Operation>& operation){return withPublishers(coordinator->add(item,operation),operation);};
   hooks.inspect=[coordinator,publishers](const startup_ui::Selection& selected,const std::shared_ptr<startup_ui::Operation>& operation){auto data=coordinator->inspect(selected,operation);publishers(data,operation);return data;};
   hooks.clipboard=[&window](const std::wstring& text){return native_clipboard::copy(window.hwnd(),text);};
  }
  hooks.confirm=[&window](const std::wstring& message){return confirm(window.hwnd(),message,L"Confirm WayStart action");};
  hooks.confirmClose=[&window](const std::wstring& message){return confirm(window.hwnd(),message,L"Close WayStart?");};
  if(!window.create(hooks))return 1;
  SetWindowTextW(window.hwnd(),options.preview?L"Waymark - WayStart (preview)":L"Waymark - WayStart");
  window.controller().setView(options.view);window.refresh();window.show();
  MSG message{};while(window.hwnd()&&GetMessageW(&message,nullptr,0,0)>0){if(!window.translate(&message)){TranslateMessage(&message);DispatchMessageW(&message);}}
  return 0;
 }catch(...){MessageBoxW(nullptr,L"WayStart could not open. Existing settings were preserved.",L"Waymark",MB_OK|MB_ICONERROR);return ERROR_UNHANDLED_EXCEPTION;}
}
