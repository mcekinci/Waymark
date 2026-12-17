#pragma once
// WaySense: the motherboard's sensor chip (Super I/O) and DDR5 module temperatures, through PawnIO's signed LpcIO and
// SMBus modules. Reads only, apart from what every monitoring tool writes: the chip's documented enter/exit key bytes,
// choosing its hardware-monitor function, its index register and (Nuvoton) its register bank. Nothing is unlocked or
// reconfigured: a board that locks its chip is reported, not opened. Nothing is ever written to the memory bus.
// Register facts: LibreHardwareMonitor (Nct677X, IT87XX) and Linux (nct6775, it87, spd5118).
#include <windows.h>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "wdiag_temps.hpp"
#include "waysense_core.hpp"
namespace board {

enum class Family {Nuvoton,Ite};
struct ChipInfo {const wchar_t* name;Family family;int temps,fans;bool altSixth=false;};

// Nuvoton chips that use the bank-4 monitor registers (0x490 temperatures, 0x4B0 fan counts).
inline const ChipInfo* nuvoton(BYTE id,BYTE revision){
 static const ChipInfo nct6779{L"Nuvoton NCT6779D",Family::Nuvoton,6,5},nct6791{L"Nuvoton NCT6791D",Family::Nuvoton,6,6},
  nct6792{L"Nuvoton NCT6792D",Family::Nuvoton,6,6},nct6793{L"Nuvoton NCT6793D",Family::Nuvoton,6,6},nct6795{L"Nuvoton NCT6795D",Family::Nuvoton,6,6},
  nct6796{L"Nuvoton NCT6796D",Family::Nuvoton,6,6},nct6796r{L"Nuvoton NCT6796D-R",Family::Nuvoton,6,7},nct6797{L"Nuvoton NCT6797D",Family::Nuvoton,6,7},
  nct6798{L"Nuvoton NCT6798D",Family::Nuvoton,6,7},nct6799{L"Nuvoton NCT6799D",Family::Nuvoton,6,7};
 switch(id){
  case 0xC5:return (revision&0xF0)==0x60?&nct6779:nullptr;
  case 0xC8:return revision==0x03?&nct6791:nullptr;
  case 0xC9:return revision==0x11||revision==0x13?&nct6792:nullptr;
  case 0xD1:return revision==0x21?&nct6793:nullptr;
  case 0xD3:return revision==0x52?&nct6795:nullptr;
  case 0xD4:return revision==0x23?&nct6796:revision==0x2A?&nct6796r:revision==0x51?&nct6797:revision==0x2B?&nct6798:nullptr;
  case 0xD8:return revision==0x02?&nct6799:nullptr;
  default:return nullptr;}
}
// Nuvoton chips seen on boards that WaySense does not read (another register interface).
inline const wchar_t* nuvotonOther(BYTE id,BYTE revision){
 if(id==0xC7&&revision==0x32)return L"Nuvoton NCT6683D";
 if(id==0xD4&&(revision==0x40||revision==0x41))return L"Nuvoton NCT6686D";
 if(id==0xD5&&revision==0x92)return L"Nuvoton NCT6687D";
 if(id==0xD8&&revision==0x06)return L"Nuvoton NCT6701D";
 return nullptr;
}
inline const ChipInfo* ite(WORD id){
 struct Row {WORD id;ChipInfo info;};
 static const Row rows[]{
  {0x8613,{L"ITE IT8613E",Family::Ite,3,5}},{0x8620,{L"ITE IT8620E",Family::Ite,3,6}},{0x8625,{L"ITE IT8625E",Family::Ite,3,6,true}},
  {0x8628,{L"ITE IT8628E",Family::Ite,3,6}},{0x8631,{L"ITE IT8631E",Family::Ite,2,2}},{0x8638,{L"ITE IT8638E",Family::Ite,2,2}},
  {0x8686,{L"ITE IT8686E",Family::Ite,3,6}},{0x8688,{L"ITE IT8688E",Family::Ite,3,6}},
  {0x8696,{L"ITE IT8696E",Family::Ite,3,6}},{0x8716,{L"ITE IT8716F",Family::Ite,3,5}},{0x8718,{L"ITE IT8718F",Family::Ite,3,5}},
  {0x8720,{L"ITE IT8720F",Family::Ite,3,5}},{0x8721,{L"ITE IT8721F",Family::Ite,3,5}},{0x8726,{L"ITE IT8726F",Family::Ite,3,5}},
  {0x8728,{L"ITE IT8728F",Family::Ite,3,5}},{0x8771,{L"ITE IT8771E",Family::Ite,3,3}},{0x8772,{L"ITE IT8772E",Family::Ite,3,3}},
  {0x8790,{L"ITE IT8790E",Family::Ite,3,5}},{0x8733,{L"ITE IT8792E",Family::Ite,3,3}},{0x8695,{L"ITE IT87952E",Family::Ite,3,3}}};
 for(const auto& r:rows)if(r.id==id)return &r.info;
 return nullptr;
}
// ITE chips whose monitor register interface WaySense does not support.
inline const wchar_t* iteOther(WORD id){
 if(id==0x8689)return L"ITE IT8689E (monitor access can conflict with its SMBus interface)";
 switch(id){case 0x8665:return L"ITE IT8665E";case 0x8655:return L"ITE IT8655E";case 0x8705:return L"ITE IT8705F";case 0x8712:return L"ITE IT8712F";default:return nullptr;}
}

// Decoders.
inline double nuvotonFan(BYTE high,BYTE low){const int count=(high<<5)|(low&0x1F);return count>=0x15&&count<0x1FFF?1.35e6/count:0;}
inline double iteFan(WORD count){return count>0x3F&&count<0xFFFF?1.35e6/(count*2.0):0;}
inline bool boardTemperature(BYTE raw){const int c=static_cast<signed char>(raw);return c>0&&c<127;}
// SPD5118 MR49:MR50: an 11-bit two's complement value in bits 12:2, in quarter degrees.
inline double spdTemperature(WORD raw){int t=(raw>>2)&0x7FF;if(t&0x400)t-=0x800;return t*0.25;}
inline bool runtimeBase(WORD base){return base>=0x100&&base<0xFFF0&&(base&7)==0;}

// The calls one Super I/O slot offers. Real: PawnIO LpcIO. Tests: a fake chip.
struct Io {
 // Slot 0 = 0x2E/0x2F, slot 1 = 0x4E/0x4F.
 std::function<bool(int)> select;
 // The register port, or the chip's monitor ports once found.
 std::function<bool(WORD,BYTE)> out;
 std::function<bool(WORD,BYTE&)> in;
 std::function<bool(BYTE,BYTE&)> configIn;
 std::function<bool(BYTE,BYTE)> configOut;
 // Lets LpcIO reach the monitor ports in configuration mode.
 std::function<bool()> findBars;
};
struct Found {ChipInfo info;int slot=0;WORD base=0;};
inline constexpr WORD registerPort(int slot){return slot?0x4E:0x2E;}
inline bool configWord(Io& io,BYTE reg,WORD& value){BYTE high=0,low=0;if(!io.configIn(reg,high)||!io.configIn(BYTE(reg+1),low))return false;value=WORD(high<<8|low);return true;}
// The monitor function's base address, read twice (a changing value means it is not a real address).
inline WORD monitorBase(Io& io,BYTE function){
 WORD first=0,second=0;
 if(!io.findBars()||!io.configOut(0x07,function)||!configWord(io,0x60,first))return 0;
 Sleep(1);
 if(!configWord(io,0x60,second)||first!=second)return 0;
 return first;
}
// Looks for a readable chip on one slot. seen names a chip that answered but is not read, and why.
inline std::optional<Found> detect(Io& io,int slot,std::wstring& seen){
 const WORD port=registerPort(slot);
 if(!io.select(slot))return std::nullopt;
 // Nuvoton (and Winbond/Fintek) key: 0x87 twice; leave with 0xAA.
 BYTE id=0,revision=0;
 const ChipInfo* chip=nullptr;
 WORD base=0;
 if(io.out(port,0x87)&&io.out(port,0x87)&&io.configIn(0x20,id)&&io.configIn(0x21,revision)){
  chip=nuvoton(id,revision);
  if(chip)base=monitorBase(io,0x0B);
  else if(const auto* other=nuvotonOther(id,revision))seen=std::wstring(other)+L" is not supported yet";
 }
 if(!io.out(port,0xAA)&&!io.out(port,0xAA)){
  seen=L"WaySense could not exit Nuvoton configuration mode";return std::nullopt;
 }
 if(chip){
  if((base&7)==5)base&=0xFFF8;
  if(runtimeBase(base))return Found{*chip,slot,base};
  seen=std::wstring(chip->name)+L": its monitor address did not read back";return std::nullopt;
 }

 // ITE key: 0x87 0x01 0x55 0x55 (0x2E) or ... 0xAA (0x4E); leave by writing 2 to register 2. An IT8792E on 0x4E that
 // already answers is left as it is (entering it again makes it report the wrong ID).
 WORD chipId=0;
 const bool already=slot==1&&configWord(io,0x20,chipId)&&ite(chipId);
 const bool identified=already||(io.out(port,0x87)&&io.out(port,0x01)&&io.out(port,0x55)
  &&io.out(port,slot?0xAA:0x55)&&configWord(io,0x20,chipId));
 if(identified){
  chip=ite(chipId);
  if(chip)base=monitorBase(io,0x04);
  else if(const auto* other=iteOther(chipId))seen=std::wstring(other)+L" is not supported yet";
 }
 if(!io.configOut(0x02,0x02)&&!io.configOut(0x02,0x02)){
  seen=L"WaySense could not exit ITE configuration mode";return std::nullopt;
 }
 if(chip){
  if(runtimeBase(base)&&!(base&0xF000))return Found{*chip,slot,base};
  seen=std::wstring(chip->name)+L": its monitor address did not read back";
 }
 return std::nullopt;
}

enum class MonitorResult {Ok,ReadFailed,VendorMismatch,BankNotRestored};
enum class BankReset {Ok,Recovered,Failed};

inline bool selectNuvotonBank(Io& io,WORD base,BYTE bank){
 return io.out(base+5,0x4E)&&io.out(base+6,bank);
}
inline BankReset restoreNuvotonBank(Io& io,WORD base){
 if(selectNuvotonBank(io,base,0))return BankReset::Ok;
 return selectNuvotonBank(io,base,0)?BankReset::Recovered:BankReset::Failed;
}
inline MonitorResult nuvotonVendor(Io& io,WORD base){
 BYTE high=0,low=0;
 const bool ok=selectNuvotonBank(io,base,0x80)&&io.out(base+5,0x4F)&&io.in(base+6,high)
  &&selectNuvotonBank(io,base,0)&&io.out(base+5,0x4F)&&io.in(base+6,low);
 if(restoreNuvotonBank(io,base)==BankReset::Failed)return MonitorResult::BankNotRestored;
 if(!ok)return MonitorResult::ReadFailed;
 return (high<<8|low)==0x5CA3?MonitorResult::Ok:MonitorResult::VendorMismatch;
}
inline MonitorResult iteVendor(Io& io,WORD base){
 BYTE v=0;
 if(!io.out(base+5,0x58)||!io.in(base+6,v))return MonitorResult::ReadFailed;
 return v==0x90||v==0x7F?MonitorResult::Ok:MonitorResult::VendorMismatch;
}

// Nuvoton bank 4 holds every sensor register read here.
struct Values {std::vector<int> temperatures;std::vector<double> fans;};
inline MonitorResult read(Io& io,const Found& chip,Values& values){
 values={};const WORD index=chip.base+5,data=chip.base+6;
 const auto get=[&](BYTE reg,BYTE& v){return io.out(index,reg)&&io.in(data,v);};
 BYTE v=0;
 if(chip.info.family==Family::Nuvoton){
  bool ok=selectNuvotonBank(io,chip.base,4);
  for(int i=0;ok&&i<chip.info.temps;++i){ok=get(BYTE(0x90+i),v);values.temperatures.push_back(ok&&boardTemperature(v)?static_cast<signed char>(v):-1);}
  static const BYTE fanCount[]{0xB0,0xB2,0xB4,0xB6,0xB8,0xBA,0xCC};
  for(int i=0;ok&&i<chip.info.fans;++i){BYTE high=0,low=0;ok=get(fanCount[i],high)&&get(BYTE(fanCount[i]+1),low);values.fans.push_back(ok?nuvotonFan(high,low):0);}
  const auto reset=restoreNuvotonBank(io,chip.base);
  if(reset==BankReset::Failed)return MonitorResult::BankNotRestored;
  return ok&&reset==BankReset::Ok?MonitorResult::Ok:MonitorResult::ReadFailed;
 }
 for(int i=0;i<chip.info.temps;++i){if(!get(BYTE(0x29+i),v))return MonitorResult::ReadFailed;values.temperatures.push_back(boardTemperature(v)?static_cast<signed char>(v):-1);}
 BYTE modes=0;if(!get(0x0C,modes))return MonitorResult::ReadFailed;
 static const BYTE low[]{0x0D,0x0E,0x0F,0x80,0x82,0x4C},high[]{0x18,0x19,0x1A,0x81,0x83,0x4D};
 for(int i=0;i<chip.info.fans;++i){
  const bool on=i<3||(i==3&&(modes&0x10))||(i==4&&(modes&0x20))||(i==5&&(modes&0x04));
  if(!on){values.fans.push_back(0);continue;}
  BYTE l=0,h=0;const bool alt=i==5&&chip.info.altSixth;
  if(!get(alt?0x93:low[i],l)||!get(alt?0x94:high[i],h))return MonitorResult::ReadFailed;
  values.fans.push_back(iteFan(WORD(h<<8|l)));
 }
 return MonitorResult::Ok;
}

// The memory bus: byte and word reads only. Real: PawnIO SmbusI801 / SmbusPIIX4. Tests: a fake module hub.
struct Bus {std::function<bool(BYTE,BYTE,BYTE&)> readByte;std::function<bool(BYTE,BYTE,WORD&)> readWord;};
// SPD5118 hubs (DDR5) with a temperature sensor that is switched on, at SPD addresses 0x50-0x57.
inline bool probeHub(Bus& bus,BYTE address,std::vector<BYTE>& found){
 bool failed=false;
  const auto read=[&](BYTE reg,BYTE& value){
   SetLastError(ERROR_SUCCESS);
   if(bus.readByte(address,reg,value))return true;
   const DWORD error=GetLastError();
   failed=error!=ERROR_SUCCESS&&error!=ERROR_DEV_NOT_EXIST;
   return false;
  };
  BYTE type0=0,type1=0,capability=0,config=0;
  if(read(0x00,type0)&&type0==0x51&&read(0x01,type1)&&type1==0x18
     &&read(0x05,capability)&&(capability&0x02)&&read(0x1A,config)&&!(config&0x01))found.push_back(address);
 return !failed;
}
inline bool scanHubs(Bus& bus,BYTE& address,std::vector<BYTE>& found,std::vector<BYTE>* pending=nullptr){
 while(address<=0x57){
  const BYTE current=address++;
  if(!probeHub(bus,current,found)){
   if(pending)pending->push_back(current);
   return false;
  }
 }
 return true;
}
inline std::vector<BYTE> hubs(Bus& bus){
 std::vector<BYTE> found;
 BYTE address=0x50;
 scanHubs(bus,address,found);
 return found;
}
enum class HubResult {Ok,ReadFailed,OutOfRange};
inline HubResult hubTemperature(Bus& bus,BYTE address,double& celsius){
 WORD raw=0;if(!bus.readWord(address,0x31,raw))return HubResult::ReadFailed;
 celsius=spdTemperature(raw);return celsius>=-40&&celsius<=125?HubResult::Ok:HubResult::OutOfRange;
}

// A shared mutex other monitoring tools also take before using the ISA bus or SMBus.
class Shared {
 HANDLE handle=nullptr;
public:
 explicit Shared(const wchar_t* name){handle=CreateMutexW(nullptr,FALSE,name);if(!handle)handle=OpenMutexW(SYNCHRONIZE,FALSE,name);}
 ~Shared(){if(handle)CloseHandle(handle);}
 Shared(const Shared&)=delete;Shared& operator=(const Shared&)=delete;
 DWORD take(DWORD ms){return handle?WaitForSingleObject(handle,ms):WAIT_FAILED;}
 void give(){ReleaseMutex(handle);}
};
struct Held {
 Shared& s;DWORD result;bool ok;
 explicit Held(Shared& m,DWORD ms):s(m),result(m.take(ms)),ok(result==WAIT_OBJECT_0||result==WAIT_ABANDONED){}
 ~Held(){if(ok)s.give();}
 Held(const Held&)=delete;Held& operator=(const Held&)=delete;
};

inline Io lpcIo(pawnio::Device& d){
 Io io;
 io.select=[&d](int slot){ULONG64 in=ULONG64(slot);return d.run("ioctl_select_slot",&in,1,nullptr,0);};
 io.out=[&d](WORD port,BYTE value){const ULONG64 in[2]{port,value};return d.run("ioctl_pio_outb",in,2,nullptr,0);};
 io.in=[&d](WORD port,BYTE& value){ULONG64 in=port,out=0;if(!d.run("ioctl_pio_inb",&in,1,&out,1))return false;value=BYTE(out);return true;};
 io.configIn=[&d](BYTE reg,BYTE& value){ULONG64 in=reg,out=0;if(!d.run("ioctl_superio_inb",&in,1,&out,1))return false;value=BYTE(out);return true;};
 io.configOut=[&d](BYTE reg,BYTE value){const ULONG64 in[2]{reg,value};return d.run("ioctl_superio_outb",in,2,nullptr,0);};
 io.findBars=[&d]{return d.run("ioctl_find_bars",nullptr,0,nullptr,0);};
 return io;
}
inline Bus smbus(pawnio::Device& d){
 // ioctl_smbus_xfer: address, read (1), command, protocol (2 byte data, 3 word data).
 const auto xfer=[&d](BYTE address,BYTE command,ULONG64 protocol,ULONG64& out){const ULONG64 in[4]{address,1,command,protocol};return d.run("ioctl_smbus_xfer",in,4,&out,1);};
 Bus bus;
 // PawnIO reports an unoccupied address as ERROR_DEV_NOT_EXIST. A short reply can fail without a Win32 error.
 bus.readByte=[xfer](BYTE a,BYTE c,BYTE& v){
  ULONG64 out=0;
  if(!xfer(a,c,2,out)){if(GetLastError()==ERROR_SUCCESS)SetLastError(ERROR_GEN_FAILURE);return false;}
  v=BYTE(out);return true;
 };
 bus.readWord=[xfer](BYTE a,BYTE c,WORD& v){ULONG64 out=0;if(!xfer(a,c,3,out))return false;v=WORD(out);return true;};
 return bus;
}

inline const waysense::Limit BoardTemperature{70.0,85.0},MemoryTemperature{75.0,85.0};
inline const wchar_t* nuvotonTemperature(int i){
 static const wchar_t* names[]{L"Motherboard temperature",L"CPU socket temperature",L"Auxiliary 1 temperature",L"Auxiliary 2 temperature",L"Auxiliary 3 temperature",L"Auxiliary 4 temperature"};
 return names[i];
}

// What WaySense keeps between ticks. Started on the sampling thread after the processor module, with PawnIO's gate held.
class Monitor {
 struct Chip {pawnio::Device device;Io io;Found found;std::wstring group;Chip():io(lpcIo(device)),found{}{}};
 std::vector<std::unique_ptr<Chip>> chips;
 pawnio::Device smbDevice;Bus bus;std::vector<BYTE> modules,pendingHubs;
 std::optional<Shared> isa,smb;
 std::vector<std::wstring> notes;bool started=false;
 std::wstring moduleFolder;
 ULONGLONG isaRetry=0,smbRetry=0,smbBackoff=0;
 size_t nextModule=0;
 BYTE nextHub=0x50;
 static constexpr ULONGLONG DiscoveryDelay=30000;

 void discoverBoard(DWORD wait,const Io* fixtureIo=nullptr){
  Held hold(*isa,wait);
  isaRetry=0;
  if(hold.result==WAIT_TIMEOUT){isaRetry=GetTickCount64()+DiscoveryDelay;return;}
  if(!hold.ok){notes.push_back(L"Fans and motherboard temperatures: WaySense could not acquire the board bus mutex");return;}

  const auto firstNote=notes.size();
  for(int slot=0;slot<2;++slot){
   auto chip=std::make_unique<Chip>();
   if(fixtureIo)chip->io=*fixtureIo;
   else if(!chip->device.open()||!chip->device.load(moduleFolder+L"LpcIO.bin")){
    notes.push_back(L"Fans and motherboard temperatures: PawnIO could not load its board-chip module");break;
   }
   std::wstring why;const auto found=detect(chip->io,slot,why);
   if(!why.empty())notes.push_back(L"Fans and motherboard temperatures: "+why);
   if(!found)continue;
   if(std::any_of(chips.begin(),chips.end(),[&](const auto& other){return other->found.base==found->base;}))continue;
   const auto vendor=found->info.family==Family::Nuvoton?nuvotonVendor(chip->io,found->base):iteVendor(chip->io,found->base);
   if(vendor==MonitorResult::BankNotRestored){
    notes.push_back(std::wstring(found->info.name)+L": WaySense could not restore bank 0 and skipped this chip");continue;
   }
   if(vendor!=MonitorResult::Ok){
    const wchar_t* reason=vendor==MonitorResult::VendorMismatch
     ?L": its vendor ID did not match (the board firmware may lock its sensors)"
     :L": WaySense could not read the monitor registers";
    notes.push_back(std::wstring(found->info.name)+reason);continue;
   }
   chip->found=*found;chip->group=L"Motherboard · "+std::wstring(found->info.name);
   chips.push_back(std::move(chip));
  }
  for(auto& chip:chips){
   const auto sameModel=[&](const auto& other){return wcscmp(chip->found.info.name,other->found.info.name)==0;};
   if(std::count_if(chips.begin(),chips.end(),sameModel)>1){
    wchar_t address[7]{};
    swprintf_s(address,L"0x%04X",unsigned(chip->found.base));
    chip->group=std::wstring(address)+L" · Motherboard · "+chip->found.info.name;
   }
  }
  if(chips.empty()&&notes.size()==firstNote)
   notes.push_back(L"Fans and motherboard temperatures: no supported motherboard sensor chip answered (laptops keep them in their embedded controller)");
  if(!chips.empty())notes.push_back(L"Motherboard voltages: not shown (each board scales them differently)");
 }

 void discoverMemory(DWORD wait,ULONGLONG now){
  Held hold(*smb,wait);
  smbRetry=0;
  if(hold.result==WAIT_TIMEOUT){smbRetry=now+DiscoveryDelay;return;}
  if(!hold.ok){
   notes.push_back(L"Memory temperature: WaySense could not acquire the memory bus mutex");
   smbDevice.close();bus={};modules.clear();return;
  }
  if(nextHub<=0x57){
   if(!scanHubs(bus,nextHub,modules,&pendingHubs)){
    smbRetry=smbBackoff=now+MemoryBackoff;
    return;
   }
  }else if(!pendingHubs.empty()){
   const BYTE address=pendingHubs.front();
   pendingHubs.erase(pendingHubs.begin());
   if(!probeHub(bus,address,modules))pendingHubs.push_back(address);
  }
  if(!pendingHubs.empty())smbRetry=now+MemoryBackoff;
  else if(modules.empty())notes.push_back(L"Memory temperature: no readable DDR5 temperature sensor was found");
 }

public:
 static constexpr ULONGLONG MemoryBackoff=5000;
 Monitor()=default;Monitor(const Monitor&)=delete;Monitor& operator=(const Monitor&)=delete;
 bool running()const{return started;}
 void close(){
  chips.clear();
  smbDevice.close();
  modules.clear();pendingHubs.clear();bus={};nextModule=0;nextHub=0x50;
  isa.reset();smb.reset();
  isaRetry=smbRetry=smbBackoff=0;moduleFolder.clear();
  started=false;notes.clear();
 }
 void start(const std::wstring& folder,temps::Vendor vendor,const Io* fixtureIo=nullptr,const Bus* fixtureBus=nullptr){
  if(started)return;
  started=true;moduleFolder=folder;
  // Fixtures use a private mutex so they never contend with a real monitoring tool.
  if(!fixtureBus||fixtureIo){
   isa.emplace(fixtureIo?nullptr:L"Global\\Access_ISABUS.HTP.Method");
   discoverBoard(500,fixtureIo);
  }
  if(fixtureBus){
   bus=*fixtureBus;
   smb.emplace(nullptr);
   discoverMemory(500,GetTickCount64());return;
  }
  if(vendor==temps::Other){notes.push_back(L"Memory temperature: this processor's memory bus is not supported");return;}
  if(!smbDevice.open()||!smbDevice.load(folder+(vendor==temps::Intel?L"SmbusI801.bin":L"SmbusPIIX4.bin"))){
   smbDevice.close();
   notes.push_back(L"Memory temperature: PawnIO found no memory bus it supports on this chipset");return;
  }
  bus=smbus(smbDevice);
  smb.emplace(L"Global\\Access_SMBUS.HTP.Method");
  discoverMemory(500,GetTickCount64());
 }
 void read(std::vector<waysense::Reading>& out,ULONGLONG now=GetTickCount64()){
  if(isaRetry&&now>=isaRetry)discoverBoard(50);
  if(smbRetry&&now>=smbRetry)discoverMemory(50,now);
  const auto push=[&](const std::wstring& group,const std::wstring& name,waysense::Kind kind,double value,waysense::Limit limit={}){
   waysense::Reading r;r.group=group;r.name=name;r.kind=kind;r.value=value;r.limit=limit;out.push_back(std::move(r));};
  if(!chips.empty()){Held hold(*isa,50);
   if(hold.ok)for(auto it=chips.begin();it!=chips.end();){
    auto& chip=**it;
    Values v;const auto result=board::read(chip.io,chip.found,v);
    if(result==MonitorResult::BankNotRestored){
     notes.push_back(chip.group+L": WaySense could not restore bank 0 and stopped polling this chip");
     it=chips.erase(it);continue;
    }
    ++it;
    if(result!=MonitorResult::Ok)continue;
    for(size_t i=0;i<v.temperatures.size();++i)if(v.temperatures[i]>0)
     push(chip.group,chip.found.info.family==Family::Nuvoton?nuvotonTemperature(int(i)):L"Temperature "+std::to_wstring(i+1),waysense::Kind::Temperature,v.temperatures[i],BoardTemperature);
    for(size_t i=0;i<v.fans.size();++i)if(v.fans[i]>0)push(chip.group,L"Fan "+std::to_wstring(i+1),waysense::Kind::Fan,v.fans[i]);}}
  if(!modules.empty()&&now>=smbBackoff){
   Held hold(*smb,50);
   if(hold.ok)for(size_t count=0;count<modules.size();++count){
    const BYTE address=modules[nextModule];
    nextModule=(nextModule+1)%modules.size();
    double c=0;
    const auto result=hubTemperature(bus,address,c);
    if(result==HubResult::ReadFailed){smbBackoff=now+MemoryBackoff;break;}
    if(result!=HubResult::Ok)continue;
    push(L"Memory · DDR5",L"Module "+std::to_wstring(address-0x4F)+L" temperature",waysense::Kind::Temperature,c,MemoryTemperature);
   }
  }
 }
 std::vector<std::wstring> missing()const{
  auto result=notes;
  if(isaRetry)result.push_back(L"Fans and motherboard temperatures: the board bus is busy. WaySense will retry discovery");
  if(smbRetry)result.push_back(L"Memory temperature: the memory bus is busy. WaySense will retry discovery");
  return result;
 }
};
}
