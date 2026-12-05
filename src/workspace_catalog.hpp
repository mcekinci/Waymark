#pragma once
#include <algorithm>
#include <cwctype>
#include <string>
#include <string_view>
#include "home_model.hpp"
namespace workspace {
struct Feature {unsigned command;const wchar_t* name;const wchar_t* category;const wchar_t* detail;int tool=-1;const wchar_t* x64=nullptr;const wchar_t* x86=nullptr;bool confirm=false;const wchar_t* unavailable=nullptr;bool peOnly=false;bool windows=false;const wchar_t* args=nullptr;};
inline constexpr unsigned ProcessesCommand=60020;
inline constexpr Feature offlineRegistry{60022,L"Offline Registry Viewer",L"Diagnostics",
 L"Inspect the registry of an offline Windows, export reviewed changes, or save them to it in Windows PE.",-1,
 L"..\\..\\Support\\X64\\WaymarkWindowsRecovery.exe",L"..\\..\\Support\\X86\\WaymarkWindowsRecovery.exe",
 false,nullptr,false,false,L"--registry-viewer"};
inline constexpr auto offlineRegistryPe=[](){auto entry=offlineRegistry;entry.command=3221;entry.peOnly=true;return entry;}();
// Stable workspace commands for the native tools and Windows shortcuts.
inline constexpr Feature features[]={
 {2915,L"Preferences",L"Workspace",L"Review workspace and tool settings.",9},
 {2838,L"WayClean",L"Waymark tools",L"Opens WayClean to scan before deleting anything.",2,nullptr,nullptr,false,nullptr,false},
 {3226,L"WayFix",L"Waymark tools",L"Review and apply Windows repairs with undo.",5,nullptr,nullptr,false,nullptr,false},
 {3156,L"WayRemove",L"Waymark tools",L"Uninstall programs and review leftover files and settings.",3,nullptr,nullptr,false,nullptr,false},
 {3301,L"WayPrivacy",L"Waymark tools",L"Turn off ads and suggestions in Windows for this account, with undo.",15,nullptr,nullptr,false,nullptr,false},
 {3990,L"WayLate",L"Waymark tools",L"Measure system delays read-only (audio dropouts, network drops, micro-freezes) and see which driver causes them, with what to try.",16,nullptr,nullptr,false,nullptr,false},
 {3058,L"WayStart",L"Waymark tools",L"Review programs and services that start with Windows.",1,nullptr,nullptr,false,nullptr,false},
 {2839,L"Event Log",L"Workspace",L"See what Windows recorded in the last 7 days, in System events and App events, and save the list to a text file.",8,nullptr,nullptr,false,nullptr,false},
 {3031,L"LCD Dead Pixel Test",L"Diagnostics",L"Choose a display and inspect it using full-screen solid colors.",-1,L"WaymarkHome.exe",L"WaymarkHome.exe",false,nullptr,false,false,L"--pixel-test"},
 {3227,L"Map Network Drive",L"System tools",L"Connect or disconnect network drives for this Windows session.",-1,L"WaymarkHome.exe",L"WaymarkHome.exe",false,nullptr,false,false,L"--network-drives"},
 {3100,L"Product Key Finder",L"Diagnostics",L"Read firmware and installed Windows keys for this PC. Keys are hidden until requested.",-1,L"WaymarkHome.exe",L"WaymarkHome.exe",false,nullptr,false,false,L"--product-keys"},
 // SAMurai retired 10 November 2026 at the user's request; its command opens native Offline Account Recovery.
 {3158,L"Offline Account Recovery",L"System tools",L"List the local accounts of an offline Windows and turn a disabled one back on in a saved copy.",-1,
  L"..\\..\\Support\\X64\\WaymarkWindowsRecovery.exe",L"..\\..\\Support\\X86\\WaymarkWindowsRecovery.exe",false,nullptr,false,false,L"--account-recovery"},
 {3042,L"Window Identifier",L"Diagnostics",L"Pick a window to inspect its title, owning process and display details.",-1,L"WaymarkHome.exe",L"WaymarkHome.exe",false,nullptr,false,false,L"--window-identifier"},
 {57664,L"About Waymark",L"Workspace",L"Review the current Waymark build, architecture and data formats.",-1,L"..\\..\\Workspace\\X64\\WaymarkJob.exe",L"..\\..\\Workspace\\X86\\WaymarkJob.exe",false,nullptr,false,false,L"--page about"},
 {42768,L"WayFile",L"Waymark tools",L"Copy and compare files.",0},
 {60025,L"WayDisk",L"Waymark tools",L"Capture, verify and restore disk images, or clone disks.",10},
 // Waymark Toolkit's command now opens WayFile's Profile backup; the Toolkit page itself is gone (0.9.2).
 {42784,L"Profile backup",L"Waymark tools",L"Back up a customer's Windows profile and common folders with WayFile.",-1,L"..\\..\\Files\\X64\\WaymarkFileManager.exe",L"..\\..\\Files\\X86\\WaymarkFileManager.exe",false,nullptr,false,false,L"--profile-backup"},
 {42816,L"WayRemove (help shortcut)",L"Waymark tools",L"Uninstall programs and review leftover files and settings.",3,nullptr,nullptr,false,nullptr,false},
 {ProcessesCommand,L"WayMon",L"Waymark tools",L"Inspect processes, modules, services and handles. Review the exact targets before ending a process or tree.",-1,L"Processes\\WaymarkProcesses.exe",L"Processes\\WaymarkProcesses.exe"},
 // The original Process Analyzer command now opens native Processes (retired 10 November 2026 at the user's request).
 {42832,L"WayMon",L"Waymark tools",L"Inspect processes, modules, services and handles. Review the exact targets before ending a process or tree.",-1,L"Processes\\WaymarkProcesses.exe",L"Processes\\WaymarkProcesses.exe"},
 {2817,L"Browse Waymark...",L"Windows shortcuts",L"Opens the Waymark folder in File Explorer.",-1,L"explorer.exe",L"explorer.exe",false,nullptr,false,true,nullptr},
 {3304,L"WaySense",L"Waymark tools",L"Watch temperatures, clocks, load, power and battery wear live, with min, max, a CSV log and a report.",14,nullptr,nullptr,false,nullptr,false},
 {60026,L"WayBSOD",L"Waymark tools",L"Review blue-screen crash dumps and the drivers they point to.",13},
 {60027,L"WayNet",L"Waymark tools",L"Find network adapter problems and install a matching driver from Windows or Waymark's driver packs.",12},
 {3196,L"Windows Disk Management",L"Windows shortcuts",L"Opens Windows Disk Management in Windows.",-1,L"diskmgmt.msc",L"diskmgmt.msc",false,nullptr,false,true,nullptr},
 {3289,L"File Association Fix",L"Windows repairs",L"Opens WayFix to review this repair's exact changes before applying it.",-1,L"..\\..\\Support\\X64\\WaymarkWayFix.exe",L"..\\..\\Support\\X86\\WaymarkWayFix.exe",false,nullptr,false,false,L"--fix 3289"},
 {3287,L"Reset File Attributes",L"Windows repairs",L"Opens WayFix to review this repair's exact changes before applying it.",-1,L"..\\..\\Support\\X64\\WaymarkWayFix.exe",L"..\\..\\Support\\X86\\WaymarkWayFix.exe",false,nullptr,false,false,L"--fix 3287"},
 {3391,L"Restore default services",L"Windows repairs",L"Opens WayFix to review this repair's exact changes before applying it.",-1,L"..\\..\\Support\\X64\\WaymarkWayFix.exe",L"..\\..\\Support\\X86\\WaymarkWayFix.exe",false,nullptr,false,false,L"--fix 3391"},
 {3393,L"Restore network services",L"Windows repairs",L"Opens WayFix to review this repair's exact changes before applying it.",-1,L"..\\..\\Support\\X64\\WaymarkWayFix.exe",L"..\\..\\Support\\X86\\WaymarkWayFix.exe",false,nullptr,false,false,L"--fix 3393"},
 {2961,L"Display resolution",L"Display",L"Opens WayFix at its Display card to try a lower resolution; it reverts automatically unless you keep it.",-1,L"..\\..\\Support\\X64\\WaymarkWayFix.exe",L"..\\..\\Support\\X86\\WaymarkWayFix.exe",false,nullptr,false,false,nullptr},
 {2962,L"800 x 600",L"Display",L"Opens WayFix to change the display resolution; it reverts automatically unless you keep it.",-1,L"..\\..\\Support\\X64\\WaymarkWayFix.exe",L"..\\..\\Support\\X86\\WaymarkWayFix.exe",false,nullptr,false,false,L"--fix 2962"},
 {2963,L"1024 x 768",L"Display",L"Opens WayFix to change the display resolution; it reverts automatically unless you keep it.",-1,L"..\\..\\Support\\X64\\WaymarkWayFix.exe",L"..\\..\\Support\\X86\\WaymarkWayFix.exe",false,nullptr,false,false,L"--fix 2963"},
 {2964,L"1280 x 1024",L"Display",L"Opens WayFix to change the display resolution; it reverts automatically unless you keep it.",-1,L"..\\..\\Support\\X64\\WaymarkWayFix.exe",L"..\\..\\Support\\X86\\WaymarkWayFix.exe",false,nullptr,false,false,L"--fix 2964"},
 offlineRegistry,
 {60023,L"Offline Account Recovery",L"System tools",L"List the local accounts of an offline Windows and turn a disabled one back on in a saved copy.",-1,
  L"..\\..\\Support\\X64\\WaymarkWindowsRecovery.exe",L"..\\..\\Support\\X86\\WaymarkWindowsRecovery.exe",false,nullptr,false,false,L"--account-recovery"},
 {60024,L"Drive Health",L"Diagnostics",L"See the health each drive reports: temperature, wear, power-on hours and warning signs. Read-only.",-1,
  L"..\\..\\Support\\X64\\WaymarkDiskImageClone.exe",L"..\\..\\Support\\X86\\WaymarkDiskImageClone.exe",false,nullptr,false,false,L"--drive-health"},
 {3280,L"Set to English [USA]",L"Waymark PE",L"Review and apply the US keyboard in this PE session.",-1,L"WaymarkHome.exe",L"WaymarkHome.exe",false,nullptr,true,false,L"--pe-keyboard 0409:00000409"},
 {3281,L"Set to French [Canada]",L"Waymark PE",L"Review and apply the Canadian French keyboard in this PE session.",-1,L"WaymarkHome.exe",L"WaymarkHome.exe",false,nullptr,true,false,L"--pe-keyboard 0C0C:00001009"},
 {3282,L"Set to Spanish [Mexico]",L"Waymark PE",L"Review and apply the Latin American keyboard in this PE session.",-1,L"WaymarkHome.exe",L"WaymarkHome.exe",false,nullptr,true,false,L"--pe-keyboard 080A:0000080A"},
 {2988,L"Command Prompt",L"Windows shortcuts",L"Opens Command Prompt in Windows.",-1,L"cmd.exe",L"cmd.exe",false,nullptr,false,true,nullptr},
 {2818,L"Run...",L"Windows shortcuts",L"Opens the Windows Run box.",-1,L"explorer.exe",L"explorer.exe",false,nullptr,false,true,L"shell:::{2559a1f3-21d7-11d4-bdaf-00c04f60b9f0}"},
 {3363,L"WayRemove (toolbox)",L"Waymark tools",L"Uninstall programs and review leftover files and settings.",3,nullptr,nullptr,false,nullptr,false},
 {3180,L"Computer Management",L"Windows shortcuts",L"Opens Computer Management in Windows.",-1,L"compmgmt.msc",L"compmgmt.msc",false,nullptr,false,true,nullptr},
 {2824,L"Control Panel",L"Windows shortcuts",L"Opens Control Panel in Windows.",-1,L"control.exe",L"control.exe",false,nullptr,false,true,nullptr},
 {3172,L"Device Manager",L"Windows shortcuts",L"Opens Device Manager in Windows.",-1,L"devmgmt.msc",L"devmgmt.msc",false,nullptr,false,true,nullptr},
 {3155,L"Display settings",L"Windows shortcuts",L"Opens Display settings in Windows.",-1,L"ms-settings:display",L"ms-settings:display",false,nullptr,false,true,nullptr},
 {3177,L"Event Viewer",L"Windows shortcuts",L"Opens Event Viewer in Windows.",-1,L"eventvwr.msc",L"eventvwr.msc",false,nullptr,false,true,nullptr},
 {2987,L"Registry Editor",L"Windows shortcuts",L"Opens Registry Editor in Windows.",-1,L"regedit.exe",L"regedit.exe",false,nullptr,false,true,nullptr},
 {3174,L"System Properties",L"Windows shortcuts",L"Opens System Properties in Windows.",-1,L"sysdm.cpl",L"sysdm.cpl",false,nullptr,false,true,nullptr},
 {3205,L"User Accounts",L"Windows shortcuts",L"Opens User Accounts in Windows.",-1,L"control.exe",L"control.exe",false,nullptr,false,true,L"/name Microsoft.UserAccounts"},
 {3176,L"DirectX Diagnostic Tool",L"Windows shortcuts",L"Opens DirectX Diagnostic Tool in Windows.",-1,L"dxdiag.exe",L"dxdiag.exe",false,nullptr,false,true,nullptr},
 {2830,L"Defragment and Optimize Drives",L"Windows shortcuts",L"Opens Defragment and Optimize Drives in Windows.",-1,L"dfrgui.exe",L"dfrgui.exe",false,nullptr,false,true,nullptr},
 {3209,L"Group Policy Editor",L"Windows shortcuts",L"Opens the Local Group Policy Editor (not part of Windows Home editions).",-1,L"gpedit.msc",L"gpedit.msc",false,nullptr,false,true,nullptr},
 {3193,L"Internet Options",L"Windows shortcuts",L"Opens Internet Options in Windows.",-1,L"inetcpl.cpl",L"inetcpl.cpl",false,nullptr,false,true,nullptr},
 {3188,L"Network Connections",L"Windows shortcuts",L"Opens Network Connections in Windows.",-1,L"ncpa.cpl",L"ncpa.cpl",false,nullptr,false,true,nullptr},
 {3178,L"Network and Sharing Center",L"Windows shortcuts",L"Opens Network and Sharing Center in Windows.",-1,L"control.exe",L"control.exe",false,nullptr,false,true,L"/name Microsoft.NetworkAndSharingCenter"},
 {3173,L"Windows Defender Firewall",L"Windows shortcuts",L"Opens Windows Defender Firewall in Windows.",-1,L"firewall.cpl",L"firewall.cpl",false,nullptr,false,true,nullptr},
 {3198,L"Windows Defender Firewall (Advanced)",L"Windows shortcuts",L"Opens Windows Defender Firewall (Advanced) in Windows.",-1,L"wf.msc",L"wf.msc",false,nullptr,false,true,nullptr},
 {3165,L"Performance Monitor",L"Windows shortcuts",L"Opens Performance Monitor in Windows.",-1,L"perfmon.exe",L"perfmon.exe",false,nullptr,false,true,nullptr},
 {3219,L"Reliability Monitor",L"Windows shortcuts",L"Opens Reliability Monitor: crashes, failed updates and installs, day by day.",-1,L"perfmon.exe",L"perfmon.exe",false,nullptr,false,true,L"/rel"},
 {3171,L"System Information",L"Windows shortcuts",L"Opens System Information in Windows.",-1,L"msinfo32.exe",L"msinfo32.exe",false,nullptr,false,true,nullptr},
 {3175,L"System Restore",L"Windows shortcuts",L"Opens System Restore in Windows.",-1,L"rstrui.exe",L"rstrui.exe",false,nullptr,false,true,nullptr},
 {3208,L"User Accounts (Advanced)",L"Windows shortcuts",L"Opens User Accounts (Advanced) in Windows.",-1,L"netplwiz.exe",L"netplwiz.exe",false,nullptr,false,true,nullptr},
 // Added in 0.9.2: everyday technician shortcuts that the old menu did not have.
 {60030,L"Services",L"Windows shortcuts",L"Opens Services in Windows.",-1,L"services.msc",L"services.msc",false,nullptr,false,true,nullptr},
 {60031,L"Task Manager",L"Windows shortcuts",L"Opens Task Manager in Windows.",-1,L"taskmgr.exe",L"taskmgr.exe",false,nullptr,false,true,nullptr},
 {60032,L"Task Scheduler",L"Windows shortcuts",L"Opens Task Scheduler in Windows.",-1,L"taskschd.msc",L"taskschd.msc",false,nullptr,false,true,nullptr},
 {60033,L"Programs and Features",L"Windows shortcuts",L"Opens Programs and Features in Windows.",-1,L"appwiz.cpl",L"appwiz.cpl",false,nullptr,false,true,nullptr},
 {60034,L"Power Options",L"Windows shortcuts",L"Opens Power Options in Windows.",-1,L"powercfg.cpl",L"powercfg.cpl",false,nullptr,false,true,nullptr},
 {60035,L"Windows Update",L"Windows shortcuts",L"Opens Windows Update in Windows.",-1,L"ms-settings:windowsupdate",L"ms-settings:windowsupdate",false,nullptr,false,true,nullptr},
 {60036,L"Windows Security",L"Windows shortcuts",L"Opens Windows Security: virus protection, firewall and device security.",-1,L"windowsdefender:",L"windowsdefender:",false,nullptr,false,true,nullptr},
 {3356,L"Shut Down",L"Power",L"Changes the Windows session or boot state. Save your work before continuing.",-1,nullptr,nullptr,true,nullptr,false},
 {3352,L"Restart",L"Power",L"Changes the Windows session or boot state. Save your work before continuing.",-1,nullptr,nullptr,true,nullptr,false},
 {3357,L"Sign out",L"Power",L"Changes the Windows session or boot state. Save your work before continuing.",-1,nullptr,nullptr,true,nullptr,false},
 {3355,L"Reboot to Waymark PE",L"Power",L"Changes the Windows session or boot state. Save your work before continuing.",-1,nullptr,nullptr,true,L"Waymark PE boot integration is not configured.",false},
 {65000,L"WDIAG",L"Diagnostics",L"Test CPU, memory, disks and heat.",4,nullptr,nullptr,false,nullptr,false},
};
inline const Feature* find(unsigned command){if(command==offlineRegistryPe.command)return &offlineRegistryPe;for(const auto& feature:features)if(feature.command==command)return &feature;return nullptr;}
inline const wchar_t* arm64Path(const Feature& feature){
 if(feature.tool>=0)return home::arm64ToolPath(feature.tool);
 if(feature.windows)return feature.x64;
 switch(feature.command){
 case 57664:return L"..\\..\\Workspace\\ARM64\\WaymarkJob.exe";
 case 42784:return L"..\\..\\Files\\ARM64\\WaymarkToolkit.exe";
 case 60024:return home::arm64ToolPath(10);
 case 3031:case 3042:case 3227:case 3100:return L"WaymarkHome.exe";
 case 3289:case 3287:case 3391:case 3393:case 2961:case 2962:case 2963:case 2964:
  return home::arm64ToolPath(5);
 case ProcessesCommand:case 42832:return L"Processes\\WaymarkProcesses.exe";
 default:return nullptr;
 }
}
enum class Power{None,ShutDown,Restart,SignOut};
inline Power powerAction(unsigned command){switch(command){case 3356:return Power::ShutDown;case 3352:return Power::Restart;case 3357:return Power::SignOut;default:return Power::None;}}
inline bool originalScreen(const Feature& feature){
#if defined(_M_ARM64)
 if(arm64Path(feature))return false;
#endif
 return feature.tool>=0?home::tools[size_t(feature.tool)].command!=0:!feature.x64&&powerAction(feature.command)==Power::None;
}
inline const wchar_t* exclusion(unsigned command){
 switch(command){
 case 20000:return L"Legacy dynamic placeholder; no scanner packages bundled.";
 case 2782:return L"Native keyboard navigation replaces legacy view cycling.";
 case 2784:return L"Native keyboard navigation replaces legacy view cycling.";
 case 3296:return L"Native Home is the default view.";
 case 57665:return L"Exit is available from the Waymark menu.";
 case 3263:return L"Offline guide is available from Help.";
 case 3147:return L"Removed at the user's request.";
 case 2948:return L"Support Tools is part of Home: its tools have rows of their own.";
 case 3183:return L"Shared Folder Wizard was retired; Computer Management covers shared folders.";
 case 3234:return L"Replaced by WDIAG.";
 // Programs from the old toolbox whose packages are not part of this suite: accounted for, never listed.
 case 3250:case 3303:case 3388:case 3338:case 2849:case 3375:case 3067:case 3389:case 3369:case 3307:case 3366:case 3367:case 3385:case 3386:case 3387:case 3299:case 3300:case 3301:case 3023:case 3370:case 3335:case 3290:return L"Package not bundled in this suite.";
 default:return nullptr;}}
// Old toolbar and help-menu aliases keep routing through find() but are not listed twice.
inline bool alias(unsigned command){
 if(command==42832)return true;
 return command==42816||command==3363||command==3158||(command>=2962&&command<=2964);} // 2962-2964: the old fixed resolutions route but are not listed; "Display resolution" (2961) stands for them
inline bool legacyCommand(unsigned command){const auto feature=find(command);return feature&&feature->tool<0&&!feature->x64&&!feature->unavailable&&powerAction(command)==Power::None;}
inline std::wstring folded(std::wstring_view text){std::wstring result(text);for(auto& c:result)c=wchar_t(std::towlower(c));return result;}
// Names used until 0.9.7, still searchable (never shown): a technician typing the old name finds the renamed tool.
inline const wchar_t* formerName(unsigned command){return command==2838?L"Temp Cleaner":command==3226?L"Windows Fixes":command==3058?L"Startup Manager":command==60027?L"Network Rescue":L"";}
inline bool matches(const Feature& feature,std::wstring_view query){const auto text=folded(std::wstring(feature.name)+L" "+feature.category+L" "+feature.detail+L" "+formerName(feature.command));return text.find(folded(query))!=std::wstring::npos;}
}
