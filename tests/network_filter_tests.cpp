#include "../src/network_filter.hpp"
#include <iostream>
int main(){int failures=0;auto check=[&](bool v,const char*why){if(!v){++failures;std::cerr<<"FAIL "<<why<<'\n';}};
 for(auto n:{L"WAN Miniport (IKEv2)",L"WAN Miniport (Network Monitor)",L"Microsoft Kernel Debug Network Adapter",L"Bluetooth Device (Personal Area Network)",L"Microsoft Wi-Fi Direct Virtual Adapter #2",L"Hyper-V Virtual Switch Extension Adapter",L"Hyper-V Virtual Ethernet Adapter",L"vEthernet (Default Switch)",L"VMware Virtual Ethernet Adapter for VMnet8",L"VirtualBox Host-Only Ethernet Adapter",L"TAP-Windows Adapter V9",L"Wintun Userspace Tunnel",L"WireGuard Tunnel",L"Npcap Loopback Adapter"})check(network_filter::virtualAdapter(n),"software adapter is hidden");
 for(auto n:{L"Intel(R) Wi-Fi 6E AX211 160MHz",L"Realtek PCIe GbE Family Controller",L"Intel(R) Ethernet Connection (7) I219-LM",L"Intel(R) Ethernet Network Connection"})check(!network_filter::virtualAdapter(n),"a real network card is never hidden");
 check(std::wstring(network_filter::emptyListText(false,2)).find(L"Only virtual adapters")==0,"an empty list caused by hiding says so");
 check(std::wstring(network_filter::emptyListText(false,0)).find(L"No network")==0&&std::wstring(network_filter::emptyListText(true,3)).find(L"No devices with reported problems")==0,"other empty-list texts are unchanged");
 if(failures)return 1;std::cout<<"PASS network filter: 18 adapter names, 3 empty-list texts\n";return 0;}
