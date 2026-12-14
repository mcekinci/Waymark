#define NOMINMAX
#include "../src/waysense_board.hpp"
#include <cstdio>

int main(){
 using namespace board;
 std::vector<BYTE> probes,reads;
 Bus bus;
 bus.readByte=[&](BYTE address,BYTE reg,BYTE& value){
  if(!reg)probes.push_back(address);
  if(address==0x51){SetLastError(ERROR_SEM_TIMEOUT);return false;}
  if(address!=0x50&&address!=0x52&&address!=0x53){SetLastError(ERROR_DEV_NOT_EXIST);return false;}
  value=reg==0x00?0x51:reg==0x01?0x18:reg==0x05?0x02:0;
  return true;
 };
 bus.readWord=[&](BYTE address,BYTE,WORD& value){
  reads.push_back(address);
  if(address==0x52){SetLastError(ERROR_BUSY);return false;}
  value=0x02D8;return true;
 };
 Monitor monitor;
 std::vector<waysense::Reading> samples;
 const auto before=GetTickCount64();
 monitor.start(L"",temps::Other,nullptr,&bus);
 bool ok=probes==std::vector<BYTE>{0x50,0x51};
 monitor.read(samples);
 ok=ok&&probes.size()==2&&reads.empty();
 const auto retry=before+Monitor::MemoryBackoff+1000;
 monitor.read(samples,retry);
 ok=ok&&probes==std::vector<BYTE>{0x50,0x51,0x52,0x53,0x54,0x55,0x56,0x57}&&
    reads==std::vector<BYTE>{0x50,0x52}&&samples.size()==1&&samples[0].name==L"Module 1 temperature";
 samples.clear();
 monitor.read(samples,retry+1);
 ok=ok&&reads.size()==2&&samples.empty();
 monitor.read(samples,retry+Monitor::MemoryBackoff+1);
 ok=ok&&reads==std::vector<BYTE>{0x50,0x52,0x53,0x50,0x52}&&samples.size()==2&&
    samples[0].name==L"Module 4 temperature"&&samples[1].name==L"Module 1 temperature"&&samples[0].value==45.5;
 monitor.close();
 probes.clear();reads.clear();samples.clear();
 int attempts=0;
 bus.readByte=[&](BYTE address,BYTE reg,BYTE& value){
  if(!reg)probes.push_back(address);
  if(address==0x51&&!reg&&++attempts==1){SetLastError(ERROR_SEM_TIMEOUT);return false;}
  if(address!=0x50&&address!=0x51){SetLastError(ERROR_DEV_NOT_EXIST);return false;}
  value=!reg?0x51:reg==0x01?0x18:reg==0x05?0x02:0;
  return true;
 };
 const auto start=GetTickCount64();
 monitor.start(L"",temps::Other,nullptr,&bus);
 const auto sweep=start+Monitor::MemoryBackoff+1000;
 monitor.read(samples,sweep);
 ok=ok&&reads==std::vector<BYTE>{0x50}&&probes.back()==0x57;
 samples.clear();
 monitor.read(samples,sweep+1);
 ok=ok&&reads==std::vector<BYTE>{0x50,0x50};
 monitor.read(samples,sweep+Monitor::MemoryBackoff+1);
 ok=ok&&attempts==2&&std::any_of(samples.begin(),samples.end(),[](const auto& sample){
  return sample.name==L"Module 2 temperature";
 });
 if(!ok)std::fprintf(stderr,"FAIL: discovery backs off and polling resumes at the next DIMM\n");
 return ok?0:1;
}
