#include "../src/network_catalog_download.hpp"
#include <cstdio>
#include <cassert>

int main(){
 using namespace network_catalog;
 const auto scratch=fs::absolute(L"build/feedback-phase2")/(L"WayNetReview-"+std::to_wstring(GetCurrentProcessId()));
 const auto owner=scratch/L"usb"/L"Waymark.exe",appdata=scratch/L"local";
 SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",owner.c_str());
 SetEnvironmentVariableW(L"LOCALAPPDATA",appdata.c_str());
 const auto usb=packRoot(portableData()),pc=packRoot(localData());
 Row row;
 // An invalid update ID causes resolve() to reject the fixture before any network access.
 row.id="offline fixture";row.arch="X64";row.name="Fixture";row.digest=std::string(64,'a');
 row.bytes=100;row.extracted=8;
 const auto source=pc/packagePath(row),target=usb/packagePath(row);
 fs::create_directories(source);
 const auto file=source/L"fixture.inf";
 std::ofstream(file,std::ios::binary)<<"fixture!";
 std::ofstream(source/L"PROVENANCE.json")<<"{\"origin\":\"catalog\",\"archive_sha256\":\""<<row.digest
  <<"\",\"files\":[{\"name\":\"fixture.inf\",\"sha256\":\""
  <<"1314a8ef752e1144d682bb0cba76fed65a3af77e8133bee6221c31994378fd03"
  <<"\"}]}";
 Cancel stop=false;
 const auto shared=scratch/L"shared";
 assert(!hasPack(shared)&&!fs::exists(shared));
 const auto yes=[](const auto&){return true;};
 assert(writeRoot({},{},yes,Where::Auto,shared).empty()&&!fs::exists(shared));
 assert(writeRoot(usb,pc,yes,Where::Shared,shared)==shared);
 assert(writeRoot(usb,pc,[](const auto&){return false;},Where::Shared,shared).empty());
 assert(!plainFolders(shared/L".."/L"local",true));
 fs::create_directories(shared/row.arch);
 fs::copy(source,shared/packagePath(row),fs::copy_options::recursive);
 assert(hasPack(shared,L"X64")&&inspectPackage(row,usb,pc,stop,shared).folder==source);
 assert(inspectPackage(row,usb,{},stop,shared).state==PackState::Verified);
 const auto plan=planPack({row},{},usb,{},Where::Usb,stop,shared);
 assert(plan.space.download==0&&plan.space.required==8);
 const auto lockPath=shared/L".waymark-catalog.lock";
 secure_launch::Handle held(CreateFileW(lockPath.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr));
 assert(held&&!removeCatalogTree(shared)&&hasPack(shared,L"X64"));
 held.reset();
 std::ofstream(shared/L"keep.txt")<<"unrelated";
 assert(!removeCatalogTree(shared)&&fs::exists(shared/L"keep.txt"));
 fs::remove(shared/L"keep.txt");
 assert(removeCatalogTree(shared)&&!fs::exists(shared)&&installed(source,row,stop));
 Download last;
 const auto run=[&](Where where){build({row},{},stop,[&](const Download& state){last=state;},where);};
 bool ok=false;
 try{
  run(Where::ThisPc);
  const bool pcReady=last.done&&last.destination==pc&&last.reused==1&&!fs::exists(target);
  run(Where::Usb);
  const bool copied=last.done&&last.destination==usb&&last.reused==0&&last.verified==1&&
                    last.transferred==0&&installed(target,row,stop)&&installed(source,row,stop);
  run(Where::Usb);
  ok=pcReady&&copied&&last.done&&last.reused==1&&last.verified==0;
 }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());}
 fs::remove_all(scratch);
 if(!ok)std::fprintf(stderr,"FAIL: a PC copy must reach and verify at the selected USB destination\n");
 return ok?0:1;
}
