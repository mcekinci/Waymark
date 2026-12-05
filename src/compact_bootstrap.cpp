// Native CAB bootstrap. Vendor applications remain unmodified external files.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "waymark_local.hpp"
#include <setupapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <wincrypt.h>
#include <string>
#include <vector>
#include <cstdio>
#include "architecture.hpp"
#include "bootstrap_ui.hpp"
#pragma comment(lib,"setupapi.lib")
#pragma comment(lib,"shell32.lib")
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"comctl32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")
#ifndef COMPACT_BRIDGE
struct PayloadFile {const wchar_t* name; const wchar_t* digest; unsigned long long size;};
#include "compact_payload.hpp"
#endif
static std::wstring Parent(const std::wstring& p){return p.substr(0,p.find_last_of(L"\\/"));}
static bool SafeRelative(const std::wstring& p){
 if(p.empty()||p.front()==L'\\'||p.front()==L'/'||p.find(L':')!=p.npos||p.find(L'/')!=p.npos)return false;
 size_t at=0;while(at<p.size()){size_t end=p.find(L'\\',at);auto part=p.substr(at,end==p.npos?p.npos:end-at);
  if(part.empty()||part==L"."||part==L".."||part.back()==L'.'||part.back()==L' ')return false;
  at=end==p.npos?p.size():end+1;
 }return p.back()!=L'\\';
}
static bool Directory(const std::wstring& path){
 DWORD a=GetFileAttributesW(path.c_str());if(a!=INVALID_FILE_ATTRIBUTES)return (a&FILE_ATTRIBUTE_DIRECTORY)&&!(a&FILE_ATTRIBUTE_REPARSE_POINT);
 auto parent=Parent(path);if(parent==path||!Directory(parent))return false;
 return CreateDirectoryW(path.c_str(),nullptr)!=FALSE;
}
static void Error(const wchar_t* what,const wchar_t* why){bootui::notice(what,why);}
static bool Start(const std::wstring& path,const wchar_t* args=nullptr){
 SHELLEXECUTEINFOW info={sizeof(info)};info.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC|SEE_MASK_FLAG_NO_UI;
 auto directory=Parent(path);info.lpFile=path.c_str();info.lpParameters=args;info.lpDirectory=directory.c_str();info.nShow=SW_SHOWNORMAL;
 bool ok=ShellExecuteExW(&info)!=FALSE;if(!ok&&GetLastError()==ERROR_ELEVATION_REQUIRED){info.lpVerb=L"runas";ok=ShellExecuteExW(&info)!=FALSE;}
 if(info.hProcess)CloseHandle(info.hProcess);return ok;
}
#ifndef COMPACT_BRIDGE
static bool canceled=false;
static bool Pump(){MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}if(bootui::closeRequested)canceled=true;return !canceled;}
static void Progress(unsigned done){bootui::progress(int(done*1000ull/(sizeof(payloadFiles)/sizeof(payloadFiles[0]))));}
static void ShowPreparation(){
 bootui::job=progress_card::Card();bootui::job.permille=0;bootui::job.title=L"Preparing portable tools...";
 bootui::create(L"Waymark - Startup",L"Opening your tools",L"Getting the portable tools ready for this computer.");bootui::show();
}
static bool Digest(const std::wstring& path,std::wstring& out){
 HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
 if(f==INVALID_HANDLE_VALUE)return false;BY_HANDLE_FILE_INFORMATION meta={};bool ok=GetFileInformationByHandle(f,&meta)&&!(meta.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
 HCRYPTPROV provider=0;HCRYPTHASH hash=0;
 ok=ok&&CryptAcquireContextW(&provider,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT)&&CryptCreateHash(provider,CALG_SHA_256,0,0,&hash);
 BYTE data[65536];DWORD n=0;
 while(ok){if(!ReadFile(f,data,sizeof(data),&n,nullptr)){ok=false;break;}if(!n)break;ok=CryptHashData(hash,data,n,0)!=FALSE;}
 BYTE result[32];DWORD size=sizeof(result);if(ok)ok=CryptGetHashParam(hash,HP_HASHVAL,result,&size,0)!=FALSE&&size==32;
 if(ok){const wchar_t* hex=L"0123456789abcdef";out.clear();for(BYTE b:result){out+=hex[b>>4];out+=hex[b&15];}}
 if(hash)CryptDestroyHash(hash);if(provider)CryptReleaseContext(provider,0);CloseHandle(f);return ok;
}
struct Extraction {std::wstring root;std::vector<bool> seen;unsigned completed=0;};
static bool Validate(const std::wstring& root){
 DWORD attributes=GetFileAttributesW(root.c_str());
 if(attributes==INVALID_FILE_ATTRIBUTES||!(attributes&FILE_ATTRIBUTE_DIRECTORY)||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
 bootui::say(L"Checking portable tools...");
 unsigned completed=0;
 for(const auto& file:payloadFiles){
  std::wstring actual;
  if(!Pump()||!Digest(root+L"\\"+file.name,actual)||actual!=file.digest)return false;
  Progress(++completed);
 }return true;
}
static UINT CALLBACK Cabinet(PVOID context,UINT notification,UINT_PTR p1,UINT_PTR){
 auto& state=*static_cast<Extraction*>(context);if(!Pump())return notification==SPFILENOTIFY_FILEINCABINET?FILEOP_ABORT:ERROR_CANCELLED;
 if(notification==SPFILENOTIFY_FILEINCABINET){
  auto file=reinterpret_cast<FILE_IN_CABINET_INFO_W*>(p1);std::wstring name=file->NameInCabinet;
  if(!SafeRelative(name))return FILEOP_ABORT;size_t found=state.seen.size();
  for(size_t i=0;i<state.seen.size();++i)if(name==payloadFiles[i].name){found=i;break;}
  if(found==state.seen.size()||state.seen[found]||file->FileSize!=payloadFiles[found].size)return FILEOP_ABORT;
  auto full=state.root+L"\\"+name;if(full.size()>=MAX_PATH||!Directory(Parent(full)))return FILEOP_ABORT;
  if(GetFileAttributesW(full.c_str())!=INVALID_FILE_ATTRIBUTES)return FILEOP_ABORT;
  wcscpy_s(file->FullTargetName,full.c_str());state.seen[found]=true;return FILEOP_DOIT;
 }
 if(notification==SPFILENOTIFY_FILEEXTRACTED){auto paths=reinterpret_cast<FILEPATHS_W*>(p1);if(paths->Win32Error)return paths->Win32Error;
  ++state.completed;Progress(state.completed);return NO_ERROR;}
 if(notification==SPFILENOTIFY_NEEDNEWCABINET)return ERROR_INVALID_DATA;
 return NO_ERROR;
}
// Cabinets left by a crashed earlier run; callers hold the payload mutex or use a new folder.
static void RemoveStaleCabinets(const std::wstring&root){WIN32_FIND_DATAW d;HANDLE f=FindFirstFileW((root+L"\\payload-*.cab").c_str(),&d);if(f==INVALID_HANDLE_VALUE)return;do{if(!(d.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))DeleteFileW((root+L"\\"+d.cFileName).c_str());}while(FindNextFileW(f,&d));FindClose(f);}
static bool Extract(const std::wstring& root){RemoveStaleCabinets(root);
 if(!Directory(root))return false;
 HMODULE self=GetModuleHandleW(nullptr);
#ifdef COMPACT_EXTERNAL_PAYLOAD
 wchar_t module[32768];if(!GetModuleFileNameW(nullptr,module,32768))return false;
 auto host=Parent(module)+L"\\..\\Waymark.exe";
 self=LoadLibraryExW(host.c_str(),nullptr,LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE);
 if(!self)return false;
#endif
 HRSRC resource=FindResourceW(self,MAKEINTRESOURCEW(200),RT_RCDATA);
 if(!resource)return false;DWORD length=SizeofResource(self,resource);auto data=LockResource(LoadResource(self,resource));if(!data||!length)return false;
 auto cab=root+L"\\payload-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".cab"; /* Unique: a crash must not leave a name that blocks later launches. */HANDLE f=CreateFileW(cab.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY,nullptr);if(f==INVALID_HANDLE_VALUE)return false;
 DWORD written=0;bool ok=WriteFile(f,data,length,&written,nullptr)&&written==length;CloseHandle(f);
 Extraction extraction{root,std::vector<bool>(sizeof(payloadFiles)/sizeof(payloadFiles[0]),false)};
 if(ok)ok=SetupIterateCabinetW(cab.c_str(),0,Cabinet,&extraction)!=FALSE;
 // Delete only the archive this invocation created; never recursively remove runtime/client data.
 DeleteFileW(cab.c_str());
 if(ok)ok=extraction.completed==extraction.seen.size();
 if(ok)ok=Validate(root);
 return ok;
}
#endif
static int Run(){
 int count=0;LPWSTR* args=CommandLineToArgvW(GetCommandLineW(),&count);if(!args)return 1;
 std::wstring mode=L"",exportRoot;
 for(int i=1;i<count;++i){if(wcscmp(args[i],L"--files")==0||wcscmp(args[i],L"--toolkit")==0)mode=args[i];
  else if(wcscmp(args[i],L"--extract-only")==0&&i+1<count)exportRoot=args[++i];}
 LocalFree(args);
#ifdef COMPACT_BRIDGE
 wchar_t module[32768];if(!GetModuleFileNameW(nullptr,module,32768))return 1;
 auto owner=Parent(module)+L"\\Waymark.exe";
 if(Start(owner,COMPACT_BRIDGE))return 0;
 Error(L"Waymark.exe could not be opened",L"This entry point could not open Waymark.exe. Keep all three EXEs together and approve administrator access when Windows asks.");return 1;
#else
 if(!exportRoot.empty()){
  // A named new directory is required; never merge into an existing folder.
  if(GetFileAttributesW(exportRoot.c_str())!=INVALID_FILE_ATTRIBUTES||exportRoot.size()>120){Error(L"Choose a new extraction folder",L"The folder must not exist yet, and its path must be 120 characters or shorter.");return 2;}
  ShowPreparation();bool ok=Extract(exportRoot);bootui::destroy();return ok?0:3;
 }
 const auto local=waymark_local::folder();
 if(local.empty())return 2;
 wchar_t unique[MAX_PATH]{};
 std::wstring runtime=local+L"\\Compact-"+payloadIdentity;
 if(runtime.size()>120){Error(L"The Waymark folder path is too long",L"Use a shorter local application data path before starting Waymark.");return 2;}
 ShowPreparation();
 std::wstring mutexName=std::wstring(L"Local\\WaymarkPayload-")+payloadIdentity;
 HANDLE mutex=CreateMutexW(nullptr,FALSE,mutexName.c_str());if(!mutex){bootui::destroy();return 2;}
 DWORD waited=WAIT_TIMEOUT;while(Pump()&&(waited=WaitForSingleObject(mutex,100))==WAIT_TIMEOUT){}
 if(canceled||(waited!=WAIT_OBJECT_0&&waited!=WAIT_ABANDONED)){CloseHandle(mutex);bootui::destroy();return 2;}
 bool ready=Validate(runtime);
 if(!ready&&!canceled){
  if(GetFileAttributesW(runtime.c_str())!=INVALID_FILE_ATTRIBUTES){
   // Preserve an altered or incomplete cache, which may contain user work.
   if(!GetTempFileNameW(local.c_str(),L"Wmk",0,unique)){ReleaseMutex(mutex);CloseHandle(mutex);bootui::destroy();return 2;}
   DeleteFileW(unique);runtime=unique;
  }
  bootui::say(L"Preparing portable tools...");bootui::progress(0);
  ready=Extract(runtime);
 }
 ReleaseMutex(mutex);CloseHandle(mutex);bootui::destroy();
 if(!ready){if(!canceled)Error(L"Waymark could not prepare its tools",L"Portable tools could not be prepared or verified. Check free space in local application data and extract the complete download again.");return 3;}
 unsigned route=mode==L"--files"?5:mode==L"--toolkit"?6:0;
 auto arch=DetectArchitecture(GetProcAddress,GetModuleHandleW);const wchar_t* relative=ArchitectureRoute(arch,route);
 if(!relative){Error(L"This tool is not available here",L"This component has no native build for this Windows architecture. WayFile is available on ARM64.");return 4;}
 const wchar_t* parameters=route==6?L"--toolkit":nullptr;
 if(!Start(runtime+L"\\"+relative,parameters)){Error(L"The selected application could not start",L"Administrator approval may be required. Try again and approve it if Windows asks.");return 5;}
 return 0;
#endif
}
#ifdef COMPACT_TEST
int wmain(int argc,wchar_t** argv){
 if(argc==2&&wcscmp(argv[1],L"--self-test")==0){
  const wchar_t* bad[]={L"",L"..\\escape.exe",L"C:\\bad",L"\\absolute",L"Apps/evil",L"Apps\\..\\bad",L"Apps\\file.",L"Apps\\file ",L"Apps\\\\file",L"Apps\\"};
  for(auto p:bad)if(SafeRelative(p))return 10;
  if(!SafeRelative(L"Apps\\Legacy\\X64\\Waymark.exe"))return 11;
  for(const auto& file:payloadFiles)if(!SafeRelative(file.name))return 12;
  if(ArchitectureRoute(SuiteArchitecture::Arm64,8)!=nullptr||ArchitectureRoute(SuiteArchitecture::Unknown,0)!=nullptr)return 13;
  std::puts("PASS: traversal/absolute-path rejection, expected payload names and unsupported architecture handling.");return 0;
 }return Run();
}
#else
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){return Run();}
#endif
