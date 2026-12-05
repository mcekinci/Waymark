#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "startup_registry.hpp"
#include "safe_registry_key.hpp"
#include <algorithm>
#include <cstring>
#include <new>
#pragma comment(lib,"advapi32.lib")
namespace startup_registry {
namespace {
static_assert(sizeof(wchar_t)==sizeof(char16_t),"Windows UTF16 required");
const wchar_t* key(Location location){return location==Location::Run?L"Software\\Microsoft\\Windows\\CurrentVersion\\Run":L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";}
std::u16string utf16(const wchar_t* s,std::size_t n){return {reinterpret_cast<const char16_t*>(s),n};}
std::wstring wide(const std::u16string& s){return {reinterpret_cast<const wchar_t*>(s.data()),s.size()};}
bool valid(Source s){return (s.hive==Hive::User||s.hive==Hive::Machine)&&(s.view==View::Native32||s.view==View::Native64)&&(s.location==Location::Run||s.location==Location::RunOnce);}
startup_core::RegistryId identity(Source s,const std::u16string& name){const auto path=key(s.location);return {u"",utf16(path,std::wcslen(path)),name,s.hive,s.view};}
bool sourceFor(const startup_core::RegistryId& id,Source& source){return safe::source(id,source);}
struct Key {HKEY handle=nullptr;Result& result;explicit Key(Result& r):result(r){}Key(const Key&)=delete;Key& operator=(const Key&)=delete;~Key(){if(handle){const auto e=RegCloseKey(handle);if(e&&!result.cleanupError)result.cleanupError=static_cast<DWORD>(e);}}};
DWORD open(Source source,Key& out){const auto opened=safe::open(source,KEY_QUERY_VALUE);out.handle=opened.key;if(opened.cleanupError&&!out.result.cleanupError)out.result.cleanupError=opened.cleanupError;return opened.error;}
DWORD stamp(Key& k,std::uint64_t& value){FILETIME t{};const auto e=RegQueryInfoKeyW(k.handle,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&t);if(!e)value=(std::uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;return static_cast<DWORD>(e);}
bool cancelled(const Cancel& cancel){return cancel&&cancel();}
void error(Result& r,DWORD e,bool stale=false){if(!r.error)r.error=e;r.state=stale?State::Stale:(!r.entries.empty()?State::Partial:e==ERROR_ACCESS_DENIED?State::Denied:State::Failed);}
void stop(Result& r){r.cancelled=true;r.error=ERROR_CANCELLED;r.state=State::Partial;}
// The raw tuple, not a guessed command/path, is the observation. No CAS or
// mutation authorization is supplied; Snapshot.revision intentionally stays zero.
DWORD readOnce(Key& k,const std::wstring& name,startup_core::RegistryState& out){
 for(unsigned attempt=0;attempt<3;++attempt){DWORD type=0,size=0;auto e=RegQueryValueExW(k.handle,name.c_str(),nullptr,&type,nullptr,&size);if(e)return static_cast<DWORD>(e);if(size>maxValueBytes)return ERROR_FILE_TOO_LARGE;
  startup_core::Bytes bytes(std::max<DWORD>(size,1));DWORD actual=size,actualType=0;e=RegQueryValueExW(k.handle,name.c_str(),nullptr,&actualType,bytes.data(),&actual);
  if(e==ERROR_MORE_DATA)continue;if(e)return static_cast<DWORD>(e);if(actual>size||actual>maxValueBytes||actualType!=type)return ERROR_RETRY;
  bytes.resize(actual);out={true,type,std::move(bytes)};return 0;
 }return ERROR_RETRY;
}
void decode(Entry& entry,Source source){const auto& id=std::get<startup_core::RegistryId>(entry.snapshot.id);if(source.location==Location::RunOnce){for(const auto c:id.name){if(c==u'!')entry.runOnceBang=true;else if(c==u'*')entry.runOnceStar=true;else break;}}
 const auto& raw=std::get<startup_core::RegistryState>(entry.snapshot.raw);if(!raw.present){entry.snapshot.state=State::Empty;return;}
 if(raw.type!=REG_SZ&&raw.type!=REG_EXPAND_SZ){entry.textState=TextState::Unsupported;entry.snapshot.state=State::Unsupported;entry.error=ERROR_DATATYPE_MISMATCH;return;}
 const auto& b=raw.bytes;entry.textState=TextState::Malformed;
 if(b.size()<2||b.size()%2||b[b.size()-1]||b[b.size()-2]){entry.error=ERROR_INVALID_DATA;entry.snapshot.state=State::Partial;return;}
 std::u16string text;text.reserve(b.size()/2-1);for(std::size_t i=0;i+2<b.size();i+=2)text.push_back(static_cast<char16_t>(b[i]|(unsigned(b[i+1])<<8)));
 for(std::size_t i=0;i<text.size();++i){const auto c=text[i];if(!c||(c>=0xdc00&&c<=0xdfff)){entry.error=ERROR_INVALID_DATA;entry.snapshot.state=State::Partial;return;}if(c>=0xd800&&c<=0xdbff){if(++i==text.size()||text[i]<0xdc00||text[i]>0xdfff){entry.error=ERROR_INVALID_DATA;entry.snapshot.state=State::Partial;return;}}}
 entry.command=std::move(text);entry.textState=TextState::Valid;entry.snapshot.state=State::Known;
}
Entry read(Key& k,Source source,const std::u16string& name,const Cancel& cancel){Entry entry;entry.snapshot.id=identity(source,name);entry.snapshot.raw=startup_core::RegistryState{};const auto n=wide(name);startup_core::RegistryState first;
 auto e=readOnce(k,n,first);if(e==ERROR_FILE_NOT_FOUND){entry.snapshot.raw=startup_core::RegistryState{false,0,{}};entry.rawComplete=true;entry.snapshot.state=State::Empty;return entry;}
 if(e){entry.error=e;entry.snapshot.state=e==ERROR_RETRY||e==ERROR_KEY_DELETED?State::Stale:e==ERROR_ACCESS_DENIED?State::Denied:State::Failed;return entry;}
 entry.snapshot.raw=first;entry.rawComplete=true;
 if(cancelled(cancel)){entry.error=ERROR_CANCELLED;entry.snapshot.state=State::Partial;return entry;}
 startup_core::RegistryState second;e=readOnce(k,n,second);if(e||!(first==second)){entry.error=e?e:ERROR_RETRY;entry.snapshot.state=State::Stale;return entry;}
 decode(entry,source);return entry;
}
bool platform(Result& r){SYSTEM_INFO info{};GetNativeSystemInfo(&info);if(info.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_INTEL){r.sharing=ViewSharing::NotApplicable;if(r.source.view==View::Native64){error(r,ERROR_NOT_SUPPORTED);r.state=State::Unsupported;return false;}}
 else if(info.wProcessorArchitecture!=PROCESSOR_ARCHITECTURE_AMD64&&info.wProcessorArchitecture!=PROCESSOR_ARCHITECTURE_ARM64){error(r,ERROR_NOT_SUPPORTED);r.state=State::Unsupported;return false;}return true;}
void verify(Key& original,Source source,std::uint64_t before,Result& r){std::uint64_t after=0;auto e=stamp(original,after);if(e||before!=after){error(r,e?e:ERROR_RETRY,true);return;}Key reopened(r);e=open(source,reopened);if(e){error(r,e,true);return;}e=stamp(reopened,after);if(e||before!=after)error(r,e?e:ERROR_RETRY,true);}
void run(Result& r,const startup_core::RegistryId* selected,const Cancel& cancel){if(!valid(r.source)){error(r,ERROR_INVALID_PARAMETER);return;}if(cancelled(cancel)){stop(r);return;}if(!platform(r))return;
 Key handle(r);auto e=open(r.source,handle);if(e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND){r.state=State::Empty;if(selected){Entry missing;missing.snapshot.id=*selected;missing.snapshot.raw=startup_core::RegistryState{false,0,{}};missing.snapshot.state=State::Empty;missing.rawComplete=true;r.entries.push_back(std::move(missing));}return;}if(e){error(r,e);return;}
 std::uint64_t before=0;e=stamp(handle,before);if(e){error(r,e,e==ERROR_KEY_DELETED);return;}
 r.state=State::Empty;
 if(selected){auto entry=read(handle,r.source,selected->name,cancel);r.state=entry.snapshot.state;r.error=entry.error;r.entries.push_back(std::move(entry));if(r.error==ERROR_CANCELLED)r.cancelled=true;}
 else{std::vector<wchar_t> name(maxNameChars+1);std::size_t total=0;for(DWORD index=0;;++index){if(cancelled(cancel)){stop(r);break;}DWORD count=static_cast<DWORD>(name.size()),type=0,size=0;e=RegEnumValueW(handle.handle,index,name.data(),&count,nullptr,&type,nullptr,&size);
   if(e==ERROR_NO_MORE_ITEMS)break;if(e){error(r,e,e==ERROR_KEY_DELETED);break;}
   if(index>=maxValues){error(r,ERROR_MORE_DATA);break;}if(count>maxNameChars||name[count]!=0){error(r,ERROR_INVALID_DATA);break;}if(size>maxValueBytes){Entry entry;entry.snapshot.id=identity(r.source,utf16(name.data(),count));entry.snapshot.raw=startup_core::RegistryState{};entry.snapshot.state=State::Partial;entry.error=ERROR_FILE_TOO_LARGE;r.entries.push_back(std::move(entry));error(r,ERROR_FILE_TOO_LARGE);continue;}if(size>maxTotalBytes-total){error(r,ERROR_FILE_TOO_LARGE);break;}
   auto entry=read(handle,r.source,utf16(name.data(),count),cancel);if(entry.rawComplete){const auto& raw=std::get<startup_core::RegistryState>(entry.snapshot.raw);if(raw.bytes.size()>maxTotalBytes-total){error(r,ERROR_FILE_TOO_LARGE);break;}total+=raw.bytes.size();if(!raw.present||raw.type!=type||raw.bytes.size()!=size){entry.error=ERROR_RETRY;entry.snapshot.state=State::Stale;}}
   const auto rowError=entry.error;const auto rowState=entry.snapshot.state;r.entries.push_back(std::move(entry));if(rowError){error(r,rowError,rowState==State::Stale);if(rowError==ERROR_CANCELLED){r.cancelled=true;break;}}else if(!r.error)r.state=State::Known;
  }}
 if(!r.cancelled)verify(handle,r.source,before,r);
}
Result execute(Source source,const startup_core::RegistryId* selected,const Cancel& cancel){Result r;r.source=source;try{run(r,selected,cancel);}catch(const std::bad_alloc&){error(r,ERROR_NOT_ENOUGH_MEMORY);}catch(...){error(r,ERROR_UNHANDLED_EXCEPTION);}if(r.cleanupError&&!r.error)error(r,r.cleanupError);if(r.state==State::Stale)for(auto& entry:r.entries)if(entry.snapshot.state==State::Known||entry.snapshot.state==State::Empty)entry.snapshot.state=State::Stale;return r;}
}
std::array<Source,8> sources(){std::array<Source,8> result{};unsigned i=0;for(auto hive:{Hive::User,Hive::Machine})for(auto location:{Location::Run,Location::RunOnce})for(auto view:{View::Native32,View::Native64})result[i++]={hive,view,location};return result;}
Result enumerate(Source source,const Cancel& cancel){return execute(source,nullptr,cancel);}
Result inspect(const startup_core::RegistryId& id,const Cancel& cancel){Result failure;try{Source source;if(!sourceFor(id,source)){error(failure,ERROR_INVALID_PARAMETER);return failure;}return execute(source,&id,cancel);}catch(const std::bad_alloc&){error(failure,ERROR_NOT_ENOUGH_MEMORY);}catch(...){error(failure,ERROR_UNHANDLED_EXCEPTION);}return failure;}
}
