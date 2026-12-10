#define NOMINMAX
#include <windows.h>
#include "startup_sources.hpp"
#include <algorithm>
#include "../ui/publisher.hpp"
#include "service_eligibility.hpp"
#include <taskschd.h>
namespace startup_sources {
bool sharedView(startup_core::Hive hive){if(hive==startup_core::Hive::User)return true;SYSTEM_INFO info{};GetNativeSystemInfo(&info);return info.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_INTEL;}
namespace {
std::wstring errorText(std::uint32_t error){return error?L"\r\nProvider error: "+std::to_wstring(error):std::wstring{};}
void registryRows(startup_ui::Inventory& data,std::uint64_t source,const startup_registry::Result& result){
 auto& location=data.sources.at(static_cast<std::size_t>(source-1));location.state=result.state;location.error=result.error?result.error:result.cleanupError;
 location.detail=L"Exact registry values; no command expansion or execution. A key both registry views share is listed once."+errorText(location.error);
 for(const auto& observed:result.entries){
  if(!std::holds_alternative<startup_core::RegistryId>(observed.snapshot.id)||!std::holds_alternative<startup_core::RegistryState>(observed.snapshot.raw))throw std::invalid_argument("Registry provider identity/state mismatch");
  const auto& id=std::get<startup_core::RegistryId>(observed.snapshot.id);
  const auto key=result.source.location==startup_registry::Location::Run?u"Software\\Microsoft\\Windows\\CurrentVersion\\Run":u"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";
  if(!id.machine.empty()||id.hive!=result.source.hive||id.view!=result.source.view||id.key!=key)throw std::invalid_argument("Registry provider source mismatch");
  startup_ui::Entry row;row.source=source;row.snapshot=observed.snapshot;row.name=id.name.empty()?L"(Default value)":startup_ui::wide(id.name);row.command=startup_ui::wide(observed.command);
  row.detail=(observed.rawComplete?L"Raw value captured.":L"Raw value incomplete.")+errorText(observed.error);
  if(observed.runOnceBang)row.detail+=L"\r\nRunOnce ! prefix: retained exactly.";
  if(observed.runOnceStar)row.detail+=L"\r\nRunOnce * prefix: retained exactly.";
  row.detail+=L"\r\nImage/safety inspection and durable recovery must complete before this entry can be changed.";
  data.entries.push_back(std::move(row));
 }
}
// HKCU Run/RunOnce (and HKLM on 32-bit Windows) is one key seen through both registry views: keep the 32-bit view's rows, drop the same name+value from the 64-bit view.
void dropSharedRows(startup_ui::Inventory& data,std::size_t first32,std::size_t first64){
 const auto same=[&](const startup_ui::Entry& a){for(auto i=first32;i<first64;++i){const auto& b=data.entries[i];if(std::get<startup_core::RegistryId>(a.snapshot.id).name==std::get<startup_core::RegistryId>(b.snapshot.id).name&&std::get<startup_core::RegistryState>(a.snapshot.raw)==std::get<startup_core::RegistryState>(b.snapshot.raw))return true;}return false;};
 data.entries.erase(std::remove_if(data.entries.begin()+static_cast<std::ptrdiff_t>(first64),data.entries.end(),same),data.entries.end());}
void folderRows(startup_ui::Inventory& data,std::uint64_t source,const startup_folders::Result& result){
 auto& location=data.sources.at(static_cast<std::size_t>(source-1));location.state=result.state;location.error=result.error.code?result.error.code:result.cleanupError;
 location.detail=startup_ui::wide(result.sourcePath)+errorText(location.error);
 for(const auto& observed:result.entries){
  if(!std::holds_alternative<startup_core::FolderId>(observed.snapshot.id)||!std::holds_alternative<startup_core::FolderState>(observed.snapshot.raw))throw std::invalid_argument("Folder provider identity/state mismatch");
  const auto& id=std::get<startup_core::FolderId>(observed.snapshot.id);
  if(!id.machine.empty()||id.common!=(result.scope==startup_folders::Scope::Common))throw std::invalid_argument("Folder provider source mismatch");
  startup_ui::Entry row;row.source=source;row.snapshot=observed.snapshot;const auto split=id.path.find_last_of(u'\\');row.name=startup_ui::wide(id.path.substr(split==id.path.npos?0:split+1));
  row.sizeDates=std::to_wstring(observed.metadata.size)+L" bytes (entry file)";
  row.detail=L"Entry: "+startup_ui::wide(id.path)+L"\r\n"+startup_ui::wide(observed.restoreReason)+errorText(observed.error.code);
  if(observed.metadata.hasNamedStreams)row.detail+=L"\r\nNamed streams present; restoration is not authorized.";
  data.entries.push_back(std::move(row));
 }
}
void taskRows(startup_ui::Inventory& data,const startup_tasks::Result& result){
 auto& source=data.sources[10];source.state=result.state;source.error=result.error.code;
 source.detail=L"Local Task Scheduler: "+std::to_wstring(result.foldersVisited)+L" folders / "+std::to_wstring(result.tasksVisited)+L" tasks observed. No credentials requested.";
 for(const auto& issue:result.issues)source.detail+=L"\r\n"+startup_ui::wide(issue.folder)+L": "+std::to_wstring(issue.error.code);
 for(const auto& observed:result.entries){
  if(!std::holds_alternative<startup_core::TaskId>(observed.snapshot.id)||!std::holds_alternative<startup_core::TaskState>(observed.snapshot.raw))throw std::invalid_argument("Task identity/state mismatch");
  const auto& id=std::get<startup_core::TaskId>(observed.snapshot.id);if(!id.machine.empty())throw std::invalid_argument("Task is not local");
  startup_ui::Entry row;row.source=11;row.snapshot=observed.snapshot;row.name=startup_ui::wide(id.path.substr(id.path.find_last_of(u'\\')+1));
  row.detail=L"Task: "+startup_ui::wide(id.path)+L"\r\nPrincipal: "+startup_ui::wide(observed.principal.user)+L" / group "+startup_ui::wide(observed.principal.group)+L"\r\nLogon type: "+std::to_wstring(observed.principal.logonType)+L" / run level: "+std::to_wstring(observed.principal.runLevel)+L"\r\nTriggers: "+std::to_wstring(observed.triggers.size())+errorText(observed.error.code);
  for(const auto& action:observed.actions){if(!row.command.empty())row.command+=L"\r\n";row.command+=L"Action type "+std::to_wstring(action.type)+L": "+startup_ui::wide(action.path)+L" "+startup_ui::wide(action.arguments)+L"\r\nWorking directory: "+startup_ui::wide(action.workingDirectory);if(!action.classId.empty())row.command+=L"\r\nCOM class: "+startup_ui::wide(action.classId)+L"\r\nData: "+startup_ui::wide(action.data);}
  for(const auto& action:observed.actions)
   row.publisherImages.push_back(action.type==TASK_ACTION_EXEC?startup_ui::expandImagePath(startup_ui::wide(action.path)):std::wstring{});
  row.detail+=L"\r\nEnable and Disable require protected machine recovery. Task deletion is unavailable.";
  data.entries.push_back(std::move(row));
 }
}
void serviceRows(startup_ui::Inventory& data,const startup_services::Result& result){
 auto& source=data.sources[11];source.state=result.state;source.error=result.error?result.error:result.cleanupError;source.detail=L"Local service configuration. Startup changes require publisher and protection verification."+errorText(source.error);
 wchar_t root[MAX_PATH]{};
 const auto length=GetSystemWindowsDirectoryW(root,MAX_PATH);
 const std::wstring windows=length&&length<MAX_PATH?std::wstring(root,length):std::wstring{};
 for(const auto& observed:result.entries){
  if(!std::holds_alternative<startup_core::ServiceId>(observed.snapshot.id)||!std::holds_alternative<startup_core::ServiceState>(observed.snapshot.raw))throw std::invalid_argument("Service identity/state mismatch");
  const auto& id=std::get<startup_core::ServiceId>(observed.snapshot.id);if(!id.machine.empty())throw std::invalid_argument("Service is not local");
  startup_ui::Entry row;row.source=12;row.snapshot=observed.snapshot;row.safety=observed.safety;row.name=startup_ui::wide(observed.displayName.state==startup_core::State::Known?observed.displayName.value:id.key);
  if(observed.binaryPath.state==startup_core::State::Known)row.command=startup_ui::wide(observed.binaryPath.value);
  auto images=startup_owner::serviceImages(observed,windows,false);
  if(!images.executable.empty())row.publisherImages.push_back(std::move(images.payload.empty()?images.executable:images.payload));
  row.detail=L"Service: "+startup_ui::wide(id.key)+L"\r\nBinary command is unexpanded."+errorText(observed.error?observed.error:observed.cleanupError);
  if(observed.description.state==startup_core::State::Known)row.detail+=L"\r\n"+startup_ui::wide(observed.description.value);
  if(observed.dependencies.state==startup_core::State::Known)for(const auto& dependency:observed.dependencies.value)row.detail+=L"\r\nDependency: "+startup_ui::wide(dependency);
  if(observed.serviceDllText.state==startup_core::State::Known)row.detail+=L"\r\nHosted ServiceDll (unexpanded): "+startup_ui::wide(observed.serviceDllText.value);
  data.entries.push_back(std::move(row));
 }
}
}
void fillPublishers(startup_ui::Inventory& data,const startup_registry::Cancel& stop,
                    const std::function<image_metadata::Facts(const std::wstring&)>& lookup){
 struct Publisher {std::wstring name;bool microsoft=false;};
 std::map<std::wstring,Publisher> known;
 const auto get=[&](const std::wstring& path)->Publisher{
  if(path.empty()||(stop&&stop()))return {};
  auto key=startup_ui::fold(path);
  const auto found=known.find(key);
  if(found!=known.end())return found->second;
  auto facts=lookup?lookup(path):image_metadata::readPublisher(path,stop);
  Publisher result;
  result.microsoft=startup_owner::microsoftPublisher(facts);
  if(facts.state==startup_core::State::Known){
   if(facts.signature.state==startup_core::State::Known){
    if(facts.signerOrganization.state==startup_core::State::Known)result.name=facts.signerOrganization.value;
    else if(facts.signer.state==startup_core::State::Known)result.name=facts.signer.value;
   }
  }
  return known.emplace(std::move(key),std::move(result)).first->second;
 };
 for(auto& entry:data.entries){
  if(stop&&stop())return;
  if(std::holds_alternative<startup_core::RegistryId>(entry.snapshot.id)){
   if(entry.company.empty()&&entry.snapshot.state==startup_core::State::Known)entry.company=get(startup_ui::programOf(entry.command)).name;
   continue;
  }
  bool microsoft=!entry.publisherImages.empty();
  std::optional<std::wstring> name;
  for(const auto& path:entry.publisherImages){
   if(stop&&stop())return;
   const auto publisher=get(path);
   microsoft=microsoft&&publisher.microsoft;
   if(!name)name=publisher.name;
   else if(*name!=publisher.name)name->clear();
  }
  entry.microsoftSigned=microsoft;
  if(name&&!name->empty())entry.company=std::move(*name);
 }
}
startup_ui::Inventory read(const Readers& readers,const std::shared_ptr<startup_ui::Operation>& operation,bool keepRegistryAliases){
 auto data=startup_ui::supportedLocations();
 for(auto& source:data.sources)if(source.views==2){source.state=startup_core::State::Unsupported;source.detail=L"This source is unavailable in WayStart.";}for(std::size_t i=0;i<12;++i)data.sources[i].views=1;data.sources.push_back({16,L"Recovery history",L"Recovery history has not been read. Existing records are preserved.",startup_core::State::Pending,4,0});const auto canceled=[operation]{return operation&&operation->cancelled();};std::uint64_t source=1;std::size_t first32=0;
 for(auto hive:{startup_core::Hive::User,startup_core::Hive::Machine})for(auto location:{startup_registry::Location::Run,startup_registry::Location::RunOnce})for(auto view:{startup_core::View::Native32,startup_core::View::Native64}){
  if(canceled())return data;
  if(view==startup_core::View::Native32)first32=data.entries.size();
  if(readers.registry){try{const startup_registry::Source requested{hive,view,location};auto result=readers.registry(requested,canceled);if(result.source.hive!=hive||result.source.view!=view||result.source.location!=location)throw std::invalid_argument("Registry returned another source");const auto first=data.entries.size();registryRows(data,source,result);if(!keepRegistryAliases&&view!=startup_core::View::Native32&&sharedView(hive))dropSharedRows(data,first32,first);}catch(const std::bad_alloc&){throw;}catch(...){auto& failed=data.sources[static_cast<std::size_t>(source-1)];failed.state=startup_core::State::Failed;failed.error=ERROR_UNHANDLED_EXCEPTION;failed.detail=L"This source could not be read. Refresh to retry.";}}
  ++source;
 }
 for(auto scope:{startup_folders::Scope::User,startup_folders::Scope::Common}){
  if(canceled())return data;
  if(readers.folders){try{auto result=readers.folders(scope,canceled);if(result.scope!=scope)throw std::invalid_argument("Folder returned another source");folderRows(data,source,result);}catch(const std::bad_alloc&){throw;}catch(...){auto& failed=data.sources[static_cast<std::size_t>(source-1)];failed.state=startup_core::State::Failed;failed.error=ERROR_UNHANDLED_EXCEPTION;failed.detail=L"This source could not be read. Refresh to retry.";}}
  ++source;
 }
 if(canceled())return data;
 if(readers.tasks){try{taskRows(data,readers.tasks(canceled));}catch(const std::bad_alloc&){throw;}catch(...){data.sources[10].state=startup_core::State::Failed;data.sources[10].error=ERROR_UNHANDLED_EXCEPTION;data.sources[10].detail=L"Task Scheduler source could not be read. Refresh to retry.";}}
 if(canceled())return data;
 if(readers.services){try{serviceRows(data,readers.services(canceled));}catch(const std::bad_alloc&){throw;}catch(...){data.sources[11].state=startup_core::State::Failed;data.sources[11].error=ERROR_UNHANDLED_EXCEPTION;data.sources[11].detail=L"Service source could not be read. Refresh to retry.";}}
 if(canceled())return data;
 if(readers.history){try{appendHistory(data,readers.history(canceled));}catch(const std::bad_alloc&){throw;}catch(...){History failed;failed.state=startup_core::State::Failed;failed.error=ERROR_UNHANDLED_EXCEPTION;appendHistory(data,failed);}}
 if(readers.machineHistory){try{auto result=readers.machineHistory(canceled);if(canceled()){result.state=startup_core::State::Stale;result.error=ERROR_CANCELLED;result.ledger={};}appendHistory(data,result,17,L"Machine recovery history");}catch(const std::bad_alloc&){throw;}catch(...){History failed;failed.state=startup_core::State::Failed;failed.error=ERROR_UNHANDLED_EXCEPTION;appendHistory(data,failed,17,L"Machine recovery history");}}
 return data;
}
}
