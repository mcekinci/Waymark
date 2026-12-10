#pragma once
#include "controller.hpp"
namespace startup_ui {
inline Inventory syntheticInventory(){Inventory data;
 data.sources={{1,L"User Run32",L"user /32",State::Known,5,0},{2,L"Machine Run64",L"machine /64",State::Denied,5,5},{3,L"Empty folder",L"empty",State::Empty,1,0},{4,L"Add-ons",L"selected profile",State::Known,2,0}};
 Entry row;row.source=1;row.snapshot={startup_core::RegistryId{u"fixture",u"Run",u"same",startup_core::Hive::User,startup_core::View::Native32},startup_core::RegistryState{true,2,{65,0,0,0,66,0}},State::Known,{}};row.safety.assessment=State::Known;row.name=L"Same name";row.command=std::wstring(4000,L'x')+L" tail";row.detail=std::wstring(L"before\0after",12);data.entries.push_back(row);row.source=2;std::get<startup_core::RegistryId>(row.snapshot.id).view=startup_core::View::Native64;row.snapshot.state=State::Denied;data.entries.push_back(row);
 data.addons.push_back({0x100000001ull,4,L"Synthetic shell extension",L"Shell",L"C:\\fixture.dll",L"Unknown",L"Full addon detail",State::Known});
 data.recovery.push_back({0x200000001ull,9,1,L"Disable same",L"REG_EXPAND_SZ bytes",L"Absent",L"Fixture time",L"Full recovery detail",RecoveryState::Available});return data;
}

// A fuller synthetic list for the preview and the grouped-list tests: startup items across five groups, Windows items and an unreadable location.
inline Inventory previewInventory(){Inventory data=syntheticInventory();data.entries.clear();data.sources=supportedLocations().sources;data.addons.clear();
 for(auto& source:data.sources){source.state=State::Known;source.detail=L"Synthetic preview";}data.sources[7].state=State::Denied;data.sources[7].error=5; // Machine RunOnce / 64-bit
 const wchar_t* run=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
 const auto bytes=[](const std::wstring& text){startup_core::Bytes out;for(const auto c:text){out.push_back(static_cast<std::uint8_t>(c&255));out.push_back(static_cast<std::uint8_t>(c>>8));}out.push_back(0);out.push_back(0);return out;};
 const auto add=[&](std::uint64_t source,startup_core::Identity id,startup_core::RawState raw,const wchar_t* name,const wchar_t* command,const wchar_t* publisher){Entry row;row.source=source;row.snapshot={std::move(id),std::move(raw),State::Known,{}};row.safety.assessment=State::Known;row.name=name;row.command=command;row.company=publisher;row.detail=L"Synthetic preview item.";data.entries.push_back(std::move(row));};
 const auto registry=[&](std::uint64_t source,startup_core::Hive hive,const wchar_t* name,const wchar_t* command,const wchar_t* publisher,bool on){add(source,startup_core::RegistryId{u"preview",std::u16string(run,run+wcslen(run)),std::u16string(name,name+wcslen(name)),hive,startup_core::View::Native64},startup_core::RegistryState{on,1,bytes(command)},name,command,publisher);};
 registry(2,startup_core::Hive::User,L"OneDrive",L"\"C:\\Program Files\\Microsoft OneDrive\\OneDrive.exe\" /background",L"Microsoft Corporation",true);
 registry(2,startup_core::Hive::User,L"Spotify",L"\"C:\\Profiles\\Public\\Spotify\\Spotify.exe\" --autostart --minimized",L"Spotify AB",true);
 registry(2,startup_core::Hive::User,L"Steam",L"\"C:\\Program Files (x86)\\Steam\\steam.exe\" -silent",L"Valve Corporation",true);
 registry(2,startup_core::Hive::User,L"Discord",L"C:\\Profiles\\Public\\Discord\\Update.exe --processStart Discord.exe",L"Discord Inc.",false);
 registry(6,startup_core::Hive::Machine,L"SecurityHealth",L"%windir%\\system32\\SecurityHealthSystray.exe",L"Microsoft Corporation",true);
 registry(6,startup_core::Hive::Machine,L"RtkAudUService",L"\"C:\\Windows\\System32\\RtkAudUService64.exe\" -background",L"Realtek Semiconductor Corp.",true);
 registry(6,startup_core::Hive::Machine,L"AdobeAAMUpdater",L"\"C:\\Program Files (x86)\\Common Files\\Adobe\\OOBE\\PDApp\\UWA\\UpdaterStartupUtility.exe\"",L"Adobe Inc.",true);
 registry(6,startup_core::Hive::Machine,L"IntelGraphicsCommandCenter",L"\"C:\\Program Files\\Intel\\Graphics\\igcc.exe\" /tray",L"Intel Corporation",false);
 const auto folder=[&](std::uint64_t source,bool common,const wchar_t* name,const wchar_t* publisher){add(source,startup_core::FolderId{u"",u"C:\\Startup\\"+std::u16string(name,name+wcslen(name)),common,1,static_cast<std::uint64_t>(data.entries.size()+1),0},startup_core::FolderState{true,{1},{},true},name,L"",publisher);};
 folder(9,false,L"Dropbox.lnk",L"Dropbox, Inc.");folder(10,true,L"Backup tray.lnk",L"Contoso Backup Ltd.");
 const auto service=[&](const wchar_t* name,const wchar_t* image,const wchar_t* publisher,startup_core::Start start){add(12,startup_core::ServiceId{u"",std::u16string(name,name+wcslen(name))},startup_core::ServiceState{start,false,std::u16string(image,image+wcslen(image)),u"LocalSystem",{}},name,image,publisher);};
 service(L"Acme Update Service",L"\"C:\\Program Files\\Acme\\update.exe\"",L"Acme Software",startup_core::Start::Automatic);
 data.entries.back().safety.ordinaryService=data.entries.back().safety.verifiedNonMicrosoft=true;
 service(L"Unsigned Auto Service",L"%SystemRoot%\\System32\\fixture.exe",L"",startup_core::Start::Automatic);
 service(L"Windows Update Service",L"%SystemRoot%\\System32\\svchost.exe",L"Microsoft Corporation",startup_core::Start::Automatic);
 data.entries.back().microsoftSigned=true;
 std::get<startup_core::ServiceState>(data.entries.back().snapshot.raw).delayed=true;
 service(L"Windows Trigger Service",L"%SystemRoot%\\System32\\svchost.exe",L"Microsoft Corporation",startup_core::Start::Manual);
 data.entries.back().microsoftSigned=true;
 service(L"Remote Support Service",L"\"C:\\Program Files\\Contoso\\service.exe\"",L"Contoso Support Ltd.",startup_core::Start::Manual);
 const auto task=[&](const wchar_t* name,const wchar_t* command,const wchar_t* publisher,bool on){startup_core::TaskState state;state.enabled=on;state.xml=u"<Task/>";add(11,startup_core::TaskId{u"",u"\\Fixture\\"+std::u16string(name,name+wcslen(name))},state,name,command,publisher);};
 task(L"Acme Update Check",L"Action type 0: C:\\Program Files\\Acme\\check.exe --daily",L"Acme Software",true);task(L"Driver Health Check",L"Action type 0: C:\\Program Files\\Contoso\\drivers.exe /scan",L"Contoso Support Ltd.",false);
 task(L"Windows Logon Check",L"Action type 0: %SystemRoot%\\System32\\fixture.exe",L"Microsoft Corporation",false);
 data.entries.back().microsoftSigned=true;
 data.addons.push_back({0x100000001ull,13,L"Preview shell extension",L"Shell extension",L"C:\\Windows\\System32\\preview.dll",L"Microsoft Corporation",L"Synthetic add-on",State::Known});
 data.addons.push_back({0x100000002ull,13,L"Preview browser extension",L"Browser extension",L"Profile 1",L"Contoso Ltd.",L"Synthetic add-on",State::Known});
 return data;}
}
