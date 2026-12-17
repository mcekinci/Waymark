#pragma once
// Home's "This PC" strip and context line, gathered on a worker thread: Windows version, system drive space, Windows crashes or
// else disk and driver errors this week, problems WayFix found, the PC model and serial, and the newest
// bench log rows. Everything is read only; nothing is written or elevated.
#include "native_ui.hpp"
#include "windows_events.hpp"
#include "windows_fixes_core.hpp"
#include "desktop_info_core.hpp"
#include "bench_log.hpp"
#include "drive_health.hpp"
#include "home_findings.hpp"
#include <array>
#include <cwctype>
#include <string>
#include <vector>

namespace home_status {
struct Recent {std::wstring when,operation,image,result;int count=1;};
inline const wchar_t* crashLabel(int blue,int restarts){
 if(!restarts)return blue==1?L"blue screen this week":L"blue screens this week";
 if(!blue)return restarts==1?L"unexpected restart this week":L"unexpected restarts this week";
 return L"blue screens and unexpected restarts this week";
}
struct Figures {bool ready=false;std::wstring windows,version,model,serial,storageDisk;ULONGLONG freeBytes=0,totalBytes=0;wchar_t drive=L'C';int crashes=-1,restarts=0,storage=-1,problems=-1,warnings=0,health=-1;std::vector<Recent> recent;home_findings::Board board;}; // health: Drive Health's level for the system drive (-1 unread); storageDisk: "Disk 2" when every disk error names that disk
inline void countWayFix(Figures& f){
 f.problems=0;f.warnings=0;
 for(const auto& fix:fixes::catalog()){
  if(!fixes::offered(fix))continue;
  const auto check=fixes::checkFix(fix);
  if(check.health==fixes::Health::Problem)++f.problems;
  else if(check.health==fixes::Health::Warning)++f.warnings;
 }
}
inline Figures now; // the UI thread's copy; the worker fills its own and posts it

inline std::wstring regText(const wchar_t* name){wchar_t b[256]{};DWORD n=sizeof(b);return RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",name,RRF_RT_REG_SZ,nullptr,b,&n)==ERROR_SUCCESS?b:L"";}
// Firmware filler ("To be filled by O.E.M.", "Default string", all zeros) is no model or serial.
inline bool filler(const std::wstring& text){std::wstring key;for(auto c:text){if(c>=L'A'&&c<=L'Z')c+=L'a'-L'A';if((c>=L'a'&&c<=L'z')||(c>=L'0'&&c<=L'9'))key+=c;}
 if(key.empty()||key==L"tobefilledbyoem"||key==L"defaultstring"||key==L"notspecified"||key==L"unknown"||key==L"none"||key==L"systemserialnumber"||key==L"systemproductname"||key==L"systemmanufacturer")return true;return key.find_first_not_of(L'0')==std::wstring::npos;}
// The newest three activity log rows (date to the minute, operation, image, result), from text already read. The same operation,
// image and result in a row (a tool failing again and again) is one line with its count and the newest time.
inline std::vector<Recent> recentRows(const std::wstring& csv){std::vector<Recent> out;for(const auto& row:bench_log::rows(csv)){if(row[0].empty()&&row[1].empty())continue;
 if(!out.empty()&&out.back().operation==row[1]&&out.back().image==row[2]&&out.back().result==row[6]){++out.back().count;continue;}if(out.size()==3)break;out.push_back({row[0].substr(0,16),row[1],row[2],row[6]});}return out;}
inline std::wstring readLog(const std::wstring& path){HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);if(h==INVALID_HANDLE_VALUE)return L"";
 LARGE_INTEGER size{};std::string data;if(GetFileSizeEx(h,&size)){const LONGLONG keep=std::min<LONGLONG>(size.QuadPart,1<<20);LARGE_INTEGER from{};from.QuadPart=size.QuadPart-keep; // the tail is enough for the newest rows
  data.resize(size_t(keep));DWORD got=0;if(!SetFilePointerEx(h,from,nullptr,FILE_BEGIN)||!ReadFile(h,data.data(),DWORD(keep),&got,nullptr))data.clear();else data.resize(got);if(from.QuadPart){const auto cut=data.find('\n');data=cut==std::string::npos?"":data.substr(cut+1);}}
 CloseHandle(h);const int n=MultiByteToWideChar(CP_UTF8,0,data.data(),int(data.size()),nullptr,0);std::wstring text(size_t(n),L'\0');if(n)MultiByteToWideChar(CP_UTF8,0,data.data(),int(data.size()),text.data(),n);return text;}
// The real collector (production and preview builds). Tests leave the hook empty, so no fixture reads this PC.
inline int systemDriveHealth(wchar_t drive);
inline void collect(Figures& f){
 f.windows=regText(L"ProductName");const auto build=regText(L"CurrentBuild"),display=regText(L"DisplayVersion");
 if(_wtoi(build.c_str())>=22000&&f.windows.rfind(L"Windows 10",0)==0)f.windows.replace(8,2,L"11"); // Windows 11 still reports "Windows 10" here
 f.version=(display.empty()?L"":display+L"  \x00B7  ")+L"build "+build;
 wchar_t dir[MAX_PATH]{};if(GetWindowsDirectoryW(dir,MAX_PATH)){f.drive=dir[0];const wchar_t root[]={dir[0],L':',L'\\',0};ULARGE_INTEGER freeBytes{},total{};if(GetDiskFreeSpaceExW(root,&freeBytes,&total,nullptr)){f.freeBytes=freeBytes.QuadPart;f.totalBytes=total.QuadPart;}}
 // Every group, not only crashes: disk and driver errors are counted too.
 std::vector<win_events::Event> events;if(win_events::read(events,7,2000)){f.crashes=f.storage=0;int disk=-1;bool oneDisk=true;for(auto& e:events){if(e.level>2)continue;const int g=win_events::classify(e);if(g==win_events::Storage||g==win_events::Hardware){++f.storage;
  const auto at=e.message.find(L"Harddisk");if(g==win_events::Storage&&at!=std::wstring::npos&&iswdigit(e.message[at+8])){const int n=_wtoi(e.message.c_str()+at+8);if(disk<0)disk=n;else if(disk!=n)oneDisk=false;}else oneDisk=false;}} // \Device\Harddisk2\DR12 names Disk 2; an event naming no disk means the count is not one disk's
  if(disk>=0&&oneDisk)f.storageDisk=L"Disk "+std::to_wstring(disk);
  // Count incidents the way WayLog does: one blue screen writes several log entries (Kernel-Power 41, BugCheck 1001).
  for(const auto& group:win_events::restartGroups(events))++(win_events::isCrashGroup(events,group)?f.crashes:f.restarts);}
 if(GetWindowsDirectoryW(dir,MAX_PATH))f.health=systemDriveHealth(dir[0]);
 countWayFix(f);
 constexpr DWORD smbios=(DWORD('R')<<24)|(DWORD('S')<<16)|(DWORD('M')<<8)|DWORD('B');
 if(const UINT size=GetSystemFirmwareTable(smbios,0,nullptr,0);size&&size<=(1u<<20)){std::vector<BYTE> bytes(size);desktop_info::Identity id;
  if(GetSystemFirmwareTable(smbios,0,bytes.data(),size)==size&&desktop_info::parseSmbios(bytes,id)==ERROR_SUCCESS){
   if(!filler(id.model))f.model=(!filler(id.manufacturer)&&id.model.find(id.manufacturer)==std::wstring::npos?id.manufacturer+L" ":L"")+id.model;if(!filler(id.serial))f.serial=id.serial;}}
 if(const auto log=bench_log::lastLog();!log.empty())f.recent=recentRows(readLog(log));
 home_findings::collect(f.board);
 f.ready=true;}
// The system drive's own verdict, read as Drive Health reads it (it needs administrator; without it there is none).
inline int systemDriveHealth(wchar_t drive){const wchar_t volume[]={L'\\',L'\\',L'.',L'\\',drive,L':',0};HANDLE v=CreateFileW(volume,0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(v==INVALID_HANDLE_VALUE)return -1;
 STORAGE_DEVICE_NUMBER number{};DWORD got=0;const bool known=DeviceIoControl(v,IOCTL_STORAGE_GET_DEVICE_NUMBER,nullptr,0,&number,sizeof(number),&got,nullptr)!=FALSE;
 STORAGE_PROPERTY_QUERY query{StorageDeviceProperty,PropertyStandardQuery};BYTE buffer[1024]{};std::wstring bus=L"Other";
 if(DeviceIoControl(v,IOCTL_STORAGE_QUERY_PROPERTY,&query,sizeof(query),buffer,sizeof(buffer),&got,nullptr)&&got>=sizeof(STORAGE_DEVICE_DESCRIPTOR)){const auto type=reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(buffer)->BusType;bus=type==BusTypeNvme?L"NVMe":type==BusTypeSata?L"SATA":type==BusTypeAta?L"ATA":type==BusTypeSd?L"SD":type==BusTypeMmc?L"MMC":L"Other";}
 CloseHandle(v);if(!known)return -1;return drive_health::read(L"\\\\.\\PhysicalDrive"+std::to_wstring(number.DeviceNumber),bus).level;}
inline void (*collector)(Figures&)=nullptr;

inline std::wstring gb(ULONGLONG b){wchar_t t[32]{};const double g=double(b)/1e9;swprintf_s(t,g>=10?L"%.0f GB":L"%.1f GB",g);return t;}
inline int driveTone(const Figures& f){if(!f.totalBytes)return -1;const double share=double(f.freeBytes)/double(f.totalBytes);return share<0.05?3:share<0.15?2:-1;}
// The muted line under "Waymark": model and serial when known.
inline std::wstring context(){const auto& f=now;std::wstring out;const auto add=[&](const std::wstring& part){if(part.empty())return;if(!out.empty())out+=L"  \x00B7  ";out+=part;};
 add(f.model);if(!f.serial.empty())add(L"Serial "+f.serial);return out;}
struct Cell {std::wstring value,label;int tone;std::wstring shortLabel={};};
inline Cell cell(int index){
 const auto& f=now;
 switch(index){
 case 0:return {f.ready?f.windows:L"Checking...",f.ready?f.version:L"This PC",-1};
 case 1:{const int tone=std::max(driveTone(f),f.health==2?3:f.health==1?2:-1);const std::wstring health=f.health>=0?std::wstring(L"  \x00B7  health ")+drive_health::word(f.health):L"";
  return {f.totalBytes?gb(f.freeBytes)+L" free":L"-",std::wstring(L"of ")+(f.totalBytes?gb(f.totalBytes):L"?")+L" on "+f.drive+L":"+health,tone,f.health>=0?std::wstring(L"on ")+f.drive+L":"+health:std::wstring()};}
 case 2:if(f.crashes>0||f.restarts>0)return {std::to_wstring(f.crashes+f.restarts),crashLabel(f.crashes,f.restarts),3}; // a crash outranks disk and driver errors
  {const std::wstring where=f.storageDisk.empty()||f.storage<=0?L"":L" on "+f.storageDisk;
  return {f.storage<0?L"-":std::to_wstring(f.storage),(f.storage==1?L"disk or driver error this week":L"disk and driver errors this week")+where,f.storage>0?2:f.storage==0?1:-1,(f.storage==1?L"error this week":L"errors this week")+where};}
 default:return f.problems==0&&f.warnings>0?Cell{std::to_wstring(f.warnings),f.warnings==1?L"item to check in WayFix":L"items to check in WayFix",2}: /* warnings are "worth a look" in WayFix, not suggested fixes */
  Cell{f.problems<0?L"-":std::to_wstring(f.problems),f.problems==1?L"problem WayFix can repair":L"problems WayFix can repair",f.problems>0?3:f.problems==0?1:-1,f.problems==1?L"fixable problem":L"fixable problems"};
 }
}
inline std::wstring displayValue(const Cell& figure){return figure.value==L"-"?(now.ready?L"Unavailable":L"Checking..."):figure.value;}
inline void draw(DRAWITEMSTRUCT* item,int index,const wchar_t* shortcut){
 const RECT bounds=item->rcItem;const HDC dc=item->hDC;
 HBRUSH back=CreateSolidBrush(ui::white);FillRect(dc,&bounds,back);DeleteObject(back);
 const bool interactive=index!=0&&!(item->itemState&ODS_DISABLED);
 if(index){RECT line{bounds.left,bounds.top+ui::d(6),bounds.left+1,bounds.bottom-ui::d(6)};
  HBRUSH rule=CreateSolidBrush(ui::hairline());FillRect(dc,&line,rule);DeleteObject(rule);}
 RECT outline=bounds;InflateRect(&outline,-ui::d(4),-ui::d(2));
 if(interactive&&!ui::highContrast&&(GetPropW(item->hwndItem,L"WaymarkHover")||(item->itemState&ODS_SELECTED)))
  ui::roundRect(dc,outline,ui::d(6),ui::tintAccent(),CLR_NONE);
 RECT text=bounds;text.left+=ui::d(19);text.right-=ui::d(12);
 const auto figure=cell(index);const bool narrow=!figure.shortLabel.empty()&&text.right-text.left<ui::d(210);
 if(shortcut)text.bottom-=ui::d(19);
 ui::stat(dc,text,displayValue(figure),narrow?figure.shortLabel:figure.label,figure.tone);
 // The drive cell: a thin used-space bar after the free figure (amber or red when space runs low).
 if(index==1&&now.totalBytes&&!ui::highContrast){auto old=SelectObject(dc,ui::section);SIZE v{};GetTextExtentPoint32W(dc,figure.value.c_str(),int(figure.value.size()),&v);SelectObject(dc,old);
  const int left=text.left+v.cx+ui::d(12),width=std::min(ui::d(72),int(text.right-left)),mid=text.top+(text.bottom-text.top)*3/5-ui::d(10);
  if(width>=ui::d(32)){COLORREF tint,strongColor;ui::tone(figure.tone<0?0:figure.tone,tint,strongColor);RECT track{left,mid-ui::d(3),left+width,mid+ui::d(3)};ui::roundRect(dc,track,ui::d(3),RGB(229,234,239),CLR_NONE);
   const double used=1.0-double(now.freeBytes)/double(now.totalBytes);RECT fill=track;fill.right=track.left+std::max(LONG(ui::d(6)),LONG(double(width)*std::clamp(used,0.0,1.0)));ui::roundRect(dc,fill,ui::d(3),strongColor,CLR_NONE);}}
 if(shortcut){
  RECT link{text.left,text.bottom+ui::d(2),text.right,bounds.bottom};
  auto old=SelectObject(dc,ui::strong);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,interactive?ui::accent:ui::muted);
  const std::wstring label=std::wstring(shortcut)+(interactive?L"  \x2192":L"");
  DrawTextW(dc,label.c_str(),-1,&link,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
  SelectObject(dc,old);
 }
 if(interactive&&(item->itemState&ODS_FOCUS)&&!(item->itemState&ODS_NOFOCUSRECT))DrawFocusRect(dc,&outline);
}
// A result's tone: failed or error 3, stopped or cancelled 2, a plain success word 1, anything else (an exit code, a note) 0.
inline int resultTone(std::wstring r){for(auto& c:r)c=wchar_t(towlower(c));if(const auto none=r.find(L", 0 failed");none!=std::wstring::npos)r.erase(none); // a batch verify: "3 intact, 0 failed"
 return r.find(L"fail")!=std::wstring::npos||r.find(L"error")!=std::wstring::npos?3:r.find(L"cancel")!=std::wstring::npos||r.find(L"stopped")!=std::wstring::npos?2:
 r.find(L"complete")!=std::wstring::npos||r.find(L"intact")!=std::wstring::npos||r.find(L"exported")!=std::wstring::npos||r.find(L"verified")!=std::wstring::npos||r.find(L"passed")!=std::wstring::npos||r.find(L"freed")!=std::wstring::npos||r.find(L"success")!=std::wstring::npos||r.find(L"done")!=std::wstring::npos||r==L"ok"?1:0;}
// The chip's tone: an exit code is a success (0), a cancel (1223) or a failure; other results keep resultTone.
inline int shownTone(const std::wstring& r){if(r.rfind(L"exit code ",0)!=0)return resultTone(r);const int code=_wtoi(r.c_str()+10);return code==0?1:code==1223?2:3;}
inline std::wstring plainResult(const std::wstring& r){if(r.rfind(L"exit code ",0)!=0)return r;const int code=_wtoi(r.c_str()+10);/* only codes with one meaning for every tool; a tool's own 2 or 5 (CHKDSK, DISM) is not Windows' "file not found" or "access denied" */const wchar_t* what=code==0?L"Finished":code==1?L"Failed":code==1223?L"Cancelled":code==3010?L"Restart needed":nullptr;return what?std::wstring(what)+L" ("+r+L")":r;}
// "Recent at this bench": a heading, then one line per row: when, operation, image and the result as a toned chip at the right.
inline void drawRecent(DRAWITEMSTRUCT* item){
 const RECT r=item->rcItem;const HDC dc=item->hDC;HBRUSH back=CreateSolidBrush(ui::white);FillRect(dc,&r,back);DeleteObject(back);SetBkMode(dc,TRANSPARENT);
 auto old=SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);RECT head{r.left+ui::d(16),r.top+ui::d(3),r.right-ui::d(16),r.top+ui::d(25)};DrawTextW(dc,L"Recent activity",-1,&head,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
 const int width=r.right-r.left,when=ui::d(126),operation=std::min(ui::d(200),width/4),resultWidth=std::min(ui::d(240),width/3);
 int y=r.top+ui::d(28);
 for(const auto& row:now.recent){
  RECT cellRect{r.left+ui::d(16),y,r.left+ui::d(16)+when,y+ui::d(28)};SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);DrawTextW(dc,row.when.c_str(),-1,&cellRect,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
  cellRect.left=cellRect.right;cellRect.right+=operation;SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);DrawTextW(dc,row.operation.c_str(),-1,&cellRect,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
  RECT result{r.right-ui::d(16)-resultWidth,y+ui::d(3),r.right-ui::d(16),y+ui::d(25)};
  cellRect.left=cellRect.right+ui::d(8);cellRect.right=result.left-ui::d(12);SelectObject(dc,ui::body);SetTextColor(dc,ui::muted);DrawTextW(dc,row.image.c_str(),-1,&cellRect,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_PATH_ELLIPSIS);
  ui::chip(dc,result,plainResult(row.result)+(row.count>1?L"   \x00D7 "+std::to_wstring(row.count):std::wstring()),shownTone(row.result));
  if(&row!=&now.recent.back()){RECT rule{r.left+ui::d(16),y+ui::d(28)-1,r.right-ui::d(16),y+ui::d(28)};HBRUSH line=CreateSolidBrush(RGB(236,240,244));FillRect(dc,&rule,line);DeleteObject(line);}
  y+=ui::d(28);}
 SelectObject(dc,old);}
}
