#include "../src/network_rescue.cpp"
#include <cstdio>

namespace {
int defaultButton=0;
std::wstring nextToWaymark,summary;
HRESULT WINAPI capture(const TASKDIALOGCONFIG* dialog,int* button,int*,BOOL*){
 summary=dialog->pszContent?dialog->pszContent:L"";
 defaultButton=dialog->nDefaultButton;
 nextToWaymark=dialog->pButtons[0].pszButtonText;
 *button=IDCANCEL;
 return S_OK;
}
}

int main(){
 using namespace network_catalog;
 const auto scratch=fs::temp_directory_path()/(L"astra-waynet-"+std::to_wstring(GetCurrentProcessId()));
 const auto portable=scratch/L"Tools"/L"Waymark-Data"/L"Drivers"/L"Network",local=scratch/L"local";
 Row row;
 row.id="fixture";row.arch="X64";row.name="Fixture";row.digest=std::string(64,'a');
 row.bytes=1000000;row.extracted=4000000;
 const std::vector<Row> inventory{row};
 CatalogRun run;
 run.places={{2001,Where::Usb,L"Next to Waymark",L"",portable,{},3000000},
             {2002,Where::ThisPc,L"This Windows account",L"",local,{},6000000}};
 const auto estimate=[&]{
  run.places[0].space=planPack(inventory,{},portable,local,Where::Usb,run.cancel).space;
  run.places[1].space=planPack(inventory,{},local,portable,Where::ThisPc,run.cancel).space;
 };
 estimate();

 ui::taskDialog=capture;
 Where where{};
 choosePackPlace(nullptr,run,where);
 bool ok=defaultButton==2002&&summary.find(L"Allow 5.0 MB for download and extraction")!=nextToWaymark.npos&&
  summary.find(L"Download 1.0 MB")!=nextToWaymark.npos;
 ok=ok&&nextToWaymark.find(L"Next to Waymark")==0&&nextToWaymark.find(L"USB")==nextToWaymark.npos;

 const auto package=local/packagePath(row);
 fs::create_directories(package);
 std::ofstream(package/L"fixture.inf",std::ios::binary)<<"fixture!";
 std::ofstream(package/L"PROVENANCE.json")<<"{\"origin\":\"catalog\",\"archive_sha256\":\""<<row.digest
  <<"\",\"files\":[{\"name\":\"fixture.inf\",\"sha256\":\""
  <<"1314a8ef752e1144d682bb0cba76fed65a3af77e8133bee6221c31994378fd03\"}]}";
 estimate();
 ok=ok&&run.places[0].space.download==0&&run.places[0].space.required==row.extracted&&run.places[1].space.required==0;
 fs::remove_all(scratch);
 if(!ok)std::puts("WayNet should select by download plus extraction space and account for verified packages.");
 return ok?0:1;
}
