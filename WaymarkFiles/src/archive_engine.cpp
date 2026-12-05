#define NOMINMAX
#include "archive_engine.hpp"
#include <bcrypt.h>
#include <oleauto.h>
#include <filesystem>
#include <map>
#include <set>
#include <memory>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <stdexcept>
#include <cstring>
#include "../third_party/7zip-26.06/CPP/Common/MyInitGuid.h"
#include "../third_party/7zip-26.06/CPP/7zip/Archive/IArchive.h"
#pragma comment(lib,"bcrypt.lib")
#pragma comment(lib,"oleaut32.lib")
#pragma comment(lib,"ole32.lib")
// Official IPassword.h ABI (group 5, interfaces 0x10 and 0x11).
Z7_DECL_IFACE_7ZIP(ICryptoGetTextPassword,5,0x10) { virtual HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR*) throw()=0; };
Z7_DECL_IFACE_7ZIP(ICryptoGetTextPassword2,5,0x11) { virtual HRESULT STDMETHODCALLTYPE CryptoGetTextPassword2(Int32*,BSTR*) throw()=0; };
namespace archive_engine { namespace {
namespace fs=std::filesystem;
struct Error { std::wstring text; bool cancelled=false; bool partial=false; };
[[noreturn]] void fail(const std::wstring& s) { throw Error{s}; }
void check(bool ok,const std::wstring& s) { if(!ok) fail(s+L" (Windows error "+std::to_wstring(GetLastError())+L")"); }
struct Handle {
 HANDLE h=INVALID_HANDLE_VALUE;
 Handle()=default; explicit Handle(HANDLE v):h(v){}
 ~Handle(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
 Handle(const Handle&)=delete; Handle& operator=(const Handle&)=delete;
 Handle(Handle&& x) noexcept:h(x.h){x.h=INVALID_HANDLE_VALUE;}
 Handle& operator=(Handle&& x) noexcept {if(this!=&x){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);h=x.h;x.h=INVALID_HANDLE_VALUE;}return *this;}
};
std::wstring fold(const std::wstring& s) { if(s.empty())return s;int n=LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_UPPERCASE,s.data(),(int)s.size(),nullptr,0,nullptr,nullptr,0);if(n<=0)fail(L"Cannot normalize filename case.");std::wstring result(n,L'\0');if(!LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_UPPERCASE,s.data(),(int)s.size(),result.data(),n,nullptr,nullptr,0))fail(L"Cannot normalize filename case.");return result; }
std::wstring absolute(const std::wstring& input) {
 const std::wstring s=input.compare(0,4,L"\\\\?\\")==0?input.substr(4):input;
 if(s.size()<3 || !iswalpha(s[0]) || s[1]!=L':' || (s[2]!=L'\\'&&s[2]!=L'/')) fail(L"An absolute local drive path is required.");
 auto p=fs::path(s).lexically_normal().wstring(); while(p.size()>3&&p.back()==L'\\')p.pop_back();
 if(p.find(L':',2)!=std::wstring::npos) fail(L"Alternate streams are not supported."); return L"\\\\?\\"+p;
}
bool within(const std::wstring& p,const std::wstring& base) { auto a=fold(p),b=fold(base); return a==b || (a.size()>b.size()&&a.compare(0,b.size(),b)==0&&a[b.size()]==L'\\'); }
DWORD attrs(const std::wstring& p) { return GetFileAttributesW(p.c_str()); }
Handle open(const std::wstring& p,DWORD access=GENERIC_READ,DWORD share=FILE_SHARE_READ,DWORD creation=OPEN_EXISTING) {
 Handle h(CreateFileW(p.c_str(),access,share,nullptr,creation,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));
 check(h.h!=INVALID_HANDLE_VALUE,L"Cannot open "+p); BY_HANDLE_FILE_INFORMATION i{};check(GetFileInformationByHandle(h.h,&i)!=0,L"Cannot inspect "+p);
 if(i.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)fail(L"Links and reparse points are not supported: "+p);return h;
}
constexpr wchar_t zoneStream[]=L":Zone.Identifier";
bool supportsStreams(HANDLE file) {
 DWORD flags=0;
 check(GetVolumeInformationByHandleW(file,nullptr,0,nullptr,nullptr,&flags,nullptr,0)!=0,
       L"Cannot determine whether the drive can preserve the downloaded-file mark");
 return (flags&FILE_NAMED_STREAMS)!=0;
}
std::vector<char> readZone(const std::wstring& source,HANDLE archive) {
 Handle stream(CreateFileW((source+zoneStream).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
                           OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
 if(stream.h==INVALID_HANDLE_VALUE){
  const DWORD error=GetLastError();
  if(error==ERROR_FILE_NOT_FOUND)return {};
  if((error==ERROR_INVALID_NAME||error==ERROR_INVALID_FUNCTION||error==ERROR_NOT_SUPPORTED)
     &&!supportsStreams(archive))return {};
  fail(L"Cannot read the archive downloaded-file mark (Windows error "+std::to_wstring(error)+L").");
 }
 // Copy the stream verbatim, including any referrer and host URL metadata.
 LARGE_INTEGER size{};
 check(GetFileSizeEx(stream.h,&size)!=0,L"Cannot size the archive downloaded-file mark");
 if(size.QuadPart>65536||size.QuadPart<=0)fail(L"The archive downloaded-file mark is empty or exceeds 64 KiB.");
 std::vector<char> bytes(static_cast<size_t>(size.QuadPart));
 DWORD read=0;
 check(ReadFile(stream.h,bytes.data(),static_cast<DWORD>(bytes.size()),&read,nullptr)!=0,
       L"Cannot read the archive downloaded-file mark");
 if(read!=bytes.size())fail(L"The archive downloaded-file mark could not be read completely.");
 return bytes;
}
void writeZone(const std::wstring& path,const std::vector<char>& bytes) {
 auto file=open(path,FILE_READ_ATTRIBUTES|FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE);
 FILETIME modified{};
 check(GetFileTime(file.h,nullptr,nullptr,&modified)!=0,L"Cannot read staged file timestamp");
 {
  Handle stream(CreateFileW((path+zoneStream).c_str(),GENERIC_WRITE,0,nullptr,
                            CREATE_NEW,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
  check(stream.h!=INVALID_HANDLE_VALUE,L"Cannot write the downloaded-file mark to "+path);
  DWORD written=0;
  check(WriteFile(stream.h,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr)!=0,
        L"Cannot write the downloaded-file mark to "+path);
  if(written!=bytes.size())fail(L"Could not write the complete downloaded-file mark to "+path);
  check(FlushFileBuffers(stream.h)!=0,L"Cannot save the downloaded-file mark on "+path);
 }
 check(SetFileTime(file.h,nullptr,nullptr,&modified)!=0,L"Cannot restore staged file timestamp");
}
std::vector<Handle> lockParents(const std::wstring& p,bool create) {
 std::vector<Handle> locks;size_t pos=p.compare(0,4,L"\\\\?\\")==0?7:3;std::wstring built=p.substr(0,pos);
 while(pos<p.size()) {auto end=p.find(L'\\',pos);if(end==p.npos)end=p.size();if(end==pos){++pos;continue;}if(built.back()!=L'\\')built+=L'\\';built+=p.substr(pos,end-pos);pos=end+1;auto a=attrs(built);
  if(a==INVALID_FILE_ATTRIBUTES&&create){check(CreateDirectoryW(built.c_str(),nullptr)!=0,L"Cannot create directory "+built);a=attrs(built);}
  if(a==INVALID_FILE_ATTRIBUTES || !(a&FILE_ATTRIBUTE_DIRECTORY))fail(L"Destination parent is not a directory: "+built);
  locks.push_back(open(built,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE));
 } return locks;
}std::wstring uniqueDir(const std::wstring& parent) { for(int n=0;n<100;n++){GUID g{};check(SUCCEEDED(CoCreateGuid(&g)),L"Cannot generate staging identity");wchar_t b[40];StringFromGUID2(g,b,40);auto p=(fs::path(parent)/(L".waymark-archive-"+std::wstring(b))).wstring();if(CreateDirectoryW(p.c_str(),nullptr))return p;if(GetLastError()!=ERROR_ALREADY_EXISTS)fail(L"Cannot create private staging directory: "+p+L" error "+std::to_wstring(GetLastError()));}fail(L"Cannot allocate staging directory."); }
// Enumerate only while a no-write/no-delete directory handle prevents reparse or identity changes.
void cleanOwnedDirectory(const std::wstring& path) {
 auto guard=open(path,GENERIC_READ,FILE_SHARE_READ);WIN32_FIND_DATAW data{};HANDLE find=FindFirstFileW((fs::path(path)/L"*").c_str(),&data);
 if(find!=INVALID_HANDLE_VALUE){do{if(wcscmp(data.cFileName,L".")==0||wcscmp(data.cFileName,L"..")==0)continue;auto child=(fs::path(path)/data.cFileName).wstring();
  if(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){if(!(data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))cleanOwnedDirectory(child);RemoveDirectoryW(child.c_str());}else DeleteFileW(child.c_str());
 }while(FindNextFileW(find,&data));FindClose(find);}
}
struct Stage {
 std::wstring path;Handle identity;
 explicit Stage(const std::wstring& parent):path(uniqueDir(parent)),identity(open(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE)){}
 ~Stage(){if(!path.empty()){try{cleanOwnedDirectory(path);identity=Handle();RemoveDirectoryW(path.c_str());}catch(...){/* Leave uncertain staging intact. */}}}
};void renameHandle(HANDLE h,const std::wstring& target) {
 const auto bytes=target.size()*sizeof(wchar_t);std::vector<unsigned char> data(sizeof(FILE_RENAME_INFO)+bytes);
 auto* r=reinterpret_cast<FILE_RENAME_INFO*>(data.data());r->ReplaceIfExists=FALSE;r->RootDirectory=nullptr;r->FileNameLength=(DWORD)bytes;memcpy(r->FileName,target.data(),bytes);
 check(SetFileInformationByHandle(h,FileRenameInfo,r,(DWORD)data.size())!=0,L"Cannot commit "+target);
}
struct Handler {GUID id{};std::wstring name;};
struct Module {
 Handle file; HMODULE module=nullptr;Func_CreateObject create=nullptr;std::vector<Handler> handlers;
 explicit Module(const Options& o) try {
  auto path=absolute(o.enginePath);auto locks=lockParents(fs::path(path).parent_path().wstring(),false);file=open(path);
  BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;
  check(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0,L"SHA256 unavailable");
  unsigned char digest[32]{};auto status=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0);
  if(status>=0){unsigned char buf[65536];DWORD got=0;while(ReadFile(file.h,buf,sizeof(buf),&got,nullptr)&&got){status=BCryptHashData(hash,buf,got,0);if(status<0)break;}if(status>=0)status=BCryptFinishHash(hash,digest,32,0);}
  if(hash)BCryptDestroyHash(hash);BCryptCloseAlgorithmProvider(alg,0);check(status>=0,L"Cannot hash archive engine");
  const wchar_t* hex=L"0123456789abcdef";std::wstring value;for(auto b:digest){value+=hex[b>>4];value+=hex[b&15];}
#if defined(_M_ARM64)
  const auto expected=L"61812c2d4ab562c23d1ab0f39d8e591fe5bbf3bf80318652f5bc3e4e9e0c6611";
#elif defined(_WIN64)
  const auto expected=L"500db9eb17f3c21b729ba41dd02ecfe1823da05028c7e4ba129084cc74cc364e";
#else
  const auto expected=L"af55cda37bb7c02b9dbc91786e33d2a86095ce83878fe79a820ea9e22ab1e5b1";
#endif
  if(value!=expected)fail(L"Archive engine SHA256 does not match pinned 7-Zip 26.06.");
  module=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
  check(module!=nullptr,L"Cannot load archive engine");wchar_t actual[32768]{};check(GetModuleFileNameW(module,actual,32768)!=0,L"Cannot verify loaded engine");
  auto loaded=open(actual);BY_HANDLE_FILE_INFORMATION a{},b{};check(GetFileInformationByHandle(file.h,&a)&&GetFileInformationByHandle(loaded.h,&b),L"Cannot verify engine identity");
  if(a.dwVolumeSerialNumber!=b.dwVolumeSerialNumber||a.nFileIndexHigh!=b.nFileIndexHigh||a.nFileIndexLow!=b.nFileIndexLow)fail(L"Loaded archive engine identity mismatch.");
  create=reinterpret_cast<Func_CreateObject>(GetProcAddress(module,"CreateObject"));if(!create)fail(L"Missing archive engine API.");
  auto countFormats=reinterpret_cast<Func_GetNumberOfFormats>(GetProcAddress(module,"GetNumberOfFormats"));auto getProperty=reinterpret_cast<Func_GetHandlerProperty2>(GetProcAddress(module,"GetHandlerProperty2"));UInt32 count=0;
  if(!countFormats||!getProperty||countFormats(&count)!=S_OK||count>1024)fail(L"Cannot discover archive handlers.");
  for(UInt32 i=0;i<count;i++){PROPVARIANT name{},id{};auto nhr=getProperty(i,NArchive::NHandlerPropID::kName,&name);auto ihr=getProperty(i,NArchive::NHandlerPropID::kClassID,&id);
   if(nhr==S_OK&&ihr==S_OK&&name.vt==VT_BSTR&&id.vt==VT_BSTR&&SysStringByteLen(id.bstrVal)==sizeof(GUID)){
    std::wstring n(name.bstrVal,SysStringLen(name.bstrVal));
    // Only fixture-proved handlers are enabled; discovery does not advertise every DLL capability.
    if(n==L"zip"||n==L"7z"||n==L"tar"||n==L"gzip"||n==L"bzip2"||n==L"xz"||n==L"Rar"||n==L"Rar5"){Handler h;h.name=n;memcpy(&h.id,id.bstrVal,sizeof(GUID));handlers.push_back(h);}
   }PropVariantClear(&name);PropVariantClear(&id);
  }if(handlers.empty())fail(L"No tested archive handlers are available.");
 } catch(...){if(module)FreeLibrary(module);throw;}
 ~Module(){if(module)FreeLibrary(module);}
};
template<class T> struct Com {T* p=nullptr;~Com(){if(p)p->Release();}T* operator->(){return p;} T** out(){return &p;}};
GUID formatGuid(Format f){GUID g={0x23170f69,0x40c1,0x278a,{0x10,0,0,1,0x10,0,0,0}};g.Data4[5]=f==Format::Zip?1:7;return g;}
#define REFCOUNT std::atomic<ULONG> refs{1}; ULONG STDMETHODCALLTYPE AddRef() throw() override{return ++refs;} ULONG STDMETHODCALLTYPE Release() throw() override{auto r=--refs;if(!r)delete this;return r;}
#define QI_BEGIN HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) throw() override{*out=nullptr;
#define QI_ONE(i) if(id==IID_##i){*out=static_cast<i*>(this);AddRef();return S_OK;}
#define QI_END return E_NOINTERFACE;}
struct Input final:IInStream {
 REFCOUNT Handle file;explicit Input(const std::wstring& p):file(open(p)){}
 QI_BEGIN QI_ONE(IInStream) QI_ONE(ISequentialInStream) if(id==IID_IUnknown){*out=static_cast<IInStream*>(this);AddRef();return S_OK;} QI_END
 HRESULT STDMETHODCALLTYPE Read(void* p,UInt32 n,UInt32* done) throw() override {DWORD d=0;BOOL ok=ReadFile(file.h,p,n,&d,nullptr);if(done)*done=d;return ok?S_OK:HRESULT_FROM_WIN32(GetLastError());}
 HRESULT STDMETHODCALLTYPE Seek(Int64 off,UInt32 origin,UInt64* pos) throw() override {LARGE_INTEGER a{},b{};a.QuadPart=off;if(!SetFilePointerEx(file.h,a,&b,origin))return HRESULT_FROM_WIN32(GetLastError());if(pos)*pos=b.QuadPart;return S_OK;}
};
struct State {const Options& options;std::atomic<bool> cancelled{false};std::atomic<uint64_t> written{0};uint64_t total=0;std::wstring current;Phase phase=Phase::Preflight;std::mutex mutex;
 explicit State(const Options& o):options(o){}
 HRESULT progress(uint64_t done){try{std::lock_guard<std::mutex> lock(mutex);if(options.progress&&!options.progress(Progress{done,total,current,phase}))cancelled=true;return cancelled?E_ABORT:S_OK;}catch(...){cancelled=true;return E_ABORT;}}
};
struct Output final:IOutStream {
 REFCOUNT Handle file;State* state;uint64_t limit;bool bounded;
 Output(const std::wstring& p,State* s,uint64_t lim,bool bound):file(open(p,GENERIC_READ|GENERIC_WRITE|DELETE,0,CREATE_NEW)),state(s),limit(lim),bounded(bound){}
 QI_BEGIN QI_ONE(IOutStream) QI_ONE(ISequentialOutStream) if(id==IID_IUnknown){*out=static_cast<IOutStream*>(this);AddRef();return S_OK;} QI_END
 HRESULT STDMETHODCALLTYPE Write(const void* p,UInt32 n,UInt32* done) throw() override {if(done)*done=0;if(state->cancelled)return E_ABORT;
  LARGE_INTEGER z{},pos{};if(!SetFilePointerEx(file.h,z,&pos,FILE_CURRENT))return E_FAIL;
  if((uint64_t)pos.QuadPart>limit||n>limit-(uint64_t)pos.QuadPart)return E_FAIL;
  if(bounded){auto old=state->written.fetch_add(n);if(old>state->options.limits.maxTotalBytes||n>state->options.limits.maxTotalBytes-old)return E_FAIL;}
  DWORD d=0;BOOL ok=WriteFile(file.h,p,n,&d,nullptr);if(done)*done=d;return ok&&d==n?S_OK:HRESULT_FROM_WIN32(ok?ERROR_WRITE_FAULT:GetLastError());}
 HRESULT STDMETHODCALLTYPE Seek(Int64 off,UInt32 origin,UInt64* pos) throw() override {LARGE_INTEGER a{},b{};a.QuadPart=off;if(!SetFilePointerEx(file.h,a,&b,origin))return HRESULT_FROM_WIN32(GetLastError());if(pos)*pos=b.QuadPart;return S_OK;}
 HRESULT STDMETHODCALLTYPE SetSize(UInt64 n) throw() override {if(n>limit)return E_FAIL;LARGE_INTEGER a{};a.QuadPart=n;if(!SetFilePointerEx(file.h,a,nullptr,FILE_BEGIN)||!SetEndOfFile(file.h))return E_FAIL;return S_OK;}
};
struct PasswordOpen final:IArchiveOpenCallback,ICryptoGetTextPassword {
 REFCOUNT State& state;explicit PasswordOpen(State& s):state(s){}
 QI_BEGIN QI_ONE(IArchiveOpenCallback) QI_ONE(ICryptoGetTextPassword) if(id==IID_IUnknown){*out=static_cast<IArchiveOpenCallback*>(this);AddRef();return S_OK;} QI_END
 HRESULT STDMETHODCALLTYPE SetTotal(const UInt64*,const UInt64* b) throw() override{if(b)state.total=*b;return state.progress(0);}
 HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64*,const UInt64* b) throw() override{return state.progress(b?*b:0);}
 HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* p) throw() override{*p=SysAllocStringLen(state.options.password.data(),(UINT)state.options.password.size());return *p?S_OK:E_OUTOFMEMORY;}
};
struct Variant {PROPVARIANT v{};~Variant(){PropVariantClear(&v);}};

void property(IInArchive* a,UInt32 i,PROPID id,Variant& v){if(a->GetProperty(i,id,&v.v)!=S_OK)fail(L"Cannot read archive entry metadata.");}
void readEntries(IInArchive* a,std::vector<Entry>& entries,const Options& o,const std::wstring& streamName=L"") {
 for(auto id:{kpidErrorFlags,kpidWarningFlags,kpidIsVolume,kpidVolumeIndex,kpidNumVolumes}){Variant v;if(a->GetArchiveProperty(id,&v.v)!=S_OK)fail(L"Cannot inspect archive integrity flags.");uint64_t n=0;if(v.v.vt==VT_BOOL)n=v.v.boolVal?1:0;else if(v.v.vt==VT_UI4)n=v.v.ulVal;else if(v.v.vt==VT_UI8)n=v.v.uhVal.QuadPart;if((id==kpidNumVolumes?n>1:n!=0))fail(L"Archive has integrity warnings or requires multipart volumes, which are not supported.");}
 UInt32 count=0;if(a->GetNumberOfItems(&count)!=S_OK||count>o.limits.maxEntries)fail(L"Archive entry count exceeds limit.");entries.clear();entries.reserve(count);
 for(UInt32 i=0;i<count;i++) {Entry e;Variant p,d,s,t;property(a,i,kpidPath,p);property(a,i,kpidIsDir,d);property(a,i,kpidSize,s);property(a,i,kpidMTime,t);
  if(p.v.vt==VT_BSTR&&SysStringLen(p.v.bstrVal))e.path.assign(p.v.bstrVal,SysStringLen(p.v.bstrVal));else if(count==1&&!streamName.empty())e.path=streamName;else fail(L"Archive entry has no safe filename.");e.directory=d.v.vt==VT_BOOL&&d.v.boolVal!=VARIANT_FALSE;
  if(!e.directory&&s.v.vt!=VT_UI8){if(streamName.empty())fail(L"Archive entry has unknown expansion size.");e.sizeKnown=false;}if(s.v.vt==VT_UI8)e.size=s.v.uhVal.QuadPart;if(t.v.vt==VT_FILETIME)e.modified=t.v.filetime;
  for(auto id:{kpidSymLink,kpidHardLink,kpidNtReparse,kpidIsAltStream,kpidIsAnti,kpidSplitBefore,kpidSplitAfter}){Variant v;property(a,i,id,v);if((v.v.vt==VT_BSTR&&SysStringLen(v.v.bstrVal))||(v.v.vt==VT_BOOL&&v.v.boolVal)||(v.v.vt==VT_UI4&&v.v.ulVal)||(v.v.vt==VT_UI8&&v.v.uhVal.QuadPart))fail(L"Archive contains links, alternate streams, or special entries.");}
  Variant at,px;property(a,i,kpidAttrib,at);property(a,i,kpidPosixAttrib,px);if(at.v.vt==VT_UI4&&(at.v.ulVal&FILE_ATTRIBUTE_REPARSE_POINT))fail(L"Archive contains reparse entries.");if(at.v.vt==VT_UI4&&(at.v.ulVal&0x8000)){auto mode=(at.v.ulVal>>16)&0170000;if(mode&&mode!=0100000&&mode!=0040000)fail(L"Archive contains a Unix link or special file.");if(mode&&(e.directory!=(mode==0040000)))fail(L"Archive has inconsistent entry types.");}if(px.v.vt==VT_UI4){auto mode=px.v.ulVal&0170000;if(mode&&mode!=0100000&&mode!=0040000)fail(L"Archive contains special file entries.");}entries.push_back(e);
 }std::wstring error;if(!ValidateEntries(entries,o.limits,error))fail(error);
}
std::wstring openArchive(Module& m,const std::wstring& source,State& state,Com<IInArchive>& archive,Com<Input>& input) {
 input.p=new Input(source);Com<PasswordOpen> callback;callback.p=new PasswordOpen(state);
 for(auto& handler:m.handlers) {if(m.create(&handler.id,&IID_IInArchive,reinterpret_cast<void**>(archive.out()))!=S_OK)continue;UInt64 zero=0;input->Seek(0,0,nullptr);auto hr=archive->Open(input.p,&zero,callback.p);if(hr==S_OK)return handler.name;archive.p->Release();archive.p=nullptr;if(state.cancelled)throw Error{L"Cancelled.",true};}
 fail(L"Cannot open a supported archive (invalid data, unsupported format, or incorrect password).");
}
std::wstring streamFilename(const std::wstring& source,const std::wstring& handler){if(handler!=L"gzip"&&handler!=L"bzip2"&&handler!=L"xz")return L"";auto p=fs::path(source);auto name=p.stem().wstring();auto ext=fold(p.extension().wstring());if(ext==L".TGZ"||ext==L".TBZ"||ext==L".TBZ2"||ext==L".TXZ")name+=L".tar";return name;}Result errorResult(const Error& e,const std::wstring& out){Result r;r.status=e.partial?Status::Partial:(e.cancelled?Status::Cancelled:Status::Failed);r.message=e.text;r.output=out;return r;}
} // namespace
bool ValidateEntries(std::vector<Entry>& entries,const Limits& lim,std::wstring& error) {
 if(entries.size()>lim.maxEntries){error=L"Archive entry limit exceeded.";return false;}uint64_t total=0;std::map<std::wstring,bool> names;
 for(auto& e:entries){auto& p=e.path;std::replace(p.begin(),p.end(),L'/',L'\\');while(p.compare(0,2,L".\\")==0)p.erase(0,2);if(e.directory&&!p.empty()&&p.back()==L'\\')p.pop_back();
  if(p.empty()||p.size()>lim.maxPathChars||p.front()==L'\\'||p.find(L':')!=p.npos){error=L"Unsafe archive path: "+p;return false;}
  size_t start=0;while(start<p.size()){auto end=p.find(L'\\',start);if(end==p.npos)end=p.size();auto c=p.substr(start,end-start);auto stem=fold(c.substr(0,c.find(L'.')));
   bool reserved=stem==L"CON"||stem==L"PRN"||stem==L"AUX"||stem==L"NUL"||stem==L"CLOCK$"||stem==L"CONIN$"||stem==L"CONOUT$"||((stem.size()==4)&&(stem.substr(0,3)==L"COM"||stem.substr(0,3)==L"LPT")&&((stem[3]>=L'1'&&stem[3]<=L'9')||stem[3]==0xB9||stem[3]==0xB2||stem[3]==0xB3));
   if(c.empty()||c==L"."||c==L".."||c.back()==L'.'||c.back()==L' '||reserved||std::any_of(c.begin(),c.end(),[](wchar_t ch){return ch<32||wcschr(L"<>\"|?*",ch)!=nullptr;})){error=L"Unsafe archive component: "+p;return false;}start=end+1;
  }auto key=fold(p);if(!names.emplace(key,e.directory).second){error=L"Duplicate archive path: "+p;return false;}
  if(e.size>lim.maxFileBytes||total>lim.maxTotalBytes||e.size>lim.maxTotalBytes-total){error=L"Archive expansion limit exceeded.";return false;}total+=e.size;
 }for(auto& item:names){size_t n=0;while((n=item.first.find(L'\\',n))!=std::wstring::npos){auto it=names.find(item.first.substr(0,n));if(it!=names.end()&&!it->second){error=L"Archive file/directory conflict.";return false;}++n;}}return true;
}
Result List(const std::wstring& source,const Options& o,std::vector<Entry>& entries) {try{Module m(o);State state(o);Com<IInArchive>a;Com<Input>in;auto path=absolute(source);auto locks=lockParents(fs::path(path).parent_path().wstring(),false);auto handler=openArchive(m,path,state,a,in);readEntries(a.p,entries,o,streamFilename(path,handler));Result r;r.status=Status::Complete;r.items=entries.size();r.message=L"Archive preflight complete.";return r;}catch(const Error& e){entries.clear();return errorResult(e,source);}catch(...){entries.clear();return errorResult(Error{L"Archive operation failed."},source);}}
} // namespace archive_engine
namespace archive_engine { namespace {
struct Decode final:IArchiveExtractCallback,ICryptoGetTextPassword {
 REFCOUNT State& state;const std::vector<Entry>& entries;std::wstring staging;Output* current=nullptr;UInt32 index=0;uint64_t finished=0;bool bad=false;std::wstring detail;
 Decode(State& s,const std::vector<Entry>& e,const std::wstring& p):state(s),entries(e),staging(p){}
 ~Decode(){if(current)current->Release();}
 QI_BEGIN QI_ONE(IArchiveExtractCallback) QI_ONE(ICryptoGetTextPassword) QI_ONE(IProgress) if(id==IID_IUnknown){*out=static_cast<IArchiveExtractCallback*>(this);AddRef();return S_OK;} QI_END
 HRESULT STDMETHODCALLTYPE SetTotal(UInt64 n) throw() override{state.total=n;return state.progress(0);}
 HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64* n) throw() override{return state.progress(n?*n:0);}
 HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* p) throw() override{*p=SysAllocStringLen(state.options.password.data(),(UINT)state.options.password.size());return *p?S_OK:E_OUTOFMEMORY;}
 HRESULT STDMETHODCALLTYPE GetStream(UInt32 i,ISequentialOutStream** out,Int32 mode) throw() override {
  *out=nullptr;try{if(state.cancelled)return E_ABORT;if(i>=entries.size()||current)return E_FAIL;index=i;if(mode!=NArchive::NExtract::NAskMode::kExtract)return S_OK;auto& e=entries[i];{std::lock_guard<std::mutex> guard(state.mutex);state.current=e.path;}
   auto p=(fs::path(staging)/e.path).wstring();auto parents=lockParents(fs::path(p).parent_path().wstring(),true);
   if(e.directory){if(!CreateDirectoryW(p.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return E_FAIL;return S_OK;}
   current=new Output(p,&state,e.sizeKnown?e.size:state.options.limits.maxFileBytes,true);*out=static_cast<ISequentialOutStream*>(current);current->AddRef();return S_OK;
  }catch(const Error& e){bad=true;detail=e.text;return E_FAIL;}catch(...){bad=true;return E_FAIL;}}
 HRESULT STDMETHODCALLTYPE PrepareOperation(Int32) throw() override{return state.cancelled?E_ABORT:S_OK;}
 HRESULT STDMETHODCALLTYPE SetOperationResult(Int32 result) throw() override {
  if(result!=NArchive::NExtract::NOperationResult::kOK){bad=true;detail=L" operation result "+std::to_wstring(result);}
  if(current){LARGE_INTEGER n{};if(!GetFileSizeEx(current->file.h,&n)||(entries[index].sizeKnown&&(uint64_t)n.QuadPart!=entries[index].size))bad=true;
   auto& time=entries[index].modified;if(state.options.preserveModified&&(time.dwLowDateTime||time.dwHighDateTime)&&!SetFileTime(current->file.h,nullptr,nullptr,&time))bad=true;
   if(!FlushFileBuffers(current->file.h))bad=true;current->Release();current=nullptr;
  }++finished;return bad?E_FAIL:S_OK;
 }
};
struct Source {Entry entry;std::wstring path;Handle lock;BY_HANDLE_FILE_INFORMATION identity{};};
void gather(const std::wstring& path,const std::wstring& name,std::vector<Source>& sources,const Options& o) {
 if(sources.size()>=o.limits.maxEntries)fail(L"Source entry limit exceeded.");Source s;s.path=path;s.lock=open(path);check(GetFileInformationByHandle(s.lock.h,&s.identity)!=0,L"Cannot inspect source.");s.entry.path=name;s.entry.directory=(s.identity.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;s.entry.size=s.entry.directory?0:((uint64_t)s.identity.nFileSizeHigh<<32)|s.identity.nFileSizeLow;s.entry.modified=s.identity.ftLastWriteTime;sources.push_back(std::move(s));
 if(sources.back().entry.directory){WIN32_FIND_DATAW data{};HANDLE f=FindFirstFileW((fs::path(path)/L"*").c_str(),&data);if(f==INVALID_HANDLE_VALUE){if(GetLastError()==ERROR_FILE_NOT_FOUND)return;fail(L"Cannot enumerate source directory.");}
  try{do{if(wcscmp(data.cFileName,L".")==0||wcscmp(data.cFileName,L"..")==0)continue;gather((fs::path(path)/data.cFileName).wstring(),(fs::path(name)/data.cFileName).wstring(),sources,o);}while(FindNextFileW(f,&data));if(GetLastError()!=ERROR_NO_MORE_FILES)fail(L"Source directory enumeration failed.");FindClose(f);}catch(...){FindClose(f);throw;}}
}
struct Encode final:IArchiveUpdateCallback,ICryptoGetTextPassword2 {
 REFCOUNT State& state;std::vector<Source>& sources;uint64_t finished=0;bool bad=false;
 Encode(State& s,std::vector<Source>& v):state(s),sources(v){}
 QI_BEGIN QI_ONE(IArchiveUpdateCallback) QI_ONE(ICryptoGetTextPassword2) QI_ONE(IProgress) if(id==IID_IUnknown){*out=static_cast<IArchiveUpdateCallback*>(this);AddRef();return S_OK;} QI_END
 HRESULT STDMETHODCALLTYPE SetTotal(UInt64 n) throw() override{state.total=n;return state.progress(0);}
 HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64* n) throw() override{return state.progress(n?*n:0);}
 HRESULT STDMETHODCALLTYPE CryptoGetTextPassword2(Int32* defined,BSTR* p) throw() override{*defined=!state.options.password.empty();*p=SysAllocStringLen(state.options.password.data(),(UINT)state.options.password.size());return *p?S_OK:E_OUTOFMEMORY;}
 HRESULT STDMETHODCALLTYPE GetUpdateItemInfo(UInt32 i,Int32* data,Int32* props,UInt32* old) throw() override{if(i>=sources.size())return E_FAIL;*data=1;*props=1;*old=(UInt32)-1;return state.cancelled?E_ABORT:S_OK;}
 HRESULT STDMETHODCALLTYPE GetProperty(UInt32 i,PROPID id,PROPVARIANT* v) throw() override{if(i>=sources.size())return E_FAIL;v->vt=VT_EMPTY;auto& e=sources[i].entry;
  if(id==kpidPath){v->vt=VT_BSTR;v->bstrVal=SysAllocStringLen(e.path.data(),(UINT)e.path.size());return v->bstrVal?S_OK:E_OUTOFMEMORY;}
  if(id==kpidIsDir){v->vt=VT_BOOL;v->boolVal=e.directory?VARIANT_TRUE:VARIANT_FALSE;}if(id==kpidSize){v->vt=VT_UI8;v->uhVal.QuadPart=e.size;}if(id==kpidMTime){v->vt=VT_FILETIME;v->filetime=e.modified;}return S_OK;}
 HRESULT STDMETHODCALLTYPE GetStream(UInt32 i,ISequentialInStream** out) throw() override {*out=nullptr;try{if(state.cancelled)return E_ABORT;if(i>=sources.size())return E_FAIL;auto& s=sources[i];{std::lock_guard<std::mutex> guard(state.mutex);state.current=s.entry.path;}if(!s.entry.directory)*out=new Input(s.path);return S_OK;}catch(...){bad=true;return E_FAIL;}}
 HRESULT STDMETHODCALLTYPE SetOperationResult(Int32 result) throw() override{if(result)bad=true;++finished;return bad?E_FAIL:S_OK;}
};
struct Change {std::wstring target,backup;Handle oldFile,newFile;bool backedUp=false,installed=false;};
// Existing destination files stay locked, and are renamed through their verified handles.
void commitFile(const std::wstring& source,const std::wstring& target,Stage& stage,std::vector<Change>& changes,Handle existing=Handle()) {
 Change c;c.target=target;auto a=attrs(target);
 if(existing.h!=INVALID_HANDLE_VALUE){c.oldFile=std::move(existing);c.backup=(fs::path(stage.path)/(L"backup-"+std::to_wstring(changes.size()))).wstring();}
 else if(a!=INVALID_FILE_ATTRIBUTES)fail(L"Destination changed after preflight: "+target);
 c.newFile=open(source,GENERIC_READ|DELETE,FILE_SHARE_READ);changes.push_back(std::move(c));auto& change=changes.back();
 if(change.oldFile.h!=INVALID_HANDLE_VALUE){renameHandle(change.oldFile.h,change.backup);change.backedUp=true;}
 renameHandle(change.newFile.h,target);change.installed=true;
}
bool rollback(std::vector<Change>& changes) {
 bool ok=true;for(auto it=changes.rbegin();it!=changes.rend();++it){try{if(it->installed){FILE_DISPOSITION_INFO d{TRUE};check(SetFileInformationByHandle(it->newFile.h,FileDispositionInfo,&d,sizeof(d))!=0,L"Rollback removal failed.");it->newFile=Handle();}if(it->backedUp)renameHandle(it->oldFile.h,it->target);}catch(...){ok=false;}}return ok;
}std::wstring renamed(const std::wstring& target,const std::set<std::wstring>& reserved) {fs::path p(target);for(unsigned n=2;n<100000;n++){auto v=(p.parent_path()/(p.stem().wstring()+L" ("+std::to_wstring(n)+L")"+p.extension().wstring())).wstring();if(attrs(v)==INVALID_FILE_ATTRIBUTES&&!reserved.count(fold(v)))return v;}fail(L"Cannot find an unused destination name.");}
DWORD destinationAttrs(const std::wstring& path) {
 const DWORD a=attrs(path);
 if(a==INVALID_FILE_ATTRIBUTES){const DWORD error=GetLastError();if(error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_PATH_NOT_FOUND)fail(L"Cannot inspect destination: "+path+L" (Windows error "+std::to_wstring(error)+L")");}
 return a;
}
struct PlannedDirectory {std::wstring path;FILETIME modified{};Handle lock;bool created=false;};
// The sorted paths put parents before descendants. Existing folders stay locked from preflight.
using DirectoryPlan=std::map<std::wstring,PlannedDirectory>;
PlannedDirectory& planDirectory(const std::wstring& target,const std::wstring& parent,DirectoryPlan& directories) {
 std::vector<fs::path> pending;
 std::wstring existing=parent;
 for(auto p=fs::path(target);p.wstring()!=parent;p=p.parent_path()){
  const auto it=directories.find(fold(p.wstring()));
  if(it!=directories.end()){if(pending.empty())return it->second;existing=it->second.path;break;}
  pending.push_back(p.filename());
 }
 PlannedDirectory* result=nullptr;
 for(auto part=pending.rbegin();part!=pending.rend();++part){
  auto path=(fs::path(existing)/ *part).wstring();
  PlannedDirectory entry;entry.path=path;
  const auto a=destinationAttrs(path);
  if(a!=INVALID_FILE_ATTRIBUTES){
   if(!(a&FILE_ATTRIBUTE_DIRECTORY))fail(L"Destination parent is not a directory: "+path);
   entry.lock=open(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE);
  }
  result=&directories.emplace(fold(path),std::move(entry)).first->second;
  existing=std::move(path);
 }
 return *result;
}
bool rollbackDirectories(DirectoryPlan& directories) {
 bool complete=true;
 for(auto it=directories.rbegin();it!=directories.rend();++it){
  auto& directory=it->second;
  if(!directory.created)continue;
  try{
   BY_HANDLE_FILE_INFORMATION expected{},actual{};
   check(GetFileInformationByHandle(directory.lock.h,&expected)!=0,L"Cannot identify created directory.");
   // Holding DELETE on a parent would block the child renames. Verify identity when reacquiring it for rollback.
   directory.lock=Handle();
   if(destinationAttrs(directory.path)==INVALID_FILE_ATTRIBUTES)continue;
   auto deleting=open(directory.path,FILE_READ_ATTRIBUTES|DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE);
   check(GetFileInformationByHandle(deleting.h,&actual)!=0,L"Cannot verify rollback directory.");
   if(!(actual.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||expected.dwVolumeSerialNumber!=actual.dwVolumeSerialNumber||
      expected.nFileIndexHigh!=actual.nFileIndexHigh||expected.nFileIndexLow!=actual.nFileIndexLow){complete=false;continue;}
   FILE_DISPOSITION_INFO remove{TRUE}; // Windows refuses this for directories containing unrelated files.
   if(!SetFileInformationByHandle(deleting.h,FileDispositionInfo,&remove,sizeof(remove)))complete=false;
  }catch(...){complete=false;}
 }
 return complete;
}
} // namespace
Result Compress(const std::vector<std::wstring>& inputs,const std::wstring& output,Format format,const Options& o) {
 std::wstring dest=output;try{
  dest=absolute(output);if(inputs.empty())fail(L"No source files selected.");if(o.level>9)fail(L"Compression level must be between 0 and 9.");if(o.encryptNames&&(format!=Format::SevenZip||o.password.empty()))fail(L"Encrypted names require 7z format and a password.");
  auto parents=lockParents(fs::path(dest).parent_path().wstring(),false);Handle approvedOutput;if(attrs(dest)!=INVALID_FILE_ATTRIBUTES){if(!o.replaceOutput)fail(L"Output exists; replacement must be explicitly approved.");approvedOutput=open(dest);}
  std::vector<std::vector<Handle>> sourceParentLocks;std::vector<Source> sources;for(auto& input:inputs){auto p=absolute(input);if(within(dest,p))fail(L"Archive output cannot be inside or alias a selected source.");sourceParentLocks.push_back(lockParents(fs::path(p).parent_path().wstring(),false));gather(p,fs::path(p).filename().wstring(),sources,o);}
  std::vector<Entry> entries;for(auto& s:sources)entries.push_back(s.entry);std::wstring error;if(!ValidateEntries(entries,o.limits,error))fail(error);
  // File IDs also catch hard-linked output aliases.
  if(approvedOutput.h!=INVALID_HANDLE_VALUE){BY_HANDLE_FILE_INFORMATION info{};GetFileInformationByHandle(approvedOutput.h,&info);for(auto& s:sources)if(info.dwVolumeSerialNumber==s.identity.dwVolumeSerialNumber&&info.nFileIndexHigh==s.identity.nFileIndexHigh&&info.nFileIndexLow==s.identity.nFileIndexLow)fail(L"Output aliases a source file.");}
  Module m(o);State state(o);if(state.progress(0)!=S_OK)throw Error{L"Cancelled.",true};Stage stage(fs::path(dest).parent_path().wstring());auto temp=(fs::path(stage.path)/L"created.archive").wstring();
  Com<IOutArchive> archive;auto guid=formatGuid(format);if(m.create(&guid,&IID_IOutArchive,reinterpret_cast<void**>(archive.out()))!=S_OK)fail(L"Archive creation handler unavailable.");
  Com<ISetProperties> props;if(archive->QueryInterface(IID_ISetProperties,reinterpret_cast<void**>(props.out()))!=S_OK)fail(L"Compression options unavailable.");
  const wchar_t* names[]={L"x",L"he",L"em"};PROPVARIANT values[3]{};values[0].vt=VT_UI4;values[0].ulVal=o.level;UInt32 count=1;
  if(format==Format::SevenZip){values[1].vt=VT_BOOL;values[1].boolVal=o.encryptNames?VARIANT_TRUE:VARIANT_FALSE;count=2;}else if(!o.password.empty()){names[1]=L"em";values[1].vt=VT_BSTR;values[1].bstrVal=SysAllocString(L"AES256");count=2;}
  auto ph=props->SetProperties(names,values,count);if(values[1].vt==VT_BSTR)SysFreeString(values[1].bstrVal);if(ph!=S_OK)fail(L"Compression options were rejected.");
  Com<Encode> callback;callback.p=new Encode(state,sources);Com<Output> stream;stream.p=new Output(temp,&state,o.limits.maxTotalBytes,false);
  state.phase=Phase::Compressing;auto hr=archive->UpdateItems(stream.p,(UInt32)sources.size(),callback.p);if(state.cancelled)throw Error{L"Cancelled; output was not changed.",true};if(hr!=S_OK||callback->bad)fail(L"Compression failed; output was not changed.");check(FlushFileBuffers(stream->file.h)!=0,L"Cannot flush archive output.");stream.p->Release();stream.p=nullptr;
  for(auto& s:sources){BY_HANDLE_FILE_INFORMATION now{};check(GetFileInformationByHandle(s.lock.h,&now)!=0,L"Cannot recheck source identity.");if(memcmp(&now.ftLastWriteTime,&s.identity.ftLastWriteTime,sizeof(FILETIME))||now.nFileSizeHigh!=s.identity.nFileSizeHigh||now.nFileSizeLow!=s.identity.nFileSizeLow)fail(L"Source changed while archiving.");}
  state.phase=Phase::Committing;if(state.progress(state.total)!=S_OK)throw Error{L"Cancelled; output was not changed.",true};
  if(approvedOutput.h!=INVALID_HANDLE_VALUE){auto old=open(dest,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE);BY_HANDLE_FILE_INFORMATION original{},current{};check(GetFileInformationByHandle(approvedOutput.h,&original)&&GetFileInformationByHandle(old.h,&current),L"Cannot verify approved output identity.");if(original.dwVolumeSerialNumber!=current.dwVolumeSerialNumber||original.nFileIndexHigh!=current.nFileIndexHigh||original.nFileIndexLow!=current.nFileIndexLow)fail(L"Output identity changed since approval.");approvedOutput=Handle();auto backup=(fs::path(stage.path)/L"previous.archive").wstring();
   if(!ReplaceFileW(dest.c_str(),temp.c_str(),backup.c_str(),0,nullptr,nullptr)){
    DWORD code=GetLastError();if(attrs(backup)!=INVALID_FILE_ATTRIBUTES){try{
     if(attrs(dest)==INVALID_FILE_ATTRIBUTES){auto recovery=open(backup,GENERIC_READ|DELETE,FILE_SHARE_READ|FILE_SHARE_DELETE);renameHandle(recovery.h,dest);}
     else{auto currentOutput=open(dest,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE);BY_HANDLE_FILE_INFORMATION identity{};check(GetFileInformationByHandle(currentOutput.h,&identity)!=0,L"Cannot verify failed replacement identity.");if(identity.dwVolumeSerialNumber!=original.dwVolumeSerialNumber||identity.nFileIndexHigh!=original.nFileIndexHigh||identity.nFileIndexLow!=original.nFileIndexLow)fail(L"Failed replacement left an uncertain destination.");}
    }catch(...){auto recoveryPath=stage.path;stage.path.clear();throw Error{L"Archive replacement failed; original recovery files retained at "+recoveryPath,false,true};}}
    fail(L"Atomic archive replacement failed (Windows error "+std::to_wstring(code)+L").");
   }
  }else{if(attrs(dest)!=INVALID_FILE_ATTRIBUTES)fail(L"Output appeared during compression; operation was not committed.");auto created=open(temp,GENERIC_READ|DELETE,FILE_SHARE_READ);renameHandle(created.h,dest);}
  Result r;r.status=Status::Complete;r.items=sources.size();r.output=dest;r.message=L"Archive created.";return r;
 }catch(const Error& e){return errorResult(e,dest);}catch(...){return errorResult(Error{L"Archive creation failed; output was not changed."},dest);}
}
Result Extract(const std::wstring& source,const std::wstring& destination,const Options& o) {
 std::wstring dest=destination;try{
  dest=absolute(destination);if(dest.size()<=7)fail(L"Extract into a named folder, not a drive root.");auto parent=fs::path(dest).parent_path().wstring();auto locks=lockParents(parent,false);auto sourcePath=absolute(source);auto sourceLocks=lockParents(fs::path(sourcePath).parent_path().wstring(),false);if(within(sourcePath,dest))fail(L"Source archive must be outside the destination folder.");
  Module m(o);State state(o);Com<IInArchive>a;Com<Input>in;auto handler=openArchive(m,sourcePath,state,a,in);std::vector<Entry> entries;readEntries(a.p,entries,o,streamFilename(sourcePath,handler));uint64_t total=0;for(auto& e:entries)total+=e.size;
  ULARGE_INTEGER free{};check(GetDiskFreeSpaceExW(parent.c_str(),&free,nullptr,nullptr)!=0,L"Cannot check free space.");if(total>free.QuadPart)fail(L"Insufficient free space for extraction.");
  Stage stage(parent);auto data=(fs::path(stage.path)/L"data").wstring();check(CreateDirectoryW(data.c_str(),nullptr)!=0,L"Cannot create staging data directory.");
  Com<Decode> callback;callback.p=new Decode(state,entries,data);if(state.progress(0)!=S_OK)throw Error{L"Cancelled.",true};state.phase=Phase::Extracting;auto hr=a->Extract(nullptr,(UInt32)-1,0,callback.p);if(state.cancelled)throw Error{L"Cancelled; destination files were not changed.",true};if(hr!=S_OK||callback->bad||callback->finished!=entries.size())fail(L"Archive decode or checksum failed; destination files were not changed. HRESULT="+std::to_wstring(hr)+L" callbacks="+std::to_wstring(callback->finished)+L" entries="+std::to_wstring(entries.size())+L" bad="+std::to_wstring(callback->bad)+L" "+callback->detail);
  a->Close();
  // Validate every destination and collision before committing the first file.
  struct Planned {std::wstring source,target;Handle existing;};
  std::vector<Planned> plan;std::set<std::wstring> reserved,assigned;DirectoryPlan directories;uint64_t skipped=0;
  planDirectory(dest,parent,directories);
  for(auto& e:entries)if(!e.directory)reserved.insert(fold((fs::path(dest)/e.path).wstring()));
  for(auto& e:entries){
   auto path=fs::path(dest)/e.path;if(path.native().size()>32700)fail(L"Destination path is too long.");
   if(e.directory){planDirectory(path.wstring(),parent,directories).modified=e.modified;continue;}
   const auto& folder=planDirectory(path.parent_path().wstring(),parent,directories);
   auto target=(fs::path(folder.path)/path.filename()).wstring();auto at=destinationAttrs(target);
   if(at!=INVALID_FILE_ATTRIBUTES){if(at&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))fail(L"Unsafe or conflicting destination: "+target);if(o.collision==Collision::Fail)fail(L"Destination exists: "+target);if(o.collision==Collision::Skip){++skipped;continue;}if(o.collision==Collision::Rename)target=renamed(target,reserved);}
   reserved.insert(fold(target));if(!assigned.insert(fold(target)).second)fail(L"Destination collision after renaming.");Planned p;p.source=(fs::path(data)/e.path).wstring();p.target=target;if(at!=INVALID_FILE_ATTRIBUTES&&o.collision==Collision::Replace)p.existing=open(target,GENERIC_READ|DELETE,FILE_SHARE_READ);plan.push_back(std::move(p));
  }
  const auto zone=readZone(sourcePath,in->file.h);
  const bool lostZone=!zone.empty()&&!plan.empty()&&
      !(o.destinationStreams?o.destinationStreams(stage.identity.h):supportsStreams(stage.identity.h));
  if(!zone.empty()&&!lostZone)for(const auto& file:plan){
   if(state.progress(state.written)!=S_OK)throw Error{L"Cancelled; destination files were not changed.",true};
   auto parents=lockParents(fs::path(file.source).parent_path().wstring(),false);
   writeZone(file.source,zone);
  }
  state.phase=Phase::Committing;std::vector<Change> changes;changes.reserve(plan.size());
  const auto checkCancel=[&]{if(state.progress(state.written)!=S_OK)throw Error{L"Cancelled; changes were rolled back.",true};};
  try{
   for(auto& entry:directories){auto& directory=entry.second;if(directory.lock.h!=INVALID_HANDLE_VALUE)continue;
    checkCancel();
    check(CreateDirectoryW(directory.path.c_str(),nullptr)!=0,L"Cannot create directory "+directory.path);
    directory.created=true;
    auto held=open(directory.path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE);
    BY_HANDLE_FILE_INFORMATION info{};
    check(GetFileInformationByHandle(held.h,&info)&&(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY),L"Created destination is no longer a directory: "+directory.path);
    directory.lock=std::move(held);
   }
   for(auto& p:plan){checkCancel();commitFile(p.source,p.target,stage,changes,std::move(p.existing));}
  }catch(...){
   const bool filesRestored=rollback(changes);
   const bool directoriesRestored=rollbackDirectories(directories);
   if(!filesRestored){auto recovery=std::move(stage.path);stage.path.clear();return errorResult(Error{L"Commit interrupted; rollback incomplete. Recovery files retained at "+recovery,false,true},dest);}
   if(!directoriesRestored)return errorResult(Error{L"Commit interrupted; rollback incomplete. Some created folders remain in "+dest,false,true},dest);
   throw;
  }
  bool timeErrors=false;
  if(o.preserveModified)for(auto it=directories.rbegin();it!=directories.rend();++it){
   const auto& directory=it->second;const auto& time=directory.modified;
   if((!directory.created&&o.collision==Collision::Skip)||(!time.dwLowDateTime&&!time.dwHighDateTime))continue;
   try{auto h=open(directory.path,FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE);if(!SetFileTime(h.h,nullptr,nullptr,&time))timeErrors=true;}catch(...){timeErrors=true;}
  }
  Result r;r.status=(skipped||timeErrors)?Status::Partial:Status::Complete;r.items=plan.size();r.skipped=skipped;r.output=dest;r.message=timeErrors?L"Extraction data committed; some directory modified times could not be preserved.":(skipped?L"Extraction finished; existing files were skipped.":L"Extraction complete.");
  if(lostZone)r.message+=L"\r\nDownloaded-file mark could not be kept on this drive.";
  return r;
 }catch(const Error& e){return errorResult(e,dest);}catch(...){return errorResult(Error{L"Extraction failed."},dest);}
}
} // namespace archive_engine




















