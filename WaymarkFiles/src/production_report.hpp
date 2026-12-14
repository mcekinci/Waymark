#pragma once
#include "os_display_name.hpp"
// Production Report: the build sheet printed for each finished computer (order ID on top, one page of hardware facts).
// Laid out as a classic printed build sheet, fixed for paper: the header is
// part of the text, labels are padded with spaces (tabs vanished in print), no line passes 80 characters and every line
// ends with CR LF. Facts come from Windows only (SMBIOS, registry, SetupAPI, DXGI, EDID, storage IOCTLs, PDH); values
// that need a kernel driver (multipliers, bus clock, memory timings) are not shown.
#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <devguid.h>
#include <dxgi.h>
#include <pdh.h>
#include <winioctl.h>
#include <ntddscsi.h>
#include <intrin.h>
#include <string>
#include <vector>
#include <utility>
#include <map>
#include <set>
#include <algorithm>
#include <cwchar>
#pragma comment(lib,"setupapi.lib")
#pragma comment(lib,"version.lib")
#pragma comment(lib,"advapi32.lib")
namespace production {
struct Gpu {std::wstring name,pnp,type,description,ram,driver;};
struct Facts {std::wstring computer,serial,cpu,clock,motherboard,bios,chipset,memory,os,monitorName,monitorPart,bluetooth;
 std::vector<std::wstring> modules,sound,network,otherOs;std::vector<std::pair<std::wstring,std::wstring>> graphics,drives;Gpu gpu;};
// ---------- layout ----------
constexpr size_t width=80;
// One label + value, wrapped under the value at the last space, '\', '&' or ',' before column 80 (cut if none).
inline std::wstring line(const std::wstring&label,size_t pad,std::wstring value){std::wstring out,head=label;head.resize(pad,L' ');
 for(bool first=true;;first=false){std::wstring lead=first?head:std::wstring(pad,L' ');if(lead.size()+value.size()<=width){out+=lead+value+L"\r\n";return out;}
  const size_t room=width-lead.size();size_t cut=std::wstring::npos;for(size_t i=room;i>room/2;--i)if(value[i-1]==L' '&&(value[i]==L'('||value[i]==L'[')){cut=i;break;} // keep "(...)" and "[...]" whole
  for(const wchar_t*breaks:{L" ",L"\\",L"&,"}){if(cut!=std::wstring::npos)break;for(size_t i=room;i>room/3;--i)if(wcschr(breaks,value[i-1])){cut=i;break;}} // spaces first, then a path's '\', then '&' or ','
  if(cut==std::wstring::npos)cut=room;
  std::wstring part=value.substr(0,cut);while(!part.empty()&&part.back()==L' ')part.pop_back();out+=lead+part+L"\r\n";value=value.substr(cut);while(!value.empty()&&value.front()==L' ')value.erase(0,1);if(value.empty())return out;}}
// An empty header leaves the sheet without its centred title line (the file name still comes from the report number).
inline std::wstring format(const std::wstring&header,const Facts&f){std::wstring r;if(!header.empty()){r.assign(header.size()<width?(width-header.size())/2:0,L' ');r+=header+L"\r\n\r\n";}auto s=[&](const wchar_t*l,const std::wstring&v){r+=line(l,15,v);};
 s(L"Computer:",f.computer);if(!f.serial.empty())s(L"Serial number:",f.serial);s(L"CPU:",f.cpu);if(!f.clock.empty())s(L"",f.clock);s(L"Motherboard:",f.motherboard);s(L"BIOS:",f.bios);s(L"Chipset:",f.chipset);s(L"Memory:",f.memory);for(auto&m:f.modules)s(L"",L"- "+m);
 for(auto&g:f.graphics){s(L"Graphics:",g.first);if(!g.second.empty())s(L"",g.second);}for(auto&d:f.drives)s(d.first.c_str(),d.second);for(auto&a:f.sound)s(L"Sound:",a);for(auto&n:f.network)s(L"Network:",n);s(L"OS:",f.os);for(size_t i=0;i<f.otherOs.size();++i)s(i?L"":L"Other OS:",f.otherOs[i]);
 auto d=[&](const wchar_t*l,const std::wstring&v){r+=line(l,23,v);};
 if(!f.monitorName.empty()){r+=L"\r\n";d(L"Monitor Name:",f.monitorName);if(!f.monitorPart.empty())d(L"Monitor Name (Manuf):",f.monitorPart);}
 if(!f.gpu.name.empty()){r+=L"\r\n";d(L"Name:",f.gpu.name);d(L"PNP Device ID:",f.gpu.pnp);d(L"Adapter Type:",f.gpu.type);d(L"Adapter Description:",f.gpu.description);d(L"Adapter RAM:",f.gpu.ram);d(L"Driver Version:",f.gpu.driver);}
 if(!f.bluetooth.empty()){r+=L"\r\n";d(L"Name:",f.bluetooth);d(L"Adapter Type:",L"Ethernet 802.3");d(L"Product Type:",L"Bluetooth Device (Personal Area Network)");d(L"Installed:",L"Yes");}
 return r;}
// The header as a file name: characters Windows refuses become '-', no leading or trailing dots or spaces.
inline std::wstring fileName(std::wstring h){for(auto&c:h)if(c<32||wcschr(L"\\/:*?\"<>|",c))c=L'-';while(!h.empty()&&(h.back()==L' '||h.back()==L'.'))h.pop_back();
 // A number typed as "Order 12.txt" saves as "Order 12.txt", not "Order 12.txt.txt". The typed .txt goes before the leading
 // spaces and dots, so " .txt" is no name at all rather than "txt.txt".
 if(h.size()>=4&&_wcsicmp(h.c_str()+h.size()-4,L".txt")==0){h.resize(h.size()-4);while(!h.empty()&&(h.back()==L' '||h.back()==L'.'))h.pop_back();}
 while(!h.empty()&&(h.front()==L' '||h.front()==L'.'))h.erase(0,1);
 return h.empty()?h:h+L".txt";}
// ASCII only, so any printer path prints it as shown: (R)/(TM) marks dropped, anything else outside ASCII becomes '?'.
inline std::string ascii(const std::wstring&t){std::string o;o.reserve(t.size());for(wchar_t c:t)if(c==0xAE||c==0x2122)continue;else o+=c<128?char(c):'?';return o;}
inline std::wstring tidy(std::wstring s){for(auto mark:{L"(R)",L"(TM)",L"(tm)",L"\u00ae",L"\u2122"})for(size_t at;(at=s.find(mark))!=std::wstring::npos;)s.erase(at,wcslen(mark));
 for(size_t at;(at=s.find(L"  "))!=std::wstring::npos;)s.erase(at,1);while(!s.empty()&&s.back()==L' ')s.pop_back();while(!s.empty()&&s.front()==L' ')s.erase(0,1);return s;}
// ---------- pure parsers and tables (unit-tested) ----------
// Firmware filler ("To be filled by O.E.M.", "Default string", "System Serial Number", all zeros) is no serial; same rule as Home's PC strip.
inline bool placeholder(const std::wstring&text){std::wstring key;for(wchar_t c:text){if(c>=L'A'&&c<=L'Z')c+=L'a'-L'A';if((c>=L'a'&&c<=L'z')||(c>=L'0'&&c<=L'9'))key+=c;}
 for(auto filler:{L"tobefilledbyoem",L"defaultstring",L"notspecified",L"unknown",L"none",L"systemserialnumber",L"baseboardserialnumber",L"serialnumber",L"notapplicable",L"oem"})if(key==filler)return true;
 return key.find_first_not_of(L'0')==std::wstring::npos;}
struct Smbios {std::wstring biosVersion,biosDate,systemMaker,systemProduct,systemSerial,boardMaker,boardProduct,boardSerial;std::vector<std::wstring> modules;unsigned long long totalMB=0;unsigned clock=0;};
inline std::wstring jedec(const std::wstring&maker){static const std::pair<const wchar_t*,const wchar_t*> ids[]={{L"0198",L"Kingston"},{L"9801",L"Kingston"},{L"2C00",L"Micron"},{L"802C",L"Micron"},{L"CE00",L"Samsung"},{L"80CE",L"Samsung"},{L"AD00",L"SK Hynix"},{L"80AD",L"SK Hynix"},{L"859B",L"Crucial"},{L"9B85",L"Crucial"},{L"04CD",L"G.Skill"},{L"CD04",L"G.Skill"},{L"029E",L"Corsair"},{L"9E02",L"Corsair"}};
 for(auto&i:ids)if(_wcsicmp(maker.c_str(),i.first)==0)return i.second;return maker;}
inline Smbios parseSmbios(const std::vector<BYTE>&raw){Smbios s;if(raw.size()<8)return s;const BYTE*t=raw.data()+8;const size_t n=std::min<size_t>(*(const DWORD*)(raw.data()+4),raw.size()-8);
 for(size_t at=0;at+4<=n;){const BYTE type=t[at],len=t[at+1];if(len<4||at+len>n)break;const BYTE*f=t+at;std::vector<std::wstring> str;size_t p=at+len;
  while(p<n&&t[p]){std::wstring v;while(p<n&&t[p])v+=wchar_t(t[p++]);++p;str.push_back(tidy(v));}if(p<n&&!t[p]&&str.empty())++p;++p; // strings, then the double NUL
  auto get=[&](size_t off)->std::wstring{if(off>=len||!f[off]||f[off]>str.size())return L"";return str[f[off]-1];};auto word=[&](size_t off)->unsigned{return off+1<len?unsigned(f[off]|(f[off+1]<<8)):0;};
  if(type==0){s.biosVersion=get(5);s.biosDate=get(8);}else if(type==1){s.systemMaker=get(4);s.systemProduct=get(5);s.systemSerial=get(7);if(placeholder(s.systemSerial))s.systemSerial.clear();}else if(type==2&&s.boardProduct.empty()){s.boardMaker=get(4);s.boardProduct=get(5);s.boardSerial=get(7);if(placeholder(s.boardSerial))s.boardSerial.clear();}
  else if(type==17&&len>=0x1B){unsigned size=word(0x0C);unsigned long long mb=size==0x7FFF&&len>=0x20?*(const DWORD*)(f+0x1C):(size&0x8000)?(size&0x7FFF)/1024:size;
   if(size&&size!=0xFFFF&&mb){const BYTE kind=f[0x12];const wchar_t*name=kind==0x22?L"DDR5":kind==0x23?L"LPDDR5":kind==0x1A?L"DDR4":kind==0x1E?L"LPDDR4":kind==0x18?L"DDR3":kind==0x1D?L"LPDDR3":L"DRAM";
    unsigned speed=word(0x15);if(speed==0xFFFF&&len>=0x58)speed=*(const DWORD*)(f+0x54);unsigned configured=len>=0x22?word(0x20):0;if(configured==0xFFFF&&len>=0x5C)configured=*(const DWORD*)(f+0x58);if(!s.clock)s.clock=(configured?configured:speed)/2;
    std::wstring m=std::to_wstring(mb)+L" MB "+(speed?L"PC"+std::to_wstring(speed*8)+L" ":L"")+name+L" SDRAM";const auto maker=jedec(get(0x17)),part=get(0x1A);if(!maker.empty()||!part.empty())m+=L" -"+(maker.empty()?L"":L" "+maker)+(part.empty()?L"":L" "+part);
    s.modules.push_back(m);s.totalMB+=mb;}}
  at=p;if(type==127)break;}
 return s;}
// The PC's serial; shop-built PCs often leave it as filler, then the motherboard's serial is the best there is.
inline std::wstring serial(const Smbios&s){return !s.systemSerial.empty()?s.systemSerial:s.boardSerial.empty()?L"":s.boardSerial+L" (motherboard)";}
inline std::wstring codename(unsigned model){switch(model){case 0xC5:return L"Arrow Lake-H";case 0xC6:return L"Arrow Lake-S/HX";case 0xB5:return L"Arrow Lake-U";case 0xAA:case 0xAC:return L"Meteor Lake";case 0xBD:return L"Lunar Lake";case 0xCC:return L"Panther Lake";
 case 0xB7:case 0xBF:return L"Raptor Lake-S/HX";case 0xBA:return L"Raptor Lake-P";case 0x97:return L"Alder Lake-S";case 0x9A:return L"Alder Lake-P";default:return L"";}}
inline std::wstring subsystemVendor(unsigned id){switch(id){case 0x1558:return L"CLEVO/KAPOK COMPUTER";case 0x1043:return L"ASUSTeK";case 0x17AA:return L"Lenovo";case 0x103C:return L"HP";case 0x1028:return L"Dell";case 0x1462:return L"MSI";case 0x1025:return L"Acer";case 0x144D:return L"Samsung";case 0x1414:return L"Microsoft";case 0x1D05:return L"Tongfang";case 0x1D72:return L"Xiaomi";default:return L"";}}
inline std::wstring panelVendor(const std::wstring&pnp){static const std::pair<const wchar_t*,const wchar_t*> ids[]={{L"AUO",L"AU Optronics"},{L"BOE",L"BOE"},{L"SDC",L"Samsung Display"},{L"SEC",L"Samsung"},{L"LGD",L"LG Display"},{L"CMN",L"Chimei Innolux"},{L"SHP",L"Sharp"},{L"CSO",L"CSOT"},{L"IVO",L"InfoVision"},{L"TMA",L"Tianma"},{L"NCP",L"Nanjing CEC Panda"},{L"BOX",L"BOE"}};for(auto&i:ids)if(pnp==i.first)return i.second;return pnp;}
struct Panel {std::wstring name,part;unsigned short maker=0,code=0;};
inline Panel parseEdid(const BYTE*e,size_t n){Panel p;if(n<128||e[0]!=0||e[1]!=0xFF)return p;unsigned sum=0;for(int i=0;i<128;++i)sum+=e[i];if(sum&255)return p;
 const unsigned v=(e[8]<<8)|e[9];p.maker=(unsigned short)v;p.code=(unsigned short)(e[10]|(e[11]<<8));wchar_t id[4]={wchar_t(64+((v>>10)&31)),wchar_t(64+((v>>5)&31)),wchar_t(64+(v&31)),0};std::wstring model;
 for(int d=54;d<=108;d+=18)if(!e[d]&&!e[d+1]){std::wstring text;for(int i=5;i<18&&e[d+i]!=10&&e[d+i];++i)if(e[d+i]>=32&&e[d+i]<127)text+=wchar_t(e[d+i]);text=tidy(text);if(e[d+3]==0xFC&&model.empty())model=text;else if(e[d+3]==0xFE&&p.part.empty())p.part=text;}
 wchar_t code[8];swprintf_s(code,L"%04X",p.code);p.name=panelVendor(id)+L" "+(model.empty()?L"[Unknown Model: "+std::wstring(id)+code+L"]":model);return p;}
inline std::wstring driveSize(unsigned long long bytes){wchar_t t[32];const double gb=double(bytes)/1e9;if(gb>=999.95)swprintf_s(t,L"%.1f TB",gb/1e3);else swprintf_s(t,L"%.1f GB",gb);return t;} // decimal like Explorer and Macrium; TB from the rounded 1000 GB, so 1 TB -> "1.0 TB"
// A RAID volume's level and member drives from a CSMI RAID_CONFIG block (Intel RST answers CSMI; Windows hides the members).
// Layout (CSMI 0.81): 36-byte set header (bRaidType at 12, bDriveCount at 15), then 136-byte drive records:
// model[40] at 0, bDriveUsage at 105 (2/3 = spare), usBlockSize at 106, bDriveType at 108, ulTotalUserBlocks (low, high) at 128.
struct Member {std::wstring text;bool spare=false;};
struct Raid {std::wstring level;std::vector<Member> members;};
inline Raid parseRaidConfig(const BYTE* c,size_t n){Raid r;if(n<36)return r;const BYTE type=c[12];
 static const wchar_t* levels[]={nullptr,L"RAID 0",L"RAID 1",L"RAID 10",L"RAID 5",L"RAID 15",L"RAID 6"};if(type>0&&type<7)r.level=levels[type];
 for(size_t i=0;i<c[15]&&36+(i+1)*136<=n;++i){const BYTE* d=c+36+i*136;std::wstring model;for(int k=0;k<40&&d[k];++k)model+=wchar_t(d[k]);model=tidy(model);while(!model.empty()&&model.back()==L' ')model.pop_back();
  if(model.empty())continue;unsigned block=d[106]|(d[107]<<8);if(!block)block=512;unsigned long long blocks=0;for(int k=0;k<4;++k)blocks|=(unsigned long long)d[128+k]<<(8*k)|(unsigned long long)d[132+k]<<(32+8*k);
  const BYTE kind=d[108];const wchar_t* bus=kind==3||kind==4||kind==7?L", SATA":kind==1||kind==2||kind==6?L", SAS":kind==255?L", NVMe":L""; // shortcut: RST reports VMD NVMe members as 255; an untyped member (older CSMI) prints no bus
  r.members.push_back({model+(blocks?L", "+driveSize(blocks*block):L"")+bus,d[105]==2||d[105]==3});}
 return r;}
// Numbers drives in order. A RAID volume with known members lists each member as a drive, then a RAID line naming them.
// Returns how other systems on this disk refer to it ("drive 2" or "RAID volume").
inline std::wstring addDrive(Facts& f,int& count,const std::wstring& text,const Raid& raid){
 if(raid.members.empty()){f.drives.push_back({L"Drive "+std::to_wstring(++count)+L":",text});return L"drive "+std::to_wstring(count);}
 std::wstring used,spares;
 for(auto& m:raid.members){f.drives.push_back({L"Drive "+std::to_wstring(++count)+L":",m.text});auto& list=m.spare?spares:used;list+=(list.empty()?L"":L", ")+std::wstring(L"Drive ")+std::to_wstring(count);}
 f.drives.push_back({L"RAID:",text+L" - "+used+(spares.empty()?L"":L" (spare: "+spares+L")")});return L"RAID volume";}
inline std::wstring grouped(unsigned long long v){std::wstring s=std::to_wstring(v);for(int i=int(s.size())-3;i>0;i-=3)s.insert(size_t(i),L",");return s;}
inline std::wstring ramText(unsigned long long b){wchar_t t[32];swprintf_s(t,L"%.2f GB",double(b)/double(1ull<<30));return std::wstring(t)+L" ("+grouped(b)+L" bytes)";}
// ---------- live collection ----------
// Other installed systems. A UEFI load option is: Attributes (4), FilePathListLength (2), UTF-16 description, device path
// list; a hard-drive media node (type 4, subtype 1) means the entry boots something installed on a disk.
struct BootEntry {std::wstring name;bool disk=false,hasPartition=false;GUID partition{};};
inline BootEntry parseLoadOption(const BYTE* b,size_t n){BootEntry e;if(n<8)return e;size_t i=6;
 for(;i+1<n;i+=2){const wchar_t c=wchar_t(b[i]|(b[i+1]<<8));if(!c){i+=2;break;}e.name+=c;}
 const size_t end=(std::min)(n,i+size_t(b[4]|(b[5]<<8)));
 for(size_t p=i;p+4<=end;){const size_t len=b[p+2]|(b[p+3]<<8);if(b[p]==0x7f||len<4)break;if(b[p]==4&&b[p+1]==1){e.disk=true;if(len>=42&&p+42<=end&&b[p+41]==2){memcpy(&e.partition,b+p+24,16);e.hasPartition=true;}}p+=len;} // GPT signature: the partition's unique ID
 return e;}
// Entries naming another system: on a disk, and not Windows Boot Manager or a firmware, USB, network or recovery item.
inline bool otherSystemEntry(const BootEntry& e){if(!e.disk||e.name.empty())return false;std::wstring l=e.name;for(auto& c:l)c=towlower(c);
 for(auto skip:{L"windows boot manager",L"uefi",L"usb",L"network",L"pxe",L"shell",L"setup",L"diagnos",L"recovery"})if(l.find(skip)!=std::wstring::npos)return false;return true;}
inline bool linuxPartition(const GUID& g){static const GUID types[]={{0x0FC63DAF,0x8483,0x4772,{0x8E,0x79,0x3D,0x69,0xD8,0x47,0x7D,0xE4}},{0x4F68BCE3,0xE8CD,0x4DB1,{0x96,0xE7,0xFB,0xCA,0xF9,0x84,0xB7,0x09}},{0xE6D6D379,0xF507,0x44C2,{0xA2,0x3C,0x23,0x8F,0x2A,0x3D,0xF9,0x28}}};
 for(auto& t:types)if(IsEqualGUID(g,t))return true;return false;}
// The disk a boot entry's system is on, or ~0u when its partition is on no disk (stale firmware entry). The one disk with
// Linux partitions wins over the disk that only holds the boot partition, which is often the Windows disk.
inline DWORD bootEntryDisk(const BootEntry& e,const std::vector<std::pair<GUID,DWORD>>& ids,const std::map<DWORD,unsigned long long>& linuxBytes){
 if(!e.hasPartition)return ~0u;for(auto& id:ids)if(IsEqualGUID(id.first,e.partition))return linuxBytes.size()==1?linuxBytes.begin()->first:id.second;return ~0u;}
namespace live {
// Firmware boot menu entries, other Windows folders on fixed drives, and Linux partitions. Read-only; the firmware read
// needs the system-environment privilege, which an administrator token has but must switch on.
inline void otherSystems(Facts& f,const std::map<DWORD,std::wstring>& where){
 auto disk=[&](DWORD n){const auto at=where.find(n);return at!=where.end()?at->second:L"disk "+std::to_wstring(n);};
 // One pass over the partition tables: GPT partition IDs (to place boot entries) and Linux partitions per disk.
 std::vector<std::pair<GUID,DWORD>> ids;std::map<DWORD,unsigned long long> linuxBytes;
 for(DWORD n=0;n<32;++n){HANDLE h=CreateFileW((L"\\\\.\\PhysicalDrive"+std::to_wstring(n)).c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(h==INVALID_HANDLE_VALUE)continue;
  std::vector<BYTE> buf(64*1024);DWORD got=0;if(DeviceIoControl(h,IOCTL_DISK_GET_DRIVE_LAYOUT_EX,nullptr,0,buf.data(),DWORD(buf.size()),&got,nullptr)){const auto* layout=reinterpret_cast<DRIVE_LAYOUT_INFORMATION_EX*>(buf.data());
   for(DWORD p=0;p<layout->PartitionCount;++p){const auto& part=layout->PartitionEntry[p];if(part.PartitionStyle==PARTITION_STYLE_GPT)ids.push_back({part.Gpt.PartitionId,n});
    const bool linux=part.PartitionStyle==PARTITION_STYLE_GPT?linuxPartition(part.Gpt.PartitionType):part.PartitionStyle==PARTITION_STYLE_MBR&&part.Mbr.PartitionType==0x83;
    if(linux&&part.PartitionLength.QuadPart>=(1ll<<30))linuxBytes[n]+=(unsigned long long)part.PartitionLength.QuadPart;}}
  CloseHandle(h);}
 // Firmware boot menu: "Ubuntu - drive 2" for entries whose partition is found on a disk; other entries are skipped.
 HANDLE token=nullptr;if(OpenProcessToken(GetCurrentProcess(),TOKEN_ADJUST_PRIVILEGES|TOKEN_QUERY,&token)){TOKEN_PRIVILEGES tp{1};if(LookupPrivilegeValueW(nullptr,SE_SYSTEM_ENVIRONMENT_NAME,&tp.Privileges[0].Luid)){tp.Privileges[0].Attributes=SE_PRIVILEGE_ENABLED;AdjustTokenPrivileges(token,FALSE,&tp,0,nullptr,nullptr);}CloseHandle(token);}
 const wchar_t* efi=L"{8BE4DF61-93CA-11D2-AA0D-00E098032B8C}";WORD order[64]{};const DWORD orderBytes=GetFirmwareEnvironmentVariableW(L"BootOrder",efi,order,sizeof(order));std::set<DWORD> named;
 for(DWORD i=0;i<orderBytes/2;++i){wchar_t name[16];swprintf_s(name,L"Boot%04X",order[i]);BYTE b[4096]{};const DWORD n=GetFirmwareEnvironmentVariableW(name,efi,b,sizeof(b));auto e=parseLoadOption(b,n);if(!otherSystemEntry(e))continue;
  const DWORD at=bootEntryDisk(e,ids,linuxBytes);if(at==~0u)continue; // firmware keeps entries after a disk is wiped or swapped
  e.name[0]=towupper(e.name[0]);named.insert(at);f.otherOs.push_back(e.name+L" - "+disk(at));}
 // Other Windows folders on fixed volumes: "Windows 10 Build 19045 - drive 2 (D:)".
 wchar_t windows[MAX_PATH]{};GetWindowsDirectoryW(windows,MAX_PATH);
 for(wchar_t d=L'C';d<=L'Z';++d){if(towupper(windows[0])==d)continue;const wchar_t root[]={d,L':',L'\\',0};if(GetDriveTypeW(root)!=DRIVE_FIXED)continue;
  const std::wstring kernel=std::wstring(root)+L"Windows\\System32\\ntoskrnl.exe";DWORD unused=0;const DWORD size=GetFileVersionInfoSizeW(kernel.c_str(),&unused);if(!size)continue;std::vector<BYTE> v(size);VS_FIXEDFILEINFO* info=nullptr;UINT len=0;
  if(!GetFileVersionInfoW(kernel.c_str(),0,size,v.data())||!VerQueryValueW(v.data(),L"\\",reinterpret_cast<void**>(&info),&len)||!info)continue;
  const unsigned build=HIWORD(info->dwFileVersionLS);std::wstring line=std::wstring(build>=22000?L"Windows 11":build>=10240?L"Windows 10":L"Windows")+L" Build "+std::to_wstring(build);
  const wchar_t volume[]={L'\\',L'\\',L'.',L'\\',d,L':',0};HANDLE h=CreateFileW(volume,0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);VOLUME_DISK_EXTENTS x{};DWORD got=0;
  const bool placed=h!=INVALID_HANDLE_VALUE&&DeviceIoControl(h,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,&x,sizeof(x),&got,nullptr)&&x.NumberOfDiskExtents;if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);
  f.otherOs.push_back(line+(placed?L" - "+disk(x.Extents[0].DiskNumber)+L" ("+std::wstring(root,2)+L")":L" ("+std::wstring(root,2)+L")"));}
 // Linux partitions on a disk no boot entry already named.
 for(auto& l:linuxBytes)if(!named.count(l.first))f.otherOs.push_back(L"Linux, "+driveSize(l.second)+L" of partitions - "+disk(l.first));}
// The nth RAID set on SCSI port `port`, asked through CSMI (RAID_INFO 10, RAID_CONFIG 11). Needs administrator rights to
// open the port; any failure returns an empty Raid and the volume keeps its plain "RAID" line.
inline Raid csmiRaid(unsigned port,unsigned nth){Raid r;HANDLE h=CreateFileW((L"\\\\.\\Scsi"+std::to_wstring(port)+L":").c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(h==INVALID_HANDLE_VALUE)return r;
 const size_t head=sizeof(SRB_IO_CONTROL);
 auto ask=[&](ULONG code,std::vector<BYTE>& b,bool withSet){auto*io=reinterpret_cast<SRB_IO_CONTROL*>(b.data());io->HeaderLength=head;memcpy(io->Signature,"CSMIARY",8);io->Timeout=60;io->ControlCode=code;io->Length=ULONG(b.size()-head);
  if(withSet){const ULONG set=nth;memcpy(b.data()+head,&set,4);}DWORD got=0;return DeviceIoControl(h,IOCTL_SCSI_MINIPORT,b.data(),DWORD(b.size()),b.data(),DWORD(b.size()),&got,nullptr)&&io->ReturnCode==0;};
 std::vector<BYTE> info(head+256); // RAID_INFO is 96 bytes in CSMI 0.77 and 100 in 0.81; drivers refuse a short buffer
 if(ask(10,info,false)){ULONG sets=0;memcpy(&sets,info.data()+head,4);
  if(nth<sets){std::vector<BYTE> cfg(head+36+32*136);if(ask(11,cfg,true))r=parseRaidConfig(cfg.data()+head,cfg.size()-head);}}
 CloseHandle(h);return r;}
inline HKEY open(HKEY root,const wchar_t*key){HKEY k=nullptr;return RegOpenKeyExW(root,key,0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&k)==ERROR_SUCCESS?k:nullptr;} // the 64-bit view from the x86 build too
inline std::wstring reg(HKEY root,const wchar_t*key,const wchar_t*name){wchar_t v[512]{};DWORD n=sizeof(v);HKEY k=open(root,key);if(!k)return L"";const bool ok=RegGetValueW(k,nullptr,name,RRF_RT_REG_SZ,nullptr,v,&n)==ERROR_SUCCESS;RegCloseKey(k);return ok?v:L"";}
inline DWORD regDword(const wchar_t*key,const wchar_t*name){DWORD v=0,n=sizeof(v);HKEY k=open(HKEY_LOCAL_MACHINE,key);if(!k)return 0;RegGetValueW(k,nullptr,name,RRF_RT_REG_DWORD,nullptr,&v,&n);RegCloseKey(k);return v;}
inline std::wstring prop(HDEVINFO set,SP_DEVINFO_DATA&d,DWORD p){wchar_t v[4096]{};return SetupDiGetDeviceRegistryPropertyW(set,&d,p,nullptr,(BYTE*)v,sizeof(v)-2,nullptr)?v:L"";}
inline std::wstring multi(HDEVINFO set,SP_DEVINFO_DATA&d,DWORD p){wchar_t v[4096]{};if(!SetupDiGetDeviceRegistryPropertyW(set,&d,p,nullptr,(BYTE*)v,sizeof(v)-4,nullptr))return L"";std::wstring all;for(const wchar_t*s=v;*s;s+=wcslen(s)+1){all+=s;all+=L'|';}return all;}
struct Pci {std::wstring name,instance,driverKey,classCode;unsigned vendor=0,device=0,subVendor=0;};
inline std::vector<Pci> pciDevices(){std::vector<Pci> out;HDEVINFO set=SetupDiGetClassDevsW(nullptr,L"PCI",nullptr,DIGCF_PRESENT|DIGCF_ALLCLASSES);if(set==INVALID_HANDLE_VALUE)return out;SP_DEVINFO_DATA d{sizeof(d)};
 for(DWORD i=0;SetupDiEnumDeviceInfo(set,i,&d);++i){Pci p;p.name=prop(set,d,SPDRP_FRIENDLYNAME);if(p.name.empty())p.name=prop(set,d,SPDRP_DEVICEDESC);wchar_t id[512]{};SetupDiGetDeviceInstanceIdW(set,&d,id,512,nullptr);p.instance=id;p.driverKey=prop(set,d,SPDRP_DRIVER);
  const auto ids=multi(set,d,SPDRP_COMPATIBLEIDS);if(auto at=ids.find(L"CC_");at!=std::wstring::npos)p.classCode=ids.substr(at+3,4);
  swscanf_s(p.instance.c_str(),L"PCI\\VEN_%4x&DEV_%4x",&p.vendor,&p.device);if(auto at=p.instance.find(L"SUBSYS_");at!=std::wstring::npos)p.subVendor=wcstoul(p.instance.substr(at+11,4).c_str(),nullptr,16);out.push_back(p);}
 SetupDiDestroyDeviceInfoList(set);return out;}
inline std::wstring vendorName(unsigned v){return v==0x8086?L"Intel":v==0x10DE?L"NVIDIA":v==0x1002?L"AMD":v==0x10EC?L"Realtek":v==0x14E4?L"Broadcom":v==0x168C||v==0x17CB?L"Qualcomm":v==0x1969?L"Killer":v==0x14C3?L"MediaTek":L"";}
inline std::wstring branded(const Pci&p){auto n=tidy(p.name),v=vendorName(p.vendor);return v.empty()||n.rfind(v,0)==0?n:v+L" "+n;}
inline std::wstring driverValue(const std::wstring&key,const wchar_t*name){return key.empty()?L"":reg(HKEY_LOCAL_MACHINE,(L"SYSTEM\\CurrentControlSet\\Control\\Class\\"+key).c_str(),name);}
inline std::wstring chipType(const std::wstring&key){const auto path=L"SYSTEM\\CurrentControlSet\\Control\\Class\\"+key;wchar_t v[256]{};DWORD n=sizeof(v)-2;return RegGetValueW(HKEY_LOCAL_MACHINE,path.c_str(),L"HardwareInformation.ChipType",RRF_RT_REG_SZ|RRF_RT_REG_BINARY,nullptr,v,&n)==ERROR_SUCCESS?std::wstring(v):L"";}
inline unsigned long long gpuMemory(const std::wstring&key){unsigned long long q=0;DWORD n=sizeof(q);const auto path=L"SYSTEM\\CurrentControlSet\\Control\\Class\\"+key;if(RegGetValueW(HKEY_LOCAL_MACHINE,path.c_str(),L"HardwareInformation.qwMemorySize",RRF_RT_REG_QWORD|RRF_RT_REG_BINARY,nullptr,&q,&n)==ERROR_SUCCESS&&q)return q;DWORD d=0;n=sizeof(d);RegGetValueW(HKEY_LOCAL_MACHINE,path.c_str(),L"HardwareInformation.MemorySize",RRF_RT_REG_DWORD|RRF_RT_REG_BINARY,nullptr,&d,&n);return d;}
inline double performancePercent(){
 // Some WinPE images omit PDH. The base clock remains available without it.
 HMODULE pdh=LoadLibraryExW(L"pdh.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
 if(!pdh)return 0;
 auto resolve=[&](const char* name){return reinterpret_cast<ULONG_PTR>(GetProcAddress(pdh,name));};
 const auto open=reinterpret_cast<decltype(&PdhOpenQueryW)>(resolve("PdhOpenQueryW"));
 const auto add=reinterpret_cast<decltype(&PdhAddEnglishCounterW)>(resolve("PdhAddEnglishCounterW"));
 const auto sample=reinterpret_cast<decltype(&PdhCollectQueryData)>(resolve("PdhCollectQueryData"));
 const auto read=reinterpret_cast<decltype(&PdhGetFormattedCounterValue)>(resolve("PdhGetFormattedCounterValue"));
 const auto close=reinterpret_cast<decltype(&PdhCloseQuery)>(resolve("PdhCloseQuery"));
 PDH_HQUERY query=nullptr;
 double value=0;
 if(open&&add&&sample&&read&&close&&open(nullptr,0,&query)==ERROR_SUCCESS){
  PDH_HCOUNTER counter=nullptr;
  if(add(query,L"\\Processor Information(_Total)\\% Processor Performance",0,&counter)==ERROR_SUCCESS&&sample(query)==ERROR_SUCCESS){
   Sleep(250);
   PDH_FMT_COUNTERVALUE formatted{};
   if(sample(query)==ERROR_SUCCESS&&read(counter,PDH_FMT_DOUBLE,nullptr,&formatted)==ERROR_SUCCESS)value=formatted.doubleValue;
  }
  close(query);
 }
 FreeLibrary(pdh);
 return value;
}
inline Smbios readSmbios(){std::vector<BYTE> raw(GetSystemFirmwareTable('RSMB',0,nullptr,0));if(!raw.empty())raw.resize(GetSystemFirmwareTable('RSMB',0,raw.data(),DWORD(raw.size())));return parseSmbios(raw);}
// Physical disks into f.drives (model, size, bus or RAID level); returns the name each disk number got, for otherSystems.
inline std::map<DWORD,std::wstring> drives(Facts& f,bool withUsb=false,std::map<size_t,DWORD>* diskOfRow=nullptr){ // withUsb and diskOfRow (last row of each disk -> PhysicalDrive number) are for System Overview
 unsigned raidSeen[256]{};int count=0;std::map<DWORD,std::wstring> where;for(DWORD n=0;n<32;++n){HANDLE h=CreateFileW((L"\\\\.\\PhysicalDrive"+std::to_wstring(n)).c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(h==INVALID_HANDLE_VALUE)continue;
  STORAGE_PROPERTY_QUERY q{StorageDeviceProperty,PropertyStandardQuery};BYTE buf[1024]{};DWORD got=0;DISK_GEOMETRY_EX g{};
  if(DeviceIoControl(h,IOCTL_STORAGE_QUERY_PROPERTY,&q,sizeof(q),buf,sizeof(buf),&got,nullptr)&&DeviceIoControl(h,IOCTL_DISK_GET_DRIVE_GEOMETRY_EX,nullptr,0,&g,sizeof(g),&got,nullptr)){auto*d=(STORAGE_DEVICE_DESCRIPTOR*)buf;
   auto text=[&](DWORD off){std::wstring s;if(off&&off<sizeof(buf))for(const char*c=(const char*)buf+off;c<(const char*)buf+sizeof(buf)&&*c;++c)s+=wchar_t((unsigned char)*c);return tidy(s);};
   const auto bus=d->BusType;const wchar_t*busName=bus==BusTypeNvme?L"NVMe":bus==BusTypeSata?L"SATA":bus==BusTypeAta?L"ATA":bus==BusTypeSas?L"SAS":bus==BusTypeRAID?L"RAID":bus==BusTypeScsi?L"SCSI":bus==BusTypeUfs?L"UFS":bus==BusTypeUsb&&withUsb?L"USB":nullptr;
   Raid raid;SCSI_ADDRESS a{sizeof(a)}; // shortcut: the nth RAID disk on a port is taken as the nth RAID set there; true for RST, which numbers volumes in creation order
   if(bus==BusTypeRAID&&DeviceIoControl(h,IOCTL_SCSI_GET_ADDRESS,nullptr,0,&a,sizeof(a),&got,nullptr))raid=csmiRaid(a.PortNumber,raidSeen[a.PortNumber]++);
   if(busName){auto vendor=text(d->VendorIdOffset),product=text(d->ProductIdOffset);if(vendor==L"NVMe"||vendor==L"ATA")vendor.clear();
    where[n]=addDrive(f,count,(vendor.empty()||product.rfind(vendor,0)==0?product:vendor+L" "+product)+L", "+driveSize((unsigned long long)g.DiskSize.QuadPart)+L", "+(raid.level.empty()?busName:raid.level.c_str()),raid);if(diskOfRow)(*diskOfRow)[f.drives.size()-1]=n;}}CloseHandle(h);}
 return where;}
inline Facts collect(){Facts f;const auto sm=readSmbios();
 const wchar_t*bios=L"HARDWARE\\DESCRIPTION\\System\\BIOS";auto pick=[](const std::wstring&a,const std::wstring&b){return a.empty()?tidy(b):a;};
 f.computer=pick(sm.systemMaker,reg(HKEY_LOCAL_MACHINE,bios,L"SystemManufacturer"))+L" "+pick(sm.systemProduct,reg(HKEY_LOCAL_MACHINE,bios,L"SystemProductName"));
 f.serial=serial(sm);
 f.motherboard=pick(sm.boardMaker,reg(HKEY_LOCAL_MACHINE,bios,L"BaseBoardManufacturer"))+L" "+pick(sm.boardProduct,reg(HKEY_LOCAL_MACHINE,bios,L"BaseBoardProduct"));
 f.bios=pick(sm.biosVersion,reg(HKEY_LOCAL_MACHINE,bios,L"BIOSVersion"))+L", "+pick(sm.biosDate,reg(HKEY_LOCAL_MACHINE,bios,L"BIOSReleaseDate"));
 std::wstring code;
#if defined(_M_IX86) || defined(_M_X64)
 int cpu[4]{};
 __cpuid(cpu,1);
 const unsigned family=(cpu[0]>>8)&15;
 const unsigned model=((cpu[0]>>4)&15)|(family==6||family==15?((cpu[0]>>12)&0xF0):0);
 if(family==6)code=codename(model);
#endif
 const wchar_t*core=L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0";std::wstring name=tidy(reg(HKEY_LOCAL_MACHINE,core,L"ProcessorNameString"));for(auto w:{L" Processor",L" CPU"})if(name.size()>wcslen(w)&&name.compare(name.size()-wcslen(w),wcslen(w),w)==0)name.resize(name.size()-wcslen(w));
#if defined(_M_ARM64)
 if(name.empty())name=L"ARM64 processor";
#endif
 f.cpu=name+(code.empty()?L"":L" ("+code+L")");const DWORD base=regDword(core,L"~MHz");const double load=performancePercent();if(base)f.clock=std::to_wstring(base)+L" MHz"+(load>0?L" @ "+std::to_wstring(unsigned(base*load/100+0.5))+L" MHz":L"");
 const auto pci=pciDevices();for(auto&p:pci)if(p.classCode.rfind(L"0601",0)==0){f.chipset=branded(p)+(code.empty()?L"":L" ("+code+L" PCH)");break;}
 if(sm.totalMB){f.memory=std::to_wstring(sm.totalMB)+L" MBytes"+(sm.clock?L" @ "+std::to_wstring(sm.clock)+L" MHz":L"");f.modules=sm.modules;}
 else{ULONGLONG kb=0;GetPhysicallyInstalledSystemMemory(&kb);f.memory=std::to_wstring(kb/1024)+L" MBytes";}
 struct Dx {unsigned vendor,device;unsigned long long dedicated,shared;std::wstring name;};std::vector<Dx> dx;
 if(HMODULE m=LoadLibraryW(L"dxgi.dll")){using Create=HRESULT(WINAPI*)(REFIID,void**);if(auto create=(Create)(void*)GetProcAddress(m,"CreateDXGIFactory1")){IDXGIFactory1*fac=nullptr;if(SUCCEEDED(create(__uuidof(IDXGIFactory1),(void**)&fac))){IDXGIAdapter1*a=nullptr;
  for(UINT i=0;fac->EnumAdapters1(i,&a)!=DXGI_ERROR_NOT_FOUND;++i){DXGI_ADAPTER_DESC1 d{};if(SUCCEEDED(a->GetDesc1(&d))&&!(d.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))dx.push_back({d.VendorId,d.DeviceId,d.DedicatedVideoMemory,d.SharedSystemMemory,tidy(d.Description)});a->Release();}fac->Release();}}FreeLibrary(m);}
 const Pci*primary=nullptr;for(auto&p:pci){const bool display=p.classCode.rfind(L"03",0)==0,npu=p.name.find(L"NPU")!=std::wstring::npos||p.name.find(L"AI Boost")!=std::wstring::npos;if(!display&&!npu)continue;
  auto sub=subsystemVendor(p.subVendor);std::wstring memory;for(auto&x:dx)if(x.vendor==p.vendor&&x.device==p.device){memory=x.name+L", "+(x.dedicated>=(512ull<<20)?std::to_wstring(x.dedicated>>20)+L" MB VRAM":std::to_wstring(x.shared>>10)+L" KB SDRAM");break;}
  f.graphics.push_back({branded(p)+(sub.empty()?L"":L" ["+sub+L"]"),memory});if(display&&(!primary||(primary->vendor==0x8086&&p.vendor!=0x8086)))primary=&p;}
 for(auto&p:pci)if(p.classCode.rfind(L"04",0)==0)f.sound.push_back(branded(p));
 for(auto&p:pci)if(p.classCode.rfind(L"02",0)==0)f.network.push_back(branded(p));
 if(primary){f.gpu.name=primary->name;f.gpu.pnp=primary->instance;const auto provider=driverValue(primary->driverKey,L"ProviderName");auto chip=chipType(primary->driverKey);if(chip.empty())chip=primary->name;f.gpu.type=chip+L", "+(provider.empty()?vendorName(primary->vendor):provider)+L" compatible";
  f.gpu.description=primary->name;unsigned long long ram=gpuMemory(primary->driverKey);if(!ram)for(auto&x:dx)if(x.vendor==primary->vendor&&x.device==primary->device)ram=x.dedicated;f.gpu.ram=ram?ramText(ram):L"Unavailable";f.gpu.driver=driverValue(primary->driverKey,L"DriverVersion");}
 const auto where=drives(f);
 const wchar_t*nt=L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";const auto build=reg(HKEY_LOCAL_MACHINE,nt,L"CurrentBuild");auto edition=reg(HKEY_LOCAL_MACHINE,nt,L"EditionID");
 SYSTEM_INFO si{};GetNativeSystemInfo(&si);f.os=WindowsDisplayName(reg(HKEY_LOCAL_MACHINE,nt,L"ProductName"),edition,_wtoi(build.c_str()))+(si.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_ARM64?L" (ARM64)":si.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_AMD64?L" (x64)":L" (x86)")+L" Build "+build+L"."+std::to_wstring(regDword(nt,L"UBR"));
 otherSystems(f,where);
 // The panel: the internal display's EDID when there is one, otherwise the first monitor's.
 unsigned short internalMaker=0,internalCode=0;{UINT32 np=0,nm=0;if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&np,&nm)==ERROR_SUCCESS){std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);if(QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&np,paths.data(),&nm,modes.data(),nullptr)==ERROR_SUCCESS)for(UINT32 i=0;i<np;++i){DISPLAYCONFIG_TARGET_DEVICE_NAME t{};t.header={DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME,sizeof(t),paths[i].targetInfo.adapterId,paths[i].targetInfo.id};
   if(DisplayConfigGetDeviceInfo(&t.header)==ERROR_SUCCESS){const auto tech=t.outputTechnology;if(tech==DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL||tech==DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED||tech==DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS||tech==DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED){internalMaker=t.edidManufactureId;internalCode=t.edidProductCodeId;break;}}}}}
 HDEVINFO mon=SetupDiGetClassDevsW(&GUID_DEVCLASS_MONITOR,nullptr,nullptr,DIGCF_PRESENT);if(mon!=INVALID_HANDLE_VALUE){SP_DEVINFO_DATA d{sizeof(d)};for(DWORD i=0;SetupDiEnumDeviceInfo(mon,i,&d);++i){HKEY k=SetupDiOpenDevRegKey(mon,&d,DICS_FLAG_GLOBAL,0,DIREG_DEV,KEY_READ);if(k==INVALID_HANDLE_VALUE)continue;BYTE e[512]{};DWORD n=sizeof(e);
  if(RegGetValueW(k,nullptr,L"EDID",RRF_RT_REG_BINARY,nullptr,e,&n)==ERROR_SUCCESS){auto p=parseEdid(e,n);const bool internal=internalMaker&&_byteswap_ushort(p.maker)==internalMaker&&p.code==internalCode;if(!p.name.empty()&&(f.monitorName.empty()||internal)){f.monitorName=p.name;f.monitorPart=p.part;}}RegCloseKey(k);}SetupDiDestroyDeviceInfoList(mon);}
 HDEVINFO net=SetupDiGetClassDevsW(&GUID_DEVCLASS_NET,nullptr,nullptr,DIGCF_PRESENT);if(net!=INVALID_HANDLE_VALUE){SP_DEVINFO_DATA d{sizeof(d)};for(DWORD i=0;SetupDiEnumDeviceInfo(net,i,&d);++i)if(prop(net,d,SPDRP_DEVICEDESC).find(L"Bluetooth Device (Personal Area Network)")!=std::wstring::npos){
  const auto key=prop(net,d,SPDRP_DRIVER);std::wstring index=key.substr(key.find_last_of(L'\\')+1);if(index.size()<8)index.insert(0,8-index.size(),L'0');f.bluetooth=L"["+index+L"] Bluetooth Device (Personal Area Network)";break;}SetupDiDestroyDeviceInfoList(net);}
 return f;}
}
}
