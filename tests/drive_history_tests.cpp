#define UNICODE
#define _UNICODE
#include "../src/drive_history.hpp"
#include <cassert>
#include <cstdio>
using namespace drive_history;
int main(){
 _set_error_mode(_OUT_TO_STDERR);
 constexpr Time t=134090954400000000;
 const auto usb=parse(1006,t,LR"(<Event><EventData>
 <Data Name="DiskNumber">2</Data><Data Name="Capacity">1000000000000</Data>
 <Data Name="BusType">7</Data><Data Name="Manufacturer">Samsung</Data><Data Name="Model">T7</Data>
 <Data Name='SerialNumber'> SECRET1234 </Data><Data Name="ParentId">USB\VID_1&amp;PID_2\SECRET1234</Data>
 <Data Name="PartitionId">{12345678-aaaa-bbbb-cccc-123456789abc}</Data></EventData></Event>)");
 DRIVE_LAYOUT_INFORMATION_EX layout{};layout.PartitionCount=1;layout.PartitionStyle=PARTITION_STYLE_GPT;
 auto& part=layout.PartitionEntry[0];part.PartitionStyle=PARTITION_STYLE_GPT;part.PartitionLength.QuadPart=4096;
 part.Gpt.PartitionId={0x12345678,0xaaaa,0xbbbb,{0xcc,0xcc,0x12,0x34,0x56,0x78,0x9a,0xbc}};
 auto asHex=[](const DRIVE_LAYOUT_INFORMATION_EX& l){
  Text hex;const auto* bytes=reinterpret_cast<const BYTE*>(&l);
  for(size_t i=0;i<sizeof(l);++i){wchar_t pair[3]{};swprintf_s(pair,L"%02x",bytes[i]);hex+=pair;}
  return hex;
 };
 Record disk;layoutIds(disk,asHex(layout));
 BYTE mapping[24]{};memcpy(mapping,"DMIO:ID:",8);memcpy(mapping+8,&part.Gpt.PartitionId,16);
 assert(disk.volumes==usb.volumes&&disk.volumes.count(mountedKey(mapping,24))==1);
 layout.PartitionStyle=part.PartitionStyle=PARTITION_STYLE_MBR;
 layout.Mbr.Signature=42;part.StartingOffset.QuadPart=1048576;
 memcpy(mapping,&layout.Mbr.Signature,4);memcpy(mapping+4,&part.StartingOffset,8);
 layoutIds(disk,asHex(layout));assert(disk.volumes.count(mountedKey(mapping,12))==1);
 assert(mountedKey(mapping,11).empty());
 auto nvme=parse(1006,t,LR"(<EventData><Data Name="DiskNumber">0</Data><Data Name="BusType">17</Data><Data Name="Capacity">512000000000</Data><Data Name="Model">Internal</Data><Data Name="SerialNumber">NVME9876</Data></EventData>)");
 assert(label(usb)==L"Samsung T7, USB, 1 TB, serial ...1234");
 assert(nvme.bus==L"NVMe"&&sizeLabel(nvme.bytes)==L"512 GB");
 auto out=parse(157,t+43*minute,LR"(<EventData><Data>\Device\Harddisk2\DR4</Data><Data>2</Data></EventData>)");
 assert(out.disk==L"2"&&parse(157,t,L"<Data Name='DiskNumber'>0</Data>").disk==L"0");
 assert(parse(157,t,L"<Data>\\Device\\HarddiskVolume2</Data>").disk.empty());
 auto mount=parse(4,t+minute,LR"(<Data Name='DeviceName'>\Device\HarddiskVolume13</Data><Data Name='DeviceSerialNumber'>SECRET1234</Data>)");
 auto letter=parse(98,t+2*minute,LR"(<Data Name='VolumeName'>E:</Data><Data Name='DeviceName'>\Device\HarddiskVolume13</Data>)");
 auto blocked=parse(225,out.time,LR"(<Data Name='DeviceInstanceId'>USB\VID_1&amp;PID_2\SECRET1234</Data>)");
 History h;h.partitionAvailable=h.systemAvailable=true;
 build(h,{out,usb,nvme,letter,mount,blocked});
 auto event=[](const History& history,Time time,Text message,Text xml=L""){
  win_events::Event e{time,2,50,L"System",L"Ntfs",message};e.storageXml=xml;identify(e,history);return e;
 };
 auto named=event(h,out.time,L"Delayed Write Failed on E:");
 assert(named.driveName==usb.model&&named.driveDetail.find(L"blocked removal")!=Text::npos);
 assert(named.driveDetail.find(L"SECRET")==Text::npos&&named.driveDetail.find(timeText(out.time))!=Text::npos);
 assert(event(h,out.time,L"Disk 0").driveName==nvme.model);
 // No drive in the event: a drive removed within 2 minutes is named as likely; later removals are not.
 auto unnamed=event(h,out.time+minute,L"{Delayed Write Failed} Windows was unable to save all the data for the file .");
 assert(unnamed.driveName==L"Probably "+usb.model&&unnamed.driveDetail.rfind(L"Windows did not record which drive",0)==0);
 auto distant=event(h,out.time+10*minute,L"{Delayed Write Failed} Windows was unable to save all the data for the file .");
 assert(distant.driveName.empty()&&distant.driveDetail.find(L"no drive was removed within 2 minutes")!=Text::npos);
 assert(event(h,out.time,L"F:").driveName.empty());
 assert(event(h,out.time+10*minute,L"E:").driveName.empty());
 assert(event(h,t,L"",L"<Data Name='PartitionGuid'>12345678-aaaa-bbbb-cccc-123456789abc</Data>").driveName==usb.model);
 auto list=seen(h);assert(list.size()==2&&list[0].count==1&&list[0].first==t&&list[0].last==out.time&&list[1].count==0);
 auto other=usb;other.serial=L"PRIVATE5678";other.parent.clear();
 History ambiguous;build(ambiguous,{usb,other,out});
 auto both=event(ambiguous,out.time,L"Disk 2");
 assert(both.driveName==L"Possible drives"&&both.driveDetail.find(L"...1234")!=Text::npos&&both.driveDetail.find(L"...5678")!=Text::npos);
 for(auto& row:seen(ambiguous))assert(!row.count);
 History reuse;other.time=t+minute;build(reuse,{usb,other,out});
 assert(event(reuse,t,L"Disk 2").driveDetail.find(L"5678")==Text::npos);
 assert(event(reuse,out.time,L"Disk 2").driveDetail.find(L"1234")==Text::npos);
 auto guidDrive=usb;guidDrive.volumes.insert(L"vol:12345678-aaaa-bbbb-cccc-123456789abc");
 auto mapped=parse(142,t+minute,LR"(<Data Name="VolumeGuid">12345678-aaaa-bbbb-cccc-123456789abc</Data><Data Name="VolumeName">E:</Data>)");
 History mappedHistory;build(mappedHistory,{guidDrive,mapped,out});
 assert(event(mappedHistory,out.time,L"E:").driveName==usb.model);
 auto replacement=mapped;replacement.time+=minute;replacement.volumes={L"e:",L"harddiskvolume41"};
 History remapped;build(remapped,{guidDrive,mapped,replacement,out});
 assert(event(remapped,out.time,L"E:").driveName.empty());
 auto again=usb;again.time=out.time+10*minute;
 auto second=out;second.time=again.time+minute;
 History reconnected;build(reconnected,{out,second,again,usb});
 assert(reconnected.sessions.size()==2&&seen(reconnected).size()==1&&seen(reconnected)[0].count==2);
 auto later=event(reconnected,second.time,L"Disk 2");
 assert(later.driveDetail.find(timeText(again.time))!=Text::npos);
 Record known;known.instance=L"usbstor\\disk\\instance";known.model=L"Cached USB";known.time=t;known.arrival=true;
 auto gone=known;gone.time=out.time;gone.arrival=false;gone.removed=true;
 History cached;build(cached,{known,gone});
 assert(seen(cached).size()==1&&seen(cached)[0].last==gone.time);
 auto pnp=win_events::Event{out.time,3,219,L"System",L"Microsoft-Windows-Kernel-PnP",L"Device USBSTOR\\Disk\\Instance"};
 pnp.storageXml=LR"(<Data Name="DriverName">USBSTOR\Disk\Instance</Data>)";
 identify(pnp,cached);assert(pnp.driveName==known.model&&pnp.message.find(L"Instance")==Text::npos);
 History rolled;build(rolled,{out,parse(1006,t,L"<EventData><Data Name='Capacity'/></EventData>")});
 assert(seen(rolled).empty()&&event(rolled,out.time,L"Disk 2").driveDetail.find(L"unknown")!=Text::npos);
 auto removed=parse(1006,out.time,L"<Data Name='Capacity'>0</Data><Data Name='PartitionTableBytes'>0</Data><Data Name='PartitionCount'>0</Data><Data Name='SerialNumber'>SECRET1234</Data>");
 History normal;build(normal,{usb,removed});
 assert(seen(normal).front().count==0&&normal.sessions.front().end==out.time);
 assert(!parse(1006,t,L"<Data Name='Capacity'>0</Data>").removed);
 assert(win_events::logPath(L"D:\\Windows",partition)==LR"(D:\Windows\System32\winevt\Logs\Microsoft-Windows-Partition%4Diagnostic.evtx)");
 assert(win_events::logPath(L"",partition)==partition);
 assert(report_privacy::maskedSerial(L"1234")==L"...");
 assert(report_privacy::maskKnown(L"serial secret1234",usb.serial)==L"serial ...1234");
 puts("PASS drive history, NTFS links, masked identities, ambiguity, reuse, offline paths");
}