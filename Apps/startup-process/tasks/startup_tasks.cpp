#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <taskschd.h>
#include <oleauto.h>
#include <bcrypt.h>
#include "startup_tasks.hpp"
#include "task_path.hpp"
#include <algorithm>
#include <new>
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"oleaut32.lib")
#pragma comment(lib,"taskschd.lib")
#pragma comment(lib,"uuid.lib")
#pragma comment(lib,"bcrypt.lib")
namespace startup_tasks {
namespace {
constexpr std::size_t maxTaskText=4*1024*1024,maxAllText=16*1024*1024;
template<class T>struct Com {T* p=nullptr;Com()=default;Com(const Com&)=delete;Com& operator=(const Com&)=delete;~Com(){if(p)p->Release();}T* operator->()const{return p;}T** out(){return &p;}};
struct Bstr {BSTR p=nullptr;Bstr()=default;explicit Bstr(const std::u16string& s){p=SysAllocStringLen(reinterpret_cast<const OLECHAR*>(s.data()),static_cast<UINT>(s.size()));if(!p)throw std::bad_alloc();}Bstr(const Bstr&)=delete;Bstr& operator=(const Bstr&)=delete;~Bstr(){SysFreeString(p);}};
struct Apartment {bool owned=false;~Apartment(){if(owned)CoUninitialize();}};
struct Fault {HRESULT code;};
void check(HRESULT hr){if(FAILED(hr))throw Fault{hr};}
template<class T>void checkObject(HRESULT hr,const Com<T>& object){check(hr);if(!object.p)throw Fault{E_POINTER};}
void poll(const Cancel& cancel){if(cancel&&cancel())throw Fault{HRESULT_FROM_WIN32(ERROR_CANCELLED)};}
std::u16string text(BSTR p,std::size_t limit,std::size_t& budget){const auto length=p?SysStringLen(p):0;if(length>limit||length>budget)throw Fault{HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE)};budget-=length;std::u16string result;result.reserve(length);for(UINT i=0;i<length;++i)result.push_back(static_cast<char16_t>(p[i]));return result;}
template<class Getter>std::u16string get(Getter getter,std::size_t limit,std::size_t& budget){Bstr value;check(getter(&value.p));return text(value.p,limit,budget);}
bool equalPath(const std::u16string& a,const std::u16string& b){return CompareStringOrdinal(reinterpret_cast<LPCWCH>(a.data()),static_cast<int>(a.size()),reinterpret_cast<LPCWCH>(b.data()),static_cast<int>(b.size()),TRUE)==CSTR_EQUAL;}
std::u16string parent(const std::u16string& path){const auto i=path.find_last_of(u'\\');return i==0?u"\\":path.substr(0,i);}
std::u16string leaf(const std::u16string& path){return path.substr(path.find_last_of(u'\\')+1);}
void number(std::u16string& out,std::uint32_t n){out.push_back(static_cast<char16_t>(n));out.push_back(static_cast<char16_t>(n>>16));}
void field(std::u16string& out,const std::u16string& text){number(out,static_cast<std::uint32_t>(text.size()));out+=text;}
std::u16string principalBytes(const Principal& p){std::u16string out=u"principal-v1";field(out,p.id);field(out,p.user);field(out,p.group);number(out,static_cast<std::uint32_t>(p.logonType));number(out,static_cast<std::uint32_t>(p.runLevel));return out;}
std::u16string triggerBytes(const Trigger& t){std::u16string out=u"trigger-v1";number(out,static_cast<std::uint32_t>(t.type));number(out,t.enabled?1:0);field(out,t.id);field(out,t.start);field(out,t.end);field(out,t.logonUser);return out;}
Error revision(const Entry& e,std::array<std::uint8_t,32>& output){const auto& raw=std::get<startup_core::TaskState>(e.snapshot.raw);std::u16string canonical=u"Waymark-task-observation-v1";field(canonical,std::get<startup_core::TaskId>(e.snapshot.id).path);field(canonical,raw.xml);number(canonical,raw.enabled?1:0);field(canonical,raw.principal);number(canonical,static_cast<std::uint32_t>(raw.triggers.size()));for(const auto& t:raw.triggers)field(canonical,t);number(canonical,static_cast<std::uint32_t>(e.actions.size()));for(const auto& a:e.actions){number(canonical,static_cast<std::uint32_t>(a.type));for(const auto* value:{&a.id,&a.path,&a.arguments,&a.workingDirectory,&a.classId,&a.data})field(canonical,*value);}
 startup_core::Bytes bytes;bytes.reserve(canonical.size()*2);for(auto c:canonical){bytes.push_back(static_cast<BYTE>(c));bytes.push_back(static_cast<BYTE>(c>>8));}BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;auto status=BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0);if(status>=0)status=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0);if(status>=0)status=BCryptHashData(hash,bytes.data(),static_cast<ULONG>(bytes.size()),0);if(status>=0)status=BCryptFinishHash(hash,output.data(),static_cast<ULONG>(output.size()),0);if(hash){const auto cleanup=BCryptDestroyHash(hash);if(status>=0)status=cleanup;}if(alg){const auto cleanup=BCryptCloseAlgorithmProvider(alg,0);if(status>=0)status=cleanup;}return status<0?Error{static_cast<std::uint32_t>(status),ErrorKind::NtStatus}:Error{};
}
State failureState(HRESULT hr){return hr==E_ACCESSDENIED?State::Denied:hr==HRESULT_FROM_WIN32(ERROR_RETRY)||hr==HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH)?State::Stale:State::Partial;}
void rowError(Entry& e,HRESULT hr,State state=State::Partial){e.error={static_cast<std::uint32_t>(hr),ErrorKind::HResult};e.snapshot.state=state==State::Partial?failureState(hr):state;e.rawComplete=false;}
Entry readOne(IRegisteredTask* task,const std::u16string& expectedParent,const Cancel& cancel,bool enumerating=false){Entry e;e.snapshot.id=startup_core::TaskId{u"",u""};e.snapshot.raw=startup_core::TaskState{};std::size_t budget=maxTaskText;
 try{poll(cancel);auto path=get([&](BSTR* p){return task->get_Path(p);},maxPathChars,budget);e.snapshot.id=startup_core::TaskId{u"",path};if(!canonicalPath(path)||!equalPath(parent(path),expectedParent))throw Fault{HRESULT_FROM_WIN32(ERROR_INVALID_DATA)};
 VARIANT_BOOL enabled=VARIANT_FALSE;check(task->get_Enabled(&enabled));if(enabled!=VARIANT_TRUE&&enabled!=VARIANT_FALSE)throw Fault{HRESULT_FROM_WIN32(ERROR_INVALID_DATA)};auto& raw=std::get<startup_core::TaskState>(e.snapshot.raw);raw.enabled=enabled==VARIANT_TRUE;raw.canRestoreWithoutSecret=false;
 Com<ITaskDefinition> definition;checkObject(task->get_Definition(definition.out()),definition);raw.xml=get([&](BSTR* p){return definition->get_XmlText(p);},maxXmlChars,budget);if(raw.xml.empty()||raw.xml.find(u'\0')!=raw.xml.npos)throw Fault{HRESULT_FROM_WIN32(ERROR_INVALID_DATA)};
 Com<IPrincipal> principal;checkObject(definition->get_Principal(principal.out()),principal);e.principal.id=get([&](BSTR* p){return principal->get_Id(p);},maxFieldChars,budget);e.principal.user=get([&](BSTR* p){return principal->get_UserId(p);},maxFieldChars,budget);e.principal.group=get([&](BSTR* p){return principal->get_GroupId(p);},maxFieldChars,budget);TASK_LOGON_TYPE logon{};TASK_RUNLEVEL_TYPE run{};check(principal->get_LogonType(&logon));check(principal->get_RunLevel(&run));if(logon<TASK_LOGON_NONE||logon>TASK_LOGON_INTERACTIVE_TOKEN_OR_PASSWORD||(run!=TASK_RUNLEVEL_LUA&&run!=TASK_RUNLEVEL_HIGHEST))throw Fault{HRESULT_FROM_WIN32(ERROR_INVALID_DATA)};e.principal.logonType=logon;e.principal.runLevel=run;raw.principal=principalBytes(e.principal);
 Com<ITriggerCollection> triggers;checkObject(definition->get_Triggers(triggers.out()),triggers);LONG count=0;check(triggers->get_Count(&count));if(count<0||static_cast<std::size_t>(count)>maxTriggers)throw Fault{HRESULT_FROM_WIN32(ERROR_MORE_DATA)};
 for(LONG index=1;index<=count;++index){poll(cancel);Com<ITrigger> trigger;checkObject(triggers->get_Item(index,trigger.out()),trigger);Trigger value;TASK_TRIGGER_TYPE2 type{};check(trigger->get_Type(&type));value.type=type;value.id=get([&](BSTR* p){return trigger->get_Id(p);},maxFieldChars,budget);value.start=get([&](BSTR* p){return trigger->get_StartBoundary(p);},maxFieldChars,budget);value.end=get([&](BSTR* p){return trigger->get_EndBoundary(p);},maxFieldChars,budget);VARIANT_BOOL on=VARIANT_FALSE;check(trigger->get_Enabled(&on));if(on!=VARIANT_TRUE&&on!=VARIANT_FALSE)throw Fault{HRESULT_FROM_WIN32(ERROR_INVALID_DATA)};value.enabled=on==VARIANT_TRUE;if(type==TASK_TRIGGER_LOGON){e.hasLogonTrigger=true;Com<ILogonTrigger> logonTrigger;checkObject(trigger->QueryInterface(IID_ILogonTrigger,reinterpret_cast<void**>(logonTrigger.out())),logonTrigger);value.logonUser=get([&](BSTR* p){return logonTrigger->get_UserId(p);},maxFieldChars,budget);}raw.triggers.push_back(triggerBytes(value));e.triggers.push_back(std::move(value));}
 Com<IActionCollection> actions;checkObject(definition->get_Actions(actions.out()),actions);check(actions->get_Count(&count));if(count<0||static_cast<std::size_t>(count)>maxActions)throw Fault{HRESULT_FROM_WIN32(ERROR_MORE_DATA)};
 for(LONG index=1;index<=count;++index){poll(cancel);Com<IAction> action;checkObject(actions->get_Item(index,action.out()),action);Action value;TASK_ACTION_TYPE type{};check(action->get_Type(&type));value.type=type;value.id=get([&](BSTR* p){return action->get_Id(p);},maxFieldChars,budget);if(type==TASK_ACTION_EXEC){Com<IExecAction> exec;checkObject(action->QueryInterface(IID_IExecAction,reinterpret_cast<void**>(exec.out())),exec);value.path=get([&](BSTR* p){return exec->get_Path(p);},maxFieldChars,budget);value.arguments=get([&](BSTR* p){return exec->get_Arguments(p);},maxFieldChars,budget);value.workingDirectory=get([&](BSTR* p){return exec->get_WorkingDirectory(p);},maxFieldChars,budget);}else if(type==TASK_ACTION_COM_HANDLER){Com<IComHandlerAction> handler;checkObject(action->QueryInterface(IID_IComHandlerAction,reinterpret_cast<void**>(handler.out())),handler);value.classId=get([&](BSTR* p){return handler->get_ClassId(p);},maxFieldChars,budget);value.data=get([&](BSTR* p){return handler->get_Data(p);},maxFieldChars,budget);}else{e.actions.push_back(std::move(value));throw Fault{E_NOTIMPL};}e.actions.push_back(std::move(value));}
 poll(cancel);if(enumerating&&!e.hasLogonTrigger){e.rawComplete=true;return e;}
 e.error=revision(e,e.snapshot.revision);if(e.error.code){e.snapshot.state=State::Partial;return e;}e.rawComplete=true;e.snapshot.state=State::Known;
 }catch(const Fault& fault){rowError(e,fault.code);}return e;
}
Entry observe(ITaskFolder* folder,IRegisteredTask* task,const std::u16string& folderPath,const Cancel& cancel,bool enumerating=false){auto first=readOne(task,folderPath,cancel,enumerating);if(!first.rawComplete||(enumerating&&!first.hasLogonTrigger))return first;try{poll(cancel);const auto path=std::get<startup_core::TaskId>(first.snapshot.id).path;Bstr name(leaf(path));Com<IRegisteredTask> current;checkObject(folder->GetTask(name.p,current.out()),current);const auto after=readOne(current.p,folderPath,cancel);if(!after.rawComplete||!startup_core::sameSnapshot(first.snapshot,after.snapshot)){rowError(first,HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH),State::Stale);if(after.error.code)first.error=after.error;}}catch(const Fault& f){rowError(first,f.code,State::Stale);}return first;}
void problem(Result& r,const std::u16string& folder,Error error){if(!r.error.code)r.error=error;try{r.issues.push_back({folder,error});}catch(...){/* Original error survives an exhausted diagnostic allocation. */}r.state=(!r.entries.empty()||r.foldersVisited)?State::Partial:error.code==static_cast<std::uint32_t>(E_ACCESSDENIED)?State::Denied:error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_CANCELLED))?State::Partial:State::Failed;if(error.kind==ErrorKind::HResult&&error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_CANCELLED)))r.cancelled=true;}
VARIANT indexVariant(LONG index){VARIANT value{};value.vt=VT_I4;value.lVal=index;return value;}
struct Scan {Result& result;const Cancel& cancel;std::vector<std::u16string> seen;std::size_t retained=0,retainedXml=0;};
std::size_t textSize(const Entry& entry){const auto& raw=std::get<startup_core::TaskState>(entry.snapshot.raw);std::size_t n=raw.xml.size()+raw.principal.size();for(const auto& t:raw.triggers)n+=t.size();for(const auto& a:entry.actions)for(const auto* s:{&a.id,&a.path,&a.arguments,&a.workingDirectory,&a.classId,&a.data})n+=s->size();return n;}
void append(Scan& scan,Entry entry,const std::u16string& folder){if(!entry.hasLogonTrigger&&entry.rawComplete)return;const auto size=textSize(entry);const auto xml=std::get<startup_core::TaskState>(entry.snapshot.raw).xml.size();if(size>maxAllText-scan.retained||xml>maxTotalXmlChars-scan.retainedXml)throw Fault{HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE)};if(entry.rawComplete)for(const auto& previous:scan.result.entries)if(equalPath(std::get<startup_core::TaskId>(entry.snapshot.id).path,std::get<startup_core::TaskId>(previous.snapshot.id).path)){rowError(entry,HRESULT_FROM_WIN32(ERROR_DUP_NAME),State::Stale);break;}scan.retained+=size;scan.retainedXml+=xml;const auto error=entry.error;scan.result.entries.push_back(std::move(entry));if(error.code)problem(scan.result,folder,error);else if(!scan.result.error.code)scan.result.state=State::Known;}
void walk(ITaskFolder* folder,const std::u16string& expected,std::size_t depth,Scan& scan){poll(scan.cancel);if(depth>maxDepth||scan.result.foldersVisited>=maxFolders)throw Fault{HRESULT_FROM_WIN32(ERROR_MORE_DATA)};std::size_t budget=maxPathChars;const auto path=get([&](BSTR* p){return folder->get_Path(p);},maxPathChars,budget);if(!canonicalPath(path,true)||!equalPath(path,expected))throw Fault{HRESULT_FROM_WIN32(ERROR_INVALID_DATA)};for(const auto& seen:scan.seen)if(equalPath(path,seen))throw Fault{HRESULT_FROM_WIN32(ERROR_DUP_NAME)};scan.seen.push_back(path);++scan.result.foldersVisited;
 try{Com<IRegisteredTaskCollection> tasks;checkObject(folder->GetTasks(TASK_ENUM_HIDDEN,tasks.out()),tasks);LONG count=0;check(tasks->get_Count(&count));if(count<0||static_cast<std::size_t>(count)>maxTasks-scan.result.tasksVisited)throw Fault{HRESULT_FROM_WIN32(ERROR_MORE_DATA)};for(LONG index=1;index<=count;++index){poll(scan.cancel);++scan.result.tasksVisited;try{Com<IRegisteredTask> task;checkObject(tasks->get_Item(indexVariant(index),task.out()),task);append(scan,observe(folder,task.p,path,scan.cancel,true),path);if(scan.result.cancelled)return;}catch(const Fault& f){problem(scan.result,path,{static_cast<std::uint32_t>(f.code),ErrorKind::HResult});if(scan.result.cancelled)return;}}}catch(const Fault& f){problem(scan.result,path,{static_cast<std::uint32_t>(f.code),ErrorKind::HResult});if(scan.result.cancelled)return;}
 try{Com<ITaskFolderCollection> children;checkObject(folder->GetFolders(0,children.out()),children);LONG count=0;check(children->get_Count(&count));if(count<0||static_cast<std::size_t>(count)>maxFolders-scan.result.foldersVisited)throw Fault{HRESULT_FROM_WIN32(ERROR_MORE_DATA)};for(LONG index=1;index<=count;++index){poll(scan.cancel);try{Com<ITaskFolder> child;checkObject(children->get_Item(indexVariant(index),child.out()),child);std::size_t childBudget=maxPathChars;const auto childPath=get([&](BSTR* p){return child->get_Path(p);},maxPathChars,childBudget);if(!canonicalPath(childPath,true)||!equalPath(parent(childPath),path))throw Fault{HRESULT_FROM_WIN32(ERROR_INVALID_DATA)};walk(child.p,childPath,depth+1,scan);}catch(const Fault& f){problem(scan.result,path,{static_cast<std::uint32_t>(f.code),ErrorKind::HResult});if(scan.result.cancelled)return;}}}catch(const Fault& f){problem(scan.result,path,{static_cast<std::uint32_t>(f.code),ErrorKind::HResult});}
}
bool missing(HRESULT hr){return hr==HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)||hr==HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);}
void absent(Result& result,const startup_core::TaskId& id){Entry entry;entry.snapshot.id=id;entry.snapshot.raw=startup_core::TaskState{false,false,false,u"",u"",{}};entry.snapshot.state=State::Empty;entry.rawComplete=true;result.state=State::Empty;result.entries.push_back(std::move(entry));}
Result execute(const startup_core::TaskId* selected,const Cancel& cancel){Result result;try{poll(cancel);if(selected&&(!selected->machine.empty()||!canonicalPath(selected->path)))throw Fault{E_INVALIDARG};Apartment apartment;const auto initialized=CoInitializeEx(nullptr,COINIT_MULTITHREADED);check(initialized);apartment.owned=true;Com<ITaskService> service;checkObject(CoCreateInstance(CLSID_TaskScheduler,nullptr,CLSCTX_INPROC_SERVER,IID_ITaskService,reinterpret_cast<void**>(service.out())),service);VARIANT empty{};check(service->Connect(empty,empty,empty,empty));VARIANT_BOOL connected=VARIANT_FALSE;check(service->get_Connected(&connected));if(connected!=VARIANT_TRUE)throw Fault{HRESULT_FROM_WIN32(ERROR_NOT_CONNECTED)};poll(cancel);
 const auto path=selected?parent(selected->path):u"\\";Bstr folderName(path);Com<ITaskFolder> folder;const auto folderResult=service->GetFolder(folderName.p,folder.out());if(selected&&missing(folderResult)){absent(result,*selected);return result;}checkObject(folderResult,folder);result.state=State::Empty;Scan scan{result,cancel,{},0};if(selected){Bstr name(leaf(selected->path));Com<IRegisteredTask> task;const auto taskResult=folder->GetTask(name.p,task.out());if(missing(taskResult)){absent(result,*selected);return result;}checkObject(taskResult,task);++result.tasksVisited;auto entry=observe(folder.p,task.p,path,cancel);if(entry.rawComplete&&!equalPath(std::get<startup_core::TaskId>(entry.snapshot.id).path,selected->path))rowError(entry,HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH),State::Stale);if(entry.rawComplete&&!entry.hasLogonTrigger)rowError(entry,E_NOTIMPL,State::Unsupported);const auto error=entry.error;result.state=entry.snapshot.state;result.entries.push_back(std::move(entry));result.error=error;}else walk(folder.p,u"\\",0,scan);
 }catch(const Fault& f){problem(result,selected?selected->path:u"\\",{static_cast<std::uint32_t>(f.code),ErrorKind::HResult});}catch(const std::bad_alloc&){result.error={static_cast<std::uint32_t>(E_OUTOFMEMORY),ErrorKind::HResult};result.state=State::Partial;}catch(...){result.error={static_cast<std::uint32_t>(E_UNEXPECTED),ErrorKind::HResult};result.state=State::Partial;}
 if(result.error.kind==ErrorKind::HResult&&result.error.code==static_cast<std::uint32_t>(HRESULT_FROM_WIN32(ERROR_CANCELLED)))result.cancelled=true;return result;
}
}
Result enumerate(const Cancel& cancel){return execute(nullptr,cancel);}
Result inspect(const startup_core::TaskId& identity,const Cancel& cancel){return execute(&identity,cancel);}
static ToggleResult transitionTask(const startup_core::Snapshot& reviewed,bool enable,
 const std::function<bool()>& beforeWrite,const Cancel& cancel,bool inspectOnly){
 using namespace startup_core;
 ToggleResult result;
 const auto report=[&](ToggleOutcome outcome,HRESULT code){
  result.outcome=outcome;
  result.error={static_cast<std::uint32_t>(code),ErrorKind::HResult};
 };
 try{
  const auto* id=std::get_if<TaskId>(&reviewed.id);
  const auto* expected=std::get_if<TaskState>(&reviewed.raw);
  if(!id||!id->machine.empty()||!canonicalPath(id->path)||!expected||!expected->present||
     reviewed.state!=State::Known||(!inspectOnly&&!beforeWrite))throw Fault{E_INVALIDARG};
  poll(cancel);
  Apartment apartment;
  check(CoInitializeEx(nullptr,COINIT_MULTITHREADED));apartment.owned=true;
  Com<ITaskService> service;
  checkObject(CoCreateInstance(CLSID_TaskScheduler,nullptr,CLSCTX_INPROC_SERVER,IID_ITaskService,
    reinterpret_cast<void**>(service.out())),service);
  VARIANT empty{};
  check(service->Connect(empty,empty,empty,empty));
  VARIANT_BOOL connected=VARIANT_FALSE;
  check(service->get_Connected(&connected));
  if(connected!=VARIANT_TRUE)throw Fault{HRESULT_FROM_WIN32(ERROR_NOT_CONNECTED)};
  const auto path=parent(id->path);
  Bstr folderName(path), name(leaf(id->path));
  Com<ITaskFolder> folder;
  checkObject(service->GetFolder(folderName.p,folder.out()),folder);
  const auto open=[&](Com<IRegisteredTask>& task){
   checkObject(folder->GetTask(name.p,task.out()),task);
  };
  const auto current=[&](Com<IRegisteredTask>& task,const Cancel& cancelled){
   open(task);
   auto entry=readOne(task.p,path,cancelled);
   if(!entry.rawComplete){
    result.error=entry.error;
    return entry;
   }
   if(!entry.hasLogonTrigger||!(entry.snapshot.id==reviewed.id)){
    rowError(entry,HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH),State::Stale);
    result.error=entry.error;
   }
   return entry;
  };
  Com<IRegisteredTask> initial;
  auto before=current(initial,cancel);
  if(!before.rawComplete||(!inspectOnly&&!sameSnapshot(before.snapshot,reviewed))){
   if(!result.error.code)report(ToggleOutcome::Conflict,HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH));
   else result.outcome=before.error.code==static_cast<DWORD>(HRESULT_FROM_WIN32(ERROR_CANCELLED))?
    ToggleOutcome::Cancelled:before.snapshot.state==State::Stale?ToggleOutcome::Conflict:ToggleOutcome::Refused;
   return result;
  }
  if((inspectOnly&&sameSnapshot(before.snapshot,reviewed))||(!inspectOnly&&expected->enabled==enable)){
   result.observed=std::move(before.snapshot);
   report(ToggleOutcome::Unchanged,S_OK);
   return result;
  }
  // Canonicalize both definitions using a detached Task Scheduler definition.
  // Only the Enabled setting is normalized, and this object is never registered.
  const auto normalize=[&](Entry entry){
   auto& raw=std::get<TaskState>(entry.snapshot.raw);
   Com<ITaskDefinition> definition;
   checkObject(service->NewTask(0,definition.out()),definition);
   Bstr xml(raw.xml);
   check(definition->put_XmlText(xml.p));
   Com<ITaskSettings> settings;
   checkObject(definition->get_Settings(settings.out()),settings);
   check(settings->put_Enabled(VARIANT_TRUE));
   std::size_t budget=maxXmlChars;
   raw.xml=get([&](BSTR* output){return definition->get_XmlText(output);},maxXmlChars,budget);
   if(raw.xml.empty()||raw.xml.find(u'\0')!=raw.xml.npos)throw Fault{HRESULT_FROM_WIN32(ERROR_INVALID_DATA)};
   const auto error=revision(entry,entry.snapshot.revision);
   if(error.code){
    result.error=error;
    throw Fault{E_FAIL};
   }
   return std::move(entry.snapshot);
  };
  auto intended=before;
  if(inspectOnly){
   auto comparable=std::get<TaskState>(before.snapshot.raw);
   comparable.xml=expected->xml;
   comparable.enabled=expected->enabled;
   intended.snapshot.raw=std::move(comparable);
   const auto error=revision(intended,intended.snapshot.revision);
   if(error.code){result.error=error;return result;}
   if(!sameSnapshot(intended.snapshot,reviewed)){
    report(ToggleOutcome::Conflict,HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH));
    return result;
   }
   if(sameSnapshot(normalize(intended),normalize(before))){
    result.observed=std::move(before.snapshot);
    report(ToggleOutcome::Unchanged,S_OK);
    return result;
   }
  }
  std::get<TaskState>(intended.snapshot.raw).enabled=enable;
  const auto target=normalize(std::move(intended));
  poll(cancel);
  if(inspectOnly){
   if(sameSnapshot(target,normalize(before))){
    result.observed=std::move(before.snapshot);
    report(ToggleOutcome::Verified,S_OK);
   }else report(ToggleOutcome::Conflict,HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH));
   return result;
  }
  if(!beforeWrite()){
   report(ToggleOutcome::Cancelled,HRESULT_FROM_WIN32(ERROR_CANCELLED));
   return result;
  }
  Com<IRegisteredTask> writing;
  const auto fresh=current(writing,{});
  if(!fresh.rawComplete||!sameSnapshot(fresh.snapshot,reviewed)){
   report(ToggleOutcome::Conflict,HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH));
   return result;
  }
  result.attempted=true;
  const auto written=writing->put_Enabled(enable?VARIANT_TRUE:VARIANT_FALSE);
  Com<IRegisteredTask> readback;
  const auto after=current(readback,{});
  if(!after.rawComplete){
   result.outcome=ToggleOutcome::Unverified;
   return result;
  }
  result.observed=after.snapshot;
  if(sameSnapshot(target,normalize(after)))report(ToggleOutcome::Verified,written);
  else if(sameSnapshot(reviewed,after.snapshot))
   report(ToggleOutcome::Unchanged,FAILED(written)?written:HRESULT_FROM_WIN32(ERROR_WRITE_FAULT));
  else report(ToggleOutcome::Unverified,FAILED(written)?written:HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH));
 }catch(const Fault& error){
  const auto outcome=result.attempted?ToggleOutcome::Unverified:
   error.code==HRESULT_FROM_WIN32(ERROR_CANCELLED)?ToggleOutcome::Cancelled:
   missing(error.code)?ToggleOutcome::Conflict:ToggleOutcome::Refused;
  if(!result.error.code)report(outcome,error.code);
  else result.outcome=outcome;
 }catch(const std::bad_alloc&){report(result.attempted?ToggleOutcome::Unverified:ToggleOutcome::Refused,E_OUTOFMEMORY);}
 catch(...){report(result.attempted?ToggleOutcome::Unverified:ToggleOutcome::Refused,E_UNEXPECTED);}
 return result;
}
ToggleResult toggle(const startup_core::Snapshot& reviewed,bool enable,const std::function<bool()>& beforeWrite,const Cancel& cancel){
 return transitionTask(reviewed,enable,beforeWrite,cancel,false);
}
ToggleResult inspectToggle(const startup_core::Snapshot& reviewed,bool enable,const Cancel& cancel){
 return transitionTask(reviewed,enable,{},cancel,true);
}
}
