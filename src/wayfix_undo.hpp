#pragma once
// WayFix Undo that survives closing WayFix and restarting Windows (0.9.9 item 2, phase A).
// One run (one Apply) is one folder: %LOCALAPPDATA%\Waymark\WayFix\Undo\<run id>\run.txt holds a line per fix and per
// change, and N.before / N.after hold the file copies a file change needs. Kept 30 days, at most 64 MB in all. Same place
// rule as the findings board: in WinPE the X: RAM disk (Undo ends at restart); in memory only when Local AppData is not
// usable, and always in test and preview builds (maintainer decisions, 11 Dec 2026).
// This header only stores and reads records; windows_fixes_core.hpp makes the changes and puts them back.
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include "atomic_text_save.hpp"
#include "job_findings.hpp"
#include "report_privacy.hpp"
#pragma comment(lib,"advapi32.lib")

namespace wayfix_undo {
constexpr std::uint64_t keepMs=30ull*24*60*60*1000;
constexpr std::uint64_t capBytes=64ull*1024*1024;
constexpr DWORD textBytes=32u<<20;   // run.txt: a 3287 unhide can list many files
constexpr DWORD copyBytes=16u<<20;   // one saved file copy (WayFix's own file limit)

// A file WayFix wrote: what was there (before), what it wrote (installed) and the identity of the file it wrote, so Undo
// only puts the old one back over WayFix's own file. `earlier`: the change it replaced in this process, if any.
struct FileChange {
 std::string before,installed;
 BY_HANDLE_FILE_INFORMATION beforeVersion{},version{};
 std::weak_ptr<FileChange> earlier;
 FILE_BASIC_INFO metadata{};
 bool existed=false;
};
enum class Kind {Registry,RegistryDeleted,ServiceStart,ServiceState,Attributes,Rename,File,Permanent};
// Pending: written just before the change was made; settled when read again (made or not made).
enum class State {Pending,Done,Undone,Undoing};
struct Value {bool present=false;DWORD type=0;std::string bytes;};
struct Attribute{
 std::wstring path;
 DWORD before=0,after=0,mask=0;
 BY_HANDLE_FILE_INFORMATION version{};
};
struct Change {
 unsigned fix=0;Kind kind=Kind::Permanent;State state=State::Done;
 std::wstring what;                                  // the step as the review showed it
 std::wstring target,name,other;                     // key / service / path; value name; rename destination or attribute root
 Value before,after;                                 // Registry: the value before and the value WayFix set
 DWORD oldNumber=0,newNumber=0;                      // ServiceStart: start types; ServiceState: newNumber 1 = WayFix started it
 std::vector<std::pair<std::wstring,Value>> values;  // RegistryDeleted: the values that were there
 std::vector<std::pair<std::wstring,DWORD>> items;   // Attributes: each file and its attributes before
 std::vector<Attribute> attributes;                  // guarded attribute Undo
 BY_HANDLE_FILE_INFORMATION directory{};            // original renamed folder
 std::shared_ptr<FileChange> file;                   // File
 std::wstring note;                                  // why the last Undo could not put it back
};
inline constexpr unsigned profileFixId=9038;
inline constexpr wchar_t profileCheckText[]=L"WayFix checked whether Windows was using a temporary profile for an account.";
struct FixRun {unsigned id=0;std::wstring name,check,result;bool ran=false,ok=false,restart=false;std::vector<std::wstring> notes;};
struct Run {
 std::wstring id;std::uint64_t createdMs=0;bool pe=false;
 std::wstring hiveIdentity;                          // selected PE installation, independent of its mount aliases
 std::wstring from;                                  // the finding that led here (WayLog), or ""
 std::vector<FixRun> fixes;
 std::vector<std::shared_ptr<Change>> changes;
 bool undoSaveFailed=false;                         // the latest Undo could not update History
 bool damaged=false;                                 // read with errors: shown, never undone
};
inline bool identified(const BY_HANDLE_FILE_INFORMATION& id){return id.nFileIndexHigh||id.nFileIndexLow;}
inline bool reversible(const Change& c){
 switch(c.kind){
 case Kind::Attributes:return !c.attributes.empty();
 case Kind::Rename:return identified(c.directory);
 case Kind::ServiceState:return (c.oldNumber==SERVICE_RUNNING&&c.newNumber==SERVICE_STOPPED)||
  (c.oldNumber==SERVICE_STOPPED&&c.newNumber==SERVICE_RUNNING);
 default:return c.kind!=Kind::Permanent;
 }
}
inline size_t open(const Run& r){size_t n=0;for(auto& c:r.changes)n+=c->state==State::Done&&reversible(*c);return n;}
inline bool withinUndoLimit(const Run& r,std::uint64_t now=job_findings::detail::nowMs()){
 return r.createdMs&&now>=r.createdMs&&now-r.createdMs<=keepMs;
}
inline bool undoable(const Run& r,std::uint64_t now=job_findings::detail::nowMs()){
 return !r.damaged&&(!r.pe||!r.hiveIdentity.empty())&&withinUndoLimit(r,now)&&open(r)>0;
}

namespace detail {
inline std::wstring escape(const std::wstring& s){
 std::wstring o;
 for(wchar_t c:s){if(c==L'%')o+=L"%25";else if(c==L'\t')o+=L"%09";else if(c==L'\r')o+=L"%0D";else if(c==L'\n')o+=L"%0A";else o+=c;}
 return o;
}
inline bool unescape(const std::wstring& s,std::wstring& o){
 o.clear();
 for(size_t i=0;i<s.size();++i){
  if(s[i]!=L'%'){o+=s[i];continue;}
  if(i+2>=s.size())return false;
  const auto code=s.substr(i+1,2);
  if(code==L"25")o+=L'%';else if(code==L"09")o+=L'\t';else if(code==L"0D")o+=L'\r';else if(code==L"0A")o+=L'\n';else return false;
  i+=2;
 }
 return true;
}
inline std::wstring hex(const std::string& b){
 static const wchar_t d[]=L"0123456789abcdef";std::wstring o;
 for(unsigned char c:b){o+=d[c>>4];o+=d[c&15];}
 return o;
}
inline bool unhex(const std::wstring& s,std::string& o){
 if(s.size()%2)return false;
 o.clear();
 for(size_t i=0;i<s.size();i+=2){
  int v=0;
  for(int k=0;k<2;++k){const wchar_t c=s[i+k];const int n=c>=L'0'&&c<=L'9'?c-L'0':c>=L'a'&&c<=L'f'?c-L'a'+10:-1;if(n<0)return false;v=v*16+n;}
  o+=char(v);
 }
 return true;
}
inline std::wstring value(const Value& v){return v.present?std::to_wstring(v.type)+L":"+hex(v.bytes):L"-";}
inline bool number(const std::wstring& s,std::uint64_t& n){
 if(s.empty()||s.size()>20||s.find_first_not_of(L"0123456789")!=s.npos)return false;
 n=0;for(wchar_t c:s){const unsigned d=unsigned(c-L'0');if(n>(UINT64_MAX-d)/10)return false;n=n*10+d;}
 return true;
}
inline bool dword(const std::wstring& s,DWORD& n){std::uint64_t v=0;if(!number(s,v)||v>MAXDWORD)return false;n=DWORD(v);return true;}
inline bool value(const std::wstring& s,Value& v){
 v={};
 if(s==L"-")return true;
 const auto colon=s.find(L':');
 if(colon==s.npos||!dword(s.substr(0,colon),v.type))return false;
 v.present=true;
 return unhex(s.substr(colon+1),v.bytes);
}
inline bool identity(const std::vector<std::wstring>& f,size_t at,BY_HANDLE_FILE_INFORMATION& info){
 return dword(f[at],info.dwVolumeSerialNumber)&&dword(f[at+1],info.nFileIndexHigh)&&
  dword(f[at+2],info.nFileIndexLow)&&identified(info);
}
inline std::wstring large(const LARGE_INTEGER& n){return std::to_wstring(std::uint64_t(n.QuadPart));}
inline bool large(const std::wstring& s,LARGE_INTEGER& n){std::uint64_t v=0;if(!number(s,v))return false;n.QuadPart=LONGLONG(v);return true;}
inline std::vector<std::wstring> fields(const std::wstring& line){
 std::vector<std::wstring> f;size_t at=0;
 for(;;){const auto tab=line.find(L'\t',at);f.push_back(line.substr(at,tab==line.npos?tab:tab-at));if(tab==line.npos)break;at=tab+1;}
 return f;
}
inline std::wstring join(const std::vector<std::wstring>& f){std::wstring o;for(size_t i=0;i<f.size();++i){if(i)o+=L'\t';o+=escape(f[i]);}return o+L"\n";}
inline const wchar_t* kindName(Kind k){
 static const wchar_t* n[]={L"registry",L"registry-deleted",L"service-start",L"service-state",L"attributes",L"rename",L"file",L"permanent"};
 return n[int(k)];
}
inline bool kindOf(const std::wstring& s,Kind& k){
 for(int i=0;i<=int(Kind::Permanent);++i)if(s==kindName(Kind(i))){k=Kind(i);return true;}
 return false;
}
inline const wchar_t* stateName(State s){return s==State::Pending?L"pending":s==State::Done?L"done":s==State::Undoing?L"undoing":L"undone";}
inline bool stateOf(const std::wstring& s,State& st){
 if(s==L"pending")st=State::Pending;else if(s==L"done")st=State::Done;else if(s==L"undone")st=State::Undone;else if(s==L"undoing")st=State::Undoing;else return false;
 return true;
}
inline std::wstring flag(bool b){return b?L"1":L"0";}
// WayFix runs as administrator and writes what these records say back into the registry, services and files. Local
// AppData is writable by any program of the same user without admin rights, so the Undo folder is made writable by
// Administrators and SYSTEM only, and a folder that anyone else can change is never read or written.
inline bool admin(PSID s){return s&&IsValidSid(s)&&(IsWellKnownSid(s,WinBuiltinAdministratorsSid)||IsWellKnownSid(s,WinLocalSystemSid));}
inline bool onlyAdminsWrite(const std::wstring& path){
 PSID owner=nullptr;PACL dacl=nullptr;PSECURITY_DESCRIPTOR sd=nullptr;
 if(GetNamedSecurityInfoW(path.c_str(),SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,&owner,nullptr,&dacl,nullptr,&sd)!=ERROR_SUCCESS)return false;
 constexpr DWORD write=FILE_WRITE_DATA|FILE_APPEND_DATA|FILE_WRITE_EA|FILE_WRITE_ATTRIBUTES|FILE_DELETE_CHILD|DELETE|WRITE_DAC|WRITE_OWNER|GENERIC_WRITE|GENERIC_ALL;
 bool ok=admin(owner)&&dacl; // no access list at all: everyone may write
 for(DWORD i=0;ok&&i<dacl->AceCount;++i){
  void* ace=nullptr;
  if(!GetAce(dacl,i,&ace)){ok=false;break;}
  const auto* h=static_cast<ACE_HEADER*>(ace);
  if(h->AceType==ACCESS_ALLOWED_ACE_TYPE){const auto* a=static_cast<ACCESS_ALLOWED_ACE*>(ace);if((a->Mask&write)&&!admin(PSID(&a->SidStart)))ok=false;}
  else if(h->AceType!=ACCESS_DENIED_ACE_TYPE)ok=false;
 }
 LocalFree(sd);
 return ok;
}
inline bool makeAdminFolder(const std::wstring& path){
 SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,FALSE};
 if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)",SDDL_REVISION_1,&sa.lpSecurityDescriptor,nullptr))return false;
 const bool made=CreateDirectoryW(path.c_str(),&sa)||GetLastError()==ERROR_ALREADY_EXISTS;
 LocalFree(sa.lpSecurityDescriptor);
 return made;
}
}
// Tests that use a folder on disk switch this off: without administrator rights they could not use an admin-only folder.
inline bool adminOnly=true;

// run.txt: one line per record, tab-separated, each field escaped. Saved file bytes are not in it (N.before / N.after).
inline std::string serialise(const Run& r){
 using namespace detail;
 std::wstring t=L"WayFix undo 1\n";
 t+=join({L"run",r.id,std::to_wstring(r.createdMs),flag(r.pe),r.from,r.hiveIdentity});
 for(auto& f:r.fixes){
  t+=join({L"fix",std::to_wstring(f.id),flag(f.ran),flag(f.ok),flag(f.restart),f.name,f.check,f.result});
  for(auto& n:f.notes)t+=join({L"note",n});
 }
 for(auto& cp:r.changes){
  const auto& c=*cp;
  t+=join({L"change",std::to_wstring(c.fix),kindName(c.kind),stateName(c.state),c.what,c.target,c.name,c.other,
           std::to_wstring(c.oldNumber),std::to_wstring(c.newNumber),value(c.before),value(c.after),c.note});
  for(auto& v:c.values)t+=join({L"value",v.first,value(v.second)});
  for(auto& i:c.items)t+=join({L"item",std::to_wstring(i.second),i.first});
  for(const auto& i:c.attributes)t+=join({L"attribute",i.path,std::to_wstring(i.before),std::to_wstring(i.after),
   std::to_wstring(i.mask),std::to_wstring(i.version.dwVolumeSerialNumber),std::to_wstring(i.version.nFileIndexHigh),
   std::to_wstring(i.version.nFileIndexLow)});
  if(identified(c.directory))t+=join({L"directory",std::to_wstring(c.directory.dwVolumeSerialNumber),
   std::to_wstring(c.directory.nFileIndexHigh),std::to_wstring(c.directory.nFileIndexLow)});
  if(c.file){
   const auto& f=*c.file;const auto& m=f.metadata;
   t+=join({L"file",flag(f.existed),std::to_wstring(f.version.dwVolumeSerialNumber),std::to_wstring(f.version.nFileIndexHigh),
            std::to_wstring(f.version.nFileIndexLow),std::to_wstring(f.beforeVersion.dwVolumeSerialNumber),
            std::to_wstring(f.beforeVersion.nFileIndexHigh),std::to_wstring(f.beforeVersion.nFileIndexLow),
            large(m.CreationTime),large(m.LastAccessTime),large(m.LastWriteTime),large(m.ChangeTime),std::to_wstring(m.FileAttributes)});
  }
 }
 return job_findings::detail::utf8(t);
}
// Reads run.txt back. A line it does not understand marks the run damaged (listed, never undone). File bytes are read
// separately (Store::load). False: not a WayFix run file at all.
inline bool parse(std::string_view bytes,Run& r){
 using namespace detail;
 r={};
 const auto text=job_findings::detail::wide(bytes);
 size_t at=0;bool first=true;
 auto bad=[&]{r.damaged=true;};
 while(at<text.size()){
  auto end=text.find(L'\n',at);if(end==text.npos)end=text.size();
  const auto line=text.substr(at,end-at);at=end+1;
  if(first){if(line!=L"WayFix undo 1")return false;first=false;continue;}
  if(line.empty())continue;
  auto raw=fields(line);std::vector<std::wstring> f;
  bool ok=true;for(auto& x:raw){std::wstring y;ok=ok&&unescape(x,y);f.push_back(std::move(y));}
  if(!ok){bad();continue;}
  const auto& tag=f[0];
  if(tag==L"run"&&(f.size()==5||f.size()==6)){std::uint64_t ms=0;if(!job_findings::detail::hexId(f[1])||!number(f[2],ms)){bad();continue;}r.id=f[1];r.createdMs=ms;r.pe=f[3]==L"1";r.from=job_findings::detail::hexId(f[4])?f[4]:L"";if(f.size()==6)r.hiveIdentity=f[5];}
  else if(tag==L"fix"&&f.size()==8){FixRun x;DWORD id=0;if(!dword(f[1],id)){bad();continue;}x.id=id;x.ran=f[2]==L"1";x.ok=f[3]==L"1";x.restart=f[4]==L"1";x.name=f[5];x.check=f[6];x.result=f[7];r.fixes.push_back(std::move(x));}
  else if(tag==L"note"&&f.size()==2&&!r.fixes.empty())r.fixes.back().notes.push_back(f[1]);
  else if(tag==L"change"&&f.size()==13){
   auto c=std::make_shared<Change>();DWORD fix=0;
   if(!dword(f[1],fix)||!kindOf(f[2],c->kind)||!stateOf(f[3],c->state)||!dword(f[8],c->oldNumber)||!dword(f[9],c->newNumber)||
      !value(f[10],c->before)||!value(f[11],c->after)){bad();continue;}
   c->fix=fix;c->what=f[4];c->target=f[5];c->name=f[6];c->other=f[7];c->note=f[12];
   r.changes.push_back(std::move(c));
  }
  else if(tag==L"value"&&f.size()==3&&!r.changes.empty()){Value v;if(!value(f[2],v)){bad();continue;}r.changes.back()->values.push_back({f[1],v});}
  else if(tag==L"item"&&f.size()==3&&!r.changes.empty()){DWORD a=0;if(!dword(f[1],a)){bad();continue;}r.changes.back()->items.push_back({f[2],a});}
  else if(tag==L"attribute"&&f.size()==8&&!r.changes.empty()&&r.changes.back()->kind==Kind::Attributes){
   Attribute item;item.path=f[1];
   constexpr DWORD supported=FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_READONLY;
   if(!dword(f[2],item.before)||!dword(f[3],item.after)||!dword(f[4],item.mask)||
      !item.mask||(item.mask&~supported)||(item.before&item.mask)!=item.mask||(item.after&item.mask)||
      !identity(f,5,item.version)){bad();continue;}
   r.changes.back()->attributes.push_back(std::move(item));
  }
  else if(tag==L"directory"&&f.size()==4&&!r.changes.empty()&&r.changes.back()->kind==Kind::Rename){
   if(!identity(f,1,r.changes.back()->directory))bad();
  }
  else if(tag==L"file"&&f.size()==13&&!r.changes.empty()){
   auto x=std::make_shared<FileChange>();auto& m=x->metadata;
   x->existed=f[1]==L"1";
   if(!dword(f[2],x->version.dwVolumeSerialNumber)||!dword(f[3],x->version.nFileIndexHigh)||!dword(f[4],x->version.nFileIndexLow)||
      !dword(f[5],x->beforeVersion.dwVolumeSerialNumber)||!dword(f[6],x->beforeVersion.nFileIndexHigh)||!dword(f[7],x->beforeVersion.nFileIndexLow)||
      !large(f[8],m.CreationTime)||!large(f[9],m.LastAccessTime)||!large(f[10],m.LastWriteTime)||!large(f[11],m.ChangeTime)||!dword(f[12],m.FileAttributes)){bad();continue;}
   r.changes.back()->file=std::move(x);
  }
  else bad();
 }
 if(first||r.id.empty())return false;
 for(auto& c:r.changes)if(c->kind==Kind::File&&!c->file)r.damaged=true;
 return true;
}

class Store {
 std::wstring root_;   // empty: in this process only
 static std::mutex& lock(){static std::mutex m;return m;}
 static std::vector<std::shared_ptr<Run>>& memory(){static std::vector<std::shared_ptr<Run>> v;return v;}
 static bool plain(const std::wstring& folder){return bench_log::plainFolder(folder);}
 static bool make(const std::wstring& folder){return (CreateDirectoryW(folder.c_str(),nullptr)||GetLastError()==ERROR_ALREADY_EXISTS)&&plain(folder);}
 static bool removeFolder(const std::wstring& folder){
  bool ok=true;WIN32_FIND_DATAW d{};
  HANDLE h=FindFirstFileExW((folder+L"\\*").c_str(),FindExInfoBasic,&d,FindExSearchNameMatch,nullptr,0);
  if(h!=INVALID_HANDLE_VALUE){
   do{if(!(d.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))ok=DeleteFileW((folder+L"\\"+d.cFileName).c_str())&&ok;}while(FindNextFileW(h,&d));
   FindClose(h);
  }
  return RemoveDirectoryW(folder.c_str())&&ok;
 }
public:
#ifdef WINDOWS_FIXES_INERT
 inline static std::function<bool(const Run&)> allowSave;
#endif
 Store()=default;
 explicit Store(std::wstring root):root_(std::move(root)){}
 // The technician's Undo store; test and preview builds keep runs in this process only.
 static Store open(){
#if defined(WINDOWS_FIXES_INERT)||defined(WINDOWS_FIXES_TEST)||defined(WAYMARK_JOB_TEST)||defined(WINDOWS_FIXES_FORCE_PREVIEW)
  return Store{};
#else
  const auto folder=job_findings::storeFolder(L"WayFix");
  return Store{folder.empty()?folder:folder+L"\\Undo"};
#endif
 }
 bool sessionOnly() const {return root_.empty();}
 // The Undo folder exists, is a plain folder, and (for WayFix) only Administrators and SYSTEM can change it.
 bool trusted() const {return plain(root_)&&(!adminOnly||detail::onlyAdminsWrite(root_));}
 const std::wstring& root() const {return root_;}

 // Writes the run's record and any file copies it does not have yet. Called after every change, so a crash loses at
 // most the change being made (its record is already there as pending).
 bool save(const std::shared_ptr<Run>& r) const {
  std::lock_guard<std::mutex> guard(lock());
#ifdef WINDOWS_FIXES_INERT
  if(allowSave&&!allowSave(*r))return false;
#endif
  if(root_.empty()){
   auto& v=memory();
   if(std::none_of(v.begin(),v.end(),[&](const auto& x){return x==r;}))v.push_back(r);
   return true;
  }
  if(!job_findings::detail::hexId(r->id))return false;
  const auto parent=root_.substr(0,root_.rfind(L'\\'));
  const auto folder=root_+L"\\"+r->id;
  if(!make(parent)||!(adminOnly?detail::makeAdminFolder(root_):make(root_))||!trusted()||!make(folder))return false;
  for(size_t i=0;i<r->changes.size();++i){
   const auto& f=r->changes[i]->file;
   if(!f)continue;
   for(const auto& [suffix,bytes]:{std::pair<const wchar_t*,const std::string*>{L".before",&f->before},{L".after",&f->installed}}){
    const auto path=folder+L"\\"+std::to_wstring(i)+suffix;
    if(!atomic_text_save::save_bytes(path,*bytes,atomic_text_save::Mode::CreateOnly)){
     const DWORD e=GetLastError();
     if(e!=ERROR_FILE_EXISTS&&e!=ERROR_ALREADY_EXISTS)return false;
    }
   }
  }
  return atomic_text_save::save_bytes(folder+L"\\run.txt",serialise(*r));
 }
 // Every saved run, newest first, file copies read in. unreadable: folders that are not WayFix runs or could not be read.
 std::vector<std::shared_ptr<Run>> runs(size_t* unreadable=nullptr) const {
  std::vector<std::shared_ptr<Run>> out;size_t bad=0;
  if(root_.empty()){std::lock_guard<std::mutex> guard(lock());out=memory();}
  else if(GetFileAttributesW(root_.c_str())!=INVALID_FILE_ATTRIBUTES&&!trusted())bad=1; // never read records anyone could have written
  else if(GetFileAttributesW(root_.c_str())!=INVALID_FILE_ATTRIBUTES){
   WIN32_FIND_DATAW d{};
   HANDLE h=FindFirstFileExW((root_+L"\\*").c_str(),FindExInfoBasic,&d,FindExSearchNameMatch,nullptr,0);
   if(h!=INVALID_HANDLE_VALUE){
    do{
     const std::wstring name=d.cFileName;
     if(!(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||!job_findings::detail::hexId(name))continue;
     auto r=load(name);
     if(r)out.push_back(std::move(r));else ++bad;
    }while(FindNextFileW(h,&d));
    FindClose(h);
   }
  }
  std::sort(out.begin(),out.end(),[](const auto& a,const auto& b){return a->createdMs>b->createdMs;});
  if(unreadable)*unreadable=bad;
  return out;
 }
 std::shared_ptr<Run> load(const std::wstring& id) const {
  const auto folder=root_+L"\\"+id;
  std::string bytes;
  auto r=std::make_shared<Run>();
  if(!plain(folder)||!job_findings::detail::readRecord(folder+L"\\run.txt",bytes,textBytes)||!parse(bytes,*r)||r->id!=id)return nullptr;
  for(size_t i=0;i<r->changes.size();++i){
   auto& f=r->changes[i]->file;
   if(!f)continue;
   const auto stem=folder+L"\\"+std::to_wstring(i);
   if((f->existed&&!job_findings::detail::readRecord(stem+L".before",f->before,copyBytes))||
      !job_findings::detail::readRecord(stem+L".after",f->installed,copyBytes))r->damaged=true;
  }
  return r;
 }
 // Log retention uses file times and a 64 MB cap. The newest log stays. Undo separately uses the run creation time.
 void prune(std::uint64_t now=job_findings::detail::nowMs()) const {
  if(root_.empty()||GetFileAttributesW(root_.c_str())==INVALID_FILE_ATTRIBUTES||!plain(root_))return;
  std::vector<job_findings::detail::Entry> files;std::vector<std::wstring> folders;
  if(!job_findings::detail::entries(root_,files,folders))return;
  struct Folder{std::wstring path;std::uint64_t timeMs=0,bytes=0;};
  std::vector<Folder> list;
  for(auto& f:folders){
   Folder x{f};
   for(auto& e:files)if(e.path.size()>f.size()&&!e.path.compare(0,f.size(),f)&&e.path[f.size()]==L'\\'){x.timeMs=(std::max)(x.timeMs,e.timeMs);x.bytes+=e.bytes;}
   list.push_back(std::move(x));
  }
  std::sort(list.begin(),list.end(),[](const auto& a,const auto& b){return a.timeMs>b.timeMs;});
  std::uint64_t total=0;
  for(size_t i=0;i<list.size();++i){
   total+=list[i].bytes;
   if(i&&(list[i].timeMs+keepMs<now||total>capBytes))removeFolder(list[i].path);
  }
 }
 // Home's Clear history: every saved run.
 bool clear() const {
  if(root_.empty()){std::lock_guard<std::mutex> guard(lock());memory().clear();return true;}
  if(GetFileAttributesW(root_.c_str())==INVALID_FILE_ATTRIBUTES)return true;
  if(!plain(root_))return false;
  bool ok=true;WIN32_FIND_DATAW d{};
  HANDLE h=FindFirstFileExW((root_+L"\\*").c_str(),FindExInfoBasic,&d,FindExSearchNameMatch,nullptr,0);
  if(h!=INVALID_HANDLE_VALUE){
   do{
    const std::wstring name=d.cFileName;
    if((d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&!(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)&&job_findings::detail::hexId(name))
     ok=removeFolder(root_+L"\\"+name)&&ok;
   }while(FindNextFileW(h,&d));
   FindClose(h);
  }
  return ok;
 }
};

// The job log: plain text (CRLF) from the run record. Temporary Profile Fix uses account-neutral labels.
inline std::wstring sanitizeLog(const std::wstring& text){
 // Historical runs may contain account comparisons, including alternate administrator names.
 static const std::wregex account(LR"((S-1-[0-9]+(-[0-9]+)+)|([A-Za-z0-9._+-]+@[A-Za-z0-9.-]+[.][A-Za-z]{2,}))",std::regex_constants::icase);
 static const std::wregex url(LR"([a-z][a-z0-9+.-]*://[^\s"<>]+)",std::regex_constants::icase);
 static const std::wregex qualifiedAccount(LR"((\baccount[ \t]+)[^\s\\:"<>]+\\[^\s\\:"<>.,]+)",std::regex_constants::icase);
 auto clean=report_privacy::redact(text);
 clean=std::regex_replace(clean,qualifiedAccount,L"$1[account omitted]");
 clean=std::regex_replace(clean,url,L"[address omitted]");
 return std::regex_replace(clean,account,L"[account omitted]");
}
inline std::wstring logText(const Run& r,bool matchesInstallation=true){
 std::wstring o=L"WayFix job log\r\n";
 o+=L"  Run:         "+job_findings::when(r.createdMs)+L"\r\n";
 o+=std::wstring(L"  Windows:     ")+(r.pe?L"changed from Waymark PE (Undo worked only until restart)":L"this PC")+L"\r\n";
 bool restart=false;for(auto& f:r.fixes)restart=restart||(f.ran&&f.restart);
 o+=std::wstring(L"  Restart:     ")+(restart?L"needed to finish these changes":L"not needed")+L"\r\n";
 if(r.damaged)o+=L"  Note:        part of this record could not be read, so it cannot be undone from here.\r\n";
 const bool canUndo=matchesInstallation&&undoable(r);
 bool any=false;
 for(auto& f:r.fixes)if(!f.check.empty()){if(!any)o+=L"\r\nCheck this PC found\r\n";any=true;o+=L"  "+f.name+L": "+(f.id==profileFixId?profileCheckText:f.id==9028?L"Proxy settings were found.":
  f.check.find(L"the account WayFix runs as")!=f.check.npos?
  L"An account-specific setting was found.":f.check)+L"\r\n";}
 o+=L"\r\nWhat ran\r\n";
 for(auto& f:r.fixes){
  if(f.id==profileFixId){
   o+=L"  "+f.name+(f.ran?(f.ok?L": done":L": stopped"):L": did not run")+L"\r\n";
   if(f.ran&&std::any_of(f.notes.begin(),f.notes.end(),[](const auto& n){return n.rfind(L"saved first: ",0)==0;}))
    o+=L"    ProfileList.reg was saved before the repair.\r\n";
   continue; // Older logs can include an account name in a backup path, command or command output.
  }
  o+=L"  "+f.name+L": "+(f.ran?f.result:std::wstring(L"did not run"))+L"\r\n";
  for(auto& n:f.notes)o+=L"    "+n+L"\r\n";
  for(auto& c:r.changes){
   if(c->fix!=f.id||c->state==State::Pending)continue;
   const wchar_t* how=c->kind==Kind::Permanent?L"cannot be undone":c->state==State::Undone?L"undone":c->state==State::Undoing?L"previous Undo could not be confirmed":canUndo&&reversible(*c)?L"can be undone":L"undo unavailable";
   o+=L"    - "+c->what+L" ("+how+L")"+(c->note.empty()?L"":L": "+c->note)+L"\r\n";
  }
 }
 return sanitizeLog(o);
}
inline std::wstring logFileName(const Run& r){return L"WayFix job log "+job_findings::when(r.createdMs).substr(0,10)+L".txt";}
// "2026-12-11 14:02 - Hosts File Reset, Windows Update Fix (3 changes to undo)"
inline std::wstring title(const Run& r,bool canUndo=true){
 std::wstring names;
 for(auto& f:r.fixes)if(f.ran)names+=(names.empty()?L"":L", ")+f.name;
 if(names.empty())names=L"no fix ran";
 const auto n=open(r);
 return job_findings::when(r.createdMs)+L" - "+names+(r.damaged?L" (record damaged)":n&&!canUndo?L" (job log only)":n?L" ("+std::to_wstring(n)+(n==1?L" change to undo)":L" changes to undo)"):L" (nothing left to undo)");
}
}
