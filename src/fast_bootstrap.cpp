// Native component bootstrap: prepare only the selected architecture and requested tools. Built with FAST_SETUP
// or FAST_UNINSTALL it is also Waymark Setup and its uninstaller (waymark_setup.hpp). Its window and dialogs come
// from bootstrap_ui.hpp (suite palette, fonts and progress card).
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <shellapi.h>
#include <commctrl.h>
#include <wincrypt.h>
#include <string>
#include <vector>
#include <cstdio>
#include "architecture.hpp"
#include "runtime_home.hpp"
#include "waymark_local.hpp"
#include "install_plan.hpp"
#include "bootstrap_ui.hpp"
#include "packed_runtime.hpp"
#include "checked_tool_launch.hpp"
#if defined(FAST_SETUP)||defined(FAST_UNINSTALL)||defined(FAST_UI_TEST)||defined(FAST_UI_PREVIEW)
#pragma warning(disable:4505) // Setup and its uninstaller do not use the launcher start-up path
#endif
#pragma comment(lib,"setupapi.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"comctl32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")
struct PayloadFile {const wchar_t* name;const wchar_t* digest;unsigned long long size;unsigned group,arch;};
struct PayloadCab {unsigned resource;const wchar_t* title;};
#if defined(FAST_FILES)
#include "files_payload.hpp"
#else
#include "fast_payload.hpp"
#endif
static constexpr unsigned homeMask=8, toolsMask=3, coreMask=homeMask|toolsMask;
static constexpr bool hasHomeCab=sizeof(payloadCabs)/sizeof(payloadCabs[0])>3;
static runtime_home::StartupTiming timing;
static bool canceled=false,headless=false,shown=false,noLaunch=false,wantWindow=false;static ULONGLONG started=0,showAfter=180;
static unsigned mask=3,native=0;static bool allArchitectures=false;
static bool fullCheck=false,setupFilter=false; // --repair hashes everything; Setup excludes retired vendor files
static runtime_home::Stamp stamp;static std::wstring stampRoot;
static std::wstring Parent(const std::wstring&p){return p.substr(0,p.find_last_of(L"\\/"));}
static bool SafeRelative(const std::wstring&p){return install_plan::safeRelative(p);}
static bool Directory(const std::wstring&p){DWORD a=GetFileAttributesW(p.c_str());if(a!=INVALID_FILE_ATTRIBUTES)return (a&FILE_ATTRIBUTE_DIRECTORY)&&!(a&FILE_ATTRIBUTE_REPARSE_POINT);auto parent=Parent(p);return parent!=p&&Directory(parent)&&CreateDirectoryW(p.c_str(),nullptr);}
static bool SafeTree(const std::wstring&root,const wchar_t*relative){return install_plan::safeTree(root,relative);}
static bool Selected(const PayloadFile&f){return (mask&(1u<<f.group))&&(allArchitectures||!f.arch||f.arch==native)&&!(setupFilter&&install_plan::retiredVendorPath(f.name));}
// Home's small cabinet usually finishes before a startup card could earn its
// initial layout and paint. Keep the shorter threshold for explicit tool waits.
static void ShowStartup(){if(shown||bootui::window)return;const auto paint=timing.clock();bootui::create(L"Waymark - Startup",L"Opening your tools",L"Getting the selected tools ready for this computer.");bootui::show();shown=true;timing.record(L"startup card",paint);}
static bool Pump(){MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}if(bootui::closeRequested)canceled=true;if(wantWindow&&!shown&&GetTickCount64()-started>showAfter)ShowStartup();return !canceled;}
static void Preparing(bool immediately=false,ULONGLONG delay=180){started=GetTickCount64();showAfter=delay;wantWindow=!headless;shown=false;bootui::closeRequested=false;bootui::job=progress_card::Card();bootui::job.permille=0;bootui::job.title=L"Checking the selected application...";if(immediately&&wantWindow)ShowStartup();}
static void Finish(){wantWindow=false;bootui::destroy();}
static void Text(const std::wstring&s){bootui::say(s);Pump();}
static void Error(const wchar_t*what,const wchar_t*why){if(!headless)bootui::notice(what,why);}
static bool Digest(HANDLE f,runtime_home::Fact&out){BY_HANDLE_FILE_INFORMATION meta{};bool ok=GetFileInformationByHandle(f,&meta)&&!(meta.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));HCRYPTPROV provider=0;HCRYPTHASH hash=0;ok=ok&&CryptAcquireContextW(&provider,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT)&&CryptCreateHash(provider,CALG_SHA_256,0,0,&hash);BYTE data[262144];DWORD n=0;while(ok){if(!Pump()||!ReadFile(f,data,sizeof(data),&n,nullptr)){ok=false;break;}if(!n)break;ok=CryptHashData(hash,data,n,0)!=FALSE;}BYTE bytes[32];DWORD size=32;if(ok)ok=CryptGetHashParam(hash,HP_HASHVAL,bytes,&size,0)!=FALSE&&size==32;if(ok){
  out.size=(ULONGLONG(meta.nFileSizeHigh)<<32)|meta.nFileSizeLow;
  out.written=(ULONGLONG(meta.ftLastWriteTime.dwHighDateTime)<<32)|meta.ftLastWriteTime.dwLowDateTime;
  out.digest.clear();
  for(BYTE b:bytes){out.digest+=L"0123456789abcdef"[b>>4];out.digest+=L"0123456789abcdef"[b&15];}
 }if(hash)CryptDestroyHash(hash);if(provider)CryptReleaseContext(provider,0);return ok;}
static bool Digest(const std::wstring&p,runtime_home::Fact&out){
 secure_launch::Handle file(CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                                        FILE_FLAG_SEQUENTIAL_SCAN|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
 return file&&Digest(file.value,out);
}
static bool MatchesManifest(HANDLE file,const PayloadFile& expected){
 runtime_home::Fact fact;
 return Digest(file,fact)&&fact.size==expected.size&&fact.digest==expected.digest;
}
static size_t Count(){return sizeof(payloadFiles)/sizeof(payloadFiles[0]);}
struct State {
 std::wstring root;
 std::vector<bool> ready,seen;
 runtime_home::Stamp checked;
 unsigned group=0;
 size_t extracting=0;
 ULONGLONG fileStarted=0,total=0,done=0;
 bool stopped=false,invalid=false;
};
static void Advance(State&s,unsigned long long bytes){s.done+=bytes;bootui::progress(s.total?std::min(990,int(s.done*1000/s.total)):0);Pump();}
// A file whose size and time still match the stamp is trusted without hashing; anything else is hashed, and a file
// that is damaged or from another version is removed so it is unpacked again from this program's own payload.
static bool Inspect(State&s){s.ready.assign(Count(),false);s.seen.assign(Count(),false);for(const auto&f:payloadFiles)if(Selected(f))s.total+=f.size;Text(L"Checking the selected application...");
 if(stampRoot!=s.root){stamp=fullCheck?runtime_home::Stamp{}:runtime_home::readStamp(s.root);stampRoot=s.root;}
 for(size_t i=0;i<Count();++i){const auto&f=payloadFiles[i];if(!Selected(f))continue;if(!SafeTree(s.root,f.name))return false;auto path=s.root+L"\\"+f.name;DWORD a=GetFileAttributesW(path.c_str());if(a==INVALID_FILE_ATTRIBUTES){DWORD e=GetLastError();if(e!=ERROR_FILE_NOT_FOUND&&e!=ERROR_PATH_NOT_FOUND)return false;continue;}
  if(runtime_home::trusted(stamp,s.root,f.name,f.digest)){s.ready[i]=true;Advance(s,f.size);continue;}
  const auto hashing=timing.clock();runtime_home::Fact fact;
  const bool matches=Digest(path,fact)&&fact.digest==f.digest;
  timing.record(L"verify existing",hashing,f.name);
  if(matches){s.ready[i]=true;s.checked.emplace(f.name,std::move(fact));Advance(s,f.size);continue;}
  if(canceled)return false;SetFileAttributesW(path.c_str(),FILE_ATTRIBUTE_NORMAL);if(!DeleteFileW(path.c_str()))return false;}
 return !canceled;}
// Every ready file is recorded, so the next start compares sizes and times instead of hashing the whole runtime.
static bool Remember(const State&s){
 if(s.checked.empty())return true;
 auto merged=runtime_home::readStamp(s.root);
 for(const auto& file:s.checked){
  runtime_home::Fact current;
  if(!runtime_home::facts(s.root+L"\\"+file.first,current)||current.size!=file.second.size||current.written!=file.second.written)return false;
  merged[file.first]=file.second;
 }
 if(!runtime_home::writeStamp(s.root,merged))return false;
 stamp=std::move(merged);stampRoot=s.root;return true;
}
static bool Complete(const State&s,unsigned group){for(size_t i=0;i<Count();++i)if(payloadFiles[i].group==group&&Selected(payloadFiles[i])&&!s.ready[i])return false;return true;}
static UINT CALLBACK Cabinet(PVOID context,UINT notification,UINT_PTR p1,UINT_PTR){
 auto&s=*(State*)context;if(!Pump())return notification==SPFILENOTIFY_FILEINCABINET?FILEOP_ABORT:ERROR_CANCELLED;
 if(notification==SPFILENOTIFY_FILEINCABINET){auto f=(FILE_IN_CABINET_INFO_W*)p1;size_t found=Count();for(size_t i=0;i<Count();++i)if(f->NameInCabinet==std::wstring(payloadFiles[i].name)){found=i;break;}
  if(found==Count()||s.seen[found]||payloadFiles[found].group!=s.group||f->FileSize!=payloadFiles[found].size||!SafeRelative(f->NameInCabinet)){s.invalid=true;return FILEOP_ABORT;}s.seen[found]=true;
  if(!Selected(payloadFiles[found])||s.ready[found])return FILEOP_SKIP;
  auto full=s.root+L"\\"+f->NameInCabinet;if(full.size()>=MAX_PATH||!SafeTree(s.root,f->NameInCabinet)||!Directory(Parent(full))||GetFileAttributesW(full.c_str())!=INVALID_FILE_ATTRIBUTES){s.invalid=true;return FILEOP_ABORT;}
  wcscpy_s(f->FullTargetName,full.c_str());s.extracting=found;s.fileStarted=timing.clock();return FILEOP_DOIT;
 }
 if(notification==SPFILENOTIFY_FILEEXTRACTED){
  auto f=(FILEPATHS_W*)p1;
  const auto& entry=payloadFiles[s.extracting];
  timing.record(L"extract file",s.fileStarted,entry.name);
  if(f->Win32Error){s.invalid=true;return f->Win32Error;}
  const auto path=s.root+L"\\"+entry.name;
  if(path!=f->Target){s.invalid=true;return ERROR_INVALID_DATA;}
  const auto hashing=timing.clock();runtime_home::Fact fact;
  const bool matches=Digest(path,fact)&&fact.digest==entry.digest;
  timing.record(L"verify extracted",hashing,entry.name);
  if(!matches){s.invalid=true;return ERROR_INVALID_DATA;}
  s.ready[s.extracting]=true;
  s.checked.emplace(entry.name,std::move(fact));
  Advance(s,entry.size);
  if(!allArchitectures&&Complete(s,s.group)){s.stopped=true;return ERROR_CANCELLED;}
  return NO_ERROR;
 }
 if(notification==SPFILENOTIFY_NEEDNEWCABINET){s.invalid=true;return ERROR_INVALID_DATA;}return NO_ERROR;
}
// Cabinets left by a crashed earlier run; callers hold the payload mutex or use a new folder.
static void RemoveStaleCabinets(const std::wstring&root){WIN32_FIND_DATAW d;HANDLE f=FindFirstFileW((root+L"\\.waymark-component-*.cab").c_str(),&d);if(f==INVALID_HANDLE_VALUE)return;do{if(!(d.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))DeleteFileW((root+L"\\"+d.cFileName).c_str());}while(FindNextFileW(f,&d));FindClose(f);}
static bool Extract(State&s){RemoveStaleCabinets(s.root);if(!Directory(s.root))return false;timing.open(s.root);HMODULE module=GetModuleHandleW(nullptr);bool external=false;
#ifdef COMPACT_EXTERNAL_PAYLOAD
 wchar_t p[32768];if(!GetModuleFileNameW(nullptr,p,32768))return false;auto host=Parent(p)+L"\\..\\Waymark.exe";module=LoadLibraryExW(host.c_str(),nullptr,LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE);if(!module)return false;external=true;
#endif
 bool ok=true;for(unsigned group=0;group<sizeof(payloadCabs)/sizeof(payloadCabs[0])&&ok;++group){if(!(mask&(1u<<group))||Complete(s,group))continue;s.group=group;s.stopped=false;s.invalid=false;Text(std::wstring(L"Preparing ")+payloadCabs[group].title+L" for this computer...");
  HRSRC r=FindResourceW(module,MAKEINTRESOURCEW(payloadCabs[group].resource),RT_RCDATA);DWORD length=r?SizeofResource(module,r):0;auto data=r?LockResource(LoadResource(module,r)):nullptr;if(!data||!length){ok=false;break;}
  const auto writing=timing.clock();
  auto cab=s.root+L"\\.waymark-component-"+std::to_wstring(group)+L"-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".cab"; /* Unique: a crash must not leave a name that blocks later launches. */HANDLE file=CreateFileW(cab.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY,nullptr);if(file==INVALID_HANDLE_VALUE){ok=false;break;}
  DWORD at=0;while(at<length&&ok){DWORD part=(length-at)>1048576?1048576:length-at,wrote=0;ok=Pump()&&WriteFile(file,(BYTE*)data+at,part,&wrote,nullptr)&&wrote==part;at+=wrote;}CloseHandle(file);
  timing.record(L"write cabinet",writing,payloadCabs[group].title);
  if(ok){
   const auto unpacking=timing.clock();
   const BOOL result=SetupIterateCabinetW(cab.c_str(),0,Cabinet,&s);
   timing.record(L"iterate cabinet",unpacking,payloadCabs[group].title);
   ok=(result||s.stopped)&&!s.invalid&&!canceled&&Complete(s,group);
  }
  DeleteFileW(cab.c_str()); // Only this invocation's temporary cabinet is removed.
 }if(external)FreeLibrary(module);return ok&&!canceled;
}
static bool Start(const std::wstring&path,const std::wstring&args,const wchar_t*target,
                   const std::wstring&fallback){
 const auto expected=std::find_if(std::begin(payloadFiles),std::end(payloadFiles),[&](const PayloadFile& entry){
  return Selected(entry)&&!wcscmp(entry.name,target);
 });
 std::vector<secure_launch::Pin> held;
 const auto pin=[&](const std::wstring& file,const PayloadFile& entry){
  secure_launch::Pin pinned;
  if(pinned.open(file)&&MatchesManifest(pinned.file.value,entry)){held.push_back(std::move(pinned));return true;}
  SetLastError(ERROR_INVALID_IMAGE_HASH);
  return false;
 };
 if(expected==std::end(payloadFiles)||!pin(path,*expected)){
  SetLastError(ERROR_INVALID_IMAGE_HASH);
  return false;
 }
 const auto image=held.front().path;
 const auto dir=Parent(image);
 const auto relativeDir=Parent(target);
 const auto root=path.substr(0,path.size()-wcslen(target)-1);
 for(const auto& entry:payloadFiles){
  const std::wstring name=entry.name;
  const bool sibling=Parent(name)==relativeDir;
  const bool library=name.size()>4&&!_wcsicmp(name.c_str()+name.size()-4,L".dll");
  const bool worker=relativeDir.find(L"\\Processes")!=std::wstring::npos&&
      name.find(relativeDir+L"\\WaymarkProcessEnv-")==0;
  if(Selected(entry)&&((sibling&&library)||worker)&&!pin(root+L"\\"+name,entry))return false;
 }
 const DWORD error=secure_launch::create(image,args);
 if(!error)return true;
 SetLastError(error);
#if defined(COMPACT_TEST)
 (void)fallback;
 return false;
#else
 if(error!=ERROR_ELEVATION_REQUIRED||wcscmp(target,DashboardRoute(DetectArchitecture(GetProcAddress,GetModuleHandleW))))return false;
 SHELLEXECUTEINFOW sh{sizeof(sh)};sh.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;sh.lpVerb=L"runas";sh.lpFile=image.c_str();sh.lpParameters=fallback.empty()?nullptr:fallback.c_str();sh.lpDirectory=dir.c_str();sh.nShow=SW_SHOWNORMAL;
 const bool ok=ShellExecuteExW(&sh)!=FALSE&&sh.hProcess!=nullptr;if(sh.hProcess)CloseHandle(sh.hProcess);return ok;
#endif
}
// "Remove Waymark from this PC" (Preferences, portable edition): waits for WaymarkSupport.exe, which started it, to end,
// confirms (and asks to close any Waymark window still open), then deletes the active cache, Waymark's settings file and its old registry settings. Reports and images saved
// in the technician's own folders are never touched. Files still in use are left and reported.
static int RemoveFromPc(const std::wstring&home,DWORD waitFor){if(waitFor){HANDLE p=OpenProcess(SYNCHRONIZE,FALSE,waitFor);if(p){WaitForSingleObject(p,30000);CloseHandle(p);}}
bool ask=true;
#ifdef COMPACT_TEST
 // The payload check never touches the real settings.
 ask=false;
#endif
 if(ask&&!bootui::confirm(L"Remove Waymark's copy from this PC?",(L"This deletes "+home+L" (the unpacked tools, logs, WDIAG results and settings) and Waymark's settings.\n\nReports and images you saved in your own folders are kept.").c_str(),L"Remove"))return 6;
 while(runtime_home::inUse(home))if(!ask||!bootui::confirm(L"Close every Waymark window first",L"Waymark Home or another Waymark tool is still open. Close them, then choose Try again. Nothing has been removed yet.",L"Try again"))return 7;
 const size_t failed=runtime_home::removeTree(home);
 if(!failed){
#ifdef COMPACT_TEST
  RegDeleteTreeW(HKEY_CURRENT_USER,L"Software\\Waymark\\RemoveTest");
#else
  waymark_local::removeSettings();
#endif
 }
 if(ask){if(failed)bootui::notice(L"Some Waymark files are still in use",L"They were not removed. Close every Waymark tool, then choose Remove from this PC again.");else bootui::notice(L"Waymark was removed from this PC",L"Reports and images saved in your own folders are kept.",TD_INFORMATION_ICON);}
 return failed?7:0;}
#if !defined(FAST_FILES) && !defined(COMPACT_EXTERNAL_PAYLOAD) && !defined(FAST_SETUP) && !defined(FAST_UNINSTALL) && !defined(FAST_UI_TEST) && !defined(FAST_UI_PREVIEW)
static constexpr std::string_view sealMagic="WAYMARK-BOOTSTRAP-SEAL-20261206";
static const volatile char bootstrapSeal[256]="WAYMARK-BOOTSTRAP-SEAL-20261206";
static bool MatchesBootstrap(HANDLE file){
 std::string expected(sizeof(bootstrapSeal),'\0');
 for(size_t i=0;i<expected.size();++i)expected[i]=bootstrapSeal[i];
 if(expected.compare(0,sealMagic.size(),sealMagic)!=0)return false;
 DWORD layout[4]{};  // Unsigned image length, checksum, security directory and seal offsets.
 memcpy(layout,expected.data()+sealMagic.size()+1,sizeof(layout));
 const auto [length,checksum,certificate,seal]=layout;
 LARGE_INTEGER size{};
 if(!length||!GetFileSizeEx(file,&size)||size.QuadPart<length||size.QuadPart>length+16ll*1024*1024)return false;
 auto readAt=[&](DWORD offset,void* buffer,DWORD bytes){
  LARGE_INTEGER position{};
  position.QuadPart=offset;
  DWORD read=0;
  return SetFilePointerEx(file,position,nullptr,FILE_BEGIN)&&ReadFile(file,buffer,bytes,&read,nullptr)&&read==bytes;
 };
 DWORD cert[2]{};
 if(!readAt(certificate,cert,sizeof(cert)))return false;
 if(size.QuadPart==length){
  if(cert[0]||cert[1])return false;
 }else if(cert[0]!=((static_cast<ULONGLONG>(length)+7)&~7ull)||!cert[1]||
          static_cast<ULONGLONG>(cert[0])+cert[1]!=static_cast<ULONGLONG>(size.QuadPart))return false;
 std::string found(expected.size(),'\0');
 if(!readAt(seal,found.data(),static_cast<DWORD>(found.size()))||found!=expected)return false;
 const auto digest=expected.substr(sealMagic.size()+1+sizeof(layout),64);
 return secure_launch::sha256Ranges(file,length,{{checksum,4},{certificate,8},{seal,sizeof(bootstrapSeal)}})
        ==std::wstring(digest.begin(),digest.end());
}
#endif

static bool AllowedRoot(const std::wstring&root,const std::wstring&base){if(root!=base&&root.rfind(base+L"-",0)!=0)return false;if(Parent(root)!=Parent(base))return false;wchar_t full[32768];DWORD n=GetFullPathNameW(root.c_str(),32768,full,nullptr);return n&&n<32768&&root==full&&GetFileAttributesW(root.c_str())!=INVALID_FILE_ATTRIBUTES;}
static bool InspectTimed(State& state){
 if(install_plan::entry(state.root)==install_plan::Entry::Directory)timing.open(state.root);
 const auto begin=timing.clock();
 const bool ok=Inspect(state);
 timing.record(L"inspect",begin);
 return ok;
}
static bool ToolsReady(const std::wstring& root){
 for(const auto& file:payloadFiles){
  if(!(toolsMask&(1u<<file.group))||(!allArchitectures&&file.arch&&file.arch!=native))continue;
  if(!SafeTree(root,file.name)||!runtime_home::trusted(stamp,root,file.name,file.digest))return false;
 }
 return true;
}
static std::wstring RemovalHome(const std::wstring& runtime,const std::wstring&,
                                const std::wstring& local,const std::wstring& kind){
 if(runtime.size()>120||install_plan::entry(runtime)!=install_plan::Entry::Directory)return {};
 const auto home=Parent(runtime);
 if(install_plan::entry(home)!=install_plan::Entry::Directory)return {};
 if(local.empty()||home!=local+L"\\Waymark")return {};
 return AllowedRoot(runtime,home+L"\\"+kind)?home:L"";
}
static int Run(){
 auto architecture=DetectArchitecture(GetProcAddress,GetModuleHandleW);native=architecture==SuiteArchitecture::X86?1:architecture==SuiteArchitecture::X64?2:architecture==SuiteArchitecture::Arm64?3:0;if(!native)return 4;
 if(native==3){Error(L"Waymark runs on x64 and x86 Windows",L"This PC has an ARM processor. Waymark's tools are built for x64 and x86 Windows only.");return 4;}
 int count=0;auto args=CommandLineToArgvW(GetCommandLineW(),&count);if(!args)return 2;std::wstring mode,output,requested,testComponent,testArch;DWORD waitFor=0;
 for(int i=1;i<count;++i){std::wstring a=args[i];if(a==L"--files"||a==L"--toolkit"||a==L"--processes"||a==L"--prepare-network"||a==L"--prepare-tools"||a==L"--repair"||a==L"--remove-from-pc")mode=a;else if(a==L"--wait"&&i+1<count)waitFor=DWORD(_wtoi(args[++i]));else if(a==L"--extract-only"&&i+1<count)output=args[++i];else if(a==L"--runtime"&&i+1<count)requested=args[++i];
#ifdef COMPACT_TEST
 else if(a==L"--test-component"&&i+1<count)testComponent=args[++i];else if(a==L"--no-launch")noLaunch=true;else if(a==L"--test-arch"&&i+1<count)testArch=args[++i];
#endif
 }LocalFree(args);
 bool preparing=mode==L"--prepare-network"||mode==L"--prepare-tools"||mode==L"--repair";
 if((preparing&&requested.empty())||(!requested.empty()&&!preparing))return 2;
#if defined(FAST_FILES)
 if(preparing)return 2;mode=mode==L"--toolkit"?mode:L"--files";mask=1;
#else
 mask=mode==L"--files"||mode==L"--toolkit"?1:mode==L"--prepare-network"?4:coreMask;
#endif
#ifdef COMPACT_TEST
 headless=!GetEnvironmentVariableW(L"WAYMARK_TEST_PROGRESS",nullptr,0);
 if(testArch.empty()){
  wchar_t inherited[12]{};
  if(GetEnvironmentVariableW(L"WAYMARK_TEST_ARCH",inherited,_countof(inherited))<_countof(inherited))testArch=inherited;
 }
 if(!testArch.empty()){
  native=testArch==L"x86"?1:testArch==L"x64"?2:testArch==L"arm64"&&!output.empty()?3:0;
  if(!native)return 2;
  architecture=native==1?SuiteArchitecture::X86:native==2?SuiteArchitecture::X64:SuiteArchitecture::Arm64;
  SetEnvironmentVariableW(L"WAYMARK_TEST_ARCH",testArch.c_str());
 }
#endif
 if(!output.empty()){
  if(GetFileAttributesW(output.c_str())!=INVALID_FILE_ATTRIBUTES||output.size()>120)return 2;
  allArchitectures=true;mask=(1u<<(sizeof(payloadCabs)/sizeof(payloadCabs[0])))-1;
#ifdef COMPACT_TEST
  if(!testComponent.empty()){allArchitectures=false;mask=testComponent==L"files"?1:testComponent==L"core"?coreMask:testComponent==L"network"?4:0;if(!mask)return 2;}
#endif
  Preparing();State s{output};bool ok=Inspect(s)&&Extract(s);Finish();return ok?0:3;
 }
 wchar_t module[32768],local[MAX_PATH]{};
 const DWORD length=GetModuleFileNameW(nullptr,module,_countof(module));
 if(!length||length>=_countof(module))return 2;
 const DWORD localLength=GetEnvironmentVariableW(L"LOCALAPPDATA",local,_countof(local));
 if(localLength>=_countof(local))local[0]=0;

#if defined(FAST_FILES)
 const wchar_t*kind=L"Files-";
#else
 const wchar_t*kind=L"Runtime-";
#endif
 const auto exeDir=Parent(module), folder=std::wstring(kind)+payloadIdentity;
 if(mode==L"--remove-from-pc"){
  wchar_t active[32768]{};
  const DWORD size=GetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",active,_countof(active));
  if(size>=_countof(active))return 2;
  std::wstring runtime=active;
  if(!size){
   if(local[0])runtime=std::wstring(local)+L"\\Waymark\\"+folder;
  }
  const auto home=RemovalHome(runtime,exeDir,local,folder);
  if(home.empty()){Error(L"Waymark could not identify its portable cache",L"Reopen Waymark and try Remove from this PC again.");return 2;}
  return RemoveFromPc(home,waitFor);
 }
 if(mode==L"--prepare-tools"||mode==L"--prepare-network")headless=true;
 const auto choice=runtime_home::chooseCache(local,folder);
 const auto& base=choice.path;
 if(base.empty()){
  Error(L"Waymark could not open its portable cache",choice.reason.c_str());
  return 2;
 }
 std::wstring root=requested.empty()?base:requested;bool optional=!requested.empty();
 if(root.size()>120||(optional&&!AllowedRoot(root,base))){
  const auto reason=(root.size()>120?L"The cache path exceeds the supported length: ":
                                    L"The requested runtime is outside the portable cache: ")+root;
  Error(L"Waymark could not open its portable cache",reason.c_str());
  return 2;
 }
 const bool progressive=hasHomeCab&&mode.empty()&&!noLaunch;
 Preparing(false,progressive?400:180);
 auto mutexName=std::wstring(L"Local\\WaymarkFast-")+payloadIdentity;
 HANDLE mutex=CreateMutexW(nullptr,FALSE,mutexName.c_str());
 if(!mutex){Finish();return 2;}
 DWORD wait=WaitForSingleObject(mutex,0);
 if(wait==WAIT_TIMEOUT){
  bootui::job.permille=-1;
  bootui::job.indeterminate=true;
  Text(L"Waiting for Waymark to finish preparing its tools...");
  while(wait==WAIT_TIMEOUT&&Pump()){
   bootui::job.sweep=int((GetTickCount64()-started)%1000);
   bootui::refresh();
   wait=WaitForSingleObject(mutex,32);
  }
  bootui::job.indeterminate=false;
  bootui::progress(0);
 }
 if(wait!=WAIT_OBJECT_0&&wait!=WAIT_ABANDONED){CloseHandle(mutex);Finish();return 2;}
 const auto unlock=[&]{ReleaseMutex(mutex);CloseHandle(mutex);};
 if(optional)mask|=coreMask; // optional components still check and repair the installed core
 if(mode==L"--repair"){
  fullCheck=true;
  for(const auto& f:payloadFiles)if(f.group==2&&(!f.arch||f.arch==native)&&GetFileAttributesW((root+L"\\"+f.name).c_str())!=INVALID_FILE_ATTRIBUTES){mask|=4;break;}
 }
 if(progressive)mask=homeMask;
 secure_launch::DirectoryChain cache;
 const auto hold=[&]{
#ifdef COMPACT_TEST
  return Directory(root)&&cache.open(root);
#else
  return root.size()<=120&&runtime_home::holdCache(root,cache);
#endif
 };
 if(!hold()){
  unlock();Finish();
  const auto reason=L"The portable cache is unsafe or unavailable: "+root;
  Error(L"Waymark could not open its portable cache",reason.c_str());
  return 2;
 }
 State s{root};bool valid=InspectTimed(s);
 if(!valid&&!optional&&!canceled){
  root=base+L"-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
  s=State{root};
  valid=hold()&&InspectTimed(s);
 } // a file that cannot be replaced (in use): a fresh folder
 const bool ready=valid&&Extract(s)&&Remember(s);
 if(ready)bootui::progress(1000);
 Finish();
 if(!ready){unlock();if(!canceled)Error(L"Waymark could not prepare its tools",L"These portable tools could not be prepared or verified. Check the free space on this drive and reopen Waymark.");return 3;}
 if(install_plan::entry(root)==install_plan::Entry::Directory){timing.open(root);timing.record(L"initial files ready",timing.start);}
#ifndef COMPACT_TEST
#if !defined(FAST_FILES) && !defined(COMPACT_EXTERNAL_PAYLOAD) && !defined(FAST_SETUP) && !defined(FAST_UNINSTALL) && !defined(FAST_UI_TEST) && !defined(FAST_UI_PREVIEW)
 if(!optional){
  const auto callback=root+L"\\.waymark-maintenance.exe";
  const auto verified=[&] {
   secure_launch::Pin maintenance;
   return maintenance.open(callback)&&MatchesBootstrap(maintenance.file.value);
  };
  if(!verified()){
   secure_launch::Pin source;
   if(!source.open(module)||!MatchesBootstrap(source.file.value)||
      !CopyFileW(source.path.c_str(),callback.c_str(),TRUE)||!verified()){
    unlock();Error(L"Waymark could not prepare its tools",L"The protected maintenance component could not be verified. Reopen a trusted copy of Waymark.");
    return 3;
   }
  }
 }
#endif
#endif
 if(!progressive)unlock();
 if(mode==L"--repair"&&!headless)bootui::notice(L"The files in the current Waymark cache passed verification",nullptr,TD_INFORMATION_ICON);
 if(optional)return 0;
#ifdef COMPACT_TEST
 if(noLaunch){runtime_home::sweepOld(Parent(base),kind,folder);return 0;}
#endif
 const bool pending=progressive&&!ToolsReady(root);
#if defined(FAST_FILES)
 SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",nullptr);
 SetEnvironmentVariableW(L"WAYMARK_FILE_OWNER",module);
 SetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",root.c_str());
 SetEnvironmentVariableW(L"WAYMARK_EDITION",L"Files");
#else
 SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",module);SetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",root.c_str());
 SetEnvironmentVariableW(L"WAYMARK_EDITION",L"Packed");
#endif
 unsigned route=mode==L"--files"?5:mode==L"--toolkit"?6:mode==L"--processes"?9:0;
 auto target=PayloadRoute(architecture,route,payloadFiles);
 if(!target){if(progressive)unlock();Error(L"This tool is not available here",L"This component has no native build for this system.");return 4;}
 std::wstring parameters;
 if(route==6)parameters=L"--toolkit";
 if(pending){
  // Carry the pending state even if the elevation broker replaces the environment.
  parameters=L"--pending-runtime \""+root+L"\"";
 }
 const auto launch=timing.clock();
 const auto fallback=route==0?packed_runtime::elevationArguments(parameters,root,module):parameters;
 const bool opened=Start(root+L"\\"+target,parameters,target,fallback);
 const auto launchError=opened?ERROR_SUCCESS:GetLastError();
 timing.record(L"launch",launch,target);
 bool finished=true;
 if(pending){
  mask=toolsMask;
  const auto background=timing.clock();
  timing.record(L"background start",background);
#ifdef COMPACT_TEST
  wchar_t hold[12]{};GetEnvironmentVariableW(L"WAYMARK_TEST_BACKGROUND_MS",hold,_countof(hold));
  Sleep(DWORD(std::clamp(_wtoi(hold),0,5000)));
#endif
  const bool lowPriority=SetPriorityClass(GetCurrentProcess(),PROCESS_MODE_BACKGROUND_BEGIN)!=FALSE;
  State tools{root};
  finished=InspectTimed(tools)&&Extract(tools)&&Remember(tools);
  if(lowPriority)SetPriorityClass(GetCurrentProcess(),PROCESS_MODE_BACKGROUND_END);
  timing.record(finished?L"background ready":L"background failed",background);
 }
 if(progressive)unlock();
 if(!opened&&launchError==ERROR_INVALID_IMAGE_HASH){
  const auto* slash=wcsrchr(target,L'\\');
  const auto warning=checked_tools::blocked(slash?slash+1:target);
  Error(L"Waymark blocked the selected tool",warning.c_str());
  return 5;
 }
 if(!opened){Error(L"The selected application could not start",L"Waymark prepared its tools, but Windows would not open the application. Try again, and approve administrator access if Windows asks.");return 5;}
 runtime_home::sweepOld(Parent(base),kind,folder); // the copy of an older build (once, after an update)
 return finished?0:3;
}
#if defined(FAST_SETUP)||defined(FAST_UNINSTALL)||defined(FAST_UI_TEST)
#include "waymark_setup.hpp" // FAST_UI_TEST: the window fixture (tests/bootstrap_ui_tests.cpp) supplies its own entry point
#elif defined(COMPACT_TEST)
int wmain(int argc,wchar_t**argv){
#if !defined(FAST_FILES) && !defined(COMPACT_EXTERNAL_PAYLOAD)
 if(argc==3&&!wcscmp(argv[1],L"--verify-bootstrap")){
  secure_launch::Pin file;
  return file.open(argv[2])&&MatchesBootstrap(file.file.value)?0:1;
 }
#endif
 if(argc==2&&wcscmp(argv[1],L"--self-test")==0){for(auto p:{L"",L"..\\x",L"C:\\x",L"\\x",L"Apps/x",L"Apps\\..\\x",L"Apps\\file.",L"Apps\\\\x"})if(SafeRelative(p))return 10;for(const auto&f:payloadFiles)if(!SafeRelative(f.name)||f.group>=sizeof(payloadCabs)/sizeof(payloadCabs[0])||f.arch>3)return 11;if(AllowedRoot(L"C:\\wrong",L"C:\\right"))return 12;std::puts("PASS: component manifest, native selection, path traversal and cache boundary policy.");return 0;}return Run();}
#else
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
#ifdef FAST_UI_PREVIEW
 Preparing(true);Text(L"Preparing core tools for this computer...");bootui::progress(550);while(Pump())MsgWaitForMultipleObjects(0,nullptr,FALSE,100,QS_ALLINPUT);Finish();return 0;
#else
 return Run();
#endif
}
#endif


