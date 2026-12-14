#include "../src/wdiag_estimate.hpp"
HANDLE fixtureInventoryGate=nullptr;
std::vector<wdiag::DiskFacts> wdiag::readDisks(){
 if(!fixtureInventoryGate)return {};
 WaitForSingleObject(fixtureInventoryGate,5000);
 return {{4000000000000ull,DiskProtocol::Ata,false}};
}
namespace face {
RunState fixtureBatchState=RunState::Completed;
bool fixtureStopBetweenBatches=false;
std::vector<Profile> GetProfiles(){
 Profile cpu;cpu.id=ProfileId::CpuQuick;cpu.key=L"cpu-quick";cpu.title=L"CPU Quick";cpu.description=L"Fixture CPU tests.";cpu.coverage=L"Fixture only.";cpu.available=true;cpu.expectedComponent=L"CPU";cpu.expectedNativeNames={L"Register Test",L"SSE2 Test"};
 Profile memory;memory.id=ProfileId::RamQuick;memory.key=L"ram-quick";memory.title=L"Memory pattern check";memory.description=L"Allocated memory write/read coverage.";memory.coverage=L"64 MiB allocated memory only.";memory.unavailableReason=L"This profile is unavailable in the UI mock fixture.";memory.expectedComponent=L"Memory";memory.expectedNativeNames={L"RAM pattern write/read"};Profile battery=cpu;battery.id=ProfileId::BatteryCheck;battery.key=L"battery-check";battery.title=L"Battery health";battery.expectedComponent=L"Battery";battery.expectedNativeNames={L"Battery health"};Profile thermal=cpu;thermal.id=ProfileId::BurnThermal;thermal.key=L"burn-thermal";thermal.title=L"Thermal check 15 min";thermal.expectedComponent=L"Burn-in";thermal.expectedNativeNames={L"Verified Load"};Profile hour=thermal;hour.id=ProfileId::BurnHour;hour.key=L"burn-1h";hour.title=L"Stability 1 h";Profile four=hour;four.id=ProfileId::Burn4Hours;four.key=L"burn-4h";four.title=L"Stability 4 h";if(!fixtureInventoryGate)return {cpu,memory,battery,thermal,hour,four};
 Profile disk=cpu;disk.id=ProfileId::HddQuick;disk.key=L"hdd-quick";disk.title=L"HDD/SSD Quick";disk.expectedComponent=L"Storage";
 return {cpu,memory,battery,thermal,hour,four,disk};
}
RunOutput RunProfile(ProfileId id,HANDLE cancel,const Progress& progress,std::optional<double>){
 RunOutput result;result.state=RunState::Completed;result.processExit=0;result.detail=L"Hidden fixture backend; no hardware test executed.";
 if(fixtureBatchState!=RunState::Completed){result.state=fixtureBatchState;return result;}
 progress(L"Running Register Test");for(int i=0;i<10;++i){if(WaitForSingleObject(cancel,0)==WAIT_OBJECT_0){result.state=RunState::Canceled;result.processExit=ERROR_CANCELLED;break;}Sleep(5);}
 if(id==ProfileId::CpuThorough||id==ProfileId::RamThorough||id==ProfileId::BurnThermal){
  const bool cpu=id==ProfileId::CpuThorough,ram=id==ProfileId::RamThorough;
  const std::string key=cpu?"cpu-thorough":ram?"ram-thorough":"burn-thermal";
  const std::string component=cpu?"CPU":ram?"Memory":"Burn-in";
  const std::string name=cpu?"Register Test":ram?"RAM pattern write/read":"Verified Load";
  if(fixtureStopBetweenBatches)SetEvent(cancel);
  const std::string xml="<WaymarkDiagnostics schema='1' engine='Waymark diagnostics'><Profile id='"+key+
   "'><Test component='"+component+"' name='"+name+"' result='Passed'/></Profile></WaymarkDiagnostics>";
  result.rawXml.assign(xml.begin(),xml.end());return result;
 }
 if(id==ProfileId::Burn4Hours){
  const std::string xml="<WaymarkDiagnostics schema='1' engine='Waymark diagnostics'><Profile id='burn-4h'><Test component='Burn-in' name='Verified Load' result='Passed'/><Test component='Burn-in' name='Temperature' result='Warning'/></Profile></WaymarkDiagnostics>";
  result.rawXml.assign(xml.begin(),xml.end());return result;
 }
 if(fixtureStopBetweenBatches)SetEvent(cancel);
 const char* state=result.state==RunState::Canceled?"Canceled":"Passed";
 std::string xml="<WaymarkDiagnostics schema='1' engine='Waymark diagnostics'><Profile id='cpu-quick'><Test component='CPU' name='Register Test' result='"+std::string(state)+"' elapsed_ms='2' error_code=''><Detail>Fixture only.</Detail></Test><Test component='CPU' name='SSE2 Test' result='"+state+"' elapsed_ms='2' error_code=''/></Profile></WaymarkDiagnostics>";
 result.rawXml.assign(xml.begin(),xml.end());return result;
}
}
