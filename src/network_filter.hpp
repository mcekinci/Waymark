#pragma once
#include <string>
namespace network_filter {
// Software adapters Windows always lists (VPN miniports, kernel debugging, Bluetooth PAN, Wi-Fi Direct, tunnels).
inline bool virtualAdapter(const std::wstring&n){for(auto k:{L"WAN Miniport",L"Kernel Debug",L"Personal Area Network",L"Wi-Fi Direct Virtual",L"Teredo",L"6to4",L"IP-HTTPS",L"Hyper-V Virtual",L"vEthernet",L"VMware Virtual",L"VirtualBox",L"TAP-Windows",L"Wintun",L"WireGuard",L"Loopback"})if(n.find(k)!=std::wstring::npos)return true;return false;}
inline const wchar_t*emptyListText(bool onlyProblems,unsigned hidden){return onlyProblems?L"No devices with reported problems. Clear the filter to view adapters.":hidden?L"Only virtual adapters were found. Tick Show virtual adapters to list them.":L"No network or problem devices were returned by Windows.";}
}
