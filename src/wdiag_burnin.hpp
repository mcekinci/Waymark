#pragma once
// Burn-in parts that do not need a driver: a constant load with known answers, what Windows reports about the
// processor and hardware errors, the record that survives a crash, and the saved runs for before and after.
#include <windows.h>
#include <intrin.h>
#include <immintrin.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <winevt.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <optional>
#include <sstream>
#include <iomanip>
#include <string>
#include <vector>
#include "atomic_text_save.hpp"
#pragma comment(lib,"wevtapi.lib")
namespace burnin {
constexpr int LoadVersion=1; // raise when the load changes: runs of different versions are not compared
constexpr int Chains=10,Rounds=40000;
using Answer=std::array<double,Chains*4>;

// The same arithmetic with SSE2 and with AVX gives bit-identical answers, so one is the reference for the other.
inline void loadSse2(Answer& out){
 const __m128d a=_mm_set1_pd(0.999993),b=_mm_set1_pd(0.0000113);__m128d x[Chains*2];
 for(int i=0;i<Chains*2;++i)x[i]=_mm_set_pd(0.05*(i*2+2),0.05*(i*2+1));
 for(int round=0;round<Rounds;++round)for(auto& v:x)v=_mm_add_pd(_mm_mul_pd(v,a),b);
 for(int i=0;i<Chains*2;++i)_mm_storeu_pd(out.data()+i*2,x[i]);}
inline void loadAvx(Answer& out){
 const __m256d a=_mm256_set1_pd(0.999993),b=_mm256_set1_pd(0.0000113);
 const auto first=[](int i){return _mm256_set_pd(0.05*(i*4+4),0.05*(i*4+3),0.05*(i*4+2),0.05*(i*4+1));};
 __m256d x0=first(0),x1=first(1),x2=first(2),x3=first(3),x4=first(4),x5=first(5),x6=first(6),x7=first(7),x8=first(8),x9=first(9);
 const auto step=[&](__m256d v){return _mm256_add_pd(_mm256_mul_pd(v,a),b);};
 for(int round=0;round<Rounds;++round){x0=step(x0);x1=step(x1);x2=step(x2);x3=step(x3);x4=step(x4);x5=step(x5);x6=step(x6);x7=step(x7);x8=step(x8);x9=step(x9);}
 const __m256d all[Chains]={x0,x1,x2,x3,x4,x5,x6,x7,x8,x9};
 for(int i=0;i<Chains;++i)_mm256_storeu_pd(out.data()+i*4,all[i]);
 _mm256_zeroupper();}
inline bool same(const Answer& a,const Answer& b){return !memcmp(a.data(),b.data(),sizeof(a));}

struct Sample {double second=0,mhz=0,limit=0;bool loaded=false,ac=true;int cpu=-1,gpu=-1,drive=-1;bool hot=false;double packageWatts=0;}; // 0 or -1: not measured

// % Processor Performance and % Performance Limit need no driver and no administrator rights. WinPE may lack them.
struct Meter {
 HMODULE library=nullptr;PDH_HQUERY query=nullptr;PDH_HCOUNTER base=nullptr,speed=nullptr,held=nullptr;
 decltype(&PdhCollectQueryData) collect=nullptr;decltype(&PdhGetFormattedCounterValue) format=nullptr;decltype(&PdhCloseQuery) close=nullptr;
 Meter(){
  library=LoadLibraryExW(L"pdh.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);if(!library)return;
  auto open=reinterpret_cast<decltype(&PdhOpenQueryW)>(GetProcAddress(library,"PdhOpenQueryW"));
  auto add=reinterpret_cast<decltype(&PdhAddEnglishCounterW)>(GetProcAddress(library,"PdhAddEnglishCounterW"));
  collect=reinterpret_cast<decltype(collect)>(GetProcAddress(library,"PdhCollectQueryData"));
  format=reinterpret_cast<decltype(format)>(GetProcAddress(library,"PdhGetFormattedCounterValue"));
  close=reinterpret_cast<decltype(close)>(GetProcAddress(library,"PdhCloseQuery"));
  if(!open||!add||!collect||!format||!close||open(nullptr,0,&query)){query=nullptr;return;}
  if(add(query,L"\\Processor Information(_Total)\\Processor Frequency",0,&base))base=nullptr;
  if(add(query,L"\\Processor Information(_Total)\\% Processor Performance",0,&speed))speed=nullptr;
  if(add(query,L"\\Processor Information(_Total)\\% Performance Limit",0,&held))held=nullptr;
  collect(query);}
 ~Meter(){if(query&&close)close(query);if(library)FreeLibrary(library);}
 Meter(const Meter&)=delete;Meter& operator=(const Meter&)=delete;
 double value(PDH_HCOUNTER counter)const{
  PDH_FMT_COUNTERVALUE v{};
  if(!counter||format(counter,PDH_FMT_DOUBLE|PDH_FMT_NOCAP100,nullptr,&v))return 0;
  return v.CStatus==PDH_CSTATUS_VALID_DATA||v.CStatus==PDH_CSTATUS_NEW_DATA?v.doubleValue:0;}
 Sample read(double second,bool loaded)const{
  Sample s;s.second=second;s.loaded=loaded;
  SYSTEM_POWER_STATUS power{};if(GetSystemPowerStatus(&power))s.ac=power.ACLineStatus!=0;
  if(query&&!collect(query)){s.mhz=value(base)*value(speed)/100;s.limit=value(held);}
  return s;}
};

inline ULONGLONG wallClock(){FILETIME t{};GetSystemTimeAsFileTime(&t);return ULONGLONG(t.dwHighDateTime)<<32|t.dwLowDateTime;}
struct Events {int errors=0,warnings=0;bool read=false;};
// System log events since a moment: hardware errors, or the crashes that end a Burn-in.
inline Events events(ULONGLONG since,bool crashes=false){
 Events found;FILETIME time{DWORD(since),DWORD(since>>32)};SYSTEMTIME t{};if(!FileTimeToSystemTime(&time,&t))return found;
 wchar_t when[40];swprintf_s(when,L"%04u-%02u-%02uT%02u:%02u:%02u.000Z",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond);
 const std::wstring who=crashes?L"((Provider[@Name='Microsoft-Windows-Kernel-Power'] and EventID=41) or (Provider[@Name='Microsoft-Windows-WER-SystemErrorReporting'] and EventID=1001))":L"Provider[@Name='Microsoft-Windows-WHEA-Logger']";
 const auto count=[&](const wchar_t* levels){
  const auto path=L"*[System["+who+L" and "+levels+L" and TimeCreated[@SystemTime>='"+when+L"']]]";
  EVT_HANDLE query=EvtQuery(nullptr,L"System",path.c_str(),EvtQueryChannelPath|EvtQueryForwardDirection);if(!query)return -1;
  int n=0;EVT_HANDLE item[16];DWORD got=0;
  while(n<1000&&EvtNext(query,16,item,2000,0,&got)){n+=int(got);for(DWORD i=0;i<got;++i)EvtClose(item[i]);}
  // Only the end of the log is a complete count; a timeout or failure must not read as "no errors".
  const bool complete=n>=1000||GetLastError()==ERROR_NO_MORE_ITEMS;EvtClose(query);return complete?n:-1;};
 const int errors=count(L"(Level=1 or Level=2)"),warnings=count(L"Level=3");
 found.read=errors>=0&&warnings>=0;found.errors=(std::max)(0,errors);found.warnings=(std::max)(0,warnings);return found;}

// One fixed-size line, rewritten and flushed every two seconds. It is still there only if the run was cut short.
struct Mark {ULONGLONG started=0,updated=0;unsigned minutes=0,total=0,mhz=0;};
inline std::string encode(const Mark& m){
 char text[256];const int n=sprintf_s(text,"burn-in 1 %llu %llu %u %u %u end",m.started,m.updated,m.minutes,m.total,m.mhz);
 std::string line(text,size_t((std::max)(0,n)));line.resize(126,' ');return line+"\r\n";}
inline bool decode(const std::string& text,Mark& m){
 Mark read;char tail[8]{};
 if(sscanf_s(text.c_str(),"burn-in 1 %llu %llu %u %u %u %7s",&read.started,&read.updated,&read.minutes,&read.total,&read.mhz,tail,unsigned(sizeof(tail)))!=6||strcmp(tail,"end")||read.updated<read.started)return false;
 m=read;return true;}
struct Record {
 HANDLE file=INVALID_HANDLE_VALUE;std::wstring path;
 explicit Record(const std::wstring& where):path(where){if(path.empty())return;file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);}
 bool write(const Mark& m){
  if(file==INVALID_HANDLE_VALUE)return false;const auto text=encode(m);DWORD done=0;
  return SetFilePointer(file,0,nullptr,FILE_BEGIN)!=INVALID_SET_FILE_POINTER&&WriteFile(file,text.data(),DWORD(text.size()),&done,nullptr)&&done==text.size()&&FlushFileBuffers(file);}
 ~Record(){if(file!=INVALID_HANDLE_VALUE){CloseHandle(file);DeleteFileW(path.c_str());}} // every orderly end, Stop included
 Record(const Record&)=delete;Record& operator=(const Record&)=delete;
};
inline std::string readText(const std::wstring& path){
 HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);if(file==INVALID_HANDLE_VALUE)return {};
 BY_HANDLE_FILE_INFORMATION info{};
 if(GetFileType(file)!=FILE_TYPE_DISK||!GetFileInformationByHandle(file,&info)||
    (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))){CloseHandle(file);return {};}
 char text[1024]{};DWORD got=0;if(!ReadFile(file,text,sizeof(text),&got,nullptr))got=0;
 CloseHandle(file);return std::string(text,got);}
inline std::wstring folder(){
 wchar_t local[32768]{};const DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768);
 return n&&n<32768?std::wstring(local)+L"\\Waymark\\Burn-in":L"";}
// What happened to a run that never ended; empty when there is none, or while one is still running.
inline std::wstring interrupted(const std::wstring& path){
 Mark m;if(path.empty()||!decode(readText(path),m))return L"";
 std::wstring said=L"The last Burn-in stopped at minute "+std::to_wstring(m.minutes)+L" of "+std::to_wstring(m.total);
 const bool restarted=wallClock()-GetTickCount64()*10000>m.updated;
 const auto crash=restarted?events(m.updated,true):Events{};
 said+=crash.errors+crash.warnings?L": Windows logged a crash or power loss.":restarted?L": the PC restarted before it finished.":L": WDIAG closed before it finished.";
 if(m.mhz){wchar_t clock[48];swprintf_s(clock,L" Last clock %.1f GHz.",m.mhz/1000.0);said+=clock;}
 return said;}

struct Summary {bool valid=false,ac=true;int version=LoadVersion;double mhz=0,firstMhz=0,heldShare=0,rate=0;ULONGLONG when=0;
 double cpuIdle=-1,cpuSteady=-1,cpuPeak=-1,hotShare=0;int gpuPeak=-1,drivePeak=-1;
 double packageWatts=0,pairedCPU=-1;std::optional<double> roomC;}; // temperatures in C, -1 when not read
inline bool validRoom(double c){return std::isfinite(c)&&c>=-273.15;}
inline std::optional<double> parseRoom(const std::wstring& text){
 const auto* begin=text.c_str();wchar_t* end=nullptr;const double value=std::wcstod(begin,&end);
 if(begin==end||!validRoom(value))return {};
 while(std::iswspace(*end))++end;
 return *end?std::nullopt:std::optional<double>(value);
}
inline std::optional<double> resistance(const Summary& s){
 if(!s.roomC||!validRoom(*s.roomC)||!(s.packageWatts>0)||!std::isfinite(s.packageWatts)||
    !(s.pairedCPU>0)||!std::isfinite(s.pairedCPU)||s.pairedCPU<*s.roomC)return {};
 return (s.pairedCPU-*s.roomC)/s.packageWatts;
}
// Steady figures are the mean of the last two minutes under load; the first ten seconds show what short turbo reached.
inline Summary summarize(const std::vector<Sample>& samples){
 Summary s;double begin=-1,end=-1;
 for(auto& x:samples)if(x.loaded){if(begin<0)begin=x.second;end=x.second;}
 if(begin<0)return s;
 double sum=0,heat=0,cool=0,power=0,pairedHeat=0,pairedPower=0;int n=0,held=0,measured=0,hot=0,warm=0,idle=0,read=0,powered=0,paired=0;
 for(auto& x:samples){s.gpuPeak=(std::max)(s.gpuPeak,x.gpu);s.drivePeak=(std::max)(s.drivePeak,x.drive);
  if(!x.loaded&&x.cpu>0&&x.second<begin){cool+=x.cpu;++idle;}}
 for(auto& x:samples)if(x.loaded){
  s.ac=s.ac&&x.ac;
  if(x.limit>0){++measured;held+=x.limit<99.5;}
  if(x.cpu>0){++read;hot+=x.hot;s.cpuPeak=(std::max)(s.cpuPeak,double(x.cpu));if(x.second>=end-120){heat+=x.cpu;++warm;}}
  if(x.second>=end-120&&x.packageWatts>0&&std::isfinite(x.packageWatts)){
   power+=x.packageWatts;++powered;
   if(x.cpu>0){pairedHeat+=x.cpu;pairedPower+=x.packageWatts;++paired;}
  }
  if(x.mhz<=0)continue;
  if(x.second<=begin+10)s.firstMhz=(std::max)(s.firstMhz,x.mhz);
  if(x.second>=end-120){sum+=x.mhz;++n;}}
 if(n)s.mhz=sum/n;if(measured)s.heldShare=100.0*held/measured;
 if(warm)s.cpuSteady=heat/warm;if(idle)s.cpuIdle=cool/idle;if(read)s.hotShare=100.0*hot/read;
 // Use the same sampling set for both averages when presenting resistance.
 // Thermal resistance needs both readings together in at least half of the steady samples of each kind.
 if(paired&&paired*2>=warm&&paired*2>=powered){s.packageWatts=pairedPower/paired;s.pairedCPU=pairedHeat/paired;}
 else if(powered)s.packageWatts=power/powered;
 s.valid=true;return s;}
inline std::string encode(const Summary& s){
 char text[320];const int n=sprintf_s(text,"thermal 3 %d %llu %d %.3f %.3f %.3f %.3f %.1f %.1f %.3f %.3f %.9g end\r\n",
  s.version,s.when,s.ac?1:0,s.mhz,s.firstMhz,s.heldShare,s.rate,s.cpuSteady,s.cpuPeak,s.packageWatts,s.pairedCPU,s.roomC.value_or(-999.0));
 return std::string(text,size_t((std::max)(0,n)));}
inline bool decode(const std::string& text,Summary& s){
 Summary read;int ac=0,format=0;char tail[8]{};double room=-999;
 if(sscanf_s(text.c_str(),"thermal %d",&format)!=1)return false;
 const auto args=unsigned(sizeof(tail));
 int fields=0;
 switch(format){
 case 1:fields=sscanf_s(text.c_str(),"thermal 1 %d %llu %d %lf %lf %lf %lf %7s",&read.version,&read.when,&ac,&read.mhz,&read.firstMhz,&read.heldShare,&read.rate,tail,args);if(fields!=8)return false;break;
 case 2:fields=sscanf_s(text.c_str(),"thermal 2 %d %llu %d %lf %lf %lf %lf %lf %lf %7s",&read.version,&read.when,&ac,&read.mhz,&read.firstMhz,&read.heldShare,&read.rate,&read.cpuSteady,&read.cpuPeak,tail,args);if(fields!=10)return false;break;
 case 3:fields=sscanf_s(text.c_str(),"thermal 3 %d %llu %d %lf %lf %lf %lf %lf %lf %lf %lf %lf %7s",&read.version,&read.when,&ac,&read.mhz,&read.firstMhz,&read.heldShare,&read.rate,&read.cpuSteady,&read.cpuPeak,&read.packageWatts,&read.pairedCPU,&room,tail,args);if(fields!=13)return false;break;
 default:return false;
 }
 if(strcmp(tail,"end"))return false;
 if(validRoom(room))read.roomC=room;
 read.ac=ac!=0;read.valid=true;s=read;return true;}
// The Temperature result: the processor against its own limit, plus the hottest graphics adapter and drive when they report.
struct Heat {std::string result,detail;};
inline Heat judgeHeat(const Summary& s,int limit,const std::string& why){
 Heat h{"Passed",""};char text[256];
 if(s.cpuPeak<0){h.result="Skipped";h.detail="Processor temperature not read: "+why+".";}
 else{
  int n=s.cpuIdle>0?sprintf_s(text,"Processor: idle %.0f C, ",s.cpuIdle):0;
  n+=sprintf_s(text+n,sizeof(text)-n,"steady %.0f C under load, peak %.0f C",s.cpuSteady>0?s.cpuSteady:s.cpuPeak,s.cpuPeak);
  if(limit>0)n+=sprintf_s(text+n,sizeof(text)-n," (its limit is %d C)",limit);
  h.detail=std::string(text)+".";
  if(s.hotShare>=1){h.result="Warning";sprintf_s(text,"%.0f",s.hotShare);h.detail+=std::string(" It was at its heat limit and slowed itself for ")+text+"% of the load: check the cooler, fans and thermal paste.";}
  else if(limit>0&&s.cpuPeak>=limit-5){h.result="Warning";h.detail+=" It came within 5 C of its limit: check the cooler, fans and thermal paste.";}}
 if(s.gpuPeak>0)h.detail+=" Graphics peak "+std::to_string(s.gpuPeak)+" C.";
 if(s.drivePeak>0){h.detail+=" Hottest drive "+std::to_string(s.drivePeak)+" C.";if(s.drivePeak>=70){h.result="Warning";h.detail+=" A drive at 70 C or more needs more airflow.";}}
 return h;}
inline bool saveText(const std::wstring& path,const std::string& text){
 return atomic_text_save::save_bytes(path,text);
}
inline bool readRun(const std::filesystem::path& path,Summary& run){return decode(readText(path.wstring()),run)&&run.when;}
inline std::filesystem::path archivePath(const std::filesystem::path& folder,ULONGLONG when){
 return folder/(L"thermal-"+std::to_wstring(when)+L".txt");
}
inline std::vector<Summary> savedRuns(const std::filesystem::path& at){
 std::vector<Summary> runs;
 if(at.empty())return runs;
 const auto append=[&](const std::filesystem::path& path){Summary run;if(readRun(path,run))runs.push_back(run);};
 std::error_code error;
 for(std::filesystem::directory_iterator it(at,error),end;!error&&it!=end;it.increment(error)){
  const auto name=it->path().filename().wstring();
  if(name.rfind(L"thermal-",0)==0&&it->path().extension()==L".txt")append(it->path());
 }
 append(at/L"first.txt");append(at/L"latest.txt");
 std::stable_sort(runs.begin(),runs.end(),[](const Summary& a,const Summary& b){return a.when<b.when;});
 runs.erase(std::unique(runs.begin(),runs.end(),[](const Summary& a,const Summary& b){return a.when==b.when;}),runs.end());
 return runs;
}
struct RunPair {
 ULONGLONG before=0,after=0;bool pinnedBefore=false,pinnedAfter=false;
 void refresh(const std::vector<Summary>& runs){
  const auto contains=[&](ULONGLONG when){return std::any_of(runs.begin(),runs.end(),[&](const Summary& run){return run.when==when;});};
  if(!pinnedBefore||!contains(before)){pinnedBefore=false;before=runs.empty()?0:runs.front().when;}
  if(!pinnedAfter||!contains(after)){pinnedAfter=false;after=runs.size()<2?0:runs.back().when;}
 }
 void select(bool pickAfter,ULONGLONG when){
  if(pickAfter){after=when;pinnedAfter=true;}else{before=when;pinnedBefore=true;}
 }
 bool ready()const{return before&&after&&before!=after;}
};
inline std::string runDate(ULONGLONG when){
 FILETIME utc{DWORD(when),DWORD(when>>32)},local{};SYSTEMTIME t{};
 if(!FileTimeToLocalFileTime(&utc,&local)||!FileTimeToSystemTime(&local,&t))return "Undated";
 char stamp[40];sprintf_s(stamp,"%04u-%02u-%02u %02u:%02u:%02u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond);
 return stamp;
}
inline std::string compare(const Summary& before,const Summary& after,const char* name="Before",bool saved=false){
 if(!before.valid||!after.valid)return {};
 if(before.version!=after.version)return "These runs used a different load and cannot be compared.";
 const auto begin=runDate(before.when),end=runDate(after.when);
 std::ostringstream text;
 text<<name<<" ("<<begin<<") to "<<(saved?end:"now")<<":";
 if(before.mhz>0&&after.mhz>0)text<<std::fixed<<std::setprecision(2)<<" clock "<<before.mhz/1000<<" to "<<after.mhz/1000
  <<" GHz ("<<std::showpos<<std::setprecision(0)<<(after.mhz/before.mhz-1)*100<<std::noshowpos<<"%),";
 if(before.cpuSteady>0&&after.cpuSteady>0)text<<std::fixed<<std::setprecision(0)<<" steady processor temperature "<<before.cpuSteady
  <<" to "<<after.cpuSteady<<" C ("<<std::showpos<<after.cpuSteady-before.cpuSteady<<std::noshowpos<<" C),";
 if(before.packageWatts>0&&after.packageWatts>0)text<<std::fixed<<std::setprecision(1)<<" package power "<<before.packageWatts<<" to "<<after.packageWatts<<" W,";
 if(before.rate>0&&after.rate>0)text<<std::fixed<<std::setprecision(1)<<" work done "<<std::showpos<<(after.rate/before.rate-1)*100<<std::noshowpos<<"%,";
 const auto a=resistance(before),b=resistance(after);
 if(a&&b)text<<std::fixed<<std::setprecision(2)<<" thermal resistance "<<*a<<" to "<<*b<<" \xC2\xB0" "C/W ("
  <<std::showpos<<*b-*a<<" \xC2\xB0" "C/W),";
 std::string said=text.str();
 if(said.back()==',')said.back()='.';
 else said+=" no comparable measurements.";
 if(before.ac!=after.ac)said+=" One run used battery power. Compare runs with the same power source.";
 if(!a||!b)said+=" Thermal resistance requires room temperature, and package watts and processor temperature read together in at least half of the steady samples, in both runs.";
 return said;}
// Windows Memory Diagnostic's last result, and corrected memory errors (WHEA-Logger event 47) in the last 30 days.
struct MemoryHistory {
 bool diagnosticRead=false;
 int last=-1; // -1 no result, 0 no errors, 1 errors found
 ULONGLONG when=0;
 int corrected=0;
 bool pe=false;
 bool wheaRead=diagnosticRead; // Complete snapshots can initialize both read flags together.
};
inline MemoryHistory memoryHistory(){
 MemoryHistory h;HKEY mini=nullptr;
 if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\MiniNT",0,KEY_READ,&mini)==ERROR_SUCCESS){RegCloseKey(mini);h.pe=true;return h;}
 EVT_HANDLE query=EvtQuery(nullptr,L"System",L"*[System[Provider[@Name='Microsoft-Windows-MemoryDiagnostics-Results'] and (EventID=1101 or EventID=1102 or EventID=1201 or EventID=1202)]]",EvtQueryChannelPath|EvtQueryReverseDirection);
 DWORD got=0;
 if(query){
  EVT_HANDLE item=nullptr;bool ok=true;
  if(EvtNext(query,1,&item,2000,0,&got)&&got){
   ok=false;
   if(EVT_HANDLE context=EvtCreateRenderContext(0,nullptr,EvtRenderContextSystem)){
    std::vector<BYTE> buffer(4096);DWORD used=0,count=0;
    bool rendered=EvtRender(context,item,EvtRenderEventValues,DWORD(buffer.size()),buffer.data(),&used,&count)!=0;
    if(!rendered&&GetLastError()==ERROR_INSUFFICIENT_BUFFER){buffer.resize(used);rendered=EvtRender(context,item,EvtRenderEventValues,DWORD(buffer.size()),buffer.data(),&used,&count)!=0;}
    if(rendered&&count>EvtSystemTimeCreated){
     const auto* v=reinterpret_cast<const EVT_VARIANT*>(buffer.data());
     const auto id=v[EvtSystemEventID].UInt16Val;
     if(id==1102||id==1202)h.last=1;
     else if(id==1101||id==1201)h.last=0;
     h.when=v[EvtSystemTimeCreated].FileTimeVal;ok=h.last>=0;}
    EvtClose(context);}
   EvtClose(item);}
  else ok=GetLastError()==ERROR_NO_MORE_ITEMS;
  EvtClose(query);h.diagnosticRead=ok;
 }
 EVT_HANDLE whea=EvtQuery(nullptr,L"System",L"*[System[Provider[@Name='Microsoft-Windows-WHEA-Logger'] and EventID=47 and TimeCreated[timediff(@SystemTime) <= 2592000000]]]",EvtQueryChannelPath|EvtQueryForwardDirection);
 if(!whea)return h;
 EVT_HANDLE items[16];int n=0;
 while(n<1000&&EvtNext(whea,16,items,2000,0,&got)){n+=int(got);for(DWORD i=0;i<got;++i)EvtClose(items[i]);}
 const bool complete=n>=1000||GetLastError()==ERROR_NO_MORE_ITEMS;EvtClose(whea);
 if(complete){h.corrected=n;h.wheaRead=true;}
 return h;}
struct Said {std::string result,detail,error;};
inline Said judgeMemoryHistory(const MemoryHistory& h){
 Said s{"Passed","",""};
 if(h.pe){s.result="Not applicable";s.detail="Not read in Waymark PE: its System log is Waymark PE's own, not the installed Windows'.";return s;}
 if(!h.diagnosticRead)s.detail="Windows Memory Diagnostic results could not be read.";
 else if(h.last==1){s.result="Failed";s.error="WINDOWS_MEMORY_DIAGNOSTIC";s.detail="Windows Memory Diagnostic found memory errors ("+runDate(h.when)+"). Test the modules one at a time and replace the failing one.";}
 else if(h.last==0)s.detail="Windows Memory Diagnostic found no errors ("+runDate(h.when)+").";
 else{s.result="Not applicable";s.detail="Windows Memory Diagnostic has not run on this PC. It tests all memory at a restart: choose Schedule Windows Memory Diagnostic.";}
 if(h.corrected){if(s.result!="Failed")s.result="Warning";s.detail+=" Windows corrected "+std::to_string(h.corrected)+(h.corrected>=1000?"+":"")+" memory error(s) in the last 30 days (WHEA event 47): a module or its slot may be failing.";}
 else if(h.wheaRead)s.detail+=" No corrected memory errors in the last 30 days.";
 else s.detail+=" Corrected memory error history could not be read.";
 if(s.result!="Failed"&&s.result!="Warning"&&(!h.diagnosticRead||!h.wheaRead))s.result="Skipped";
 return s;}
}
