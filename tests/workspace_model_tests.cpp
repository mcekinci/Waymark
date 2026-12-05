#include "../src/workspace_catalog.hpp"
#include "fixtures/legacy_home_commands.hpp"
#include <cassert>
#include <cwchar>
#include <iostream>
int main(){
 for(unsigned command:legacyHomeCommands)assert(workspace::find(command)||workspace::exclusion(command));
 assert(!workspace::find(2949)&&!workspace::find(42800)&&!workspace::find(20000));
 assert(!workspace::find(0)&&!workspace::find(0xffff)&&!workspace::find(0xeffe));
 for(const auto& item:workspace::features){
  assert(item.name[0]&&item.category[0]);assert(workspace::find(item.command)==&item);
  assert(workspace::matches(item,L""));
  assert(!workspace::matches(item,L"zz-no-such-feature-zz"));
 }
 assert(!workspace::find(3147)&&workspace::exclusion(3147)&&!workspace::legacyCommand(3147));
 for(const auto& item:workspace::features){
  assert(!workspace::matches(item,L"FIELD NOTES"));
  for(auto name:{L"Data Recovery",L"Partition Recovery",L"Revo",L"BlueScreenView",L"HWMonitor",L"PhotoRec",L"TestDisk"})
   assert(!workspace::matches(item,name));
 }
 for(const auto& route:std::array<std::pair<unsigned,const wchar_t*>,5>{{
     {3301,L"WayPrivacy"},{3990,L"WayLate"},{3304,L"WaySense"},{60026,L"WayBSOD"},{60027,L"WayNet"}}}){
  const auto feature=workspace::find(route.first);
  assert(feature&&feature->tool>=0&&size_t(feature->tool)<home::tools.size()&&!wcscmp(home::tools[size_t(feature->tool)].name,route.second));
 }
 assert(workspace::matches(*workspace::find(60027),L"waynet")&&workspace::matches(*workspace::find(60027),L"network rescue")); // the former name still finds it
 assert(workspace::matches(*workspace::find(3180),L"shortcuts"));
 assert(workspace::find(2839)&&workspace::find(2915));
 assert(!workspace::find(3234)&&!wcscmp(workspace::exclusion(3234),L"Replaced by WDIAG.")&&!workspace::legacyCommand(3234)); // removed, not parked
 for(unsigned id:{2838u,3226u}){const auto f=workspace::find(id);assert(f&&!workspace::legacyCommand(id)&&!workspace::originalScreen(*f));}
 assert(!wcscmp(workspace::find(2838)->detail,L"Opens WayClean to scan before deleting anything.")&&!wcscmp(workspace::find(3226)->detail,L"Review and apply Windows repairs with undo."));
 for(unsigned command:{3352u,3356u,3357u,3355u})assert(workspace::find(command)->confirm);
 assert(!workspace::find(2839)->confirm);
 assert(workspace::find(3156)->tool==3&&workspace::find(42768)->tool==0);
 const auto disk=workspace::find(60025),file=workspace::find(42768);
 assert(disk&&disk->tool==10&&workspace::matches(*disk,L"WayDisk")&&workspace::matches(*disk,L"disk images"));
 assert(workspace::arm64Path(*disk)==home::arm64ToolPath(10)&&!workspace::alias(60025));
 assert(workspace::matches(*file,L"WayFile")&&!workspace::alias(42768));
 assert(workspace::find(42784)->x64&&workspace::find(42784)->x86);
 assert(!workspace::find(3338)&&!wcscmp(workspace::exclusion(3338),L"Package not bundled in this suite.")); // unbundled packages are no longer listed
 assert(!workspace::originalScreen(*workspace::find(42768))&&!workspace::originalScreen(*workspace::find(3304)));
 assert(!workspace::find(2948)&&workspace::exclusion(2948)&&!workspace::find(3183)&&workspace::exclusion(3183)); // Support Tools is part of Home; Shared Folder Wizard was retired
 for(unsigned id:{60030u,60031u,60032u,60033u,60034u,60035u,60036u}){const auto f=workspace::find(id);assert(f&&f->windows&&!wcscmp(f->category,L"Windows shortcuts"));}
 assert(!wcscmp(workspace::find(42784)->name,L"Profile backup")&&!wcscmp(workspace::find(42784)->args,L"--profile-backup")&&wcsstr(workspace::find(42784)->x64,L"WaymarkFileManager.exe"));
 for(unsigned id:{2817u,2818u,2824u,2830u,2987u,2988u,3155u,3165u,3171u,3172u,3173u,3174u,3175u,3176u,3177u,3178u,3180u,3188u,3193u,3196u,3198u,3205u,3208u,3209u,3219u}){
  const auto f=workspace::find(id);assert(f&&f->windows&&f->x64&&f->x86&&!workspace::legacyCommand(id)&&!workspace::originalScreen(*f));}
 assert(!wcscmp(workspace::find(3172)->x64,L"devmgmt.msc")&&!workspace::find(3172)->args);
 assert(workspace::powerAction(3356)==workspace::Power::ShutDown&&workspace::powerAction(3352)==workspace::Power::Restart&&workspace::powerAction(3357)==workspace::Power::SignOut);
 assert(workspace::powerAction(3355)==workspace::Power::None&&workspace::find(3355)->unavailable);
 for(unsigned id:{3352u,3356u,3357u})assert(!workspace::legacyCommand(id)&&!workspace::originalScreen(*workspace::find(id))&&workspace::find(id)->confirm);
 {const auto d=workspace::find(2961);assert(d&&!wcscmp(d->name,L"Display resolution")&&!d->args&&wcsstr(d->x64,L"WaymarkWayFix.exe")&&!workspace::alias(2961)&&workspace::alias(2963));} // one listed entry for the resolutions
 for(unsigned id:{3289u,3287u,3391u,3393u,2962u,2963u,2964u}){const auto f=workspace::find(id);
  assert(!f->windows&&wcsstr(f->x64,L"WaymarkWayFix.exe")&&wcsstr(f->x86,L"X86")&&f->args&&std::wstring(f->args)==L"--fix "+std::to_wstring(id)&&!workspace::legacyCommand(id));}
 for(const auto& f:workspace::features)assert(wcscmp(f.category,L"Legacy packages")); // that category is gone
 assert(!workspace::legacyCommand(2839)&&!workspace::legacyCommand(2915));
 assert(workspace::find(2915)->tool==9&&!wcscmp(home::tools[9].args,L"--page preferences"));
 assert(workspace::find(60022)&&!workspace::legacyCommand(60022)&&!wcscmp(workspace::find(60022)->args,L"--registry-viewer"));
 const auto accounts=workspace::find(60023);
 assert(accounts&&accounts->x64&&accounts->x86&&!workspace::legacyCommand(60023)&&!wcscmp(accounts->args,L"--account-recovery"));
 {const auto health=workspace::find(60024);assert(health&&!workspace::legacyCommand(60024)&&!workspace::originalScreen(*health)&&!wcscmp(health->category,L"Diagnostics")&&!wcscmp(health->args,L"--drive-health")&&!wcscmp(health->x64,L"..\\..\\Support\\X64\\WaymarkDiskImageClone.exe")&&!wcscmp(health->x86,L"..\\..\\Support\\X86\\WaymarkDiskImageClone.exe")&&!wcscmp(workspace::arm64Path(*health),L"..\\..\\Support\\ARM64\\WaymarkDiskImageClone.exe"));} // Drive Health opens inside Disk Image
 const auto samurai=workspace::find(3158); // SAMurai retired: same native route as 60023, listed once
 assert(samurai&&workspace::alias(3158)&&!workspace::legacyCommand(3158)&&!workspace::originalScreen(*samurai)&&!wcscmp(samurai->x64,accounts->x64)&&!wcscmp(samurai->x86,accounts->x86)&&!wcscmp(samurai->args,accounts->args));
 assert(std::none_of(std::begin(workspace::features),std::end(workspace::features),[](const auto& f){return workspace::legacyCommand(f.command);})); // no command reaches the original shell
 const auto registryPe=workspace::find(3221),registry=workspace::find(60022);
 assert(registryPe&&registryPe->peOnly&&!workspace::legacyCommand(3221)&&!workspace::originalScreen(*registryPe));
 assert(!wcscmp(registryPe->x64,registry->x64)&&!wcscmp(registryPe->x86,registry->x86)&&!wcscmp(registryPe->args,registry->args));
 assert(std::none_of(std::begin(workspace::features),std::end(workspace::features),[](const auto& feature){return feature.command==3221;}));
 for(auto command:{3280u,3281u,3282u})
  assert(workspace::find(command)->peOnly&&workspace::find(command)->args&&!workspace::legacyCommand(command));
 const auto pixel=workspace::find(3031);
 assert(pixel&&!workspace::originalScreen(*pixel)&&!workspace::legacyCommand(3031)&&!wcscmp(pixel->args,L"--pixel-test"));
 for(auto command:{3042u,3227u,3100u}){
  const auto tool=workspace::find(command);
  assert(tool&&tool->x64&&tool->x86&&tool->args&&!workspace::originalScreen(*tool)&&!workspace::legacyCommand(command));
 }
 assert(!wcscmp(workspace::arm64Path(*workspace::find(3100)),L"WaymarkHome.exe"));
 assert(!wcscmp(workspace::arm64Path(*workspace::find(2915)),L"..\\..\\Workspace\\ARM64\\WaymarkJob.exe"));
 assert(workspace::matches(*workspace::find(2838),L"temp cleaner")&&workspace::matches(*workspace::find(3226),L"Windows Fixes")&&workspace::matches(*workspace::find(3058),L"startup manager")&&!workspace::matches(*workspace::find(2839),L"temp cleaner")); // renamed tools stay findable by their old names
 assert(!wcscmp(workspace::arm64Path(*workspace::find(3058)),L"WaymarkWayStart.exe"));
 assert(!wcscmp(workspace::arm64Path(*workspace::find(2838)),L"..\\..\\Support\\ARM64\\WaymarkWayClean.exe"));
 assert(workspace::arm64Path(*workspace::find(3289))==home::arm64ToolPath(5));
 assert(workspace::alias(42832)&&!wcscmp(workspace::find(42832)->x64,L"Processes\\WaymarkProcesses.exe")&&!workspace::originalScreen(*workspace::find(42832))); // original analyzer command opens native Processes
 assert(workspace::arm64Path(*workspace::find(42832))||!workspace::alias(42832));
 assert(workspace::find(2839)->tool==8&&!workspace::originalScreen(*workspace::find(2839)));
 assert(home::tools[8].args&&!wcscmp(home::tools[8].args,L"--page log")&&wcsstr(home::tools[8].x64,L"Workspace\\X64\\WaymarkJob.exe"));
 const auto about=workspace::find(57664);assert(about&&!workspace::legacyCommand(57664)&&!workspace::originalScreen(*about));
 assert(about->args&&!wcscmp(about->args,L"--page about")&&wcsstr(about->x86,L"Workspace\\X86\\WaymarkJob.exe"));
 std::cout<<"PASS: all 93 recovered menu commands accounted for; search, exclusions, native routes and confirmation policy; Support Tools folded into Home, new Windows shortcuts\n";
}
