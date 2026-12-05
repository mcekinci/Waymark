// Live check of WayLate's sources on this PC (read-only): wake-up probe, kernel DPC/ISR trace, driver mapping.
// Exit 0 when the wake probe produced samples, the session started or was refused cleanly, and stop leaves no session behind.
#include "../src/waylate_trace.hpp"
#include <cstdio>
using namespace waylate;
int main(){
 Feed feed;WakeProbe probe;KernelTrace kernel;DriverMap drivers;const bool mapped=drivers.load();const auto started=now();
 Pinger ping,web;const bool pinging=ping.start(),reaching=web.start(true);CpuSpeed cpu;const bool speed=cpu.start();WifiSignal air;const bool wifi=air.start();
 const bool wake=probe.start(feed);const ULONG status=kernel.start(feed);Sleep(5000);probe.finish();kernel.stop();ping.finish();web.finish();cpu.finish();air.finish();
 Stats stats;const double f=frequency();std::size_t wakes=0,kernelEvents=0,named=0;
 for(const auto& e:feed.take()){const double at=static_cast<double>(e.end-started)/f;if(e.kind==Kind::Wake){++wakes;stats.add(e.kind,at,e.micros);continue;}++kernelEvents;const auto* d=drivers.find(e.routine);if(d){++named;stats.add(e.kind,at,e.micros,d->file,d->description,d->device);}else stats.add(e.kind,at,e.micros);}
 std::wprintf(L"wake probe %s, %zu samples, highest %ls, average %ls\n",wake?L"on":L"unavailable",wakes,millis(stats.highest(Kind::Wake)).c_str(),millis(stats.averageWake()).c_str());
 std::wprintf(L"kernel trace status %lu, %zu events, %zu named (driver map %s)\n",status,kernelEvents,named,mapped?L"loaded":L"hidden");
 {Stats pings;for(const auto& r:ping.take())pings.addPing(static_cast<double>(r.sent-started)/f,r.micros);
  std::wprintf(L"gateway %ls: %llu sent, %llu lost, highest %ls\n",pinging?ping.label().c_str():L"none",static_cast<unsigned long long>(pings.pingSent()),static_cast<unsigned long long>(pings.pingLost()),millis(pings.highestPing()).c_str());}
 {Stats net;for(const auto& r:web.take())net.addInternetPing(static_cast<double>(r.sent-started)/f,r.micros);
  std::wprintf(L"internet %ls: %llu sent, %llu lost, typical %ls, highest %ls\n",reaching?web.label().c_str():L"none",static_cast<unsigned long long>(net.internetSent()),static_cast<unsigned long long>(net.internetLost()),millis(net.medianInternet()).c_str(),millis(net.highestInternet()).c_str());}
 {Stats c;for(const auto& r:cpu.take())c.addCpu(static_cast<double>(r.at-started)/f,r.speed,r.allowed);Run timed;timed.cpuStarted=speed;
  std::wprintf(L"cpu speed %ls: %zu readings, %ls\n",speed?L"on":L"unavailable",c.cpuSpeedSamples(),cpuText(c,timed).c_str());}
 {Stats w;for(const auto& r:air.take())w.addWifi(static_cast<double>(r.at-started)/f,r.quality,r.dbm,r.mbps,r.roamed);Run aired;aired.wifiStarted=wifi;aired.wifi=air.label();
  std::wprintf(L"wi-fi: %zu readings, %ls\n",w.wifiSamples(),wifiText(w,aired).c_str());}
 std::wprintf(L"highest DPC %ls, highest ISR %ls\n",millis(stats.highest(Kind::Dpc)).c_str(),millis(stats.highest(Kind::Isr)).c_str());
 int shown=0;for(const auto* d:stats.drivers()){if(shown++==8)break;std::wprintf(L"  %ls | %ls | %ls | highest %ls | %llu times\n",d->file.c_str(),d->description.c_str(),d->device.c_str(),millis(d->highest).c_str(),static_cast<unsigned long long>(d->count));}
 Run run;run.phase=RunPhase::Finished;run.seconds=static_cast<double>(now()-started)/f;run.wakeStarted=wake;run.traceStarted=status==ERROR_SUCCESS;
 run.wakeInterrupted=probe.interrupted();run.trace=kernel.health();run.queueDrops=feed.drops();
 const auto v=judge(stats,run);std::wprintf(L"verdict: %ls\nloss: %ls\n",v.headline.c_str(),lossLabel(run).c_str());
 std::vector<BYTE> buffer(sizeof(EVENT_TRACE_PROPERTIES)+256);auto p=reinterpret_cast<EVENT_TRACE_PROPERTIES*>(buffer.data());p->Wnode.BufferSize=static_cast<ULONG>(buffer.size());p->LoggerNameOffset=sizeof(EVENT_TRACE_PROPERTIES);
 const ULONG left=ControlTraceW(0,L"Waymark WayLate",p,EVENT_TRACE_CONTROL_QUERY);std::wprintf(L"session after stop: %ls\n",left==ERROR_WMI_INSTANCE_NOT_FOUND?L"gone":L"STILL PRESENT");
 return wake&&wakes>100&&left==ERROR_WMI_INSTANCE_NOT_FOUND&&(status==ERROR_SUCCESS?kernelEvents>0:true)?0:1;
}
