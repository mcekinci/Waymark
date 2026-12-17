#pragma once
#include <windows.h>
#include <psapi.h>
#include <array>
#include <string>
#include <optional>
#include <cwctype>
#include <cstring>
#pragma comment(lib,"psapi.lib")

namespace crash_dump {
constexpr unsigned fixId=9046;
constexpr wchar_t standard[]=L"%SystemRoot%\\Minidump";
constexpr wchar_t key[]=L"\\Control\\CrashControl";
constexpr wchar_t memory[]=L"\\Control\\Session Manager\\Memory Management";
enum Field {Mode,Mini,Main,Dedicated,Paging,Filter,Count};
constexpr const wchar_t* names[]={L"CrashDumpEnabled",L"MinidumpDir",L"DumpFile",L"DedicatedDumpFile",L"PagingFiles",L"FilterPages"};
inline std::wstring pagingText(const std::wstring& entry){
 if(!_wcsicmp(entry.c_str(),L"?:\\pagefile.sys"))
  return L"Automatic (Windows manages the paging file on every drive)";
 const bool drive=entry.size()>2&&iswalpha(entry[0])&&entry[1]==L':';
 const std::wstring prefix=drive?entry.substr(0,2):L"%SystemDrive%";
 const auto file=prefix+L"\\pagefile.sys";
 if(_wcsnicmp(entry.c_str(),file.c_str(),file.size()))return entry;
 const auto label=drive?prefix:L"Windows drive";
 if(entry.size()==file.size())return label+L" system managed";
 const auto sizes=entry.substr(file.size());
 unsigned low=0,high=0;wchar_t extra=0;
 if(sizes.front()!=L' '||sizes.find_first_not_of(L"0123456789 ")!=sizes.npos||
    swscanf_s(sizes.c_str(),L"%u %u%c",&low,&high,&extra,1u)!=2)return entry;
 if(!low&&!high)return label+L" system managed";
 auto grouped=[](unsigned n){
  auto text=std::to_wstring(n);
  for(auto i=text.size();i>3;i-=3)text.insert(i-3,L",");
  return text;
 };
 return label+L" "+grouped(low)+L"-"+grouped(high)+L" MB";
}
struct Value {
 DWORD error=ERROR_FILE_NOT_FOUND,type=0;
 std::string bytes;
 bool operator==(const Value& v)const{return error==v.error&&type==v.type&&bytes==v.bytes;}
 bool missing()const{return error==ERROR_FILE_NOT_FOUND;}
 DWORD number()const{
  DWORD n=MAXDWORD;
  if(!error&&type==REG_DWORD&&bytes.size()==4)memcpy(&n,bytes.data(),4);
  return n;
 }
 bool text(std::wstring& out,bool list=false)const{
  if(missing())return true;
  if(error||(list?type!=REG_MULTI_SZ:type!=REG_SZ&&type!=REG_EXPAND_SZ)||bytes.size()%2||bytes.size()>65536)return false;
  out.resize(bytes.size()/2);
  if(!bytes.empty())memcpy(out.data(),bytes.data(),bytes.size());
  if(out.empty())return !list;
  if(out.back())return false;
  out.pop_back();
  if(list)return !out.empty()&&!out.back()&&(out.size()==1|| (out.front()&&out.find(L"\0\0",0,2)==out.npos));
  return out.find(L'\0')==out.npos;
 }
};
struct Snapshot {
 std::wstring windows,identity;
 std::array<Value,Count> values;
 bool offline=false;
 bool operator==(const Snapshot& b)const{return windows==b.windows&&identity==b.identity&&offline==b.offline&&values==b.values;}
};
struct Capacity {std::optional<ULONGLONG> pageMB,freeMB;bool invalidDestination=false;};
struct Allocation {std::wstring drive,device;ULONGLONG pages=0;bool unknown=false;};
inline BOOL CALLBACK pageFile(void* context,PENUM_PAGE_FILE_INFORMATION info,LPCWSTR name){
 auto& a=*static_cast<Allocation*>(context);
 if(!wcsncmp(name,L"\\??\\",4)||!wcsncmp(name,L"\\\\?\\",4))name+=4;
 if(!_wcsnicmp(name,a.drive.c_str(),3)||(!a.device.empty()&&!_wcsnicmp(name,a.device.c_str(),a.device.size())))
  a.pages+=info->TotalSize;
 else if(wcslen(name)<3||name[1]!=L':')a.unknown=true;
 return TRUE;
}
inline Capacity liveCapacity(const std::wstring& windows,const std::wstring& destination){
 Capacity c;
 Allocation a{windows.substr(0,3),{}};
 wchar_t device[1024]{};
 if(QueryDosDeviceW(windows.substr(0,2).c_str(),device,1024))a.device=std::wstring(device)+L"\\";
 if(a.drive.size()==3&&EnumPageFilesW(pageFile,&a)){
  SYSTEM_INFO sys{};GetSystemInfo(&sys);if(!a.unknown||a.pages)c.pageMB=a.pages*sys.dwPageSize/1048576;
 }
 ULARGE_INTEGER freeBytes{};
 if(destination.size()>3&&GetDriveTypeW(destination.substr(0,3).c_str())==DRIVE_FIXED){
  auto folder=destination;
  const DWORD attrs=GetFileAttributesW(folder.c_str());
  if(attrs==INVALID_FILE_ATTRIBUTES||!(attrs&FILE_ATTRIBUTE_DIRECTORY))
   folder.resize(folder.rfind(L'\\')+1);
  if(GetDiskFreeSpaceExW(folder.c_str(),&freeBytes,nullptr,nullptr))c.freeMB=freeBytes.QuadPart/1048576;
 }else c.invalidDestination=true;
 return c;
}
inline std::wstring resolve(std::wstring path,const std::wstring& windows){
 if(path.rfind(L"\\??\\",0)==0)path.erase(0,4);
 if(!_wcsnicmp(path.c_str(),L"\\SystemRoot\\",12))path=windows+path.substr(11);
 else if(!_wcsnicmp(path.c_str(),L"%SystemRoot%\\",13))path=windows+path.substr(12);
 else if(!_wcsnicmp(path.c_str(),L"%windir%\\",9))path=windows+path.substr(8);
 else if(!_wcsnicmp(path.c_str(),L"%SystemDrive%\\",14))path=windows.substr(0,2)+path.substr(13);
 if(path.size()<4||!iswalpha(path[0])||path.substr(1,2)!=L":\\"||path.find_first_of(L"%:*?\"<>|/",2)!=path.npos)return {};
 for(size_t i=3;i<path.size();){
  const auto end=path.find(L'\\',i);
  const auto part=path.substr(i,end-i);
  if(part.empty()||part.back()==L'.'||part.back()==L' '||part.find_first_of(L"\r\n\t")!=part.npos)return {};
  if(end==path.npos)break;
  i=end+1;
 }
 return path;
}
struct Assessment {
 DWORD mode=MAXDWORD;
 bool repair=false,restartNeeded=false,addDirectory=false,warning=false,shortage=false,confirmed=false;
 std::wstring setting,destination,paging,space;
 std::wstring details()const{return setting+(destination.empty()?L"":L"\r\nDump location: "+destination)+
  (paging.empty()?L"":L"\r\n"+paging)+(space.empty()?L"":L"\r\n"+space);}
};
template<class Query> Assessment assess(const Snapshot& s,Query query,bool justApplied=false){
 Assessment a;
 const auto& v=s.values;
 a.mode=v[Mode].number();
 switch(a.mode){
 case 0:a.setting=L"Crash dumps are off.";break;
 case 1:a.setting=v[Filter].number()==1?L"Active memory dumps are enabled.":L"Complete memory dumps are enabled.";break;
 case 2:a.setting=L"Kernel memory dumps are enabled.";break;
 case 3:a.setting=L"Small memory dumps are enabled.";break;
 case 7:a.setting=L"Automatic memory dumps are enabled.";break;
 default:a.mode=MAXDWORD;a.setting=L"Could not confirm crash dump settings. Check Startup and Recovery.";return a;
 }
 const bool smallDump=a.mode==0||a.mode==3;
 std::wstring mini,main,dedicated,list;
 if(!v[Mini].text(mini)||!v[Main].text(main)||!v[Dedicated].text(dedicated)||
    (!dedicated.empty()&&resolve(dedicated,s.windows).empty())||
    (!main.empty()&&resolve(main,s.windows).empty())||(!mini.empty()&&resolve(mini,s.windows).empty())){
  a.warning=true;a.setting+=L" Check the dump paths and registry types manually.";return a;
 }
 a.addDirectory=mini.empty();
 if(mini.empty())mini=standard;
 if(main.empty())main=L"%SystemRoot%\\MEMORY.DMP";
 a.destination=resolve(smallDump?mini:main,s.windows);
 if(a.destination.empty()){a.warning=true;a.setting+=L" Check the Windows location manually.";return a;}
 const auto c=s.offline?Capacity{}:query(s.windows,a.destination);
 if(c.invalidDestination){a.warning=true;a.setting+=L" Check the destination drive manually.";return a;}
 a.repair=!a.mode;
 a.restartNeeded=justApplied&&a.mode==3;
 if(a.restartNeeded)a.setting+=L" Restart Windows to finish.";
 const bool known=!v[Paging].missing()&&v[Paging].text(list,true);
 const bool disabled=known&&list.size()==1;
 if(!dedicated.empty())a.paging=L"Dedicated dump file: "+dedicated+L". Verify its capacity.";
 else if(!smallDump)a.paging=disabled?L"Paging is disabled. Review Page File Reset separately.":L"Capacity depends on the dump type and kernel memory use.";
 else if(disabled){a.shortage=true;a.paging=L"Paging is disabled.";}
 else if(!s.offline&&c.pageMB){
  a.paging=L"Paging file on "+s.windows.substr(0,2)+L" "+std::to_wstring(*c.pageMB)+L" MB allocated.";
  a.shortage=*c.pageMB<2;a.confirmed=!a.shortage&&known;
 }else a.paging=L"Paging capacity could not be confirmed.";
 if(known&&!disabled){
  a.paging+=L"\r\nConfigured paging: ";
  for(size_t i=0;i<list.size();){
   const auto end=list.find(L'\0',i);
   const auto entry=list.substr(i,end-i);
   a.paging+=(i?L", ":L"")+pagingText(entry);
   // Only target-relative paths unambiguously identify the offline Windows volume.
   if(s.offline&&dedicated.empty()&&smallDump){
    constexpr wchar_t prefix[]=L"%SystemDrive%\\pagefile.sys ";
    if(!_wcsnicmp(entry.c_str(),prefix,wcslen(prefix))){
     const auto sizes=entry.substr(wcslen(prefix));
     unsigned initial=0,maximum=0;wchar_t extra=0;
     if(sizes.find_first_not_of(L"0123456789 ")==sizes.npos&&
        swscanf_s(sizes.c_str(),L"%u %u%c",&initial,&maximum,&extra,1u)==2&&initial&&initial==maximum){
      a.paging+=L" ("+std::to_wstring(initial)+L" MB fixed on the Windows volume)";
      a.shortage=initial<2;
     }
    }
   }
   i=end+1;
  }
 }else if(!known)a.paging+=L" Paging configuration unavailable.";
 if(s.offline)a.paging+=L" Start the selected Windows installation to verify paging.";
 if(a.shortage)a.paging+=L" Small dumps need at least 2 MB on the Windows volume. Review Page File Reset separately.";
 if(!s.offline){
  if(!c.freeMB)a.space=L"Destination free space unknown.";
  else if(smallDump&&*c.freeMB<64)a.space=L"Low space. Waymark suggests keeping 64 MB free for several small dumps.";
  else a.space=std::to_wstring(*c.freeMB)+L" MB free at the destination.";
 }
 a.warning=a.restartNeeded||(disabled&&dedicated.empty())||(smallDump&&(!a.confirmed||!c.freeMB||*c.freeMB<64));
 return a;
}
}
