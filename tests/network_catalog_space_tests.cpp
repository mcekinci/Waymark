#include "../src/network_catalog_download.hpp"
#include <cstdio>
#include <cassert>

int main(){
 using namespace network_catalog;
 const auto entries=loadInventory(fs::current_path());
 std::uint64_t archives=0,expanded=0;
 for(const auto& e:entries){archives+=e.bytes;expanded+=e.extracted;}
 assert(entries.size()==49&&archives==246920470&&expanded==1036567446);
 const auto scratch=fs::absolute(L"build/feedback-phase2")/(L"waynet-"+std::to_wstring(GetCurrentProcessId()));
 SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",(scratch/L"usb"/L"Waymark.exe").c_str());
 SetEnvironmentVariableW(L"LOCALAPPDATA",(scratch/L"local").c_str());
 const auto usb=packRoot(portableData()),pc=packRoot(localData());
 fs::create_directories(usb);
 Row row;
 row.id="offline fixture";row.arch="X64";row.name="Fixture";row.digest=std::string(64,'a');
 // The verified files fit. A hypothetical archive alone exceeds the available space.
 row.bytes=fs::space(usb).capacity+1;row.extracted=8;
 const auto relative=packagePath(row),source=pc/relative;
 fs::create_directories(source);
 std::ofstream(source/L"fixture.inf",std::ios::binary)<<"fixture!";
 std::ofstream(source/L"PROVENANCE.json")<<"{\"origin\":\"catalog\",\"archive_sha256\":\""<<row.digest
  <<"\",\"files\":[{\"name\":\"fixture.inf\",\"sha256\":\""
  <<"1314a8ef752e1144d682bb0cba76fed65a3af77e8133bee6221c31994378fd03\"}]}";
 Cancel stop=false;Download last;
 bool dropSource=false,removed=false;
 const auto run=[&]{build({row},{},stop,[&](const Download& state){
  if(dropSource&&!removed&&!state.checking&&state.index==1)removed=fs::remove_all(source)>0;
  last=state;
 },Where::Usb);};
 bool ok=false;
 try{
  run();
  ok=last.done&&last.verified==1&&last.transferred==0&&installed(usb/relative,row,stop);
  fs::remove_all(usb/relative);
  dropSource=true;
  run();
  ok=ok&&removed&&last.done&&last.failed==1&&last.verified==0&&last.transferred==0&&
     last.failures.size()==1&&last.failures[0].id==row.id&&
     last.failures[0].reason.find("Insufficient free space")!=std::string::npos;
 }catch(const std::exception& e){ok=false;std::fprintf(stderr,"%s\n",e.what());}
 fs::remove_all(scratch);
 if(!ok)std::fprintf(stderr,"FAIL: only a download needs archive space\n");
 return ok?0:1;
}
