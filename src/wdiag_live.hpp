#pragma once
// What the running test is doing right now: written by the test workers with relaxed atomics, read by the screen.
// Nothing here decides a result, and nothing is animated that a worker did not report.
#include <windows.h>
#include <atomic>
#include <algorithm>
#include <cstdint>
#include <cstddef>
#include <vector>
namespace wdiag_live {
constexpr size_t MaxLanes=256,MapCells=256; // a lane is a logical processor, a memory block or a disk
enum class Kind {None,Cpu,Memory,Storage};
enum Lane {Waiting,Active,Finished,NotLoaded,Faulted};
enum Cell {Untouched,Read,Bad};
struct State {
 std::atomic<Kind> kind{Kind::None};
 std::atomic<size_t> lanes{0};
 std::atomic<uint64_t> checks{0},bytes{0};
 std::atomic<const wchar_t*> phase{nullptr}; // a quiet part of the test, named
 std::atomic<unsigned> mhz{0};
 std::atomic<ULONGLONG> began{0},budget{0}; // budget: how long this test runs, 0 when it is not timed
 std::atomic<uint64_t> ticks[MaxLanes]{};
 std::atomic<int> lane[MaxLanes]{};
 std::atomic<unsigned> position[MaxLanes]{}; // memory: 0..1000 writing, 1000..2000 checking
 std::atomic<unsigned char> map[MapCells]{}; // storage: the disks share the map equally
 std::atomic<int> cpu{-1},gpu{-1},drive{-1}; // degrees C, -1 when not read
 std::atomic<signed char> heat[MaxLanes]{}; // per logical processor, C; 0 when not read

 void begin(Kind what,size_t count,ULONGLONG milliseconds=0){
  kind=Kind::None;count=(std::min)(count,MaxLanes);
  for(size_t i=0;i<MaxLanes;++i){ticks[i]=0;lane[i]=Waiting;position[i]=0;heat[i]=0;}
  for(auto& cell:map)cell=Untouched;
  checks=0;bytes=0;phase=nullptr;mhz=0;lanes=count;budget=milliseconds;began=GetTickCount64();kind=what;}
 void end(){kind=Kind::None;lanes=0;budget=0;phase=nullptr;mhz=0;} // temperatures stay: the reader runs between tests too
 void temperatures(int processor,int graphics,int disks){cpu=processor;gpu=graphics;drive=disks;}
 void coreTemperatures(const std::vector<int>& values){
  for(size_t i=0;i<values.size()&&i<MaxLanes;++i)heat[i]=static_cast<signed char>((std::clamp)(values[i],0,127));
 }
 void set(size_t i,Lane value){if(i<MaxLanes)lane[i].store(value,std::memory_order_relaxed);}
 void verified(size_t i){if(i<MaxLanes)ticks[i].fetch_add(1,std::memory_order_relaxed);checks.fetch_add(1,std::memory_order_relaxed);}
 void moved(size_t i,unsigned at,uint64_t amount){
  if(i<MaxLanes){ticks[i].fetch_add(1,std::memory_order_relaxed);position[i].store((std::min)(at,2000u),std::memory_order_relaxed);}
  bytes.fetch_add(amount,std::memory_order_relaxed);}
 void scanned(size_t disk,uint64_t offset,uint64_t size,uint64_t amount,bool bad){
  const size_t disks=(std::max<size_t>)(1,lanes.load(std::memory_order_relaxed)),width=MapCells/disks;
  if(width&&disk<disks&&size){
   auto& cell=map[disk*width+(std::min)(width-1,size_t(double(offset)/double(size)*double(width)))];
   if(bad)cell=Bad;else if(cell.load(std::memory_order_relaxed)!=Bad)cell=Read;}
  if(disk<MaxLanes)ticks[disk].fetch_add(1,std::memory_order_relaxed);
  bytes.fetch_add(amount,std::memory_order_relaxed);}
};
inline State live; // one run at a time in a process
// A lane is stuck when it is active and has reported nothing for five seconds.
struct Pulse {
 uint64_t seen[MaxLanes]{};ULONGLONG changed[MaxLanes]{};ULONGLONG began=0;
 void sample(const State& s,ULONGLONG now){
  const bool fresh=began!=s.began.load();began=s.began.load();
  const size_t count=(std::min)(s.lanes.load(),MaxLanes);
  for(size_t i=0;i<count;++i){
   const uint64_t value=s.ticks[i].load(std::memory_order_relaxed);
   if(fresh||!changed[i]||value!=seen[i]||s.lane[i].load()!=Active){seen[i]=value;changed[i]=now;}}}
 bool stalled(const State& s,size_t i,ULONGLONG now)const{
  return i<MaxLanes&&s.lane[i].load()==Active&&changed[i]&&now-changed[i]>=5000;}
};
}
