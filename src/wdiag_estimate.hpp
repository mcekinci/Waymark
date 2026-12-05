#pragma once
// Estimates use the same physical-disk inventory as Storage. Drive speed and firmware times are approximate.
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
#include "face_original_diagnostics_runtime.hpp"

namespace wdiag {
enum class DiskProtocol {Other,Ata,Nvme};
struct DiskFacts {uint64_t bytes;DiskProtocol protocol;bool ssd=false;};
constexpr uint64_t QuickReadBytes=1ull<<30;
std::vector<DiskFacts> readDisks(); // Protocol probing for elevated storage estimates.
struct Facts {unsigned cores=4;double ramGb=8;std::vector<DiskFacts> disks;double diskMbPerSec=150;};
inline Facts readFacts(std::vector<DiskFacts> disks={}){Facts f;
 SYSTEM_INFO si{};GetNativeSystemInfo(&si);f.cores=(std::max<unsigned>)(1,si.dwNumberOfProcessors);
 MEMORYSTATUSEX m{sizeof(m)};if(GlobalMemoryStatusEx(&m))f.ramGb=double(m.ullTotalPhys)/(1024.0*1024*1024);
 f.disks=std::move(disks);return f;}
inline double storageSeconds(const Facts& f,bool thorough){
 if(f.disks.empty())return 0;
 double ataShort=0,nvmeShort=0,ataExtended=0,nvmeExtended=0,conveyance=0,linear=0,seek=0,zones=0;
 const double speed=(std::max)(1.0,f.diskMbPerSec)*1e6;
 // ATA and NVMe self-tests are separate stages. Disks within a stage run in parallel.
 for(const auto& disk:f.disks){
  const double fullRead=double(disk.bytes)/speed;
  linear=(std::max)(linear,thorough?fullRead:(std::min)(fullRead,double(QuickReadBytes)/speed));
  if(disk.bytes>=8192)seek=(std::max)(seek,disk.ssd?0.0002:0.01);
  zones=(std::max)(zones,(std::min)(fullRead,double(640ull<<20)/speed));
  if(disk.protocol==DiskProtocol::Ata){
   ataShort=120;conveyance=120;
   ataExtended=(std::max)({ataExtended,600.0,fullRead});
  }else if(disk.protocol==DiskProtocol::Nvme){
   nvmeShort=120;
   nvmeExtended=(std::max)({nvmeExtended,600.0,(std::min)(4*3600.0,fullRead)});
  }
 }
 // Allow ten seconds for health and targeted reads. Each seek stage uses the slowest drive's assumed latency.
 const double common=10+ataShort+nvmeShort+linear;
 return thorough?common+ataExtended+nvmeExtended+conveyance+15000*seek+zones:common+2000*seek;
}
inline double seconds(face::ProfileId id,const Facts& f){using P=face::ProfileId;
 switch(id){
 case P::CpuQuick:return 20+2.0*f.cores;
 case P::CpuThorough:return 120+15.0*f.cores;
 case P::RamQuick:return 25+1.5*f.ramGb;
 case P::RamThorough:return 60+11*0.5*f.ramGb*1.6; // 11 patterns over half of memory
 case P::HddQuick:return storageSeconds(f,false);
 case P::HddThorough:return storageSeconds(f,true);
 case P::BatteryCheck:return 30;
 case P::BurnThermal:return 900;
 case P::BurnHour:return 3600;
 case P::Burn4Hours:return 4*3600;
 case P::Burn8Hours:return 8*3600;
 default:return 60;}}
// What a run will really cost: disk batches report Skipped without administrator rights, so they add no time.
inline bool skipped(face::ProfileId id,bool elevated){return !elevated&&(id==face::ProfileId::HddQuick||id==face::ProfileId::HddThorough);}
inline double planSeconds(face::ProfileId id,const Facts& f,bool elevated){return skipped(id,elevated)?0:seconds(id,f);}
// "under a minute", "about 4 min", "about 1 h 20 min"
inline std::wstring text(double s){if(s<60)return L"under a minute";const long m=long((s+30)/60);if(m<60)return L"about "+std::to_wstring(m)+L" min";
 const long h=m/60,r=m%60;return L"about "+std::to_wstring(h)+L" h"+(r?L" "+std::to_wstring(r)+L" min":L"");}
}
