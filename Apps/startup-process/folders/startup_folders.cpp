#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <aclapi.h>
#include "startup_folders.hpp"
#include "startup_folder_name.hpp"
#include <algorithm>
#include <cstring>
#include <new>
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"advapi32.lib")
namespace startup_folders {
namespace {
std::u16string utf16(const std::wstring& s){std::u16string out;out.reserve(s.size());for(auto c:s)out.push_back(static_cast<char16_t>(c));return out;}
std::wstring wide(const std::u16string& s){std::wstring out;out.reserve(s.size());for(auto c:s)out.push_back(static_cast<wchar_t>(c));return out;}
DWORD osError(){const auto e=GetLastError();return e?e:ERROR_GEN_FAILURE;}
void fail(Result& r,DWORD error,State state=State::Failed){if(!r.error.code)r.error={error,ErrorKind::Win32};r.state=state==State::Failed&&error==ERROR_ACCESS_DENIED?State::Denied:state;if(!r.entries.empty()&&r.state!=State::Stale)r.state=State::Partial;}
void stop(Result& r){r.cancelled=true;fail(r,ERROR_CANCELLED,State::Partial);}
bool cancelled(const Cancel& c){return c&&c();}
struct Handle {HANDLE value=INVALID_HANDLE_VALUE;Result& result;bool search=false;Handle(Result& r,bool find=false):result(r),search(find){}Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;~Handle(){if(value!=INVALID_HANDLE_VALUE){const BOOL ok=search?FindClose(value):CloseHandle(value);if(!ok&&!result.cleanupError)result.cleanupError=osError();}}};
struct Path {PWSTR value=nullptr;~Path(){if(value)CoTaskMemFree(value);}};
struct Security {PSECURITY_DESCRIPTOR value=nullptr;Result& result;explicit Security(Result& r):result(r){}~Security(){if(value&&LocalFree(value)&&!result.cleanupError)result.cleanupError=osError();}};
bool pathSafe(const std::wstring& s){if(s.size()<3||s.size()>maxPathChars||s.find(L'/')!=s.npos||s.find(L"\\.\\")!=s.npos||s.find(L"\\..\\")!=s.npos)return false;const bool drive=((s[0]>=L'A'&&s[0]<=L'Z')||(s[0]>=L'a'&&s[0]<=L'z'))&&s[1]==L':'&&s[2]==L'\\';const bool unc=s.rfind(L"\\\\",0)==0&&s.size()>4&&s[2]!=L'?'&&s[2]!=L'.'&&s.find(L'\\',2)!=s.npos;return drive||unc;}
bool resolve(Result& r,std::wstring& path){Path p;const auto hr=SHGetKnownFolderPath(r.scope==Scope::User?FOLDERID_Startup:FOLDERID_CommonStartup,KF_FLAG_DONT_VERIFY,nullptr,&p.value);if(FAILED(hr)){r.error={static_cast<std::uint32_t>(hr),ErrorKind::HResult};r.state=hr==E_ACCESSDENIED?State::Denied:State::Failed;return false;}if(!p.value){fail(r,ERROR_INVALID_DATA);return false;}std::size_t length=0;while(length<=maxPathChars&&p.value[length])++length;if(length>maxPathChars){fail(r,ERROR_FILENAME_EXCED_RANGE);return false;}path.assign(p.value,length);while(path.size()>3&&path.back()==L'\\')path.pop_back();if(!pathSafe(path)){fail(r,ERROR_INVALID_DATA);return false;}r.sourcePath=utf16(path);return true;}
struct Info {FILE_ID_INFO id{};FILE_BASIC_INFO basic{};FILE_STANDARD_INFO standard{};};
DWORD info(HANDLE h,Info& out){if(!GetFileInformationByHandleEx(h,FileIdInfo,&out.id,sizeof(out.id)))return osError();if(!GetFileInformationByHandleEx(h,FileBasicInfo,&out.basic,sizeof(out.basic)))return osError();if(!GetFileInformationByHandleEx(h,FileStandardInfo,&out.standard,sizeof(out.standard)))return osError();return 0;}
bool sameId(const Info& a,const Info& b){return a.id.VolumeSerialNumber==b.id.VolumeSerialNumber&&!std::memcmp(a.id.FileId.Identifier,b.id.FileId.Identifier,16);}
bool sameInfo(const Info& a,const Info& b){return sameId(a,b)&&a.standard.EndOfFile.QuadPart==b.standard.EndOfFile.QuadPart&&a.standard.NumberOfLinks==b.standard.NumberOfLinks&&a.basic.LastWriteTime.QuadPart==b.basic.LastWriteTime.QuadPart&&a.basic.ChangeTime.QuadPart==b.basic.ChangeTime.QuadPart&&a.basic.FileAttributes==b.basic.FileAttributes;}
startup_core::FolderId identity(const Info& observed,const std::wstring& path,Scope scope){startup_core::FolderId id;id.path=utf16(path);id.common=scope==Scope::Common;id.volume=observed.id.VolumeSerialNumber;std::memcpy(&id.fileLow,observed.id.FileId.Identifier,8);std::memcpy(&id.fileHigh,observed.id.FileId.Identifier+8,8);return id;}
void fillMetadata(Entry& e,const Info& observed){auto& m=e.metadata;m.attributes=observed.basic.FileAttributes;m.links=observed.standard.NumberOfLinks;m.creation=observed.basic.CreationTime.QuadPart;m.access=observed.basic.LastAccessTime.QuadPart;m.write=observed.basic.LastWriteTime.QuadPart;m.change=observed.basic.ChangeTime.QuadPart;m.size=static_cast<std::uint64_t>(observed.standard.EndOfFile.QuadPart);}
void entryError(Entry& e,DWORD code,State state=State::Partial){e.error={code,ErrorKind::Win32};e.snapshot.state=state;}
void security(HANDLE h,Entry& e,Result& r){Security sd(r);const auto code=GetSecurityInfo(h,SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,nullptr,nullptr,nullptr,nullptr,&sd.value);if(code){e.metadata.securityError={code,ErrorKind::Win32};entryError(e,code);return;}if(!sd.value||!IsValidSecurityDescriptor(sd.value)){e.metadata.securityError={ERROR_INVALID_SECURITY_DESCR,ErrorKind::Win32};entryError(e,ERROR_INVALID_SECURITY_DESCR);return;}SECURITY_DESCRIPTOR_CONTROL control=0;DWORD revision=0;if(!GetSecurityDescriptorControl(sd.value,&control,&revision)){const auto error=osError();e.metadata.securityError={error,ErrorKind::Win32};entryError(e,error);return;}if(revision!=SECURITY_DESCRIPTOR_REVISION||!(control&SE_SELF_RELATIVE)){e.metadata.securityError={ERROR_BAD_DESCRIPTOR_FORMAT,ErrorKind::Win32};entryError(e,ERROR_BAD_DESCRIPTOR_FORMAT);return;}const auto size=GetSecurityDescriptorLength(sd.value);if(!size||size>maxSecurityBytes){e.metadata.securityError={ERROR_FILE_TOO_LARGE,ErrorKind::Win32};entryError(e,ERROR_FILE_TOO_LARGE);return;}const auto* bytes=static_cast<const BYTE*>(sd.value);e.metadata.ownerGroupDacl.assign(bytes,bytes+size);
 // Owner/group/DACL observed; SACL/integrity/resource attributes not proved.
 e.metadata.securityComplete=false;
}
void streams(const std::wstring& path,Entry& e,Result& r,const Cancel& cancel){WIN32_FIND_STREAM_DATA stream{};Handle find(r,true);find.value=FindFirstStreamW(path.c_str(),FindStreamInfoStandard,&stream,0);if(find.value==INVALID_HANDLE_VALUE){const auto error=osError();e.metadata.streamError={error,ErrorKind::Win32};entryError(e,error);return;}
 for(std::size_t count=0;;++count){if(cancelled(cancel)){entryError(e,ERROR_CANCELLED);return;}if(count>=maxStreams){e.metadata.streamError={ERROR_MORE_DATA,ErrorKind::Win32};entryError(e,ERROR_MORE_DATA);return;}std::size_t n=0;while(n<_countof(stream.cStreamName)&&stream.cStreamName[n])++n;if(n==_countof(stream.cStreamName)||stream.StreamSize.QuadPart<0){e.metadata.streamError={ERROR_INVALID_DATA,ErrorKind::Win32};entryError(e,ERROR_INVALID_DATA);return;}if(std::wstring(stream.cStreamName,n)!=L"::$DATA")e.metadata.hasNamedStreams=true;
  if(!FindNextStreamW(find.value,&stream)){const auto error=osError();if(error==ERROR_HANDLE_EOF){e.metadata.streamsComplete=true;return;}e.metadata.streamError={error,ErrorKind::Win32};entryError(e,error);return;}
 }
}
void append(startup_core::Bytes& out,std::uint64_t value,unsigned size){for(unsigned i=0;i<size;++i)out.push_back(static_cast<BYTE>(value>>(i*8)));}
void serialize(Entry& e){auto& bytes=std::get<startup_core::FolderState>(e.snapshot.raw).restoreMetadata;bytes.clear();append(bytes,1,4);append(bytes,e.metadata.attributes,4);append(bytes,e.metadata.links,4);for(auto t:{e.metadata.creation,e.metadata.access,e.metadata.write,e.metadata.change})append(bytes,static_cast<std::uint64_t>(t),8);append(bytes,e.metadata.size,8);append(bytes,e.metadata.ownerGroupDacl.size(),4);bytes.insert(bytes.end(),e.metadata.ownerGroupDacl.begin(),e.metadata.ownerGroupDacl.end());append(bytes,e.metadata.streamsComplete?1:0,1);append(bytes,e.metadata.hasNamedStreams?1:0,1);
 // Observation envelope only; no complete-restore codec or authorization.
}
Entry readHeld(HANDLE file,const std::wstring& path,Scope scope,Result& r,const Cancel& cancel,std::size_t remaining){
 Entry e;e.snapshot.id=startup_core::FolderId{u"",utf16(path),scope==Scope::Common,0,0,0};e.snapshot.raw=startup_core::FolderState{};
 Info before;auto error=info(file,before);if(error){entryError(e,error);return e;}e.snapshot.id=identity(before,path,scope);e.identityComplete=true;fillMetadata(e,before);e.snapshot.state=State::Known;
 const DWORD unsupported=FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_ENCRYPTED|FILE_ATTRIBUTE_COMPRESSED|FILE_ATTRIBUTE_SPARSE_FILE|FILE_ATTRIBUTE_OFFLINE|FILE_ATTRIBUTE_RECALL_ON_OPEN|FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;
 if(before.basic.FileAttributes&unsupported||before.standard.Directory){entryError(e,ERROR_NOT_SUPPORTED,State::Unsupported);e.restoreReason=u"Reparse, directory, encrypted, compressed, sparse or offline entry is not supported for restoration";serialize(e);return e;}
 if(before.standard.EndOfFile.QuadPart<0||e.metadata.size>maxFileBytes||e.metadata.size>remaining){entryError(e,ERROR_FILE_TOO_LARGE,State::Unsupported);serialize(e);return e;}
 auto& raw=std::get<startup_core::FolderState>(e.snapshot.raw);raw.content.resize(static_cast<std::size_t>(e.metadata.size));std::size_t at=0;
 while(at<raw.content.size()){if(cancelled(cancel)){raw.content=startup_core::Bytes(raw.content.data(),raw.content.data()+at);entryError(e,ERROR_CANCELLED);return e;}DWORD got=0;const auto amount=static_cast<DWORD>(std::min<std::size_t>(65536,raw.content.size()-at));if(!ReadFile(file,raw.content.data()+at,amount,&got,nullptr)){raw.content=startup_core::Bytes(raw.content.data(),raw.content.data()+at);entryError(e,osError());return e;}if(!got||got>amount){raw.content=startup_core::Bytes(raw.content.data(),raw.content.data()+at);entryError(e,!got?ERROR_HANDLE_EOF:ERROR_INVALID_DATA);return e;}at+=got;}
 e.rawComplete=true;security(file,e,r);streams(path,e,r,cancel);if(e.error.code==ERROR_CANCELLED)return e;if(before.standard.NumberOfLinks!=1)e.restoreReason=u"Multiple hard links require a separately proved restoration contract";else if(e.metadata.hasNamedStreams)e.restoreReason=u"Named streams were observed but their contents and restoration are not proved";
 Info after;error=info(file,after);if(error||!sameInfo(before,after))entryError(e,error?error:ERROR_RETRY,State::Stale);
 serialize(e);return e;
}
Entry read(const std::wstring& path,Scope scope,Result& r,const Cancel& cancel,std::size_t remaining){Entry e;e.snapshot.id=startup_core::FolderId{u"",utf16(path),scope==Scope::Common,0,0,0};e.snapshot.raw=startup_core::FolderState{};
 Handle file(r);file.value=CreateFileW(path.c_str(),GENERIC_READ|READ_CONTROL,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);if(file.value==INVALID_HANDLE_VALUE){const auto error=osError();entryError(e,error,error==ERROR_ACCESS_DENIED?State::Denied:error==ERROR_FILE_NOT_FOUND?State::Stale:State::Failed);return e;}
 e=readHeld(file.value,path,scope,r,cancel,remaining);
 if(!e.identityComplete||e.snapshot.state!=State::Known)return e;
 Handle reopened(r);reopened.value=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);if(reopened.value==INVALID_HANDLE_VALUE)entryError(e,osError(),State::Stale);else{Info current;const auto error=info(reopened.value,current);if(error||!(identity(current,path,scope)==std::get<startup_core::FolderId>(e.snapshot.id)))entryError(e,error?error:ERROR_RETRY,State::Stale);}
 return e;
}
void run(Result& r,const startup_core::FolderId* selected,const Cancel& cancel){if(r.scope!=Scope::User&&r.scope!=Scope::Common){fail(r,ERROR_INVALID_PARAMETER);return;}if(cancelled(cancel)){stop(r);return;}std::wstring path;if(!resolve(r,path))return;
 std::wstring selectedName;if(selected){if(!selected->machine.empty()||selected->path.size()>maxPathChars||selected->path.find(u'\0')!=selected->path.npos){fail(r,ERROR_INVALID_PARAMETER);return;}const auto full=wide(selected->path);const auto split=full.find_last_of(L'\\');if(split==full.npos||CompareStringOrdinal(full.data(),static_cast<int>(split),path.data(),static_cast<int>(path.size()),TRUE)!=CSTR_EQUAL||!safeName(full.substr(split+1))){fail(r,ERROR_INVALID_PARAMETER);return;}selectedName=full.substr(split+1);}
 Handle root(r);root.value=CreateFileW(path.c_str(),FILE_LIST_DIRECTORY|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);if(root.value==INVALID_HANDLE_VALUE){const auto error=osError();if(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND)r.state=State::Empty;else fail(r,error);return;}
 Info before;auto error=info(root.value,before);if(error){fail(r,error);return;}if(!(before.basic.FileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(before.basic.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)){fail(r,ERROR_NOT_SUPPORTED,State::Unsupported);return;}r.state=State::Empty;
 if(selected){auto entry=read(path+L"\\"+selectedName,r.scope,r,cancel,maxFileBytes);if(entry.identityComplete&&!(std::get<startup_core::FolderId>(entry.snapshot.id)==*selected))entryError(entry,ERROR_REVISION_MISMATCH,State::Stale);r.state=entry.snapshot.state;r.error=entry.error;r.entries.push_back(std::move(entry));}
 else{WIN32_FIND_DATAW data{};Handle find(r,true);find.value=FindFirstFileExW((path+L"\\*").c_str(),FindExInfoBasic,&data,FindExSearchNameMatch,nullptr,0);if(find.value==INVALID_HANDLE_VALUE){error=osError();if(error!=ERROR_FILE_NOT_FOUND)fail(r,error);}else{std::size_t total=0;for(;;){if(cancelled(cancel)){stop(r);break;}std::size_t n=0;while(n<_countof(data.cFileName)&&data.cFileName[n])++n;if(n==_countof(data.cFileName)){fail(r,ERROR_INVALID_DATA);break;}const std::wstring name(data.cFileName,n);if(name!=L"."&&name!=L".."){if(!safeName(name)){fail(r,ERROR_INVALID_NAME);break;}if(r.entries.size()>=maxEntries){fail(r,ERROR_MORE_DATA);break;}auto entry=read(path+L"\\"+name,r.scope,r,cancel,maxTotalBytes-total);const auto& observedRaw=std::get<startup_core::FolderState>(entry.snapshot.raw);const auto cost=observedRaw.content.size()+observedRaw.restoreMetadata.size()+entry.metadata.ownerGroupDacl.size();if(cost>maxTotalBytes-total){fail(r,ERROR_MORE_DATA,State::Partial);break;}total+=cost;for(const auto& previous:r.entries)if(CompareStringOrdinal(wide(std::get<startup_core::FolderId>(previous.snapshot.id).path).c_str(),-1,wide(std::get<startup_core::FolderId>(entry.snapshot.id).path).c_str(),-1,TRUE)==CSTR_EQUAL){entryError(entry,ERROR_DUP_NAME,State::Stale);break;}const auto rowError=entry.error.code;const auto rowState=entry.snapshot.state;r.entries.push_back(std::move(entry));if(rowError)fail(r,rowError,rowState==State::Stale?State::Stale:State::Partial);else if(!r.error.code)r.state=State::Known;if(rowError==ERROR_CANCELLED){r.cancelled=true;break;}}
  if(!FindNextFileW(find.value,&data)){error=osError();if(error!=ERROR_NO_MORE_FILES)fail(r,error);break;}
 }}}
 if(!r.cancelled){Info after;error=info(root.value,after);if(error||!sameInfo(before,after))fail(r,error?error:ERROR_RETRY,State::Stale);Handle reopened(r);reopened.value=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);if(reopened.value==INVALID_HANDLE_VALUE)fail(r,osError(),State::Stale);else{Info current;error=info(reopened.value,current);if(error||!sameId(before,current)||(current.basic.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))fail(r,error?error:ERROR_RETRY,State::Stale);}}
}
Result execute(Scope scope,const startup_core::FolderId* id,const Cancel& cancel){Result r;r.scope=scope;try{run(r,id,cancel);}catch(const std::bad_alloc&){fail(r,ERROR_NOT_ENOUGH_MEMORY);}catch(...){fail(r,ERROR_UNHANDLED_EXCEPTION);}if(r.cleanupError&&!r.error.code)fail(r,r.cleanupError);if(r.error.code==ERROR_CANCELLED)r.cancelled=true;if(r.state==State::Stale)for(auto& entry:r.entries)if(entry.snapshot.state==State::Known)entry.snapshot.state=State::Stale;return r;}
}
Result enumerate(Scope scope,const Cancel& cancel){return execute(scope,nullptr,cancel);}
Result inspect(const startup_core::FolderId& id,const Cancel& cancel){return execute(id.common?Scope::Common:Scope::User,&id,cancel);}
std::u16string knownPath(Scope scope){
 Result result;result.scope=scope;
 std::wstring path;
 if(scope==Scope::User||scope==Scope::Common)resolve(result,path);
 return result.sourcePath;
}
Result inspectPinned(void* file,const std::wstring& path,Scope scope,const Cancel& cancel){
 Result result;result.scope=scope;
 auto entry=readHeld(file,path,scope,result,cancel,maxFileBytes);
 result.state=entry.snapshot.state;result.error=entry.error;
 result.entries.push_back(std::move(entry));
 return result;
}
}
