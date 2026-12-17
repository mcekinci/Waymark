#pragma once
// Only rendered event fields and cached device properties. No volume handles.
#include "windows_events.hpp"
#include "report_privacy.hpp"
#include "pe_keyboard.hpp"
#include "hive_chooser.hpp"
#include <setupapi.h>
#include <devpropdef.h>
#include <winioctl.h>
#pragma comment(lib,"setupapi.lib")

namespace drive_history {
using Text=std::wstring;
using Time=std::int64_t;
using win_events::lower;
using win_events::timeText;
constexpr Time minute=win_events::ticksPerMinute;
constexpr auto partition=L"Microsoft-Windows-Partition/Diagnostic";
struct Record {
 Time time=0;
 unsigned id=0;
 Text model,bus,serial,disk,instance,parent,diskId;
 std::set<Text> volumes;
 std::uint64_t bytes=0;
 bool removed=false,arrival=false;
};
inline Text trim(Text value){
 auto start=value.find_first_not_of(L" \t\r\n");
 if(start==value.npos)return {};
 return value.substr(start,value.find_last_not_of(L" \t\r\n")-start+1);
}
inline bool decimal(const Text& s){return !s.empty()&&s.size()<20&&s.find_first_not_of(L"0123456789")==s.npos;}
inline Text guid(Text value){
 value=lower(value);
 if(value.size()==38&&value.front()==L'{'&&value.back()==L'}')value=value.substr(1,36);
 if(value.size()!=36||value==L"00000000-0000-0000-0000-000000000000")return {};
 for(size_t i=0;i<36;++i)if((i==8||i==13||i==18||i==23)?value[i]!=L'-':!iswxdigit(value[i]))return {};
 return value;
}
inline void volume(Record& r,Text value){
 value=lower(value);
 const auto at=value.find(L"volume{");
 auto g=guid(at==value.npos?value:value.substr(at+6,38));
 if(!g.empty()){r.volumes.insert(L"vol:"+g);return;}
 auto target=lower(win_events::storageTarget(value).label);
 if(target.size()==2&&target.back()==L':')r.volumes.insert(target);
 else if(target.rfind(L"harddiskvolume",0)==0)r.volumes.insert(target);
 else if(target.rfind(L"harddisk",0)==0&&r.disk.empty())r.disk=target.substr(8);
 else if(target.rfind(L"disk ",0)==0&&r.disk.empty())r.disk=target.substr(5);
}
inline Text mbrKey(DWORD signature,LONGLONG offset){
 if(!signature||offset<=0)return {};
 return L"mbr:"+std::to_wstring(signature)+L":"+std::to_wstring(offset);
}
inline Text gptKey(const GUID& id){
 wchar_t value[40]{};
 if(!StringFromGUID2(id,value,40)||guid(value).empty())return {};
 return L"part:"+guid(value);
}
inline Text mountedKey(const BYTE* bytes,DWORD length){
 if(length==24&&!memcmp(bytes,"DMIO:ID:",8)){
  GUID id{};memcpy(&id,bytes+8,sizeof(id));return gptKey(id);
 }
 if(length==12){
  DWORD signature=0;LONGLONG offset=0;
  memcpy(&signature,bytes,4);memcpy(&offset,bytes+4,8);
  return mbrKey(signature,offset);
 }
 return {};
}
// Only resolve a persistent volume GUID here. A current DosDevices letter
// cannot tell us which device had that letter at the time of the fault.
inline void mapVolumes(std::vector<Record>& records){
 HKEY key{};
 if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\MountedDevices",0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS)return;
 std::multimap<Text,Text> volumes;
 for(DWORD i=0;;++i){
  wchar_t name[128]{};DWORD chars=128,type=0;BYTE value[24]{};DWORD length=sizeof(value);
  auto status=RegEnumValueW(key,i,name,&chars,nullptr,&type,value,&length);
  if(status==ERROR_MORE_DATA)continue;
  if(status!=ERROR_SUCCESS)break;
  if(type!=REG_BINARY||_wcsnicmp(name,L"\\??\\Volume",10))continue;
  auto id=guid(name+10),part=mountedKey(value,length);
  if(!id.empty()&&!part.empty())volumes.emplace(part,L"vol:"+id);
 }
 RegCloseKey(key);
 for(auto& r:records)if(r.id==1006)for(const auto& part:r.volumes){
  auto range=volumes.equal_range(part);
  for(auto it=range.first;it!=range.second;++it)r.volumes.insert(it->second);
 }
}
// PartitionTable is a hex DRIVE_LAYOUT_INFORMATION_EX on supported versions.
// Keep GPT partition IDs in a separate namespace from mount manager volume GUIDs.
inline void layoutIds(Record& r,const Text& hex){
 constexpr size_t header=offsetof(DRIVE_LAYOUT_INFORMATION_EX,PartitionEntry);
 if(hex.size()<2*header||hex.size()%2)return;
 std::vector<BYTE> data;
 for(size_t i=0;i<hex.size();i+=2){
  if(!iswxdigit(hex[i])||!iswxdigit(hex[i+1]))return;
  data.push_back(BYTE(wcstoul(hex.substr(i,2).c_str(),nullptr,16)));
 }
 DRIVE_LAYOUT_INFORMATION_EX h{};
 memcpy(&h,data.data(),header);
 if(h.PartitionCount>(data.size()-header)/sizeof(PARTITION_INFORMATION_EX))return;
 for(DWORD i=0;i<h.PartitionCount;++i){
  PARTITION_INFORMATION_EX p{};
  memcpy(&p,data.data()+header+i*sizeof(p),sizeof(p));
  if(DWORD(p.PartitionStyle)!=h.PartitionStyle||p.PartitionLength.QuadPart<=0)continue;
  Text key;
  if(p.PartitionStyle==PARTITION_STYLE_GPT)key=gptKey(p.Gpt.PartitionId);
  if(p.PartitionStyle==PARTITION_STYLE_MBR)key=mbrKey(h.Mbr.Signature,p.StartingOffset.QuadPart);
  if(!key.empty())r.volumes.insert(key);
 }
}
inline Text bus(const Text& value){
 static const wchar_t* names[]={L"",L"SCSI",L"ATAPI",L"ATA",L"1394",L"SSA",L"Fibre",L"USB",L"RAID",L"iSCSI",L"SAS",L"SATA",L"SD",L"MMC",L"Virtual",L"File",L"Spaces",L"NVMe",L"SCM",L"UFS"};
 auto n=decimal(value)?wcstoull(value.c_str(),nullptr,10):0;
 return n<std::size(names)?names[size_t(n)]:L"";
}
// EvtRender supplies the provider, event ID and FILETIME separately. Consume
// EventData only, including classic disk's two unnamed insertion strings.
inline Record parse(unsigned id,Time time,const Text& xml){
 Record r;r.id=id;r.time=time;
 std::map<Text,Text> fields;
 size_t pos=0,index=0;
 while((pos=xml.find(L"<Data",pos))!=xml.npos){
  const auto end=xml.find(L'>',pos);
  if(end==xml.npos)break;
  const auto tag=xml.substr(pos,end-pos);pos=end+1;
  if(tag.back()==L'/')continue;
  auto close=xml.find(L"</Data>",pos);
  if(close==xml.npos)break;
  auto name=tag.find(L"Name=");
  Text key=std::to_wstring(index++);
  if(name!=tag.npos&&name+6<tag.size())key=tag.substr(name+6,tag.find(tag[name+5],name+6)-name-6);
  auto value=trim(xml.substr(pos,close-pos));pos=close+7;
  for(size_t p=0;(p=value.find(L"&amp;",p))!=value.npos;++p)value.replace(p,5,L"&");
  fields[key]=value;
 }
 auto& f=fields;
 r.serial=f[L"SerialNumber"].empty()?f[L"DeviceSerialNumber"]:f[L"SerialNumber"];
 if(r.serial.find_first_not_of(L"0 -")==Text::npos||lower(r.serial)==L"unknown")r.serial.clear();
 r.model=f[L"Model"].empty()?f[L"ProductId"]:f[L"Model"];
 auto maker=f[L"Manufacturer"].empty()?f[L"VendorId"]:f[L"Manufacturer"];
 if(!maker.empty()&&!r.model.empty()&&lower(r.model).find(lower(maker))==Text::npos)r.model=maker+L" "+r.model;
 r.bus=bus(f[L"BusType"]);
 if(decimal(f[L"DiskNumber"]))r.disk=f[L"DiskNumber"];
 if(id==157){
  volume(r,f[L"0"]);
  if(r.disk.empty()&&decimal(f[L"1"]))r.disk=f[L"1"];
 }
 r.diskId=guid(f[L"DiskId"]);
 r.parent=lower(f[L"ParentId"]);
 for(auto k:{L"DeviceInstanceId",L"DeviceInstanceID",L"DeviceId",L"DeviceID",L"DriverName",L"InstanceId"})
  if(!f[k].empty()){r.instance=lower(f[k]);break;}
 for(auto k:{L"DriveLetter",L"VolumeName",L"VolumeCorrelationId",L"VolumeId",L"VolumeGuid",L"VolumeGUID",L"DeviceName",L"DevicePath",L"Volume",L"DriveName"})volume(r,f[k]);
 for(auto k:{L"PartitionId",L"PartitionGuid"})if(!guid(f[k]).empty())r.volumes.insert(L"part:"+guid(f[k]));
 if(f[L"DriveLetter"].size()==1&&iswalpha(f[L"DriveLetter"][0]))volume(r,f[L"DriveLetter"]+L":");
 if(id==1006){
  layoutIds(r,f[L"PartitionTable"]);
  if(decimal(f[L"Capacity"])){
   r.bytes=wcstoull(f[L"Capacity"].c_str(),nullptr,10);
   r.arrival=r.bytes>0;
   r.removed=!r.bytes&&f[L"PartitionTableBytes"]==L"0"&&f[L"PartitionCount"]==L"0";
  }
 }
 return r;
}
inline Text sizeLabel(std::uint64_t bytes){
 if(!bytes)return L"size unknown";
 wchar_t s[40]{};
 swprintf_s(s,L"%.3g %s",double(bytes)/(bytes>=1000000000000ull?1e12:1e9),bytes>=1000000000000ull?L"TB":L"GB");
 return s;
}
inline Text label(const Record& r){
 return report_privacy::maskKnown(r.model.empty()?L"Unknown model":r.model,r.serial)+L", "+
  (r.bus.empty()?L"bus unknown":r.bus)+L", "+sizeLabel(r.bytes)+
  (r.serial.empty()?L", serial unknown":L", serial "+report_privacy::maskedSerial(r.serial));
}
inline bool same(const Text& a,const Text& b){return !a.empty()&&a==b;}
inline bool intersects(const std::set<Text>& a,const std::set<Text>& b){
 for(const auto& v:a)if(b.count(v))return true;
 return false;
}
struct Session {Record device;Time start=0,end=0,until=0;unsigned unexpected=0;Time last=0;};
struct History {
 std::vector<Session> sessions;
 std::vector<Record> links;
 bool partitionAvailable=false,systemAvailable=false,partial=false,offline=false,noTarget=false;
};
inline bool matches(const Record& a,const Record& b){
 if(!a.diskId.empty()&&!b.diskId.empty()&&a.diskId!=b.diskId)return false;
 if(same(a.instance,b.instance)&&a.id==0&&b.id==0)return true;
 if(!a.instance.empty()&&!b.instance.empty()&&a.instance!=b.instance&&a.id==0&&b.id==0)return false;
 if(!a.serial.empty()&&!b.serial.empty()){
  if(a.id==1006&&b.id==1006&&a.bytes&&b.bytes&&a.bytes!=b.bytes)return false;
  return lower(a.serial)==lower(b.serial);
 }
 return same(a.instance,b.instance)||same(a.parent,b.instance)||same(a.instance,b.parent)||
        same(a.diskId,b.diskId)||same(a.parent,b.parent);
}
inline bool active(const Session& s,Time t){
 return t>=(s.start?s.start:s.device.time-minute)&&(!s.until||t<s.until)&&(!s.end||t<=s.end+3*minute);
}
inline void fill(Record& a,const Record& b){
 if(a.model.empty())a.model=b.model;
 if(a.serial.empty())a.serial=b.serial;
 if(a.bus.empty())a.bus=b.bus;
 if(a.instance.empty())a.instance=b.instance;
 if(a.disk.empty())a.disk=b.disk;
 if(a.diskId.empty())a.diskId=b.diskId;
 if(a.parent.empty())a.parent=b.parent;
 if(!a.bytes)a.bytes=b.bytes;
 a.volumes.insert(b.volumes.begin(),b.volumes.end());
}
inline void build(History& h,std::vector<Record> rows){
 // Close a session before processing the next arrival, even when the same
 // device reconnects on the same disk number. Never count eject vetoes.
 std::stable_sort(rows.begin(),rows.end(),[](const Record& a,const Record& b){
  if(a.time!=b.time)return a.time<b.time;
  return a.id==1006&&b.id!=1006;
 });
 std::vector<Record> surprises;
 for(const auto& r:rows){
  if(!r.time)continue;
  if(r.id==157){
   surprises.push_back(r);
   std::vector<Session*> hits;
   for(auto& s:h.sessions)if(same(s.device.disk,r.disk)&&active(s,r.time)&&
       (!s.end||std::abs(s.end-r.time)<=minute))hits.push_back(&s);
   if(hits.size()==1){auto& s=*hits.front();++s.unexpected;s.end=r.time;}
   continue;
  }
  if(r.id!=1006){h.links.push_back(r);continue;}
  Session* previous=nullptr;
  for(auto& s:h.sessions){
   if(s.until||s.device.time==r.time||(s.end&&(!r.removed||r.time-s.end>minute)))continue;
   if(!s.device.disk.empty()&&!r.disk.empty()&&s.device.disk!=r.disk)continue;
   if(matches(s.device,r)){if(previous){previous=nullptr;break;}previous=&s;}
  }
  if(previous){
   fill(previous->device,r);
   if(r.removed&&!previous->end)previous->end=r.time;
   if(r.arrival&&!previous->start)previous->start=r.time;
   previous->last=r.time;
   continue;
  }
  for(auto& s:h.sessions)if(s.device.time<r.time&&!s.until&&same(r.disk,s.device.disk))s.until=r.time;
  if(r.serial.empty()&&r.model.empty()&&r.diskId.empty()&&r.instance.empty()&&r.parent.empty())continue;
  Session session{r,r.arrival?r.time:0,r.removed?r.time:0};
  if(r.removed)for(auto it=surprises.rbegin();it!=surprises.rend()&&r.time-it->time<=minute;++it){
   if(!same(it->disk,r.disk))continue;
   bool assigned=false;
   for(const auto& old:h.sessions)if(same(old.device.disk,r.disk)&&active(old,it->time))assigned=true;
   if(!assigned)session.unexpected=1;
   break;
  }
  h.sessions.push_back(std::move(session));
 }
 for(const auto& r:h.links){
  if(r.id==225||r.id==219||(r.serial.empty()&&r.instance.empty()))continue;
  bool found=false;
  for(auto& s:h.sessions){
   if(!matches(s.device,r))continue;
   if(!active(s,r.time)&&!(s.start&&r.time<s.start&&s.start-r.time<=minute))continue;
   if(r.arrival&&s.end&&r.time>s.end)continue;
   fill(s.device,r);found=true;
   if(r.removed&&!s.end)s.end=r.time;
   if(r.arrival&&(!s.start||r.time<s.start))s.start=r.time;
   s.last=(std::max)(s.last,r.time);
  }
  if(!found&&!r.model.empty())h.sessions.push_back({r,r.arrival?r.time:0,r.removed?r.time:0});
 }
}
// A drive letter needs a recorded mapping, never just a nearby removal.
// NTFS mount records can bridge DeviceName to DeviceSerialNumber. Follow
// only the most recent binding of a reused letter, within the same session.
inline void identify(win_events::Event& e,const History& h){

 const bool pnp=win_events::has(e.provider,L"Kernel-PnP")&&(e.id==225||e.id==219);
 if(!pnp&&win_events::classify(e)!=win_events::Storage)return;
 e.driveName.clear();e.driveDetail.clear();
 auto target=parse(e.id,e.time,e.storageXml);e.storageXml.clear();
 if(target.volumes.empty()&&target.disk.empty())volume(target,e.message);
 // Never pass device-instance suffixes or raw serial fields to the clipboard,
 // including the native edit control's selection-copy path.
 if(pnp&&!target.instance.empty()){
  auto slash=target.instance.rfind(L'\\');
  if(slash!=Text::npos&&slash>target.instance.find(L'\\'))
   e.message=report_privacy::maskKnown(e.message,target.instance.substr(slash+1));
 }
 e.message=report_privacy::maskKnown(e.message,target.serial);
 for(const auto& s:h.sessions)if(!s.device.serial.empty())e.message=report_privacy::maskKnown(std::move(e.message),s.device.serial);
 std::vector<const Session*> hits;
 Time newest=0;
 for(auto& link:h.links)if(link.time<=e.time&&intersects(target.volumes,link.volumes))newest=(std::max)(newest,link.time);
 std::vector<const Record*> bindings;
 for(const auto& link:h.links)if(link.time==newest&&intersects(target.volumes,link.volumes))bindings.push_back(&link);
 for(auto& s:h.sessions){
  if(!active(s,e.time))continue;
  const auto& d=s.device;
  if(!target.disk.empty()&&!d.disk.empty()&&d.disk!=target.disk)continue;
  if(!target.diskId.empty()&&!d.diskId.empty()&&target.diskId!=d.diskId)continue;
  if(!target.serial.empty()&&!d.serial.empty()&&!matches(d,target))continue;
  if(!target.disk.empty()&&win_events::is(e.provider,L"disk")&&e.id==157&&s.end&&std::abs(s.end-e.time)>minute)continue;
  bool match=matches(d,target)||same(d.disk,target.disk)||intersects(d.volumes,target.volumes);
  for(const auto* binding:bindings){
   const auto& link=*binding;
   if(!active(s,link.time))continue;
   if(!link.serial.empty()&&!d.serial.empty()&&!matches(d,link))continue;
   if(matches(d,link)||same(d.disk,link.disk)||intersects(d.volumes,link.volumes))match=true;
  }
  if(match)hits.push_back(&s);
 }
 // Windows often records no drive for lost writes. A drive removed within 2 minutes is the likely one, never a certain one.
 const bool likely=hits.empty()&&!pnp&&target.volumes.empty()&&target.disk.empty()&&target.serial.empty()&&(win_events::delayedWrite(e)||win_events::flushFailed(e));
 if(likely)for(const auto& s:h.sessions)if(s.end&&std::abs(s.end-e.time)<=2*minute)hits.push_back(&s);
 if(hits.empty()){
  if(!pnp)e.driveDetail=h.partial?L"Drive unknown. Some history could not be read.":!h.partitionAvailable?L"Drive unknown. No partition history was available.":likely?L"Drive unknown. Windows recorded no matching disk or volume, and no drive was removed within 2 minutes.":L"Drive unknown. Windows recorded no matching disk or volume in this period.";
  return;
 }
 e.driveName=hits.size()>1?L"Possible drives":(likely?L"Probably ":L"")+report_privacy::maskKnown(hits.front()->device.model,hits.front()->device.serial);
 if(likely)e.driveDetail=L"Windows did not record which drive this was. Removed within 2 minutes of the failure: ";
 else if(hits.size()>1)e.driveDetail=L"Possible drives: ";
 for(const auto* s:hits){
  e.driveDetail+=label(s->device)+L".";
  if(s->start)e.driveDetail+=L" Connected "+timeText(s->start)+L".";
  else e.driveDetail+=L" Connection time unknown.";
  if(s->end)e.driveDetail+=L" Disconnected "+timeText(s->end)+L".";
  else if(win_events::delayedWrite(e))e.driveDetail+=L" Disconnect time unknown.";
  for(const auto& link:h.links)if((link.id==225||link.id==219)&&matches(s->device,link)&&std::abs(e.time-link.time)<=3*minute){
   e.driveDetail+=link.id==225?L" Windows reported a blocked removal.":L" Windows reported a driver load failure.";break;
  }
  e.driveDetail+=L" ";
 }
 e.driveDetail=trim(e.driveDetail);
 if(h.partial)e.driveDetail+=L" Some history could not be read.";
 else if(!h.partitionAvailable)e.driveDetail+=L" No partition history was available.";
}
struct Seen {Record device;Time first,last;unsigned count;};
inline std::vector<Seen> seen(const History& h){
 std::vector<Seen> result;
 for(const auto& s:h.sessions){
  const auto first=s.start?s.start:s.device.time,last=(std::max)({s.end,s.last,s.device.time});
  auto at=std::find_if(result.begin(),result.end(),[&](const Seen& row){return matches(row.device,s.device);});
  if(at==result.end())result.push_back({s.device,first,last,s.unexpected});
  else{fill(at->device,s.device);at->first=(std::min)(at->first,first);at->last=(std::max)(at->last,last);at->count+=s.unexpected;}
 }
 std::stable_sort(result.begin(),result.end(),[](auto& a,auto& b){return a.last>b.last;});
 return result;
}
inline void devices(std::vector<Record>& rows,Time since){
 // GUID_DEVCLASS_DISKDRIVE, including non-present devices. Property keys
 // from devpkey.h (avoid defining all SDK GUIDs in every translation unit).
 constexpr GUID disks={0x4d36e967,0xe325,0x11ce,{0xbf,0xc1,0x08,0,0x2b,0xe1,0x03,0x18}};
 HDEVINFO set=SetupDiGetClassDevsW(&disks,nullptr,nullptr,0);
 if(set==INVALID_HANDLE_VALUE)return;
 struct Cleanup{HDEVINFO h;~Cleanup(){SetupDiDestroyDeviceInfoList(h);}} cleanup{set};
 SP_DEVINFO_DATA d{};d.cbSize=sizeof(d);
 for(DWORD i=0;SetupDiEnumDeviceInfo(set,i,&d);++i){
  wchar_t instance[512]{},name[512]{};DWORD type=0,caps=0;
  if(!SetupDiGetDeviceInstanceIdW(set,&d,instance,512,nullptr))continue;
  SetupDiGetDeviceRegistryPropertyW(set,&d,SPDRP_CAPABILITIES,&type,reinterpret_cast<BYTE*>(&caps),sizeof(caps),nullptr);
  Record r;r.instance=lower(instance);
  if(r.instance.rfind(L"usbstor\\",0)==0)r.bus=L"USB";
  else if(!(caps&4))continue; // CM_DEVCAP_REMOVABLE
  if(!SetupDiGetDeviceRegistryPropertyW(set,&d,SPDRP_FRIENDLYNAME,&type,reinterpret_cast<BYTE*>(name),sizeof(name),nullptr)||type!=REG_SZ)continue;
  r.model=name;
  constexpr DEVPROPKEY parent={{0x4340a6c5,0x93fa,0x4706,{0x97,0x2c,0x7b,0x64,0x80,0x08,0xa5,0xa7}},8};
  DEVPROPTYPE parentType=0;
  if(SetupDiGetDevicePropertyW(set,&d,&parent,&parentType,reinterpret_cast<BYTE*>(name),sizeof(name),nullptr,0)&&parentType==DEVPROP_TYPE_STRING&&
     lower(name).rfind(L"usb\\",0)==0){r.parent=lower(name);r.bus=L"USB";}
  for(DWORD pid:{102u,103u}){ // DEVPKEY_Device_LastArrivalDate / LastRemovalDate
   const DEVPROPKEY key={{0x83da6326,0x97a6,0x4088,{0x94,0x53,0xa1,0x92,0x3f,0x57,0x3b,0x29}},pid};
   DEVPROPTYPE kind=0;
   if(!SetupDiGetDevicePropertyW(set,&d,&key,&kind,reinterpret_cast<BYTE*>(&r.time),sizeof(r.time),nullptr,0)||
      kind!=DEVPROP_TYPE_FILETIME||r.time<since)continue;
   r.arrival=pid==102;r.removed=!r.arrival;rows.push_back(r);
  }
 }
}
inline bool source(Text& root){
 root.clear();
 if(!pe_keyboard::isPE())return true;
 auto installs=hive_chooser::find(L"SYSTEM");
 if(installs.size()!=1)return false;
 root=installs.front().windows;return true;
}
inline History read(const Text& root,int days=7){
 History h;h.offline=!root.empty();
 std::vector<Record> rows;
 win_events::Handle context(EvtCreateRenderContext(0,nullptr,EvtRenderContextSystem));
 if(!context.h)return h;
 auto query=[&](const wchar_t* channel,const Text& filter){
  auto xpath=L"*[System[("+filter+L") and TimeCreated[timediff(@SystemTime) <= "+std::to_wstring(std::uint64_t(days)*86400000)+L"]]]";
  win_events::Handle q(EvtQuery(nullptr,win_events::logPath(root,channel).c_str(),xpath.c_str(),
     (h.offline?EvtQueryFilePath:EvtQueryChannelPath)|EvtQueryReverseDirection));
  if(!q.h)return false;
  EVT_HANDLE item{};DWORD got=0;
  for(int i=0;i<4096;++i){
   if(!EvtNext(q.h,1,&item,2000,0,&got)){
    if(GetLastError()!=ERROR_NO_MORE_ITEMS)h.partial=true;
    return true;
   }
   win_events::Handle event(item);
   EVT_VARIANT data[256]{};DWORD used=0,count=0;
   if(!EvtRender(context.h,item,EvtRenderEventValues,sizeof(data),data,&used,&count)||count<=EvtSystemTimeCreated||
      data[EvtSystemTimeCreated].Type!=EvtVarTypeFileTime||data[EvtSystemEventID].Type!=EvtVarTypeUInt16){h.partial=true;continue;}
   auto xml=win_events::eventXml(item);
   if(xml.empty()){h.partial=true;continue;}
   rows.push_back(parse(data[EvtSystemEventID].UInt16Val,Time(data[EvtSystemTimeCreated].FileTimeVal),xml));
  }
  h.partial=true;return true;
 };
 query(partition,L"EventID=1006 and Provider[@Name='Microsoft-Windows-Partition']");
 h.partitionAvailable=!rows.empty();
 h.systemAvailable=query(L"System",L"(Provider[@Name='disk'] and EventID=157) or (Provider[@Name='Microsoft-Windows-Kernel-PnP'] and (EventID=219 or EventID=225)) or (Provider[@Name='Microsoft-Windows-Ntfs'] and EventID=98)");
 query(L"Microsoft-Windows-Ntfs/Operational",L"EventID=4 or EventID=142 or EventID=145");
 if(!h.offline){
  mapVolumes(rows);
  FILETIME now{};GetSystemTimeAsFileTime(&now);
  devices(rows,Time(now.dwHighDateTime)*4294967296ll+now.dwLowDateTime-days*24*60*minute);
 }
 build(h,std::move(rows));return h;
}
}
