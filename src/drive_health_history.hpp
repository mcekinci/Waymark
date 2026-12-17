#pragma once
#include "drive_health.hpp"
#include "waymark_local.hpp"
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <map>
#pragma comment(lib,"bcrypt.lib")

namespace drive_health_history {
using drive_health::Drive;
using std::wstring;
using std::to_wstring;
using Digest=std::array<BYTE,32>;
using Time=unsigned long long;
constexpr Time day=864000000000ULL;
constexpr DWORD maxBytes=512*1024;
inline Time now(){
 FILETIME ft{};GetSystemTimeAsFileTime(&ft);
 return (Time(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;
}
inline bool randomBytes(void* p,ULONG size){
 return BCryptGenRandom(nullptr,static_cast<PUCHAR>(p),size,BCRYPT_USE_SYSTEM_PREFERRED_RNG)>=0;
}
inline bool hash(const void* p,ULONG size,Digest& result){
 BCRYPT_ALG_HANDLE alg{};
 if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
 BCRYPT_HASH_HANDLE h{};
 bool ok=BCryptCreateHash(alg,&h,nullptr,0,nullptr,0,0)>=0&&
         BCryptHashData(h,(PUCHAR)p,size,0)>=0&&BCryptFinishHash(h,result.data(),32,0)>=0;
 if(h)BCryptDestroyHash(h);
 BCryptCloseAlgorithmProvider(alg,0);
 return ok;
}
inline wstring normalize(wstring s){
 const auto pad=[](wchar_t c){return c==0||c==0xff||iswspace(c);};
 while(!s.empty()&&pad(s.back()))s.pop_back();
 s.erase(s.begin(),std::find_if_not(s.begin(),s.end(),pad));
 for(auto& c:s)if(c>=L'a'&&c<=L'z')c-=32;
 return s;
}
inline wstring identity(const Drive& d){
 auto m=normalize(d.model),s=normalize(d.serial);
 wstring check;
 for(auto c:s)if(iswalnum(c))check+=c;
 if(m.empty()||m==L"UNKNOWN"||m==L"N/A"||check.size()<3||s==m||check.find_first_not_of(check.front())==wstring::npos)return {};
 for(auto bad:{L"UNKNOWN",L"NONE",L"NULL",L"NA",L"NOTAVAILABLE",L"NOTAPPLICABLE",L"NOTSPECIFIED",
               L"DEFAULTSTRING",L"NOTREPORTED",L"UNAVAILABLE",L"NOSERIALNUMBER",L"SERIALNUMBER",L"NOSERIAL",L"TOBEFILLEDBYOEM",L"123456789",L"0123456789",L"1234567890"})
  if(check==bad)return {};
 return L"v1:"+to_wstring(m.size())+L":"+m+to_wstring(s.size())+L":"+s;
}
inline bool key(const Digest& salt,const wstring& id,Digest& out){
 std::string bytes(reinterpret_cast<const char*>(salt.data()),salt.size());
 bytes.append(reinterpret_cast<const char*>(id.data()),id.size()*sizeof(wchar_t));
 return hash(bytes.data(),ULONG(bytes.size()),out);
}
// Windows little-endian layout shared by both architectures. Separate checksums
// let us skip a damaged slot only after validating the complete framing.
#pragma pack(push,1)
struct Header {
 DWORD magic=0x48444d57,version=1,count=0;
 Digest salt{},sum{};
};
struct Record {
 Digest id{};
 Time time=0,visit=0;
 DWORD source=0,flags=0;
 int used=-1,temp=-1,spare=-1;
 long long errors=-1,hours=-1;
 Digest sum{};
 DWORD fields()const{return (used>=0?1:0)|(temp>=0?2:0)|(spare>=0?4:0)|(errors>=0?8:0)|(hours>=0?16:0);}
 bool valid(Time t)const{
  return id!=Digest{}&&visit&&time>=116444736000000000ULL&&time<=t&&flags&&fields()==flags&&
    used>=-1&&used<=255&&temp>=-1&&temp<=255&&spare>=-1&&spare<=100&&hours>=-1&&errors>=-1&&
    (source==2||(source==1&&errors==-1&&spare==-1));
 }
};
#pragma pack(pop)
static_assert(sizeof(Header)==76&&sizeof(Record)==116);
template<class T> inline bool seal(T& item){return hash(&item,offsetof(T,sum),item.sum);}
template<class T> inline bool intact(T item){auto sum=item.sum;return seal(item)&&item.sum==sum;}
struct Store {
 Header header;
 std::vector<Record> rows;
 void prune(Time t){
  std::stable_sort(rows.begin(),rows.end(),[](const Record& a,const Record& b){return a.time>b.time;});
  std::map<Digest,unsigned> seen;
  rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const Record& r){
   if(r.time>t||t-r.time>365*day)return true;
   if(seen.size()>=128&&!seen.count(r.id))return true;
   return ++seen[r.id]>16;
  }),rows.end());
 }
 bool load(const waymark_local::HealthFiles& f,Time t){
  HANDLE h=CreateFileW(f.file().c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
  if(h==INVALID_HANDLE_VALUE)return GetLastError()==ERROR_FILE_NOT_FOUND;
  BY_HANDLE_FILE_INFORMATION info{};
  DWORD got=0;
  auto read=[&](void* p,DWORD n){return ReadFile(h,p,n,&got,nullptr)&&got==n;};
  bool ok=GetFileInformationByHandle(h,&info)&&!(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))
    &&!info.nFileSizeHigh&&info.nFileSizeLow<=maxBytes&&read(&header,sizeof(header))&&header.magic==Header{}.magic
    &&header.version==1&&header.count<=128*16&&header.salt!=Digest{}&&intact(header)
    &&info.nFileSizeLow==sizeof(Header)+header.count*sizeof(Record);
  if(ok){
   rows.resize(header.count);
   if(header.count)ok=read(rows.data(),DWORD(rows.size()*sizeof(Record)));
  }
  CloseHandle(h);
  if(!ok)return false;
  rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const Record& r){return !intact(r)||!r.valid(t);}),rows.end());
  prune(t);
  return true;
 }
 bool save(const waymark_local::HealthFiles& f){
  header.count=DWORD(rows.size());
  if(rows.size()>128*16||sizeof(Header)+rows.size()*sizeof(Record)>maxBytes||!seal(header))return false;
  auto temp=f.file(true);
  if(!f.removeFile(temp))return false;
  HANDLE h=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
  if(h==INVALID_HANDLE_VALUE)return false;
  DWORD wrote=0;
  auto write=[&](const void* p,DWORD n){return WriteFile(h,p,n,&wrote,nullptr)&&wrote==n;};
  bool ok=write(&header,sizeof(header))&&write(rows.data(),DWORD(rows.size()*sizeof(Record)))&&FlushFileBuffers(h);
  CloseHandle(h);
  if(ok&&MoveFileExW(temp.c_str(),f.file().c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
  f.removeFile(temp);
  return false;
 }
};

inline Record reading(const Drive& d,Time t,Time session){
 const auto& v=d.health;
 Record r;
 r.source=v.critical>=0||d.bus==L"NVMe"?2:1;
 r.time=t;r.visit=session;
 r.hours=v.hours;r.used=v.used;r.temp=v.celsius<0?-1:v.celsius;
 if(r.source==2){r.spare=v.spare;r.errors=v.mediaErrors;}
 r.flags=r.fields();
 return r;
}
inline wstring date(Time t){
 FILETIME ft{DWORD(t),DWORD(t>>32)};
 SYSTEMTIME st{};FileTimeToSystemTime(&ft,&st);
 wchar_t out[64]{};
 GetDateFormatW(LOCALE_INVARIANT,0,&st,L"d MMMM yyyy",out,64);
 return out;
}
inline void append(wstring& s,const wstring& part){if(!s.empty())s+=L"    ";s+=part;}
inline void compare(Drive& d,const Record& a,const Record& b){
 if(a.source!=b.source){d.since=L"Health source changed. This reading starts a new comparison.";return;}
 auto days=(b.time-a.time)/day;
 d.since=L"Since "+date(a.time)+L" UTC"+(days?L"    "+to_wstring(days)+(days==1?L" day ago":L" days ago"):L"");
 bool reset=false,saturated=false;
 auto counter=[&](long long x,long long y,bool errors){
  if(x<0||y<0)return;
  if(x==LLONG_MAX||y==LLONG_MAX){saturated=true;return;}
  if(y<x){reset=true;return;}
  auto n=to_wstring(y-x);
  if(errors){d.newErrors=y-x;append(d.changes,y==x?L"No new media errors":n+(y-x==1?L" new media error":L" new media errors"));}
  else append(d.changes,n+(y-x==1?L" more power-on hour":L" more power-on hours"));
 };
 counter(a.errors,b.errors,true);counter(a.hours,b.hours,false);
 auto change=[&](const wchar_t* label,int x,int y,bool temp=false){
  if(x<0||y<0)return;
  int diff=y-x;
  append(d.trend,wstring(label)+(diff>0?L" +":L" ")+to_wstring(diff)+(temp?L" \u00B0C":abs(diff)==1?L" point":L" points"));
 };
 if(a.used>=0&&b.used>=0&&b.used<a.used)reset=true;
 else change(L"Wear",a.used,b.used);
 change(L"Spare",a.spare,b.spare);change(L"Temperature",a.temp,b.temp,true);
 if(reset)d.notice=L"Lower lifetime counter. This reading starts a new comparison.";
 else if(saturated)d.notice=L"A lifetime counter reached its limit. Its change is unavailable.";
 else if(d.changes.empty()&&d.trend.empty())d.notice=L"No comparable measurements were reported.";
}
constexpr auto unavailable=L"Current health is available. Previous readings could not be saved.";
constexpr auto inPE=L"Local health history is unavailable in Waymark PE.";
inline void status(Drive& d,const wchar_t* text){
 d.newErrors=0;d.since=text;d.changes.clear();d.trend.clear();d.notice.clear();
}
struct Visit {
 Store previous;
 Time session=0;
 bool started=false;
 // Snapshot before enumeration. A second window can then save without moving this baseline.
 void start(Time t=0){
  if(started)return;
  waymark_local::HealthFiles files;
  Store initial;
  if(!files.open(true)||!initial.load(files,t?t:now())||!randomBytes(&session,sizeof(session))||!session)return;
  previous=std::move(initial);started=true;
 }
 void update(std::vector<Drive>& drives,bool pe,Time t=0){
  for(auto& d:drives)status(d,pe?inPE:unavailable);
  if(pe||drives.empty())return;
  if(!started)start(t);
  if(!started)return;
  std::map<wstring,int> counts;
  for(auto& d:drives)++counts[identity(d)];
  waymark_local::HealthFiles files;
  Store current;
  if(!files.open(true))return;
  // Timestamp after taking the lock so a writer that just finished cannot look like a future visit.
  if(!t)t=now();
  if(!current.load(files,t))return;
  auto& salt=current.header.salt;
  if(salt==Digest{}&&!randomBytes(salt.data(),32))return;
  // Clear in another window invalidates the old salt and all cached comparisons.
  if(previous.header.salt!=salt){previous.rows.clear();previous.header.salt=salt;}
  std::vector<Drive*> pending;
  for(auto& d:drives){
   auto id=identity(d);
   if(id.empty()||counts[id]!=1){d.since=L"This drive does not report a unique, reliable serial for comparison.";continue;}
   Record r=reading(d,t,session);
   if(!r.flags){d.since=L"No comparable measurements were reported.";continue;}
   if(pending.size()>=128||!key(salt,id,r.id)||!r.valid(t)||!seal(r))continue;
   auto& rows=current.rows;
   rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const Record& old){
    return old.id==r.id&&old.visit==session;
   }),rows.end());
   rows.insert(rows.begin(),r);
   pending.push_back(&d);
   d.since=L"First health reading saved on this PC.";
   for(const auto& old:previous.rows)if(old.id==r.id&&old.time<=t&&t-old.time<=365*day){
    compare(d,old,r);break;
   }
  }
  if(pending.empty())return;
  current.prune(t);
  if(!current.save(files)){
   for(auto d:pending){
    if(d->since.find(L"Since ")==0)d->notice=L"The current reading could not be saved.";
    else status(*d,unavailable);
   }
  }
 }
};
}
