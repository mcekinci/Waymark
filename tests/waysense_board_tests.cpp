#define NOMINMAX
#include "../src/waysense_board.hpp"
#include <cstdio>
#include <map>
using namespace board;
static int failures=0;
static void check(bool ok,const char* what){if(!ok){std::printf("FAIL: %s\n",what);++failures;}}

// A fake Super I/O chip on one slot. It answers like the real chip and counts every write outside the allowed set:
// key bytes on the register port, selecting the monitor function, leaving ITE configuration, the monitor index port
// and (Nuvoton) the bank register.
struct FakeChip {
 bool ite=false;int slot=0;WORD id=0;WORD base=0;bool locked=false;
 // Nuvoton: bank<<8|reg; ITE: reg
 std::map<int,int> regs;
 int selected=-1,keys=0;bool config=false;BYTE ldn=0,index=0,bank=0;int violations=0,exits=0;
 WORD port()const{return registerPort(slot);}
 Io io(){
  Io io;
  io.select=[this](int s){selected=s;config=false;keys=0;return true;};
  io.out=[this](WORD p,BYTE v){
   // Nobody on that slot.
   if(p==registerPort(selected)&&selected!=slot)return true;
   if(selected==slot&&p==port()){
    if(v!=0x87&&v!=0x01&&v!=0x55&&v!=0xAA)++violations;
    if(!ite){if(v==0x87&&++keys==2)config=true;else if(v==0xAA){if(config)++exits;config=false;keys=0;}else if(v!=0x87)keys=0;}
    else{static const BYTE key0[]{0x87,0x01,0x55,0x55},key1[]{0x87,0x01,0x55,0xAA};const BYTE* key=slot?key1:key0;
     keys=v==key[keys]?keys+1:(v==0x87?1:0);if(keys==4){config=true;keys=0;}}
    return true;}
   if(base&&p==base+5){index=v;return true;}
   if(base&&p==base+6){if(!ite&&index==0x4E)bank=v;else ++violations;return true;}
   ++violations;return true;};
  io.in=[this](WORD p,BYTE& v){
   v=0xFF;if(!base||p!=base+6)return false;
   if(locked)return true;
   const auto f=regs.find(ite?index:(bank<<8|index));if(f!=regs.end())v=BYTE(f->second);return true;};
  io.configIn=[this](BYTE reg,BYTE& v){
   v=0xFF;if(selected!=slot||!config)return true;
   if(reg==0x20)v=BYTE(id>>8);else if(reg==0x21)v=BYTE(id);
   else if((reg==0x60||reg==0x61)&&ldn==(ite?0x04:0x0B))v=reg==0x60?BYTE(base>>8):BYTE(base);
   return true;};
  io.configOut=[this](BYTE reg,BYTE v){
   if(reg==0x07&&(v==0x0B||v==0x04)){if(config)ldn=v;return true;}
   if(reg==0x02&&v==0x02){if(ite&&config){config=false;++exits;}return true;}
   ++violations;return true;};
  io.findBars=[this]{return config;};
  return io;
 }
};

int main(){
 // Decoders.
 check(nuvotonFan(42,6)>999.9&&nuvotonFan(42,6)<1000.1,"Nuvoton 13-bit count to RPM");
 check(nuvotonFan(0xFF,0x1F)==0&&nuvotonFan(0,0x10)==0,"Nuvoton: no fan or too fast to be real");
 check(iteFan(675)==1000&&iteFan(0xFFFF)==0&&iteFan(0x20)==0,"ITE 16-bit count to RPM");
 check(spdTemperature(182<<2)==45.5&&spdTemperature(0x1FF0)==-1.0,"SPD5118 quarter degrees, negative too");
 check(boardTemperature(40)&&!boardTemperature(0x7F)&&!boardTemperature(0x80)&&!boardTemperature(0),"board temperature range");
 check(nuvoton(0xD4,0x2B)&&nuvoton(0xD4,0x2B)->fans==7&&!nuvoton(0xD4,0x40)&&nuvotonOther(0xD4,0x40),"NCT6798D read, NCT6686D named");
 check(ite(0x8688)&&!ite(0x8665)&&iteOther(0x8665),"IT8688E read, IT8665E named");

 // Nuvoton NCT6798D on 0x2E: detected, vendor checked, read from bank 4, bank set back, no other writes.
 {FakeChip c;c.id=0xD42B;c.base=0x290;
  c.regs={{0x804F,0x5C},{0x004F,0xA3},{0x490,35},{0x491,42},{0x492,0x80},{0x4B0,42},{0x4B1,6},{0x4B2,0xFF},{0x4B3,0x1F}};
  auto io=c.io();std::wstring seen;const auto found=detect(io,0,seen);
  check(found&&found->base==0x290&&found->info.family==Family::Nuvoton&&!c.config&&c.exits==1,"Nuvoton found and configuration left");
  check(found&&nuvotonVendor(io,found->base)==MonitorResult::Ok,"Nuvoton vendor ID");
  Values v;check(found&&read(io,*found,v)==MonitorResult::Ok,"Nuvoton read");
  check(v.temperatures.size()==6&&v.temperatures[0]==35&&v.temperatures[1]==42&&v.temperatures[2]==-1,"Nuvoton temperatures; unconnected input dropped");
  check(v.fans.size()==7&&v.fans[0]>999&&v.fans[0]<1001&&v.fans[1]==0,"Nuvoton fans");
  check(c.bank==0,"bank set back to 0");
  Monitor monitor;
  monitor.start(L"",temps::Other,&io);
  std::vector<waysense::Reading> rows;
  monitor.read(rows);
  bool cpuSocket=false,fan=false,zeroFan=false;
  for(const auto& row:rows){
   check(row.group==L"Motherboard · Nuvoton NCT6798D","Monitor names the motherboard chip");
   if(row.name==L"CPU socket temperature"&&row.kind==waysense::Kind::Temperature&&row.value==42)cpuSocket=true;
   if(row.kind==waysense::Kind::Fan){
    if(row.name==L"Fan 1"&&row.value>999&&row.value<1001)fan=true;
    if(row.value<=0||row.name!=L"Fan 1")zeroFan=true;
   }
  }
  check(cpuSocket&&fan&&!zeroFan,"Monitor shows the CPU socket temperature and hides stopped fans");
  check(!monitor.missing().empty()&&monitor.missing().front().find(L"Motherboard voltages:")==0,
        "Monitor explains why voltages are omitted");
  monitor.close();
  rows.clear();
  monitor.read(rows);
  check(!monitor.running()&&rows.empty(),"Closed Monitor stops producing rows");
  check(c.violations==0,"Nuvoton: only allowed writes");}

 // Fail cleanup with the final fan register still selected.
 {FakeChip c;c.id=0xD42B;c.base=0x290;
  c.regs={{0x804F,0x5C},{0x004F,0xA3},{0x490,35}};
  auto io=c.io();const auto out=io.out;
  int failuresToInject=0,monitorWrites=0;
  bool failedSelection=false,unsafeWrite=false;
  io.out=[&](WORD port,BYTE value){
   if(port==c.base+5){
    ++monitorWrites;
    if(failuresToInject&&value==0x4E&&c.bank==4&&c.index==0xCD){
     --failuresToInject;failedSelection=true;return false;
    }
    failedSelection=false;
   }
   if(port==c.base+6&&failedSelection)unsafeWrite=true;
   return out(port,value);
  };
  Monitor monitor;monitor.start(L"",temps::Other,&io);
  failuresToInject=1;
  std::vector<waysense::Reading> rows;
  monitor.read(rows);
  check(failuresToInject==0&&!unsafeWrite&&c.violations==0,"cleanup failure never writes to a selected fan register");
  check(c.bank==0&&rows.empty(),"cleanup retry restores bank zero and discards the failed sample");
  monitor.read(rows);
  check(!rows.empty()&&c.bank==0,"polling resumes after bank recovery");

  failuresToInject=2;rows.clear();
  monitor.read(rows);
  check(failuresToInject==0&&!unsafeWrite&&rows.empty(),"two cleanup failures discard the sample without an unsafe write");
  const int writesAfterDrop=monitorWrites;
  monitor.read(rows);
  check(monitorWrites==writesAfterDrop&&rows.empty(),"a chip that cannot restore bank zero is dropped");
  bool noted=false;
  for(const auto& note:monitor.missing())if(note.find(L"could not restore bank 0")!=std::wstring::npos)noted=true;
  check(noted,"an unrestored bank is reported");}

 // A failed Nuvoton exit stops the slot even when the chip ID was unrecognized.
 {FakeChip c;c.id=0x1234;
  auto io=c.io();const auto out=io.out;
  int exits=0;bool nextProbe=false;
  io.out=[&](WORD port,BYTE value){
   if(port==c.port()&&value==0xAA){++exits;return false;}
   if(exits)nextProbe=true;
   return out(port,value);
  };
  std::wstring seen;
  check(!detect(io,0,seen)&&exits==2&&!nextProbe,"failed config exit is retried and blocks the ITE probe");}

 // A Nuvoton chip whose firmware locks the monitor: found, but the vendor check fails and nothing is unlocked.
 {FakeChip c;c.id=0xD42B;c.base=0x290;c.locked=true;auto io=c.io();std::wstring seen;const auto found=detect(io,0,seen);
  check(found&&nuvotonVendor(io,found->base)==MonitorResult::VendorMismatch&&c.violations==0,"locked Nuvoton: reported, not opened");}

 // ITE IT8688E on 0x2E.
 {FakeChip c;c.ite=true;c.id=0x8688;c.base=0xA40;
  c.regs={{0x58,0x90},{0x29,40},{0x2A,0x7F},{0x2B,30},{0x0C,0x10},{0x0D,0xA3},{0x18,0x02},{0x0E,0xFF},{0x19,0xFF},{0x80,0xA3},{0x81,0x02}};
  auto io=c.io();std::wstring seen;const auto found=detect(io,0,seen);
  check(found&&found->base==0xA40&&found->info.family==Family::Ite&&!c.config,"ITE found and configuration left");
  check(found&&iteVendor(io,found->base)==MonitorResult::Ok,"ITE vendor ID");
  Values v;check(found&&read(io,*found,v)==MonitorResult::Ok,"ITE read");
  check(v.temperatures.size()==3&&v.temperatures[0]==40&&v.temperatures[1]==-1&&v.temperatures[2]==30,"ITE temperatures");
  check(v.fans.size()==6&&v.fans[0]==1000&&v.fans[1]==0&&v.fans[3]==1000&&v.fans[4]==0,"ITE fans, fifth switched off");
  check(c.violations==0,"ITE: only allowed writes");}

 // ITE on the second slot uses the 0xAA key byte.
 {FakeChip c;c.ite=true;c.slot=1;c.id=0x8733;c.base=0xA60;auto io=c.io();std::wstring seen;
  check(detect(io,1,seen)&&c.violations==0,"IT8792E on 0x4E");}

 // Nothing there, and a chip WaySense names but does not read.
 {FakeChip c;c.slot=1;auto io=c.io();std::wstring seen;
  check(!detect(io,0,seen)&&seen.empty()&&c.violations==0,"empty slot: nothing found, nothing said");}
 {FakeChip c;c.id=0xD592;c.base=0x290;auto io=c.io();std::wstring seen;
  check(!detect(io,0,seen)&&seen.find(L"NCT6687D")!=std::wstring::npos&&c.violations==0,"MSI's NCT6687D named");}

 // DDR5: two hubs, one with its sensor switched off; nothing else on the bus answers. Reads only.
 {std::map<int,int> bytes{{0x5100,0x51},{0x5101,0x18},{0x5105,0x02},{0x511A,0x00},{0x5300,0x51},{0x5301,0x18},{0x5305,0x02},{0x531A,0x01}};
  Bus bus;
  bus.readByte=[&](BYTE a,BYTE c,BYTE& v){const auto f=bytes.find(a<<8|c);if(f==bytes.end())return false;v=BYTE(f->second);return true;};
  WORD raw=0x02D8;
  bus.readWord=[&](BYTE a,BYTE c,WORD& v){if(a!=0x51||c!=0x31)return false;v=raw;return true;};
  const auto found=hubs(bus);
  check(found.size()==1&&found[0]==0x51,"only the hub with its sensor on");
  double c=0;check(hubTemperature(bus,0x51,c)==HubResult::Ok&&c==45.5,"module temperature");
  raw=0x1D80;check(hubTemperature(bus,0x51,c)==HubResult::Ok&&c==-40,"module temperature accepts -40 C");
  raw=0x07D0;check(hubTemperature(bus,0x51,c)==HubResult::Ok&&c==125,"module temperature accepts 125 C");
  raw=0x07D4;check(hubTemperature(bus,0x51,c)==HubResult::OutOfRange,"out-of-range data is distinct from a bus failure");
  check(hubTemperature(bus,0x52,c)==HubResult::ReadFailed,"missing hub read fails");}

 if(failures)return 1;
 std::printf("waysense board tests passed\n");
 return 0;
}
