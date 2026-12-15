#include "../src/waybsod_core.hpp"
#include <iostream>
#include "../src/crash_dump_readiness.hpp"
using namespace waybsod;
namespace {
int failures=0;
void check(bool condition,const char* name){if(!condition){std::cerr<<"FAIL "<<name<<"\n";++failures;}}
bool has(const std::wstring& text,const std::wstring& part){return text.find(part)!=std::wstring::npos;}
template<class T> void put(Bytes& b,std::uint64_t where,T v){const auto at=static_cast<std::size_t>(where);if(b.size()<at+sizeof(T))b.resize(at+sizeof(T));std::memcpy(b.data()+at,&v,sizeof(T));}
struct Mod {std::wstring name;std::uint64_t base;std::uint32_t size;};
// A small memory dump as Windows writes it: header, triage block, driver list, string pool and the raw stack.
Bytes dump(bool wide,std::uint32_t code,std::array<std::uint64_t,4> params,std::uint64_t time,const std::vector<Mod>& mods,const std::vector<std::uint64_t>& stack,std::uint64_t ip,std::uint32_t type=4){
 const auto& L=wide?Wide:Narrow;Bytes b(static_cast<std::size_t>(L.header),0);std::memcpy(b.data(),wide?"PAGEDU64":"PAGEDUMP",8);put<std::uint32_t>(b,8,0xF);put<std::uint32_t>(b,0x0C,wide?26100:7601);
 put<std::uint32_t>(b,L.machine,wide?0x8664:0x14C);put<std::uint32_t>(b,L.cpus,8);put<std::uint32_t>(b,L.code,code);
 for(std::size_t i=0;i<4;++i){if(wide)put<std::uint64_t>(b,L.params+8*i,params[i]);else put<std::uint32_t>(b,L.params+4*i,static_cast<std::uint32_t>(params[i]));}
 put<std::uint32_t>(b,L.type,type);put<std::uint64_t>(b,L.time,time);if(wide)put<std::uint64_t>(b,L.context+L.ip,ip);else put<std::uint32_t>(b,L.context+L.ip,static_cast<std::uint32_t>(ip));
 if(type!=4)return b;
 const std::uint32_t stride=wide?144:0x50,list=static_cast<std::uint32_t>(L.header)+0x200,pool=list+stride*static_cast<std::uint32_t>(mods.size());std::uint32_t at=pool;
 b.resize(pool,0);
 for(std::size_t i=0;i<mods.size();++i){const auto e=list+stride*i;put<std::uint32_t>(b,e,at);
  if(wide)put<std::uint64_t>(b,e+L.entryBase,mods[i].base);else put<std::uint32_t>(b,e+L.entryBase,static_cast<std::uint32_t>(mods[i].base));put<std::uint32_t>(b,e+L.entrySize,mods[i].size);put<std::uint32_t>(b,e+L.entryStamp,0x60000000u+static_cast<std::uint32_t>(i));
  put<std::uint32_t>(b,at,static_cast<std::uint32_t>(mods[i].name.size()));for(std::size_t c=0;c<mods[i].name.size();++c)put<wchar_t>(b,at+4+2*c,mods[i].name[c]);at+=4+2*static_cast<std::uint32_t>(mods[i].name.size()+1);at=(at+7)&~7u;}
 const std::uint32_t stackAt=at;for(std::size_t i=0;i<stack.size();++i){if(wide)put<std::uint64_t>(b,stackAt+8*i,stack[i]);else put<std::uint32_t>(b,stackAt+4*i,static_cast<std::uint32_t>(stack[i]));}
 const auto T=L.header;put<std::uint32_t>(b,T+0x28,stackAt);put<std::uint32_t>(b,T+0x2C,static_cast<std::uint32_t>(stack.size()*L.word));put<std::uint32_t>(b,T+0x30,list);put<std::uint32_t>(b,T+0x34,static_cast<std::uint32_t>(mods.size()));put<std::uint32_t>(b,T+0x38,pool);
 b.resize(b.size()+64,0);return b;
}
const std::uint64_t Nt=0xfffff80000000000ull,Ndis=0xfffff80010000000ull,Wifi=0xfffff80020000000ull,Gpu=0xfffff80030000000ull;
const std::vector<Mod> mods{{L"ntoskrnl.exe",Nt,0x1450000},{L"hal.dll",Nt+0x2000000,0x6000},{L"ndis.sys",Ndis,0x150000},{L"Netwtw10.sys",Wifi,0x500000},{L"nvlddmkm.sys",Gpu,0x4000000}};
const std::uint64_t Day=24ull*60*Minute,T0=133800000000000000ull;
bool microsoft(const std::wstring& n){return windowsDriver(n);}
Crash crash(std::uint64_t t,std::uint32_t code,const std::wstring& driver,Confidence c=Confidence::High,Source s=Source::Dump){Crash x;x.time=t;x.code=code;x.cause={driver,c,L""};x.source=s;return x;}
}
static void readinessCases(){
 using namespace crash_dump;
 Snapshot s;s.windows=L"C:\\Windows";
 auto number=[](DWORD n){return Value{0,REG_DWORD,std::string(reinterpret_cast<char*>(&n),4)};};
 auto text=[](std::wstring x,DWORD type=REG_EXPAND_SZ){return Value{0,type,std::string(reinterpret_cast<const char*>(x.c_str()),(x.size()+1)*2)};};
 Capacity c{2,64};int queries=0;
 auto test=[&]{return assess(s,[&](auto,auto){++queries;return c;});};
 auto& v=s.values;
 check(test().mode==MAXDWORD&&!test().repair,"missing mode");
 v[Mode]=text(L"0");check(!test().repair,"bad mode type");
 v[Mode]=number(0);v[Mode].bytes.pop_back();check(!test().repair,"short dword");
 v[Mode]=number(0);v[Paging]=text(std::wstring(L"?:\\pagefile.sys")+L'\0',REG_MULTI_SZ);
 check(test().repair&&test().confirmed&&test().destination==L"C:\\Windows\\Minidump","disabled and ready");
 c.invalidDestination=true;check(!test().repair,"unknown drive");c.invalidDestination=false;
 check(resolve(L"\\??\\C:\\Dumps",s.windows)==L"C:\\Dumps"&&resolve(L"\\SystemRoot\\Dumps",s.windows)==L"C:\\Windows\\Dumps","native paths");
 v[Mode]=number(3);
 check(!test().restartNeeded&&assess(s,[&](auto,auto){return c;},true).restartNeeded,"restart only after apply");
 check(!test().repair&&!test().warning,"small healthy");
 c={1,63};check(test().shortage&&has(test().space,L"64 MB"),"small thresholds");
 v[Main]=text(L"%SystemRoot%\\MEMORY.DMP");
 for(DWORD n:{1u,2u,7u}){
  v[Mode]=number(n);auto a=test();
  check(!a.repair&&!a.shortage&&a.destination==L"C:\\Windows\\MEMORY.DMP"&&!has(a.space,L"64 MB"),"preserve larger mode");
 }
 v[Mode]=number(1);v[Filter]=number(1);check(has(test().setting,L"Active"),"active");
 v[Mode]=number(0);v[Mini]=text(L"%bad%\\folder");check(!test().repair,"unresolved location");
 v[Mini]=number(0);check(!test().repair,"numeric directory");
 v[Mini]={ERROR_ACCESS_DENIED};check(!test().repair,"unreadable directory");
 v[Mini]={};c={};check(test().warning&&!test().confirmed&&!test().shortage,"unknown capacity");
 v[Paging]=text(std::wstring(1,L'\0'),REG_MULTI_SZ);check(test().shortage,"paging disabled");
 v[Dedicated]=text(L"D:\\dedicated.sys");check(!test().shortage&&has(test().paging,L"Dedicated"),"dedicated");
 v[Dedicated]={};s.offline=true;s.windows=L"D:\\Windows";queries=0;
 v[Paging]=text(std::wstring(L"?:\\pagefile.sys")+L'\0',REG_MULTI_SZ);
 v[Paging]=text(std::wstring(L"%SystemDrive%\\pagefile.sys 1 1")+L'\0',REG_MULTI_SZ);
 check(test().shortage&&has(test().paging,L"MB fixed"),"offline fixed capacity");
 v[Paging]=text(std::wstring(L"?:\\pagefile.sys")+L'\0',REG_MULTI_SZ);
 Allocation alloc{L"C:\\",L"\\Device\\HarddiskVolume5\\"};
 ENUM_PAGE_FILE_INFORMATION page{};page.TotalSize=1234;
 pageFile(&alloc,&page,L"D:\\pagefile.sys");pageFile(&alloc,&page,L"\\??\\C:\\pagefile.sys");
 pageFile(&alloc,&page,L"\\Device\\HarddiskVolume5\\pagefile.sys");
 check(alloc.pages==2468&&!alloc.unknown,"only Windows volume allocations");
 check(!test().confirmed&&test().destination==L"D:\\Windows\\Minidump"&&!queries,"no PE query");
}
int main(){
 readinessCases();
 check(has(dumpReadiness(0,false),L"disabled")&&has(dumpReadiness(7,false),L"enabled")&&has(dumpReadiness(3,true),L"path")&&has(dumpReadiness(MAXDWORD,false),L"Could not confirm"),"dump readiness");
 {Crash old;old.time=134415973800000000ull;old.cause={L"old.sys",Confidence::Medium,L""};
  Crash recent;recent.time=old.time+2*24*60*Minute;
  check(datedDriver(old)==L"old.sys · "+when(old.time).substr(0,10)&&datedDriver(recent)==L"Not named"&&has(patterns({recent,old,old},{}).front(),when(old.time).substr(0,10)),"date belongs to named crash");}
 {// A third-party Wi-Fi driver under ndis.sys: the first non-Microsoft driver on the stack is named, with high confidence.
  const auto b=dump(true,0xD1,{0x10,2,0,Ndis+0x1234},T0,mods,{0x1234,Nt+0x500,Ndis+0x2a1a4,0x42,Ndis+0x2a000,Wifi+0x9000,Nt+0x600},Nt+0x4fb310);
  const auto d=parse(b,b.size());
  check(d.valid&&d.wide&&d.code==0xD1&&d.params[3]==Ndis+0x1234&&d.time==T0&&d.build==26100&&d.cpus==8&&d.type==4&&d.problem.empty(),"64-bit header");
  check(d.modules.size()==5&&d.modules[3].name==L"Netwtw10.sys"&&d.modules[3].base==Wifi&&d.modules[3].size==0x500000&&d.modules[3].stamp==0x60000003u,"64-bit driver list");
  check(d.stack.size()==4&&d.modules[d.stack[0]].name==L"ntoskrnl.exe"&&d.modules[d.stack[1]].name==L"ndis.sys"&&d.modules[d.stack[2]].name==L"Netwtw10.sys"&&d.modules[d.stack[3]].name==L"ntoskrnl.exe","stack: modules in order, repeats collapsed");
  const auto c=causedBy(d,microsoft);check(c.driver==L"Netwtw10.sys"&&c.confidence==Confidence::High,"caused by: first non-Microsoft driver on the stack");
  check(has(toolFor(lookup(d.code)->area,c.driver),L"WayNet"),"a network driver leads to WayNet");
 }
 {// Only Windows drivers on the stack, but the stop code's address lies in ndis.sys: named, medium confidence.
  const auto b=dump(true,0xD1,{0x10,2,0,Ndis+0x77},T0,mods,{Nt+0x500,Nt+0x700},Nt+0x500);const auto c=causedBy(parse(b,b.size()),microsoft);
  check(c.driver==L"ndis.sys"&&c.confidence==Confidence::Medium&&has(c.why,L"address"),"fault address inside a Windows driver: medium");
  const auto g=dump(true,0x116,{0,Gpu+0x10,0,0},T0,mods,{Nt+0x500},Nt+0x500);const auto gc=causedBy(parse(g,g.size()),microsoft);
  check(gc.driver==L"nvlddmkm.sys"&&gc.confidence==Confidence::High&&lookup(0x116)->area==Area::Graphics,"VIDEO_TDR_FAILURE names the GPU driver from its parameter");
 }
 {// Only the kernel: low confidence, and the advice turns to memory.
  const auto b=dump(true,0x13A,{0x12,0,0,0},T0,mods,{Nt+0x500,Nt+0x900},Nt+0x500);const auto c=causedBy(parse(b,b.size()),microsoft);
  check(c.driver==L"ntoskrnl.exe"&&c.confidence==Confidence::Low&&has(toolFor(lookup(0x13A)->area,L""),L"memory test"),"kernel only: low confidence, memory test");
 }
 {// A 32-bit dump (PAGEDUMP).
  const std::vector<Mod> older{{L"ntkrnlpa.exe",0x82800000,0x400000},{L"tcpip.sys",0x8a000000,0x100000},{L"rt86win7.sys",0x8b000000,0x40000}};
  const auto b=dump(false,0x0A,{0x4,2,0,0x8b001000},T0,older,{0x82800100,0x8a000100,0x8b000200},0x82800100);const auto d=parse(b,b.size());
  check(d.valid&&!d.wide&&d.code==0x0A&&d.params[3]==0x8b001000&&d.build==7601&&d.time==T0&&d.modules.size()==3&&d.modules[2].base==0x8b000000&&causedBy(d,microsoft).driver==L"rt86win7.sys","32-bit dump");
 }
 {// Damaged and partial files.
  auto b=dump(true,0xA,{},T0,mods,{Nt},Nt);
  const auto cut=Bytes(b.begin(),b.begin()+0x1800);const auto c1=parse(cut,cut.size());check(!c1.valid&&has(c1.problem,L"cut short"),"header cut short");
  const auto part=Bytes(b.begin(),b.begin()+0x2300);const auto c2=parse(part,part.size());check(c2.valid&&c2.code==0xA&&c2.modules.empty()&&has(c2.problem,L"driver list")&&causedBy(c2,microsoft).confidence==Confidence::None,"driver list cut: the stop code still reads");
  const auto full=dump(true,0x124,{0,0xffff,0xbe000000,0x800400},T0,{},{},0,1);const auto f=parse(full,40ull<<30);
  check(f.valid&&f.code==0x124&&f.type==1&&has(f.problem,L"Complete memory dump")&&causedBy(f,microsoft).confidence==Confidence::None,"full MEMORY.DMP: header only");
  check(!parse(Bytes(100,0x41),100).valid&&has(parse(Bytes(100,0x41),100).problem,L"Not a Windows crash dump"),"not a dump");
 }
 {// The stop code table.
  bool complete=true;for(const auto& c:codes()){complete&=c.name&&*c.name&&c.plain&&*c.plain&&c.steps[0];for(const auto& d:codes())complete&=&c==&d||c.code!=d.code;}
  check(codes().size()>=40&&complete,"40+ codes, each explained with a step, no duplicates");
  check(lookup(0x1000007E)&&lookup(0x1000007E)->code==0x7E&&!lookup(0x12345)&&codeText(0xA)==L"IRQL_NOT_LESS_OR_EQUAL (0x0A)"&&codeText(0x12345)==L"(0x12345)","lookup and names");
  check(has(toolFor(Area::Storage,L""),L"Drive Health")&&has(toolFor(Area::Hardware,L""),L"WDIAG")&&has(toolFor(Area::Driver,L"foo.sys"),L"foo.sys"),"tools per area");
  check(core(L"watchdog.sys")&&windowsDriver(L"watchdog.sys")&&windowsDriver(L"Wdf01000.sys")&&windowsDriver(L"NTKRNLMP.EXE")&&!windowsDriver(L"igdkmdn64.sys")&&!windowsDriver(L"Netwtw10.sys"),"Windows drivers known without the file");
 }
 {// Event log: crashes whose dump was not kept.
  const auto l=parseBugcheck(L"0x0000000a (0xfffff80227ef7160, 0x0000000000000002, 0x0000000000000000, 0xfffff802a930a659)");
  check(l&&l->code==0xA&&l->params[0]==0xfffff80227ef7160ull&&l->params[1]==2&&l->params[3]==0xfffff802a930a659ull,"bug check text");
  check(!parseBugcheck(L"nothing here"),"no code, nothing");
  std::vector<Crash> list{crash(T0,0xA,L"x.sys")};list[0].path=L"C:\\Windows\\Minidump\\a.dmp";
  Logged same{T0+3*Minute,0xA,{},L""},byName{T0+90*Minute,0x50,{},L"C:\\Windows\\Minidump\\A.DMP"},lost{T0+2*Day,0x124,{},L""},power{T0+3*Day,0,{},L""};
  merge(list,{same,byName,lost,power});
  check(list.size()==3&&list[1].code==0x50&&list[0].code==0x124&&list[0].source==Source::LogOnly&&list[0].cause.confidence==Confidence::None&&list[2].code==0xA,"merge: matched entries not doubled, lost ones added, newest first");
 }
 {// Patterns.
  const auto none=[](const std::wstring&){return std::uint64_t{0};};
  const std::vector<Crash> same{crash(T0+5*Day,0xD1,L"Netwtw10.sys"),crash(T0+2*Day,0xD1,L"netwtw10.sys"),crash(T0+1*Day,0x3B,L"other.sys")};
  const auto p=patterns(same,[](const std::wstring& n){return lower(n)==L"netwtw10.sys"?T0-2*Day:0;});
  check(p.size()==3&&p[0]==L"Netwtw10.sys is named in 2 of 3 blue screens. Last named "+when(same.front().time).substr(0,10)+L"."&&has(p[1],L"DRIVER_IRQL_NOT_LESS_OR_EQUAL (0xD1) in 2 of 3")&&has(p[2],L"4 days before its first crash"),"patterns: driver, code, a driver changed before the first crash");
  const std::vector<Crash> mixed{crash(T0,0x1A,L"ntoskrnl.exe",Confidence::Low),crash(T0+Day,0x50,L"",Confidence::None),crash(T0+2*Day,0x124,L"",Confidence::None)};
  check(has(patterns(mixed,none)[0],L"3 different stop codes and no common driver"),"patterns: scattered codes point at memory");
  check(patterns({crash(T0,0x117,L"x",Confidence::High,Source::Live)},none)[0]==L"No blue screens; only live reports, which Windows recovered from."&&patterns({},none)[0]==L"No crashes recorded on this Windows.","patterns: live only, none");
 }
 {
  Logged power{T0,0xEF,{1},L"",41,1},shutdown{T0+1,0,{},L"",6008,2},wer{T0+Minute,0xEF,{1},L"MEMORY.DMP",1001,3};
  check(systemLog(L"F:\\Windows")==L"F:\\Windows\\System32\\winevt\\Logs\\System.evtx","offline System log");
  check(eventWarning(true,0,false).empty()&&has(eventWarning(true,ERROR_TIMEOUT,true),L"Partial")&&
        has(eventWarning(true,0,true),L"2,000")&&has(eventWarning(false,ERROR_ACCESS_DENIED,false),L"unavailable"),"event scan limits and partial reads");
  auto different=wer;different.params[0]=2;std::vector<Crash> separate;merge(separate,{power,different});
  check(separate.size()==2,"disagreeing stop parameters on nearby events");
  auto next=wer;next.time+=10*Minute;next.record=4;
  std::vector<Crash> rows;
  check(merge(rows,{next,wer,shutdown,power,wer})==0&&rows.size()==2&&has(rows.back().related,L"6008"),"restart grouping, duplicate record and reused MEMORY.DMP");
  check(merge(rows,{{T0,0,{},L"",41,10},shutdown})==1,"zero stop code is one restart");
  auto live=crash(T0,0xEF,L"x.sys");live.source=Source::Live;
  rows={live};merge(rows,{wer});check(rows.size()==2&&rows.front().cause.driver.empty(),"live report cannot supply a driver");
  live.source=Source::Dump;live.params[0]=2;rows={live};merge(rows,{wer});check(rows.size()==2,"incompatible parameters");
  live.params[0]=1;rows={live};merge(rows,{wer,next});check(rows.size()==2&&rows.front().source==Source::LogOnly,"one dump explains only one restart");
  check(resolvePath(L"C:\\Crash\\a.dmp",L"F:\\Windows",false)==L"F:\\Crash\\a.dmp"&&
   resolvePath(L"%SystemRoot%\\custom",L"F:\\Windows",false)==L"F:\\Windows\\custom"&&
   resolvePath(L"%SystemDrive%\\custom",L"F:\\Windows",false)==L"F:\\custom"&&
   resolvePath(L"D:\\custom",L"F:\\Windows",false,L'D')==L"F:\\custom"&&
   resolvePath(L"D:\\custom",L"F:\\Windows",false).empty()&&resolvePath(L"\\\\host\\custom",L"F:\\Windows",true).empty(),"offline and local path policy");
  check(has(openProblem(ERROR_FILE_NOT_FOUND),L"missing")&&has(openProblem(ERROR_ACCESS_DENIED),L"denied")&&
    has(parse({},0).problem,L"damaged")&&has(parse(Bytes(128),128).problem,L"unsupported"),"dump failure reasons");
 }
 {// Offline Windows folder: dumps, MEMORY.DMP and live reports found; readDump reads a written file back.
  wchar_t tmp[MAX_PATH];GetTempPathW(MAX_PATH,tmp);const std::wstring root=std::wstring(tmp)+L"waybsod-test-"+std::to_wstring(GetCurrentProcessId());
  for(const auto* sub:{L"",L"\\Minidump",L"\\LiveKernelReports",L"\\LiveKernelReports\\WATCHDOG"})CreateDirectoryW((root+sub).c_str(),nullptr);
  const auto write=[](const std::wstring& path,const Bytes& b){HANDLE h=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);DWORD n=0;WriteFile(h,b.data(),static_cast<DWORD>(b.size()),&n,nullptr);CloseHandle(h);};
  const auto b=dump(true,0xD1,{0,2,0,Ndis},T0,mods,{Wifi+4},Nt);write(root+L"\\Minidump\\010526-1-01.dmp",b);write(root+L"\\MEMORY.DMP",dump(true,0x124,{},T0,{},{},0,1));write(root+L"\\LiveKernelReports\\WATCHDOG\\w.dmp",dump(true,0x117,{},T0,{},{},0,2));
  CreateDirectoryW((root+L"\\Custom").c_str(),nullptr);write(root+L"\\Custom\\extra.dmp",b);
  check(dumpFiles(root,root+L"\\Custom").size()==4,"configured minidump directory");
  DeleteFileW((root+L"\\Custom\\extra.dmp").c_str());RemoveDirectoryW((root+L"\\Custom").c_str());
  const auto places=dumpFiles(root);std::size_t live=0;for(const auto& p:places)live+=p.live;
  check(places.size()==3&&live==1&&has(places[0].path,L"Minidump"),"offline folder: minidump, MEMORY.DMP and a live report");
  const auto d=readDump(places[0].path);check(d.valid&&d.modules.size()==5&&causedBy(d,microsoft).driver==L"Netwtw10.sys","readDump reads the triage part");
  std::wstring error;check(!readDump(root+L"\\missing.dmp",&error).valid&&!error.empty(),"a missing dump says so");
  for(const auto& p:places)DeleteFileW(p.path.c_str());for(const auto* sub:{L"\\LiveKernelReports\\WATCHDOG",L"\\LiveKernelReports",L"\\Minidump",L""})RemoveDirectoryW((root+sub).c_str());
 }
 {// Report.
  const auto b=dump(true,0xD1,{0,2,0,Ndis},T0,mods,{Nt+1,Ndis+1,Wifi+4},Nt);std::vector<Crash> list{fromDump(parse(b,b.size()),L"C:\\Windows\\Minidump\\a.dmp",false,microsoft)};
  list.front().path=LR"(C:)" LR"(\Users\Smith, Alice\Minidump\a.dmp)";
  list.front().problem=LR"(Source C:)" LR"(\Users\Smith, Alice\Minidump)";
  const auto r=report(list,patterns(list,nullptr),L"2026-12-02 10:00",2);
  check(has(r,L"Likely driver: "+datedDriver(list.front())+L" (confidence: High)")&&has(r,L"On the stack: ntoskrnl.exe > ndis.sys > Netwtw10.sys")&&has(r,L"Waymark: WayNet")&&has(r,L"2 restarts without a clean shutdown")&&has(r,L"What it means: A driver used")&&has(r,L"a.dmp")&&
   has(r,L"%USERPROFILE%")&&!has(r,L"Smith, Alice")&&!has(r,L"Windows folder:"),"shareable report");
 }
 if(failures)return 1;
 std::cout<<"PASS WayBSOD core: 64/32-bit dumps, damaged and header-only dumps, caused-by with confidence, stop code table, event log merge, patterns, offline folder, report\n";
 return 0;
}
