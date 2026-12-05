#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <taskschd.h>
#include <oleauto.h>
#include <bcrypt.h>
#include <cassert>
#include <map>
#include <set>
#include <string>
#include <vector>
namespace task_fixture {
struct Trigger {TASK_TRIGGER_TYPE2 type=TASK_TRIGGER_LOGON;std::wstring id=L"logon",start=L"2026-11-08T00:00:00",end,user=L"FIXTURE\\user";VARIANT_BOOL enabled=VARIANT_TRUE;};
struct Action {TASK_ACTION_TYPE type=TASK_ACTION_EXEC;std::wstring id=L"exec",path=L"C:\\fixture app.exe",arguments=L"-fixture",working=L"C:\\fixture",classId=L"{00000000-0000-0000-0000-000000000001}",data=L"fixture";};
struct Task {std::wstring path=L"\\Fixture",xml=L"<Task><Triggers><LogonTrigger/><BootTrigger/></Triggers></Task>",principalId=L"fixture",user=L"FIXTURE\\user",group;TASK_LOGON_TYPE logon=TASK_LOGON_INTERACTIVE_TOKEN;TASK_RUNLEVEL_TYPE run=TASK_RUNLEVEL_LUA;VARIANT_BOOL enabled=VARIANT_TRUE;std::vector<Trigger> triggers{Trigger{},Trigger{TASK_TRIGGER_BOOT,L"boot",L"",L"",L"",VARIANT_FALSE}};std::vector<Action> actions{Action{}};};
struct Node {std::wstring path=L"\\";std::vector<Task> tasks{Task{}};std::vector<std::size_t> children;};
struct Fixture {std::map<std::string,unsigned> calls;std::string fail,nullObject,mutation;unsigned failAt=1;HRESULT error=E_ACCESSDENIED,init=S_OK;unsigned live=0,apartments=0,reads=0;std::set<BSTR> strings;std::vector<Node> nodes{Node{}};LONG taskCount=-1,folderCount=-1,triggerCount=-1,actionCount=-1;bool connected=true,hashFail=false;unsigned hashFailAt=0;};
inline Fixture f;
inline void reset(){assert(!f.live&&!f.apartments&&f.strings.empty());f=Fixture{};}
inline bool hit(const std::string& name){return ++f.calls[name]==f.failAt&&f.fail==name;}
inline BSTR WINAPI alloc(const OLECHAR* text,UINT length){if(hit("alloc"))return nullptr;auto p=::SysAllocStringLen(text,length);if(p)f.strings.insert(p);return p;}
inline void WINAPI freeString(BSTR p){if(p){assert(f.strings.erase(p));::SysFreeString(p);}}
inline HRESULT string(const std::string& call,const std::wstring& s,BSTR* out){if(hit(call))return f.error;*out=alloc(s.data(),static_cast<UINT>(s.size()));return *out?S_OK:E_OUTOFMEMORY;}
struct Object {std::string kind;std::size_t node=0,item=0,sub=0;Object(std::string k,std::size_t n=0,std::size_t i=0,std::size_t s=0):kind(std::move(k)),node(n),item(i),sub(s){++f.live;}ULONG Release(){assert(f.live);--f.live;delete this;return 0;}Task& task(){return f.nodes.at(node).tasks.at(item);}Trigger& trigger(){return task().triggers.at(sub);}Action& action(){return task().actions.at(sub);}
 HRESULT object(const std::string& call,const std::string& target,Object** out,std::size_t n,std::size_t i=0,std::size_t s=0){if(hit(call))return f.error;if(f.nullObject==call){*out=nullptr;return S_OK;}*out=new Object(target,n,i,s);return S_OK;}
 HRESULT Connect(VARIANT server,VARIANT user,VARIANT domain,VARIANT password){assert(kind=="service"&&server.vt==VT_EMPTY&&user.vt==VT_EMPTY&&domain.vt==VT_EMPTY&&password.vt==VT_EMPTY);return hit("connect")?f.error:S_OK;}
 HRESULT get_Connected(VARIANT_BOOL* out){if(hit("connected"))return f.error;*out=f.connected?VARIANT_TRUE:VARIANT_FALSE;return S_OK;}
 HRESULT GetFolder(BSTR path,Object** out){assert(kind=="service");for(std::size_t n=0;n<f.nodes.size();++n)if(f.nodes[n].path==path)return object("folder","folder",out,n);return HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);}
 HRESULT GetFolders(LONG flags,Object** out){assert(kind=="folder"&&!flags);return object("folders","folders",out,node);}
 HRESULT GetTasks(LONG flags,Object** out){assert(kind=="folder"&&flags==TASK_ENUM_HIDDEN);return object("tasks","tasks",out,node);}
 HRESULT GetTask(BSTR name,Object** out){assert(kind=="folder");for(std::size_t i=0;i<f.nodes[node].tasks.size();++i){const auto& path=f.nodes[node].tasks[i].path;if(path.substr(path.find_last_of(L'\\')+1)==name)return object("task.reopen","task",out,node,i);}return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);}
 HRESULT get_Count(LONG* out){const auto key=kind+".count";if(hit(key))return f.error;if(kind=="tasks")*out=f.taskCount!=-1?f.taskCount:static_cast<LONG>(f.nodes[node].tasks.size());else if(kind=="folders")*out=f.folderCount!=-1?f.folderCount:static_cast<LONG>(f.nodes[node].children.size());else if(kind=="triggers")*out=f.triggerCount!=-1?f.triggerCount:static_cast<LONG>(task().triggers.size());else {assert(kind=="actions");*out=f.actionCount!=-1?f.actionCount:static_cast<LONG>(task().actions.size());}return S_OK;}
 HRESULT get_Item(VARIANT index,Object** out){assert(index.vt==VT_I4&&index.lVal>=1);const auto i=static_cast<std::size_t>(index.lVal-1);if(kind=="tasks")return object("tasks.item","task",out,node,i);assert(kind=="folders");return object("folders.item","folder",out,f.nodes[node].children.at(i));}
 HRESULT get_Item(LONG index,Object** out){assert(index>=1);return object(kind+".item",kind=="triggers"?"trigger":"action",out,node,item,static_cast<std::size_t>(index-1));}
 HRESULT get_Path(BSTR* out){if(kind=="folder")return string("folder.path",f.nodes[node].path,out);if(kind=="task")return string("task.path",task().path,out);assert(kind=="exec");return string("action.path",action().path,out);}
 HRESULT get_Enabled(VARIANT_BOOL* out){const auto call=kind=="task"?"task.enabled":"trigger.enabled";if(hit(call))return f.error;*out=kind=="task"?task().enabled:trigger().enabled;if(kind=="task"&&f.mutation=="enabled"&&f.calls[call]>1)*out=*out==VARIANT_TRUE?VARIANT_FALSE:VARIANT_TRUE;return S_OK;}
 HRESULT get_Definition(Object** out){++f.reads;return object("definition","definition",out,node,item);}
 std::wstring detachedXml;
 static void setXmlEnabled(std::wstring& xml,VARIANT_BOOL value){
  const auto start=xml.find(L"<Enabled>");
  if(start!=xml.npos){const auto end=xml.find(L"</Enabled>",start);assert(end!=xml.npos);xml.replace(start+9,end-start-9,value==VARIANT_TRUE?L"true":L"false");}
 }
 HRESULT NewTask(DWORD flags,Object** out){assert(kind=="service"&&!flags);return object("new.task","detached",out,0);}
 HRESULT put_XmlText(BSTR input){assert(kind=="detached");if(hit("detached.load"))return f.error;detachedXml=input;return S_OK;}
 HRESULT get_Settings(Object** out){
  assert(kind=="detached");
  const auto hr=object("detached.settings","settings",out,0);
  if(SUCCEEDED(hr)&&*out)(*out)->detachedOwner=this;
  return hr;
 }
 Object* detachedOwner=nullptr;
 HRESULT put_Enabled(VARIANT_BOOL value){
  assert(value==VARIANT_FALSE||value==VARIANT_TRUE);
  if(kind=="settings"){if(hit("detached.enabled"))return f.error;setXmlEnabled(detachedOwner->detachedXml,value);return S_OK;}
  assert(kind=="task");
  if(hit("task.put_enabled"))return f.error;
  task().enabled=value;
  setXmlEnabled(task().xml,value);
  if(f.mutation=="after-write")task().actions.front().arguments=L"replacement";
  return S_OK;
 }
 HRESULT get_XmlText(BSTR* out){if(kind=="detached")return string("detached.xml",detachedXml,out);return string("xml",task().xml+(f.mutation=="xml"&&f.reads>1?L" ":L""),out);}
 HRESULT get_Principal(Object** out){return object("principal","principal",out,node,item);}
 HRESULT get_Triggers(Object** out){return object("triggers","triggers",out,node,item);}
 HRESULT get_Actions(Object** out){return object("actions","actions",out,node,item);}
 HRESULT get_Id(BSTR* out){return string(kind+".id",kind=="principal"?task().principalId:kind=="trigger"?trigger().id:action().id,out);}
 HRESULT get_UserId(BSTR* out){return string(kind+".user",(kind=="principal"?task().user:trigger().user)+(f.mutation=="principal"&&f.reads>1?L"changed":L""),out);}
 HRESULT get_GroupId(BSTR* out){return string("principal.group",task().group,out);}
 HRESULT get_LogonType(TASK_LOGON_TYPE* out){if(hit("principal.logon"))return f.error;*out=task().logon;return S_OK;}
 HRESULT get_RunLevel(TASK_RUNLEVEL_TYPE* out){if(hit("principal.run"))return f.error;*out=task().run;return S_OK;}
 HRESULT get_Type(TASK_TRIGGER_TYPE2* out){if(hit("trigger.type"))return f.error;*out=trigger().type;return S_OK;}
 HRESULT get_Type(TASK_ACTION_TYPE* out){if(hit("action.type"))return f.error;*out=action().type;return S_OK;}
 HRESULT get_StartBoundary(BSTR* out){return string("trigger.start",trigger().start+(f.mutation=="trigger"&&f.reads>1?L"changed":L""),out);}
 HRESULT get_EndBoundary(BSTR* out){return string("trigger.end",trigger().end,out);}
 HRESULT QueryInterface(REFIID iid,void** out){const std::string target=iid==IID_ILogonTrigger?"logon":iid==IID_IExecAction?"exec":"handler";assert(iid==IID_ILogonTrigger||iid==IID_IExecAction||iid==IID_IComHandlerAction);return object("query."+target,target,reinterpret_cast<Object**>(out),node,item,sub);}
 HRESULT get_Arguments(BSTR* out){return string("action.arguments",action().arguments+(f.mutation=="action"&&f.reads>1?L"changed":L""),out);}
 HRESULT get_WorkingDirectory(BSTR* out){return string("action.working",action().working,out);}
 HRESULT get_ClassId(BSTR* out){return string("action.class",action().classId,out);}
 HRESULT get_Data(BSTR* out){return string("action.data",action().data,out);}
};
inline HRESULT WINAPI initialize(LPVOID reserved,DWORD mode){assert(!reserved&&mode==COINIT_MULTITHREADED);if(hit("initialize"))return f.error;if(SUCCEEDED(f.init))++f.apartments;return f.init;}
inline void WINAPI uninitialize(){assert(f.apartments);--f.apartments;++f.calls["uninitialize"];}
inline HRESULT WINAPI create(REFCLSID clsid,LPUNKNOWN outer,DWORD context,REFIID iid,LPVOID* out){assert(clsid==CLSID_TaskScheduler&&!outer&&context==CLSCTX_INPROC_SERVER&&iid==IID_ITaskService);if(hit("create"))return f.error;if(f.nullObject=="create"){*out=nullptr;return S_OK;}*out=new Object("service");return S_OK;}
inline NTSTATUS WINAPI finishHash(BCRYPT_HASH_HANDLE hash,PUCHAR bytes,ULONG size,ULONG flags){return (f.hashFail||++f.calls["hash.finish"]==f.hashFailAt)?static_cast<NTSTATUS>(0xc0000001u): ::BCryptFinishHash(hash,bytes,size,flags);}
}
#define ITaskService task_fixture::Object
#define ITaskFolder task_fixture::Object
#define ITaskFolderCollection task_fixture::Object
#define IRegisteredTask task_fixture::Object
#define IRegisteredTaskCollection task_fixture::Object
#define ITaskDefinition task_fixture::Object
#define ITaskSettings task_fixture::Object
#define IPrincipal task_fixture::Object
#define ITriggerCollection task_fixture::Object
#define ITrigger task_fixture::Object
#define ILogonTrigger task_fixture::Object
#define IActionCollection task_fixture::Object
#define IAction task_fixture::Object
#define IExecAction task_fixture::Object
#define IComHandlerAction task_fixture::Object
#define CoInitializeEx task_fixture::initialize
#define CoUninitialize task_fixture::uninitialize
#define CoCreateInstance task_fixture::create
#define SysAllocStringLen task_fixture::alloc
#define SysFreeString task_fixture::freeString
#define BCryptFinishHash task_fixture::finishHash
