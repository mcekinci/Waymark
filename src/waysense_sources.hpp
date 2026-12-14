#pragma once
// WaySense's readers, all read-only and all on the worker thread:
//  - Processor: load and clock from the performance counters (as Task Manager shows them); temperature, per-core
//    temperature, package power and throttling through PawnIO when the technician installed it (wdiag_temps.hpp).
//  - Graphics: name and memory from DXGI; temperature, fan, power and clocks the driver reports to Windows (WDDM 2.4+);
//    load and memory in use from the GPU performance counters.
//  - Drives: temperature, wear, spare and hours from the drive's own health log (administrator).
//  - Battery: charge, rate, voltage, capacity and wear from the battery driver.
//  - Thermal zones: the ACPI zones Windows publishes (firmware values; some laptops report a fixed number).
//  - Motherboard chip and DDR5 modules: temperatures and fans through PawnIO's board and memory-bus modules, once
//    PawnIO is in use for the processor (waysense_board.hpp).
#include <windows.h>
#include <dxgi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <setupapi.h>
#include <batclass.h>
#include <winioctl.h>
#include <psapi.h>
#pragma comment(lib,"psapi.lib")
#include <cmath>
#include <map>
#include <string>
#include <vector>
#include "wdiag_temps.hpp"
#include "waysense_board.hpp"
#include "waysense_core.hpp"
#pragma comment(lib,"pdh.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"setupapi.lib")
namespace waysense {

inline std::wstring regText(HKEY root,const wchar_t* path,const wchar_t* value){
 wchar_t b[256]{};DWORD n=sizeof(b);if(RegGetValueW(root,path,value,RRF_RT_REG_SZ,nullptr,b,&n)!=ERROR_SUCCESS)return L"";
 std::wstring s=b;while(!s.empty()&&s.back()==L' ')s.pop_back();while(!s.empty()&&s.front()==L' ')s.erase(0,1);return s;}
inline bool same(const std::wstring& a,const std::wstring& b){return _wcsicmp(a.c_str(),b.c_str())==0;}
inline std::wstring lowered(std::wstring s){for(auto& c:s)c=static_cast<wchar_t>(towlower(c));return s;}

// One wildcard counter: every instance with valid data this sample.
struct Counter {
 PDH_HCOUNTER h=nullptr;
 bool add(PDH_HQUERY q,const wchar_t* path){return q&&PdhAddEnglishCounterW(q,path,0,&h)==ERROR_SUCCESS;}
 std::vector<std::pair<std::wstring,double>> values()const{
  std::vector<std::pair<std::wstring,double>> out;if(!h)return out;
  DWORD bytes=0,count=0;if(PdhGetFormattedCounterArrayW(h,PDH_FMT_DOUBLE|PDH_FMT_NOCAP100,&bytes,&count,nullptr)!=PDH_MORE_DATA||!bytes)return out;
  std::vector<BYTE> b(bytes);auto* items=reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(b.data());
  if(PdhGetFormattedCounterArrayW(h,PDH_FMT_DOUBLE|PDH_FMT_NOCAP100,&bytes,&count,items)!=ERROR_SUCCESS)return out;
  for(DWORD i=0;i<count;++i)if(items[i].FmtValue.CStatus==PDH_CSTATUS_VALID_DATA||items[i].FmtValue.CStatus==PDH_CSTATUS_NEW_DATA)out.emplace_back(items[i].szName,items[i].FmtValue.doubleValue);
  return out;}
};
inline std::wstring luidText(const LUID& l){wchar_t b[40];swprintf_s(b,L"luid_0x%08x_0x%08x",static_cast<unsigned>(l.HighPart),static_cast<unsigned>(l.LowPart));return b;}

// Each physical core's EfficiencyClass, in the same order as Sources numbers "Core N" (higher is faster on hybrid parts).
inline std::vector<unsigned char> coreClasses(){
 std::vector<unsigned char> out;DWORD bytes=0;GetLogicalProcessorInformationEx(RelationProcessorCore,nullptr,&bytes);std::vector<BYTE> b(bytes);
 if(bytes&&GetLogicalProcessorInformationEx(RelationProcessorCore,reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(b.data()),&bytes))
  for(DWORD at=0;at<bytes;){auto* p=reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(b.data()+at);if(p->Processor.GroupCount)out.push_back(p->Processor.EfficiencyClass);at+=p->Size;}
 return out;
}
struct Gpu {std::wstring group;LUID luid{};D3DKMT_HANDLE adapter=0;double dedicated=0;};
struct DriveInfo {int number=-1;std::wstring group;bool nvme=false;};
// Battery device interface class (GUID_DEVICE_BATTERY in batclass.h).
inline const GUID BatteryClass={0x72631e54,0x78A4,0x11d0,{0xbc,0xf7,0x00,0xaa,0x00,0xb7,0xb3,0x2a}};

class Sources {
 const bool reduced;
 FILETIME idleTime{},kernelTime{},userTime{};bool haveCpuTimes=false;
 PDH_HQUERY query=nullptr;Counter utility,performance,frequency,zones,engines,memory,shared,diskRead,diskWrite;
 std::wstring cpuGroup;
 temps::Processor cpu;board::Monitor boardSensors;bool pawnTried=false;ULONGLONG pawnRetry=0;pawnio::Gate gate;std::wstring pawnWhy;
 std::vector<GROUP_AFFINITY> coreTargets;
 std::map<std::wstring,std::size_t> physicalCore;
 std::map<unsigned long,std::wstring> driveGroups;
 double energyUnit=0;ULONG64 lastEnergy=0;LARGE_INTEGER lastEnergyAt{};bool haveEnergy=false;
 std::vector<Gpu> gpus;
 std::vector<Reading> driveCache;std::vector<std::wstring> driveMissing;ULONGLONG drivesAt=0;
public:
 bool wantPawn=false;std::wstring pawnFolder; // set by the window before the first tick
 explicit Sources(bool pe=false):reduced(pe){
  cpuGroup=L"CPU · "+[]{auto n=regText(HKEY_LOCAL_MACHINE,L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",L"ProcessorNameString");return n.empty()?std::wstring(L"Processor"):n;}();
  if(!reduced&&PdhOpenQueryW(nullptr,0,&query)==ERROR_SUCCESS){
   utility.add(query,L"\\Processor Information(*)\\% Processor Utility");performance.add(query,L"\\Processor Information(*)\\% Processor Performance");
   frequency.add(query,L"\\Processor Information(*)\\Processor Frequency");zones.add(query,L"\\Thermal Zone Information(*)\\Temperature");
   engines.add(query,L"\\GPU Engine(*)\\Utilization Percentage");memory.add(query,L"\\GPU Adapter Memory(*)\\Dedicated Usage");shared.add(query,L"\\GPU Adapter Memory(*)\\Shared Usage");
   diskRead.add(query,L"\\PhysicalDisk(*)\\Disk Read Bytes/sec");diskWrite.add(query,L"\\PhysicalDisk(*)\\Disk Write Bytes/sec");
   PdhCollectQueryData(query);}
  if(!reduced)findGpus();
  // One logical processor per physical core, for the per-core readout.
  DWORD bytes=0;GetLogicalProcessorInformationEx(RelationProcessorCore,nullptr,&bytes);std::vector<BYTE> b(bytes);
  if(bytes&&GetLogicalProcessorInformationEx(RelationProcessorCore,reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(b.data()),&bytes))
   for(DWORD at=0;at<bytes;){auto* p=reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(b.data()+at);
    for(WORD g=0;g<p->Processor.GroupCount;++g){
     const auto mask=p->Processor.GroupMask[g];
     for(unsigned bit=0;bit<sizeof(KAFFINITY)*8;++bit)if(mask.Mask&(KAFFINITY(1)<<bit))
      physicalCore[std::to_wstring(mask.Group)+L","+std::to_wstring(bit)]=coreTargets.size();
    }
    if(p->Processor.GroupCount){GROUP_AFFINITY one=p->Processor.GroupMask[0];for(unsigned bit=0;bit<sizeof(KAFFINITY)*8;++bit)if(one.Mask&(KAFFINITY(1)<<bit)){one.Mask=KAFFINITY(1)<<bit;break;}coreTargets.push_back(one);}
    at+=p->Size;}
 }
 ~Sources(){
  for(auto& g:gpus)if(g.adapter){D3DKMT_CLOSEADAPTER c{g.adapter};D3DKMTCloseAdapter(&c);}
  if(query)PdhCloseQuery(query);
  cpu.device.close();
  boardSensors.close();
  // Sources is constructed and destroyed on the sampling thread.
  gate.release();
 }
 Sources(const Sources&)=delete;Sources& operator=(const Sources&)=delete;
 bool pawnReady()const{return cpu.ready;}
 void retryPawn(){if(!cpu.ready){pawnTried=false;pawnRetry=0;}}
 // What is not shown and why, for the window's note and the report.
 std::vector<std::wstring> missing()const{
  std::vector<std::wstring> m;
  if(!cpu.ready&&(!reduced||wantPawn))m.push_back(L"Processor temperature, power and throttling: "+(pawnWhy.empty()?std::wstring(L"PawnIO is not in use"):pawnWhy));
  for(const auto& d:driveMissing)m.push_back(d);
  if(cpu.ready){
   const auto boardNotes=boardSensors.missing();
   m.insert(m.end(),boardNotes.begin(),boardNotes.end());
  }
  else if(!reduced)m.push_back(L"Fans, motherboard and memory temperatures: need PawnIO, like the processor temperature (graphics card fans show when the card reports them)");
  return m;}

 std::vector<Reading> tick(){
  std::vector<Reading> out;
  if(query)PdhCollectQueryData(query);
  processor(out);if(reduced)basicLoad(out);else graphics(out);
  if(GetTickCount64()-drivesAt>=5000||!drivesAt){drivesAt=GetTickCount64();readDrives();}
  out.insert(out.end(),driveCache.begin(),driveCache.end());
  diskActivity(out,diskRead,L"Read activity");diskActivity(out,diskWrite,L"Write activity");
  if(cpu.ready)boardSensors.read(out);
  battery(out);system(out);if(!reduced)thermalZones(out);
  return out;}

private:
 void basicLoad(std::vector<Reading>& out){
  FILETIME idle{},kernel{},user{};
  if(!GetSystemTimes(&idle,&kernel,&user))return;
  const auto ticks=[](FILETIME time){return (ULONGLONG(time.dwHighDateTime)<<32)|time.dwLowDateTime;};
  if(haveCpuTimes){
   const auto idleDelta=ticks(idle)-ticks(idleTime);
   const auto total=ticks(kernel)-ticks(kernelTime)+ticks(user)-ticks(userTime);
   if(total&&idleDelta<=total)push(out,cpuGroup,L"Load (total)",Kind::Load,100.0*double(total-idleDelta)/double(total));
  }
  idleTime=idle;kernelTime=kernel;userTime=user;haveCpuTimes=true;
 }
 static void push(std::vector<Reading>& out,const std::wstring& g,const wchar_t* n,Kind k,double v,Limit l={}){Reading r;r.group=g;r.name=n;r.kind=k;r.value=v;r.limit=l;out.push_back(std::move(r));}

 void startPawn(){
  pawnTried=true;
  if(!wantPawn){pawnWhy=pawnio::present()?L"PawnIO is installed; the preview does not use it":L"PawnIO is not installed";return;}
  if(gate.acquire(0)!=WAIT_OBJECT_0){pawnWhy=L"PawnIO is busy (WDIAG diagnostics or PawnIO cleanup); WaySense tries again shortly";pawnTried=false;return;}
  if(!cpu.start(pawnFolder)){cpu.device.close();pawnWhy=cpu.why;gate.release();return;}
  pawnWhy.clear();ULONG64 v=0;
  if(!boardSensors.running())boardSensors.start(pawnFolder,cpu.kind);
  if(cpu.kind==temps::Intel&&cpu.device.msr(0x606,v))energyUnit=std::ldexp(1.0,-static_cast<int>((v>>8)&0x1F));
  else if(cpu.kind==temps::Amd&&cpu.device.msr(0xC0010299,v))energyUnit=std::ldexp(1.0,-static_cast<int>((v>>8)&0x1F));
 }
 void processor(std::vector<Reading>& out){
  if((!reduced||wantPawn)&&!pawnTried&&(GetTickCount64()-pawnRetry>=5000||!pawnRetry)){pawnRetry=GetTickCount64();startPawn();}
  if(cpu.ready){
   int c=0;bool hot=false;
   if(cpu.read(c,hot))push(out,cpuGroup,L"Package temperature",Kind::Temperature,c,cpuLimit(cpu.limit));
   if(cpu.kind==temps::Intel){
    std::vector<int> cores;cpu.cores(cores,coreTargets,coreTargets.size());
    for(size_t i=0;i<cores.size();++i)if(cores[i]>0){const auto n=L"Core "+std::to_wstring(i+1)+L" temperature";push(out,cpuGroup,n.c_str(),Kind::Temperature,cores[i],cpuLimit(cpu.limit));}
    ULONG64 s=0;if(cpu.device.msr(0x1B1,s)){
     push(out,cpuGroup,L"Throttling for heat",Kind::Flag,hot?1.0:0.0,Throttle);
     push(out,cpuGroup,L"Held back by power limit",Kind::Flag,(s>>10&1)?1.0:0.0,Throttle);
     push(out,cpuGroup,L"External thermal limit",Kind::Flag,(s>>2&1)?1.0:0.0,Throttle);
    }
   }
   ULONG64 e=0;LARGE_INTEGER now{},hz{};QueryPerformanceCounter(&now);QueryPerformanceFrequency(&hz);
   if(energyUnit>0&&cpu.device.msr(cpu.kind==temps::Intel?0x611u:0xC001029Bu,e)){
    e&=0xFFFFFFFFull;
    if(haveEnergy){const double dt=static_cast<double>(now.QuadPart-lastEnergyAt.QuadPart)/static_cast<double>(hz.QuadPart);const ULONG64 d=(e-lastEnergy)&0xFFFFFFFFull;
     if(dt>0.2)push(out,cpuGroup,L"Package power",Kind::Power,static_cast<double>(d)*energyUnit/dt);}
    lastEnergy=e;lastEnergyAt=now;haveEnergy=true;}
  }
  std::vector<std::pair<double,unsigned>> loads(coreTargets.size()),clocks(coreTargets.size());
  const auto addCore=[&](auto& readings,const std::wstring& thread,double value){
   const auto found=physicalCore.find(thread);if(found==physicalCore.end())return;
   auto& core=readings[found->second];core.first+=value;++core.second;
  };
  // Load and clock, per logical processor ("0,3") and in total ("_Total").
  std::map<std::wstring,double> base;for(const auto& [n,v]:frequency.values())base[n]=v;
  double fastest=0,busiest=0;bool any=false;
  for(const auto& [n,v]:performance.values()){const auto f=base.find(n);if(f==base.end())continue;const double mhz=f->second*v/100.0;
   if(same(n,L"_Total"))push(out,cpuGroup,L"Clock (average)",Kind::Clock,mhz);else if(n.find(L"_Total")==std::wstring::npos){fastest=(std::max)(fastest,mhz);any=true;addCore(clocks,n,mhz);}}
  if(any)push(out,cpuGroup,L"Clock (fastest thread)",Kind::Clock,fastest);
  any=false;
  for(const auto& [n,v]:utility.values()){const double load=(std::min)(v,100.0);
   if(same(n,L"_Total"))push(out,cpuGroup,L"Load (total)",Kind::Load,load);else if(n.find(L"_Total")==std::wstring::npos){busiest=(std::max)(busiest,load);any=true;addCore(loads,n,load);}}
  if(any)push(out,cpuGroup,L"Load (busiest thread)",Kind::Load,busiest);
  for(std::size_t i=0;i<coreTargets.size();++i){
   const auto label=L"Core "+std::to_wstring(i+1);
   if(loads[i].second)push(out,cpuGroup,(label+L" load").c_str(),Kind::Load,loads[i].first/loads[i].second);
   if(clocks[i].second)push(out,cpuGroup,(label+L" clock").c_str(),Kind::Clock,clocks[i].first/clocks[i].second);
  }
 }

 void findGpus(){
  IDXGIFactory1* factory=nullptr;if(FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1),reinterpret_cast<void**>(&factory))))return;
  IDXGIAdapter1* a=nullptr;
  for(UINT i=0;SUCCEEDED(factory->EnumAdapters1(i,&a));++i){
   DXGI_ADAPTER_DESC1 d{};const bool ok=SUCCEEDED(a->GetDesc1(&d));a->Release();if(!ok||(d.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))continue;
   bool seen=false;for(const auto& g:gpus)seen=seen||(g.luid.LowPart==d.AdapterLuid.LowPart&&g.luid.HighPart==d.AdapterLuid.HighPart);if(seen)continue; // one adapter, several outputs
   Gpu g;g.group=L"GPU · "+std::wstring(d.Description);g.luid=d.AdapterLuid;g.dedicated=static_cast<double>(d.DedicatedVideoMemory);
   if(std::any_of(gpus.begin(),gpus.end(),[&](const Gpu& other){return other.group==g.group;}))g.group+=L" (adapter "+std::to_wstring(i+1)+L")";
   D3DKMT_OPENADAPTERFROMLUID open{};open.AdapterLuid=d.AdapterLuid;if(D3DKMTOpenAdapterFromLuid(&open)==0)g.adapter=open.hAdapter;
   gpus.push_back(std::move(g));}
  factory->Release();
 }
 void graphics(std::vector<Reading>& out){
  const auto busy=engines.values();const auto used=memory.values();const auto sharedUsed=shared.values();
  for(const auto& g:gpus){
   if(g.adapter){
    D3DKMT_ADAPTER_PERFDATA p{};D3DKMT_QUERYADAPTERINFO q{};q.hAdapter=g.adapter;q.Type=KMTQAITYPE_ADAPTERPERFDATA;q.pPrivateDriverData=&p;q.PrivateDriverDataSize=sizeof(p);
    if(D3DKMTQueryAdapterInfo(&q)==0){
     if(p.Temperature>0&&p.Temperature<1500)push(out,g.group,L"Temperature",Kind::Temperature,p.Temperature/10.0,GpuTemperature);
     if(p.FanRPM>0&&p.FanRPM<20000)push(out,g.group,L"Fan",Kind::Fan,p.FanRPM);
     if(p.Power>0&&p.Power<=2000)push(out,g.group,L"Power (of its limit)",Kind::Percent,p.Power/10.0);
     if(p.MemoryFrequency>0)push(out,g.group,L"Memory clock",Kind::Clock,static_cast<double>(p.MemoryFrequency)/1e6);}
    D3DKMT_NODE_PERFDATA n{};n.NodeOrdinal=0;q.Type=KMTQAITYPE_NODEPERFDATA;q.pPrivateDriverData=&n;q.PrivateDriverDataSize=sizeof(n);
    if(D3DKMTQueryAdapterInfo(&q)==0&&n.Frequency>0)push(out,g.group,L"Core clock",Kind::Clock,static_cast<double>(n.Frequency)/1e6);
   }
   // Load as Task Manager shows it: the busiest engine, each engine summed over the processes using it.
   const auto id=luidText(g.luid)+L"_phys_";std::map<std::wstring,double> engine;
   for(const auto& [name,v]:busy){const auto n=lowered(name);const auto luid=n.find(id);
    if(luid==std::wstring::npos||!luid||n[luid-1]!=L'_')continue;
    const auto physical=luid+id.size();const auto at=n.find(L"_eng_",physical);if(at==std::wstring::npos)continue;
    const auto end=n.find(L'_',at+5);engine[n.substr(physical,end-physical)]+=v;}
   if(!engine.empty()){double top=0;for(const auto& e:engine)top=(std::max)(top,e.second);push(out,g.group,L"Load",Kind::Load,(std::min)(top,100.0));}
   // A graphics card uses its own memory; an integrated one (little or no dedicated memory) borrows system memory.
   const bool integrated=g.dedicated<512.0*1024*1024;
   double bytes=0;bool haveMemory=false;
   for(const auto& [n,v]:integrated?sharedUsed:used)if(lowered(n).rfind(id,0)==0){bytes+=v;haveMemory=true;}
   if(haveMemory)push(out,g.group,integrated?L"Memory in use (shared)":L"Memory in use",Kind::Bytes,bytes);
   if(!integrated)push(out,g.group,L"Memory (on the card)",Kind::Bytes,g.dedicated);
  }
 }

 void diskActivity(std::vector<Reading>& out,const Counter& counter,const wchar_t* label){
  for(const auto& [name,value]:counter.values()){
   if(name.empty()||name.front()<L'0'||name.front()>L'9'||value<0.0)continue;
   const auto n=wcstoul(name.c_str(),nullptr,10);
   const auto found=driveGroups.find(n);
   push(out,found!=driveGroups.end()?found->second:L"Drive "+std::to_wstring(n),label,Kind::Throughput,value);
  }
 }

 void system(std::vector<Reading>& out){
  MEMORYSTATUSEX physical{};physical.dwLength=sizeof(physical);
  if(GlobalMemoryStatusEx(&physical))push(out,L"System",L"Memory in use",Kind::Bytes,static_cast<double>(physical.ullTotalPhys-physical.ullAvailPhys));
  PERFORMANCE_INFORMATION commit{};
  if(GetPerformanceInfo(&commit,sizeof(commit))){
   push(out,L"System",L"Memory committed",Kind::Bytes,static_cast<double>(commit.CommitTotal)*static_cast<double>(commit.PageSize));
   push(out,L"System",L"Commit limit",Kind::Bytes,static_cast<double>(commit.CommitLimit)*static_cast<double>(commit.PageSize));
  }
  SYSTEM_POWER_STATUS status{};
  if(GetSystemPowerStatus(&status)){
   if(status.ACLineStatus<=1)push(out,L"System",L"On mains power",Kind::Flag,status.ACLineStatus?1.0:0.0);
   if(status.BatteryFlag!=255&&!(status.BatteryFlag&128)&&status.BatteryLifePercent<=100&&!std::any_of(out.begin(),out.end(),[](const auto& r){return r.group.rfind(L"Battery",0)==0&&r.name==L"Charge";}))
    push(out,L"Battery",L"Charge",Kind::Percent,status.BatteryLifePercent);
   if(status.BatteryLifeTime!=DWORD(-1)&&!std::any_of(out.begin(),out.end(),[](const auto& r){return r.group.rfind(L"Battery",0)==0&&r.name==L"Time left";}))push(out,L"Battery",L"Time left",Kind::Duration,status.BatteryLifeTime);
  }
 }

 void readDrives(){
  driveCache.clear();driveMissing.clear();driveGroups.clear();bool denied=false,silent=false;unsigned char log[512];
  for(int n=0;n<32;++n){
   const auto path=L"\\\\.\\PhysicalDrive"+std::to_wstring(n);
   HANDLE probe=CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(probe==INVALID_HANDLE_VALUE)continue;
   std::wstring model;bool nvme=false;
   STORAGE_PROPERTY_QUERY sq{};sq.PropertyId=StorageDeviceProperty;sq.QueryType=PropertyStandardQuery;std::vector<BYTE> d(1024);DWORD got=0;
   if(DeviceIoControl(probe,IOCTL_STORAGE_QUERY_PROPERTY,&sq,sizeof(sq),d.data(),DWORD(d.size()),&got,nullptr)&&got>=sizeof(STORAGE_DEVICE_DESCRIPTOR)){
    const auto* sd=reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(d.data());nvme=sd->BusType==BusTypeNvme;
    if(sd->BusType==BusTypeUsb||sd->BusType==BusTypeSd||sd->BusType==BusTypeMmc){CloseHandle(probe);continue;} // USB bridges and cards rarely answer
    if(sd->ProductIdOffset&&sd->ProductIdOffset<got)for(const char* c=reinterpret_cast<const char*>(d.data()+sd->ProductIdOffset);c<reinterpret_cast<const char*>(d.data()+got)&&*c;++c)model+=static_cast<wchar_t>(static_cast<unsigned char>(*c));}
   while(!model.empty()&&model.back()==L' ')model.pop_back();
   const auto group=L"Drive "+std::to_wstring(n)+L" · "+(model.empty()?std::wstring(L"Disk"):model);
   driveGroups[static_cast<unsigned long>(n)]=group;
   const auto limit=nvme?NvmeTemperature:AtaTemperature;
   double temperature=-1.0;
   alignas(STORAGE_TEMPERATURE_DATA_DESCRIPTOR) BYTE thermal[1024]{};
   sq.PropertyId=StorageDeviceTemperatureProperty;
   if(DeviceIoControl(probe,IOCTL_STORAGE_QUERY_PROPERTY,&sq,sizeof(sq),thermal,sizeof(thermal),&got,nullptr)
      &&got>=sizeof(STORAGE_TEMPERATURE_DATA_DESCRIPTOR)){
    const auto* data=reinterpret_cast<const STORAGE_TEMPERATURE_DATA_DESCRIPTOR*>(thermal);
    if(data->InfoCount&&data->TemperatureInfo[0].Temperature>0&&data->TemperatureInfo[0].Temperature<120)
     temperature=data->TemperatureInfo[0].Temperature;
   }
   CloseHandle(probe);
   if(temperature>0)push(driveCache,group,L"Temperature",Kind::Temperature,temperature,limit);
   HANDLE h=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
   if(h==INVALID_HANDLE_VALUE){denied=denied||GetLastError()==ERROR_ACCESS_DENIED;continue;}
   drive_health::Verdict v;
   if(nvme){if(drive_health::nvmeLog(h,2,log,sizeof(log)))v=drive_health::judgeNvme(log);}
   else{std::vector<BYTE> a(512);if(drive_health::smartRead(h,READ_ATTRIBUTES,0,1,a.data()))v=drive_health::judgeAta(-1,a.data());else if(drive_health::nvmeLog(h,2,log,sizeof(log))){v=drive_health::judgeNvme(log);nvme=true;}}
   CloseHandle(h);
   if(!drive_health::hasFigures(v)){silent=true;continue;}
   if(temperature<0&&v.celsius>0&&v.celsius<120)push(driveCache,group,L"Temperature",Kind::Temperature,v.celsius,nvme?NvmeTemperature:AtaTemperature);
   if(v.used>=0)push(driveCache,group,L"Life used",Kind::Percent,v.used,LifeUsed);
   if(v.spare>=0)push(driveCache,group,L"Spare blocks left",Kind::Percent,v.spare,v.spareThreshold>0?Limit{static_cast<double>(v.spareThreshold+10),static_cast<double>(v.spareThreshold),true}:Limit{});
   if(v.hours>=0)push(driveCache,group,L"Powered on",Kind::Hours,static_cast<double>(v.hours));
  }
  if(denied)driveMissing.push_back(L"Drives: reading their health log needs administrator");
  if(silent)driveMissing.push_back(L"Some drives: the drive or its adapter did not return health data (RAID/RST often blocks it)");
 }

 void battery(std::vector<Reading>& out){
  HDEVINFO set=SetupDiGetClassDevsW(&BatteryClass,nullptr,nullptr,DIGCF_PRESENT|DIGCF_DEVICEINTERFACE);if(set==INVALID_HANDLE_VALUE)return;
  SP_DEVICE_INTERFACE_DATA item{sizeof(item)};
  for(DWORD i=0;i<8&&SetupDiEnumDeviceInterfaces(set,nullptr,&BatteryClass,i,&item);++i){
   DWORD need=0;SetupDiGetDeviceInterfaceDetailW(set,&item,nullptr,0,&need,nullptr);if(!need)continue;
   std::vector<BYTE> b(need);auto* detail=reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(b.data());detail->cbSize=sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
   if(!SetupDiGetDeviceInterfaceDetailW(set,&item,detail,need,nullptr,nullptr))continue;
   HANDLE h=CreateFileW(detail->DevicePath,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);if(h==INVALID_HANDLE_VALUE)continue;
   DWORD wait=0,got=0;BATTERY_QUERY_INFORMATION bq{};
   if(DeviceIoControl(h,IOCTL_BATTERY_QUERY_TAG,&wait,sizeof(wait),&bq.BatteryTag,sizeof(bq.BatteryTag),&got,nullptr)&&bq.BatteryTag){
    BATTERY_INFORMATION info{};bq.InformationLevel=BatteryInformation;
    const bool haveInfo=DeviceIoControl(h,IOCTL_BATTERY_QUERY_INFORMATION,&bq,sizeof(bq),&info,sizeof(info),&got,nullptr)!=FALSE;
    wchar_t name[128]{};bq.InformationLevel=BatteryDeviceName;DeviceIoControl(h,IOCTL_BATTERY_QUERY_INFORMATION,&bq,sizeof(bq),name,sizeof(name)-sizeof(wchar_t),&got,nullptr);
    const std::wstring group=std::wstring(L"Battery")+(i?L" "+std::to_wstring(i+1):L"")+(name[0]?L" · "+std::wstring(name):L"");
    BATTERY_WAIT_STATUS ws{};ws.BatteryTag=bq.BatteryTag;BATTERY_STATUS st{};
    const bool relative=haveInfo&&(info.Capabilities&BATTERY_CAPACITY_RELATIVE);
    if(DeviceIoControl(h,IOCTL_BATTERY_QUERY_STATUS,&ws,sizeof(ws),&st,sizeof(st),&got,nullptr)){
     if(haveInfo&&info.FullChargedCapacity&&info.FullChargedCapacity!=BATTERY_UNKNOWN_CAPACITY&&st.Capacity!=BATTERY_UNKNOWN_CAPACITY)push(out,group,L"Charge",Kind::Percent,(std::min)(100.0,100.0*st.Capacity/info.FullChargedCapacity));
     if(haveInfo&&!relative&&st.Rate!=static_cast<LONG>(BATTERY_UNKNOWN_RATE))push(out,group,L"Charge rate",Kind::Rate,st.Rate/1000.0);
     if(st.Voltage!=BATTERY_UNKNOWN_VOLTAGE&&st.Voltage)push(out,group,L"Voltage",Kind::Voltage,st.Voltage/1000.0);
    }
    ULONG estimate=0;bq.InformationLevel=BatteryEstimatedTime;
    if(DeviceIoControl(h,IOCTL_BATTERY_QUERY_INFORMATION,&bq,sizeof(bq),&estimate,sizeof(estimate),&got,nullptr)&&estimate!=BATTERY_UNKNOWN_TIME)
     push(out,group,L"Time left",Kind::Duration,estimate);
    if(haveInfo&&!relative){
     const bool full=info.FullChargedCapacity&&info.FullChargedCapacity!=BATTERY_UNKNOWN_CAPACITY;
     const bool design=info.DesignedCapacity&&info.DesignedCapacity!=BATTERY_UNKNOWN_CAPACITY;
     if(full)push(out,group,L"Full charge capacity",Kind::Energy,info.FullChargedCapacity/1000.0);
     if(design)push(out,group,L"Design capacity",Kind::Energy,info.DesignedCapacity/1000.0);
     if(design&&full)push(out,group,L"Battery health",Kind::Percent,(std::min)(100.0,100.0*info.FullChargedCapacity/info.DesignedCapacity),BatteryHealth);}
    if(haveInfo&&info.CycleCount)push(out,group,L"Charge cycles",Kind::Count,info.CycleCount);
   }
   CloseHandle(h);}
  SetupDiDestroyDeviceInfoList(set);
 }

 void thermalZones(std::vector<Reading>& out){
  for(const auto& [n,k]:zones.values()){const double c=k-273.15;if(c<=0||c>=150)continue;
   std::wstring name=n;if(const auto dot=name.find_last_of(L'.');dot!=std::wstring::npos)name=name.substr(dot+1);
   Reading r;r.group=L"Thermal zones (firmware)";r.name=name;r.kind=Kind::Temperature;r.value=c;r.limit=ZoneTemperature;out.push_back(std::move(r));}
 }
};
}
