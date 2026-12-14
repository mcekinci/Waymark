#include "../src/pe_builder_usb.hpp"
#include <cstdio>

using namespace peb;

enum class Swap { BeforeLayout, BeforeFormat, BeforeCopy, Medium, MediumBeforeFormat, MediumBeforeCopy, CheckFailed, LockFailed, Never };

struct FixtureTarget final:UsbTarget {
 fs::path original,replacement;
 Swap swap=Swap::Never;
 bool connected=true;
 std::optional<ULONG> count=10;
 int layouts=0,replacementLayouts=0;

 bool attached() override{return connected;}
 bool mediaUnchanged() override{return sameUsbMedium(10,count);}
 DWORD prepare(ULONGLONG,bool& erased) override{
  return withUsbVolumesLocked(std::vector<int>{1,2},[&](int volume,DWORD control) -> DWORD{
   return swap==Swap::LockFailed&&volume==2&&control==FSCTL_LOCK_VOLUME?ERROR_ACCESS_DENIED:ERROR_SUCCESS;
  },[&]() -> DWORD{
   if(connected)++layouts;
   else ++replacementLayouts;
   erased=true;
   return ERROR_SUCCESS;
  });
 }
 fs::path volume() override{
  if(swap==Swap::BeforeFormat){connected=false;return replacement;}
  if(swap==Swap::MediumBeforeFormat)count=11;
  return original;
 }
 bool ownsVolume(const fs::path& path) override{return connected&&path==original;}
};

static bool oldVolumeLocks(){
 constexpr LONGLONG diskBytes=32000000000ll;
 DISK_EXTENT whole{2,{},{}};
 whole.ExtentLength.QuadPart=diskBytes;
 if(!matchesOldUsbExtent(nullptr,0,whole,diskBytes))return false;
 whole.StartingOffset.QuadPart=512;
 whole.ExtentLength.QuadPart-=512;
 if(matchesOldUsbExtent(nullptr,0,whole,diskBytes))return false;

 std::vector<DWORD> calls;
 auto volume=std::make_shared<int>(0);
 std::weak_ptr<int> held=volume;
 std::vector<std::shared_ptr<int>> volumes;
 volumes.push_back(std::move(volume));
 volumes.push_back(std::make_shared<int>(1));
 const auto result=withUsbVolumesLocked(std::move(volumes),[&](const auto&,DWORD code) -> DWORD{
  calls.push_back(code);return ERROR_SUCCESS;
 },[&]() -> DWORD{
  return !held.expired()&&calls==std::vector<DWORD>{FSCTL_LOCK_VOLUME,FSCTL_LOCK_VOLUME,FSCTL_DISMOUNT_VOLUME,FSCTL_DISMOUNT_VOLUME}
   ?ERROR_SUCCESS:ERROR_GEN_FAILURE;
 });
 return result==ERROR_SUCCESS&&held.expired();
}

static bool mbrLayout(){
 const auto first=newUsbMbr(64000000000ull),second=newUsbMbr(64000000000ull);
 const auto& part=first.PartitionEntry[0];
 constexpr LONGLONG mib=1ll<<20;
 VOLUME_DISK_EXTENTS volume{};
 volume.NumberOfDiskExtents=1;
 volume.Extents[0]={2,part.StartingOffset,part.PartitionLength};
 auto current=first;
 const bool matches=matchesUsbMbrVolume(first,current,volume,2);
 current.Mbr.Signature=second.Mbr.Signature;
 const bool rejectsWrongSignature=!matchesUsbMbrVolume(first,current,volume,2);
 ++volume.Extents[0].StartingOffset.QuadPart;
 const bool rejectsWrongOffset=!matchesUsbMbrVolume(first,first,volume,2);
 --volume.Extents[0].StartingOffset.QuadPart;
 const bool rejectsWrongDisk=!matchesUsbMbrVolume(first,first,volume,3);
 const auto smallDisk=newUsbMbr(4000000000ull);
 return first.PartitionStyle==PARTITION_STYLE_MBR&&first.Mbr.Signature&&second.Mbr.Signature&&
  first.Mbr.Signature!=second.Mbr.Signature&&first.PartitionCount==1&&
  part.PartitionStyle==PARTITION_STYLE_MBR&&part.PartitionNumber==1&&part.RewritePartition&&
  part.Mbr.PartitionType==0x0c&&part.Mbr.BootIndicator&&part.StartingOffset.QuadPart==mib&&
  part.PartitionLength.QuadPart==LONGLONG((fat32Limit/mib-8)*mib)&&
  smallDisk.PartitionEntry[0].PartitionLength.QuadPart==(4000000000ll/mib-8)*mib&&
  matches&&rejectsWrongSignature&&rejectsWrongOffset&&rejectsWrongDisk;
}

int main(){
 if(!oldVolumeLocks()){std::fputs("FAIL: old USB volume locks\n",stderr);return 1;}
 if(!mbrLayout()){std::fputs("FAIL: USB MBR layout or volume identity\n",stderr);return 1;}
 const auto root=fs::absolute(L"build/review-round5")/(L"usb-"+std::to_wstring(GetCurrentProcessId()));
 const auto media=root/L"media";
 fs::create_directories(media);
 if(!writeBytes(media/L"bootmgr","fixture"))return 1;

 const Stick original{2,L"Fixture",L"1234",32000000000ull,true};
 UsbPlatform platform;
 // A replacement takes the same number and presents the very same attributes.
 platform.list=[&]{return std::vector<Stick>{original};};
 platform.busy=[]{return std::vector<DWORD>{};};
 const std::atomic<bool> cancel{false};
 bool ok=true;
 for(const auto swap:{Swap::BeforeLayout,Swap::BeforeFormat,Swap::BeforeCopy,Swap::Medium,Swap::MediumBeforeFormat,Swap::MediumBeforeCopy,Swap::CheckFailed,Swap::LockFailed,Swap::Never}){
  FixtureTarget target;
  target.swap=swap;target.original=root/L"original";target.replacement=root/L"replacement";
  fs::create_directories(target.original);
  fs::create_directories(target.replacement);
  int formats=0,replacementFormats=0;
  platform.run=[&](const std::wstring& command,std::string&){
   if(!target.connected||command.find(target.replacement.wstring())!=std::wstring::npos)++replacementFormats;
   else if(command.find(target.original.wstring())!=std::wstring::npos)++formats;
   return DWORD(0);
  };
  const Report report=[&](int,const std::wstring& message){
   if((swap==Swap::BeforeLayout&&message==L"Erasing and formatting the stick")||
      (swap==Swap::BeforeCopy&&message==L"Copying files to the stick"))target.connected=false;
   if((swap==Swap::Medium&&message==L"Erasing and formatting the stick")||
      (swap==Swap::MediumBeforeCopy&&message==L"Copying files to the stick"))target.count=11;
   if(swap==Swap::CheckFailed&&message==L"Erasing and formatting the stick")target.count.reset();
  };
  const auto result=writeUsb(root,original,root,platform,target,cancel,report);
  const bool success=swap==Swap::Never;
  const bool refusedBeforeLayout=swap==Swap::BeforeLayout||swap==Swap::Medium||swap==Swap::CheckFailed||swap==Swap::LockFailed;
  const bool passed=result.ok==success&&target.layouts==(refusedBeforeLayout?0:1)&&
   (swap!=Swap::LockFailed||result.error.find(L"Nothing was erased")!=std::wstring::npos)&&
   target.replacementLayouts==0&&replacementFormats==0&&
   formats==(swap==Swap::BeforeCopy||swap==Swap::MediumBeforeCopy||success?1:0)&&
   fs::is_empty(target.replacement)&&isFile(target.original/L"bootmgr")==success;
  if(!passed)std::fwprintf(stderr,L"FAIL: USB swap stage %d: %ls\n",int(swap),result.error.c_str());
  ok=ok&&passed;
  fs::remove_all(target.original);
  fs::remove_all(target.replacement);
 }
 fs::remove_all(root);
 return ok?0:1;
}
