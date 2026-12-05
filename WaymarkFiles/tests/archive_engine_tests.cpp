#define NOMINMAX
#include "../src/archive_engine.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
namespace fs=std::filesystem;
using namespace archive_engine;
void need(bool b,const char* m){if(!b)throw std::runtime_error(m);}
void write(const fs::path& p,const std::string& s){std::ofstream f(p,std::ios::binary);f<<s;need(bool(f),"fixture write");}
std::string read(const fs::path& p){std::ifstream f(p,std::ios::binary);return std::string(std::istreambuf_iterator<char>(f),{});}
int wmain(int argc,wchar_t** argv){try{
 need(argc==3||argc==4,"usage: archive_engine_tests absolute-owned-test-parent absolute-engine-dll [absolute-static-fixture-directory]");fs::path parent(argv[1]);need(parent.is_absolute()&&parent.has_root_name()&&parent!=parent.root_path(),"absolute private fixture parent required");need(fs::exists(parent),"fixture parent must exist");parent=fs::path(L"\\\\?\\"+parent.lexically_normal().wstring());
 GUID id{};CoCreateGuid(&id);wchar_t guid[40];StringFromGUID2(id,guid,40);auto root=parent/(L"archive-engine-test-"+std::wstring(guid));need(fs::create_directory(root),"unique fixture directory");std::wcout<<L"Fixtures retained: "<<root.wstring()<<L"\n";
 Limits lim;std::wstring error;
 for(auto path:{L"../escape",L"C:\\escape",L"/root",L"\\\\server\\x",L"x:ads",L"CON.txt",L"x. ",L"x\\..\\y",L"x\\NUL",L"a\\\\b",L"a\\.\\b",L"foo*",L"COM1",L"LPT9.txt"}){std::vector<Entry> v{{path}};need(!ValidateEntries(v,lim,error),"hostile path accepted");}
 {std::vector<Entry> v{{L"./safe/file"}};need(ValidateEntries(v,lim,error)&&v[0].path==L"safe\\file","normalization");}
 for(auto v:{std::vector<Entry>{{L"a"},{L"A"}},std::vector<Entry>{{L"a"},{L"a/b"}}})need(!ValidateEntries(v,lim,error),"collision accepted");
 {std::vector<Entry> v{{L"a",2}};Limits l;l.maxTotalBytes=1;need(!ValidateEntries(v,l,error),"expansion limit");l=lim;l.maxEntries=0;need(!ValidateEntries(v,l,error),"count limit");}
 auto input=root/L"input Unicode ö";fs::create_directories(input/L"empty folder");write(input/L"hello ü.txt","fixture content\n");write(input/L"zero","");
 Options options;options.enginePath=argv[2];options.progress=[](const Progress&){return true;};
 {
  const auto archive=root/L"directory semantics.zip",nested=input/L"empty folder";
  const auto stamp=fs::file_time_type::clock::now()-std::chrono::hours(48);
  fs::last_write_time(input,stamp);fs::last_write_time(nested,stamp);
  need(Compress({input.wstring()},archive.wstring(),Format::Zip,options).status==Status::Complete,"directory semantics archive");
  const auto dest=root/L"directory semantics",folder=dest/input.filename();
  fs::create_directories(folder);write(folder/L"zero","KEEP");
  auto r=Extract(archive.wstring(),dest.wstring(),options);
  need(r.status==Status::Failed&&!fs::exists(folder/L"empty folder")&&!fs::exists(folder/L"hello ü.txt")&&read(folder/L"zero")=="KEEP","late collision creates no folders and changes no files");
  fs::create_directories(folder/L"empty folder");write(folder/L"hello ü.txt","KEEP");
  fs::last_write_time(folder,stamp-std::chrono::hours(24));fs::last_write_time(folder/L"empty folder",stamp-std::chrono::hours(24));
  const auto oldFolderTime=fs::last_write_time(folder),oldNestedTime=fs::last_write_time(folder/L"empty folder");
  auto skip=options;skip.collision=Collision::Skip;
  r=Extract(archive.wstring(),dest.wstring(),skip);
  need(r.status==Status::Partial&&r.items==0&&r.skipped==2&&fs::last_write_time(folder)==oldFolderTime&&fs::last_write_time(folder/L"empty folder")==oldNestedTime,"Skip leaves existing directory timestamps alone with zero committed files");
  const auto fresh=root/L"directory timestamps";
  r=Extract(archive.wstring(),fresh.wstring(),options);
  if(r.status!=Status::Complete)std::wcerr<<L"Nested extraction: "<<r.message<<L"\n";
  const auto closeToStamp=[&](const fs::path& path){const auto time=fs::last_write_time(path);return time>=stamp-std::chrono::seconds(2)&&time<=stamp+std::chrono::seconds(2);};
  need(r.status==Status::Complete&&closeToStamp(fresh/input.filename())&&closeToStamp(fresh/input.filename()/L"empty folder"),"normal nested extraction preserves new folder timestamps");
 }
 for(auto format:{Format::Zip,Format::SevenZip}){
  auto archive=root/(format==Format::Zip?L"fixture.zip":L"fixture.7z");auto r=Compress({input.wstring()},archive.wstring(),format,options);std::wcout<<L"Compress: "<<r.message<<L"\n";need(r.status==Status::Complete,"compress round trip");
  std::vector<Entry> entries;r=List(archive.wstring(),options,entries);need(r.status==Status::Complete&&entries.size()==4,"list round trip");
  auto dest=root/(format==Format::Zip?L"zip decoded":L"7z decoded");r=Extract(archive.wstring(),dest.wstring(),options);std::wcout<<L"Extract: "<<r.message<<L"\n";need(r.status==Status::Complete,"extract round trip");need(read(dest/input.filename()/L"hello ü.txt")=="fixture content\n","data round trip");need(fs::is_directory(dest/input.filename()/L"empty folder"),"empty folder round trip");
  for(const auto& leaf : {L"hello \u00fc.txt",L"zero"}){
   const auto stream=dest/input.filename()/(std::wstring(leaf)+L":Zone.Identifier");
   const HANDLE ads=CreateFileW(stream.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
   if(ads!=INVALID_HANDLE_VALUE)CloseHandle(ads);
   need(ads==INVALID_HANDLE_VALUE&&GetLastError()==ERROR_FILE_NOT_FOUND,"unmarked archive adds no zone stream");
  }
  const std::string zone="[ZoneTransfer]\r\nZoneId=3\r\nReferrerUrl=https://example.org/\r\nHostUrl=https://example.org/a.zip\r\n";
  write(archive.wstring()+L":Zone.Identifier",zone);
  const auto marked=root/(format==Format::Zip?L"zip marked":L"7z marked");
  r=Extract(archive.wstring(),marked.wstring(),options);
  need(r.status==Status::Complete,"marked extraction succeeds");
  for(const auto& leaf : {L"hello \u00fc.txt",L"zero"})
   need(read(marked/input.filename()/(std::wstring(leaf)+L":Zone.Identifier"))==zone,"zone bytes retained for every file");
  auto noStreams=options;
  noStreams.destinationStreams=[](HANDLE){return false;};
  const auto fat=root/(format==Format::Zip?L"zip fat":L"7z fat");
  r=Extract(archive.wstring(),fat.wstring(),noStreams);
  need(r.status==Status::Complete&&r.message==L"Extraction complete.\r\nDownloaded-file mark could not be kept on this drive.","FAT32 warning appears once");
  auto old=dest/input.filename()/L"hello ü.txt";write(old,"OLD");r=Extract(archive.wstring(),dest.wstring(),options);need(r.status==Status::Failed&&read(old)=="OLD","collision preserves original");
  auto skip=options;skip.collision=Collision::Skip;r=Extract(archive.wstring(),dest.wstring(),skip);need(r.status==Status::Partial&&r.skipped==2&&read(old)=="OLD","skip truthful");
  auto rename=options;rename.collision=Collision::Rename;r=Extract(archive.wstring(),dest.wstring(),rename);need(r.status==Status::Complete&&read(old)=="OLD"&&fs::exists(old.parent_path()/L"hello ü (2).txt"),"rename collision");
  auto replace=options;replace.collision=Collision::Replace;r=Extract(archive.wstring(),dest.wstring(),replace);need(r.status==Status::Complete&&read(old)=="fixture content\n","replace collision");
  Options cancel=replace;cancel.progress=[](const Progress&){return false;};write(old,"KEEP");r=Extract(archive.wstring(),dest.wstring(),cancel);need(r.status==Status::Cancelled&&read(old)=="KEEP","cancel preserves original");
    Options rollback=replace;unsigned commits=0;rollback.progress=[&](const Progress& p){return p.phase!=Phase::Committing||++commits<2;};write(old,"ROLLBACK");auto other=dest/input.filename()/L"zero";write(other,"SECOND OLD");r=Extract(archive.wstring(),dest.wstring(),rollback);need(r.status==Status::Cancelled&&commits==2&&read(old)=="ROLLBACK"&&read(other)=="SECOND OLD","cancel after first committed replacement rolls originals back");
  auto encrypted=root/(format==Format::Zip?L"encrypted.zip":L"encrypted.7z");Options pass=options;pass.password=L"fixture-only-password";pass.encryptNames=format==Format::SevenZip;r=Compress({input.wstring()},encrypted.wstring(),format,pass);std::wcout<<L"Encrypted create: "<<r.message<<L"\n";need(r.status==Status::Complete,"encrypted create");
  Options wrong=pass;wrong.password=L"wrong";auto badDest=root/(format==Format::Zip?L"wrong zip":L"wrong 7z");fs::create_directory(badDest);write(badDest/L"original","KEEP");r=Extract(encrypted.wstring(),badDest.wstring(),wrong);need(r.status==Status::Failed&&read(badDest/L"original")=="KEEP","wrong password preserves old destination");
  r=Extract(encrypted.wstring(),(root/(format==Format::Zip?L"secret zip":L"secret 7z")).wstring(),pass);need(r.status==Status::Complete,"encrypted decode");
  auto prior=read(archive);r=Compress({input.wstring()},archive.wstring(),format,options);need(r.status==Status::Failed&&read(archive)==prior,"output collision preservation");cancel.replaceOutput=true;r=Compress({input.wstring()},archive.wstring(),format,cancel);need(r.status==Status::Cancelled&&read(archive)==prior,"cancel compression preservation");
  auto atomic=options;atomic.replaceOutput=true;write(input/L"hello ü.txt","REPLACED ARCHIVE");r=Compress({input.wstring()},archive.wstring(),format,atomic);need(r.status==Status::Complete,"atomic output replacement");auto atomicDest=root/(format==Format::Zip?L"atomic zip":L"atomic 7z");r=Extract(archive.wstring(),atomicDest.wstring(),options);need(r.status==Status::Complete&&read(atomicDest/input.filename()/L"hello ü.txt")=="REPLACED ARCHIVE","replaced archive content");write(input/L"hello ü.txt","fixture content\n");
 }
  auto crcArchive=root/L"crc.zip";auto store=options;store.level=0;auto result=Compress({input.wstring()},crcArchive.wstring(),Format::Zip,store);need(result.status==Status::Complete,"CRC fixture creation");auto corrupt=read(crcArchive);auto marker=corrupt.find("fixture content\n");need(marker!=std::string::npos,"stored CRC fixture marker");corrupt[marker]='X';write(crcArchive,corrupt);auto crcDest=root/L"crc destination";fs::create_directories(crcDest/input.filename());write(crcDest/input.filename()/L"hello ü.txt","OLD CRC");auto crcOptions=options;crcOptions.collision=Collision::Replace;result=Extract(crcArchive.wstring(),crcDest.wstring(),crcOptions);need(result.status==Status::Failed&&read(crcDest/input.filename()/L"hello ü.txt")=="OLD CRC","CRC failure preserves existing files");
 Options smallOptions=options;smallOptions.limits.maxTotalBytes=32;auto bounded=root/L"bounded.zip";write(bounded,"OLD OUTPUT");smallOptions.replaceOutput=true;result=Compress({input.wstring()},bounded.wstring(),Format::Zip,smallOptions);need(result.status==Status::Failed&&read(bounded)=="OLD OUTPUT","runtime output-write bound preserves old archive");
 write(root/L"malformed.zip","not an archive");auto r=Extract((root/L"malformed.zip").wstring(),(root/L"malformed destination").wstring(),options);need(r.status==Status::Failed&&!fs::exists(root/L"malformed destination"),"malformed preflight");
 auto lock=CreateFileW((input/L"hello ü.txt").c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);need(lock!=INVALID_HANDLE_VALUE,"fixture lock");r=Compress({input.wstring()},(root/L"locked.zip").wstring(),Format::Zip,options);CloseHandle(lock);need(r.status==Status::Failed&&!fs::exists(root/L"locked.zip"),"locked inputs cannot silently skip");
  Options changing=options;bool added=false;changing.progress=[&](const Progress& p){if(!added&&p.phase==Phase::Compressing){write(input/L"added during compression","NEW");added=true;}return true;};auto changedArchive=root/L"changed-source.zip";r=Compress({input.wstring()},changedArchive.wstring(),Format::Zip,changing);need(added&&r.status==Status::Failed&&!fs::exists(changedArchive),"source directory change cannot silently omit new input");
 Options fake=options;fake.enginePath=(root/L"malformed.zip").wstring();std::vector<Entry> list;r=List((root/L"fixture.zip").wstring(),fake,list);need(r.status==Status::Failed,"untrusted module rejected");
  if(argc==3){std::cout<<"PASS generated archive engine fixture checks\n";return 0;}
  fs::path staticFixtures(argv[3]);need(staticFixtures.is_absolute(),"static fixture directory must be absolute");
 for(auto name:{L"common.tar",L"payload.txt.gz",L"payload.txt.bz2",L"payload.txt.xz"}){std::vector<Entry> entries;auto source=staticFixtures/name;r=List(source.wstring(),options,entries);std::wcout<<L"List "<<name<<L": "<<r.message<<L"\n";need(r.status==Status::Complete&&entries.size()==1,"common format listing");auto decoded=root/(std::wstring(L"common-")+name);r=Extract(source.wstring(),decoded.wstring(),options);std::wcout<<L"Extract "<<name<<L": "<<r.message<<L"\n";need(r.status==Status::Complete&&read(decoded/L"payload.txt")==read(staticFixtures/L"payload.txt"),"common format independent fixture decode");}
 {auto decoded=root/L"RAR5 stored";r=Extract((staticFixtures/L"test_read_format_rar5_stored.rar").wstring(),decoded.wstring(),options);std::wcout<<L"RAR5: "<<r.message<<L"\n";need(r.status==Status::Complete&&read(decoded/L"helloworld.txt")=="hello libarchive test suite!\n","RAR5 independent fixture decode");}
  {auto decoded=root/L"RAR multi LZSS";r=Extract((staticFixtures/L"test_read_format_rar_multi_lzss_blocks.rar").wstring(),decoded.wstring(),options);std::wcout<<L"RAR: "<<r.message<<L"\n";need(r.status==Status::Complete,"RAR compressed independent fixture decode");auto decodedData=read(decoded/L"multi_lzss_blocks_test.txt");const std::string suffix="-bottom: 0in\"><BR>\n</P>\n</BODY>\n</HTML>";need(decodedData.size()==20131111&&decodedData.size()>=suffix.size()&&decodedData.compare(decodedData.size()-suffix.size(),suffix.size(),suffix)==0,"RAR fixture expected byte count and reference suffix");}
 for(auto name:{L"test_read_format_rar.rar",L"test_read_format_rar_compress_normal.rar"}){auto decoded=root/(std::wstring(L"unsafe-")+name);std::vector<Entry> entries;r=List((staticFixtures/name).wstring(),options,entries);std::wcout<<L"Unsafe RAR list: "<<r.message<<L"\n";need(r.status==Status::Failed,"RAR symlinks rejected at preflight");r=Extract((staticFixtures/name).wstring(),decoded.wstring(),options);need(r.status==Status::Failed&&!fs::exists(decoded),"unsafe RAR creates no destination");}
 std::cout<<"PASS all archive engine fixture checks\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}}









