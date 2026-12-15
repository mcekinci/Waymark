#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "../src/update_install.hpp"
#include "../src/crash_dump_readiness.hpp"
#include <cstdio>
#include <fstream>
#include <iostream>
using namespace updater;
using namespace home_updates;
#define CHECK(x) do{if(!(x)){std::cerr<<"Failed line "<<__LINE__<<" "<<#x<<"\n";return 1;}}while(false)
static Bytes read(const fs::path& p){
 std::ifstream stream(p,std::ios::binary);
 return {std::istreambuf_iterator<char>(stream),{}};
}
static Bytes keyBlob(const fs::path& file){
 auto text=read(file);
 Bytes bytes;
 for(auto i=text.find('{')+1;i<text.size()&&isdigit((unsigned char)text[i]);i=text.find(',',i)+1)
  bytes+=char(atoi(text.c_str()+i));
 return bytes;
}
int wmain(int argc,wchar_t** argv){
 CHECK(argc==2);
 fs::path root=argv[1];
 CHECK(crash_dump::pagingText(L"?:\\pagefile.sys")==L"Automatic (Windows manages the paging file on every drive)");
 CHECK(crash_dump::pagingText(L"C:\\pagefile.sys 0 0")==L"C: system managed");
 CHECK(crash_dump::pagingText(L"C:\\pagefile.sys 4096 8192")==L"C: 4,096-8,192 MB");
 const auto key=keyBlob(root/"resources/update_public_key.inc"),other=keyBlob(root/"other.inc");
 const auto manifest=read(root/"SHA256SUMS.txt"),sig=read(root/"SHA256SUMS.txt.sig"),zip=read(root/"Waymark-Suite-9.zip");
 CHECK(verified(manifest,sig,key)&&!verified(manifest+" ",sig,key)&&!verified(manifest,sig,other));
 CHECK(!verified(manifest,{},key)&&!verified(manifest,sig.substr(1),key)&&!verified(manifest,sig,{}));
 CHECK(matches(manifest,"Waymark-Suite-9.zip",zip)&&!matches(manifest,"Waymark-Suite-9.zip",zip+"x"));
 CHECK(!matches(manifest+manifest,"Waymark-Suite-9.zip",zip));
 std::string assetList;
 for(auto name:{"SHA256SUMS.txt","SHA256SUMS.txt.sig","Waymark-Suite-9.zip"}){
  if(!assetList.empty())assetList+=",";
  assetList+=std::string("{\"name\":\"")+name+"\",\"size\":"+std::to_string(fs::file_size(root/name))+
   ",\"browser_download_url\":\"" WAYMARK_RELEASE_URL "download/v9/"+name+"\"}";
 }
 auto json=std::string(R"({"tag_name":"v9","html_url":")" WAYMARK_RELEASE_URL R"json(tag/v9","prerelease":false,"draft":false,"body":"# News\n**Fix** [link](https://example.org)","assets":[)json")+assetList+"]}";
 auto r=parse(json,"1");
 CHECK(package(Mode::Files,"9")=="Waymark-File-Manager-9.zip");
 for(auto mode:{Mode::Packed,Mode::Plain,Mode::Setup,Mode::Files}){
  auto copy=r;
  auto& asset=copy.assets.back();
  asset.name=package(mode,"9");asset.url=WAYMARK_RELEASE_URL "download/v9/"+asset.name;
  CHECK(detect(idFor(mode),mode,{},true).mode==mode);
  for(auto other:{Mode::Packed,Mode::Plain,Mode::Setup,Mode::Files,Mode::Page}){
   CHECK(plan(copy,other).ready()==(mode==other));
   CHECK(detect(idFor(other),mode,{},true).mode==(mode==other?mode:Mode::Page));
  }
  CHECK(detect(L"unknown",mode,{},true).mode==Mode::Page);
  CHECK(detect(L"pe",mode,{},true).mode==Mode::Page);
  asset.name.insert(asset.name.size()-4,"-x86");
  asset.url=WAYMARK_RELEASE_URL "download/v9/"+asset.name;
  CHECK(!plan(copy,mode).ready());
 }
 auto p=plan(r,Mode::Packed);
 CHECK(p.ready()&&!plan(r,Mode::Plain).ready()&&!plan(r,Mode::Page).ready());
 CHECK(reviewNotes(r.notes)=="News\r\nFix link\r\n"&&reviewNotes(std::string(18000,'a')).size()<=12288);
 auto beta=json;beta.replace(beta.find("false"),5,"true");
 CHECK(parseReleaseList("["+beta+"]","1").state==State::NoReleases);
 r.assets.pop_back();CHECK(!plan(r,Mode::Packed).ready());
 r=parse(json,"1");r.assets[0].url+="?";CHECK(!plan(r,Mode::Packed).ready());
 CHECK(cdnUrl(L"https://release-assets.githubusercontent.com/path?asset=x"));
 CHECK(!cdnUrl(L"https://objects.githubusercontent.com.attacker.invalid/path")&&!cdnUrl(L"http://objects.githubusercontent.com/x"));
 CHECK(!cdnUrl(L"https://objects.githubusercontent.com@" L"evil.invalid/x")&&!cdnUrl(L"https://objects.githubusercontent.com\\@" L"evil.invalid/x"));
 int calls=0;
 auto get=[&](const std::wstring& url,Download& d){
  ++calls;
  auto name=url.substr(url.rfind('/')+1);
  if(url.find(L"github.com/")!=url.npos)return Response{302,L"https://release-assets.githubusercontent.com/"+name};
  auto bytes=read(root/name);
  return Response{d.append(bytes.data(),bytes.size())?200u:400u,{}};
 };
 Job job;
 CHECK(job.download(p,get,key)==zip&&calls==6);
 calls=0;CHECK(job.download(p,get,other).empty()&&calls==4);
 Transfer t;
 CHECK(fetchAsset(p.payload,t,true,[](auto&,Download&){return Response{302,L"https://example.org/file"};}).empty());
 CHECK(fetchAsset(p.payload,t,true,[](auto&,Download& d){d.append("a",1);d.transfer.cancel=true;return Response{d.append("b",1)?200u:400u,{}};}).empty());
 CHECK(t.cancel);
 auto ini=(root/"settings.ini").native();
 CHECK(!skipped(ini,"9")&&skipped(ini,"9",true)&&skipped(ini,"9")&&!skipped(ini,"10"));
 Lock first,second;CHECK(first.acquire(root)&&!second.acquire(root));
 auto live=root/"live";fs::create_directory(live);
 auto exe=live/"Waymark.exe";
 CHECK(install_plan::writeNew(exe.native(),"old")&&install_plan::writeNew((live/"notes.txt").native(),"user"));
 if(!writable(live)){
  auto error=GetLastError();
  secure_launch::DirectoryChain chain;
  std::wcerr<<L"Access error "<<error<<L" at "<<live<<L" chain "<<chain.open(live.native())<<L" "<<GetLastError()<<L"\n";
  for(auto part=live;!part.empty();part=part.parent_path()){
   auto h=secure_launch::DirectoryChain::openDirectory(part.native(),FILE_TRAVERSE);
   if(!h)std::wcerr<<L"Blocked "<<part<<L" "<<GetLastError()<<L"\n";
   if(part==part.root_path())break;
  }
  return 1;
 }
 CHECK(detect(L"pe",Mode::Packed,exe,true).mode==Mode::Page&&detect(L"suite",Mode::Packed,exe,false).mode==Mode::Page);
 CHECK(package(Mode::Setup,"9")=="Waymark-Setup-9.exe"&&package(Mode::Plain,"9")=="Waymark-Portable-Plain-9.zip");
 auto installed=detect(L"setup",Mode::Setup,live/"Apps/Legacy/X64/WaymarkHome.exe",true);
 CHECK(installed.mode==Mode::Setup);
 CHECK(setup(root/"fake-setup.exe",installed,[](const fs::path& file,std::wstring args){
  return read(file)=="setup"&&args==L"--quiet --root \""+(file.parent_path()/"live").native()+L"\"";
 }));
 for(bool packed:{true,false}){
  auto target=detect(packed?L"suite":L"plain",packed?Mode::Packed:Mode::Plain,exe,true);
  CHECK(target.mode==(packed?Mode::Packed:Mode::Plain));
  auto stage=root/(packed?"packed":"plain");
  CHECK(extract(root/"Waymark-Suite-9.zip",stage,target.mode));
  CHECK(fs::exists(stage/"Apps/file.txt")==!packed);
  auto before=read(exe);
  Transaction tx;
  CHECK(tx.stage(stage,live,target.mode));
  bool attempted=false;
  CHECK(!tx.apply(target,[&](auto&){attempted=true;return false;}));
  CHECK(attempted);
  CHECK(tx.rollback()&&read(exe)==before&&read(live/"notes.txt")=="user"&&!fs::exists(live/"Apps/file.txt"));
  Transaction ok;
  CHECK(ok.stage(stage,live,target.mode));
  bool launched=false;
  if(!ok.apply(target,[&](auto& image){launched=true;return read(image)=="new"&&fs::exists(image.parent_path()/"Waymark.old.exe");})){
   std::cerr<<"Launch error "<<GetLastError()<<" packed "<<packed<<" launched "<<launched<<"\n";
   for(auto& item:ok.changes)std::wcerr<<item.live<<L" saved "<<item.saved<<L" put "<<item.put<<L"\n";
   return 1;
  }
  CHECK(!fs::exists(live/"Waymark.old.exe")&&read(exe)=="new"&&read(live/"notes.txt")=="user");
  CHECK(fs::exists(live/"Apps/file.txt")==!packed);
 }
 {
  auto stage=root/"files";
  CHECK(extract(root/"Waymark-File-Manager-9.zip",stage,Mode::Files));
  CHECK(!fs::exists(stage/"Waymark.exe"));
  auto files=live/"File Manager.exe";
  CHECK(install_plan::writeNew(files.native(),"old files"));
  auto target=detect(L"filemanager",Mode::Files,files,true);
  Transaction tx;
  CHECK(tx.stage(stage,live,Mode::Files));
  CHECK(tx.apply(target,[](auto& path){return read(path)=="new files";}));
  CHECK(read(exe)=="new"&&read(files)=="new files"&&read(live/"notes.txt")=="user");
 }
 auto backup=live/"Waymark.old.exe";
 CHECK(install_plan::writeNew(backup.native(),"unrelated"));
 auto id=backupId(backup);
 CHECK(id.size()==32);
 retire(backup,Bytes(32,'x'));
 CHECK(read(backup)=="unrelated");
 Transaction blocked;
 CHECK(!blocked.stage(root/"packed",live,Mode::Packed));
 retire(backup,id);
 CHECK(!fs::exists(backup));
 puts("PASS: update trust, downloads, modes, transactions and paging text");
}
