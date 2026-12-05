// The real backend runs on owned fixture files; only selected recovery calls fail.
#define NOMINMAX
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <stdexcept>
namespace recovery_fixture {
enum class Mode { None, Restore, DenyRecoveryOpen, DenyRecoveryRename, UnexpectedReplacement, DenyRollback, DenyZoneWrite };
inline Mode mode=Mode::None;
inline bool moved=false, denied=false, blockedRemoval=false;
inline unsigned renames=0;
inline void reset(Mode next){mode=next;moved=denied=blockedRemoval=false;renames=0;}
HANDLE WINAPI create(LPCWSTR path,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES security,DWORD creation,DWORD flags,HANDLE templateFile){
 const std::wstring p=path;if(mode==Mode::DenyRecoveryOpen&&moved&&!denied&&p.size()>=16&&p.substr(p.size()-16)==L"previous.archive"){denied=true;SetLastError(ERROR_ACCESS_DENIED);return INVALID_HANDLE_VALUE;}
 if(mode==Mode::DenyZoneWrite&&(access&GENERIC_WRITE)&&p.size()>=16&&p.substr(p.size()-16)==L":Zone.Identifier"){
  denied=true;SetLastError(ERROR_ACCESS_DENIED);return INVALID_HANDLE_VALUE;
 }
 return ::CreateFileW(path,access,share,security,creation,flags,templateFile);
}
BOOL WINAPI replace(LPCWSTR replaced,LPCWSTR replacement,LPCWSTR backup,DWORD flags,LPVOID exclude,LPVOID reserved){
 if(mode==Mode::None||mode==Mode::DenyRollback)return ::ReplaceFileW(replaced,replacement,backup,flags,exclude,reserved);
 if(!MoveFileExW(replaced,backup,0))return FALSE;if(mode==Mode::UnexpectedReplacement&&!CopyFileW(replacement,replaced,TRUE))return FALSE;moved=true;SetLastError(ERROR_UNABLE_TO_MOVE_REPLACEMENT_2);return FALSE;
}
BOOL WINAPI setInfo(HANDLE h,FILE_INFO_BY_HANDLE_CLASS kind,LPVOID info,DWORD size){
 if(mode==Mode::DenyRecoveryRename&&moved&&!denied&&kind==FileRenameInfo){denied=true;SetLastError(ERROR_ACCESS_DENIED);return FALSE;}
 if(mode==Mode::DenyRollback){if(kind==FileRenameInfo&&++renames==4){denied=true;SetLastError(ERROR_ACCESS_DENIED);return FALSE;}if(kind==FileDispositionInfo&&!blockedRemoval){blockedRemoval=true;SetLastError(ERROR_ACCESS_DENIED);return FALSE;}}
 return ::SetFileInformationByHandle(h,kind,info,size);
}
}
#define CreateFileW recovery_fixture::create
#define ReplaceFileW recovery_fixture::replace
#define SetFileInformationByHandle recovery_fixture::setInfo
#include "../src/archive_engine.cpp"
namespace fs=std::filesystem;
void need(bool b,const char* message){if(!b)throw std::runtime_error(message);}
void writeFixture(const fs::path& p,const std::string& bytes){std::ofstream f(p,std::ios::binary);f<<bytes;need(bool(f),"write owned fixture");}
std::string readFixture(const fs::path& p){std::ifstream f(p,std::ios::binary);need(bool(f),"read owned fixture");return std::string(std::istreambuf_iterator<char>(f),{});}
int wmain(int argc,wchar_t** argv){try{
 need(argc==3,"usage: archive_engine_recovery_tests absolute-owned-parent absolute-pinned-engine");fs::path parent(argv[1]);need(parent.is_absolute()&&parent.has_root_name()&&parent!=parent.root_path()&&fs::is_directory(parent),"existing absolute private parent required");parent=fs::path(L"\\\\?\\"+parent.lexically_normal().wstring());
 GUID id{};need(SUCCEEDED(CoCreateGuid(&id)),"fixture identity");wchar_t guid[40];StringFromGUID2(id,guid,40);const auto root=parent/(L"archive-recovery-test-"+std::wstring(guid));need(fs::create_directory(root),"unique owned fixture root");std::wcout<<L"Fixtures retained: "<<root.wstring()<<L"\n";
 using namespace archive_engine;namespace f=recovery_fixture;
 auto input=root/L"input.txt";writeFixture(input,"NEW CONTENT");Options options;options.enginePath=argv[2];options.replaceOutput=true;
 unsigned ordinal=0;for(auto mode:{f::Mode::Restore,f::Mode::DenyRecoveryOpen,f::Mode::DenyRecoveryRename,f::Mode::UnexpectedReplacement}){
  auto caseRoot=root/(L"replace-"+std::to_wstring(++ordinal));need(fs::create_directory(caseRoot),"case directory");auto dest=caseRoot/L"old.zip";writeFixture(dest,"ORIGINAL OUTPUT TO PRESERVE");f::reset(mode);auto r=Compress({input.wstring()},dest.wstring(),Format::Zip,options);need(f::moved,"partial replacement injected");
  if(mode==f::Mode::Restore){need(r.status==Status::Failed&&readFixture(dest)=="ORIGINAL OUTPUT TO PRESERVE","successful recovery preserves original bytes");}
  else {unsigned retained=0;for(auto& entry:fs::recursive_directory_iterator(caseRoot))if(entry.path().filename()==L"previous.archive"){++retained;need(readFixture(entry.path())=="ORIGINAL OUTPUT TO PRESERVE","retained recovery bytes");need(r.message.find(entry.path().parent_path().wstring())!=std::wstring::npos,"truthful recovery location");}need((f::denied||mode==f::Mode::UnexpectedReplacement)&&r.status==Status::Partial&&(fs::exists(dest)==(mode==f::Mode::UnexpectedReplacement))&&retained==1,"recovery failure retains sole original and reports Partial");}
 }
 f::reset(f::Mode::None);auto a=root/L"a.txt",b=root/L"b.txt",archive=root/L"rollback.zip";writeFixture(a,"NEW-A");writeFixture(b,"NEW-B");auto made=Compress({a.wstring(),b.wstring()},archive.wstring(),Format::Zip,options);need(made.status==Status::Complete,"rollback fixture archive");auto dest=root/L"rollback destination";need(fs::create_directory(dest),"rollback destination");writeFixture(dest/L"a.txt","OLD-A");writeFixture(dest/L"b.txt","OLD-B");options.collision=Collision::Replace;f::reset(f::Mode::DenyRollback);auto r=Extract(archive.wstring(),dest.wstring(),options);need(r.status==Status::Partial&&f::denied&&f::blockedRemoval,"rollback failure is Partial");bool originalRetained=false;for(auto& entry:fs::recursive_directory_iterator(root))if(entry.path().filename()==L"backup-0"){originalRetained=readFixture(entry.path())=="OLD-A";need(r.message.find(entry.path().parent_path().wstring())!=std::wstring::npos,"rollback recovery location");}need(originalRetained&&readFixture(dest/L"b.txt")=="OLD-B","failed rollback retains original backup and restores unaffected replacement");
 f::reset(f::Mode::None);
 writeFixture(archive.wstring()+L":Zone.Identifier","[ZoneTransfer]\r\nZoneId=3\r\n");
 const auto markedTarget=root/L"denied mark destination";
 f::reset(f::Mode::DenyZoneWrite);
 r=Extract(archive.wstring(),markedTarget.wstring(),options);
 need(f::denied&&r.status==Status::Failed&&!fs::exists(markedTarget)&&
      r.message.find(L"Cannot write the downloaded-file mark")!=std::wstring::npos,
      "zone write failure stops extraction before destination changes");
 f::reset(f::Mode::None);
 const auto inputTree=root/L"input tree",treeArchive=root/L"cancel.zip";
 fs::create_directories(inputTree/L"nested");writeFixture(inputTree/L"nested"/L"a.txt","A");writeFixture(inputTree/L"nested"/L"b.txt","B");
 need(Compress({inputTree.wstring()},treeArchive.wstring(),Format::Zip,options).status==Status::Complete,"nested cancellation archive");
 for(bool concurrentFile:{false,true}){
  const auto target=root/(concurrentFile?L"cancel with unrelated file":L"cancel new tree");
  unsigned installed=0;
  options.progress=[&](const Progress& p){
   if(p.phase!=Phase::Committing)return true;
   const auto directory=target/inputTree.filename()/L"nested";
   for(auto name:{L"a.txt",L"b.txt"})if(fs::exists(directory/name))++installed;
   if(!installed)return true;
   if(concurrentFile)writeFixture(directory/L"unrelated.txt","KEEP");
   return false;
  };
  r=Extract(treeArchive.wstring(),target.wstring(),options);
  if(installed!=1)std::wcerr<<L"Commit cancellation: "<<r.message<<L"\n";
  need(installed==1,"cancellation ran after the first file was installed");
  if(concurrentFile){
   const auto directory=target/inputTree.filename()/L"nested";
   need(r.status==Status::Partial&&r.message.find(L"rollback incomplete")!=std::wstring::npos&&readFixture(directory/L"unrelated.txt")=="KEEP"&&!fs::exists(directory/L"a.txt")&&!fs::exists(directory/L"b.txt"),"incomplete directory rollback retains unrelated files");
  }else need(r.status==Status::Cancelled&&!fs::exists(target),"cancellation rolls back newly created directories");
 }
 puts("PASS archive partial replacement restore/open/rename failures and incomplete extraction rollback preserve original bytes");return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}}

