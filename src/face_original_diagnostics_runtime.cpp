#include "face_original_diagnostics_runtime.hpp"
#include "drive_health.hpp"
#include "wdiag_live.hpp"
#include "wdiag_estimate.hpp"
#include "wdiag_burnin.hpp"
#include "wdiag_temps.hpp"
#include <filesystem>
#include <sstream>
#include <iomanip>
#include <memory>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <atomic>
#include <mutex>
#include <thread>
#include <algorithm>
#include <intrin.h>
#include <immintrin.h>
#include <winioctl.h>
#include <batclass.h>
#include <setupapi.h>
#pragma comment(lib,"setupapi.lib")
namespace face {
using wdiag_live::live;
// One physical disk as the storage tests see it; engine tests substitute fixtures.
struct Drive {
 enum Kind {Ata,Nvme,Other};
 std::string name;Kind kind=Other;bool ssd=false;uint64_t bytes=0;uint32_t sector=512;
 DWORD access=0;  // Nonzero: Windows refused raw access with this error.
 size_t lane=0;   // Its place in the live view.
 virtual ~Drive()=default;
 virtual DWORD read(uint64_t offset,void* buffer,uint32_t bytes)=0;          // Sector-aligned; ERROR_SUCCESS or a Windows error.
 virtual bool smart(BYTE feature,BYTE address,BYTE pages,void* out)=0;      // ATA SMART READ DATA / THRESHOLDS / READ LOG.
 virtual int smartStatus()=0;                                                // 1 OK, 0 threshold exceeded, -1 no answer.
 virtual bool nvmeLog(BYTE id,void* out,DWORD bytes)=0;
 virtual DWORD selfTest(int code)=0;                                         // 1 short, 2 extended, 3 conveyance, 127 abort.
};
#ifdef WAYMARK_FACE_ENGINE_TEST
namespace testing {bool realSensors=false,cpuHot=false;int cpuCelsius=0,gpuCelsius=0;std::wstring outputRoot;int stressPinLimit=-1;unsigned burnMillis=0;ULONGLONG selfTestMillis=0;bool burnFault=false,cpuFault=false,memoryFault=false;unsigned stressSeconds=0;double fakeWatts=0;size_t memoryBytes=0;ULONGLONG testMillis=0,pollMillis=0;std::vector<std::shared_ptr<Drive>> drives;std::optional<burnin::MemoryHistory> memoryHistory;}
#endif
namespace {
struct Check {std::string name,result,detail,error;ULONGLONG elapsed=0;bool partial=false;};
struct Watch {LARGE_INTEGER began{},frequency{};Watch(){QueryPerformanceFrequency(&frequency);QueryPerformanceCounter(&began);}ULONGLONG ms()const{LARGE_INTEGER end{};QueryPerformanceCounter(&end);return frequency.QuadPart?ULONGLONG((end.QuadPart-began.QuadPart)*1000/frequency.QuadPart):0;}};
struct Stopped {bool canceled;};
// Shared stop state polled by every worker thread: 1 = canceled, 2 = time limit.
struct Run {
 HANDLE cancel;ULONGLONG began,limit;std::atomic<int> abort{0};std::string stopDetail;std::optional<double> roomC;std::vector<face::Point> timeline;
 bool poll(){if(abort.load(std::memory_order_relaxed))return true;if(cancel&&WaitForSingleObject(cancel,0)==WAIT_OBJECT_0){abort=1;return true;}if(GetTickCount64()-began>limit){int none=0;abort.compare_exchange_strong(none,2);return true;}return false;}
 void raise(){if(poll())throw Stopped{abort.load()==1};}
};
std::string xml(const std::string& value){std::string out;for(char c:value){switch(c){case '&':out+="&amp;";break;case '<':out+="&lt;";break;case '>':out+="&gt;";break;case '"':out+="&quot;";break;default:out+=c;}}return out;}
std::wstring widen(const std::string& value){return std::wstring(value.begin(),value.end());}
std::filesystem::path outputRoot(){
#ifdef WAYMARK_FACE_ENGINE_TEST
 if(!testing::outputRoot.empty())return testing::outputRoot;
#endif
 wchar_t local[32768]{};DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768);if(!n||n>=32768)throw std::runtime_error("Local application data folder is unavailable.");return std::filesystem::path(local)/L"Waymark"/L"FACE"/L"Runs";
}
template<class F> void parallel(size_t count,F f){
 std::vector<std::thread> threads;threads.reserve(count);
 try{for(size_t i=0;i<count;++i)threads.emplace_back([&f,i]{f(i);});}catch(...){for(auto& t:threads)t.join();throw std::runtime_error("Cannot start diagnostic worker threads.");}
 for(auto& t:threads)t.join();
}
using temps::processors;
size_t l2Bytes(){
 size_t best=0;DWORD bytes=0;GetLogicalProcessorInformationEx(RelationCache,nullptr,&bytes);std::vector<BYTE> buffer(bytes);
 if(bytes&&GetLogicalProcessorInformationEx(RelationCache,reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()),&bytes))for(DWORD at=0;at<bytes;){auto item=reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()+at);if(item->Cache.Level==2)best=std::max<size_t>(best,item->Cache.CacheSize);if(!item->Size)break;at+=item->Size;}
 return std::clamp<size_t>(best?best:256*1024,64*1024,8*1024*1024);
}

// ---- CPU: original CPU_Quick/CPU_Thorough test catalogue. Each vector/ALU result is
// compared with an independent scalar computation of the same inputs.
struct Features {bool always=true,mmx,sse,sse2,sse3,ssse3,sse41,sse42,sse4a,avx,avx2;};
Features detect(){
 int r[4]{};Features f{};__cpuid(r,0);int max=r[0];__cpuid(r,1);int c=r[2],d=r[3];
 f.mmx=d>>23&1;f.sse=d>>25&1;f.sse2=d>>26&1;f.sse3=c&1;f.ssse3=c>>9&1;f.sse41=c>>19&1;f.sse42=c>>20&1;
 f.avx=(c>>27&1)&&(c>>28&1)&&((_xgetbv(0)&6)==6);  // OSXSAVE checked before XGETBV.
 if(max>=7){__cpuidex(r,7,0);f.avx2=f.avx&&(r[1]>>5&1);}
 __cpuid(r,int(0x80000000u));if(unsigned(r[0])>=0x80000001u){__cpuid(r,int(0x80000001u));f.sse4a=r[2]>>6&1;}
 return f;
}
enum Outcome {Fail,Pass,Skip};
uint32_t rnd(uint32_t& s){s^=s<<13;s^=s>>17;s^=s<<5;return s;}
Outcome bad(std::string& why,const char* what,unsigned round){why=std::string(what)+" mismatch at iteration "+std::to_string(round)+".";return Fail;}
Outcome cache(uint32_t seed,bool thorough,bool,std::string& why){
 static const size_t bytes=l2Bytes();std::vector<uint32_t> storage(bytes/4);volatile uint32_t* v=storage.data();size_t n=storage.size();
 for(unsigned round=0;round<(thorough?64u:8u);++round){uint32_t base=rnd(seed);for(size_t i=0;i<n;++i)v[i]=base+uint32_t(i)*2654435761u;
  for(size_t i=n;i--;){if(v[i]!=base+uint32_t(i)*2654435761u)return bad(why,"Cache-sized buffer read-back",round);v[i]=~v[i];}
  for(size_t i=0;i<n;++i)if(v[i]!=~(base+uint32_t(i)*2654435761u))return bad(why,"Cache-sized buffer inverse read-back",round);}
 return Pass;
}
Outcome registers(uint32_t,bool thorough,bool inject,std::string& why){
 volatile uint64_t seeds[]={0,1,UINT64_MAX,0x0123456789abcdefull,0x8000000000000000ull,0x55555555aaaaaaaaull};
 const uint64_t expected[]={0x9724122692458f6dull,0x8aa71dfe27538f6dull,0x0eac5419cf600033ull,0x4f1b77ec317e41c2ull,0x1d628c3ac7be8f6dull,0x2de49ad417f801d2ull};
 for(unsigned round=0;round<(thorough?300000u:30000u);++round)for(unsigned i=0;i<6;++i){uint64_t x=seeds[i];uint64_t actual=(_rotl64(x^0xa5a5a5a55a5a5a5aull,17)*0x9e3779b185ebca87ull+0x13579bdf2468ace0ull)^_rotr64(x,11);if(inject&&round==0&&i==0)actual^=1;if(actual!=expected[i])return bad(why,"Integer register known-answer",round);}
 return Pass;
}
#if defined(_M_X64)
// MSVC x64 has no MMX intrinsics: movq mm0,[rcx]; movq mm1,[rdx]; paddw; pmullw; pxor mm0,mm1; movq [r8],mm0; emms; ret.
using MmxFn=void(*)(const uint64_t*,const uint64_t*,uint64_t*);
MmxFn mmxCode(){static MmxFn fn=[]()->MmxFn{static const unsigned char code[]={0x0F,0x6F,0x01,0x0F,0x6F,0x0A,0x0F,0xFD,0xC1,0x0F,0xD5,0xC1,0x0F,0xEF,0xC1,0x41,0x0F,0x7F,0x00,0x0F,0x77,0xC3};
 void* page=VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);if(!page)return nullptr;memcpy(page,code,sizeof(code));DWORD old=0;
 if(!VirtualProtect(page,4096,PAGE_EXECUTE_READ,&old)){VirtualFree(page,0,MEM_RELEASE);return nullptr;}FlushInstructionCache(GetCurrentProcess(),page,sizeof(code));return reinterpret_cast<MmxFn>(page);}();return fn;}
#endif
Outcome mmx(uint32_t seed,bool thorough,bool,std::string& why){
#if defined(_M_X64)
 auto op=mmxCode();if(!op){why="The MMX test routine could not be prepared in executable memory.";return Skip;}
#endif
 for(unsigned round=0;round<(thorough?200000u:20000u);++round){uint64_t a=uint64_t(rnd(seed))<<32|rnd(seed),b=uint64_t(rnd(seed))<<32|rnd(seed),actual=0,expected=0;
#if defined(_M_X64)
  op(&a,&b,&actual);
#else
  __m64 x,y;memcpy(&x,&a,8);memcpy(&y,&b,8);__m64 r=_mm_xor_si64(_mm_mullo_pi16(_mm_add_pi16(x,y),y),y);memcpy(&actual,&r,8);_mm_empty();
#endif
  for(unsigned lane=0;lane<4;++lane){uint16_t p=uint16_t(a>>(16*lane)),q=uint16_t(b>>(16*lane));expected|=uint64_t(uint16_t(uint16_t(uint32_t(uint16_t(p+q))*q)^q))<<(16*lane);}
  if(actual!=expected)return bad(why,"MMX add/multiply/xor",round);}
 return Pass;
}
Outcome sse(uint32_t seed,bool thorough,bool,std::string& why){
 for(unsigned round=0;round<(thorough?200000u:20000u);++round){float a[4],b[4],actual[4],expected[4];for(int i=0;i<4;++i){a[i]=float(rnd(seed)&2047);b[i]=float(rnd(seed)&2047);expected[i]=(std::max)(a[i]*b[i]+a[i],b[i]);}
  __m128 x=_mm_loadu_ps(a),y=_mm_loadu_ps(b);_mm_storeu_ps(actual,_mm_max_ps(_mm_add_ps(_mm_mul_ps(x,y),x),y));if(memcmp(actual,expected,sizeof(actual)))return bad(why,"SSE single-precision multiply/add/max",round);}
 return Pass;
}
Outcome sse2(uint32_t seed,bool thorough,bool,std::string& why){
 for(unsigned round=0;round<(thorough?200000u:20000u);++round){uint32_t in[4],add[4],mix[4],t[4],actual[4],expected[4];for(int i=0;i<4;++i){in[i]=rnd(seed);add[i]=rnd(seed);mix[i]=rnd(seed);t[i]=((in[i]+add[i])^mix[i])<<3;}for(int i=0;i<4;++i)expected[i]=t[3-i];
  __m128i v=_mm_loadu_si128(reinterpret_cast<const __m128i*>(in));v=_mm_add_epi32(v,_mm_loadu_si128(reinterpret_cast<const __m128i*>(add)));v=_mm_xor_si128(v,_mm_loadu_si128(reinterpret_cast<const __m128i*>(mix)));v=_mm_slli_epi32(v,3);v=_mm_shuffle_epi32(v,_MM_SHUFFLE(0,1,2,3));_mm_storeu_si128(reinterpret_cast<__m128i*>(actual),v);
  if(memcmp(actual,expected,sizeof(actual)))return bad(why,"SSE2 integer add/xor/shift/shuffle",round);}
 return Pass;
}
Outcome sse3(uint32_t seed,bool thorough,bool,std::string& why){
 for(unsigned round=0;round<(thorough?200000u:20000u);++round){float a[4],b[4],h[4],s[4];for(int i=0;i<4;++i){a[i]=float(rnd(seed)&65535);b[i]=float(rnd(seed)&65535);}
  const float eh[4]={a[0]+a[1],a[2]+a[3],b[0]+b[1],b[2]+b[3]},es[4]={a[0]-b[0],a[1]+b[1],a[2]-b[2],a[3]+b[3]};__m128 x=_mm_loadu_ps(a),y=_mm_loadu_ps(b);_mm_storeu_ps(h,_mm_hadd_ps(x,y));_mm_storeu_ps(s,_mm_addsub_ps(x,y));
  if(memcmp(h,eh,sizeof(h))||memcmp(s,es,sizeof(s)))return bad(why,"SSE3 horizontal add/add-subtract",round);}
 return Pass;
}
Outcome ssse3(uint32_t seed,bool thorough,bool,std::string& why){
 for(unsigned round=0;round<(thorough?200000u:20000u);++round){uint8_t src[16],ctl[16],shuffled[16],expected[16];uint32_t words[4],abs[4],eabs[4];
  for(int i=0;i<16;++i){src[i]=uint8_t(rnd(seed));ctl[i]=uint8_t(rnd(seed)&0x8f);}for(int i=0;i<16;++i)expected[i]=ctl[i]&0x80?0:src[ctl[i]&15];for(int i=0;i<4;++i){words[i]=rnd(seed);eabs[i]=int32_t(words[i])<0?0u-words[i]:words[i];}
  _mm_storeu_si128(reinterpret_cast<__m128i*>(shuffled),_mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(src)),_mm_loadu_si128(reinterpret_cast<const __m128i*>(ctl))));_mm_storeu_si128(reinterpret_cast<__m128i*>(abs),_mm_abs_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(words))));
  if(memcmp(shuffled,expected,16)||memcmp(abs,eabs,16))return bad(why,"SSSE3 byte shuffle/absolute value",round);}
 return Pass;
}
Outcome sse41(uint32_t seed,bool thorough,bool,std::string& why){
 for(unsigned round=0;round<(thorough?200000u:20000u);++round){uint32_t a[4],b[4],mul[4],mn[4],mx[4],emul[4],emn[4],emx[4];for(int i=0;i<4;++i){a[i]=rnd(seed);b[i]=rnd(seed);emul[i]=a[i]*b[i];emn[i]=uint32_t((std::min)(int32_t(a[i]),int32_t(b[i])));emx[i]=(std::max)(a[i],b[i]);}
  __m128i x=_mm_loadu_si128(reinterpret_cast<const __m128i*>(a)),y=_mm_loadu_si128(reinterpret_cast<const __m128i*>(b));_mm_storeu_si128(reinterpret_cast<__m128i*>(mul),_mm_mullo_epi32(x,y));_mm_storeu_si128(reinterpret_cast<__m128i*>(mn),_mm_min_epi32(x,y));_mm_storeu_si128(reinterpret_cast<__m128i*>(mx),_mm_max_epu32(x,y));
  if(memcmp(mul,emul,16)||memcmp(mn,emn,16)||memcmp(mx,emx,16))return bad(why,"SSE4.1 multiply/min/max",round);}
 return Pass;
}
Outcome sse42(uint32_t seed,bool thorough,bool,std::string& why){
 for(unsigned round=0;round<(thorough?20000u:2000u);++round){uint32_t hw=rnd(seed),sw=hw;for(int i=0;i<64;++i){uint32_t v=rnd(seed);hw=_mm_crc32_u32(hw,v);sw^=v;for(int bit=0;bit<32;++bit)sw=(sw>>1)^(0x82F63B78u&(0u-(sw&1)));}if(hw!=sw)return bad(why,"SSE4.2 CRC32C instruction versus software CRC32C",round);}
 return Pass;
}
Outcome sse4a(uint32_t seed,bool thorough,bool,std::string& why){
 for(unsigned round=0;round<(thorough?200000u:20000u);++round){uint64_t value=uint64_t(rnd(seed))<<32|rnd(seed),actual=0;_mm_storel_epi64(reinterpret_cast<__m128i*>(&actual),_mm_extracti_si64(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(&value)),13,7));if(actual!=((value>>7)&0x1fff))return bad(why,"SSE4A bit-field extract",round);}
 return Pass;
}
Outcome avx(uint32_t seed,bool thorough,bool,std::string& why){
 for(unsigned round=0;round<(thorough?200000u:20000u);++round){float a[8],b[8],actual[8],expected[8];for(int i=0;i<8;++i){a[i]=float(rnd(seed)&2047);b[i]=float(rnd(seed)&2047);expected[i]=a[i]*b[i]-b[i];}
  __m256 x=_mm256_loadu_ps(a),y=_mm256_loadu_ps(b);_mm256_storeu_ps(actual,_mm256_sub_ps(_mm256_mul_ps(x,y),y));_mm256_zeroupper();if(memcmp(actual,expected,sizeof(actual)))return bad(why,"AVX 256-bit multiply/subtract",round);}
 return Pass;
}
Outcome avx2(uint32_t seed,bool thorough,bool,std::string& why){
 for(unsigned round=0;round<(thorough?200000u:20000u);++round){uint32_t a[8],b[8],c[8],actual[8],expected[8];for(int i=0;i<8;++i){a[i]=rnd(seed);b[i]=rnd(seed);c[i]=rnd(seed)&63;expected[i]=c[i]>31?0:(a[i]*b[i])<<c[i];}
  __m256i v=_mm256_mullo_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(a)),_mm256_loadu_si256(reinterpret_cast<const __m256i*>(b)));_mm256_storeu_si256(reinterpret_cast<__m256i*>(actual),_mm256_sllv_epi32(v,_mm256_loadu_si256(reinterpret_cast<const __m256i*>(c))));_mm256_zeroupper();
  if(memcmp(actual,expected,sizeof(actual)))return bad(why,"AVX2 256-bit multiply/variable shift",round);}
 return Pass;
}
Outcome math(uint32_t seed,bool thorough,bool,std::string& why){
 for(unsigned round=0;round<(thorough?200000u:20000u);++round){uint64_t a=uint64_t(rnd(seed))<<32|rnd(seed),b=(uint64_t(rnd(seed))<<(rnd(seed)&31))|1;uint64_t q=a/b,r=a%b;
  int32_t sa=int32_t(rnd(seed)),sb=int32_t(rnd(seed)|1);if(sa==INT32_MIN)sa=0;int32_t sq=sa/sb,sr=sa%sb;
  if(q*b+r!=a||r>=b||int64_t(sq)*sb+sr!=sa||(sr!=0&&(sr<0)!=(sa<0))||std::abs(int64_t(sr))>=std::abs(int64_t(sb)))return bad(why,"Integer divide/modulo identity",round);}
 return Pass;
}
Outcome primes(uint32_t,bool thorough,bool,std::string& why){
 for(unsigned round=0;round<(thorough?20u:2u);++round){std::vector<uint8_t> composite(100001,0);volatile uint8_t* c=composite.data();unsigned count=0,last=0;for(unsigned i=2;i<=100000;++i){if(c[i])continue;++count;last=i;for(unsigned j=i*2;j<=100000;j+=i)c[j]=1;}
  if(count!=9592||last!=99991)return bad(why,"Prime sieve to 100000 (expected 9592 primes, last 99991)",round);}
 return Pass;
}
Outcome fpu(uint32_t seed,bool thorough,bool,std::string& why){
 for(unsigned round=0;round<(thorough?200000u:20000u);++round){volatile double x=double(rnd(seed)&0x3ffffff),y=double((rnd(seed)&0x3ffffff)|1);double product=x*y;
  if(product/y!=x||std::sqrt(x*x)!=x||std::fma(x,y,-product)!=0.0)return bad(why,"Double-precision multiply/divide/sqrt/fma exactness",round);}
 return Pass;
}
struct Kernel {const char* name;bool Features::*need;Outcome(*run)(uint32_t,bool,bool,std::string&);const char* feature;};
const Kernel cpuKernels[]={
 {"Cache Test",&Features::always,cache,""},{"Register Test",&Features::always,registers,""},{"MMX Test",&Features::mmx,mmx,"MMX"},{"SSE Test",&Features::sse,sse,"SSE"},
 {"SSE2 Test",&Features::sse2,sse2,"SSE2"},{"SSE3 Test",&Features::sse3,sse3,"SSE3"},{"SSSE3 Test",&Features::ssse3,ssse3,"SSSE3"},{"SSE4.1 Test",&Features::sse41,sse41,"SSE4.1"},
 {"SSE4.2 Test",&Features::sse42,sse42,"SSE4.2"},{"SSE4A Test",&Features::sse4a,sse4a,"SSE4A"},{"AVX Test",&Features::avx,avx,"AVX (with operating-system state support)"},{"AVX2 Test",&Features::avx2,avx2,"AVX2"},
 {"Math Register Test",&Features::always,math,""},{"Prime Number Generation Test",&Features::always,primes,""},{"Floating Point Unit Test",&Features::always,fpu,""}};
bool pin(const GROUP_AFFINITY& target){return !target.Mask||SetThreadGroupAffinity(GetCurrentThread(),&target,nullptr)!=FALSE;}
std::vector<Check> cpuProfile(Run& run,bool thorough,const Progress& progress){
 auto cores=processors();auto features=detect();std::vector<Check> checks;const std::string coverage=std::to_string(cores.size())+" logical processor"+(cores.size()==1?"":"s");unsigned index=0;
 for(auto& kernel:cpuKernels){run.raise();++index;if(progress)progress(L"CPU test "+std::to_wstring(index)+(thorough?L" of 16: ":L" of 15: ")+widen(kernel.name)+L" on "+widen(coverage));Watch watch;Check check{kernel.name,"Passed","",""};
  if(!(features.*kernel.need)){check.result="Not applicable";check.detail=std::string("This processor does not report ")+kernel.feature+" support, so there is nothing to test.";checks.push_back(check);continue;}
  std::vector<Outcome> outcomes(cores.size(),Skip);std::vector<std::string> why(cores.size());std::atomic<uint64_t> repeats{0};
  // Each test repeats on every core for a fixed time so coverage does not shrink on fast CPUs.
  ULONGLONG budget=thorough?8000:2000;
#ifdef WAYMARK_FACE_ENGINE_TEST
  if(testing::testMillis)budget=testing::testMillis;
#endif
  live.begin(wdiag_live::Kind::Cpu,cores.size(),budget);
  parallel(cores.size(),[&](size_t core){if(!pin(cores[core])){live.set(core,wdiag_live::NotLoaded);why[core]="Could not run on this logical processor.";return;}live.set(core,wdiag_live::Active);bool inject=false;
#ifdef WAYMARK_FACE_ENGINE_TEST
   inject=testing::cpuFault&&core==0&&kernel.run==registers;
#endif
   uint32_t seed=0x9E3779B9u^uint32_t(core*7919+1);Watch elapsed;do{outcomes[core]=kernel.run(rnd(seed),thorough,inject,why[core]);inject=false;++repeats;if(outcomes[core]==Pass)live.verified(core);}while(outcomes[core]==Pass&&elapsed.ms()<budget&&!run.poll());live.set(core,outcomes[core]==Fail?wdiag_live::Faulted:wdiag_live::Finished);});
  run.raise();check.elapsed=watch.ms();std::string failed,skipped;
  for(size_t core=0;core<cores.size();++core){if(outcomes[core]==Fail)failed+=(failed.empty()?"":"; ")+std::string("logical processor ")+std::to_string(core)+": "+why[core];else if(outcomes[core]==Skip)skipped+=(skipped.empty()?"":"; ")+std::string("logical processor ")+std::to_string(core)+": "+why[core];}
  if(!failed.empty()){check.result="Failed";check.error="CPU_MISMATCH";check.detail="Failed on "+failed;}
  else if(!skipped.empty()){check.result="Skipped";check.detail="Not run on "+skipped;}
  else check.detail="Passed on all "+coverage+" ("+std::to_string(repeats.load())+" verified runs, "+std::to_string(budget/1000)+" s per processor).";
  checks.push_back(check);}
 if(thorough){run.raise();unsigned seconds=180;
#ifdef WAYMARK_FACE_ENGINE_TEST
  if(testing::stressSeconds)seconds=testing::stressSeconds;
#endif
  if(progress)progress(L"CPU test 16 of 16: Stress Test on all "+widen(coverage)+L" for "+std::to_wstring(seconds)+L" s");Watch watch;live.begin(wdiag_live::Kind::Cpu,cores.size(),seconds*1000ull);std::atomic<uint64_t> passes{0};std::atomic<size_t> loaded{0};std::mutex lock;std::string failure,skippedKernels;
  parallel(cores.size(),[&](size_t core){
#ifdef WAYMARK_FACE_ENGINE_TEST
   if(testing::stressPinLimit>=0&&core>=size_t(testing::stressPinLimit)){live.set(core,wdiag_live::NotLoaded);return;}
#endif
   if(!pin(cores[core])){live.set(core,wdiag_live::NotLoaded);return;}++loaded;live.set(core,wdiag_live::Active);uint32_t seed=0x85EBCA6Bu^uint32_t(core*104729+1);ULONGLONG end=GetTickCount64()+seconds*1000ull;
   while(GetTickCount64()<end&&!run.poll()){for(auto& kernel:cpuKernels){if(!(features.*kernel.need))continue;std::string why;const auto outcome=kernel.run(rnd(seed),false,false,why);if(outcome==Fail){std::lock_guard<std::mutex> hold(lock);if(failure.empty())failure="logical processor "+std::to_string(core)+": "+kernel.name+": "+why;run.abort.store(3);live.set(core,wdiag_live::Faulted);return;}
     if(outcome==Pass)live.verified(core);else{std::lock_guard<std::mutex> hold(lock);if(skippedKernels.find(kernel.name)==std::string::npos)skippedKernels+=(skippedKernels.empty()?"":", ")+std::string(kernel.name);}}++passes;} /* a kernel that could not run is not counted as verified */live.set(core,wdiag_live::Finished);});
  if(run.abort.load()==1||run.abort.load()==2)run.raise();
  Check stress{"Stress Test","Passed","",""};stress.elapsed=watch.ms();
  if(!failure.empty()){stress.result="Failed";stress.error="CPU_STRESS_MISMATCH";stress.detail="Failed under load on "+failure;}
  else if(loaded<cores.size()){stress.result="Skipped";stress.detail="Only "+std::to_string(loaded.load())+" of "+coverage+" could be loaded, so this is not a full stress test. No wrong result on those that ran.";}
  else stress.detail="All applicable CPU tests repeated "+std::to_string(passes.load())+" times across "+coverage+" for "+std::to_string(seconds)+" s with every result verified."+(skippedKernels.empty()?std::string():" Not covered: "+skippedKernels+" could not run on this PC (blocked or unsupported), so their results are not part of this pass.");
  checks.push_back(stress);}
 return checks;
}

// ---- RAM: original RAM_Quick/RAM_Thorough pattern catalogue, one worker per block.
using Word=uintptr_t;constexpr unsigned bits=sizeof(Word)*8;
Word rep(uint32_t value){return Word(uint64_t(value)*0x0000000100000001ull);}
std::string hex(Word value){std::ostringstream out;out<<"0x"<<std::hex<<std::setw(sizeof(Word)*2)<<std::setfill('0')<<value;return out.str();}
struct Memory {Run& run;volatile Word* w;size_t n;bool inject;std::string why;size_t lane=0;
 // Every 64K words: report where this block is, then look for a stop. half 0 writes, 1 checks.
 std::atomic<bool>* halt=nullptr; // Burn-in ends its memory load with the timed part
 bool step(size_t i,unsigned half){if(run.poll()||(halt&&halt->load()))return true;live.moved(lane,half*1000+unsigned(uint64_t(i)*1000/n),0x10000*sizeof(Word));return false;}
 bool mismatch(size_t i,Word expected,Word found){why="offset "+hex(Word(i*sizeof(Word)))+": expected "+hex(expected)+", read "+hex(found)+" (bits "+hex(expected^found)+")";return false;}
 template<class P> bool pass(P pattern){for(size_t i=0;i<n;++i){if(!(i&0xFFFF)&&step(i,0))return false;w[i]=pattern(i);}if(inject){w[n/2]^=Word(1);inject=false;}
  for(size_t i=0;i<n;++i){if(!(i&0xFFFF)&&step(i,1))return false;Word e=pattern(i),f=w[i];if(f!=e)return mismatch(i,e,f);}return true;}
 bool test(unsigned which){
  auto mix=[](size_t i,uint64_t seed){uint64_t z=(uint64_t(i)+seed)*0x9E3779B97F4A7C15ull;z^=z>>31;return Word(z);};
  switch(which){
  case 0:return pass([&](size_t i){return mix(i,0x6A09E667);})&&pass([&](size_t i){return Word(~mix(i,0xBB67AE85));});
  case 1:return pass([](size_t){return Word(0);});
  case 2:return pass([](size_t){return Word(~Word(0));});
  case 3:return pass([](size_t){return rep(0x0F0F0F0Fu);})&&pass([](size_t){return rep(0xF0F0F0F0u);});
  case 4:return pass([](size_t i){return i&1?rep(0x55555555u):rep(0xAAAAAAAAu);})&&pass([](size_t i){return i&1?rep(0xAAAAAAAAu):rep(0x55555555u);});
  case 5:return pass([](size_t i){return Word(1)<<(i%bits);});
  case 6:return pass([](size_t i){return (Word(1)<<(bits-1))>>(i%bits);});
  case 7:return pass([](size_t i){return i&1?rep(0x33333333u):rep(0xCCCCCCCCu);})&&pass([](size_t i){return i&1?rep(0x66666666u):rep(0x99999999u);});
  case 8:return pass([&](size_t i){return Word(w+i);})&&pass([&](size_t i){return Word(~Word(w+i));});
  case 9:for(size_t offset=0;offset<20;++offset)if(!pass([&](size_t i){return i%20==offset?rep(0x5AA5C33Cu):Word(~rep(0x5AA5C33Cu));}))return false;return true;
  default:for(Word p:{Word(0),Word(~Word(0))}){for(size_t i=0;i<n;++i){if(!(i&0xFFFF)&&step(i,0))return false;w[i]=p;}
    for(size_t i=0;i<n;++i){if(!(i&0xFFFF)&&step(i,1))return false;Word f=w[i];if(f!=p)return mismatch(i,p,f);w[i]=~p;}
    for(size_t i=n;i--;){if(!(i&0xFFFF)&&step(n-1-i,1))return false;Word f=w[i];if(f!=Word(~p))return mismatch(i,Word(~p),f);w[i]=p;}}return true;}
 }
};
const char* const memoryTests[]={"Advanced Pattern Test","Bit Low Test","Bit High Test","Nibble Move Test","Checkerboard Test","Walking Ones Left Test","Walking Ones Right Test","Auxiliary Pattern Test","Address Test","Modulo-20 Test","Moving Inversion Test"};
std::vector<Check> memoryProfile(Run& run,bool thorough,const Progress& progress){
 MEMORYSTATUSEX status{sizeof(status)};if(!GlobalMemoryStatusEx(&status))throw std::runtime_error("Available memory could not be read.");
 uint64_t total=thorough?status.ullAvailPhys/2:std::min<uint64_t>(256ull<<20,status.ullAvailPhys/8);
#ifdef WAYMARK_FACE_ENGINE_TEST
 if(testing::memoryBytes)total=testing::memoryBytes;else
#endif
 if(status.ullAvailPhys<128ull<<20)throw std::runtime_error("Insufficient available memory for a bounded diagnostic allocation.");
 if constexpr(sizeof(void*)==4)total=std::min<uint64_t>(total,1ull<<30);  // 32-bit address space.
 size_t threads=std::max<size_t>(1,std::min<size_t>({processors().size(),64,size_t(total/(4ull<<20))}));size_t block=size_t(total/threads)&~size_t(0xFFFF);
 // Declared before the blocks so the working set is restored only after locked pages are freed.
 struct Restore {SIZE_T mn=0,mx=0;bool on=false;~Restore(){if(on)SetProcessWorkingSetSize(GetCurrentProcess(),mn,mx);}} restore;
 struct Blocks {std::vector<void*> p;~Blocks(){for(auto b:p)if(b)VirtualFree(b,0,MEM_RELEASE);}} blocks;
 for(size_t i=0;i<threads;++i){void* b=VirtualAlloc(nullptr,block,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);if(!b)throw std::runtime_error("The diagnostic memory allocation failed.");blocks.p.push_back(b);}
 // Locking keeps tested pages resident; without it Windows may page them and the test covers the page file too.
 restore.on=GetProcessWorkingSetSize(GetCurrentProcess(),&restore.mn,&restore.mx)&&SetProcessWorkingSetSize(GetCurrentProcess(),restore.mn+threads*block,restore.mx+threads*block);bool locked=restore.on;
 for(auto b:blocks.p)locked=locked&&VirtualLock(b,block);
 const uint64_t tested=uint64_t(threads)*block;std::ostringstream scope;scope<<(tested>>20)<<" MB in "<<threads<<" parallel block"<<(threads==1?"":"s")<<" ("<<(status.ullAvailPhys?tested*100/status.ullAvailPhys:0)<<"% of available physical memory at start; "<<(locked?"pages locked in RAM":"pages not locked, Windows may page them")<<"). Memory in use by Windows and other programs is not tested.";
 std::vector<Check> checks;
 for(unsigned which=0;which<11;++which){run.raise();if(progress)progress(L"Memory test "+std::to_wstring(which+1)+L" of 11: "+widen(memoryTests[which])+L" ("+std::to_wstring(tested>>20)+L" MB)");Watch watch;std::vector<std::string> why(threads);live.begin(wdiag_live::Kind::Memory,threads);
  parallel(threads,[&](size_t i){live.set(i,wdiag_live::Active);bool inject=false;
#ifdef WAYMARK_FACE_ENGINE_TEST
   inject=testing::memoryFault&&which==0&&i==0;
#endif
   Memory memory{run,static_cast<volatile Word*>(blocks.p[i]),block/sizeof(Word),inject,"",i};if(!memory.test(which))why[i]=memory.why;live.set(i,why[i].empty()?wdiag_live::Finished:wdiag_live::Faulted);});
  run.raise();Check check{memoryTests[which],"Passed","",""};check.elapsed=watch.ms();std::string failed;size_t count=0;
  for(size_t i=0;i<threads;++i)if(!why[i].empty()){++count;if(failed.empty())failed="block "+std::to_string(i)+" "+why[i];}
  if(count){check.result="Failed";check.error="MEMORY_PATTERN_MISMATCH";check.detail="Mismatch in "+std::to_string(count)+" of "+std::to_string(threads)+" blocks; first: "+failed+". Tested "+scope.str();}else check.detail="Verified "+scope.str();
  checks.push_back(check);}
 {burnin::MemoryHistory history;
#ifdef WAYMARK_FACE_ENGINE_TEST
  if(testing::memoryHistory)history=*testing::memoryHistory;else
#endif
  history=burnin::memoryHistory();
  const auto said=burnin::judgeMemoryHistory(history);checks.push_back(Check{"Windows Memory Diagnostic",said.result,said.detail,said.error});}
 return checks;
}
// ---- Burn-in: idle, a constant load with known answers, cool-down. Stability adds memory under the same load.
std::filesystem::path burnFolder(){
#ifdef WAYMARK_FACE_ENGINE_TEST
 if(!testing::outputRoot.empty())return std::filesystem::path(testing::outputRoot)/L"Burn-in";
#endif
 return burnin::folder();
}
std::string number(double value,int places){char text[48];sprintf_s(text,"%.*f",places,value);return text;}
std::vector<Check> burnProfile(Run& run,unsigned minutes,bool thermal,const Progress& progress){
 const auto cores=processors();const bool avx=detect().avx;
 ULONGLONG idle=thermal?60000:0,cool=thermal?120000:0,load=minutes*60000ull-idle-cool,interval=1000;
#ifdef WAYMARK_FACE_ENGINE_TEST
 if(testing::burnMillis){load=testing::burnMillis;idle=idle?50:0;cool=cool?50:0;interval=50;}
#endif
 burnin::Answer reference{},again{};burnin::loadSse2(reference);burnin::loadSse2(again);
 const bool referenceOk=burnin::same(reference,again);
 std::error_code ignored;const auto folder=burnFolder();if(!folder.empty())std::filesystem::create_directories(folder,ignored);
 burnin::Record record(folder.empty()?L"":(folder/L"running.txt").wstring());burnin::Meter meter;
 burnin::Mark mark;mark.started=mark.updated=burnin::wallClock();mark.total=minutes;bool recorded=record.write(mark);

 // Memory is taken before the timed part starts, and freed on every way out.
 struct Block {void* p=nullptr;size_t bytes=0;~Block(){if(p)VirtualFree(p,0,MEM_RELEASE);}} block;
 if(!thermal){
  MEMORYSTATUSEX status{sizeof(status)};uint64_t want=0;
  if(GlobalMemoryStatusEx(&status))want=(std::min<uint64_t>)(status.ullAvailPhys/4,sizeof(void*)==4?512ull<<20:8ull<<30);
#ifdef WAYMARK_FACE_ENGINE_TEST
  if(testing::memoryBytes)want=testing::memoryBytes;
#endif
  block.bytes=size_t(want)&~size_t(0xFFFF);
  if(block.bytes)block.p=VirtualAlloc(nullptr,block.bytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
 }

 // Temperatures: the processor through PawnIO when it is there, graphics and drives without a driver.
 temps::Processor processor;bool heat=false;int gpu=-1,disk=-1;
 std::vector<int> coreHeat;temps::PackagePower packagePower;
#ifdef WAYMARK_FACE_ENGINE_TEST
 if(!testing::realSensors)processor.why=L"no sensors in this test";else
#endif
 heat=processor.start();
 Watch whole;live.temperatures(-1,-1,-1);live.begin(wdiag_live::Kind::Cpu,cores.size(),idle+load+cool);
 std::vector<burnin::Sample> samples;std::mutex lock;std::string failure;
 std::atomic<uint64_t> checked{0},memoryPasses{0};std::atomic<size_t> loaded{0};std::atomic<bool> halt{false};
 ULONGLONG lastSample=GetTickCount64(),lastMark=0;bool slept=false;
 const auto watchFor=[&](ULONGLONG until,bool underLoad){
  while(whole.ms()<until&&!run.poll()&&!halt){
   Sleep(DWORD((std::min)(interval,until-whole.ms()+1)));
   const ULONGLONG tick=GetTickCount64();slept|=tick-lastSample>15000;lastSample=tick;
   auto sample=meter.read(double(whole.ms())/1000,underLoad);
   const unsigned count=unsigned(samples.size());
#ifdef WAYMARK_FACE_ENGINE_TEST
   if(testing::realSensors)
#endif
   {if(heat){
     GROUP_AFFINITY previous{};
     // Take package temperature and consecutive energy readings on the same package.
     const bool pinned=thermal&&cores.front().Mask&&SetThreadGroupAffinity(GetCurrentThread(),&cores.front(),&previous);
     int c=-1;bool hot=false;if(processor.read(c,hot)){sample.cpu=c;sample.hot=hot;}
     if(pinned){
      sample.packageWatts=packagePower.read(processor,sample.second);
      SetThreadGroupAffinity(GetCurrentThread(),&previous,nullptr);
     }
     if(count%2==0){processor.cores(coreHeat,cores,wdiag_live::MaxLanes);live.coreTemperatures(coreHeat);}}
    if(count%5==0)gpu=temps::graphics();if(count%15==0)disk=temps::drives();}
#ifdef WAYMARK_FACE_ENGINE_TEST
   if(testing::gpuCelsius>0)gpu=testing::gpuCelsius;
   if(testing::fakeWatts>0)sample.packageWatts=testing::fakeWatts;
   if(testing::cpuCelsius>0){sample.cpu=testing::cpuCelsius+(underLoad?20:0);sample.hot=underLoad&&testing::cpuHot;}
#endif
   sample.gpu=gpu;sample.drive=disk;
   live.temperatures(sample.cpu,sample.gpu,sample.drive);
   samples.push_back(sample);live.mhz=unsigned(sample.mhz);
   if(tick-lastMark>=2000){lastMark=tick;mark.updated=burnin::wallClock();mark.minutes=unsigned(whole.ms()/60000);mark.mhz=unsigned(sample.mhz);recorded=record.write(mark)&&recorded;}
  }};

 if(idle){live.phase=L"Idle for a minute before the load";if(progress)progress(L"Burn-in: idle before the load");watchFor(idle,false);run.raise();}
 live.phase=nullptr;
 if(progress)progress(thermal?L"Burn-in: constant load on every processor":L"Burn-in: processor and memory under constant load");
 std::vector<std::thread> workers;
 const auto join=[&]{halt=true;for(auto& t:workers)if(t.joinable())t.join();workers.clear();};
 ULONGLONG loadBegan=whole.ms();
 try{
  for(size_t core=0;core<cores.size();++core)workers.emplace_back([&,core]{
#ifdef WAYMARK_FACE_ENGINE_TEST
   if(testing::stressPinLimit>=0&&core>=size_t(testing::stressPinLimit)){live.set(core,wdiag_live::NotLoaded);return;}
#endif
   if(!pin(cores[core])){live.set(core,wdiag_live::NotLoaded);return;}
   SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL); // the screen and Stop stay responsive
   ++loaded;live.set(core,wdiag_live::Active);burnin::Answer out{};
   while(!halt&&!run.poll()){
    if(avx)burnin::loadAvx(out);else burnin::loadSse2(out);
#ifdef WAYMARK_FACE_ENGINE_TEST
    if(testing::burnFault&&core==0)out[0]+=1;
#endif
    if(!burnin::same(out,reference)){
     std::lock_guard<std::mutex> hold(lock);if(failure.empty())failure="a wrong result on logical processor "+std::to_string(core);
     live.set(core,wdiag_live::Faulted);halt=true;return;}
    ++checked;live.verified(core);}
   live.set(core,wdiag_live::Finished);});
  if(block.p)workers.emplace_back([&]{
   Memory memory{run,static_cast<volatile Word*>(block.p),block.bytes/sizeof(Word),false,"",wdiag_live::MaxLanes};memory.halt=&halt;
   SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
   for(unsigned which=0;!halt&&!run.poll();which=(which+1)%11){
    if(memory.test(which)){++memoryPasses;continue;}
    if(memory.why.empty())return; // stopped
    std::lock_guard<std::mutex> hold(lock);if(failure.empty())failure="a memory mismatch at "+memory.why;
    halt=true;}});
  loadBegan=whole.ms();watchFor(loadBegan+load,true);
 }catch(...){join();throw;}
 const double loadSeconds=double((std::max<ULONGLONG>)(1,whole.ms()-loadBegan))/1000;
 join();run.raise();

 halt=false;
 if(cool&&failure.empty()){live.phase=L"Cooling down";if(progress)progress(L"Burn-in: cool-down");watchFor(whole.ms()+cool,false);run.raise();}
 auto summary=burnin::summarize(samples);summary.when=burnin::wallClock();summary.rate=double(checked.load())/loadSeconds;
 for(const auto& x:samples)run.timeline.push_back({float(x.second),float(x.cpu),float(x.mhz),float(x.packageWatts),x.hot||(x.limit>0&&x.limit<99.5),x.loaded});

 const std::string coverage=std::to_string(cores.size())+" logical processor"+(cores.size()==1?"":"s");
 Check verified{"Verified Load","Passed","",""};verified.elapsed=whole.ms();
 if(!failure.empty()){verified.result="Failed";verified.error="BURNIN_MISMATCH";verified.detail="Burn-in stopped on "+failure+".";}
 else if(!referenceOk){verified.result="Failed";verified.error="BURNIN_MISMATCH";verified.detail="The reference calculation did not repeat the same answer.";}
 else if(loaded<cores.size()){verified.result="Skipped";verified.detail="Only "+std::to_string(loaded.load())+" of "+coverage+" could be loaded.";}
 else if(slept){verified.result="Skipped";verified.detail="The PC slept or stalled during the run, so the load was not continuous.";}
 else if(!thermal&&!block.p){verified.result="Skipped";verified.detail="The processor load passed, but memory could not be taken for the test.";}
 else if(!thermal&&!memoryPasses.load()){verified.result="Skipped";verified.detail="The processor load passed, but no memory pattern finished during the run, so memory was not tested.";} /* allocated is not tested */
 else{
  verified.detail=std::to_string(checked.load())+" results verified on "+coverage+" in "+number(loadSeconds/60,1)+" min under load"+(avx?" (AVX)":" (SSE2)")+".";
  if(!thermal)verified.detail+=" "+std::to_string(block.bytes>>20)+" MB of memory tested at the same time (pages not locked, Windows may page them), "+std::to_string(memoryPasses.load())+" patterns completed.";}
 if(!recorded)verified.detail+=" The crash record could not be written.";

 const auto found=burnin::events(mark.started);
 Check hardware{"Hardware Error Events","Passed","Windows logged no hardware (WHEA) error during the run.",""};
 if(!found.read){hardware.result="Skipped";hardware.detail="The Windows System log could not be read.";}
 else if(found.errors){hardware.result="Failed";hardware.error="WHEA_ERROR";hardware.detail="Windows logged "+std::to_string(found.errors)+" hardware (WHEA) error(s) during the run.";}
 else if(found.warnings){hardware.result="Warning";hardware.detail="Windows logged "+std::to_string(found.warnings)+" corrected hardware (WHEA) error(s) during the run.";}

 Check speed{"Windows Performance Limit","Passed","",""};
 const bool limitRead=std::any_of(samples.begin(),samples.end(),[](auto& s){return s.loaded&&s.limit>0;});
 if(!limitRead){speed.result="Skipped";speed.detail="Windows did not report the processor's speed limit.";}
 else{
  if(summary.mhz>0)speed.detail="Steady clock "+number(summary.mhz/1000,2)+" GHz"+(summary.firstMhz>0?", highest in the first 10 s "+number(summary.firstMhz/1000,2)+" GHz":"")+". ";
  if(summary.heldShare>=1){speed.result="Warning";speed.detail+="Windows reported a lowered speed limit for "+number(summary.heldShare,0)+"% of the load. It does not give the cause.";}
  else speed.detail+="Windows reported a lowered speed limit in "+number(summary.heldShare,1)+"% of measured load samples. Throttling inside the processor does not always show here.";
  if(!summary.ac)speed.detail+=" On battery for some or all of the load.";}

 if(limitRead)speed.detail+="\r\nWarning rule: lowered Windows speed limit in at least 1% of measured load samples.";
 std::vector<Check> checks{verified,hardware,speed};
 std::string why;for(wchar_t c:processor.why)why+=char(c<128?c:'?');
 if(const auto note=temps::note();!note.empty()){why.clear();for(wchar_t c:note)why+=char(c<128?c:'?');}
 const auto judged=burnin::judgeHeat(summary,processor.limit,why);
 Check temperature{"Temperature",judged.result,judged.detail,""};
 if(thermal){
  if(run.roomC&&burnin::validRoom(*run.roomC))summary.roomC=run.roomC;
  if(summary.roomC){std::ostringstream room;room<<"\r\nRoom temperature: "<<(std::abs(*summary.roomC)<1000?std::fixed:std::scientific)<<std::setprecision(1)<<*summary.roomC<<" C.";temperature.detail+=room.str();}
  if(summary.packageWatts>0)temperature.detail+="\r\nSteady package power: "+number(summary.packageWatts,1)+" W.";
  if(const auto value=burnin::resistance(summary))temperature.detail+="\r\nThermal resistance: "+number(*value,2)+" \xC2\xB0" "C/W.";
  if(verified.result=="Passed"&&summary.valid&&!folder.empty()){
   const auto first=folder/L"first.txt",latest=folder/L"latest.txt";
   burnin::Summary before,previous;const bool hadBefore=burnin::readRun(first,before),hadPrevious=burnin::readRun(latest,previous);
   if(hadBefore)temperature.detail+=" "+burnin::compare(before,summary);
   if(hadPrevious&&previous.when!=before.when)temperature.detail+=" "+burnin::compare(previous,summary,"Previous");
   const auto archive=[&](const burnin::Summary& saved){
    const auto path=burnin::archivePath(folder,saved.when);burnin::Summary existing;
    return burnin::readRun(path,existing)||burnin::saveText(path.wstring(),burnin::encode(saved));
   };
   const bool saved=archive(summary);
   if(saved&&!hadBefore&&burnin::saveText(first.wstring(),burnin::encode(summary)))
    temperature.detail+=" Saved as the Before run for the next Thermal check on this PC.";
   // Preserve older versions' last run before replacing their only copy.
   if(saved&&(!hadPrevious||archive(previous)))burnin::saveText(latest.wstring(),burnin::encode(summary));
   if(!saved)temperature.detail+=" The run could not be added to saved Thermal checks.";
  }
  if(summary.cpuPeak>0){
   temperature.detail+="\r\nCPU at thermal limit: "+number(summary.hotShare,1)+"% of measured load samples (warning at 1% or higher).";
   if(processor.limit>0)temperature.detail+="\r\nCPU temperature headroom: "+number(processor.limit-summary.cpuPeak,0)+" C (warning within 5 C of the CPU limit).";
  }
  temperature.detail+=summary.drivePeak>0?"\r\nDrive temperature: warning at 70 C or higher.":"\r\nDrive temperature: unavailable.";
  if(summary.gpuPeak<=0)temperature.detail+="\r\nGraphics temperature: unavailable.";
  checks.push_back(temperature);}
 else if(summary.cpuPeak>0||summary.gpuPeak>0||summary.drivePeak>0)checks.push_back(temperature); // Stability: only when something was read
 return checks;
}
// ---- Storage: original HDD_Quick/HDD_Thorough catalogue. Disk contents are only read
// (WriteFile is never called); drive self-tests run inside the drive and keep user data.
uint64_t le(const BYTE* p,int n){uint64_t v=0;for(int i=n;i--;)v=v<<8|p[i];return v;}
std::string gib(uint64_t bytes){std::ostringstream out;if(bytes>=999950000000ull)out<<std::fixed<<std::setprecision(1)<<double(bytes)/1e12<<" TB";else out<<std::fixed<<std::setprecision(1)<<double(bytes)/1e9<<" GB";return out.str();}
struct Physical final:Drive {
 HANDLE data=INVALID_HANDLE_VALUE,control=INVALID_HANDLE_VALUE;
 ~Physical()override{if(data!=INVALID_HANDLE_VALUE)CloseHandle(data);if(control!=INVALID_HANDLE_VALUE)CloseHandle(control);}
 DWORD read(uint64_t offset,void* out,uint32_t n)override{OVERLAPPED at{};at.Offset=DWORD(offset);at.OffsetHigh=DWORD(offset>>32);DWORD got=0;if(!ReadFile(data,out,n,&got,&at))return GetLastError();return got==n?ERROR_SUCCESS:ERROR_HANDLE_EOF;}
 DWORD ata(DWORD code,BYTE feature,BYTE number,BYTE count,void* out,DWORD size){
  if(control==INVALID_HANDLE_VALUE)return ERROR_ACCESS_DENIED;SENDCMDINPARAMS in{};in.cBufferSize=size;auto& r=in.irDriveRegs;r.bFeaturesReg=feature;r.bSectorCountReg=count;r.bSectorNumberReg=number;r.bCylLowReg=SMART_CYL_LOW;r.bCylHighReg=SMART_CYL_HI;r.bDriveHeadReg=0xA0;r.bCommandReg=SMART_CMD;
  std::vector<BYTE> reply(sizeof(SENDCMDOUTPARAMS)+(std::max<DWORD>)(size,sizeof(IDEREGS)));DWORD got=0;
  if(!DeviceIoControl(control,code,&in,sizeof(in)-1,reply.data(),DWORD(reply.size()),&got,nullptr)){DWORD e=GetLastError();return e?e:ERROR_GEN_FAILURE;}
  auto o=reinterpret_cast<SENDCMDOUTPARAMS*>(reply.data());if(o->DriverStatus.bDriverError)return ERROR_IO_DEVICE;if(size&&got<offsetof(SENDCMDOUTPARAMS,bBuffer)+size)return ERROR_HANDLE_EOF;if(out)memcpy(out,o->bBuffer,size?size:sizeof(IDEREGS));return ERROR_SUCCESS;}
 bool smart(BYTE feature,BYTE address,BYTE pages,void* out)override{return !ata(SMART_RCV_DRIVE_DATA,feature,feature==SMART_READ_LOG?address:1,pages,out,DWORD(pages)*512);}
 int smartStatus()override{return drive_health::ataStatus(control);}
 bool nvmeLog(BYTE id,void* out,DWORD n)override{return drive_health::nvmeLog(control,id,out,n);}
 DWORD selfTest(int code)override{
  if(kind==Ata)return ata(SMART_SEND_DRIVE_COMMAND,EXECUTE_OFFLINE_DIAGS,BYTE(code),0,nullptr,0);
  if(control==INVALID_HANDLE_VALUE)return ERROR_ACCESS_DENIED;
  // NVMe Device Self-test (admin opcode 14h) for all namespaces; 0Fh aborts.
  std::vector<BYTE> b(FIELD_OFFSET(STORAGE_PROTOCOL_COMMAND,Command)+STORAGE_PROTOCOL_COMMAND_LENGTH_NVME);auto c=reinterpret_cast<STORAGE_PROTOCOL_COMMAND*>(b.data());
  c->Version=STORAGE_PROTOCOL_STRUCTURE_VERSION;c->Length=sizeof(STORAGE_PROTOCOL_COMMAND);c->ProtocolType=ProtocolTypeNvme;c->Flags=STORAGE_PROTOCOL_COMMAND_FLAG_ADAPTER_REQUEST;c->CommandLength=STORAGE_PROTOCOL_COMMAND_LENGTH_NVME;c->TimeOutValue=30;c->CommandSpecific=STORAGE_PROTOCOL_SPECIFIC_NVME_ADMIN_COMMAND;
  auto cmd=reinterpret_cast<DWORD*>(c->Command);cmd[0]=0x14;cmd[1]=0xFFFFFFFF;cmd[10]=code==127?0xF:DWORD(code);DWORD got=0;
  if(DeviceIoControl(control,IOCTL_STORAGE_PROTOCOL_COMMAND,b.data(),DWORD(b.size()),b.data(),DWORD(b.size()),&got,nullptr))return c->ReturnStatus==STORAGE_PROTOCOL_STATUS_SUCCESS?ERROR_SUCCESS:ERROR_IO_DEVICE;
  DWORD e=GetLastError();return e?e:ERROR_NOT_SUPPORTED;}
};
// RAID and USB bridges may still pass health commands through.
void detectProtocol(Drive& drive){
 if(drive.kind!=Drive::Other)return;
 BYTE probe[512];
 if(drive.nvmeLog(2,probe,sizeof(probe)))drive.kind=Drive::Nvme;
 else if(drive.smart(READ_ATTRIBUTES,0,1,probe))drive.kind=Drive::Ata;
}
std::vector<std::shared_ptr<Drive>> drives(bool openForDiagnostics=true){
#ifdef WAYMARK_FACE_ENGINE_TEST
 if(!testing::drives.empty()){
  for(const auto& drive:testing::drives)detectProtocol(*drive);
  return testing::drives;
 }
#endif
 std::vector<std::shared_ptr<Drive>> out;const DWORD share=FILE_SHARE_READ|FILE_SHARE_WRITE;
 for(unsigned number=0;number<128;++number){auto path=L"\\\\.\\PhysicalDrive"+std::to_wstring(number);
  HANDLE meta=CreateFileW(path.c_str(),0,share,nullptr,OPEN_EXISTING,0,nullptr);if(meta==INVALID_HANDLE_VALUE)continue;
  auto d=std::make_shared<Physical>();std::vector<BYTE> b(4096);DWORD got=0;std::string model,bus="bus";bool knownSeek=false;
  if(DeviceIoControl(meta,IOCTL_DISK_GET_DRIVE_GEOMETRY_EX,nullptr,0,b.data(),DWORD(b.size()),&got,nullptr)&&got>=sizeof(DISK_GEOMETRY)+sizeof(LARGE_INTEGER)){auto g=reinterpret_cast<DISK_GEOMETRY_EX*>(b.data());d->bytes=uint64_t(g->DiskSize.QuadPart);d->sector=g->Geometry.BytesPerSector;}
  STORAGE_PROPERTY_QUERY q{};q.PropertyId=StorageDeviceProperty;q.QueryType=PropertyStandardQuery;STORAGE_BUS_TYPE type=BusTypeUnknown;
  if(DeviceIoControl(meta,IOCTL_STORAGE_QUERY_PROPERTY,&q,sizeof(q),b.data(),DWORD(b.size()),&got,nullptr)&&got>=sizeof(STORAGE_DEVICE_DESCRIPTOR)){auto s=reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(b.data());type=s->BusType;
   for(DWORD off:{s->VendorIdOffset,s->ProductIdOffset}){std::string part;for(DWORD i=off;off&&i<got&&b[i];++i)if(b[i]>=32&&b[i]<127)part+=char(b[i]);while(!part.empty()&&part.back()==' ')part.pop_back();while(!part.empty()&&part.front()==' ')part.erase(0,1);if(!part.empty())model+=(model.empty()?"":" ")+part;}}
  q.PropertyId=StorageDeviceSeekPenaltyProperty;DEVICE_SEEK_PENALTY_DESCRIPTOR seek{};knownSeek=DeviceIoControl(meta,IOCTL_STORAGE_QUERY_PROPERTY,&q,sizeof(q),&seek,sizeof(seek),&got,nullptr)&&got>=sizeof(seek);CloseHandle(meta);
  if(!d->bytes||d->sector<512||d->sector%512)continue;  // Card readers without media report no capacity.
  d->bytes-=d->bytes%d->sector;d->ssd=knownSeek&&!seek.IncursSeekPenalty;
  switch(type){case BusTypeNvme:bus="NVMe";d->kind=Drive::Nvme;break;case BusTypeSata:bus="SATA";d->kind=Drive::Ata;break;case BusTypeAta:bus="ATA";d->kind=Drive::Ata;break;case BusTypeUsb:bus="USB";break;case BusTypeRAID:bus="RAID";break;case BusTypeScsi:bus="SCSI";break;case BusTypeSas:bus="SAS";break;case BusTypeSd:bus="SD";break;case BusTypeMmc:bus="MMC";break;default:bus="bus "+std::to_string(unsigned(type));}
  if(openForDiagnostics){
   d->data=CreateFileW(path.c_str(),GENERIC_READ,share,nullptr,OPEN_EXISTING,FILE_FLAG_NO_BUFFERING,nullptr);if(d->data==INVALID_HANDLE_VALUE)d->access=GetLastError();
  }
  if(openForDiagnostics||d->kind==Drive::Other){
   // Windows requires write access on the handle for SMART and NVMe commands; it is never used to write data.
   d->control=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,share,nullptr,OPEN_EXISTING,0,nullptr);
   detectProtocol(*d);
   if(!openForDiagnostics&&d->control!=INVALID_HANDLE_VALUE){CloseHandle(d->control);d->control=INVALID_HANDLE_VALUE;}
  }
  d->name="Disk "+std::to_string(number)+" ("+(model.empty()?std::string("unidentified"):model)+", "+bus+(d->ssd?" SSD":knownSeek?" HDD":"")+", "+gib(d->bytes)+")";out.push_back(d);}
 return out;
}
enum class R {NotApplicable,Passed,Warning,Failed,Skipped};
struct Verdict {R r=R::Skipped;std::string text;bool abortFailed=false;};
struct Coverage {
 R worst=R::NotApplicable;
 bool skipped=false;
 void add(R value){if(value==R::Skipped)skipped=true;else worst=(std::max)(worst,value);}
 R result()const{return skipped&&worst<R::Warning?R::Skipped:worst;}
};
const char* label(R r){switch(r){case R::NotApplicable:return "Not applicable";case R::Passed:return "Passed";case R::Warning:return "Warning";case R::Failed:return "Failed";default:return "Skipped";}}
Verdict denied(const Drive& d){return {R::Skipped,"Windows refused raw disk access (error "+std::to_string(d.access)+"); run WDIAG as administrator."};}
struct Buffer {void* p;explicit Buffer(size_t n):p(VirtualAlloc(nullptr,n,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE)){if(!p)throw std::runtime_error("Cannot allocate the disk read buffer.");}~Buffer(){VirtualFree(p,0,MEM_RELEASE);}Buffer(const Buffer&)=delete;Buffer& operator=(const Buffer&)=delete;};
// Reads blocks; a failed block is re-read sector by sector (one retry each) to isolate unreadable LBAs.
struct Scan {
 Drive& d;Run& run;Buffer buffer{4u<<20};uint64_t done=0,errors=0;std::vector<uint64_t> bad;DWORD error=0;Watch watch;
 bool stop(){return errors>=1000||error==ERROR_DEVICE_NOT_CONNECTED||error==ERROR_NO_SUCH_DEVICE||run.poll();}
 void block(uint64_t offset,uint32_t n){
  if(!d.read(offset,buffer.p,n)){done+=n;live.scanned(d.lane,offset,d.bytes,n,false);return;}
  for(uint64_t at=offset;at<offset+n&&!stop();at+=d.sector){DWORD e=d.read(at,buffer.p,d.sector);if(e)e=d.read(at,buffer.p,d.sector);if(!e){done+=d.sector;live.scanned(d.lane,at,d.bytes,d.sector,false);continue;}live.scanned(d.lane,at,d.bytes,0,true);++errors;error=e;if(bad.size()<8)bad.push_back(at/d.sector);}}
 Verdict verdict(const std::string& what){
  if(run.poll())return {R::Skipped,"Stopped before the scan finished."};if(!errors)return {R::Passed,what+"; no unreadable sectors."};
 /* a drive that went away or refused access mid-scan is an incomplete scan, not a set of bad sectors */
 if(error==ERROR_DEVICE_NOT_CONNECTED||error==ERROR_NO_SUCH_DEVICE||error==ERROR_NOT_READY||error==ERROR_ACCESS_DENIED)return {R::Skipped,"The drive stopped answering during the scan (Windows error "+std::to_string(error)+": disconnected, asleep or access refused), so the scan is incomplete. This is not a sector failure; reconnect the drive and run it again."};
 std::string lbas;for(auto lba:bad)lbas+=(lbas.empty()?"":", ")+std::to_string(lba);
  return {R::Failed,std::to_string(errors)+" unreadable sector"+(errors==1?"":"s")+" (Windows error "+std::to_string(error)+"); first LBA"+(bad.size()==1?"":"s")+": "+lbas+(errors>=1000||error==ERROR_DEVICE_NOT_CONNECTED||error==ERROR_NO_SUCH_DEVICE?". The scan stopped early. ":". ")+what+"."};}
 std::string seconds(){std::ostringstream o;o<<std::fixed<<std::setprecision(1)<<watch.ms()/1000.0<<" s";return o.str();}
};
bool pause(Run& run){ULONGLONG ms=5000;
#ifdef WAYMARK_FACE_ENGINE_TEST
 if(testing::pollMillis)ms=testing::pollMillis;
#endif
 for(ULONGLONG waited=0;waited<ms;waited+=50){if(run.poll())return false;Sleep(50);}return !run.poll();}
Verdict wear(unsigned used,const std::string& extra){return {used>=100?R::Failed:used>=90?R::Warning:R::Passed,std::to_string(used)+"% of the drive's rated write endurance used"+(used>=100?" (rated endurance exhausted)":"")+"."+extra};}
Verdict smartStatus(Drive& d,Run&,bool){
 if(d.kind!=Drive::Ata)return {R::NotApplicable,"Not an ATA/SATA drive; NVMe health is checked by the NVMe Status Test."};if(d.access)return denied(d);
 int s=d.smartStatus();if(s<0)return {R::Skipped,"The drive did not answer the SMART status command."};
 return s?Verdict{R::Passed,"The drive reports SMART status OK."}:Verdict{R::Failed,"The drive reports a SMART threshold exceeded: it predicts its own failure. Back up its data."};
}
Verdict smartThresholds(Drive& d,Run&,bool){
 if(d.kind!=Drive::Ata)return {R::NotApplicable,"Not an ATA/SATA drive; NVMe health is checked by the NVMe Status Test."};if(d.access)return denied(d);
 BYTE a[512],t[512];if(!d.smart(READ_ATTRIBUTES,0,1,a)||!d.smart(READ_THRESHOLDS,0,1,t))return {R::Skipped,"The drive did not return SMART attributes and thresholds."};
 R r=R::Passed;std::string notes;unsigned checked=0;
 for(int i=0;i<30;++i){const BYTE* e=a+2+i*12;if(!e[0])continue;BYTE limit=0;for(int j=0;j<30;++j)if(t[2+j*12]==e[0])limit=t[3+j*12];
  const unsigned id=e[0],current=e[3],worst=e[4];
  // Thresholds 0 and FEh/FFh, and values 0/FEh/FFh, are defined as not comparable.
  if(limit&&limit<0xFE&&current&&current<0xFE){++checked;
   if(current<=limit){bool prefail=e[1]&1;r=(std::max)(r,prefail?R::Failed:R::Warning);notes+=std::string(prefail?" Pre-failure":" Old-age")+" attribute "+std::to_string(id)+" is at "+std::to_string(current)+", threshold "+std::to_string(limit)+".";}
   else if(worst&&worst<=limit){r=(std::max)(r,R::Warning);notes+=" Attribute "+std::to_string(id)+" reached its threshold in the past (worst "+std::to_string(worst)+", threshold "+std::to_string(limit)+").";}}
  const uint64_t raw=le(e+5,4);const char* what=id==5?"reallocated sectors":id==197?"sectors pending reallocation":id==198?"offline uncorrectable sectors":nullptr;
  if(what&&raw){r=(std::max)(r,R::Warning);notes+=" "+std::to_string(raw)+" "+what+" (attribute "+std::to_string(id)+").";}}
 if(!checked&&r==R::Passed)return {R::NotApplicable,"The drive reports no attribute with a comparable threshold, so none could be checked. No reallocated, pending or uncorrectable sectors."};
 return {r,"Checked "+std::to_string(checked)+" attributes against the drive's thresholds."+(notes.empty()?" None at or below threshold; no reallocated, pending or uncorrectable sectors.":notes)};
}
Verdict nvmeStatus(Drive& d,Run&,bool){
 if(d.kind!=Drive::Nvme)return {R::NotApplicable,"Not an NVMe drive."};if(d.access)return denied(d);
 BYTE l[512];if(!d.nvmeLog(2,l,sizeof(l)))return {R::Skipped,"Windows did not return the NVMe health log for this drive."};
 const unsigned warning=l[0],spare=l[3],threshold=l[4];const int celsius=int(le(l+1,2))-273;const uint64_t media=le(l+160,8),high=le(l+168,8);
 R r=R::Passed;std::string notes;
 const char* critical[]={"available spare below threshold","temperature outside its limits","reliability degraded by media or internal errors","media placed in read-only mode","volatile memory backup failed","persistent memory region read-only"};
 for(int bit=0;bit<6;++bit)if(warning>>bit&1){r=(std::max)(r,bit==1?R::Warning:R::Failed);notes+=std::string(" Critical warning: ")+critical[bit]+".";}
 if(media||high){r=(std::max)(r,R::Warning);notes+=" "+(high?std::string("more than 2^64"):std::to_string(media))+" unrecovered media/data-integrity errors recorded.";}
 return {r,"Critical warning 0x"+hex(Word(warning)).substr(hex(Word(warning)).size()-2)+", available spare "+std::to_string(spare)+"% (threshold "+std::to_string(threshold)+"%), temperature "+std::to_string(celsius)+" C, media errors "+std::to_string(media)+"."+notes};
}
Verdict ssdWear(Drive& d,Run&,bool){
 if(d.kind!=Drive::Ata)return {R::NotApplicable,"Not an ATA/SATA drive; NVMe wear is checked by the NVMe Wear Level Test."};if(!d.ssd)return {R::NotApplicable,"Rotating or unidentified drive type; wear level applies to SSDs."};if(d.access)return denied(d);
 // ATA Device Statistics log 04h page 07h holds the standard Percentage Used Endurance Indicator.
 BYTE log[4096];const BYTE* page=log+7*512;uint64_t q=0;
 if(!d.smart(SMART_READ_LOG,4,8,log)||page[2]!=7||!((q=le(page+8,8))>>63&1)||!(q>>62&1))return {R::NotApplicable,"This SSD does not report the standard ATA endurance indicator."};
 return wear(unsigned(q&0xFF),"");
}
Verdict nvmeWear(Drive& d,Run&,bool){
 if(d.kind!=Drive::Nvme)return {R::NotApplicable,"Not an NVMe drive."};if(d.access)return denied(d);
 BYTE l[512];if(!d.nvmeLog(2,l,sizeof(l)))return {R::Skipped,"Windows did not return the NVMe health log for this drive."};
 std::ostringstream extra;extra<<std::fixed<<std::setprecision(1)<<" Host data read "<<double(le(l+32,8))*512000/1e12<<" TB, written "<<double(le(l+48,8))*512000/1e12<<" TB; "<<le(l+128,8)<<" power-on hours.";
 return wear(l[5],extra.str());
}
ULONGLONG selfTestDeadline(ULONGLONG milliseconds){
#ifdef WAYMARK_FACE_ENGINE_TEST
 if(testing::selfTestMillis)return testing::selfTestMillis;
#endif
 return milliseconds;
}
Verdict abortSelfTest(Drive& drive,const std::string& reason){
 const DWORD error=drive.selfTest(127);
 if(error)return {R::Skipped,reason+" The abort command failed (error "+std::to_string(error)+"); the drive may still be testing.",true};
 return {R::Skipped,reason+" The drive self-test was aborted."};
}
Verdict ataSelfTest(Drive& d,Run& run,int code){
 const std::string what=code==1?"short":code==2?"extended":"conveyance";
 if(d.kind!=Drive::Ata)return {R::NotApplicable,"Not an ATA/SATA drive."};if(d.access)return denied(d);
 BYTE s[512],log[512];if(!d.smart(READ_ATTRIBUTES,0,1,s))return {R::Skipped,"The drive did not return SMART data, so a self-test cannot be started or tracked."};
 if(!(s[367]&0x10)||(code==3&&!(s[367]&0x20)))return {R::NotApplicable,"The drive does not support the "+what+" self-test."};
 if(s[363]>>4==0xF)return {R::Skipped,"Another self-test is already running on this drive."};
 const unsigned minutes=code==1?s[372]:code==3?s[374]:s[373]==0xFF?unsigned(le(s+375,2)):s[373];const int before=d.smart(SMART_READ_LOG,6,1,log)?log[508]:-1;
 if(DWORD e=d.selfTest(code))return {R::Skipped,"Windows or the drive refused the "+what+" self-test command (error "+std::to_string(e)+")."};
 Watch watch;const ULONGLONG deadline=selfTestDeadline((ULONGLONG(minutes)*2+10)*60000);bool seen=false;  // Twice the drive's own estimate.
 for(;;){
  if(!pause(run))return abortSelfTest(d,"The diagnostics ended while the drive self-test was running.");
  const bool answered=d.smart(READ_ATTRIBUTES,0,1,s);const unsigned status=answered?s[363]>>4:0xF;
  if(answered&&status==0xF)seen=true;
  // Until the drive shows progress or logs a new entry, the status byte may still describe an older test.
  if(status==0xF||(!seen&&!(before>=0&&d.smart(SMART_READ_LOG,6,1,log)&&log[508]!=before))){if(watch.ms()>deadline)return abortSelfTest(d,"The "+what+" self-test did not finish within "+std::to_string(deadline/60000)+" minutes.");continue;}
  const auto* known=knowledge::ataSelfTest(status);
  std::string text="The "+what+" self-test "+(known?known->meaning:"ended with unknown status "+std::to_string(status))+" after "+std::to_string(watch.ms()/1000)+" s (drive estimate "+std::to_string(minutes)+" min).";
  if(status==0)return {R::Passed,text};if(status<3||status>8)return {R::Skipped,text};
  if(d.smart(SMART_READ_LOG,6,1,log)&&log[508]>=1&&log[508]<=21){const BYTE* e=log+2+(log[508]-1)*24;if(unsigned(e[1]>>4)==status)text+=" Failing LBA: "+std::to_string(le(e+5,4))+".";}
  return {R::Failed,text};}
}
Verdict nvmeSelfTest(Drive& d,Run& run,int code){
 const std::string what=code==1?"short":"extended";
 if(d.kind!=Drive::Nvme)return {R::NotApplicable,"Not an NVMe drive."};if(d.access)return denied(d);
 BYTE log[564],before[28];if(!d.nvmeLog(6,log,sizeof(log)))return {R::Skipped,"Windows did not return the NVMe self-test log for this drive, so a self-test cannot be tracked."};
 if(log[0])return {R::Skipped,"Another self-test is already running on this drive."};memcpy(before,log+4,sizeof(before));
 // Windows' in-box StorNVMe passes only vendor-specific commands, so this is refused unless the drive maker's driver allows it.
 if(DWORD e=d.selfTest(code))return {R::Skipped,"The NVMe driver refused the "+what+" self-test command (error "+std::to_string(e)+"). Windows' in-box NVMe driver blocks drive self-tests; run it with the drive maker's tool. The health, wear and read tests still ran."};
 Watch watch;const ULONGLONG deadline=selfTestDeadline(code==1?10*60000ull:4*3600000ull);bool seen=false;  // The NVMe specification limits the short test to 2 minutes.
 for(;;){
  if(!pause(run))return abortSelfTest(d,"The diagnostics ended while the drive self-test was running.");
  const bool answered=d.nvmeLog(6,log,sizeof(log));const BYTE* e=log+4;
  if(answered&&log[0])seen=true;
  // A new newest entry, or progress seen earlier, distinguishes this test from an older identical entry.
  if(!answered||log[0]||(!seen&&!memcmp(e,before,sizeof(before)))){if(watch.ms()>deadline)return abortSelfTest(d,"The "+what+" self-test did not finish within "+std::to_string(deadline/60000)+" minutes.");continue;}
  const unsigned result=e[0]&0xF;
  if(result==0xF)return {R::Skipped,"The NVMe self-test log "+std::string(knowledge::nvmeSelfTest(result)->meaning)+"."};
  const auto* known=knowledge::nvmeSelfTest(result);std::string text="The "+what+" self-test "+(known?known->meaning:"ended with unknown result "+std::to_string(result))+(result==7?" "+std::to_string(e[1]):"")+" after "+std::to_string(watch.ms()/1000)+" s.";
  if(result==0)return {R::Passed,text};if(result<5||result>7)return {R::Skipped,text};
  if(e[2]&2)text+=" Failing LBA: "+std::to_string(le(e+16,8))+".";return {R::Failed,text};}
}
Verdict targetedRead(Drive& d,Run& run,bool){
 if(d.access)return denied(d);std::vector<uint64_t> lbas;
 if(d.kind==Drive::Ata){BYTE log[512];if(!d.smart(SMART_READ_LOG,6,1,log))return {R::Skipped,"The drive did not return its self-test log."};for(int i=0;i<21;++i){const BYTE* e=log+2+i*24;const unsigned status=e[1]>>4;if(status>=3&&status<=8)lbas.push_back(le(e+5,4));}}
 else if(d.kind==Drive::Nvme){BYTE log[564];if(!d.nvmeLog(6,log,sizeof(log)))return {R::Skipped,"Windows did not return the NVMe self-test log for this drive."};for(int i=0;i<20;++i){const BYTE* e=log+4+i*28;const unsigned result=e[0]&0xF;if(result>=5&&result<=7&&(e[2]&2))lbas.push_back(le(e+16,8));}}
 else return {R::NotApplicable,"The drive does not expose a self-test log of failing sectors."};
 const uint64_t sectors=d.bytes/d.sector;lbas.erase(std::remove_if(lbas.begin(),lbas.end(),[&](uint64_t lba){return lba>=sectors;}),lbas.end());std::sort(lbas.begin(),lbas.end());lbas.erase(std::unique(lbas.begin(),lbas.end()),lbas.end());
 if(lbas.empty())return {R::NotApplicable,"The drive's self-test log lists no failing sectors, so there is nothing to re-read."};
 Scan scan{d,run};for(auto lba:lbas){const uint64_t first=lba>64?lba-64:0,last=(std::min)(sectors,lba+65);scan.block(first*d.sector,uint32_t((last-first)*d.sector));if(scan.stop())break;}
 return scan.verdict("Re-read 129 sectors around each of "+std::to_string(lbas.size())+" logged failing LBA"+(lbas.size()==1?"":"s"));
}
Verdict linearRead(Drive& d,Run& run,bool thorough){
 if(d.access)return denied(d);Scan scan{d,run};const uint64_t chunk=4ull<<20;const bool full=thorough||d.bytes<=wdiag::QuickReadBytes;const uint64_t count=full?(d.bytes+chunk-1)/chunk:256;
 for(uint64_t i=0;i<count&&!scan.stop();++i){const uint64_t offset=full?i*chunk:d.bytes/256*i/4096*4096;scan.block(offset,uint32_t((std::min)(chunk,d.bytes-offset)));}
 return scan.verdict("Read "+gib(scan.done)+" ("+(full?std::to_string(scan.done*100/d.bytes)+"%":std::to_string(scan.done*1000/d.bytes/10)+"."+std::to_string(scan.done*1000/d.bytes%10)+"%")+" of the disk"+(full?"":", 256 segments spread across it")+") in "+scan.seconds());
}
template<class Where> Verdict seeks(Drive& d,Run& run,unsigned count,Where where,const char* how){
 if(d.access)return denied(d);Scan scan{d,run};const uint32_t block=(std::max<uint32_t>)(4096,d.sector);if(d.bytes<2ull*block)return {R::NotApplicable,"The disk is too small for a seek test."};const uint64_t span=d.bytes-block;
 for(unsigned i=0;i<count&&!scan.stop();++i)scan.block((std::min)(where(i,span),span)/block*block,block);
 std::ostringstream text;text<<count<<" reads of "<<block/1024<<" KB "<<how<<" in "<<scan.seconds()<<" ("<<std::fixed<<std::setprecision(2)<<double(scan.watch.ms())/count<<" ms per read)";return scan.verdict(text.str());
}
Verdict funnelSeek(Drive& d,Run& run,bool thorough){const unsigned n=thorough?5000:2000;return seeks(d,run,n,[n](unsigned i,uint64_t span){uint64_t step=span/n*(i/2);return i&1?span-step:step;},"alternating between the outer and inner ends, converging on the middle");}
Verdict linearSeek(Drive& d,Run& run,bool){return seeks(d,run,5000,[](unsigned i,uint64_t span){return span/4999*i;},"stepping evenly from the start to the end");}
Verdict randomSeek(Drive& d,Run& run,bool){uint32_t seed=0x2545F491u;return seeks(d,run,5000,[&seed](unsigned,uint64_t span){uint64_t v=uint64_t(rnd(seed))<<32|rnd(seed);return v%span;},"at random positions");}
Verdict readSpeed(Drive& d,Run& run,bool){
 if(d.access)return denied(d);Scan scan{d,run};const uint64_t zone=(std::min<uint64_t>)(64ull<<20,d.bytes/10/4096*4096);if(!zone)return {R::NotApplicable,"The disk is too small for zone speed measurement."};
 std::vector<double> speed;for(int z=0;z<10&&!scan.stop();++z){const uint64_t start=(d.bytes-zone)/9*z/4096*4096;Watch watch;for(uint64_t at=0;at<zone&&!scan.stop();at+=4ull<<20)scan.block(start+at,uint32_t((std::min<uint64_t>)(4ull<<20,zone-at)));speed.push_back(double(zone)/1e6/((std::max)(watch.ms(),ULONGLONG(1))/1000.0));}
 std::ostringstream text;text<<"Read "<<zone/1000000<<" MB in each of 10 zones from start to end: ";for(size_t i=0;i<speed.size();++i)text<<(i?", ":"")<<std::fixed<<std::setprecision(0)<<speed[i];text<<" MB/s";
 auto v=scan.verdict(text.str());
 // Hard drives slow toward the inner tracks by about half; a zone far below that suggests weak media or retries.
 if(v.r==R::Passed&&!d.ssd&&speed.size()==10&&*std::min_element(speed.begin(),speed.end())<*std::max_element(speed.begin(),speed.end())/4){v.r=R::Warning;v.text+=" One zone read at under a quarter of the fastest zone's speed.";}
 return v;
}
struct StorageTest {const char* name;bool thoroughOnly;Verdict(*run)(Drive&,Run&,bool);};
const StorageTest storageTests[]={
 {"SMART Status Test",false,smartStatus},{"SMART Thresholds Test",false,smartThresholds},{"NVMe Status Test",false,nvmeStatus},{"SSD Wear Level Test",false,ssdWear},{"NVMe Wear Level Test",false,nvmeWear},
 {"SMART Short Self-Test",false,[](Drive& d,Run& r,bool){return ataSelfTest(d,r,1);}},{"SMART Extended Self-Test",true,[](Drive& d,Run& r,bool){return ataSelfTest(d,r,2);}},{"SMART Conveyance Self-Test",true,[](Drive& d,Run& r,bool){return ataSelfTest(d,r,3);}},
 {"NVMe Short Self-Test",false,[](Drive& d,Run& r,bool){return nvmeSelfTest(d,r,1);}},{"NVMe Extended Self-Test",true,[](Drive& d,Run& r,bool){return nvmeSelfTest(d,r,2);}},
 {"Targeted Read Test",false,targetedRead},{"Linear Read Test",false,linearRead},{"Funnel Seek Test",false,funnelSeek},{"Linear Seek Test",true,linearSeek},{"Random Seek Test",true,randomSeek},{"Read Speed Test",true,readSpeed}};
std::vector<Check> storageProfile(Run& run,bool thorough,const Progress& progress){
 auto list=drives();if(list.empty())throw std::runtime_error("No physical disks were found to test.");
 const std::string scope=std::to_string(list.size())+" disk"+(list.size()==1?"":"s");unsigned total=0,index=0;for(auto& test:storageTests)total+=thorough||!test.thoroughOnly;std::vector<Check> checks;
 for(auto& test:storageTests){if(test.thoroughOnly&&!thorough)continue;run.raise();if(progress)progress(L"Storage test "+std::to_wstring(++index)+L" of "+std::to_wstring(total)+L": "+widen(test.name)+L" on "+widen(scope));Watch watch;std::vector<Verdict> verdicts(list.size());live.begin(wdiag_live::Kind::Storage,list.size());
  // Disks run in parallel, as in the original scripts; a self-test runs inside each drive.
  parallel(list.size(),[&](size_t i){list[i]->lane=i;try{verdicts[i]=test.run(*list[i],run,thorough);}catch(const std::exception& e){verdicts[i]={R::Skipped,e.what()};}});
  for(size_t i=0;i<list.size();++i)if(verdicts[i].abortFailed)run.stopDetail+="\r\n"+list[i]->name+": "+verdicts[i].text;
  run.raise();
  Coverage coverage;std::string detail;
  for(size_t i=0;i<list.size();++i){coverage.add(verdicts[i].r);detail+=(i?" | ":"")+list[i]->name+": "+verdicts[i].text;}
  const R worst=coverage.result();
  checks.push_back({test.name,label(worst),std::move(detail),worst==R::Failed?"STORAGE_FAILURE":"",watch.ms(),coverage.skipped});}
 return checks;
}
// Battery: presence, wear (full-charge against design capacity, plus cycle count) and live status. Read-only through the
// battery class driver; a desktop without a battery reports Not applicable.
namespace battery {
struct Reading {unsigned long design=0,full=0,cycles=0,capacity=0,state=0;long rate=0;bool statusRead=false;};
struct Inventory {std::vector<Reading> batteries;size_t unreadable=0;bool enumerationFailed=false;};
inline bool known(unsigned long capacity){return capacity&&capacity!=BATTERY_UNKNOWN_CAPACITY;}
inline R verdict(unsigned long design,unsigned long full){
 if(!known(design)||!known(full))return R::Skipped;
 const double health=double(full)/design;
 return health>=0.8?R::Passed:health>=0.6?R::Warning:R::Failed;
}
inline Inventory read(){Inventory out;static const GUID batteries={0x72631e54,0x78a4,0x11d0,{0xbc,0xf7,0x00,0xaa,0x00,0xb7,0xb3,0x2a}}; // GUID_DEVICE_BATTERY
 HDEVINFO set=SetupDiGetClassDevsW(&batteries,nullptr,nullptr,DIGCF_PRESENT|DIGCF_DEVICEINTERFACE);if(set==INVALID_HANDLE_VALUE){out.enumerationFailed=true;return out;}
 for(DWORD i=0;;++i){
  SP_DEVICE_INTERFACE_DATA item{sizeof(item)};
  if(!SetupDiEnumDeviceInterfaces(set,nullptr,&batteries,i,&item)){
   out.enumerationFailed=GetLastError()!=ERROR_NO_MORE_ITEMS;
   break;
  }
  DWORD need=0;SetupDiGetDeviceInterfaceDetailW(set,&item,nullptr,0,&need,nullptr);
  if(!need){++out.unreadable;continue;}
  std::vector<BYTE> buffer(need);auto detail=reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buffer.data());detail->cbSize=sizeof(*detail);
  if(!SetupDiGetDeviceInterfaceDetailW(set,&item,detail,need,nullptr,nullptr)){++out.unreadable;continue;}
  HANDLE h=CreateFileW(detail->DevicePath,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(h==INVALID_HANDLE_VALUE){++out.unreadable;continue;}
  ULONG wait=0,tag=0;DWORD got=0;BATTERY_QUERY_INFORMATION query{};BATTERY_INFORMATION info{};
  if(!DeviceIoControl(h,IOCTL_BATTERY_QUERY_TAG,&wait,sizeof(wait),&tag,sizeof(tag),&got,nullptr)){
   if(GetLastError()!=ERROR_FILE_NOT_FOUND)++out.unreadable; // An empty battery slot reports ERROR_FILE_NOT_FOUND.
  }else if(got<sizeof(tag)||!tag)++out.unreadable;
  else{
   query.BatteryTag=tag;query.InformationLevel=BatteryInformation;
   if(!DeviceIoControl(h,IOCTL_BATTERY_QUERY_INFORMATION,&query,sizeof(query),&info,sizeof(info),&got,nullptr)||got<sizeof(info))
    ++out.unreadable;
   else if(info.Capabilities&BATTERY_SYSTEM_BATTERY){
    Reading r;r.design=info.DesignedCapacity;r.full=info.FullChargedCapacity;r.cycles=info.CycleCount;
    BATTERY_WAIT_STATUS ask{};ask.BatteryTag=tag;BATTERY_STATUS status{};
    if(DeviceIoControl(h,IOCTL_BATTERY_QUERY_STATUS,&ask,sizeof(ask),&status,sizeof(status),&got,nullptr)&&got>=sizeof(status)){r.capacity=status.Capacity;r.rate=status.Rate;r.state=status.PowerState;r.statusRead=true;}
    out.batteries.push_back(r);
   }
  }
  CloseHandle(h);
 }
 SetupDiDestroyDeviceInfoList(set);return out;}
}
std::vector<Check> batteryChecks(const battery::Inventory& inventory,ULONGLONG spent){
 const auto& found=inventory.batteries;
 std::string incomplete;
 if(inventory.unreadable)incomplete="Windows could not read or identify "+std::to_string(inventory.unreadable)+
  (inventory.unreadable==1?" battery interface.":" battery interfaces.");
 if(inventory.enumerationFailed){
  if(!incomplete.empty())incomplete+=" ";
  incomplete+="Windows could not finish listing battery interfaces.";
 }
 if(found.empty()&&!incomplete.empty())return {{"Battery Presence","Skipped",incomplete,"",spent,true},{"Battery Wear","Skipped",incomplete,"",0,true},{"Battery Status","Skipped",incomplete,"",0,true}};
 auto number=[](unsigned long long v){std::string s=std::to_string(v);for(int i=int(s.size())-3;i>0;i-=3)s.insert(size_t(i),",");return s;};
 if(found.empty())return {{"Battery Presence","Not applicable","No system battery was found (a desktop, or the battery is removed).","",spent},{"Battery Wear","Not applicable","No system battery.","",0},{"Battery Status","Not applicable","No system battery.","",0}};
 Coverage wearCoverage,statusCoverage;
 if(!incomplete.empty()){wearCoverage.add(R::Skipped);statusCoverage.add(R::Skipped);incomplete=" "+incomplete;}
 std::string wear,status;
 for(size_t i=0;i<found.size();++i){
  const auto& b=found[i];
  const std::string prefix=found.size()==1?"":(i?" | ":"")+std::string("Battery ")+std::to_string(i+1)+": ";
  wear+=prefix;status+=prefix;
  const auto result=battery::verdict(b.design,b.full);
  wearCoverage.add(result);
  if(result==R::Skipped)wear+="The battery did not report its design and full-charge capacity";
  else{
   const auto health=uint64_t(100.0*b.full/b.design+0.5);
   wear+="Full charge "+number(b.full)+" of "+number(b.design)+" mWh designed: "+std::to_string(health)+"% health, "+std::to_string(health<100?100-health:0)+"% wear";
  }
  if(b.cycles)wear+="; "+std::to_string(b.cycles)+" charge cycles";
  wear+=".";
  if(!b.statusRead){
   statusCoverage.add(R::Skipped);
   status+="Windows did not report the battery's charge or state, so its status was not checked.";
   continue;
  }
  const bool critical=(b.state&BATTERY_CRITICAL)!=0;
  const bool hasCharge=battery::known(b.full)&&b.capacity!=BATTERY_UNKNOWN_CAPACITY;
  statusCoverage.add(hasCharge?R::Passed:R::Skipped);
  if(critical)statusCoverage.add(R::Warning);
  status+=(b.state&BATTERY_CHARGING)?"Charging":(b.state&BATTERY_DISCHARGING)?"Discharging":(b.state&BATTERY_POWER_ON_LINE)?"On AC power, not charging":"Idle";
  status+=hasCharge?", "+std::to_string(uint64_t((std::min)(100.0,100.0*b.capacity/b.full+0.5)))+"% charged":", charge level unavailable";
  if(b.rate&&b.rate!=BATTERY_UNKNOWN_RATE)status+=", rate "+std::to_string(b.rate)+" mW";
  if(critical)status+="; the battery reports a critical level";
  status+=".";
 }
 return {{"Battery Presence","Passed",std::to_string(found.size())+(found.size()==1?" system battery":" system batteries")+" found."+incomplete,"",spent,!incomplete.empty()},
         {"Battery Wear",label(wearCoverage.result()),wear+incomplete+" Below 80% health shows as Warning, below 60% as Failed.","",0,wearCoverage.skipped},
         {"Battery Status",label(statusCoverage.result()),status+incomplete,"",0,statusCoverage.skipped}};
}
std::vector<Check> batteryProfile(Run&,bool,const Progress&){
 const ULONGLONG began=GetTickCount64();
 const auto found=battery::read();
 return batteryChecks(found,GetTickCount64()-began);
}
const wchar_t* cpuQuickNames[]={L"Cache Test",L"Register Test",L"MMX Test",L"SSE Test",L"SSE2 Test",L"SSE3 Test",L"SSSE3 Test",L"SSE4.1 Test",L"SSE4.2 Test",L"SSE4A Test",L"AVX Test",L"AVX2 Test",L"Math Register Test",L"Prime Number Generation Test",L"Floating Point Unit Test"};
}
} // namespace face
std::vector<wdiag::DiskFacts> wdiag::readDisks(){
 std::vector<DiskFacts> out;
 for(const auto& drive:face::drives(false))
  out.push_back({drive->bytes,drive->kind==face::Drive::Ata?DiskProtocol::Ata:drive->kind==face::Drive::Nvme?DiskProtocol::Nvme:DiskProtocol::Other,drive->ssd});
 return out;
}
namespace face {
std::vector<Profile> GetProfiles(){
 auto make=[](ProfileId id,const wchar_t* key,const wchar_t* title,const wchar_t* description,const wchar_t* coverage,const wchar_t* component,std::vector<std::wstring> names){Profile p;p.id=id;p.key=key;p.title=title;p.description=description;p.coverage=coverage;p.available=true;p.expectedComponent=component;p.expectedNativeNames=std::move(names);return p;};
 std::vector<std::wstring> quick(std::begin(cpuQuickNames),std::end(cpuQuickNames)),thorough=quick,memory,disk,diskAll;thorough.push_back(L"Stress Test");for(auto name:memoryTests)memory.push_back(widen(name));memory.push_back(L"Windows Memory Diagnostic");
 for(auto& test:storageTests){diskAll.push_back(widen(test.name));if(!test.thoroughOnly)disk.push_back(widen(test.name));}
 auto join=[](std::initializer_list<const std::vector<std::wstring>*> parts){std::vector<std::wstring> all;for(auto part:parts)all.insert(all.end(),part->begin(),part->end());return all;};
 return {
  make(ProfileId::CpuQuick,L"cpu-quick",L"CPU Quick",L"Cache, register, MMX/SSE/AVX instruction-set, integer math, prime generation and floating-point tests on every logical processor.",L"Each test runs on every logical processor and checks every result against an independent calculation. Instruction sets this CPU lacks are reported as Not applicable. 2 s per test on every processor, about 30 s in total.",L"CPU",quick),
  make(ProfileId::CpuThorough,L"cpu-thorough",L"CPU Thorough",L"All CPU Quick tests at 8 s each on every processor, plus a 3-minute all-core stress test with verified results.",L"About 5 minutes in total, including sustained all-core load for 3 minutes; not a multi-hour burn-in. Temperatures are not measured.",L"CPU",thorough),
  make(ProfileId::RamQuick,L"ram-quick",L"RAM Quick",L"Eleven memory pattern tests (walking ones, checkerboard, address, modulo-20, moving inversion and more) on up to 256 MB.",L"Up to 256 MB or 1/8 of available memory, tested in parallel. Memory used by Windows is not tested.",L"Memory",memory),
  make(ProfileId::RamThorough,L"ram-thorough",L"RAM Thorough",L"The same eleven pattern tests on half of the available physical memory.",L"Half of available memory at start (1 GB limit in the 32-bit build); can take many minutes. For every byte of RAM, use an offline memory tester from WinPE.",L"Memory",memory),
  make(ProfileId::HddQuick,L"hdd-quick",L"HDD/SSD Quick",L"SMART status and thresholds, NVMe health, SSD wear, short drive self-tests, then read-only scans: re-reads of logged failing sectors, 1 GB spread across each disk and 2,000 funnel seeks.",L"Every physical disk, in parallel. Disks are only read; nothing is written. Needs administrator rights. Usually a few minutes; the drive's short self-test takes up to about 2 minutes.",L"Storage",disk),
  make(ProfileId::HddThorough,L"hdd-thorough",L"HDD/SSD Thorough",L"Everything in HDD/SSD Quick plus extended and conveyance drive self-tests, a read of every sector, linear and random seek tests and zone read speeds.",L"Every physical disk, in parallel. Disks are only read; nothing is written. Needs administrator rights. Can take many hours on large hard drives: the extended self-test and the full read each scale with capacity.",L"Storage",diskAll),
  make(ProfileId::SystemQuick,L"system-quick",L"System Quick",L"CPU Quick, RAM Quick and HDD/SSD Quick in one run.",L"The combined coverage of the three Quick profiles; usually under 10 minutes. Needs administrator rights for the disk tests.",L"System",join({&quick,&memory,&disk})),
  make(ProfileId::BatteryCheck,L"battery",L"Battery health",L"Battery presence, wear (full-charge against design capacity, with charge cycles) and live charge status.",L"Read-only and instant. Below 80% health shows as Warning, below 60% as Failed. A desktop without a battery reports Not applicable.",L"Battery",{L"Battery Presence",L"Battery Wear",L"Battery Status"}),
  make(ProfileId::BurnThermal,L"burn-thermal",L"Thermal check 15 min",L"One minute idle, 12 minutes of constant load on every processor with every result verified, then 2 minutes of cool-down. Run it before and after thermal paste work.",L"Clock, Windows' speed limit, hardware error events and verified work. Includes processor, drive and graphics temperatures when available.",L"Burn-in",{L"Verified Load",L"Hardware Error Events",L"Windows Performance Limit",L"Temperature"}),
  make(ProfileId::BurnHour,L"burn-1h",L"Stability 1 h",L"One hour of constant processor load and memory patterns together, with every result verified.",L"Every processor and a quarter of available memory, plus hardware error events. A crash or freeze is reported the next time WDIAG opens.",L"Burn-in",{L"Verified Load",L"Hardware Error Events",L"Windows Performance Limit"}),
  make(ProfileId::Burn4Hours,L"burn-4h",L"Stability 4 h",L"Four hours of constant processor load and memory patterns together, with every result verified.",L"Every processor and a quarter of available memory, plus hardware error events. A crash or freeze is reported the next time WDIAG opens.",L"Burn-in",{L"Verified Load",L"Hardware Error Events",L"Windows Performance Limit"}),
  make(ProfileId::Burn8Hours,L"burn-8h",L"Stability 8 h",L"Eight hours of constant processor load and memory patterns together, with every result verified.",L"Every processor and a quarter of available memory, plus hardware error events. A crash or freeze is reported the next time WDIAG opens.",L"Burn-in",{L"Verified Load",L"Hardware Error Events",L"Windows Performance Limit"}),
  make(ProfileId::SystemThorough,L"system-thorough",L"System Thorough",L"CPU Thorough, RAM Thorough and HDD/SSD Thorough in one run.",L"The combined coverage of the three Thorough profiles; can take many hours on large hard drives. Needs administrator rights for the disk tests.",L"System",join({&thorough,&memory,&diskAll}))};
}
RunOutput RunProfile(ProfileId profile,HANDLE cancel,const Progress& progress,std::optional<double> roomC){
 using Part=std::vector<Check>(*)(Run&,bool,const Progress&);struct Plan {const char* id;ULONGLONG seconds;bool thorough;std::vector<std::pair<const char*,Part>> parts;};
 const std::pair<const char*,Part> cpu{"CPU",cpuProfile},memory{"Memory",memoryProfile},disk{"Storage",storageProfile},power{"Battery",batteryProfile};Plan plan{};
 switch(profile){
  case ProfileId::CpuQuick:plan={"cpu-quick",600,false,{cpu}};break;case ProfileId::CpuThorough:plan={"cpu-thorough",900,true,{cpu}};break;
  case ProfileId::RamQuick:plan={"ram-quick",1800,false,{memory}};break;case ProfileId::RamThorough:plan={"ram-thorough",6*3600,true,{memory}};break;
  case ProfileId::HddQuick:plan={"hdd-quick",3600,false,{disk}};break;case ProfileId::HddThorough:plan={"hdd-thorough",48*3600,true,{disk}};break;
  case ProfileId::SystemQuick:plan={"system-quick",600+1800+3600,false,{cpu,memory,disk}};break;case ProfileId::SystemThorough:plan={"system-thorough",900+6*3600+48*3600,true,{cpu,memory,disk}};break;case ProfileId::BatteryCheck:plan={"battery",60,false,{power}};break;
  // A day of slack: a PC that slept reports an unbroken load as Skipped, not as a time limit.
  case ProfileId::BurnThermal:plan={"burn-thermal",24*3600,false,{{"Burn-in",[](Run& r,bool,const Progress& p){return burnProfile(r,15,true,p);}}}};break;
  case ProfileId::BurnHour:plan={"burn-1h",24*3600,false,{{"Burn-in",[](Run& r,bool,const Progress& p){return burnProfile(r,60,false,p);}}}};break;
  case ProfileId::Burn4Hours:plan={"burn-4h",24*3600,false,{{"Burn-in",[](Run& r,bool,const Progress& p){return burnProfile(r,240,false,p);}}}};break;
  case ProfileId::Burn8Hours:plan={"burn-8h",24*3600,false,{{"Burn-in",[](Run& r,bool,const Progress& p){return burnProfile(r,480,false,p);}}}};break;
 }
 RunOutput output;Run run{cancel,GetTickCount64(),plan.seconds*1000,0,{},roomC};
 if(cancel&&WaitForSingleObject(cancel,0)==WAIT_OBJECT_0){output.state=RunState::Canceled;output.processExit=ERROR_CANCELLED;output.detail=L"Canceled before diagnostics started.";return output;}
 try{if(!plan.id)throw std::runtime_error("Unknown diagnostic profile.");
  std::vector<std::pair<const char*,Check>> checks;for(auto& part:plan.parts)for(auto& check:part.second(run,plan.thorough,progress))checks.push_back({part.first,check});
  std::ostringstream document;document<<"<?xml version=\"1.0\" encoding=\"UTF-8\"?><WaymarkDiagnostics schema=\"1\" engine=\"Waymark diagnostics\"><Profile id=\""<<plan.id<<"\">";bool failed=false,skipped=false,warned=false;
  for(const auto& [component,check]:checks){failed|=check.result=="Failed";skipped|=(check.partial||check.result=="Skipped")&&(check.name!="Temperature"||profile==ProfileId::BurnThermal);warned|=check.result=="Warning";document<<"<Test component=\""<<component<<"\" name=\""<<xml(check.name)<<"\" result=\""<<check.result<<"\" elapsed_ms=\""<<check.elapsed<<"\" error_code=\""<<xml(check.error)<<"\""<<(check.partial?" coverage=\"partial\"":"")<<"><Detail>"<<xml(check.detail)<<"</Detail></Test>";}
  document<<"</Profile></WaymarkDiagnostics>";auto bytes=document.str();output.rawXml.assign(bytes.begin(),bytes.end());output.state=RunState::Completed;output.processExit=0;output.timeline=std::move(run.timeline);output.detail=failed?L"Diagnostic checks finished with a mismatch. Review the failed test.":skipped?(warned?L"Diagnostic checks finished with warnings and partial coverage. Review the listed findings.":L"Diagnostic checks finished with partial coverage. Review skipped tests."):warned?L"Diagnostic checks finished with warnings. Review the tests marked Warning.":L"All selected checks passed within the coverage shown. This is not a whole-system health guarantee.";
  try{static std::atomic_uint sequence{0};auto root=outputRoot();std::filesystem::create_directories(root);std::filesystem::path directory;bool created=false;for(unsigned attempt=0;attempt<100&&!created;++attempt){directory=root/(L"Run-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(run.began)+L"-"+std::to_wstring(++sequence));created=std::filesystem::create_directory(directory);}if(!created)throw std::runtime_error("Cannot create a unique result folder.");auto path=directory/L"results.xml";HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot create the result file.");DWORD written=0;bool saved=WriteFile(file,bytes.data(),DWORD(bytes.size()),&written,nullptr)&&written==bytes.size();CloseHandle(file);if(!saved)throw std::runtime_error("Cannot write the result file.");output.resultPath=path.wstring();output.logDirectory=directory.wstring();}
  catch(const std::exception&){output.detail+=L" Automatic report saving failed; findings remain available to copy or save from this window.";}
 }catch(const Stopped& ended){output.state=ended.canceled?RunState::Canceled:RunState::TimedOut;output.processExit=ended.canceled?ERROR_CANCELLED:WAIT_TIMEOUT;output.detail=ended.canceled?L"Canceled; diagnostic memory was released. No complete pass result is reported.":L"Diagnostic time limit reached; no complete pass result is reported.";output.detail+=widen(run.stopDetail);output.rawXml.clear();}
 catch(const std::exception& error){output.state=RunState::Failed;output.processExit=ERROR_GEN_FAILURE;output.detail=widen(error.what());output.rawXml.clear();}
 live.end();return output;
}
}
