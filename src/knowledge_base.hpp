#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "tool_route_kind.hpp"

namespace knowledge {
using tool_links::Kind;
enum class EventAction {None, DriveHealth, Recovery, BlueScreens, Fix, Diagnostics, Network};
struct EventHelp {const wchar_t* meaning;const wchar_t* advice;EventAction action=EventAction::None;};
struct EventEntry {
 std::wstring_view provider;
 unsigned id;
 EventHelp help;
 const char* source;
 bool contains=false;
 unsigned repair=0;
 // Microsoft documents the event as expected and safe to ignore, so WayLog may still fold its repeats.
 bool routine=false;
};
// Event IDs are scoped to their provider. ID zero is a legacy provider-wide fallback.
inline constexpr EventEntry events[]={
 {L"bugcheck",1001,{L"Windows recorded a blue screen.",L"Open WayBSOD to review the stop code and any available dump.",EventAction::BlueScreens},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/troubleshoot-unexpected-reboots-system-event-logs",true},
 {L"wer-systemerrorreporting",1001,{L"Windows recorded a blue screen.",L"Open WayBSOD to review the stop code and any available dump.",EventAction::BlueScreens},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/troubleshoot-unexpected-reboots-system-event-logs",true},
 {L"kernel-power",41,{L"Windows restarted without a clean shutdown. This event does not identify the cause.",L"Check the power supply or battery. Look for a blue screen report around the same time.",EventAction::BlueScreens},"https://learn.microsoft.com/en-us/troubleshoot/windows-client/performance/event-id-41-restart",true},
 {L"eventlog",6008,{L"Windows restarted without a clean shutdown. This event does not identify the cause.",L"Check the power supply or battery. Look for a blue screen report around the same time.",EventAction::BlueScreens},"https://learn.microsoft.com/en-us/troubleshoot/windows-client/performance/event-id-41-restart"},
 {L"kernel-power",137,{L"The firmware changed a processor memory setting across a power transition.",L"If resuming is slow or unreliable, check the PC maker's support notes."},"https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/system-power-states",true},
 {L"application error",1000,{L"Windows recorded a program crash.",L"If it repeats, check for an update or repair the program's installation."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/troubleshoot-application-service-crashing-behavior"},
 {L"application hang",1002,{L"A program stopped responding and was closed.",L"Check for an update and note what was open when the program stopped responding."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/troubleshoot-application-service-crashing-behavior"},
 {L"ntfs",50,{L"Windows could not finish saving buffered data. The affected file may be incomplete.",L"Back up readable files, then check the drive and its connection.",EventAction::DriveHealth},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/networking/troubleshoot-event-id-50-error",true},
 {L"@delayed-write",26,{L"Windows could not finish saving buffered data. The affected file may be incomplete.",L"Back up readable files, then check the drive and its connection.",EventAction::DriveHealth},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/networking/troubleshoot-event-id-50-error"},
 {L"ntfs",57,{L"Windows could not finish flushing the NTFS transaction log to storage.",L"Back up readable files and check the drive connection. Use Windows Recovery to review disk check options.",EventAction::Recovery},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors",true},
 {L"ntfs",140,{L"Windows could not finish flushing the NTFS transaction log to storage.",L"Back up readable files and check the drive connection. Use Windows Recovery to review disk check options.",EventAction::Recovery},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors",true},
 {L"ntfs",55,{L"Windows reported a problem with the file system or its transaction manager.",L"Back up readable files before running a disk check from Windows Recovery.",EventAction::Recovery},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors",true},
 {L"ntfs",98,{L"Windows reported a problem with the file system or its transaction manager.",L"Back up readable files before running a disk check from Windows Recovery.",EventAction::Recovery},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors",true},
 {L"ntfs",137,{L"Windows reported a problem with the file system or its transaction manager.",L"Back up readable files before running a disk check from Windows Recovery.",EventAction::Recovery},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors",true},
 {L"disk",7,{L"The disk reported a bad block or controller error.",L"Back up readable files, then check the drive in Drive Health.",EventAction::DriveHealth},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors"},
 {L"disk",11,{L"The disk reported a bad block or controller error.",L"Back up readable files, then check the drive in Drive Health.",EventAction::DriveHealth},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors"},
 {L"disk",157,{L"Windows lost access to the disk without a normal removal.",L"Check the drive connection and review Drive Health.",EventAction::DriveHealth},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors"},
 {L"disk",51,{L"Windows reported a storage request problem, retry or reset.",L"Check the cable, port and drive health.",EventAction::DriveHealth},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors"},
 {L"disk",153,{L"Windows reported a storage request problem, retry or reset.",L"Check the cable, port and drive health.",EventAction::DriveHealth},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors"},
 {L"volmgr",46,{L"Windows could not initialize or write a crash dump.",L"Check the paging file, crash dump settings and free space on the system drive.",EventAction::BlueScreens},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/event-id-46-start-a-computer",true},
 {L"volmgr",49,{L"Windows could not initialize or write a crash dump.",L"Check the paging file, crash dump settings and free space on the system drive.",EventAction::BlueScreens},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/event-id-46-start-a-computer",true},
 {L"volmgr",161,{L"Windows could not initialize or write a crash dump.",L"Check the paging file, crash dump settings and free space on the system drive.",EventAction::BlueScreens},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/event-id-46-start-a-computer",true},
 {L"volsnap",25,{L"Windows reported a shadow-copy storage limit or space problem.",L"Check free space and the shadow-copy storage settings."},"https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/vssadmin-resize-shadowstorage",true},
 {L"volsnap",36,{L"Windows reported a shadow-copy storage limit or space problem.",L"Check free space and the shadow-copy storage settings."},"https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/vssadmin-resize-shadowstorage",true},
 {L"display",4101,{L"The graphics driver stopped responding and recovered.",L"If it repeats, update or reinstall the graphics driver."},"https://learn.microsoft.com/en-us/windows-hardware/drivers/display/timeout-detection-and-recovery",true},
 {L"kernel-pnp",219,{L"A driver did not load for a device.",L"Check the device in Device Manager and look for a driver from the device maker."},"https://learn.microsoft.com/en-us/troubleshoot/windows-client/setup-upgrade-and-drivers/event-id-219-when-device-plugged-in-windows-system",true},
 {L"kernel-pnp",225,{L"A program was still using a device Windows tried to remove.",L"Close programs using the device, then try ejecting it again."},"https://learn.microsoft.com/en-us/windows/win32/api/cfgmgr32/nf-cfgmgr32-cm_request_device_ejectw",true},
 {L"userpnp",20001,{L"Windows reported the result of setting up a device or driver.",L"Check the device name and result code in the message, then review the driver in Device Manager."},"https://learn.microsoft.com/en-us/windows-hardware/drivers/install/setupapi-device-installation-log-entries",true},
 {L"kernel-pnp",411,{L"Windows reported the result of setting up a device or driver.",L"Check the device name and result code in the message, then review the driver in Device Manager."},"https://learn.microsoft.com/en-us/windows-hardware/drivers/install/setupapi-device-installation-log-entries",true},
 {L"driverframeworks",10110,{L"Windows reported a problem with a user-mode driver or its host process.",L"Check the named device and look for an updated driver."},"https://learn.microsoft.com/en-us/troubleshoot/windows-client/setup-upgrade-and-drivers/event-id-219-when-device-plugged-in-windows-system",true},
 {L"driverframeworks",10111,{L"Windows reported a problem with a user-mode driver or its host process.",L"Check the named device and look for an updated driver."},"https://learn.microsoft.com/en-us/troubleshoot/windows-client/setup-upgrade-and-drivers/event-id-219-when-device-plugged-in-windows-system",true},
 {L"service control manager",7000,{L"A service failed to start or respond in time.",L"Review the service name and its dependencies. WayFix can restore default services.",EventAction::Fix},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/system-management-components/service-not-start-events-7000-7011-time-out-error",false,3391},
 {L"service control manager",7009,{L"A service failed to start or respond in time.",L"Review the service name and its dependencies. WayFix can restore default services.",EventAction::Fix},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/system-management-components/service-not-start-events-7000-7011-time-out-error",false,3391},
 {L"service control manager",7011,{L"A service failed to start or respond in time.",L"Review the service name and its dependencies. WayFix can restore default services.",EventAction::Fix},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/system-management-components/service-not-start-events-7000-7011-time-out-error",false,3391},
 {L"service control manager",7031,{L"A service stopped unexpectedly.",L"Check the service name and nearby events for the same service."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/system-management-components/service-not-start-events-7000-7011-time-out-error"},
 {L"service control manager",7034,{L"A service stopped unexpectedly.",L"Check the service name and nearby events for the same service."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/system-management-components/service-not-start-events-7000-7011-time-out-error"},
 {L"windowsupdateclient",20,{L"Windows Update reported a failure while installing, checking for, or downloading an update.",L"Check the update name and error code. Open WayFix to review Windows Update repairs.",EventAction::Fix},"https://learn.microsoft.com/en-us/windows/deployment/update/windows-update-logs",true,9002},
 {L"windowsupdateclient",25,{L"Windows Update reported a failure while installing, checking for, or downloading an update.",L"Check the update name and error code. Open WayFix to review Windows Update repairs.",EventAction::Fix},"https://learn.microsoft.com/en-us/windows/deployment/update/windows-update-logs",true,9002},
 {L"windowsupdateclient",31,{L"Windows Update reported a failure while installing, checking for, or downloading an update.",L"Check the update name and error code. Open WayFix to review Windows Update repairs.",EventAction::Fix},"https://learn.microsoft.com/en-us/windows/deployment/update/windows-update-logs",true,9002},
 {L"dns client",1014,{L"A name lookup timed out.",L"Check connectivity and DNS settings. WayFix can review network repairs.",EventAction::Fix},"https://learn.microsoft.com/en-us/troubleshoot/windows-client/networking/troubleshoot-dns-client-resolution-issues",true,9015},
 {L"tcpip",4199,{L"Windows detected an IP address conflict.",L"Check the adapter's address and the router's DHCP leases."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/networking/event-4199-windows-client-cannot-get-ip-address-dhcp-server",true},
 {L"dhcp",1001,{L"Windows could not obtain an IP address from DHCP.",L"Check the connection and whether the router or DHCP server is reachable."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/networking/dhcp-client-fail-obtain-valid-ip-address",true},
 {L"user32",1074,{L"A process requested a shutdown or restart.",L"Read the process name and reason. Compare the time with nearby shutdown events."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/troubleshoot-unexpected-reboots-system-event-logs"},
 {L"eventlog",6005,{L"The Windows Event Log service started.",L"Use the timestamp with nearby startup events to establish when Windows came back."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/troubleshoot-unexpected-reboots-system-event-logs"},
 {L"eventlog",6009,{L"Windows logged its OS version during startup.",L"Compare its timestamp with the latest shutdown and startup events."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/troubleshoot-unexpected-reboots-system-event-logs"},
 {L"kernel-general",12,{L"Windows recorded an operating system startup.",L"Compare this timestamp with the preceding shutdown."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/troubleshoot-unexpected-reboots-system-event-logs",true},
 {L"kernel-general",13,{L"Windows recorded an operating system shutdown.",L"Check earlier events for the process or error that preceded it."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/troubleshoot-unexpected-reboots-system-event-logs",true},
 {L"service control manager",7045,{L"A service was installed.",L"Check the service name and executable path. If crashes began afterward, check whether the service installed a driver."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/troubleshoot-unexpected-reboots-system-event-logs"},
 {L"windowsupdateclient",19,{L"Windows reports that an update was installed.",L"Note the KB number and compare its installation time with the start of the problem."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/troubleshoot-unexpected-reboots-system-event-logs",true},
 {L"distributedcom",10016,{L"A COM activation request lacked the specified permissions.",L"Microsoft documents several expected cases. Compare the CLSID and APPID before changing permissions."},"https://learn.microsoft.com/en-us/troubleshoot/windows-client/application-management/event-10016-logged-when-accessing-dcom",true,0,true},
 {L"windows error reporting",1001,{L"Windows Error Reporting recorded a program problem report.",L"Look for the matching Application Error event and compare the application, faulting module and report ID."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/troubleshoot-application-service-crashing-behavior"},
 {L".net runtime",1026,{L"A .NET application ended after an unhandled exception.",L"Read the exception and stack in the event. Compare them with the matching Application Error entry."},"https://learn.microsoft.com/en-us/troubleshoot/developer/webapps/iis/site-behavior-performance/process-termination-crash"},
 {L"group policy",1058,{L"Windows could not read a Group Policy file from a domain controller.",L"Check the named domain controller, its DNS resolution and access to the policy path."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/group-policy/applying-group-policy-troubleshooting-guidance",true},
 {L"group policy",1053,{L"Group Policy could not resolve the user name.",L"Expected when the PC is away from the company network. On that network, read the error code and check DNS and the connection to the domain controller."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/group-policy/applying-group-policy-troubleshooting-guidance",true},
 {L"grouppolicy",1058,{L"Windows could not read a Group Policy file from a domain controller.",L"Check the named domain controller, its DNS resolution and access to the policy path."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/group-policy/applying-group-policy-troubleshooting-guidance",true},
 {L"grouppolicy",1053,{L"Group Policy could not resolve the user name.",L"Expected when the PC is away from the company network. On that network, read the error code and check DNS and the connection to the domain controller."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/group-policy/applying-group-policy-troubleshooting-guidance",true},
 {L"grouppolicy",1129,{L"Group Policy could not reach a domain controller because no network connection was available.",L"Expected when the PC starts away from the company network. On that network, check the network connection and DNS."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/group-policy/applying-group-policy-troubleshooting-guidance",true},
 {L"wlan-autoconfig",4001,{L"The WLAN AutoConfig service stopped. This is normal at shutdown, at sleep or when Wi-Fi is turned off.",L"If Wi-Fi drops while the PC is in use, check whether the service stopped at the same time and review the Wi-Fi driver in WayNet.",EventAction::Network},"https://learn.microsoft.com/en-us/windows-hardware/drivers/network/",true},
 {L"wlan-autoconfig",11004,{L"Wireless security stopped for a Wi-Fi connection, usually because the PC disconnected or moved to another access point.",L"Occasional entries are normal. If they repeat with dropped connections, check the signal and router, then the Wi-Fi driver in WayNet.",EventAction::Network},"https://learn.microsoft.com/en-us/windows-hardware/drivers/network/",true},
 {L"wlan-autoconfig",10002,{L"The Wi-Fi vendor's extension module stopped, usually together with the adapter or at sleep.",L"Normal on its own. If Wi-Fi fails at the same times, update or reinstall the Wi-Fi driver in WayNet.",EventAction::Network},"https://learn.microsoft.com/en-us/windows-hardware/drivers/network/",true},
 {L"winlogon",4006,{L"Windows logon could not start the user application named in the event.",L"If the desktop is blank, check the listed command and whether local Users group membership changed."},"https://learn.microsoft.com/en-us/troubleshoot/windows-client/shell-experience/windows-logon-process-failed-spawn-user-app",true},
 {L"user profiles service",1530,{L"Windows found user registry handles still open during sign-out.",L"If sign-out is slow, check the processes named in the event."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/user-profiles-and-logon/windows-log-off-errors-events",true},
 {L"user profile service",1530,{L"Windows found user registry handles still open during sign-out.",L"If sign-out is slow, check the processes named in the event."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/user-profiles-and-logon/windows-log-off-errors-events",true},
 {L"vss",8193,{L"Volume Shadow Copy Service reported an error during an operation.",L"Read the failing operation and error code. Check the affected VSS writer and nearby backup events."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/vss-error-8193-restart-cryptographic-services"},
 {L"vss",12289,{L"Volume Shadow Copy Service recorded a failed operation.",L"Check the operation and error code. Compare the time with the backup or restore log."},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/event-12289-vss-backup-restore"},
 {L"windows defender",3002,{L"A Defender real-time protection feature failed.",L"Check the feature and error code, then restart and run a full scan if protection was interrupted."},"https://learn.microsoft.com/en-us/defender-endpoint/troubleshoot-microsoft-defender-antivirus",true},
 {L"windows defender",3007,{L"Defender recovered a real-time protection feature.",L"Run a full scan to check for items that could have been missed."},"https://learn.microsoft.com/en-us/defender-endpoint/troubleshoot-microsoft-defender-antivirus",true},
 {L"windows defender",1116,{L"Defender reported a threat detection.",L"Review the detected item and check Protection History for the action taken."},"https://learn.microsoft.com/en-us/defender-endpoint/troubleshoot-microsoft-defender-antivirus",true},
 {L"windows defender",1117,{L"Defender took action on a detected threat.",L"Check the action and status in Protection History."},"https://learn.microsoft.com/en-us/defender-endpoint/troubleshoot-microsoft-defender-antivirus",true},
 {L"windows defender",5007,{L"A Defender configuration value changed.",L"Check the old and new values. If the change was unexpected, review security policy and Protection History."},"https://learn.microsoft.com/en-us/defender-endpoint/troubleshoot-microsoft-defender-antivirus",true},
 {L"time-service",36,{L"Windows Time has been unable to synchronize with a time source.",L"Check the time source and last successful sync with w32tm /query /status."},"https://learn.microsoft.com/en-us/windows-server/networking/windows-time-service/windows-time-service-tools-and-settings",true},
 {L"time-service",47,{L"The time client received no valid reply from the configured peer.",L"Check the named peer, its DNS resolution and UDP port 123."},"https://learn.microsoft.com/en-us/windows-server/networking/windows-time-service/windows-time-service-tools-and-settings",true},
 {L"storport",129,{L"Windows logged a reset after a storage request timed out.",L"Check the affected controller and drive, and compare related disk events.",EventAction::DriveHealth},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors",true},
 {L"stornvme",129,{L"Windows logged a reset after a storage request timed out.",L"Check the affected controller and drive, and compare related disk events.",EventAction::DriveHealth},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors"},
 {L"storahci",129,{L"Windows logged a reset after a storage request timed out.",L"Check the affected controller and drive, and compare related disk events.",EventAction::DriveHealth},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors"},
 {L"whea-logger",17,{L"Windows logged a hardware error that was corrected.",L"Check the reported component and PCIe address. Investigate if the same component repeatedly reports errors.",EventAction::Diagnostics},"https://learn.microsoft.com/en-us/windows-hardware/drivers/whea/whea-hardware-error-events",true},
 {L"whea-logger",18,{L"Windows logged a fatal processor-reported hardware error.",L"Read the error type and processor ID, then run WDIAG and check temperatures.",EventAction::Diagnostics},"https://learn.microsoft.com/en-us/windows-hardware/drivers/whea/whea-hardware-error-events",true},
 {L"whea-logger",19,{L"Windows logged a corrected processor-reported hardware error.",L"Check the error type, processor ID and whether the same error repeats.",EventAction::Diagnostics},"https://learn.microsoft.com/en-us/windows-hardware/drivers/whea/whea-hardware-error-events",true},
 {L"microsoft-windows-ndis",10400,{L"A network adapter began resetting and connectivity was likely interrupted briefly.",L"Check the named adapter, reset reason and nearby driver events. Review the adapter driver in WayNet.",EventAction::Network},"https://learn.microsoft.com/en-us/windows-hardware/drivers/network/reset"},
 {L"userpnp",20003,{L"Windows recorded the result of adding a service for a device.",L"Check the named service, device instance and status. Compare the time with the SetupAPI device log."},"https://learn.microsoft.com/en-us/windows-hardware/drivers/install/setupapi-device-installation-log-entries",true},
 {L"@storage",129,{L"Windows reported a storage request problem, retry or reset.",L"Check the cable, port and drive health.",EventAction::DriveHealth},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/backup-and-storage/troubleshoot-data-corruption-and-disk-errors"},
 {L"volmgr",0,{L"Windows Volume Manager reported a problem.",L"Check the Windows message for the affected volume and review Drive Health.",EventAction::DriveHealth},"https://learn.microsoft.com/en-us/troubleshoot/windows-server/performance/event-id-46-start-a-computer",true},
 {L"whea",0,{L"Windows received a hardware error report.",L"Read the report to identify the component, then run WDIAG and check temperatures."},"https://learn.microsoft.com/en-us/windows-hardware/drivers/whea/whea-hardware-error-events",true},
};

constexpr wchar_t fold(wchar_t c){return c>=L'A'&&c<=L'Z'?static_cast<wchar_t>(c-L'A'+L'a'):c;}
constexpr bool equal(std::wstring_view a,std::wstring_view b){
 if(a.size()!=b.size())return false;
 for(std::size_t i=0;i<a.size();++i)if(fold(a[i])!=fold(b[i]))return false;
 return true;
}
constexpr bool includes(std::wstring_view text,std::wstring_view part){
 for(std::size_t i=0;i+part.size()<=text.size();++i)if(equal(text.substr(i,part.size()),part))return true;
 return false;
}
inline const EventEntry* event(std::wstring_view provider,unsigned id,bool delayedWrite,bool storage){
 for(const auto& e:events){
  if(e.id&&e.id!=id)continue;
  const bool match=e.provider==L"@delayed-write"?delayedWrite:
    e.provider==L"@storage"?storage:
    e.contains?includes(provider,e.provider):equal(provider,e.provider);
  if(match)return &e;
 }
 return nullptr;
}

enum class Area {Driver,Memory,Hardware,Storage,Graphics,Power,Usb,Windows,Manual};
struct StopCode {
 std::uint32_t code;
 const wchar_t* name;
 Area area;
 const wchar_t* plain;
 std::array<const wchar_t*,3> steps;
 const char* source;
};
inline constexpr std::array<StopCode,51> stops={{
  {0x0A,L"IRQL_NOT_LESS_OR_EQUAL",Area::Driver,L"A driver touched memory it may not use at that moment.",{L"Update or roll back the driver named as the cause.",L"If no third-party driver is named, test the memory: faulty RAM causes this too.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xD1,L"DRIVER_IRQL_NOT_LESS_OR_EQUAL",Area::Driver,L"A driver used a memory address it may not use at that moment; the driver named is usually right.",{L"Update, roll back or remove the driver named as the cause.",L"Network, VPN and antivirus drivers are the usual ones.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x1E,L"KMODE_EXCEPTION_NOT_HANDLED",Area::Driver,L"A driver hit an error it did not handle.",{L"Update or roll back the driver named as the cause.",L"If it repeats with different drivers, test the memory.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x3B,L"SYSTEM_SERVICE_EXCEPTION",Area::Driver,L"A driver failed while doing work for a program.",{L"Update or roll back the driver named as the cause.",L"Graphics and antivirus drivers are common here.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x7E,L"SYSTEM_THREAD_EXCEPTION_NOT_HANDLED",Area::Driver,L"A driver's own work thread failed.",{L"Update or roll back the driver named as the cause.",L"If it appeared after a Windows update, check the PC maker for newer chipset and storage drivers.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x8E,L"KERNEL_MODE_EXCEPTION_NOT_HANDLED",Area::Driver,L"A driver hit an error it did not handle.",{L"Update or roll back the driver named as the cause.",L"If it repeats with different drivers, test the memory.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x50,L"PAGE_FAULT_IN_NONPAGED_AREA",Area::Driver,L"Something read memory that was not there: a faulty driver, damaged RAM or a failing drive.",{L"Update or roll back the driver named as the cause.",L"Test the memory, then check the system drive.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xBE,L"ATTEMPTED_WRITE_TO_READONLY_MEMORY",Area::Driver,L"A driver tried to write to protected memory.",{L"Update or remove the driver named as the cause.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xFC,L"ATTEMPTED_EXECUTE_OF_NOEXECUTE_MEMORY",Area::Driver,L"A driver tried to run code from data memory.",{L"Update or remove the driver named as the cause.",L"Scan for malware if no driver is named.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xC4,L"DRIVER_VERIFIER_DETECTED_VIOLATION",Area::Driver,L"Driver Verifier caught a driver breaking the rules (it is only on when someone turned it on).",{L"The driver named as the cause is at fault: update or remove it.",L"Turn Driver Verifier off when done: verifier /reset, then restart.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xC9,L"DRIVER_VERIFIER_IOMANAGER_VIOLATION",Area::Driver,L"Driver Verifier caught a driver mishandling a request.",{L"The driver named as the cause is at fault: update or remove it.",L"Turn Driver Verifier off when done: verifier /reset, then restart.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xCE,L"DRIVER_UNLOADED_WITHOUT_CANCELLING_PENDING_OPERATIONS",Area::Driver,L"A driver unloaded while it still had work queued.",{L"Update or remove the driver named as the cause.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xD5,L"DRIVER_PAGE_FAULT_IN_FREED_SPECIAL_POOL",Area::Driver,L"A driver used memory after giving it back.",{L"Update or remove the driver named as the cause.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xF7,L"DRIVER_OVERRAN_STACK_BUFFER",Area::Driver,L"A driver wrote past the end of its buffer.",{L"Update or remove the driver named as the cause; scan for malware.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xC2,L"BAD_POOL_CALLER",Area::Driver,L"A driver misused shared kernel memory.",{L"Update or remove the driver named as the cause.",L"Antivirus and old VPN drivers are common here.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xC5,L"DRIVER_CORRUPTED_EXPOOL",Area::Driver,L"A driver damaged shared kernel memory.",{L"Update or remove the driver named as the cause.",L"Test the memory if it keeps happening.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x19,L"BAD_POOL_HEADER",Area::Memory,L"Shared kernel memory was found damaged: a driver wrote where it should not, or RAM is faulty.",{L"Test the memory.",L"Update or remove recently installed drivers, antivirus first.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x1A,L"MEMORY_MANAGEMENT",Area::Memory,L"Windows found its memory bookkeeping damaged: usually RAM, sometimes a driver.",{L"Test the memory; reset any memory overclock (XMP/EXPO) to default.",L"Update the driver named as the cause, if any.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x4E,L"PFN_LIST_CORRUPT",Area::Memory,L"Windows' list of physical memory pages was damaged: usually RAM or a storage driver.",{L"Test the memory.",L"Update storage and chipset drivers.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x139,L"KERNEL_SECURITY_CHECK_FAILURE",Area::Driver,L"Windows found its own data damaged and stopped to stay safe: a driver, RAM or damaged system files.",{L"Update or remove the driver named as the cause.",L"Test the memory.",L"Repair Windows files: sfc /scannow, then DISM /Online /Cleanup-Image /RestoreHealth (administrator Command Prompt)."},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x13A,L"KERNEL_MODE_HEAP_CORRUPTION",Area::Driver,L"Kernel heap memory was damaged, almost always by a driver (graphics and audio drivers lead).",{L"Update the graphics and audio drivers with clean installs.",L"Test the memory if no driver is named.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x109,L"CRITICAL_STRUCTURE_CORRUPTION",Area::Memory,L"Windows' protected core was changed: faulty RAM, a driver patching the kernel, or malware.",{L"Test the memory.",L"Remove old anti-cheat, overclocking or system tweak tools; scan for malware.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x124,L"WHEA_UNCORRECTABLE_ERROR",Area::Hardware,L"The hardware itself reported a fatal error: CPU, memory, PCIe device, overheating or unstable overclock or undervolt.",{L"Reset BIOS overclock, XMP/EXPO and undervolt settings to default.",L"Check CPU temperatures under load.",L"Update the BIOS and chipset drivers."},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x9C,L"MACHINE_CHECK_EXCEPTION",Area::Hardware,L"The CPU reported a fatal hardware error.",{L"Reset overclock settings to default and check temperatures.",L"Update the BIOS.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x101,L"CLOCK_WATCHDOG_TIMEOUT",Area::Hardware,L"A CPU core stopped answering: unstable CPU, overclock, BIOS or a stuck driver.",{L"Reset overclock and undervolt settings; update the BIOS and chipset drivers.",L"Check CPU temperatures under load.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x12B,L"FAULTY_HARDWARE_CORRUPTED_PAGE",Area::Memory,L"Memory content changed by itself: faulty RAM.",{L"Test the memory; reseat or replace the RAM modules.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x133,L"DPC_WATCHDOG_VIOLATION",Area::Driver,L"A driver kept the CPU busy far too long (storage, network and graphics drivers, or old SSD firmware).",{L"Update the driver named as the cause, plus storage controller and SSD firmware.",L"Run WayLate to see which driver holds the CPU.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x9F,L"DRIVER_POWER_STATE_FAILURE",Area::Power,L"A device did not finish going to sleep or waking up.",{L"Update the driver named as the cause (often network, USB or graphics).",L"Update the BIOS and chipset drivers; try with fast startup off.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xA0,L"INTERNAL_POWER_ERROR",Area::Power,L"Windows' power management hit a fatal error, often while hibernating.",{L"Update the BIOS and chipset drivers.",L"Check the system drive: hibernation writes a large file.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x7A,L"KERNEL_DATA_INPAGE_ERROR",Area::Storage,L"Windows could not read back memory it had saved to the drive: a failing drive, cable or controller, or RAM.",{L"Check the system drive's health and SMART data.",L"Reseat the drive cable; update SSD firmware.",L"Test the memory."},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x77,L"KERNEL_STACK_INPAGE_ERROR",Area::Storage,L"Windows could not read back saved memory from the drive.",{L"Check the system drive's health and SMART data.",L"Test the memory.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x7B,L"INACCESSIBLE_BOOT_DEVICE",Area::Storage,L"Windows could not reach its own drive while starting: a storage mode change in the BIOS, a missing storage driver or a failing drive.",{L"Undo any BIOS storage mode change (AHCI/RAID/VMD).",L"Check the system drive's health.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xF4,L"CRITICAL_OBJECT_TERMINATION",Area::Storage,L"A process Windows cannot live without stopped, often because the drive stopped answering.",{L"Check the system drive's health; update SSD firmware.",L"Repair Windows files: sfc /scannow, then DISM /Online /Cleanup-Image /RestoreHealth.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x24,L"NTFS_FILE_SYSTEM",Area::Storage,L"The NTFS file system driver failed: damaged file system or failing drive.",{L"Check the system drive's health.",L"Run chkdsk C: /f and restart.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xEF,L"CRITICAL_PROCESS_DIED",Area::Windows,L"A process Windows cannot live without stopped: damaged system files, a failed update or a failing drive.",{L"Repair Windows files: sfc /scannow, then DISM /Online /Cleanup-Image /RestoreHealth.",L"Check the system drive's health.",L"Undo the most recent update if it started then."},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x116,L"VIDEO_TDR_FAILURE",Area::Graphics,L"The graphics card stopped responding and could not be reset.",{L"Clean-install the GPU driver from the GPU maker.",L"Reset GPU overclocks; check GPU temperature and power cables.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x117,L"VIDEO_TDR_TIMEOUT_DETECTED",Area::Graphics,L"The graphics card stopped responding; Windows reset it and carried on (no blue screen).",{L"Clean-install the GPU driver from the GPU maker.",L"Reset GPU overclocks; check GPU temperature.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x141,L"VIDEO_ENGINE_TIMEOUT_DETECTED",Area::Graphics,L"A graphics engine stopped responding; Windows recovered.",{L"Clean-install the GPU driver from the GPU maker.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x10E,L"VIDEO_MEMORY_MANAGEMENT_INTERNAL",Area::Graphics,L"The graphics driver damaged its own memory bookkeeping.",{L"Clean-install the GPU driver from the GPU maker.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x119,L"VIDEO_SCHEDULER_INTERNAL_ERROR",Area::Graphics,L"The graphics scheduler hit a fatal error.",{L"Clean-install the GPU driver from the GPU maker.",L"Reset GPU overclocks.",nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xFE,L"BUGCODE_USB_DRIVER",Area::Usb,L"A USB driver failed.",{L"Unplug USB devices and hubs; update the chipset and USB drivers.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x144,L"BUGCODE_USB3_DRIVER",Area::Usb,L"The USB 3 driver failed, usually because of a device or dock.",{L"Unplug docks and hubs first, then other USB devices; update the chipset and dock firmware.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0xE2,L"MANUALLY_INITIATED_CRASH",Area::Manual,L"Someone forced this crash on purpose (keyboard shortcut or a tool).",{L"Nothing to fix unless nobody meant to do it.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x1C8,L"MANUALLY_INITIATED_POWER_BUTTON_HOLD",Area::Manual,L"The power button was held down and Windows saved a dump: the PC was stuck.",{L"Look at what the PC was doing when it hung; check the drive and drivers.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-code-reference2"},
  {0x18B,L"SECURE_KERNEL_ERROR",Area::Windows,L"The part of Windows that protects sensitive data hit a fatal error.",{L"If a security driver such as csagent.sys is named, check vendor guidance and update the security product. Do not remove it without the owner's IT approval.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-0x18b--secure-kernel-error"},
  {0x15F,L"CONNECTED_STANDBY_WATCHDOG_TIMEOUT_LIVEDUMP",Area::Power,L"Connected standby took too long. Windows saved a live dump without a blue screen.",{L"Check the dump for the device delaying standby and look for driver updates from the PC maker.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-0x15f--connected-standby-watchdog-timeout-livedump"},
  {0x191,L"PF_DETECTED_CORRUPTION",Area::Windows,L"Windows detected damaged data. The code alone does not identify the cause.",{L"Review the dump and nearby System events. If this repeats, test the memory.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-0x191--pf-detected-corruption"},
  {0x154,L"UNEXPECTED_STORE_EXCEPTION",Area::Storage,L"The kernel memory store encountered an unexpected exception.",{L"Review the dump and nearby System events for storage or driver errors. Check the system drive in Drive Health.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-0x154--unexpected-store-exception"},
  {0x18,L"REFERENCE_BY_POINTER",Area::Driver,L"Windows found an invalid reference count for a kernel object. A driver likely mishandled the object.",{L"Review the crashing stack. If a driver is consistently named, update it or roll back its recent update.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-0x18--reference-by-pointer"},
  {0xE6,L"DRIVER_VERIFIER_DMA_VIOLATION",Area::Driver,L"Windows detected an invalid direct memory access operation.",{L"Use the first bug check parameter and dump to identify the violation and the device or driver involved.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-0xe6--driver-verifier-dma-violation"},
  {0xA5,L"ACPI_BIOS_ERROR",Area::Power,L"Windows found an ACPI firmware compatibility problem.",{L"Check the stop parameters and the PC maker guidance for this model.",nullptr,nullptr},"https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-0xa5--acpi-bios-error"},
}};
inline const StopCode* stopCode(std::uint32_t code){
 const auto base=code&~0x10000000u;
 for(const auto& entry:stops)if(entry.code==base)return &entry;
 return nullptr;
}

struct Family {const wchar_t* name;std::vector<std::wstring> advice;bool hidden;const char* source;};
inline const auto& families(){
 static const Family entries[]={
 {L"network driver",{L"Update the network adapter driver from the PC or adapter maker, or roll back a recent update.",L"Turn the Wi-Fi adapter off (or unplug the network cable) and measure again to confirm it is the cause.",L"Turn off power saving for the adapter in Device Manager."},false,"https://learn.microsoft.com/en-us/windows-hardware/drivers/network/"},
 {L"graphics driver",{L"Update the graphics driver from the PC maker or the GPU maker, or roll back a recent update.",L"Close games and video apps and measure again.",L"On laptops with two GPUs, test with the other GPU."},false,"https://learn.microsoft.com/en-us/windows-hardware/drivers/display/timeout-detection-and-recovery"},
 {L"storage driver",{L"Update the storage controller driver and the drive firmware.",L"Check the drive in Drive Health: a failing drive causes long storage delays."},false,"https://learn.microsoft.com/en-us/windows-hardware/drivers/storage/storport-driver-overview"},
 {L"power or ACPI driver",{L"Switch the power plan to High performance and measure again.",L"Update the BIOS/UEFI from the PC maker.",L"In the BIOS, try turning off deep C-states and other CPU power saving to test."},false,"https://learn.microsoft.com/en-us/windows-hardware/design/device-experiences/powercfg-command-line-options"},
 {L"USB driver",{L"Unplug USB devices one at a time and measure again to find the one that causes delays.",L"Update the chipset/USB drivers from the PC maker."},false,"https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-3-0-driver-stack-architecture"},
 {L"audio driver",{L"Update or roll back the audio driver.",L"Disable audio enhancements for the playback device."},false,"https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/"},
 {L"Windows driver framework or kernel: the driver behind it is not named",{L"Many drivers run through this part of Windows, so the one causing the delay is not named here.",L"Turn devices off one at a time in Device Manager (Wi-Fi, Bluetooth, webcam, card reader, touchpad) and measure again: the delays stop when the right device is off.",L"Update the chipset, Wi-Fi and Bluetooth drivers from the PC maker."},true,"https://learn.microsoft.com/en-us/windows-hardware/drivers/wdf/framework-library-versioning"},
 {L"driver",{L"Update or roll back this driver, then measure again.",L"Find the device in Device Manager and disable it briefly to test whether the delays stop."},false,"https://learn.microsoft.com/en-us/windows-hardware/test/wpt/cpu-analysis"},
 };
 return entries;
}
inline const Family& driverFamily(std::wstring_view file){
 const auto has=[&](const wchar_t* part){return includes(file,part);};
 if(has(L"wdf01000")||has(L"ntoskrnl")||has(L"ntkrnl")||equal(file,L"hal.dll"))return families()[6];
 if(has(L"ndis")||has(L"tcpip")||has(L"netwtw")||has(L"netwbw")||has(L"rtwlan")||has(L"rtwlane")||has(L"athw")||has(L"bcmwl")||has(L"e1d")||has(L"rt640")||has(L"wdiwifi")||has(L"vwifi")||has(L"qcwlan"))return families()[0];
 if(has(L"nvlddmkm")||has(L"amdkmdag")||has(L"atikmpag")||has(L"igdkmd")||has(L"dxgkrnl")||has(L"dxgmms"))return families()[1];
 if(has(L"storport")||has(L"stornvme")||has(L"storahci")||has(L"iastor")||has(L"nvme")||has(L"disk.sys")||has(L"ataport"))return families()[2];
 if(has(L"acpi")||has(L"intelppm")||has(L"amdppm")||has(L"processr"))return families()[3];
 if(has(L"usb")||has(L"xhci"))return families()[4];
 if(has(L"hdaud")||has(L"portcls")||has(L"audio")||has(L"rtkvhd")||has(L"ks.sys"))return families()[5];
 return families()[7];
}

struct DriverEntry {
 std::wstring_view file;
 const wchar_t* meaning;
 const char* source;
 std::optional<Kind> route={};
};
inline constexpr DriverEntry drivers[]={
 {L"ndis.sys",L"Windows network driver interface","https://learn.microsoft.com/en-us/windows-hardware/drivers/network/",Kind::Network},
 {L"tcpip.sys",L"Windows TCP/IP protocol driver","https://learn.microsoft.com/en-us/windows-hardware/drivers/gettingstarted/upper-and-lower-edges-of-drivers",Kind::Network},
 {L"storport.sys",L"Windows Storport storage port driver","https://learn.microsoft.com/en-us/windows-hardware/drivers/storage/storport-driver-overview",Kind::Volume},
 {L"stornvme.sys",L"Windows NVMe storage driver","https://learn.microsoft.com/en-us/windows-hardware/drivers/storage/nvme-features-supported-by-stornvme",Kind::Volume},
 {L"wdf01000.sys",L"Windows Kernel-Mode Driver Framework","https://learn.microsoft.com/en-us/windows-hardware/drivers/gettingstarted/extensions-and-driver-triples"},
 {L"dxgkrnl.sys",L"Windows DirectX graphics kernel","https://learn.microsoft.com/en-us/windows-hardware/drivers/display/windows-vista-and-later-display-driver-model-architecture"},
};
inline const DriverEntry* driver(std::wstring_view file){
 for(const auto& entry:drivers)if(equal(entry.file,file))return &entry;
 return nullptr;
}
inline bool networkDriver(std::wstring_view file){
 if(const auto* entry=driver(file);entry&&entry->route==Kind::Network)return true;
 if(equal(file,L"netio.sys"))return true;
 for(const auto part:{L"netw",L"rt6",L"e1",L"bcm",L"athw",L"rtwlan",L"mtkwl"})
  if(equal(file.substr(0,std::wstring_view(part).size()),part))return true;
 return false;
}

struct RepairError {unsigned code;const wchar_t* meaning;const char* source;};
inline constexpr RepairError repairErrors[]={
 {2,L"Windows could not find the file the step needed.","https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-"},
 {3,L"Windows could not find the path the step needed.","https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-"},
 {5,L"Windows denied access to the item the step needed.","https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-"},
 {32,L"Another process is using the file.","https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-"},
 {112,L"There is not enough free space on the destination disk.","https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-"},
 {223,L"The file is too large to keep a copy for Undo (limit 16 MB), so it was left unchanged.","https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-"},
 {1058,L"The service is disabled or has no enabled device.","https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--1000-1299-"},
};
inline const RepairError* wayFixError(unsigned code){
 for(const auto& entry:repairErrors)if(entry.code==code)return &entry;
 return nullptr;
}

// Common Windows Update failure codes (HRESULTs) in plain words, for WayLog's update rows.
struct UpdateError {std::uint32_t code;const wchar_t* meaning;};
inline constexpr UpdateError updateErrors[]={
 {0x80070002,L"a file the update needed was missing, often a damaged download cache"},
 {0x80070003,L"a folder the update needed was missing, often a damaged download cache"},
 {0x80070005,L"Windows denied access to a file or setting the update needed"},
 {0x8007000E,L"Windows ran out of memory during the update"},
 {0x80070020,L"another program, often security software, was using a file the update needed"},
 {0x80070070,L"there was not enough free disk space"},
 {0x8007045B,L"Windows was shutting down during the update"},
 {0x800705B4,L"the update timed out"},
 {0x80070643,L"the installer of the update failed"},
 {0x80073712,L"the Windows component store is damaged"},
 {0x80073D02,L"the app was in use while Windows tried to update it"},
 {0x800F081F,L"Windows could not find the source files the update needed"},
};
inline const wchar_t* updateError(std::uint32_t code){
 for(const auto& entry:updateErrors)if(entry.code==code)return entry.meaning;
 return nullptr;
}

struct DiagnosticResult {unsigned code;const char* meaning;const char* source;};
inline constexpr DiagnosticResult ataSelfTests[]={
 {0,"completed without error","https://people.freebsd.org/~imp/asiabsdcon2015/works/d2161r5-ATAATAPI_Command_Set_-_3.pdf#page=287"},
 {1,"aborted by the host","https://people.freebsd.org/~imp/asiabsdcon2015/works/d2161r5-ATAATAPI_Command_Set_-_3.pdf#page=287"},
 {2,"interrupted by a reset","https://people.freebsd.org/~imp/asiabsdcon2015/works/d2161r5-ATAATAPI_Command_Set_-_3.pdf#page=287"},
 {3,"failed with a fatal error","https://people.freebsd.org/~imp/asiabsdcon2015/works/d2161r5-ATAATAPI_Command_Set_-_3.pdf#page=287"},
 {4,"failed in an unknown test element","https://people.freebsd.org/~imp/asiabsdcon2015/works/d2161r5-ATAATAPI_Command_Set_-_3.pdf#page=287"},
 {5,"failed its electrical element","https://people.freebsd.org/~imp/asiabsdcon2015/works/d2161r5-ATAATAPI_Command_Set_-_3.pdf#page=287"},
 {6,"failed its servo/seek element","https://people.freebsd.org/~imp/asiabsdcon2015/works/d2161r5-ATAATAPI_Command_Set_-_3.pdf#page=287"},
 {7,"failed its read element","https://people.freebsd.org/~imp/asiabsdcon2015/works/d2161r5-ATAATAPI_Command_Set_-_3.pdf#page=287"},
 {8,"failed: handling damage suspected","https://people.freebsd.org/~imp/asiabsdcon2015/works/d2161r5-ATAATAPI_Command_Set_-_3.pdf#page=287"},
};
inline const DiagnosticResult* ataSelfTest(unsigned code){
 return code<std::size(ataSelfTests)?&ataSelfTests[code]:nullptr;
}
inline constexpr DiagnosticResult nvmeSelfTests[]={
 {0,"completed without error","https://nvmexpress.org/wp-content/uploads/NVM-Express-Base-Specification-2.0e-2024.07.29-Ratified.pdf#page=209"},
 {1,"aborted by a command","https://nvmexpress.org/wp-content/uploads/NVM-Express-Base-Specification-2.0e-2024.07.29-Ratified.pdf#page=209"},
 {2,"aborted by a controller reset","https://nvmexpress.org/wp-content/uploads/NVM-Express-Base-Specification-2.0e-2024.07.29-Ratified.pdf#page=209"},
 {3,"aborted by namespace removal","https://nvmexpress.org/wp-content/uploads/NVM-Express-Base-Specification-2.0e-2024.07.29-Ratified.pdf#page=209"},
 {4,"aborted by a format","https://nvmexpress.org/wp-content/uploads/NVM-Express-Base-Specification-2.0e-2024.07.29-Ratified.pdf#page=209"},
 {5,"failed with a fatal error","https://nvmexpress.org/wp-content/uploads/NVM-Express-Base-Specification-2.0e-2024.07.29-Ratified.pdf#page=209"},
 {6,"failed in an unknown segment","https://nvmexpress.org/wp-content/uploads/NVM-Express-Base-Specification-2.0e-2024.07.29-Ratified.pdf#page=209"},
 {7,"failed in segment","https://nvmexpress.org/wp-content/uploads/NVM-Express-Base-Specification-2.0e-2024.07.29-Ratified.pdf#page=209"},
 {8,"aborted for an unknown reason","https://nvmexpress.org/wp-content/uploads/NVM-Express-Base-Specification-2.0e-2024.07.29-Ratified.pdf#page=209"},
 {9,"aborted by a sanitize","https://nvmexpress.org/wp-content/uploads/NVM-Express-Base-Specification-2.0e-2024.07.29-Ratified.pdf#page=209"},
 {15,"has no recorded result","https://nvmexpress.org/wp-content/uploads/NVM-Express-Base-Specification-2.0e-2024.07.29-Ratified.pdf#page=209"},
};
inline const DiagnosticResult* nvmeSelfTest(unsigned code){
 for(const auto& entry:nvmeSelfTests)if(entry.code==code)return &entry;
 return nullptr;
}

struct HealthField {unsigned code;const wchar_t* label;const wchar_t* meaning;const char* source;};
inline constexpr HealthField nvmeWarnings[]={
 {0,L"spare blocks below threshold",L"spare blocks below threshold","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
 {1,L"temperature outside its limits",L"temperature outside its limits","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
 {2,L"reliability degraded by media or internal errors",L"reliability degraded by media or internal errors","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
 {3,L"media placed in read-only mode",L"media placed in read-only mode","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
 {4,L"volatile memory backup failed",L"volatile memory backup failed","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
 {5,L"persistent memory region read-only or unreliable",L"persistent memory region read-only or unreliable","https://nvmexpress.org/wp-content/uploads/NVM-Express-1_4c-2021.06.28-Ratified.pdf#page=121"},
};
inline constexpr HealthField nvmeHealth[]={
 {0,L"Critical warning",L"Flags for urgent conditions reported by the controller.","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
 {1,L"Temperature",L"Composite temperature reported by the controller.","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
 {3,L"Spare / threshold",L"Remaining spare capacity and the threshold set for it.","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
 {5,L"Wear",L"Controller estimate of rated endurance used.","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
 {128,L"Power-on hours",L"Hours powered on as counted by the controller.","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
 {144,L"Unsafe shutdowns",L"Times the controller lost power without a shutdown notification.","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
 {176,L"Error log entries",L"Lifetime count of entries logged by the controller.","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
 {160,L"Media errors",L"Data integrity errors the controller could not recover.","https://learn.microsoft.com/en-us/windows/win32/api/nvme/ns-nvme-nvme_health_info_log"},
};
inline constexpr HealthField ataHealth[]={
 {5,L"Reallocated",L" sectors have been remapped (attribute 5).","https://www.seagate.com/content/dam/seagate/migrated-assets/www-content/manuals/ironwolf-110-ssd/pdf/IronWolf_110_SSD_PM-100841919_B.pdf#page=27"},
 {9,L"Power-on hours",L"Time powered on as counted by the drive.","https://assets.micron.com/adobe/assets/urn%3Aaaid%3Aaem%3Ab6bd6cc5-b485-4f75-a88b-f2e061ef9a91/original/as/storage-executive-cli-user-guide.pdf#page=59"},
 {194,L"Temperature",L"Temperature reported by the drive.","https://assets.micron.com/adobe/assets/urn%3Aaaid%3Aaem%3Ab6bd6cc5-b485-4f75-a88b-f2e061ef9a91/original/as/storage-executive-cli-user-guide.pdf#page=59"},
 {197,L"Pending",L" sectors are waiting to be remapped (attribute 197).","https://assets.micron.com/adobe/assets/urn%3Aaaid%3Aaem%3Ab6bd6cc5-b485-4f75-a88b-f2e061ef9a91/original/as/storage-executive-cli-user-guide.pdf#page=59"},
 {198,L"Uncorrectable",L" sectors could not be read (attribute 198).","https://assets.micron.com/adobe/assets/urn%3Aaaid%3Aaem%3Ab6bd6cc5-b485-4f75-a88b-f2e061ef9a91/original/as/storage-executive-cli-user-guide.pdf#page=59"},
};
template<std::size_t N>
constexpr const HealthField& healthField(const HealthField (&fields)[N],unsigned code){
 for(const auto& f:fields)if(f.code==code)return f;
 return fields[0];
}

template<class Entries,class Key,class Complete>
bool validTable(const Entries& entries,Key key,Complete complete){
 for(std::size_t i=0;i<std::size(entries);++i){
  const auto& e=entries[i];
  if(!e.source||std::string_view(e.source).substr(0,8)!="https://"||!complete(e))return false;
  for(std::size_t j=0;j<i;++j)if(key(e)==key(entries[j]))return false;
 }
 return true;
}
inline bool valid(){
 const auto code=[](const auto& entry){return entry.code;};
 const auto meaning=[](const auto& entry){return entry.meaning&&*entry.meaning;};
 return validTable(events,[](const auto& e){return std::make_pair(e.provider,e.id);},
   [](const auto& e){return !e.provider.empty()&&*e.help.meaning&&*e.help.advice;})&&
  validTable(stops,code,[](const auto& e){return *e.name&&*e.plain&&e.steps[0]&&*e.steps[0];})&&
  validTable(drivers,[](const auto& e){return e.file;},meaning)&&
  validTable(families(),[](const auto& e){return std::wstring_view(e.name);},
   [](const auto& e){if(!*e.name||e.advice.empty())return false;for(const auto& advice:e.advice)if(advice.empty())return false;return true;})&&
  validTable(repairErrors,code,meaning)&&validTable(nvmeSelfTests,code,meaning)&&validTable(ataSelfTests,code,meaning)&&
  validTable(nvmeWarnings,code,meaning)&&validTable(nvmeHealth,code,meaning)&&validTable(ataHealth,code,meaning);
}
}
