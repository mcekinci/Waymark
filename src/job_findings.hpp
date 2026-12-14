#pragma once
// Shared findings store (0.9.9 findings board, step A).
// One small JSON file per finding under %LOCALAPPDATA%\Waymark\Findings\<job>\<id>.json, published create-only so tools
// can save at the same time without rewriting a shared file. Kept 30 days, at most 5 MB. In WinPE, or when Local AppData
// is not usable, findings live in this process only (maintainer decisions, 7 Dec 2026).
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
#include "atomic_text_save.hpp"
#include "bench_log.hpp"
#include "home_updates.hpp"
#include "report_privacy.hpp"
#include "waymark_local.hpp"
#pragma comment(lib,"bcrypt.lib")

namespace job_findings {
constexpr std::uint64_t schema=1;
constexpr std::uint64_t keepMs=30ull*24*60*60*1000;
constexpr std::uint64_t capBytes=5ull*1024*1024;
constexpr DWORD recordBytes=16*1024;
constexpr size_t summaryChars=1000,wordChars=40,relatedMax=8;
inline constexpr const wchar_t* unassigned=L"unassigned";

struct Finding {
 std::wstring job,id;                     // job: 32 hex digits or "unassigned"; id: 32 hex digits (made when empty)
 std::uint64_t timeMs=0;                  // Unix time in ms (now when 0)
 std::wstring tool,type,severity,outcome; // severity: info, warning or problem
 std::wstring summary;                    // short and scrubbed; profile paths become %USERPROFILE%
 std::vector<std::wstring> related;       // ids of linked findings
};
enum class Saved {Stored,SessionOnly,Invalid,Duplicate,Failed};
struct Loaded {std::vector<Finding> findings;size_t skipped=0,newer=0;bool unreadable=false;};
// A job the technician started in Home. The label (a ticket number, say) is optional and stays in its job.json.
struct Job {std::wstring id,label;std::uint64_t createdMs=0;};
inline constexpr size_t labelChars=40;

namespace detail {
inline std::uint64_t nowMs(){
 FILETIME ft{};GetSystemTimeAsFileTime(&ft);
 const auto ticks=(std::uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;
 return ticks/10000-11644473600000ull;
}
inline std::uint64_t fileMs(const FILETIME& ft){
 const auto ticks=(std::uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;
 return ticks<116444736000000000ull?0:ticks/10000-11644473600000ull;
}
inline bool hexId(std::wstring_view s){return s.size()==32&&s.find_first_not_of(L"0123456789abcdef")==s.npos;}
inline bool jobId(std::wstring_view s){return s==unassigned||hexId(s);}
inline bool word(std::wstring_view s){
 return !s.empty()&&s.size()<=wordChars&&
        s.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ._-")==s.npos;
}
inline bool severity(std::wstring_view s){return s==L"info"||s==L"warning"||s==L"problem";}
inline std::string utf8(std::wstring_view w){
 if(w.empty())return {};
 const int n=WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),nullptr,0,nullptr,nullptr);
 std::string s(size_t(n>0?n:0),'\0');
 if(n>0)WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),s.data(),n,nullptr,nullptr);
 return s;
}
inline std::wstring wide(std::string_view s){
 if(s.empty())return {};
 const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0);
 std::wstring w(size_t(n>0?n:0),L'\0');
 if(n>0)MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),w.data(),n);
 return w;
}
inline void quote(std::string& out,std::wstring_view w){
 out+='"';
 for(char c:utf8(w)){
  if(c=='"'||c=='\\'){out+='\\';out+=c;}
  else if(static_cast<unsigned char>(c)<32){static const char hex[]="0123456789abcdef";out+="\\u00";out+=hex[(c>>4)&15];out+=hex[c&15];}
  else out+=c;
 }
 out+='"';
}
// Profile paths scrubbed, control characters flattened, length capped.
inline std::wstring cleanSummary(std::wstring_view text){
 auto s=report_privacy::redact(text);
 for(auto& c:s)if(c<32)c=L' ';
 const auto first=s.find_first_not_of(L' ');
 if(first==s.npos)return {};
 s.erase(0,first);
 s.erase(s.find_last_not_of(L' ')+1);
 if(s.size()>summaryChars)s.resize(summaryChars);
 return s;
}
inline bool valid(const Finding& f){
 if(!jobId(f.job)||!hexId(f.id)||!f.timeMs||!word(f.tool)||!word(f.type)||!severity(f.severity)||!word(f.outcome))return false;
 if(f.summary.size()>summaryChars||f.related.size()>relatedMax)return false;
 return std::all_of(f.related.begin(),f.related.end(),[](const auto& r){return hexId(r);});
}
inline std::string serialise(const Finding& f){
 std::string out="{\"schema\":"+std::to_string(schema)+",\"job\":";
 quote(out,f.job);out+=",\"id\":";quote(out,f.id);
 out+=",\"time_ms\":"+std::to_string(f.timeMs)+",\"tool\":";quote(out,f.tool);
 out+=",\"type\":";quote(out,f.type);out+=",\"severity\":";quote(out,f.severity);
 out+=",\"outcome\":";quote(out,f.outcome);out+=",\"summary\":";quote(out,f.summary);
 out+=",\"related\":[";
 for(size_t i=0;i<f.related.size();++i){if(i)out+=',';quote(out,f.related[i]);}
 out+="]}\n";
 return out;
}
enum class Parsed {Ok,Bad,Newer};
inline Parsed parse(std::string_view bytes,Finding& f){
 home_updates::detail::Json json(bytes);
 std::uint64_t version=0;bool seenSchema=false;
 std::vector<std::string> seen;
 const auto text=[&](std::wstring& into){std::string s;if(!json.string(s))return false;into=wide(s);return s.empty()||!into.empty();};
 if(!json.take('{')||json.take('}'))return Parsed::Bad;
 do{
  std::string key;
  if(!json.string(key)||std::find(seen.begin(),seen.end(),key)!=seen.end()||!json.take(':'))return Parsed::Bad;
  seen.push_back(key);
  bool ok=true;
  if(key=="schema"){ok=json.unsignedInteger(version);seenSchema=true;}
  else if(key=="job")ok=text(f.job);
  else if(key=="id")ok=text(f.id);
  else if(key=="time_ms")ok=json.unsignedInteger(f.timeMs);
  else if(key=="tool")ok=text(f.tool);
  else if(key=="type")ok=text(f.type);
  else if(key=="severity")ok=text(f.severity);
  else if(key=="outcome")ok=text(f.outcome);
  else if(key=="summary")ok=text(f.summary);
  else if(key=="related"){
   ok=json.take('[');
   if(ok&&!json.take(']')){
    do{std::wstring r;if(!text(r)||f.related.size()>=relatedMax){ok=false;break;}f.related.push_back(r);}while(json.take(','));
    ok=ok&&json.take(']');
   }
  }else if(seenSchema&&version>schema)return Parsed::Newer; // a newer writer may add fields; it writes schema first
  else ok=false;
  if(!ok)return Parsed::Bad;
 }while(json.take(','));
 if(!json.take('}')||!seenSchema)return Parsed::Bad;
 if(version>schema)return Parsed::Newer;
 return json.end()&&valid(f)?Parsed::Ok:Parsed::Bad;
}
inline std::wstring cleanLabel(std::wstring_view text){
 auto out=cleanSummary(text);
 out.erase(std::unique(out.begin(),out.end(),[](wchar_t a,wchar_t b){return a==L' '&&b==L' ';}),out.end());
 if(out.size()>labelChars){out.resize(labelChars);while(!out.empty()&&out.back()==L' ')out.pop_back();}
 return out;
}
inline std::string serialiseJob(const Job& j){
 std::string out="{\"schema\":"+std::to_string(schema)+",\"id\":";quote(out,j.id);
 out+=",\"label\":";quote(out,j.label);out+=",\"created_ms\":"+std::to_string(j.createdMs)+"}\n";
 return out;
}
// The schema comes first; anything unexpected makes the label unknown, never the job unusable.
inline bool parseJob(std::string_view bytes,Job& j){
 home_updates::detail::Json json(bytes);
 std::uint64_t version=0;std::string id,label;
 if(!json.take('{')||!json.string(id)||id!="schema"||!json.take(':')||!json.unsignedInteger(version)||version!=schema)return false;
 while(json.take(',')){
  std::string key;
  if(!json.string(key)||!json.take(':'))return false;
  if(key=="id"){if(!json.string(id))return false;j.id=wide(id);}
  else if(key=="label"){if(!json.string(label))return false;j.label=cleanLabel(wide(label));}
  else if(key=="created_ms"){if(!json.unsignedInteger(j.createdMs))return false;}
  else return false;
 }
 return json.take('}')&&json.end()&&hexId(j.id);
}
inline std::wstring newId(){
 unsigned char bytes[16]{};
 if(BCryptGenRandom(nullptr,bytes,sizeof bytes,BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)return {};
 static const wchar_t hex[]=L"0123456789abcdef";
 std::wstring id;
 for(auto b:bytes){id+=hex[b>>4];id+=hex[b&15];}
 return id;
}
inline bool winPE(){
 HKEY key{};
 const bool pe=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\MiniNT",0,KEY_READ,&key)==ERROR_SUCCESS;
 if(key)RegCloseKey(key);
 return pe;
}
// Reads a record by handle: a plain file, never a link, at most recordBytes.
inline bool readRecord(const std::wstring& path,std::string& bytes,DWORD cap=recordBytes){
 HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
 if(h==INVALID_HANDLE_VALUE)return false;
 BY_HANDLE_FILE_INFORMATION info{};
 bool ok=GetFileInformationByHandle(h,&info)&&!(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))&&
         !info.nFileSizeHigh&&info.nFileSizeLow<=cap;
 if(ok){
  bytes.assign(info.nFileSizeLow,'\0');
  DWORD read=0;
  ok=ReadFile(h,bytes.data(),info.nFileSizeLow,&read,nullptr)&&read==info.nFileSizeLow;
 }
 CloseHandle(h);
 return ok;
}
inline bool findingName(std::wstring_view name){
 return name.size()==37&&name.substr(32)==L".json"&&hexId(name.substr(0,32));
}
inline bool findingsFile(std::wstring_view name){
 const auto suffix=name.find(L".waymark-report-");
 const auto record=name.substr(0,suffix);
 if(record!=L"job.json"&&!findingName(record))return false;
 if(suffix==name.npos)return true;
 auto numbers=name.substr(suffix+16);
 for(int i=0;i<3;++i){
  const auto dash=numbers.find(L'-');
  const auto number=numbers.substr(0,dash);
  if(number.empty()||number.find_first_not_of(L"0123456789")!=number.npos||
     (dash==numbers.npos)!=(i==2))return false;
  if(i<2)numbers.remove_prefix(dash+1);
 }
 return true;
}
// A job folder can survive Clear history because it still contains supporting files.
inline bool hasJobRecords(const std::wstring& folder){
 WIN32_FIND_DATAW item{};
 HANDLE files=FindFirstFileExW((folder+L"\\*.json").c_str(),FindExInfoBasic,&item,FindExSearchNameMatch,nullptr,0);
 if(files==INVALID_HANDLE_VALUE)return false;
 bool found=false;
 do{
  if(item.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))continue;
  const std::wstring_view name=item.cFileName;
  found=name==L"job.json"||findingName(name);
 }while(!found&&FindNextFileW(files,&item));
 FindClose(files);
 return found;
}
struct Entry {std::wstring path;std::uint64_t timeMs,bytes;bool temporary;};
// Every file in every job folder (plain folders only); folders are listed so empty ones can be removed.
inline bool entries(const std::wstring& root,std::vector<Entry>& files,std::vector<std::wstring>& folders,bool findingsOnly=false){
 WIN32_FIND_DATAW job{};
 HANDLE jobs=FindFirstFileExW((root+L"\\*").c_str(),FindExInfoBasic,&job,FindExSearchNameMatch,nullptr,0);
 if(jobs==INVALID_HANDLE_VALUE)return GetLastError()==ERROR_FILE_NOT_FOUND;
 do{
  const std::wstring name=job.cFileName;
  if(name==L"."||name==L".."||!(job.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(job.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))continue;
  if(findingsOnly&&!jobId(name))continue;
  const auto folder=root+L"\\"+name;
  if(!bench_log::plainFolder(folder))continue;
  folders.push_back(folder);
  WIN32_FIND_DATAW item{};
  HANDLE items=FindFirstFileExW((folder+L"\\*").c_str(),FindExInfoBasic,&item,FindExSearchNameMatch,nullptr,0);
  if(items==INVALID_HANDLE_VALUE)continue;
  do{
   if(item.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))continue;
   const std::wstring file=item.cFileName;
   if(findingsOnly&&!findingsFile(file))continue;
   files.push_back({folder+L"\\"+file,fileMs(item.ftLastWriteTime),(std::uint64_t(item.nFileSizeHigh)<<32)|item.nFileSizeLow,
                    file.find(L".waymark-report-")!=file.npos});
  }while(FindNextFileW(items,&item));
  FindClose(items);
 }while(FindNextFileW(jobs,&job));
 FindClose(jobs);
 return true;
}
}

// Where Waymark keeps a store under Local AppData (Findings, WayFix\Undo): %LOCALAPPDATA%\Waymark\<name>, or "" for
// session only. In WinPE, Local AppData lives on the X: RAM disk: one store for every tool, gone at restart (11 Dec).
inline std::wstring storeFolder(const wchar_t* name){
 const auto local=waymark_local::folder();
 if(local.empty()||!bench_log::plainFolder(local))return {};
 if(detail::winPE()){
  wchar_t system[8]{};
  const DWORD n=GetEnvironmentVariableW(L"SystemDrive",system,8);
  if(n!=2||towupper(local[0])!=towupper(system[0]))return {};
 }
 return local+L"\\"+name;
}

class Store {
 std::wstring root_; // empty: session only
 bool session_=true;
 static std::mutex& lock(){static std::mutex m;return m;}
 static std::vector<Finding>& memory(){static std::vector<Finding> v;return v;}
 static std::vector<Job>& jobMemory(){static std::vector<Job> v;return v;}
 bool ready() const {
  if(!CreateDirectoryW(root_.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
  return bench_log::plainFolder(root_);
 }
public:
 // The technician's store: %LOCALAPPDATA%\Waymark\Findings (see storeFolder).
 static Store open(){return Store{storeFolder(L"Findings")};}
 Store()=default;
 explicit Store(std::wstring root):root_(std::move(root)),session_(root_.empty()){}
 bool sessionOnly() const {return session_;}
 const std::wstring& root() const {return root_;}

 // Fills in a missing id and time, scrubs the summary and publishes the record. The finding comes back as saved.
 Saved save(Finding& f){
  if(f.id.empty())f.id=detail::newId();
  if(!f.timeMs)f.timeMs=detail::nowMs();
  f.summary=detail::cleanSummary(f.summary);
  if(!detail::valid(f))return Saved::Invalid;
  if(session_){
   std::lock_guard<std::mutex> guard(lock());
   auto& v=memory();
   if(std::any_of(v.begin(),v.end(),[&](const Finding& o){return o.id==f.id;}))return Saved::Duplicate;
   v.push_back(f);
   return Saved::SessionOnly;
  }
  const auto bytes=detail::serialise(f);
  if(bytes.size()>recordBytes)return Saved::Invalid;
  const auto folder=root_+L"\\"+f.job;
  // Another tool's prune or Clear history can remove the still-empty job folder between these steps: try once more.
  for(int attempt=0;;++attempt){
   if(!ready()||(!CreateDirectoryW(folder.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)||!bench_log::plainFolder(folder))
    return Saved::Failed;
   if(atomic_text_save::save_bytes(folder+L"\\"+f.id+L".json",bytes,atomic_text_save::Mode::CreateOnly))break;
   const DWORD e=GetLastError();
   if(e==ERROR_ALREADY_EXISTS||e==ERROR_FILE_EXISTS)return Saved::Duplicate;
   if(e!=ERROR_PATH_NOT_FOUND||attempt)return Saved::Failed;
  }
  // shortcut: one prune per process, so a burst of saves never rescans the store; one process's own saves can pass
  // the 5 MB cap until the next tool starts (Home also prunes at start).
  static std::once_flag pruned;
  std::call_once(pruned,[this]{prune();});
  return Saved::Stored;
 }

 // One job's findings, oldest first. Damaged records are skipped and counted; a newer schema is counted apart.
 Loaded load(const std::wstring& job) const {
  Loaded out;
  if(!detail::jobId(job)){out.unreadable=true;return out;}
  if(session_){
   std::lock_guard<std::mutex> guard(lock());
   for(const auto& f:memory())if(f.job==job)out.findings.push_back(f);
  }else{
   const auto folder=root_+L"\\"+job;
   if(GetFileAttributesW(folder.c_str())==INVALID_FILE_ATTRIBUTES){
    const auto error=GetLastError();
    out.unreadable=error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_PATH_NOT_FOUND;
    return out;
   }
   if(!bench_log::plainFolder(root_)||!bench_log::plainFolder(folder)){out.unreadable=true;return out;}
   WIN32_FIND_DATAW item{};
   HANDLE items=FindFirstFileExW((folder+L"\\*.json").c_str(),FindExInfoBasic,&item,FindExSearchNameMatch,nullptr,0);
   if(items==INVALID_HANDLE_VALUE){out.unreadable=GetLastError()!=ERROR_FILE_NOT_FOUND;return out;}
   do{
    const std::wstring name=item.cFileName;
    if((item.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||!detail::findingName(name))continue;
    std::string bytes;Finding f;
    const auto result=detail::readRecord(folder+L"\\"+name,bytes)?detail::parse(bytes,f):detail::Parsed::Bad;
    if(result==detail::Parsed::Newer){++out.newer;continue;}
    if(result!=detail::Parsed::Ok||f.job!=job||name!=f.id+L".json"){++out.skipped;continue;}
    out.findings.push_back(std::move(f));
   }while(FindNextFileW(items,&item));
   out.unreadable=GetLastError()!=ERROR_NO_MORE_FILES;
   FindClose(items);
  }
  std::stable_sort(out.findings.begin(),out.findings.end(),[](const Finding& a,const Finding& b){return a.timeMs<b.timeMs;});
  return out;
 }

 // Drops findings older than 30 days and stray half-written files, then the oldest until the store fits in 5 MB.
 void prune(std::uint64_t now=detail::nowMs()) const {
  if(session_||!bench_log::plainFolder(root_))return;
  std::vector<detail::Entry> files;std::vector<std::wstring> folders;
  if(!detail::entries(root_,files,folders,true))return;
  std::uint64_t total=0;
  std::vector<detail::Entry> kept;
  for(auto& e:files){
   const bool stale=e.timeMs+keepMs<now||(e.temporary&&e.timeMs+60ull*60*1000<now);
   if(stale)DeleteFileW(e.path.c_str());
   else{total+=e.bytes;kept.push_back(std::move(e));}
  }
  std::sort(kept.begin(),kept.end(),[](const auto& a,const auto& b){return a.timeMs<b.timeMs;});
  for(const auto& e:kept){
   if(total<=capBytes)break;
   if(DeleteFileW(e.path.c_str()))total-=e.bytes;
  }
  for(const auto& f:folders)RemoveDirectoryW(f.c_str()); // only empty ones go
 }

 // Starts a job: a new id and its job.json. Empty id: the job could not be written.
 Job newJob(std::wstring_view label) const {
  Job j{detail::newId(),detail::cleanLabel(label),detail::nowMs()};
  if(j.id.empty())return {};
  if(session_){std::lock_guard<std::mutex> guard(lock());jobMemory().push_back(j);return j;}
  const auto folder=root_+L"\\"+j.id;
  if(!ready()||!CreateDirectoryW(folder.c_str(),nullptr)||!bench_log::plainFolder(folder)||
     !atomic_text_save::save_bytes(folder+L"\\job.json",detail::serialiseJob(j),atomic_text_save::Mode::CreateOnly))
   return {};
  return j;
 }
 // Saved jobs, newest first. Findings and damaged job.json records retain a job ID without a label.
 std::vector<Job> jobs() const {
  std::vector<Job> out;
  if(session_){std::lock_guard<std::mutex> guard(lock());out=jobMemory();}
  else if(bench_log::plainFolder(root_)){
   WIN32_FIND_DATAW item{};
   HANDLE h=FindFirstFileExW((root_+L"\\*").c_str(),FindExInfoBasic,&item,FindExSearchNameMatch,nullptr,0);
   if(h!=INVALID_HANDLE_VALUE){
    do{
     const std::wstring name=item.cFileName;
     if(!(item.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(item.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||!detail::hexId(name))continue;
     const auto folder=root_+L"\\"+name;
     Job j;std::string bytes;
     if(!detail::readRecord(folder+L"\\job.json",bytes)||!detail::parseJob(bytes,j)||j.id!=name){
      if(!detail::hasJobRecords(folder))continue;
      j={name,L"",detail::fileMs(item.ftCreationTime)};
     }
     out.push_back(std::move(j));
    }while(FindNextFileW(h,&item));
    FindClose(h);
   }
  }
  std::sort(out.begin(),out.end(),[](const Job& a,const Job& b){return a.createdMs>b.createdMs;});
  return out;
 }

 // Home's Clear history: every finding of every job.
 bool clear() const {
  if(session_){std::lock_guard<std::mutex> guard(lock());memory().clear();jobMemory().clear();return true;}
  if(GetFileAttributesW(root_.c_str())==INVALID_FILE_ATTRIBUTES)return true;
  if(!bench_log::plainFolder(root_))return false;
  std::vector<detail::Entry> files;std::vector<std::wstring> folders;
  if(!detail::entries(root_,files,folders,true))return false;
  bool ok=true;
  for(const auto& e:files)ok=DeleteFileW(e.path.c_str())&&ok;
  for(const auto& f:folders){
   if(!RemoveDirectoryW(f.c_str())){
    const auto error=GetLastError();
    if(error!=ERROR_DIR_NOT_EMPTY&&error!=ERROR_PATH_NOT_FOUND&&error!=ERROR_FILE_NOT_FOUND)ok=false;
   }
  }
  return ok;
 }
};

// ---- Writers (step B): what the tools call when a result is final. ----

// The job the technician picked in Home ([Findings] Job in settings.ini); "unassigned" when none is picked or the value
// is not a job id.
inline std::wstring currentJob(){
 const auto file=waymark_local::settingsFile();
 wchar_t value[64]{};
 if(!file.empty())GetPrivateProfileStringW(L"Findings",L"Job",L"",value,DWORD(std::size(value)),file.c_str());
 return detail::hexId(value)?std::wstring(value):std::wstring(unassigned);
}
// Same key, same id: a result read again (a refresh, a second window) is refused as a duplicate instead of piling up.
inline std::wstring keyId(std::wstring_view key){
 const auto bytes=detail::utf8(key);
 unsigned char hash[32]{};
 BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE h=nullptr;
 bool ok=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0&&BCryptCreateHash(algorithm,&h,nullptr,0,nullptr,0,0)>=0&&
         BCryptHashData(h,reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),ULONG(bytes.size()),0)>=0&&BCryptFinishHash(h,hash,sizeof hash,0)>=0;
 if(h)BCryptDestroyHash(h);
 if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);
 if(!ok)return {};
 static const wchar_t hex[]=L"0123456789abcdef";
 std::wstring id;
 for(int i=0;i<16;++i){id+=hex[hash[i]>>4];id+=hex[hash[i]&15];}
 return id;
}
// Tests and previews swap this so they never write into the technician's store. Fixture and preview builds of the
// writers keep findings in this process only, whatever the test forgets.
#if defined(WAYMARK_JOB_TEST)||defined(WINDOWS_FIXES_TEST)||defined(WINDOWS_FIXES_INERT)||defined(TEMP_CLEANER_INERT)||\
    defined(FACE_DIAGNOSTICS_UI_TEST)||defined(WAYBSOD_PREVIEW)
inline Saved (*recorder)(Finding&)=[](Finding& f){return Store{}.save(f);};
#else
inline Saved (*recorder)(Finding&)=[](Finding& f){return Store::open().save(f);};
#endif
// key: what makes this result the same result next time (empty: every call is a new finding). related: ids of the
// findings that led here (a WayFix run opened from a WayLog finding).
inline Saved recordForJob(std::wstring_view job,std::wstring tool,std::wstring type,std::wstring severity,
                          std::wstring outcome,std::wstring summary,std::wstring_view key={},
                          std::vector<std::wstring> related={}){
 if(!detail::jobId(job))return Saved::Invalid;
 Finding f;
 f.job=job;
 f.tool=std::move(tool);f.type=std::move(type);f.severity=std::move(severity);f.outcome=std::move(outcome);f.summary=std::move(summary);
 f.related=std::move(related);
 if(!key.empty()){
  f.id=keyId(f.job+L"|"+f.tool+L"|"+f.type+L"|"+std::wstring(key));
  if(f.id.empty())return Saved::Failed;
 }
 return recorder(f);
}
inline Saved record(std::wstring tool,std::wstring type,std::wstring severity,std::wstring outcome,std::wstring summary,
                    std::wstring_view key={},std::vector<std::wstring> related={}){
 return recordForJob(currentJob(),std::move(tool),std::move(type),std::move(severity),std::move(outcome),
                     std::move(summary),key,std::move(related));
}
// 0 good, 1 watch, 2 or more bad: the three stored severities.
inline const wchar_t* severityOf(int level){return level<=0?L"info":level==1?L"warning":L"problem";}
// ---- Home and the job report (step C). ----

// Home's job switcher: an id, or unassigned (clears the value). False when there is no settings file to keep it in.
inline bool setCurrentJob(const std::wstring& job){
 const auto file=waymark_local::settingsFile();
 if(file.empty()||!detail::jobId(job))return false;
 return WritePrivateProfileStringW(L"Findings",L"Job",job==unassigned?nullptr:job.c_str(),file.c_str())!=FALSE;
}
inline int rank(const Finding& f){return f.severity==L"problem"?0:f.severity==L"warning"?1:2;}
// Home's card: problems first, then warnings, then the rest; newest first within each.
inline std::vector<Finding> top(std::vector<Finding> findings,size_t count){
 std::stable_sort(findings.begin(),findings.end(),[](const Finding& a,const Finding& b){
  return rank(a)!=rank(b)?rank(a)<rank(b):a.timeMs>b.timeMs;});
 if(findings.size()>count)findings.resize(count);
 return findings;
}
// "2026-12-11 14:02", local time.
inline std::wstring when(std::uint64_t ms){
 const auto ticks=(ms+11644473600000ull)*10000;
 FILETIME utc{DWORD(ticks),DWORD(ticks>>32)},local{};SYSTEMTIME t{};
 if(!FileTimeToLocalFileTime(&utc,&local)||!FileTimeToSystemTime(&local,&t))return L"?";
 wchar_t b[32];swprintf_s(b,L"%04u-%02u-%02u %02u:%02u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute);
 return b;
}
inline std::wstring jobName(const Job& j){return j.label.empty()?L"Job started "+when(j.createdMs):j.label;}
// One plain-text report from one snapshot: the job's findings plus, only when the technician ticked them, the unassigned
// ones, in time order. Everything is redacted again here, so a record written by an older build is still scrubbed.
inline std::wstring reportText(const Job& job,std::vector<Finding> findings,const std::vector<Finding>& extra,
                               const wchar_t* version,std::uint64_t now){
 for(const auto& f:extra)findings.push_back(f);
 std::stable_sort(findings.begin(),findings.end(),[](const Finding& a,const Finding& b){return a.timeMs<b.timeMs;});
 std::wstring o=L"Waymark job report\r\n";
 const auto line=[&](const wchar_t* label,const std::wstring& value){std::wstring head=std::wstring(L"  ")+label+L":";head.resize(14,L' ');o+=head+value+L"\r\n";};
 const auto ticket=report_privacy::ticketReference(job.label);
 line(L"Job",job.id.empty()?L"Unassigned findings":ticket.empty()?L"Job started "+when(job.createdMs):ticket);
 line(L"Version",version);
 line(L"Generated",when(now));
 line(L"Findings",std::to_wstring(findings.size())+(extra.empty()?L"":L" ("+std::to_wstring(extra.size())+L" unassigned, included by the technician)"));
 if(!findings.empty())line(L"From",when(findings.front().timeMs)+L" to "+when(findings.back().timeMs));
 o+=L"\r\n";
 if(findings.empty())o+=L"No findings were saved for this job.\r\n";
 for(const auto& f:findings){
  o+=when(f.timeMs)+L"  "+f.tool+L"  "+f.severity+L"  "+f.outcome+(f.job==unassigned&&!job.id.empty()?L"  (unassigned)":L"")+L"\r\n";
  o+=L"    "+report_privacy::redact(f.summary)+L"\r\n";
  // A linked finding in the same report: "after WayLog: <its summary>". One not in the report is left out.
  for(const auto& id:f.related)
   for(const auto& g:findings)if(!id.empty()&&g.id==id&&&g!=&f){o+=L"    after "+g.tool+L": "+report_privacy::redact(g.summary)+L"\r\n";break;}
 }
 return o;
}
// The Save dialog's suggestion: a date, never a job label or id.
inline std::wstring reportFileName(std::uint64_t now){return L"Waymark job report "+when(now).substr(0,10)+L".txt";}
}
