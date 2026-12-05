#pragma once
#include "offline_windows.hpp"
#include "windows_recovery_core.hpp"
#include <cerrno>
#include <functional>

namespace registry_edit {
struct Value {DWORD type=0;std::vector<BYTE> bytes;};
enum class Action {EditValue,CreateValue,DeleteValue,CreateKey,DeleteKey};
struct Change {std::wstring source,target,path,name;Value before,after;Action action=Action::EditValue;};
inline bool same(const Value& left,const Value& right){return left.type==right.type&&left.bytes==right.bytes;}
inline constexpr size_t maxValueBytes=2050;
inline constexpr size_t maxEditorChars=maxValueBytes*3+maxValueBytes/16;
inline wchar_t codeUnit(const Value& value,size_t offset){
 wchar_t c=0;memcpy(&c,value.bytes.data()+offset,sizeof(c));return c;
}
inline bool editable(const Value& value){
 if(value.bytes.size()>maxValueBytes)return false;
 if(value.type==REG_BINARY)return true;
 if(value.type==REG_DWORD)return value.bytes.size()==sizeof(DWORD);
 if(value.type==REG_QWORD)return value.bytes.size()==sizeof(ULONGLONG);
 const bool multi=value.type==REG_MULTI_SZ;
 if((!multi&&value.type!=REG_SZ&&value.type!=REG_EXPAND_SZ)||value.bytes.size()<sizeof(wchar_t)||value.bytes.size()%sizeof(wchar_t))return false;
 if(multi&&value.bytes.size()==2*sizeof(wchar_t)&&!codeUnit(value,0)&&!codeUnit(value,sizeof(wchar_t)))return true;
 bool previousNull=true;
 for(size_t i=0;i<value.bytes.size();i+=sizeof(wchar_t)){
  const auto c=codeUnit(value,i);
  const bool last=i+sizeof(c)==value.bytes.size();
  if(multi){
   // shortcut: line-based editing keeps paths literal, add escaping if embedded line breaks need editing.
   if(c==L'\r'||c==L'\n'||(last&&c))return false;
   if(!c&&previousNull)return last;
   if(last)return false;
   previousNull=c==0;
  }else if((c==0)!=last)return false;
 }
 return true;
}
inline int hexDigit(wchar_t c){
 if(c>=L'0'&&c<=L'9')return c-L'0';
 if(c>=L'a'&&c<=L'f')return c-L'a'+10;
 if(c>=L'A'&&c<=L'F')return c-L'A'+10;
 return -1;
}
inline void setText(const std::wstring& text,Value& value){
 const auto first=reinterpret_cast<const BYTE*>(text.c_str());
 value.bytes.assign(first,first+(text.size()+1)*sizeof(wchar_t));
}
inline bool encode(DWORD type,const std::wstring& input,Value& value){
 value={type,{}};
 if(input.size()>maxEditorChars||input.find(L'\0')!=input.npos)return false;
 if((type==REG_SZ||type==REG_EXPAND_SZ)&&input.size()<=1024){
  setText(input,value);
 }else if(type==REG_BINARY){
  for(size_t i=0;i<input.size();){
   if(iswspace(input[i])){++i;continue;}
   if(i+1==input.size()||value.bytes.size()==maxValueBytes)return false;
   const int hi=hexDigit(input[i]),lo=hexDigit(input[i+1]);
   if(hi<0||lo<0)return false;
   value.bytes.push_back(BYTE(hi*16+lo));i+=2;
  }
 }else if(type==REG_MULTI_SZ){
  std::wstring entries;
  for(size_t i=0;i<input.size();++i){
   if(input[i]==L'\r'&&i+1<input.size()&&input[i+1]==L'\n')continue;
   entries.push_back(input[i]==L'\n'?L'\0':input[i]);
  }
  if(!entries.empty())entries.push_back(L'\0');
  setText(entries,value);
 }else if((type==REG_DWORD||type==REG_QWORD)&&!input.empty()&&input.front()>=L'0'&&input.front()<=L'9'){
  wchar_t* end=nullptr;errno=0;
  const int base=input.size()>2&&input[0]==L'0'&&(input[1]==L'x'||input[1]==L'X')?16:10;
  const auto number=wcstoull(input.c_str(),&end,base);
  if(errno||end!=input.c_str()+input.size()||(type==REG_DWORD&&number>MAXDWORD))return false;
  value.bytes.resize(type==REG_DWORD?sizeof(DWORD):sizeof(ULONGLONG));
  memcpy(value.bytes.data(),&number,value.bytes.size());
 }
 return editable(value);
}
inline std::wstring inputText(const Value& value){
 std::wstring result;
 if(value.type==REG_BINARY){
  constexpr wchar_t digits[]=L"0123456789ABCDEF";
  for(size_t i=0;i<value.bytes.size();++i){
   if(i)result+=i%16==0?L"\r\n":L" ";
   result+=digits[value.bytes[i]>>4];result+=digits[value.bytes[i]&15];
  }
 }else if(value.type==REG_MULTI_SZ){
  for(size_t i=0;i+2*sizeof(wchar_t)<value.bytes.size();i+=sizeof(wchar_t)){
   const auto c=codeUnit(value,i);
   if(c)result+=c;else result+=L"\r\n";
  }
 }else if(value.type==REG_DWORD||value.type==REG_QWORD){
  ULONGLONG number=0;memcpy(&number,value.bytes.data(),value.bytes.size());result=std::to_wstring(number);
 }else result=offline_windows::valueText(value.type,value.bytes.data(),DWORD(value.bytes.size()));
 return result;
}
inline DWORD query(HKEY key,const std::wstring& name,Value& value){
 value={};DWORD size=0;
 auto error=RegQueryValueExW(key,name.c_str(),nullptr,&value.type,nullptr,&size);
 if(error)return error;
 if(size>maxValueBytes)return ERROR_INVALID_DATA;
 if(!size)return editable(value)?ERROR_SUCCESS:ERROR_INVALID_DATA;
 value.bytes.resize(size);
 error=RegQueryValueExW(key,name.c_str(),nullptr,&value.type,value.bytes.data(),&size);
 if(error)return error;
 value.bytes.resize(size);return editable(value)?ERROR_SUCCESS:ERROR_INVALID_DATA;
}
inline DWORD openKey(HKEY root,const std::wstring& path,REGSAM access,HKEY& result){
 if(path.find(L'\0')!=path.npos)return ERROR_INVALID_NAME;
 HKEY parent=root;
 size_t start=0;
 do{
  const auto end=path.find(L'\\',start);
  const auto name=path.substr(start,end==path.npos?path.npos:end-start);
  if(name.empty()&&!path.empty()){if(parent!=root)RegCloseKey(parent);return ERROR_INVALID_NAME;}
  HKEY key=nullptr;
  auto error=RegOpenKeyExW(parent,name.c_str(),REG_OPTION_OPEN_LINK,
    end==path.npos?access:KEY_QUERY_VALUE|KEY_ENUMERATE_SUB_KEYS,&key);
  if(parent!=root)RegCloseKey(parent);
  if(error)return error;
  DWORD type=0;
  error=RegQueryValueExW(key,L"SymbolicLinkValue",nullptr,&type,nullptr,nullptr);
  if((error!=ERROR_SUCCESS&&error!=ERROR_FILE_NOT_FOUND)||type==REG_LINK){
   RegCloseKey(key);return type==REG_LINK?ERROR_REPARSE_TAG_INVALID:error;
  }
  if(end==path.npos){result=key;return ERROR_SUCCESS;}
  parent=key;start=end+1;
 }while(true);
}
inline std::wstring destinationParent(const std::wstring& target){
 if(!Recovery::SafeLocal(target)||target.find(L'/')!=target.npos||target.back()==L'.'||target.back()==L' ')return {};
 wchar_t absolute[32768]{};
 const DWORD length=GetFullPathNameW(target.c_str(),_countof(absolute),absolute,nullptr);
 if(!length||length>=_countof(absolute)||target!=absolute)return {};
 const auto slash=target.find_last_of(L'\\');
 if(slash==target.size()-1)return {};
 const auto root=target.substr(0,3);
 const auto drive=GetDriveTypeW(root.c_str());
 if(drive!=DRIVE_FIXED&&drive!=DRIVE_REMOVABLE&&drive!=DRIVE_RAMDISK)return {};
 DWORD features=0;
 if(!GetVolumeInformationW(root.c_str(),nullptr,0,nullptr,nullptr,&features,nullptr,0)||!(features&FILE_PERSISTENT_ACLS))return {};
 for(size_t at=3;at<=slash;++at)if(target[at]==L'\\'){
  const DWORD flags=GetFileAttributesW(target.substr(0,at).c_str());
  if(flags==INVALID_FILE_ATTRIBUTES||!(flags&FILE_ATTRIBUTE_DIRECTORY)||(flags&FILE_ATTRIBUTE_REPARSE_POINT))return {};
 }
 return target.substr(0,slash+1);
}
inline DWORD vacant(const std::wstring& path){
 if(GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES)return ERROR_ALREADY_EXISTS;
 const DWORD error=GetLastError();
 return error==ERROR_FILE_NOT_FOUND?ERROR_SUCCESS:error;
}
inline constexpr const wchar_t* logSuffixes[]={L".LOG",L".LOG1",L".LOG2"};
inline DWORD sidecars(const std::wstring& path){
 for(auto suffix:logSuffixes)if(const auto error=vacant(path+suffix))return error;
 return ERROR_SUCCESS;
}
inline bool validChange(const Change& change){
 if(change.source.empty()||change.name.find(L'\0')!=change.name.npos)return false;
 switch(change.action){
  case Action::EditValue:return editable(change.before)&&editable(change.after)&&change.before.type==change.after.type;
  case Action::CreateValue:return editable(change.after);
  case Action::DeleteValue:return editable(change.before);
  case Action::CreateKey:case Action::DeleteKey:
   return !change.name.empty()&&change.name.size()<=255&&change.name.find(L'\\')==change.name.npos;
 }
 return false;
}
struct CloseKey {HKEY key;~CloseKey(){if(key)RegCloseKey(key);}};
inline bool matches(HKEY parent,const Change& change,bool after){
 if(change.action==Action::CreateKey||change.action==Action::DeleteKey){
  CloseKey child{};
  const auto error=openKey(parent,change.name,KEY_READ,child.key);
  if(after!=(change.action==Action::CreateKey))return error==ERROR_FILE_NOT_FOUND;
  DWORD children=0,values=0;
  return !error&&!RegQueryInfoKeyW(child.key,nullptr,nullptr,nullptr,&children,nullptr,nullptr,&values,nullptr,nullptr,nullptr,nullptr)&&!children&&!values;
 }
 Value current;
 const auto error=query(parent,change.name,current);
 if((after&&change.action==Action::DeleteValue)||(!after&&change.action==Action::CreateValue))return error==ERROR_FILE_NOT_FOUND;
 return !error&&same(current,after?change.after:change.before);
}
inline DWORD mutate(HKEY parent,const Change& change){
 switch(change.action){
  case Action::CreateKey:{
   CloseKey child{};DWORD disposition=0;
   const auto error=RegCreateKeyExW(parent,change.name.c_str(),0,nullptr,REG_OPTION_NON_VOLATILE,KEY_READ,nullptr,&child.key,&disposition);
   return error?error:disposition==REG_CREATED_NEW_KEY?ERROR_SUCCESS:ERROR_REVISION_MISMATCH;
  }
  case Action::DeleteKey:return RegDeleteKeyW(parent,change.name.c_str());
  case Action::DeleteValue:return RegDeleteValueW(parent,change.name.c_str());
  case Action::CreateValue:case Action::EditValue:
   return RegSetValueExW(parent,change.name.c_str(),0,change.after.type,change.after.bytes.data(),DWORD(change.after.bytes.size()));
 }
 return ERROR_INVALID_DATA;
}
using HiveCheck=std::function<DWORD(HKEY)>;
inline DWORD prepare(const Change& change,offline_windows::HiveCopy& copy,decltype(&RegFlushKey) flush,const HiveCheck& checkHive={}){
 if(!copy.key)return copy.error;
 if(checkHive)if(const auto error=checkHive(copy.key))return error;
 {
  CloseKey parent{};
  const REGSAM access=KEY_READ|(change.action==Action::CreateKey?KEY_CREATE_SUB_KEY:
   change.action==Action::DeleteKey?0:KEY_SET_VALUE);
  auto error=openKey(copy.key,change.path,access,parent.key);
  if(error)return error;
  if(!matches(parent.key,change,false))return ERROR_REVISION_MISMATCH;
  error=mutate(parent.key,change);
  if(error)return error;
  error=flush(parent.key);
  if(error)return error;
 }
 auto error=RegCloseKey(copy.key);copy.key=nullptr;
 if(error)return error;
 const auto state=offline_windows::hive(copy.copy);
 if(!state.valid||state.dirty)return ERROR_REGISTRY_CORRUPT;
 error=RegLoadAppKeyW(copy.copy.c_str(),&copy.key,KEY_READ,REG_PROCESS_APPKEY,0);
 if(error)return error;
 {
  CloseKey check{};
  error=openKey(copy.key,change.path,KEY_READ,check.key);
  if(error)return error;
  if(!matches(check.key,change,true))return ERROR_INVALID_DATA;
 }
 error=RegCloseKey(copy.key);copy.key=nullptr;
 if(error)return error;
 return ERROR_SUCCESS;
}
inline DWORD exportChange(const Change& change,decltype(&RegFlushKey) flush=RegFlushKey,const HiveCheck& checkHive={}){
 if(!validChange(change))return ERROR_INVALID_DATA;
 const auto parent=destinationParent(change.target);
 if(parent.empty())return ERROR_INVALID_NAME;
 if(const auto error=vacant(change.target))return error;
 if(const auto error=sidecars(change.target))return error;
 offline_windows::HiveCopy copy(change.source,KEY_READ|KEY_WRITE,parent);
 if(const auto error=prepare(change,copy,flush,checkHive))return error;
 if(const auto error=vacant(change.target))return error;
 if(const auto error=sidecars(change.target))return error;
 return MoveFileExW(copy.copy.c_str(),change.target.c_str(),MOVEFILE_WRITE_THROUGH)?ERROR_SUCCESS:GetLastError();
}
struct Handle {
 HANDLE value=INVALID_HANDLE_VALUE;
 ~Handle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
};
inline bool sameFile(const BY_HANDLE_FILE_INFORMATION& left,const BY_HANDLE_FILE_INFORMATION& right){
 return left.dwVolumeSerialNumber==right.dwVolumeSerialNumber&&left.nFileIndexHigh==right.nFileIndexHigh&&left.nFileIndexLow==right.nFileIndexLow;
}
inline bool identity(const std::wstring& path,BY_HANDLE_FILE_INFORMATION& out){
 Handle file{CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
  nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 return file.value!=INVALID_HANDLE_VALUE&&GetFileInformationByHandle(file.value,&out)&&
   !(out.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
}
inline bool identifyWindowsVolume(DWORD& volume){
 wchar_t path[32768]{};
 const auto size=GetWindowsDirectoryW(path,_countof(path));
 if(!size||size>=_countof(path))return false;
 Handle directory{CreateFileW(path,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
   nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr)};
 BY_HANDLE_FILE_INFORMATION info{};
 if(directory.value==INVALID_HANDLE_VALUE||!GetFileInformationByHandle(directory.value,&info))return false;
 volume=info.dwVolumeSerialNumber;return true;
}
struct Applied {DWORD error=ERROR_SUCCESS;std::wstring backup;bool restored=false,logsOnly=false;};
inline constexpr wchar_t applyMutexName[]=L"Local\\WaymarkOfflineHiveApply";
inline Applied applyChange(const Change& change,bool pe,DWORD runningVolume,decltype(&ReplaceFileW) replace=ReplaceFileW,const HiveCheck& checkHive={}){
 if(!pe)return {ERROR_NOT_SUPPORTED};
 if(!validChange(change)||!change.target.empty())return {ERROR_INVALID_DATA};
 Handle mutex{CreateMutexW(nullptr,FALSE,applyMutexName)};
 if(!mutex.value){mutex.value=INVALID_HANDLE_VALUE;return {GetLastError()};}
 const DWORD wait=WaitForSingleObject(mutex.value,0);
 if(wait==WAIT_TIMEOUT)return {ERROR_BUSY};
 if(wait!=WAIT_OBJECT_0&&wait!=WAIT_ABANDONED)return {GetLastError()};
 // Serialize replacements across Waymark windows in this PE session.
 struct Unlock {HANDLE handle;~Unlock(){ReleaseMutex(handle);}} unlock{mutex.value};
 const auto parent=destinationParent(change.source);
 if(parent.empty())return {ERROR_INVALID_NAME};
 Handle source{CreateFileW(change.source.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
  nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 if(source.value==INVALID_HANDLE_VALUE)return {GetLastError()};
 BY_HANDLE_FILE_INFORMATION original{};
 if(!GetFileInformationByHandle(source.value,&original))return {GetLastError()};
 if(original.dwVolumeSerialNumber==runningVolume||original.nNumberOfLinks!=1||
    original.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_READONLY))
  return {ERROR_ACCESS_DENIED};
 offline_windows::HiveCopy copy(change.source,KEY_READ|KEY_WRITE,parent);
 if(const auto error=prepare(change,copy,RegFlushKey,checkHive))return {error};
 BY_HANDLE_FILE_INFORMATION staged{},current{};
 if(!identity(copy.copy,staged)||!identity(change.source,current)||!sameFile(original,current))return {ERROR_REVISION_MISMATCH};
 auto backup=change.source+L".waymark-before-"+copy.directory.substr(copy.directory.find_last_of(L'{'))+L".hive";
 if(const auto error=vacant(backup))return {error};
 if(const auto error=sidecars(backup))return {error};
 struct Log {std::wstring source,backup;Handle file;BY_HANDLE_FILE_INFORMATION info{};bool moved=false;};
 Log logs[_countof(logSuffixes)];
 for(size_t i=0;i<_countof(logs);++i){
  auto& log=logs[i];log.source=change.source+logSuffixes[i];log.backup=backup+logSuffixes[i];
  log.file.value=CreateFileW(log.source.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
   nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);
  if(log.file.value==INVALID_HANDLE_VALUE){
   const auto error=GetLastError();
   if(error!=ERROR_FILE_NOT_FOUND)return {error};
   continue;
  }
  if(!GetFileInformationByHandle(log.file.value,&log.info))return {GetLastError()};
  if(log.info.nNumberOfLinks!=1||log.info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_READONLY))
   return {ERROR_ACCESS_DENIED};
 }
 // The verified clean hive remains loadable while the previous logs move aside.
 DWORD failure=ERROR_SUCCESS;
 for(auto& log:logs)if(log.file.value!=INVALID_HANDLE_VALUE){
  BY_HANDLE_FILE_INFORMATION named{};
  if(!identity(log.source,named)||!sameFile(named,log.info)){failure=ERROR_REVISION_MISMATCH;break;}
  if(!MoveFileExW(log.source.c_str(),log.backup.c_str(),MOVEFILE_WRITE_THROUGH)){failure=GetLastError();break;}
  log.moved=true;
 }
 if(!failure)for(const auto& log:logs)if((failure=vacant(log.source))!=ERROR_SUCCESS)break;
 if(!failure&&(!identity(change.source,current)||!sameFile(original,current)))failure=ERROR_REVISION_MISMATCH;
 // ReplaceFile preserves the source ACL and keeps the original under a new name.
 if(!failure&&!replace(change.source.c_str(),copy.copy.c_str(),backup.c_str(),0,nullptr,nullptr))failure=GetLastError();
 BY_HANDLE_FILE_INFORMATION kept{},now{};
 const bool originalKept=identity(backup,kept)&&sameFile(kept,original);
 const bool sourcePresent=identity(change.source,now);
 if(!failure&&originalKept&&sourcePresent&&sameFile(now,staged))return {ERROR_SUCCESS,std::move(backup)};
 if(!failure)failure=ERROR_REVISION_MISMATCH;
 bool hiveRestored=false,logsRestored=false,logsKept=false;
 if(originalKept&&!sourcePresent&&vacant(change.source)==ERROR_SUCCESS)
  hiveRestored=MoveFileExW(backup.c_str(),change.source.c_str(),MOVEFILE_WRITE_THROUGH)!=FALSE;
 if(hiveRestored||(sourcePresent&&sameFile(now,original))){
  for(auto& log:logs)if(log.moved){
   BY_HANDLE_FILE_INFORMATION named{};
   if(identity(log.backup,named)&&sameFile(named,log.info)&&MoveFileExW(log.backup.c_str(),log.source.c_str(),MOVEFILE_WRITE_THROUGH)){
    log.moved=false;logsRestored=true;
   }
  }
 }
 for(const auto& log:logs)logsKept=logsKept||log.moved;
 if(originalKept&&!hiveRestored)return {failure,std::move(backup)};
 if(logsKept)return {failure,std::move(backup),false,true};
 return {failure,{},hiveRestored||logsRestored};
}
}
