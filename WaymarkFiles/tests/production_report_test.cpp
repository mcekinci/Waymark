// Production report serial number: SMBIOS type 1, the motherboard (type 2) when that is filler, and the report line.
// WayFile is a Unicode program; the shared test build passes no UNICODE flag.
#define UNICODE
#define _UNICODE
#include "../src/production_report.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
static std::vector<BYTE> entry(BYTE type,std::initializer_list<const char*> strings){
 std::vector<BYTE> e{type,8,0,0,1,2,0,3};
 for(auto s:strings){e.insert(e.end(),s,s+strlen(s));e.push_back(0);}
 e.push_back(0);return e;}
static std::vector<BYTE> table(const char* system,const char* board){
 std::vector<BYTE> raw(8,0);
 for(const auto& part:{entry(1,{"Maker","Model",system}),entry(2,{"Board Co","B1",board}),std::vector<BYTE>{127,4,0,0,0,0}})raw.insert(raw.end(),part.begin(),part.end());
 *reinterpret_cast<DWORD*>(raw.data()+4)=DWORD(raw.size()-8);return raw;}
int main(){
 using namespace production;
 auto s=parseSmbios(table("PF3ABC12","MB-0042"));
 assert(s.systemSerial==L"PF3ABC12"&&s.boardSerial==L"MB-0042"&&serial(s)==L"PF3ABC12"&&"the PC's own serial wins");
 for(auto filler:{"To be filled by O.E.M.","Default string","System Serial Number","0000000000"}){
  s=parseSmbios(table(filler,"MB-0042"));
  assert(s.systemSerial.empty()&&serial(s)==L"MB-0042 (motherboard)"&&"filler falls back to the motherboard serial");}
 s=parseSmbios(table("Default string","Base Board Serial Number"));
 assert(serial(s).empty()&&"no serial when both are filler");
 Facts f;f.computer=L"Maker Model";f.serial=L"MB-0042 (motherboard)";
 assert(format(L"",f).find(L"Computer:      Maker Model\r\nSerial number: MB-0042 (motherboard)\r\nCPU:")!=std::wstring::npos&&"the line sits under Computer");
 f.serial.clear();
 assert(format(L"",f).find(L"Serial number")==std::wstring::npos&&"no line without a serial");
 {// Intel RST (CSMI) RAID 1: two SATA members, the second a spare; each becomes a drive, then one RAID line names them.
  std::vector<BYTE> c(36+2*136);c[12]=2;c[15]=2;
  for(int i=0;i<2;++i){BYTE* d=c.data()+36+i*136;const char* model=i?"SPARE SSD":"MAIN SSD";memcpy(d,model,strlen(model));d[105]=BYTE(i?2:0);d[108]=3;const unsigned blocks=1953525168u;memcpy(d+128,&blocks,4);}
  const auto raid=parseRaidConfig(c.data(),c.size());
  assert(raid.level==L"RAID 1"&&raid.members.size()==2&&raid.members[0].text==L"MAIN SSD, 1.0 TB, SATA"&&!raid.members[0].spare&&raid.members[1].spare&&"members, size, bus and spare");
  Facts r;int count=0;assert(addDrive(r,count,L"Intel Raid 1 Volume, 1.0 TB, RAID 1",raid)==L"RAID volume");
  assert(r.drives.size()==3&&r.drives[2].first==L"RAID:"&&r.drives[2].second==L"Intel Raid 1 Volume, 1.0 TB, RAID 1 - Drive 1 (spare: Drive 2)"&&"the RAID line names its drives");}
 assert(fileName(L"210/415 ")==L"210-415.txt"&&fileName(L"Order 12.TXT")==L"Order 12.txt"&&fileName(L" .txt").empty()&&"one .txt, typed or not");
 puts("PASS production report serial number: system serial, motherboard fallback, filler and the report line; RAID members and the RAID line; file names");
}
