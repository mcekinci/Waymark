#define WAYMARK_FACE_ENGINE_TEST
#include "../src/face_original_diagnostics_runtime.cpp"
#include "../src/face_original_diagnostics_xml.hpp"
#include <iostream>
#include <set>
#include <thread>
// In-memory drives with scripted SMART/NVMe answers; no physical disk is opened.
struct Fake:face::Drive {
 std::set<uint64_t> badLbas;BYTE attributes[512]{},thresholds[512]{},ataLog[512]{},stats[4096]{},health[512]{},nvmeSelf[564]{};
 int status=1,finalResult=0,remaining=0,selfTestPolls=3;uint64_t failingLba=0;std::atomic<int> started{0},aborted{0};bool selfTestRefused=false,healthMissing=false,smartThroughBridge=false;DWORD abortError=ERROR_SUCCESS;
 Fake(Kind k,bool solid,uint64_t size,const char* label){kind=k;ssd=solid;bytes=size;name=label;
  attributes[367]=0x30;attributes[372]=1;attributes[373]=1;attributes[374]=1;
  const BYTE ids[]={1,5,9,197,198};for(int i=0;i<5;++i){BYTE* a=attributes+2+i*12;a[0]=ids[i];a[1]=ids[i]==5?3:2;a[3]=a[4]=100;BYTE* t=thresholds+2+i*12;t[0]=ids[i];t[1]=ids[i]==5?36:0;}
  BYTE* page=stats+7*512;page[2]=7;uint64_t indicator=(3ull<<62)|7;memcpy(page+8,&indicator,8);
  health[1]=0x3A;health[2]=0x01;health[3]=100;health[4]=10;health[5]=3;nvmeSelf[4]=0x0F;}
 DWORD read(uint64_t offset,void*,uint32_t n)override{if(offset%sector||n%sector||offset+n>bytes)return ERROR_INVALID_PARAMETER;for(uint64_t s=offset/sector;s<(offset+n)/sector;++s)if(badLbas.count(s))return ERROR_CRC;return ERROR_SUCCESS;}
 bool smart(BYTE feature,BYTE address,BYTE pages,void* out)override{
  if(kind!=Ata&&!smartThroughBridge)return false;
  if(feature==READ_ATTRIBUTES){if(remaining>0&&--remaining==0)finish();memcpy(out,attributes,512);return true;}
  if(feature==READ_THRESHOLDS){memcpy(out,thresholds,512);return true;}
  if(feature==SMART_READ_LOG&&address==6&&pages==1){memcpy(out,ataLog,512);return true;}
  if(feature==SMART_READ_LOG&&address==4&&pages==8){memcpy(out,stats,4096);return true;}
  return false;}
 void finish(){
  if(kind==Ata){attributes[363]=BYTE(finalResult<<4);BYTE index=BYTE(ataLog[508]%21+1);ataLog[508]=index;BYTE* e=ataLog+2+(index-1)*24;e[0]=1;e[1]=BYTE(finalResult<<4);memcpy(e+5,&failingLba,4);}
  else {memmove(nvmeSelf+32,nvmeSelf+4,532);nvmeSelf[0]=0;BYTE* e=nvmeSelf+4;memset(e,0,28);e[0]=BYTE(0x10|finalResult);if(finalResult){e[2]=2;memcpy(e+16,&failingLba,8);}}}
 int smartStatus()override{return kind==Ata?status:-1;}
 bool nvmeLog(BYTE id,void* out,DWORD n)override{
  if(kind!=Nvme)return false;
  if(id==2&&n==512&&!healthMissing){memcpy(out,health,512);return true;}
  if(id==6&&n==564){if(remaining>0&&--remaining==0)finish();memcpy(out,nvmeSelf,564);return true;}
  return false;}
 DWORD selfTest(int code)override{
  if(code==127){++aborted;if(abortError)return abortError;remaining=0;if(kind==Ata)attributes[363]=0x10;else nvmeSelf[0]=0;return ERROR_SUCCESS;}
  if(selfTestRefused)return ERROR_INVALID_FUNCTION;++started;remaining=selfTestPolls;if(kind==Ata)attributes[363]=0xF9;else{nvmeSelf[0]=BYTE(code);nvmeSelf[1]=10;}return ERROR_SUCCESS;}
};
static std::string text(const face::RunOutput& run){return std::string(run.rawXml.begin(),run.rawXml.end());}
static std::string result(const std::string& xml,const std::string& test){auto at=xml.find("name=\""+test+"\" result=\"");if(at==std::string::npos)return "missing";at=xml.find("result=\"",at)+8;return xml.substr(at,xml.find('"',at)-at);}
int wmain(int argc,wchar_t** argv){try{
 auto need=[](bool ok,const std::string& what){if(!ok)throw std::runtime_error("FACE storage fixture failed: "+what);};
 need(face::gib(999960000000ull)=="1.0 TB"&&face::gib(999940000000ull)=="999.9 GB","a size that rounds to 1000.0 GB prints in TB");
 face::testing::outputRoot=argc>1?argv[1]:L"build\\FaceStorageTests";face::testing::pollMillis=1;face::testing::testMillis=1;face::testing::stressSeconds=1;face::testing::memoryBytes=16*1024*1024;
 auto profiles=face::GetProfiles();auto profile=[&](face::ProfileId id)->const face::Profile&{for(auto& p:profiles)if(p.id==id)return p;throw std::runtime_error("profile missing");};
 need(profiles.size()==13,"eight catalogue profiles plus Battery health and four Burn-in");need(profile(face::ProfileId::HddQuick).expectedNativeNames.size()==10&&profile(face::ProfileId::HddThorough).expectedNativeNames.size()==16,"HDD Quick 10 / Thorough 16 tests");
 need(profile(face::ProfileId::SystemQuick).expectedNativeNames.size()==15+12+10&&profile(face::ProfileId::SystemThorough).expectedNativeNames.size()==16+12+16,"System profiles combine CPU, RAM (11 patterns plus the Windows Memory Diagnostic result) and storage");
 auto run=[&](face::ProfileId id){auto out=face::RunProfile(id,nullptr,{});auto findings=face::ParseNativeResults(out.rawXml,profile(id),out.processExit);need(out.state==face::RunState::Completed&&findings.profileMatched,"run completes and matches profile");return std::make_pair(text(out),findings);};
 // Healthy SATA SSD and NVMe drive: every applicable test passes; nothing is logged for the targeted read.
 auto sata=std::make_shared<Fake>(face::Drive::Ata,true,64ull<<20,"Disk 0 (fixture SATA SSD)");auto nvme=std::make_shared<Fake>(face::Drive::Nvme,true,64ull<<20,"Disk 1 (fixture NVMe)");
 face::testing::drives={sata,nvme};
 auto inventory=wdiag::readDisks();
 need(inventory.size()==2&&inventory[0].bytes==sata->bytes&&inventory[1].protocol==wdiag::DiskProtocol::Nvme,"estimate inventory uses the same physical drives as the engine");
 auto [healthy,findings]=run(face::ProfileId::HddQuick);
 for(auto name:{"SMART Status Test","SMART Thresholds Test","NVMe Status Test","SSD Wear Level Test","NVMe Wear Level Test","SMART Short Self-Test","NVMe Short Self-Test","Linear Read Test","Funnel Seek Test"})need(result(healthy,name)=="Passed",std::string(name)+" passes on healthy drives");
 need(result(healthy,"Targeted Read Test")=="Not applicable"&&findings.complete,"no logged failing sectors is not missing coverage");
 need(sata->started==1&&nvme->started==1&&healthy.find("100% of the disk")!=std::string::npos,"self-tests started once per drive; small disk read fully");
 // A warning still shows when another drive cannot report the same test.
 auto unknown=std::make_shared<Fake>(face::Drive::Nvme,true,64ull<<20,"Fixture missing health log");
 unknown->healthMissing=true;nvme->health[160]=1;face::testing::drives={nvme,unknown};
 auto [mixed,mixedFindings]=run(face::ProfileId::HddQuick);
 need(result(mixed,"NVMe Status Test")=="Warning"&&!mixedFindings.complete&&mixed.find("Fixture missing health log: Windows did not return")!=std::string::npos,"mixed warning and missing health are both preserved");
 nvme->health[160]=0;face::testing::drives={sata,nvme};
 // Unhealthy SATA drive: predicted failure, pre-failure attribute below threshold, failing self-test, bad sector.
 sata->status=0;sata->attributes[2+12+3]=30;sata->attributes[2+12+5]=12;sata->finalResult=7;sata->failingLba=5000;sata->badLbas={5000,9000};
 nvme->health[0]=0x04;nvme->health[5]=95;nvme->finalResult=7;nvme->failingLba=7000;nvme->badLbas={7000};
 auto [bad,badFindings]=run(face::ProfileId::HddQuick);
 for(auto name:{"SMART Status Test","SMART Thresholds Test","NVMe Status Test","SMART Short Self-Test","NVMe Short Self-Test","Targeted Read Test","Linear Read Test"})need(result(bad,name)=="Failed",std::string(name)+" reports the injected fault");
 need(result(bad,"NVMe Wear Level Test")=="Warning"&&bad.find("95% of the drive")!=std::string::npos,"95% NVMe wear warns");
 need(bad.find("12 reallocated sectors")!=std::string::npos&&bad.find("Failing LBA: 5000")!=std::string::npos&&bad.find("first LBAs: 5000, 9000")!=std::string::npos,"failure detail names attribute, logged LBA and unreadable sectors");
 need(bad.find("reliability degraded")!=std::string::npos,"NVMe critical warning explained");
 // Thorough adds extended/conveyance self-tests, full read, seek and speed tests.
 face::testing::drives={std::make_shared<Fake>(face::Drive::Ata,false,64ull<<20,"Disk 0 (fixture HDD)"),std::make_shared<Fake>(face::Drive::Nvme,true,64ull<<20,"Disk 1 (fixture NVMe)")};
 auto [thorough,thoroughFindings]=run(face::ProfileId::HddThorough);
 for(auto name:{"SMART Extended Self-Test","SMART Conveyance Self-Test","NVMe Extended Self-Test","Linear Seek Test","Random Seek Test","Read Speed Test"})need(result(thorough,name)=="Passed",std::string(name)+" passes");
 need(result(thorough,"SSD Wear Level Test")=="Not applicable"&&thoroughFindings.complete,"wear level not applicable to a hard drive");
 // No raw access (not elevated): tests are skipped with the reason, never passed.
 auto locked=std::make_shared<Fake>(face::Drive::Ata,true,64ull<<20,"Disk 0 (fixture locked)");locked->access=ERROR_ACCESS_DENIED;face::testing::drives={locked};
 auto [denied,deniedFindings]=run(face::ProfileId::HddQuick);need(result(denied,"Linear Read Test")=="Skipped"&&denied.find("run WDIAG as administrator")!=std::string::npos&&!deniedFindings.complete,"access denied is incomplete coverage");
 // A refused self-test command is reported, not passed.
 auto refused=std::make_shared<Fake>(face::Drive::Nvme,true,64ull<<20,"Disk 0 (fixture refuses)");refused->selfTestRefused=true;face::testing::drives={refused};
 need(result(run(face::ProfileId::HddQuick).first,"NVMe Short Self-Test")=="Skipped","refused self-test is skipped");
 // Cancel while a self-test runs: the drive's self-test is aborted and no result is reported.
 auto slow=std::make_shared<Fake>(face::Drive::Ata,true,64ull<<20,"Disk 0 (fixture slow)");face::testing::drives={slow};face::testing::pollMillis=200;
 HANDLE cancel=CreateEventW(nullptr,TRUE,FALSE,nullptr);std::thread stop([&]{while(!slow->started)Sleep(5);Sleep(50);SetEvent(cancel);});
 auto canceled=face::RunProfile(face::ProfileId::HddQuick,cancel,{});stop.join();CloseHandle(cancel);face::testing::pollMillis=1;
 need(canceled.state==face::RunState::Canceled&&canceled.rawXml.empty()&&slow->aborted==1,"cancel aborts the running drive self-test");
 for(auto kind:{face::Drive::Ata,face::Drive::Nvme}){
  auto timeout=std::make_shared<Fake>(kind,true,64ull<<20,"Fixture timed-out disk");timeout->selfTestPolls=500;timeout->abortError=ERROR_IO_DEVICE;
  face::testing::drives={timeout};face::testing::selfTestMillis=1;
  const auto timed=run(face::ProfileId::HddQuick).first;face::testing::selfTestMillis=0;
  need(timeout->aborted==1&&timed.find("did not finish within")!=std::string::npos&&timed.find("the drive may still be testing")!=std::string::npos,"failed drive abort is reported after the self-test deadline");
  auto delayed=std::make_shared<Fake>(kind,true,64ull<<20,"Fixture still testing");delayed->selfTestPolls=500;delayed->abortError=ERROR_IO_DEVICE;
  face::testing::drives={delayed};face::testing::selfTestMillis=1;
  HANDLE later=CreateEventW(nullptr,TRUE,FALSE,nullptr);
  const auto canceledLater=face::RunProfile(face::ProfileId::HddQuick,later,[&](const std::wstring& stage){
   if(stage.find(L"Linear Read Test")!=std::wstring::npos)SetEvent(later);
  });
  CloseHandle(later);face::testing::selfTestMillis=0;
  need(canceledLater.state==face::RunState::Canceled&&canceledLater.rawXml.empty()&&delayed->aborted==1&&
   canceledLater.detail.find(L"Fixture still testing")!=std::wstring::npos&&canceledLater.detail.find(L"may still be testing")!=std::wstring::npos,
   "failed abort survives cancellation in a later storage stage");
  auto busy=std::make_shared<Fake>(kind,true,64ull<<20,"Fixture busy disk");busy->abortError=ERROR_IO_DEVICE;face::testing::drives={busy};
  HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);face::testing::pollMillis=200;
  std::thread stopBusy([&]{for(int i=0;i<400&&!busy->started;++i)Sleep(5);SetEvent(event);});
  auto stopped=face::RunProfile(face::ProfileId::HddQuick,event,{});stopBusy.join();CloseHandle(event);face::testing::pollMillis=1;
  need(stopped.state==face::RunState::Canceled&&busy->aborted==1&&stopped.detail.find(L"may still be testing")!=std::wstring::npos,"failed drive abort is reported when stopping");
 }
 // A USB-to-SATA bridge reports an unknown bus protocol, but passes ATA SMART through.
 auto bridge=std::make_shared<Fake>(face::Drive::Other,false,64ull<<20,"Disk 0 (fixture USB-to-SATA)");
 bridge->smartThroughBridge=true;face::testing::drives={bridge};
 const auto bridgeFacts=wdiag::readDisks();
 need(bridgeFacts.size()==1&&bridgeFacts[0].protocol==wdiag::DiskProtocol::Ata&&bridge->started==0,
  "the estimate detects ATA through the bridge without starting a self-test");
 bridge->kind=face::Drive::Other;
 need(result(run(face::ProfileId::HddThorough).first,"SMART Extended Self-Test")=="Passed",
  "diagnostics detect the same ATA bridge and run the extended self-test");
 // System Quick: CPU, memory and storage results in one matched report.
 face::testing::memoryHistory=burnin::MemoryHistory{true,0,1,0}; // this PC's own event log must not decide the fixture
 face::testing::drives={std::make_shared<Fake>(face::Drive::Nvme,true,64ull<<20,"Disk 0 (fixture NVMe)")};
 auto [system,systemFindings]=run(face::ProfileId::SystemQuick);
 need(system.find("component=\"CPU\"")!=std::string::npos&&system.find("component=\"Memory\"")!=std::string::npos&&system.find("component=\"Storage\"")!=std::string::npos&&systemFindings.tests.size()==37&&systemFindings.complete,"System Quick combines all three");
 std::cout<<"PASS FACE storage: health, wear, self-tests, targeted/linear/seek/speed scans, access denied, refused and canceled self-tests, System profiles; fixture drives only\n";return 0;
 }catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
