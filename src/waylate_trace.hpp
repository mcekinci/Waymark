#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <evntrace.h>
#include <evntcons.h>
#include <psapi.h>
#include <cfgmgr32.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <wlanapi.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>
#include "waylate_core.hpp"
#include "home_tool_route.hpp"
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"cfgmgr32.lib")
#pragma comment(lib,"version.lib")
#pragma comment(lib,"psapi.lib")
#pragma comment(lib,"iphlpapi.lib")
#pragma comment(lib,"pdh.lib")
#pragma comment(lib,"wlanapi.lib")
// WayLate's measurement sources. Nothing here changes the PC: the wake-up probe uses a high-resolution waitable timer
// (no timer resolution change) and the kernel trace is a private, named ETW session that WayLate always stops.
namespace waylate {
struct Event {Kind kind=Kind::Wake;std::int64_t end=0;double micros=0.0;std::uint64_t routine=0;};
class Feed {
 std::mutex lock_;std::vector<Event> items_;std::array<std::uint64_t,3> drops_{};
public:
 void push(const Event& e){std::lock_guard<std::mutex> guard(lock_);if(items_.size()<500000)items_.push_back(e);else ++drops_[index(e.kind)];}
 std::vector<Event> take(){std::vector<Event> out;std::lock_guard<std::mutex> guard(lock_);out.swap(items_);return out;}
 std::array<std::uint64_t,3> drops(){std::lock_guard<std::mutex> guard(lock_);return drops_;}
 void clear(){std::lock_guard<std::mutex> guard(lock_);items_.clear();drops_={};}
};
inline double frequency(){LARGE_INTEGER f{};QueryPerformanceFrequency(&f);return static_cast<double>(f.QuadPart);}
inline std::int64_t now(){LARGE_INTEGER t{};QueryPerformanceCounter(&t);return t.QuadPart;}
// How late a thread wakes from a 1 ms timer: the delay audio software feels. Works without administrator rights.
class WakeProbe {std::thread thread_;std::atomic<bool> stop_{false},interrupted_{false};HANDLE timer_=nullptr;
public:
 ~WakeProbe(){finish();}
 bool start(Feed& feed){finish();interrupted_=false;timer_=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);if(!timer_)return false;stop_=false;
  try{thread_=std::thread([this,&feed]{SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_TIME_CRITICAL);const double f=frequency();
   while(!stop_){const auto before=now();LARGE_INTEGER due{};due.QuadPart=-10000;
    if(!SetWaitableTimer(timer_,&due,0,nullptr,nullptr,FALSE)){interrupted_=true;break;}
    const DWORD wait=WaitForSingleObject(timer_,200);
    if(wait==WAIT_FAILED){interrupted_=true;break;}
    if(wait!=WAIT_OBJECT_0)continue;
    const auto after=now();feed.push({Kind::Wake,after,std::max(0.0,static_cast<double>(after-before)*1e6/f-1000.0),0});}});
  }catch(...){finish();return false;}
  return true;
 }
 bool interrupted()const{return interrupted_;}
 void finish(){stop_=true;if(thread_.joinable())thread_.join();if(timer_){CloseHandle(timer_);timer_=nullptr;}}
};
// Round trips from their own thread (no administrator rights needed): to the IPv4 default gateway every 250 ms, or past the
// router to an internet address every 500 ms (Cloudflare 1.1.1.1, or Google 8.8.8.8 when 1.1.1.1 does not answer the
// first check). No reply within a second, or an error such as an unreachable network, counts as lost (micros < 0).
struct PingReply {std::int64_t sent=0;double micros=-1.0;bool internet=false;};
class Pinger {std::thread thread_;std::atomic<bool> stop_{false};HANDLE icmp_=INVALID_HANDLE_VALUE,wake_=nullptr;IPAddr address_=0;std::wstring label_;bool internet_=false;
 std::mutex lock_;std::vector<PingReply> replies_;
 static IPAddr ip(BYTE a,BYTE b,BYTE c,BYTE d){IPAddr out=0;BYTE* p=reinterpret_cast<BYTE*>(&out);p[0]=a;p[1]=b;p[2]=c;p[3]=d;return out;}
 bool echo(IPAddr to,std::vector<BYTE>& reply){char data[16]="Waymark WayLate";const DWORD answers=IcmpSendEcho(icmp_,to,data,sizeof(data),nullptr,reply.data(),static_cast<DWORD>(reply.size()),Timeout);
  return answers&&reinterpret_cast<const ICMP_ECHO_REPLY*>(reply.data())->Status==IP_SUCCESS;}
public:
 static constexpr DWORD Timeout=1000;
 ~Pinger(){finish();}
 // Finds the gateway in this PC's routing table (the lookup itself sends nothing): "192.168.1.1 (Wi-Fi)", or empty.
 std::wstring find(){
  address_=0;label_.clear();MIB_IPFORWARDROW row{};
  if(GetBestRoute(0x01010101,0,&row)!=NO_ERROR||row.dwForwardType!=MIB_IPROUTE_TYPE_INDIRECT||!row.dwForwardNextHop)return {};
  address_=row.dwForwardNextHop;const auto* b=reinterpret_cast<const BYTE*>(&row.dwForwardNextHop);wchar_t text[64]{};
  swprintf_s(text,L"%u.%u.%u.%u",b[0],b[1],b[2],b[3]);label_=text;
  MIB_IF_ROW2 adapter{};adapter.InterfaceIndex=row.dwForwardIfIndex;
  if(GetIfEntry2(&adapter)==NO_ERROR&&adapter.Alias[0])label_+=std::wstring(L" (")+adapter.Alias+L")";
  return label_;
 }
 // The pinged address and what it is; for the internet target it is final once the first check has answered or failed.
 std::wstring label(){std::lock_guard<std::mutex> guard(lock_);return label_;}
 // internet=false pings the gateway (false when there is none); true pings the internet address (needs a default route).
 bool start(bool internet=false){
  finish();{std::lock_guard<std::mutex> guard(lock_);replies_.clear();}internet_=internet;
  if(find().empty())return false;
  if(internet){std::lock_guard<std::mutex> guard(lock_);address_=ip(1,1,1,1);label_=L"1.1.1.1 (Cloudflare)";}
  icmp_=IcmpCreateFile();wake_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  if(icmp_==INVALID_HANDLE_VALUE||!wake_){finish();return false;}
  stop_=false;
  try{thread_=std::thread([this]{const double f=frequency();std::vector<BYTE> reply(sizeof(ICMP_ECHO_REPLY)+64);const DWORD every=internet_?500:250;
   // The first internet check picks the address; it is not counted, so a blocked 1.1.1.1 does not show as losses.
   if(internet_&&!echo(address_,reply)&&!stop_&&echo(ip(8,8,8,8),reply)){std::lock_guard<std::mutex> guard(lock_);address_=ip(8,8,8,8);label_=L"8.8.8.8 (Google)";}
   while(!stop_){
    const auto sent=now();const bool ok=echo(address_,reply);const auto back=now();
    {std::lock_guard<std::mutex> guard(lock_);if(replies_.size()<100000)replies_.push_back({sent,ok?static_cast<double>(back-sent)*1e6/f:-1.0,internet_});}
    const auto spent=static_cast<DWORD>(static_cast<double>(back-sent)*1000.0/f);
    WaitForSingleObject(wake_,spent<every?every-spent:0);
   }});
  }catch(...){finish();return false;}
  return true;
 }
 std::vector<PingReply> take(){std::vector<PingReply> out;std::lock_guard<std::mutex> guard(lock_);out.swap(replies_);return out;}
 // Waits for a ping in flight (at most Timeout, two for the internet target's first check) so its result still counts.
 void finish(){
  stop_=true;if(wake_)SetEvent(wake_);if(thread_.joinable())thread_.join();
  if(icmp_!=INVALID_HANDLE_VALUE){IcmpCloseHandle(icmp_);icmp_=INVALID_HANDLE_VALUE;}
  if(wake_){CloseHandle(wake_);wake_=nullptr;}
 }
};
// CPU speed every 250 ms from Windows' performance counters (no administrator rights, nothing changed): the % of normal speed
// the CPU runs at and the % Windows allows it, which drops under a power or heat limit. A counter Windows lacks reads -1.
struct CpuReading {std::int64_t at=0;double speed=-1.0,allowed=-1.0;};
class CpuSpeed {std::thread thread_;std::atomic<bool> stop_{false};HANDLE wake_=nullptr;PDH_HQUERY query_=nullptr;PDH_HCOUNTER speed_=nullptr,allowed_=nullptr;
 std::mutex lock_;std::vector<CpuReading> readings_;
 static double value(PDH_HCOUNTER c){PDH_FMT_COUNTERVALUE v{};if(!c||PdhGetFormattedCounterValue(c,PDH_FMT_DOUBLE|PDH_FMT_NOCAP100,nullptr,&v)!=ERROR_SUCCESS||(v.CStatus!=PDH_CSTATUS_VALID_DATA&&v.CStatus!=PDH_CSTATUS_NEW_DATA))return -1.0;return v.doubleValue;}
public:
 ~CpuSpeed(){finish();}
 bool start(){
  finish();{std::lock_guard<std::mutex> guard(lock_);readings_.clear();}
  if(PdhOpenQueryW(nullptr,0,&query_)!=ERROR_SUCCESS){query_=nullptr;return false;}
  if(PdhAddEnglishCounterW(query_,L"\\Processor Information(_Total)\\% Processor Performance",0,&speed_)!=ERROR_SUCCESS)speed_=nullptr;
  if(PdhAddEnglishCounterW(query_,L"\\Processor Information(_Total)\\% Performance Limit",0,&allowed_)!=ERROR_SUCCESS)allowed_=nullptr;
  wake_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  if((!speed_&&!allowed_)||!wake_||PdhCollectQueryData(query_)!=ERROR_SUCCESS){finish();return false;}
  stop_=false;
  try{thread_=std::thread([this]{
   while(WaitForSingleObject(wake_,250)==WAIT_TIMEOUT&&!stop_){
    if(PdhCollectQueryData(query_)!=ERROR_SUCCESS)continue;
    const CpuReading r{now(),value(speed_),value(allowed_)};if(r.speed<0.0&&r.allowed<0.0)continue;
    std::lock_guard<std::mutex> guard(lock_);if(readings_.size()<200000)readings_.push_back(r);
   }});
  }catch(...){finish();return false;}
  return true;
 }
 std::vector<CpuReading> take(){std::vector<CpuReading> out;std::lock_guard<std::mutex> guard(lock_);out.swap(readings_);return out;}
 void finish(){
  stop_=true;if(wake_)SetEvent(wake_);if(thread_.joinable())thread_.join();
  if(query_){PdhCloseQuery(query_);query_=nullptr;speed_=allowed_=nullptr;}
  if(wake_){CloseHandle(wake_);wake_=nullptr;}
 }
};
// The connected Wi-Fi adapter every 500 ms through the native Wi-Fi API (no administrator rights, nothing changed): signal
// quality, RSSI, receive link speed and the access point's BSSID (a change is roaming). The network name is never read out.
// When Windows refuses the connection details (location access off), the quality comes from the RSSI and roaming is unknown.
struct WifiReading {std::int64_t at=0;double quality=-1.0,dbm=0.0,mbps=-1.0;bool roamed=false;};
class WifiSignal {std::thread thread_;std::atomic<bool> stop_{false};HANDLE wake_=nullptr,client_=nullptr;GUID adapter_{};std::wstring label_;
 std::mutex lock_;std::vector<WifiReading> readings_;
 template<class T> bool query(WLAN_INTF_OPCODE code,T& out){DWORD size=0;void* data=nullptr;WLAN_OPCODE_VALUE_TYPE type{};
  if(WlanQueryInterface(client_,&adapter_,code,nullptr,&size,&data,&type)!=ERROR_SUCCESS||!data)return false;
  const bool ok=size>=sizeof(T);if(ok)std::memcpy(&out,data,sizeof(T));WlanFreeMemory(data);return ok;}
public:
 ~WifiSignal(){finish();}
 // False when the PC has no connected Wi-Fi adapter (wired, or the WLAN service is off).
 bool start(){
  finish();{std::lock_guard<std::mutex> guard(lock_);readings_.clear();}label_.clear();
  // WayLate delay-loads wlanapi.dll (build-waylate.cmd): Windows without the WLAN component (Server Core, WinPE) has none.
  if(!LoadLibraryExW(L"wlanapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32))return false;
  DWORD version=0;if(WlanOpenHandle(2,nullptr,&version,&client_)!=ERROR_SUCCESS){client_=nullptr;return false;}
  PWLAN_INTERFACE_INFO_LIST list=nullptr;bool found=false;
  if(WlanEnumInterfaces(client_,nullptr,&list)==ERROR_SUCCESS&&list){
   for(DWORD i=0;i<list->dwNumberOfItems&&!found;++i)if(list->InterfaceInfo[i].isState==wlan_interface_state_connected){adapter_=list->InterfaceInfo[i].InterfaceGuid;label_=list->InterfaceInfo[i].strInterfaceDescription;found=true;}
   WlanFreeMemory(list);}
  if(!found){finish();return false;}
  ULONG channel=0;if(query(wlan_intf_opcode_channel_number,channel)&&channel)label_+=L" · channel "+std::to_wstring(channel);
  WLAN_CONNECTION_ATTRIBUTES connection{};if(query(wlan_intf_opcode_current_connection,connection)){
   const int phy=static_cast<int>(connection.wlanAssociationAttributes.dot11PhyType);
   const wchar_t* generation=phy==7?L"Wi-Fi 4":phy==8?L"Wi-Fi 5":phy==10?L"Wi-Fi 6":phy==11?L"Wi-Fi 7":nullptr;if(generation)label_+=std::wstring(L" · ")+generation;}
  wake_=CreateEventW(nullptr,TRUE,FALSE,nullptr);if(!wake_){finish();return false;}
  stop_=false;
  try{thread_=std::thread([this]{BYTE last[6]{};bool known=false;
   while(!stop_){
    WifiReading r{now()};LONG rssi=0;WLAN_CONNECTION_ATTRIBUTES c{};
    if(query(wlan_intf_opcode_rssi,rssi)&&rssi<0)r.dbm=static_cast<double>(rssi);
    const bool linked=query(wlan_intf_opcode_current_connection,c);
    if(linked&&c.isState!=wlan_interface_state_connected){r.quality=0.0;r.dbm=0.0;} // Windows says the link dropped; an RSSI may be left over
    else if(linked){
     r.quality=static_cast<double>(c.wlanAssociationAttributes.wlanSignalQuality);r.mbps=static_cast<double>(c.wlanAssociationAttributes.ulRxRate)/1000.0;
     const BYTE* bssid=c.wlanAssociationAttributes.dot11Bssid;r.roamed=known&&std::memcmp(last,bssid,6)!=0;std::memcpy(last,bssid,6);known=true;
    }else if(r.dbm<0.0)r.quality=std::clamp(2.0*(r.dbm+100.0),0.0,100.0);
    else if(WLAN_INTERFACE_STATE state{};query(wlan_intf_opcode_interface_state,state)&&state!=wlan_interface_state_connected)r.quality=0.0; // the link dropped
    if(r.quality>=0.0){std::lock_guard<std::mutex> guard(lock_);if(readings_.size()<100000)readings_.push_back(r);}
    WaitForSingleObject(wake_,500);
   }});
  }catch(...){finish();return false;}
  return true;
 }
 std::wstring label()const{return label_;}
 std::vector<WifiReading> take(){std::vector<WifiReading> out;std::lock_guard<std::mutex> guard(lock_);out.swap(readings_);return out;}
 void finish(){
  stop_=true;if(wake_)SetEvent(wake_);if(thread_.joinable())thread_.join();
  if(wake_){CloseHandle(wake_);wake_=nullptr;}
  if(client_){WlanCloseHandle(client_,nullptr);client_=nullptr;}
 }
};
// True for a 32-bit process on 64-bit Windows.
inline bool wow64(){BOOL w=FALSE;return IsWow64Process(GetCurrentProcess(),&w)&&w;}
struct DriverInfo {std::wstring file,description,device;};
// Loaded kernel modules by base address, so a DPC or ISR routine address names its driver file, description and device.
class DriverMap {std::vector<std::pair<std::uint64_t,std::size_t>> bases_;std::vector<std::wstring> names_,paths_;std::map<std::size_t,DriverInfo> resolved_;
 static std::wstring dosPath(std::wstring path){wchar_t windows[MAX_PATH]{};GetWindowsDirectoryW(windows,MAX_PATH);
  if(_wcsnicmp(path.c_str(),L"\\SystemRoot\\",12)==0)return std::wstring(windows)+path.substr(11);if(path.compare(0,4,L"\\??\\")==0)return path.substr(4);
  if(_wcsnicmp(path.c_str(),L"\\Windows\\",9)==0)return std::wstring(windows).substr(0,2)+path;if(path.find(L'\\')==std::wstring::npos)return std::wstring(windows)+L"\\System32\\drivers\\"+path;return path;}
 static std::wstring describe(const std::wstring& path){DWORD ignored=0;const DWORD size=GetFileVersionInfoSizeW(path.c_str(),&ignored);if(!size)return {};std::vector<BYTE> data(size);if(!GetFileVersionInfoW(path.c_str(),0,size,data.data()))return {};
  struct Translation{WORD language,codePage;}*t=nullptr;UINT length=0;if(!VerQueryValueW(data.data(),L"\\VarFileInfo\\Translation",reinterpret_cast<void**>(&t),&length)||length<sizeof(Translation))return {};
  wchar_t key[64];swprintf_s(key,L"\\StringFileInfo\\%04x%04x\\FileDescription",t->language,t->codePage);wchar_t* value=nullptr;return VerQueryValueW(data.data(),key,reinterpret_cast<void**>(&value),&length)&&value&&length?std::wstring(value):std::wstring();}
 static std::wstring device(const std::wstring& file){
  const auto key=lower(file);if(key.find(L"ntoskrnl")==0||key.find(L"ntkrnl")==0||key==L"hal.dll")return L"Windows kernel";
  auto service=file;const auto dot=service.find_last_of(L'.');if(dot!=std::wstring::npos)service.resize(dot);ULONG length=0;
  if(CM_Get_Device_ID_List_SizeW(&length,service.c_str(),CM_GETIDLIST_FILTER_SERVICE|CM_GETIDLIST_FILTER_PRESENT)!=CR_SUCCESS||length<2)return {};
  std::vector<wchar_t> ids(length);if(CM_Get_Device_ID_ListW(service.c_str(),ids.data(),length,CM_GETIDLIST_FILTER_SERVICE|CM_GETIDLIST_FILTER_PRESENT)!=CR_SUCCESS||!ids[0])return {};
  DEVINST node=0;if(CM_Locate_DevNodeW(&node,ids.data(),CM_LOCATE_DEVNODE_NORMAL)!=CR_SUCCESS)return {};
  for(ULONG property:{static_cast<ULONG>(CM_DRP_FRIENDLYNAME),static_cast<ULONG>(CM_DRP_DEVICEDESC)}){wchar_t name[256]{};ULONG bytes=sizeof(name);if(CM_Get_DevNode_Registry_PropertyW(node,property,nullptr,name,&bytes,0)==CR_SUCCESS&&name[0])return name;}return {};}
public:
 // False when Windows hides kernel addresses (not elevated), or for 32-bit WayLate on 64-bit Windows, which sees driver
 // addresses cut to 32 bits and would name the wrong driver (found in Sandbox: every event landed on one file). Names are then unknown.
 bool load(){bases_.clear();names_.clear();paths_.clear();resolved_.clear();if(wow64())return false;DWORD needed=0;if(!EnumDeviceDrivers(nullptr,0,&needed)||!needed)return false;std::vector<LPVOID> list(needed/sizeof(LPVOID)+16);
  if(!EnumDeviceDrivers(list.data(),static_cast<DWORD>(list.size()*sizeof(LPVOID)),&needed))return false;list.resize(needed/sizeof(LPVOID));
  for(auto base:list){if(!base)continue;wchar_t name[MAX_PATH]{},path[MAX_PATH]{};GetDeviceDriverBaseNameW(base,name,MAX_PATH);GetDeviceDriverFileNameW(base,path,MAX_PATH);bases_.push_back({reinterpret_cast<std::uint64_t>(base),names_.size()});names_.push_back(name);paths_.push_back(dosPath(path));}
  std::sort(bases_.begin(),bases_.end());return !bases_.empty();}
 const DriverInfo* find(std::uint64_t address){
  if(bases_.empty()||!address)return nullptr;auto it=std::upper_bound(bases_.begin(),bases_.end(),std::make_pair(address,~std::size_t{}));if(it==bases_.begin())return nullptr;--it;
  auto found=resolved_.find(it->second);if(found!=resolved_.end())return &found->second;DriverInfo info{names_[it->second],describe(paths_[it->second]),device(names_[it->second])};return &(resolved_[it->second]=std::move(info));}
};
struct HardFaultRow {home::InspectedProcess process;std::wstring name;std::uint64_t count=0;};
struct HardFaultSummary {std::vector<HardFaultRow> top;std::uint64_t unattributed=0;};
inline constexpr GUID PageFaultProvider={0x3d6fa8d3,0xfe05,0x11d0,{0x9d,0xda,0x00,0xc0,0x4f,0xd7,0xba,0x7c}};
inline constexpr GUID ThreadProvider={0x3d6fa8d1,0xfe05,0x11d0,{0x9d,0xda,0x00,0xc0,0x4f,0xd7,0xba,0x7c}};
struct HardFaultEvent {std::int64_t started=0;DWORD tid=0;};
inline std::optional<HardFaultEvent> decodeHardFault(const EVENT_RECORD& event){
 const auto& header=event.EventHeader;
 if(!IsEqualGUID(header.ProviderId,PageFaultProvider)||header.EventDescriptor.Opcode!=32||
    !event.UserData)return {};
 const unsigned widthFlags=header.Flags&(EVENT_HEADER_FLAG_64_BIT_HEADER|EVENT_HEADER_FLAG_32_BIT_HEADER);
 if(widthFlags!=EVENT_HEADER_FLAG_64_BIT_HEADER&&widthFlags!=EVENT_HEADER_FLAG_32_BIT_HEADER)return {};
 // InitialTime and ReadOffset are both 64-bit. VirtualAddress and FileObject use the trace pointer width.
 const std::size_t offset=16+(widthFlags==EVENT_HEADER_FLAG_64_BIT_HEADER?16u:8u);
 if(event.UserDataLength<offset+8)return {};
 HardFaultEvent result;
 std::memcpy(&result.started,event.UserData,sizeof(result.started));
 std::memcpy(&result.tid,static_cast<const BYTE*>(event.UserData)+offset,sizeof(result.tid));
 if(!result.tid||result.started<=0||result.started>header.TimeStamp.QuadPart)return {};
 return result;
}
// DPC/ISR execution times and hard-fault I/O from one private ETW session.

class KernelTrace {
 friend struct KernelTraceFixture;
 static constexpr wchar_t Name[]=L"Waymark WayLate";
 std::vector<BYTE> properties_;TRACEHANDLE session_=0,consumer_=INVALID_PROCESSTRACE_HANDLE;std::thread thread_;Feed* feed_=nullptr;double frequency_=1.0;
 std::atomic<bool> stopping_{false},interrupted_{false};TraceHealth health_;
 struct ThreadOwner {DWORD pid=0;std::int64_t eventAt=0,endedAt=0;bool identified=false;HardFaultRow row;};
 std::map<DWORD,ThreadOwner> owners_;
 std::mutex faultsLock_;
 std::map<std::pair<DWORD,std::uint64_t>,HardFaultRow> faults_;
 std::uint64_t unattributed_=0;
 std::int64_t qpcStart_=0;
 std::uint64_t wallStart_=0;
 std::atomic<std::int64_t> qpcStop_{0};
 static std::uint64_t ticks(FILETIME value){return (static_cast<std::uint64_t>(value.dwHighDateTime)<<32)|value.dwLowDateTime;}
 void threadEvent(const EVENT_RECORD& event){
  const auto& h=event.EventHeader;
  const auto op=h.EventDescriptor.Opcode;
  if(h.EventDescriptor.Version<1||op<1||op>4||!event.UserData||event.UserDataLength<8)return;
  DWORD ids[2]{};
  std::memcpy(ids,event.UserData,sizeof(ids));
  if(!ids[0]||!ids[1])return;
  const auto stamp=h.TimeStamp.QuadPart;
  const auto entry=owners_.find(ids[1]);
  if(entry!=owners_.end()&&entry->second.eventAt>stamp)return;
  if(op==2||op==4){
   if(op==2&&entry!=owners_.end()&&entry->second.pid==ids[0])entry->second.endedAt=stamp;
   return;
  }
  // Rundown describes an already running thread. A later lifecycle event is stronger evidence.
  if(op==3&&entry!=owners_.end())return;
  owners_[ids[1]]=ThreadOwner{ids[0],op==1?stamp:qpcStart_,0,false,{{ids[0],0},{},0}};
 }
 void identify(ThreadOwner& owner,DWORD tid,std::int64_t faultAt){
  owner.identified=true;
  const HANDLE thread=OpenThread(THREAD_QUERY_LIMITED_INFORMATION,FALSE,tid);
  if(!thread)return;
  FILETIME created{},exited{},kernel{},user{};
  const bool same=GetProcessIdOfThread(thread)==owner.pid&&GetThreadTimes(thread,&created,&exited,&kernel,&user);
  const auto wallFault=wallStart_+static_cast<std::uint64_t>(static_cast<double>(faultAt-qpcStart_)*1e7/frequency_);
  if(same&&ticks(created)<=wallFault){
   const HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,owner.pid);
   if(process){
    if(GetProcessTimes(process,&created,&exited,&kernel,&user)&&ticks(created)<=wallFault){
     owner.row.process.created=ticks(created);
     wchar_t name[MAX_PATH]{};DWORD length=MAX_PATH;
     if(QueryFullProcessImageNameW(process,0,name,&length)){
      owner.row.name.assign(name,length);
      const auto slash=owner.row.name.find_last_of(L"\\/");
      if(slash!=std::wstring::npos)owner.row.name.erase(0,slash+1);
     }
    }
    CloseHandle(process);
   }
  }
  CloseHandle(thread);
 }
 void hardFault(const EVENT_RECORD& event){
  const auto fault=decodeHardFault(event);
  const auto stop=qpcStop_.load();
  if(!fault||fault->started<qpcStart_||(stop&&event.EventHeader.TimeStamp.QuadPart>stop))return;
  const auto entry=owners_.find(fault->tid);
  if(entry==owners_.end()||(entry->second.endedAt&&fault->started>entry->second.endedAt)||fault->started<entry->second.eventAt){
   std::lock_guard<std::mutex> guard(faultsLock_);
   ++unattributed_;return;
  }
  auto& owner=entry->second;
  if(!owner.identified)identify(owner,fault->tid,fault->started);
  std::lock_guard<std::mutex> guard(faultsLock_);
  if(!owner.row.process.created){++unattributed_;return;}
  auto row=faults_.try_emplace(std::make_pair(owner.pid,owner.row.process.created),owner.row).first;
  ++row->second.count;
 }
 EVENT_TRACE_PROPERTIES* reset(){properties_.assign(sizeof(EVENT_TRACE_PROPERTIES)+sizeof(Name)+16,0);auto p=reinterpret_cast<EVENT_TRACE_PROPERTIES*>(properties_.data());
  p->Wnode.BufferSize=static_cast<ULONG>(properties_.size());p->Wnode.Flags=WNODE_FLAG_TRACED_GUID;p->Wnode.ClientContext=1;
  p->Wnode.Guid={0x6f4b2a31,0x9c1d,0x4e57,{0x8a,0x60,0x57,0x41,0x79,0x4c,0x61,0x74}};p->LoggerNameOffset=sizeof(EVENT_TRACE_PROPERTIES);p->BufferSize=256;p->FlushTimer=1;return p;}
 static void WINAPI record(PEVENT_RECORD r){
  static const GUID perfInfo={0xce1dbfb4,0x137e,0x4da6,{0x87,0xb0,0x3f,0x59,0xaa,0x10,0x2c,0xbc}};auto self=static_cast<KernelTrace*>(r->UserContext);
  if(!self||!self->feed_)return;
  if(!IsEqualGUID(r->EventHeader.ProviderId,perfInfo)){
   try{
    if(IsEqualGUID(r->EventHeader.ProviderId,PageFaultProvider))self->hardFault(*r);
    else if(IsEqualGUID(r->EventHeader.ProviderId,ThreadProvider))self->threadEvent(*r);
   }catch(...){self->interrupted_=true;}
   return;
  }
  const auto opcode=r->EventHeader.EventDescriptor.Opcode;
  Kind kind;if(opcode==66||opcode==68||opcode==69)kind=Kind::Dpc;else if(opcode==67||opcode==50)kind=Kind::Isr;else return;
  const std::size_t pointer=(r->EventHeader.Flags&EVENT_HEADER_FLAG_64_BIT_HEADER)?8:4;if(r->UserDataLength<8+pointer)return;
  std::uint64_t initial=0,routine=0;std::memcpy(&initial,r->UserData,8);std::memcpy(&routine,static_cast<const BYTE*>(r->UserData)+8,pointer);
  const auto end=r->EventHeader.TimeStamp.QuadPart,ticks=end-static_cast<std::int64_t>(initial);if(ticks<0)return;
  self->feed_->push({kind,end,static_cast<double>(ticks)*1e6/self->frequency_,routine});}
public:
 ~KernelTrace(){stop();}
 // 0 on success; otherwise the Windows error (ERROR_ACCESS_DENIED when not elevated).
 ULONG start(Feed& feed){stop();health_={};stopping_=false;interrupted_=false;feed_=&feed;frequency_=frequency();
  owners_.clear();faults_.clear();unattributed_=0;
  qpcStop_=0;qpcStart_=now();FILETIME started{};GetSystemTimePreciseAsFileTime(&started);wallStart_=ticks(started);
  auto p=reset();p->LogFileMode=EVENT_TRACE_REAL_TIME_MODE|EVENT_TRACE_SYSTEM_LOGGER_MODE;
  p->EnableFlags=EVENT_TRACE_FLAG_DPC|EVENT_TRACE_FLAG_INTERRUPT|EVENT_TRACE_FLAG_MEMORY_HARD_FAULTS|EVENT_TRACE_FLAG_THREAD;
  ULONG status=StartTraceW(&session_,Name,p);if(status!=ERROR_SUCCESS){session_=0;return status;}
  EVENT_TRACE_LOGFILEW log{};log.LoggerName=const_cast<LPWSTR>(Name);log.ProcessTraceMode=PROCESS_TRACE_MODE_REAL_TIME|PROCESS_TRACE_MODE_EVENT_RECORD|PROCESS_TRACE_MODE_RAW_TIMESTAMP;log.EventRecordCallback=record;log.Context=this;
  consumer_=OpenTraceW(&log);if(consumer_==INVALID_PROCESSTRACE_HANDLE){status=GetLastError();stop();return status?status:ERROR_GEN_FAILURE;}
  try{thread_=std::thread([this,handle=consumer_]() mutable {const ULONG completed=ProcessTrace(&handle,1,nullptr,nullptr);if(!stopping_||completed!=ERROR_SUCCESS)interrupted_=true;});}
  catch(...){stop();return ERROR_NOT_ENOUGH_MEMORY;}
  return ERROR_SUCCESS;
 }
 HardFaultSummary hardFaults(){
  HardFaultSummary result;
  {
   std::lock_guard<std::mutex> guard(faultsLock_);
   result.unattributed=unattributed_;
   for(const auto& entry:faults_)result.top.push_back(entry.second);
  }
  const auto byCount=[](const auto& a,const auto& b){
   if(a.count!=b.count)return a.count>b.count;
   if(a.process.pid!=b.process.pid)return a.process.pid<b.process.pid;
   return a.process.created<b.process.created;
  };
  const auto end=result.top.begin()+std::min<std::size_t>(3,result.top.size());
  std::partial_sort(result.top.begin(),end,result.top.end(),byCount);
  result.top.erase(end,result.top.end());
  return result;
 }
 TraceHealth health(){
  if(session_){
   auto p=reset();health_.lossKnown=ControlTraceW(session_,nullptr,p,EVENT_TRACE_CONTROL_QUERY)==ERROR_SUCCESS;
   if(health_.lossKnown){health_.eventsLost=p->EventsLost;health_.buffersLost=p->RealTimeBuffersLost;}
  }
  health_.interrupted=interrupted_;
  return health_;
 }
 void stop(){
  stopping_=true;
  if(session_){
   qpcStop_=now();
   auto p=reset();
   health_.lossKnown=ControlTraceW(session_,nullptr,p,EVENT_TRACE_CONTROL_STOP)==ERROR_SUCCESS;
   if(health_.lossKnown){health_.eventsLost=p->EventsLost;health_.buffersLost=p->RealTimeBuffersLost;}
   else interrupted_=true;
   session_=0;
  }
  if(!health_.lossKnown&&consumer_!=INVALID_PROCESSTRACE_HANDLE){CloseTrace(consumer_);consumer_=INVALID_PROCESSTRACE_HANDLE;}
  if(thread_.joinable())thread_.join();
  if(consumer_!=INVALID_PROCESSTRACE_HANDLE){CloseTrace(consumer_);consumer_=INVALID_PROCESSTRACE_HANDLE;}
 }
 bool running()const{return session_!=0;}
 // A session of WayLate's own name left by a run that was killed; stopping it touches no other tool's session.
 void clearLeftover(){if(!session_)ControlTraceW(0,Name,reset(),EVENT_TRACE_CONTROL_STOP);}
};
}
