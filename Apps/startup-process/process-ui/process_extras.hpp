#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <string>
#include <vector>
#include "process_verdicts.hpp"
// Readings WayMon adds beside the process sampler: GPU use and memory per process (PDH, no driver), network
// connections and listening ports per process (IP helper tables), leak counters and not-responding windows per process,
// memory and disk pressure for the whole PC (PDH), and the trust of a program file (Authenticode, embedded or catalog).
// Every reading says whether it was read; nothing unread is ever shown as zero.
namespace processes_ui::extras {
struct Gpu {double engine3d=0.0,video=0.0,copy=0.0,other=0.0;double busiest()const{double v=engine3d;for(double e:{video,copy,other})v=v>e?v:e;return v;}};
struct Net {int established=0,listening=0;std::vector<unsigned short> ports;};
// Per process, -1 when it could not be read (protected processes).
struct Counts {double handles=-1.0,gdi=-1.0,user=-1.0,privateMB=-1.0;};
// Whole PC: pages read from the pagefile per second, disk busy %, average disk transfer in ms; -1 when not read.
struct Pressure {double pagesIn=-1.0,diskBusy=-1.0,diskMs=-1.0;};
// One program's crash history in the Application log (see verdicts::CrashDays): crashes, the module they happened in most
// often, and closes after it stopped responding.
struct Crashes {int crashes=0,hangs=0;std::wstring module;};
// windows: processes with a visible top-level window, true when one of them is marked not responding.
// crashes: by lower-case program file name ("chrome.exe"), including programs that are not running.
// services: running services by the process that hosts them, as their short names ("Dhcp, EventLog").
struct Reading {bool gpuRead=false,netRead=false,windowsRead=false,crashesRead=false,servicesRead=false;std::map<DWORD,std::wstring> services;std::map<DWORD,Gpu> gpu;std::map<DWORD,Net> net;std::map<DWORD,Counts> counts;std::map<DWORD,bool> windows;std::set<DWORD> suspended;Pressure pressure;std::map<std::wstring,Crashes> crashes;};
enum class NetworkSource {Unavailable,Sampler,PhysicalAdapters};
struct Octets {std::uint64_t rx=0,tx=0;};
struct NetworkCounters {
 NetworkSource source=NetworkSource::Unavailable;
 std::uint64_t at=0;
 std::map<std::uint64_t,Octets> adapters;
};
inline std::optional<std::pair<double,double>> networkRate(const NetworkCounters& before,const NetworkCounters& after,std::uint64_t maxGap){
 if(after.source==NetworkSource::Unavailable||before.source!=after.source||after.at<=before.at||after.at-before.at>maxGap||before.adapters.size()!=after.adapters.size())return {};
 double rx=0.0,tx=0.0;
 for(const auto& [id,counters]:after.adapters){
  const auto prev=before.adapters.find(id);
  if(prev==before.adapters.end()||counters.rx<prev->second.rx||counters.tx<prev->second.tx)return {};
  rx+=static_cast<double>(counters.rx-prev->second.rx);tx+=static_cast<double>(counters.tx-prev->second.tx);
 }
 const double perSecond=1000.0/static_cast<double>(after.at-before.at);
 return std::pair<double,double>{rx*perSecond,tx*perSecond};
}
NetworkCounters readAdapters();
// "pid_1234_luid_0x0_0x1_phys_0_eng_3_engtype_VideoDecode" -> pid 1234, engine type "VideoDecode".
bool parseInstance(const std::wstring& instance,DWORD& pid,std::wstring& engine);
void addEngine(Gpu& gpu,const std::wstring& engine,double percent);
void readCounts(Reading& out);
void readWindows(Reading& out);
// Running services and their host process (Service Control Manager; no administrator rights needed).
void readServices(Reading& out);
// Reads the Application log (no administrator rights needed); false when it cannot be queried. At most 2,000 events.
bool readCrashes(std::map<std::wstring,Crashes>& out);
class Reader {struct State;State* state_=nullptr;public:Reader();~Reader();Reader(const Reader&)=delete;Reader& operator=(const Reader&)=delete;Reading read();};
std::wstring runtimeDigest(const std::wstring& path);
bool matchesRuntimeFile(const std::wstring& root,const std::wstring& path,const std::wstring& relative,const std::wstring& digest);
verdicts::Trust trust(const std::wstring& path);
}
