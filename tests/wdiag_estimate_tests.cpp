#include "../src/wdiag_estimate.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
using P=face::ProfileId;
int main(){wdiag::Facts little,big;little.ramGb=4;little.disks={{128000000000ull,wdiag::DiskProtocol::Ata}};little.cores=2;big.ramGb=64;big.cores=16;big.disks={{4000000000000ull,wdiag::DiskProtocol::Ata},{256000000000ull,wdiag::DiskProtocol::Ata}};
 for(P id:{P::CpuQuick,P::CpuThorough,P::RamQuick,P::RamThorough,P::HddQuick,P::HddThorough,P::BatteryCheck}){const double a=wdiag::seconds(id,little),b=wdiag::seconds(id,big);assert(a>0&&b>=a&&b<1e7);} // monotonic in size, finite
 assert(wdiag::seconds(P::CpuQuick,little)<wdiag::seconds(P::CpuThorough,little)&&wdiag::seconds(P::RamQuick,little)<wdiag::seconds(P::RamThorough,little)&&wdiag::seconds(P::HddQuick,little)<wdiag::seconds(P::HddThorough,little)); // quick before thorough
 wdiag::Facts slow=little;slow.diskMbPerSec=0;assert(wdiag::seconds(P::HddThorough,slow)<1e8); // unknown speed still finite
 assert(wdiag::text(30)==L"under a minute"&&wdiag::text(240)==L"about 4 min"&&wdiag::text(4800)==L"about 1 h 20 min"&&wdiag::text(3600)==L"about 1 h");
 assert(wdiag::planSeconds(P::HddThorough,little,false)==0&&wdiag::planSeconds(P::HddQuick,little,false)==0&&wdiag::planSeconds(P::HddQuick,little,true)==wdiag::seconds(P::HddQuick,little)&&wdiag::planSeconds(P::CpuQuick,little,false)==wdiag::seconds(P::CpuQuick,little)); // not elevated: disk batches are skipped
 auto one=big;one.disks.resize(1);
 assert(wdiag::seconds(P::HddQuick,big)==wdiag::seconds(P::HddQuick,one));
 assert(wdiag::seconds(P::HddThorough,big)==wdiag::seconds(P::HddThorough,one));
 assert(wdiag::seconds(P::HddThorough,one)>wdiag::seconds(P::HddThorough,little));
 auto faster=big;for(auto& disk:faster.disks)disk.ssd=true;
 assert(wdiag::seconds(P::HddThorough,faster)<wdiag::seconds(P::HddThorough,big));
 auto mixed=big;mixed.disks.push_back({512000000000ull,wdiag::DiskProtocol::Nvme});
 assert(std::abs(wdiag::seconds(P::HddQuick,mixed)-wdiag::seconds(P::HddQuick,big)-120)<0.001);
 const auto f=wdiag::readFacts(mixed.disks);assert(f.cores>=1&&f.ramGb>0&&f.disks.size()==3);
 std::cout<<"PASS WDIAG estimates: physical disks, parallel stages, capacity, ordering and wording\n";return 0;}
