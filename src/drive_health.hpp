#pragma once
#include "knowledge_base.hpp"
#include "report_privacy.hpp"
// Drive health as the drive itself reports it, read-only: the ATA SMART status, attributes, thresholds and Device Statistics
// log, and the NVMe health log. FACE's storage tests, Disk Image's disk cards and the Drive Health window share these reads.
// They need a handle to \\.\PhysicalDriveN opened with read and write access, which Windows grants only to administrators;
// nothing is ever written to the drive (no SMART enable/disable, no self-test, no write command).
#include <windows.h>
#include <winioctl.h>
#include <climits>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include "../resources/build_version.hpp"
namespace drive_health {
// Bench rules (defaults; the user may change them): an ATA drive at or above HotCelsius, or any drive at or above WornPercent
// of its rated write endurance, is Watch.
constexpr int HotCelsius=60,WornPercent=90;
// 1 OK, 0 the drive predicts its own failure (threshold exceeded), -1 no answer.
inline int ataStatus(HANDLE control){if(control==INVALID_HANDLE_VALUE)return -1;SENDCMDINPARAMS in{};auto&r=in.irDriveRegs;r.bFeaturesReg=RETURN_SMART_STATUS;r.bCylLowReg=SMART_CYL_LOW;r.bCylHighReg=SMART_CYL_HI;r.bDriveHeadReg=0xA0;r.bCommandReg=SMART_CMD;
 std::vector<BYTE> reply(sizeof(SENDCMDOUTPARAMS)+sizeof(IDEREGS));DWORD got=0;if(!DeviceIoControl(control,SMART_SEND_DRIVE_COMMAND,&in,sizeof(in)-1,reply.data(),DWORD(reply.size()),&got,nullptr))return -1;
 auto o=reinterpret_cast<SENDCMDOUTPARAMS*>(reply.data());if(o->DriverStatus.bDriverError||got<FIELD_OFFSET(SENDCMDOUTPARAMS,bBuffer)+sizeof(IDEREGS))return -1;IDEREGS s{};memcpy(&s,o->bBuffer,sizeof(s));
 return s.bCylLowReg==0xF4&&s.bCylHighReg==0x2C?0:s.bCylLowReg==SMART_CYL_LOW&&s.bCylHighReg==SMART_CYL_HI?1:-1;}
// An NVMe log page (2 = SMART / health information) through the Windows in-box driver.
inline bool nvmeLog(HANDLE control,BYTE id,void*out,DWORD n){if(control==INVALID_HANDLE_VALUE)return false;const size_t head=FIELD_OFFSET(STORAGE_PROPERTY_QUERY,AdditionalParameters)+sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA);std::vector<BYTE> b(head+n);
 auto q=reinterpret_cast<STORAGE_PROPERTY_QUERY*>(b.data());q->PropertyId=StorageDeviceProtocolSpecificProperty;q->QueryType=PropertyStandardQuery;
 auto p=reinterpret_cast<STORAGE_PROTOCOL_SPECIFIC_DATA*>(q->AdditionalParameters);p->ProtocolType=ProtocolTypeNvme;p->DataType=NVMeDataTypeLogPage;p->ProtocolDataRequestValue=id;p->ProtocolDataOffset=sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA);p->ProtocolDataLength=n;
 DWORD got=0;if(!DeviceIoControl(control,IOCTL_STORAGE_QUERY_PROPERTY,b.data(),DWORD(b.size()),b.data(),DWORD(b.size()),&got,nullptr))return false;
 auto d=reinterpret_cast<STORAGE_PROTOCOL_DATA_DESCRIPTOR*>(b.data());auto&r=d->ProtocolSpecificData;const size_t at=FIELD_OFFSET(STORAGE_PROTOCOL_DATA_DESCRIPTOR,ProtocolSpecificData)+size_t(r.ProtocolDataOffset);
 if(got<sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR)||r.ProtocolDataLength<n||at+n>b.size()||at+n>got)return false;memcpy(out,b.data()+at,n);return true;}
// SMART READ DATA (D0h), READ THRESHOLDS (D1h) or READ LOG (D5h) through SMART_RCV_DRIVE_DATA, a data-in command (as WDIAG's
// Physical::ata); `out` receives pages*512 bytes.
inline bool smartRead(HANDLE control,BYTE feature,BYTE address,BYTE pages,void*out){if(control==INVALID_HANDLE_VALUE||!pages)return false;const DWORD size=DWORD(pages)*512;
 SENDCMDINPARAMS in{};in.cBufferSize=size;auto&r=in.irDriveRegs;r.bFeaturesReg=feature;r.bSectorCountReg=pages;r.bSectorNumberReg=feature==SMART_READ_LOG?address:1;r.bCylLowReg=SMART_CYL_LOW;r.bCylHighReg=SMART_CYL_HI;r.bDriveHeadReg=0xA0;r.bCommandReg=SMART_CMD;
 std::vector<BYTE> reply(sizeof(SENDCMDOUTPARAMS)+size);DWORD got=0;if(!DeviceIoControl(control,SMART_RCV_DRIVE_DATA,&in,sizeof(in)-1,reply.data(),DWORD(reply.size()),&got,nullptr))return false;
 auto o=reinterpret_cast<SENDCMDOUTPARAMS*>(reply.data());if(o->DriverStatus.bDriverError||got<FIELD_OFFSET(SENDCMDOUTPARAMS,bBuffer)+size)return false;memcpy(out,o->bBuffer,size);return true;} // a short answer is no answer: zero-filled data would read as a healthy drive
// Little-endian counter of n bytes (NVMe counters are 16 bytes), saturating at LLONG_MAX.
inline long long counter(const BYTE*p,int n){uint64_t v=0;for(int i=n;i--;){if(v>>56)return LLONG_MAX;v=v<<8|p[i];}return v>uint64_t(LLONG_MAX)?LLONG_MAX:(long long)v;}
// level -1 not available, 0 Good, 1 Watch, 2 Replace. -1 in a value means the drive did not report it.
struct Verdict {int level=-1;std::wstring text;int celsius=-1,used=-1,critical=-1,spare=-1,spareThreshold=-1;long long hours=-1,reallocated=-1,pending=-1,uncorrectable=-1,mediaErrors=-1;std::wstring reason;long long unsafeShutdowns=-1,errorEntries=-1;};
inline bool hasFigures(const Verdict&v){return v.level>=0||v.celsius>=0||v.used>=0||v.hours>=0||v.reallocated>=0||v.pending>=0||v.uncorrectable>=0;}
inline const wchar_t* word(int level){return level==0?L"Good":level==1?L"Watch":level==2?L"Replace":L"Not available";}
inline const wchar_t*const needsAdmin=L"Needs administrator.";
inline const wchar_t*const noAnswer=L"The drive or its adapter did not return health data (USB adapters and RAID/RST often block it).";
inline const wchar_t*const noCardHealth=L"Memory cards do not report health.";
inline const wchar_t*const noAtaStatus=L"The drive returned partial SMART data. Its overall SMART status is unavailable.";
// Why a drive gave no health data: SD and MMC cards never do, so the adapter hint would mislead.
inline const wchar_t* noAnswerFor(const std::wstring&bus){return bus==L"SD"||bus==L"MMC"?noCardHealth:noAnswer;}
// The most severe finding wins the reason; findings of the same level are listed together.
inline void flag(Verdict&v,int level,const std::wstring&why){if(level>v.level){v.level=level;v.reason=why;}else if(level==v.level)v.reason+=(v.reason.empty()?L"":L" ")+why;}
inline void wear(Verdict&v){if(v.used>=100)flag(v,2,L"Rated write endurance is used up ("+std::to_wstring(v.used)+L"% used).");else if(v.used>=WornPercent)flag(v,1,std::to_wstring(v.used)+L"% of rated write endurance is used.");}
inline Verdict finish(Verdict v){if(v.level==0&&v.reason.empty())v.reason=L"The drive reports no problems.";v.text=L"Health: "+std::wstring(word(v.level))+(v.used>=0?L" ("+std::to_wstring(v.used)+L"% used)":L"");return v;}
// NVMe SMART / Health Information log (02h): [0] critical warning, [1-2] composite temperature (K), [3] available spare %,
// [4] spare threshold %, [5] percentage used, [128-143] power-on hours, [160-175] media and data integrity errors.
inline Verdict judgeNvme(const BYTE*log){Verdict v;v.level=0;v.critical=log[0];const int kelvin=log[1]|log[2]<<8;v.celsius=kelvin?kelvin-273:-1;v.spare=log[3];v.spareThreshold=log[4];v.used=log[5];v.hours=counter(log+128,16);v.mediaErrors=counter(log+160,16);v.unsafeShutdowns=counter(log+144,16);v.errorEntries=counter(log+176,16);
 for(int b=0;b<6;++b)if(v.critical>>b&1)flag(v,b==1?1:2,std::wstring(L"Critical warning: ")+knowledge::nvmeWarnings[b].meaning+L".");
 if(v.spareThreshold&&v.spare<v.spareThreshold&&!(v.critical&1))flag(v,2,L"Spare blocks are below the drive's threshold ("+std::to_wstring(v.spare)+L"% of "+std::to_wstring(v.spareThreshold)+L"%).");
 wear(v);if(v.mediaErrors>0)flag(v,1,std::to_wstring(v.mediaErrors)+L" media errors recorded.");return finish(v);}
// ATA: status from RETURN SMART STATUS; attributes/thresholds are the 512-byte SMART data blocks (30 entries of 12 bytes from
// offset 2: id, flags (bit 0 pre-failure), current, worst, 6 raw bytes; thresholds: id, threshold); stats is the 8-page
// Device Statistics log 04h. Only a positive SMART status supports a Good verdict.
inline Verdict judgeAta(int status,const BYTE*attributes=nullptr,const BYTE*thresholds=nullptr,const BYTE*stats=nullptr){Verdict v;bool hasAttributes=false;
 if(status==1)v.level=0;
 if(status==0)flag(v,2,L"SMART status: the drive predicts its own failure.");
 if(attributes)for(int i=0;i<30;++i){const BYTE*e=attributes+2+i*12;const unsigned id=e[0],current=e[3],worst=e[4];const bool prefail=e[1]&1;if(!id)continue;hasAttributes=true;const long long raw=counter(e+5,4);
  if(id==9)v.hours=raw;else if(id==5)v.reallocated=raw;else if(id==197)v.pending=raw;else if(id==198)v.uncorrectable=raw;else if((id==194||(id==190&&v.celsius<0))&&e[5])v.celsius=e[5];
  unsigned limit=0;if(thresholds)for(int j=0;j<30;++j)if(thresholds[2+j*12]==id)limit=thresholds[3+j*12];
  // Thresholds and values 0, FEh and FFh are defined as not comparable.
  if(limit&&limit<0xFE&&current&&current<0xFE){if(current<=limit)flag(v,prefail?2:1,L"Attribute "+std::to_wstring(id)+(prefail?L" (pre-failure)":L" (old-age)")+L" is at its threshold.");
   else if(worst&&worst<=limit)flag(v,1,L"Attribute "+std::to_wstring(id)+L" reached its threshold in the past.");}}
 if(v.pending>0)flag(v,2,std::to_wstring(v.pending)+knowledge::healthField(knowledge::ataHealth,197).meaning);
 if(v.uncorrectable>0)flag(v,2,std::to_wstring(v.uncorrectable)+knowledge::healthField(knowledge::ataHealth,198).meaning);
 if(v.reallocated>0)flag(v,1,std::to_wstring(v.reallocated)+knowledge::healthField(knowledge::ataHealth,5).meaning);
 if(v.celsius>=HotCelsius)flag(v,1,L"Running hot: "+std::to_wstring(v.celsius)+L" \u00B0C.");
 // Device Statistics page 07h, qword at 8: Percentage Used Endurance Indicator, used only when supported (bit 63) and valid (bit 62).
 if(stats){const BYTE*page=stats+7*512;uint64_t q=0;for(int i=8;i--;)q=q<<8|page[8+i];if(page[2]==7&&q>>63&1&&q>>62&1)v.used=int(q&0xFF);}
 wear(v);
 if(v.level<0){
  if(!hasAttributes&&v.used<0)return v;
  v.reason=noAtaStatus;
 }
 return finish(v);}
inline Verdict read(const std::wstring&path,const std::wstring&bus){HANDLE h=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
 if(h==INVALID_HANDLE_VALUE){Verdict v;const bool denied=GetLastError()==ERROR_ACCESS_DENIED;v.reason=denied?needsAdmin:noAnswer;if(denied)v.text=L"Health: needs administrator";return v;}
 Verdict v;BYTE log[512];
 if(bus==L"NVMe"){if(nvmeLog(h,2,log,sizeof(log)))v=judgeNvme(log);}
 else if(bus!=L"SD"&&bus!=L"MMC"){std::vector<BYTE> a(512),t(512),s(4096);const bool attributes=smartRead(h,READ_ATTRIBUTES,0,1,a.data()),limits=attributes&&smartRead(h,READ_THRESHOLDS,0,1,t.data()),stats=attributes&&smartRead(h,SMART_READ_LOG,4,8,s.data());
  // RETURN SMART STATUS goes through SMART_SEND_DRIVE_COMMAND (a non-data status query), so it stays limited to SATA/ATA as before.
  v=judgeAta(ataStatus(bus==L"SATA"||bus==L"ATA"?h:INVALID_HANDLE_VALUE),attributes?a.data():nullptr,limits?t.data():nullptr,stats?s.data():nullptr);
  if(v.level<0&&nvmeLog(h,2,log,sizeof(log)))v=judgeNvme(log);} // an NVMe drive behind RAID/RST may still answer
 CloseHandle(h);if(v.level<0&&v.reason.empty())v.reason=noAnswerFor(bus);return v;}
// ---- Drive Health window and its plain-text report ----
struct Drive {std::wstring name,model,serial,bus,size,mounts;Verdict health;
 std::wstring since,changes,trend,notice;
 long long newErrors=0;
};
// One figure for the card and the report; level as in Verdict (-1: neutral or not reported).
struct Stat {const wchar_t*label;std::wstring value;int level;};
inline std::wstring grouped(long long x){std::wstring s=std::to_wstring(x);for(size_t i=s.size();i>3;i-=3)s.insert(i-3,L",");return s;}
// `window` writes the degree sign on the card; the ASCII report keeps "C".
inline std::vector<Stat> stats(const Drive&d,bool window=false){const auto&v=d.health;const bool nvme=d.bus==L"NVMe"||v.critical>=0;const std::wstring none=L"Not reported";
 auto n=[&](long long x,const wchar_t*unit){return x<0?none:std::to_wstring(x)+unit;};auto lv=[](long long x,long long watch,long long replace){return x<0?-1:x>=replace?2:x>=watch?1:0;};
 std::vector<Stat> s{{knowledge::healthField(knowledge::nvmeHealth,1).label,n(v.celsius,window?L" \u00B0C":L" C"),v.celsius<0?-1:nvme?(v.critical>=0&&v.critical&2?1:0):lv(v.celsius,HotCelsius,LLONG_MAX)},{knowledge::healthField(knowledge::nvmeHealth,128).label,v.hours<0?none:grouped(v.hours),-1},{knowledge::healthField(knowledge::nvmeHealth,5).label,n(v.used,L"% used"),lv(v.used,WornPercent,100)}};
 if(nvme){wchar_t hex[8];swprintf_s(hex,L"0x%02X",unsigned(v.critical&0xFF));
  s.push_back({knowledge::healthField(knowledge::nvmeHealth,0).label,v.critical<0?none:v.critical?std::wstring(hex):L"None",v.critical<0?-1:v.critical&0x3D?2:v.critical?1:0});
  s.push_back({knowledge::healthField(knowledge::nvmeHealth,160).label,n(v.mediaErrors,L""),lv(v.mediaErrors,1,LLONG_MAX)});
  s.push_back({knowledge::healthField(knowledge::nvmeHealth,3).label,v.spare<0?none:std::to_wstring(v.spare)+L"% / "+std::to_wstring(v.spareThreshold)+L"%",v.spare<0?-1:v.spareThreshold&&v.spare<v.spareThreshold?2:0});}
 else{s.push_back({knowledge::healthField(knowledge::ataHealth,5).label,n(v.reallocated,L""),lv(v.reallocated,1,LLONG_MAX)});s.push_back({knowledge::healthField(knowledge::ataHealth,197).label,n(v.pending,L""),lv(v.pending,1,1)});s.push_back({knowledge::healthField(knowledge::ataHealth,198).label,n(v.uncorrectable,L""),lv(v.uncorrectable,1,1)});}
 return s;}
inline std::wstring ascii(std::wstring s){for(size_t p;(p=s.find(L'\u00B0'))!=std::wstring::npos;)s.erase(p,1); // the card writes "°C", the report keeps "C"
 for(auto&c:s)if(c<32||c>126)c=c==L'\t'?L' ':L'?';return s;}
// "  Label:  value" with the value word-wrapped under itself, so no line passes 80 columns.
inline void line(std::wstring&out,const wchar_t*label,const std::wstring&value){std::wstring head=L"  "+std::wstring(label)+(*label?L":":L""),rest=ascii(value.empty()?L"-":value);head.resize(22,L' ');
 while(!rest.empty()){size_t n=rest.size();if(n>58){n=rest.rfind(L' ',58);if(n==std::wstring::npos||!n)n=58;}out+=head+rest.substr(0,n)+L"\r\n";rest.erase(0,n);while(!rest.empty()&&rest[0]==L' ')rest.erase(0,1);head.assign(22,L' ');}}
// One disk as plain text: the report section and the card's accessible name.
inline std::wstring driveBlock(const Drive&d,bool share=false){
 const auto scrub=[share](const std::wstring& value){return share?report_privacy::redact(value):value;};
 const auto serial=share?report_privacy::maskedSerial(d.serial):d.serial;
 std::wstring o=ascii(scrub(d.model.empty()?d.name:d.name+L"  "+d.model)).substr(0,80)+L"\r\n";
 line(o,L"Verdict",drive_health::word(d.health.level));line(o,L"Why",scrub(d.health.reason));line(o,L"Bus",scrub(d.bus));line(o,L"Size",scrub(d.size));line(o,L"Serial",scrub(serial));if(!share)line(o,L"Mounted as",d.mounts);
 if(hasFigures(d.health))for(auto&s:stats(d))line(o,s.label,s.value);
 if(!d.since.empty())line(o,L"Since last visit",d.since);
 for(const auto& value:{d.changes,d.trend,d.notice})if(!value.empty())line(o,L"",value);
 for(const auto& [code,count]:{std::pair{144u,d.health.unsafeShutdowns},std::pair{176u,d.health.errorEntries}}){
  if(count<0)continue;
  const auto& field=knowledge::healthField(knowledge::nvmeHealth,code);
  line(o,field.label,grouped(count)+L". "+field.meaning);
 }
 return o;}
inline std::wstring reportText(const std::vector<Drive>&drives,bool elevated,const std::wstring&stamp,bool pe=false){std::wstring o=L"Waymark Drive Health\r\n";
 line(o,L"Version",WAYMARK_VERSION_TEXT);line(o,L"Date",stamp);line(o,L"Administrator",elevated?L"yes":L"no");
 line(o,L"Note",pe?L"Drive settings are unchanged. History is not saved in Waymark PE.":L"Drive settings are unchanged. Health history is saved locally on this PC when available.");
 if(drives.empty())o+=L"\r\nNo disks found.\r\n";for(auto&d:drives)o+=L"\r\n"+report_privacy::maskKnown(driveBlock(d,true),d.serial);return o;}
}
