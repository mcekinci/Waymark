#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winsvc.h>
#include "startup_services.hpp"
#include "service_key.hpp"
#include <algorithm>
#include <cstring>
#include <set>
#pragma comment(lib,"advapi32.lib")
namespace startup_services {
namespace {
using Bytes=startup_core::Bytes;
static_assert(sizeof(wchar_t)==2,"Windows UTF16 required");
DWORD last(){const auto e=GetLastError();return e?e:ERROR_GEN_FAILURE;}
State failureState(DWORD e){return e==ERROR_ACCESS_DENIED?State::Denied:e==ERROR_INVALID_LEVEL||e==ERROR_NOT_SUPPORTED||e==ERROR_CALL_NOT_IMPLEMENTED?State::Unsupported:State::Failed;}
template<class T> void failed(Field<T>& f,DWORD e){f.error=e;f.state=failureState(e);}
bool stopped(const Cancel& cancel){return cancel&&cancel();}
void stop(Result& out){out.cancelled=true;out.error=ERROR_CANCELLED;out.state=State::Partial;}
void error(Result& out,DWORD e){if(!out.error)out.error=e;out.state=out.entries.empty()?failureState(e):State::Partial;}
struct Handle {SC_HANDLE value=nullptr;std::uint32_t& cleanup;explicit Handle(std::uint32_t& e):cleanup(e){}~Handle()noexcept{if(value){try{if(!CloseServiceHandle(value)&&!cleanup)cleanup=last();}catch(...){if(!cleanup)cleanup=ERROR_UNHANDLED_EXCEPTION;}}}Handle(const Handle&)=delete;Handle&operator=(const Handle&)=delete;};
struct Key {HKEY value=nullptr;std::uint32_t& cleanup;explicit Key(std::uint32_t& e):cleanup(e){}~Key()noexcept{if(value){try{const auto e=RegCloseKey(value);if(e&&!cleanup)cleanup=static_cast<DWORD>(e);}catch(...){if(!cleanup)cleanup=ERROR_UNHANDLED_EXCEPTION;}}}};
std::wstring wide(const std::u16string& s){return {s.begin(),s.end()};}
bool boundedText(const Bytes& buffer,const wchar_t* pointer,std::u16string& out,bool optional=true){
 if(!pointer){out.clear();return optional;}const auto base=reinterpret_cast<std::uintptr_t>(buffer.data()),address=reinterpret_cast<std::uintptr_t>(pointer);if(address<base||(address-base)%2||address-base>=buffer.size())return false;
 const auto count=std::min(maxTextChars,(buffer.size()-(address-base))/2);for(std::size_t n=0;n<count;++n){std::uint16_t c=0;std::memcpy(&c,buffer.data()+(address-base)+n*2,2);if(!c){out.assign(reinterpret_cast<const char16_t*>(pointer),n);return true;}}return false;
}
bool dependencies(const Bytes& buffer,const wchar_t* pointer,std::vector<std::u16string>& out){
 if(!pointer)return true;const auto base=reinterpret_cast<std::uintptr_t>(buffer.data()),address=reinterpret_cast<std::uintptr_t>(pointer);if(address<base||(address-base)%2||address-base>=buffer.size())return false;
 const auto count=(buffer.size()-(address-base))/2;const auto unit=[&](std::size_t n){std::uint16_t c=0;std::memcpy(&c,buffer.data()+(address-base)+n*2,2);return c;};
 std::size_t offset=0;if(count<2)return false;if(!unit(0))return unit(1)==0;
 while(offset<count&&out.size()<maxDependencies){const auto begin=offset;while(offset<count&&unit(offset))++offset;if(offset==count||offset-begin>maxTextChars)return false;out.emplace_back(reinterpret_cast<const char16_t*>(pointer)+begin,offset-begin);++offset;if(offset<count&&!unit(offset))return true;}return false;
}
bool ordinary(DWORD type){const auto base=type&SERVICE_WIN32;return (base==SERVICE_WIN32_OWN_PROCESS||base==SERVICE_WIN32_SHARE_PROCESS)&&!(type&SERVICE_DRIVER)&&!(type&~(SERVICE_WIN32|SERVICE_INTERACTIVE_PROCESS|0x40u|0x80u));}
std::optional<startup_core::Start> startType(DWORD n){switch(n){case SERVICE_AUTO_START:return startup_core::Start::Automatic;case SERVICE_DEMAND_START:return startup_core::Start::Manual;case SERVICE_DISABLED:return startup_core::Start::Disabled;case SERVICE_BOOT_START:return startup_core::Start::Boot;case SERVICE_SYSTEM_START:return startup_core::Start::System;default:return {};}}
template<class Query> DWORD queryBuffer(Query query,std::size_t minimum,Bytes& bytes,const Cancel& cancel){
 for(unsigned attempt=0;attempt<3;++attempt){if(stopped(cancel))return ERROR_CANCELLED;DWORD needed=0;const BOOL probe=query(nullptr,0,&needed);if(!probe){const auto e=last();if(e!=ERROR_INSUFFICIENT_BUFFER)return e;}if(needed<minimum)return ERROR_INVALID_DATA;if(needed>maxConfigBytes)return ERROR_FILE_TOO_LARGE;
  Bytes pending(needed);DWORD actual=needed;if(stopped(cancel))return ERROR_CANCELLED;if(query(pending.data(),needed,&actual)){if(actual>pending.size())return ERROR_INVALID_DATA;bytes=std::move(pending);return 0;}const auto e=last();if(e!=ERROR_INSUFFICIENT_BUFFER)return e;
 }return ERROR_RETRY;
}
DWORD baseConfig(SC_HANDLE handle,Entry& entry,const Cancel& cancel){Bytes bytes;const auto e=queryBuffer([&](LPBYTE p,DWORD size,LPDWORD needed){return QueryServiceConfigW(handle,reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(p),size,needed);},sizeof(QUERY_SERVICE_CONFIGW),bytes,cancel);if(e)return e;
 QUERY_SERVICE_CONFIGW config{};std::memcpy(&config,bytes.data(),sizeof(config));std::u16string image,account,name,group;std::vector<std::u16string> deps;
 if(!boundedText(bytes,config.lpBinaryPathName,image,false)||!boundedText(bytes,config.lpServiceStartName,account,false)||!boundedText(bytes,config.lpDisplayName,name)||!boundedText(bytes,config.lpLoadOrderGroup,group)||!dependencies(bytes,config.lpDependencies,deps))return ERROR_INVALID_DATA;
 entry.serviceType={State::Known,config.dwServiceType,0};entry.startType={State::Known,config.dwStartType,0};entry.errorControl={State::Known,config.dwErrorControl,0};entry.tag={State::Known,config.dwTagId,0};entry.binaryPath={State::Known,std::move(image),0};entry.account={State::Known,std::move(account),0};entry.displayName={State::Known,std::move(name),0};entry.loadOrderGroup={State::Known,std::move(group),0};entry.dependencies={State::Known,std::move(deps),0};entry.configComplete=true;return 0;
}
void optionalConfig(SC_HANDLE handle,DWORD level,Field<std::uint32_t>& field,const Cancel& cancel){Bytes bytes;const auto e=queryBuffer([&](LPBYTE p,DWORD size,LPDWORD needed){return QueryServiceConfig2W(handle,level,p,size,needed);},sizeof(DWORD),bytes,cancel);if(e){failed(field,e);return;}DWORD value=0;std::memcpy(&value,bytes.data(),sizeof(value));if((level==SERVICE_CONFIG_DELAYED_AUTO_START_INFO&&value>1)||(level==SERVICE_CONFIG_LAUNCH_PROTECTED&&value>SERVICE_LAUNCH_PROTECTED_ANTIMALWARE_LIGHT)){failed(field,ERROR_INVALID_DATA);return;}field={State::Known,value,0};}
void description(SC_HANDLE handle,Entry& entry,const Cancel& cancel){Bytes bytes;const auto e=queryBuffer([&](LPBYTE p,DWORD size,LPDWORD needed){return QueryServiceConfig2W(handle,SERVICE_CONFIG_DESCRIPTION,p,size,needed);},sizeof(SERVICE_DESCRIPTIONW),bytes,cancel);if(e){failed(entry.description,e);return;}SERVICE_DESCRIPTIONW value{};std::memcpy(&value,bytes.data(),sizeof(value));std::u16string text;if(!boundedText(bytes,value.lpDescription,text)){failed(entry.description,ERROR_INVALID_DATA);return;}entry.description={State::Known,std::move(text),0};}
Status statusValue(const SERVICE_STATUS_PROCESS& value){return {value.dwServiceType,value.dwCurrentState,value.dwControlsAccepted,value.dwProcessId,value.dwCheckPoint,value.dwWaitHint,value.dwWin32ExitCode,value.dwServiceSpecificExitCode,value.dwServiceFlags};}
void status(SC_HANDLE handle,Entry& entry,const Cancel& cancel){if(stopped(cancel)){failed(entry.status,ERROR_CANCELLED);return;}SERVICE_STATUS_PROCESS value{};DWORD needed=0;if(!QueryServiceStatusEx(handle,SC_STATUS_PROCESS_INFO,reinterpret_cast<LPBYTE>(&value),sizeof(value),&needed)){const bool had=entry.status.state==State::Known;failed(entry.status,last());if(had)entry.status.state=State::Stale;return;}if(value.dwCurrentState<SERVICE_STOPPED||value.dwCurrentState>SERVICE_PAUSED){failed(entry.status,ERROR_INVALID_DATA);return;}entry.status={State::Known,statusValue(value),0};}
void serviceDll(const std::u16string& name,Entry& entry,const Cancel& cancel){DWORD e=0;RawValue value;
 {Key key(entry.cleanupError);if(stopped(cancel))e=ERROR_CANCELLED;else e=static_cast<DWORD>(RegOpenKeyExW(HKEY_LOCAL_MACHINE,(L"SYSTEM\\CurrentControlSet\\Services\\"+wide(name)+L"\\Parameters").c_str(),0,KEY_QUERY_VALUE,&key.value));
  if(!e){for(unsigned attempt=0;attempt<3;++attempt){if(stopped(cancel)){e=ERROR_CANCELLED;break;}DWORD type=0,needed=0;e=static_cast<DWORD>(RegQueryValueExW(key.value,L"ServiceDll",nullptr,&type,nullptr,&needed));if(e)break;if(needed>maxDllBytes){e=ERROR_FILE_TOO_LARGE;break;}Bytes bytes(std::max<DWORD>(needed,1));DWORD actual=needed,actualType=0;e=static_cast<DWORD>(RegQueryValueExW(key.value,L"ServiceDll",nullptr,&actualType,bytes.data(),&actual));if(e==ERROR_MORE_DATA){e=ERROR_RETRY;continue;}if(e)break;if(actual>needed||actualType!=type){e=ERROR_RETRY;continue;}bytes.resize(actual);value={type,std::move(bytes)};e=0;break;}}
 }
 if(e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND){entry.serviceDll.state=State::Empty;entry.serviceDllText.state=State::Empty;return;}if(e){failed(entry.serviceDll,e);failed(entry.serviceDllText,e);return;}entry.serviceDll={State::Known,value,0};
 if(value.type!=REG_SZ&&value.type!=REG_EXPAND_SZ){failed(entry.serviceDllText,ERROR_DATATYPE_MISMATCH);entry.serviceDllText.state=State::Unsupported;return;}
 if(value.bytes.size()<2||value.bytes.size()%2){failed(entry.serviceDllText,ERROR_INVALID_DATA);return;}const auto count=value.bytes.size()/2;std::u16string text;for(std::size_t n=0;n<count;++n){std::uint16_t c=0;std::memcpy(&c,value.bytes.data()+n*2,2);if(!c){if(n+1!=count){failed(entry.serviceDllText,ERROR_INVALID_DATA);return;}entry.serviceDllText={State::Known,std::move(text),0};return;}text.push_back(static_cast<char16_t>(c));}failed(entry.serviceDllText,ERROR_INVALID_DATA);
}
void number(Bytes& b,std::uint32_t n){for(unsigned k=0;k<4;++k){b.push_back(static_cast<std::uint8_t>(n&255));n>>=8;}}
void string(Bytes& b,const std::u16string& s){number(b,static_cast<std::uint32_t>(s.size()));for(auto c:s){b.push_back(static_cast<std::uint8_t>(c&255));b.push_back(static_cast<std::uint8_t>(c>>8));}}
void canonical(Entry& entry){auto& raw=std::get<startup_core::ServiceState>(entry.snapshot.raw);raw.start=startType(entry.startType.value).value_or(static_cast<startup_core::Start>(255));raw.delayed=entry.delayedAuto.state==State::Known&&entry.delayedAuto.value!=0;raw.image=entry.binaryPath.value;raw.account=entry.account.value;
 Bytes bytes{1};number(bytes,entry.serviceType.value);number(bytes,entry.errorControl.value);number(bytes,entry.tag.value);string(bytes,entry.displayName.value);string(bytes,entry.loadOrderGroup.value);number(bytes,static_cast<std::uint32_t>(entry.dependencies.value.size()));for(const auto& dependency:entry.dependencies.value)string(bytes,dependency);number(bytes,static_cast<std::uint32_t>(entry.launchProtection.state));number(bytes,entry.launchProtection.value);number(bytes,static_cast<std::uint32_t>(entry.serviceDll.state));number(bytes,entry.serviceDll.value.type);number(bytes,static_cast<std::uint32_t>(entry.serviceDll.value.bytes.size()));bytes.insert(bytes.end(),entry.serviceDll.value.bytes.begin(),entry.serviceDll.value.bytes.end());raw.configuration=std::move(bytes);
}
void assess(Entry& entry){
 if(!entry.configComplete)return;entry.snapshot.state=State::Known;const auto consider=[&](State state,std::uint32_t e){if(state!=State::Known&&state!=State::Empty){entry.snapshot.state=State::Partial;if(!entry.error)entry.error=e?e:ERROR_INVALID_DATA;}};
 consider(entry.description.state,entry.description.error);consider(entry.delayedAuto.state,entry.delayedAuto.error);consider(entry.launchProtection.state,entry.launchProtection.error);consider(entry.status.state,entry.status.error);consider(entry.serviceDllText.state,entry.serviceDllText.error);
 entry.safety.ordinaryService=ordinary(entry.serviceType.value);entry.safety.protectedTarget=entry.launchProtection.state==State::Known&&entry.launchProtection.value!=SERVICE_LAUNCH_PROTECTED_NONE;
 if(!entry.safety.ordinaryService||!startType(entry.startType.value)||entry.startType.value==SERVICE_BOOT_START||entry.startType.value==SERVICE_SYSTEM_START){entry.snapshot.state=State::Unsupported;if(!entry.error)entry.error=ERROR_NOT_SUPPORTED;}
 if(entry.status.state==State::Known&&entry.status.value.type!=entry.serviceType.value){entry.snapshot.state=State::Stale;entry.error=ERROR_RETRY;}
 // This provider makes no publisher/criticality claim. Even complete config
 // and an unprotected state cannot make an ordinary service action-eligible.
 entry.safety.assessment=State::Pending;entry.safety.verifiedNonMicrosoft=false;entry.ownership=Ownership::Unknown;canonical(entry);
}
void readConfiguration(SC_HANDLE handle,const std::u16string& name,Entry& entry,const Cancel& cancel){
 const auto e=baseConfig(handle,entry,cancel);
 if(e){entry.error=e;entry.snapshot.state=failureState(e);return;}
 optionalConfig(handle,SERVICE_CONFIG_DELAYED_AUTO_START_INFO,entry.delayedAuto,cancel);
 optionalConfig(handle,SERVICE_CONFIG_LAUNCH_PROTECTED,entry.launchProtection,cancel);
 description(handle,entry,cancel);
 status(handle,entry,cancel);
 if(entry.serviceType.value&SERVICE_WIN32_SHARE_PROCESS)serviceDll(name,entry,cancel);
 else{entry.serviceDll.state=State::Empty;entry.serviceDllText.state=State::Empty;}
}
Entry observeConfiguration(SC_HANDLE handle,const std::u16string& name,const Cancel& cancel){
 Entry entry;entry.snapshot.id=startup_core::ServiceId{u"",name};
 entry.snapshot.raw=startup_core::ServiceState{};
 readConfiguration(handle,name,entry,cancel);
 assess(entry);
 if(entry.cleanupError){entry.snapshot.state=State::Partial;if(!entry.error)entry.error=entry.cleanupError;}
 return entry;
}
Entry readOne(SC_HANDLE manager,const std::u16string& name,const std::u16string& display,const SERVICE_STATUS_PROCESS* initial,const Cancel& cancel){Entry entry;entry.snapshot.id=startup_core::ServiceId{u"",name};startup_core::ServiceState empty;empty.start=static_cast<startup_core::Start>(255);entry.snapshot.raw=std::move(empty);entry.displayName={State::Known,display,0};if(initial)entry.status={State::Known,statusValue(*initial),0};
 {Handle handle(entry.cleanupError);
  if(initial&&!ordinary(initial->dwServiceType)){entry.snapshot.state=State::Unsupported;entry.error=ERROR_NOT_SUPPORTED;}
  else if(stopped(cancel)){entry.snapshot.state=State::Partial;entry.error=ERROR_CANCELLED;}
  else if(!(handle.value=OpenServiceW(manager,wide(name).c_str(),SERVICE_QUERY_CONFIG|SERVICE_QUERY_STATUS))){entry.error=last();entry.snapshot.state=failureState(entry.error);}
  else readConfiguration(handle.value,name,entry,cancel);
 }
 assess(entry);if(entry.cleanupError){entry.snapshot.state=State::Partial;if(!entry.error)entry.error=entry.cleanupError;}return entry;
}
void scan(Result& out,const Cancel& cancel){if(stopped(cancel)){stop(out);return;}Handle manager(out.cleanupError);manager.value=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT|SC_MANAGER_ENUMERATE_SERVICE);if(!manager.value){error(out,last());return;}
 Bytes bytes(64*1024);DWORD resume=0;std::set<std::u16string> seen;for(std::size_t page=0;page<maxPages;++page){if(stopped(cancel)){stop(out);return;}const DWORD prior=resume;DWORD needed=0,count=0;const BOOL ok=EnumServicesStatusExW(manager.value,SC_ENUM_PROCESS_INFO,SERVICE_WIN32,SERVICE_STATE_ALL,bytes.data(),static_cast<DWORD>(bytes.size()),&needed,&count,&resume,nullptr);const DWORD e=ok?0:last();if(!ok&&e!=ERROR_MORE_DATA){error(out,e);return;}
  if(count>bytes.size()/sizeof(ENUM_SERVICE_STATUS_PROCESSW)||count>maxServices-out.entries.size()){error(out,ERROR_FILE_TOO_LARGE);return;}
  for(DWORD n=0;n<count;++n){if(stopped(cancel)){stop(out);return;}ENUM_SERVICE_STATUS_PROCESSW value{};std::memcpy(&value,bytes.data()+static_cast<std::size_t>(n)*sizeof(value),sizeof(value));std::u16string name,display;if(!boundedText(bytes,value.lpServiceName,name,false)||!validName(name)||!boundedText(bytes,value.lpDisplayName,display)){error(out,ERROR_INVALID_DATA);return;}if(!seen.insert(name).second){error(out,ERROR_RETRY);out.state=State::Stale;return;}
   auto entry=readOne(manager.value,name,display,&value.ServiceStatusProcess,cancel);if(entry.error&&!out.error)out.error=entry.error;if(entry.cleanupError&&!out.cleanupError)out.cleanupError=entry.cleanupError;if(entry.error==ERROR_CANCELLED){stop(out);return;}out.entries.push_back(std::move(entry));}
  if(ok)return;if(!count&&resume==prior){if(bytes.size()>=maxEnumBytes){error(out,ERROR_RETRY);return;}const auto grown=std::max<std::size_t>(bytes.size()*2,needed);bytes.resize(std::min(maxEnumBytes,grown));}else if(resume==prior){error(out,ERROR_RETRY);return;}
 }error(out,ERROR_MORE_DATA);
}
void finish(Result& out){if(out.cancelled){out.state=State::Partial;return;}if(out.cleanupError||out.error){if(out.state==State::Known)out.state=out.entries.empty()?State::Failed:State::Partial;return;}for(const auto& e:out.entries)if(e.snapshot.state!=State::Known){out.state=State::Partial;return;}if(out.entries.empty()&&out.state==State::Known)out.state=State::Empty;}
}
Result enumerate(const Cancel& cancel){Result out;out.state=State::Known;try{scan(out,cancel);}catch(const std::bad_alloc&){error(out,ERROR_NOT_ENOUGH_MEMORY);}catch(...){error(out,ERROR_UNHANDLED_EXCEPTION);}finish(out);return out;}
Result inspect(const startup_core::ServiceId& id,const Cancel& cancel){Result out;out.state=State::Known;try{
 if(!id.machine.empty()||!validName(id.key)){error(out,ERROR_INVALID_NAME);return out;}if(stopped(cancel)){stop(out);return out;}
 {Handle manager(out.cleanupError);manager.value=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);if(!manager.value)error(out,last());else{auto entry=readOne(manager.value,id.key,u"",nullptr,cancel);if(entry.cleanupError&&!out.cleanupError)out.cleanupError=entry.cleanupError;if(entry.error==ERROR_CANCELLED)stop(out);else if(entry.error==ERROR_SERVICE_DOES_NOT_EXIST){out.state=State::Empty;out.error=entry.error;}else{out.error=entry.error;out.entries.push_back(std::move(entry));}}}
 }catch(const std::bad_alloc&){error(out,ERROR_NOT_ENOUGH_MEMORY);}catch(...){error(out,ERROR_UNHANDLED_EXCEPTION);}finish(out);return out;}

StartupResult configureStartup(const startup_core::ReviewPlan& requested,const Authorize& authorize,
 const std::function<bool()>& prepare,const std::function<bool()>& commit,const Cancel& cancel){
 using namespace startup_core;
 StartupResult result;
 const auto fail=[&](StartupOutcome outcome,DWORD code){
  result.outcome=outcome;
  result.error=code;
 };
 const auto run=[&]{
  const auto* id=std::get_if<ServiceId>(&requested.expected.id);
  const auto* original=std::get_if<ServiceState>(&requested.expected.raw);
  const auto* target=std::get_if<ServiceState>(&requested.intended);
  if(!id||!id->machine.empty()||!validName(id->key)||!original||!target||
     !authorize||!prepare||!commit||!requested.requiresDurableRecovery||
     (original->delayed&&original->start!=Start::Automatic)){
   fail(StartupOutcome::Refused,ERROR_INVALID_PARAMETER);return;
  }
  if(stopped(cancel)){fail(StartupOutcome::Cancelled,ERROR_CANCELLED);return;}
  Handle manager(result.cleanupError);
  manager.value=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
  if(!manager.value){fail(StartupOutcome::Refused,last());return;}
  const auto reviewed=readOne(manager.value,id->key,u"",nullptr,cancel);
  if(reviewed.snapshot.state!=State::Known){
   fail(reviewed.error==ERROR_CANCELLED?StartupOutcome::Cancelled:StartupOutcome::Refused,
     reviewed.error?reviewed.error:ERROR_INVALID_DATA);return;
  }
  if(!sameSnapshot(reviewed.snapshot,requested.expected)){
   fail(StartupOutcome::Conflict,ERROR_REVISION_MISMATCH);return;
  }
  const auto eligible=[&](const Entry& entry){
   return entry.snapshot.state==State::Known&&entry.safety.ordinaryService&&
    !entry.safety.protectedTarget&&entry.errorControl.value<SERVICE_ERROR_SEVERE&&
    (!target->delayed||entry.loadOrderGroup.value.empty());
  };
  if(!eligible(reviewed)){fail(StartupOutcome::Refused,ERROR_ACCESS_DENIED);return;}
  const auto decision=plan(reviewed.snapshot,requested.action,requested.intended,authorize(reviewed)).decision;
  if(decision==Decision::NoChange){
   result.observed=reviewed.snapshot;fail(StartupOutcome::Unchanged,0);return;
  }
  if(decision!=Decision::Reviewable){fail(StartupOutcome::Refused,ERROR_ACCESS_DENIED);return;}
  if(stopped(cancel)||!prepare()){fail(StartupOutcome::Cancelled,ERROR_CANCELLED);return;}
  Handle service(result.cleanupError);
  service.value=OpenServiceW(manager.value,wide(id->key).c_str(),SERVICE_QUERY_CONFIG|SERVICE_QUERY_STATUS|SERVICE_CHANGE_CONFIG);
  if(!service.value){fail(StartupOutcome::Refused,last());return;}
  const auto current=observeConfiguration(service.value,id->key,cancel);
  if(current.snapshot.state!=State::Known){
   fail(current.error==ERROR_CANCELLED?StartupOutcome::Cancelled:StartupOutcome::Refused,
    current.error?current.error:ERROR_INVALID_DATA);return;
  }
  if(!sameSnapshot(current.snapshot,requested.expected)){
   fail(StartupOutcome::Conflict,ERROR_REVISION_MISMATCH);return;
  }
  if(!eligible(current)||plan(current.snapshot,requested.action,requested.intended,authorize(current)).decision!=Decision::Reviewable){
   fail(StartupOutcome::Refused,ERROR_ACCESS_DENIED);return;
  }
  if(stopped(cancel)||!commit()){fail(StartupOutcome::Cancelled,ERROR_CANCELLED);return;}
  const auto fresh=observeConfiguration(service.value,id->key,{});
  if(!sameSnapshot(fresh.snapshot,requested.expected)){
   fail(fresh.error==ERROR_CANCELLED?StartupOutcome::Cancelled:StartupOutcome::Conflict,
    fresh.error?fresh.error:ERROR_REVISION_MISMATCH);return;
  }
  Snapshot lastVerified=fresh.snapshot;
  for(unsigned step=0;step<2;++step){
   const auto& prior=std::get<ServiceState>(lastVerified.raw);
   auto intended=nextStartup(prior,*target);
   const bool writeStart=intended.start!=prior.start;
   BOOL changed=FALSE;
   result.attempted=true;
   if(writeStart){
    const DWORD native=target->start==Start::Automatic?SERVICE_AUTO_START:
     target->start==Start::Manual?SERVICE_DEMAND_START:SERVICE_DISABLED;
    changed=ChangeServiceConfigW(service.value,SERVICE_NO_CHANGE,native,SERVICE_NO_CHANGE,
      nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr);
   }else{
    SERVICE_DELAYED_AUTO_START_INFO delayed{target->delayed?TRUE:FALSE};
    changed=ChangeServiceConfig2W(service.value,SERVICE_CONFIG_DELAYED_AUTO_START_INFO,&delayed);
   }
   const DWORD writeError=changed?0:last();
   const auto after=observeConfiguration(service.value,id->key,{});
   if(after.snapshot.state!=State::Known){
    fail(StartupOutcome::Unverified,after.error?after.error:writeError?writeError:ERROR_INVALID_DATA);return;
   }
   result.observed=after.snapshot;
   auto expected=lastVerified;expected.raw=std::move(intended);
   if(sameSnapshot(after.snapshot,expected)){
    if(after.snapshot.raw==requested.intended){fail(StartupOutcome::Verified,writeError);return;}
    lastVerified=after.snapshot;
    if(writeError){fail(StartupOutcome::Partial,writeError);return;}
   }else if(sameSnapshot(after.snapshot,lastVerified)){
    fail(sameSnapshot(lastVerified,requested.expected)?StartupOutcome::Unchanged:StartupOutcome::Partial,
      writeError?writeError:ERROR_WRITE_FAULT);return;
   }else{
    fail(StartupOutcome::Unverified,writeError?writeError:ERROR_REVISION_MISMATCH);return;
   }
  }
  fail(StartupOutcome::Partial,ERROR_WRITE_FAULT);
 };
 try{run();}
 catch(const std::bad_alloc&){fail(result.attempted?StartupOutcome::Unverified:StartupOutcome::Refused,ERROR_NOT_ENOUGH_MEMORY);}
 catch(...){fail(result.attempted?StartupOutcome::Unverified:StartupOutcome::Refused,ERROR_UNHANDLED_EXCEPTION);}
 if(result.cleanupError){
  if(result.attempted)result.outcome=StartupOutcome::Unverified;
  else if(result.outcome==StartupOutcome::Unchanged)result.outcome=StartupOutcome::Refused;
  if(!result.error)result.error=result.cleanupError;
 }
 return result;
}
}
