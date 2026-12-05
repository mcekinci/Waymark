// Exercise the production launcher with simulated OS detection and process APIs.
#define ROOT_ENTRY
#define AUTO_ARCH_ENTRY
#define LAUNCH_PAYLOAD_TEST
#include <string>
#include <iostream>
#include <cstring>
#include "../src/launch_payload.cpp"

struct TestState{USHORT native=0x8664,process=0x014c,legacy=9;bool modern=true,modernOk=true,legacyApi=true;unsigned creates=0,messages=0,closes=0,modernCalls=0,legacyCalls=0;std::wstring app,line,directory,message;}test;
static unsigned scenarios=0;
static void Require(bool value,const char* why){if(!value){std::cerr<<"FAIL "<<why<<" case "<<scenarios<<"\n";std::exit(1);}}
BOOL WINAPI Probe(HANDLE process,USHORT* guest,USHORT* native){Require(process==reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-1)),"current-process pseudo handle");++test.modernCalls;*guest=test.process;*native=test.native;return test.modernOk;}
void WINAPI SystemInfo(LPSYSTEM_INFO info){++test.legacyCalls;info->wProcessorArchitecture=test.legacy;}
DWORD WINAPI ModuleName(HMODULE,wchar_t* out,DWORD limit){const wchar_t* path=L"C:\\Portable Déplacé 测试\\Waymark.exe";DWORD length=static_cast<DWORD>(wcslen(path));Require(length<limit,"module capacity");memcpy(out,path,(length+1)*sizeof(wchar_t));return length;}
DWORD WINAPI Attributes(LPCWSTR){return FILE_ATTRIBUTE_NORMAL;}
BOOL WINAPI Create(LPCWSTR app,LPWSTR line,LPSECURITY_ATTRIBUTES p,LPSECURITY_ATTRIBUTES t,BOOL inherit,DWORD flags,LPVOID environment,LPCWSTR directory,LPSTARTUPINFOW si,LPPROCESS_INFORMATION pi){
 Require(!p&&!t&&!inherit&&!flags&&!environment&&si->cb==sizeof(*si),"explicit process contract");++test.creates;test.app=app;test.line=line;test.directory=directory;pi->hProcess=reinterpret_cast<HANDLE>(11);pi->hThread=reinterpret_cast<HANDLE>(12);return TRUE;
}
BOOL WINAPI Close(HANDLE handle){Require(handle==reinterpret_cast<HANDLE>(11)||handle==reinterpret_cast<HANDLE>(12),"valid handles");++test.closes;return TRUE;}
int WINAPI Message(HWND,LPCWSTR text,LPCWSTR,UINT){++test.messages;test.message=text;return IDOK;}
HMODULE WINAPI Module(LPCWSTR name){return GetModuleHandleW(name);}
FARPROC WINAPI Resolve(HMODULE,LPCSTR name){
 if(!strcmp(name,"IsWow64Process2"))return test.modern?reinterpret_cast<FARPROC>(&Probe):nullptr;
 if(!strcmp(name,"GetNativeSystemInfo"))return test.legacyApi?reinterpret_cast<FARPROC>(&SystemInfo):nullptr;
 if(!strcmp(name,"GetModuleFileNameW"))return reinterpret_cast<FARPROC>(&ModuleName);
 if(!strcmp(name,"GetFileAttributesW"))return reinterpret_cast<FARPROC>(&Attributes);
 if(!strcmp(name,"CreateProcessW"))return reinterpret_cast<FARPROC>(&Create);
 if(!strcmp(name,"CloseHandle"))return reinterpret_cast<FARPROC>(&Close);
 if(!strcmp(name,"MessageBoxW"))return reinterpret_cast<FARPROC>(&Message);
 return GetProcAddress(GetModuleHandleW(L"kernel32.dll"),name);
}
int main(){
 struct File {const wchar_t* name;};
 const File oldFiles[]={{L"Apps\\Legacy\\X64\\Waymark.exe"},{L"Apps\\Legacy\\X86\\Waymark.exe"}};
 const File newFiles[]={{L"Apps\\Legacy\\X64\\WaymarkHome.exe"},{L"Apps\\Legacy\\X86\\WaymarkHome.exe"}};
 const File otherArch[]={{L"Apps\\Legacy\\X64\\WaymarkHome.exe"}};
 for(auto arch:{SuiteArchitecture::X64,SuiteArchitecture::X86}){
  Require(!wcscmp(PayloadRoute(arch,0,oldFiles),ArchitectureRoute(arch,0)),"old manifest retains legacy home");
  Require(!wcscmp(PayloadRoute(arch,0,newFiles),DashboardRoute(arch)),"new manifest opens native home");
  for(unsigned route:{5u,6u,8u}){
   const auto* expected=ArchitectureRoute(arch,route);
   const auto* selected=PayloadRoute(arch,route,newFiles);
   Require(expected?(selected&&!wcscmp(selected,expected)):!selected,"dashboard does not change tool routes");
  }
 }
 Require(!wcscmp(PayloadRoute(SuiteArchitecture::X86,0,otherArch),ArchitectureRoute(SuiteArchitecture::X86,0)),"other architecture's dashboard is ignored");
 Require(!PayloadRoute(SuiteArchitecture::Arm64,0,newFiles),"ARM64 was dropped and has no home route");
 Require(!PayloadRoute(SuiteArchitecture::Unknown,0,newFiles),"unknown architecture refused");
 const File processes[]={{L"Apps\\Legacy\\X64\\Processes\\WaymarkProcesses.exe"},
                         {L"Apps\\Legacy\\X86\\Processes\\WaymarkProcesses.exe"},
                         {L"Apps\\Legacy\\ARM64\\Processes\\WaymarkProcesses.exe"}};
 const SuiteArchitecture processArchitectures[]={SuiteArchitecture::X64,SuiteArchitecture::X86,SuiteArchitecture::Arm64};
 for(size_t i=0;i<3;++i){
  Require(PayloadRoute(processArchitectures[i],9,processes)==(processArchitectures[i]==SuiteArchitecture::Arm64?nullptr:processes[i].name),"Processes selects its native executable; ARM64 has none");
  Require(!PayloadRoute(processArchitectures[i],9,oldFiles),"Processes is absent from old payloads");
 }
 std::cout<<"PASS: production payload selector with old/new manifests, wrong architecture, ARM64, unknown and non-home routes\n";
 struct Case{USHORT native;unsigned route;const wchar_t* target;};
 const Case cases[]={
  {0x014c,0,L"Apps\\Legacy\\X86\\WaymarkHome.exe"},{0x014c,5,L"Apps\\Files\\X86\\WaymarkFileManager.exe"},{0x014c,6,L"Apps\\Files\\X86\\WaymarkFileManager.exe"},
  {0x8664,0,L"Apps\\Legacy\\X64\\WaymarkHome.exe"},{0x8664,5,L"Apps\\Files\\X64\\WaymarkFileManager.exe"},{0x8664,6,L"Apps\\Files\\X64\\WaymarkFileManager.exe"},
 };
 Require(!wcscmp(DashboardRoute(SuiteArchitecture::X64),L"Apps\\Legacy\\X64\\WaymarkHome.exe"),"new x64 dashboard route");
 Require(!wcscmp(DashboardRoute(SuiteArchitecture::X86),L"Apps\\Legacy\\X86\\WaymarkHome.exe"),"new x86 dashboard route");
 const File armHome[]={{L"Apps\\Legacy\\ARM64\\WaymarkHome.exe"}};
 Require(!PayloadRoute(SuiteArchitecture::Arm64,0,armHome),"ARM64 is refused even when a dashboard file is present");
 Require(!DashboardRoute(SuiteArchitecture::Unknown),"unknown architecture has no dashboard");
 Require(!ArchitectureRoute(SuiteArchitecture::X64,8)&&!ArchitectureRoute(SuiteArchitecture::X86,8),"retired route is unavailable");
 for(bool modern:{true,false})for(const auto& item:cases){
  test=TestState{};++scenarios;test.native=item.native;test.process=0x014c;test.modern=modern;test.legacy=item.native==0x014c?0:item.native==0x8664?9:12;
  Require(Launch(Resolve,Module,item.route,true),"route success");std::wstring expected=std::wstring(L"C:\\Portable Déplacé 测试\\")+item.target;
  Require(test.app==expected,"native architecture target, independent of process bitness");Require(test.line==L"\""+expected+L"\""+(item.route==6?L" --toolkit":L""),"mode and quoting");
  Require(test.directory==expected.substr(0,expected.find_last_of(L'\\')+1),"child working directory");Require(test.creates==1&&test.closes==2&&!test.messages,"launch and cleanup");Require(modern?test.modernCalls==1&&!test.legacyCalls:!test.modernCalls&&test.legacyCalls==1,"detection API selection");
 }
 for(unsigned failure=0;failure<6;++failure){
  test=TestState{};++scenarios;
  if(failure==0)test.native=0xffff;
  if(failure==1)test.modernOk=false;
  if(failure==2){test.modern=false;test.legacy=PROCESSOR_ARCHITECTURE_UNKNOWN;}
  if(failure==3){test.modern=false;test.legacyApi=false;}
  if(failure>=4)test.native=0xaa64;
  Require(!Launch(Resolve,Module,failure==4?8:0,true),"unsupported detection or ARM64 fails safely");Require(!test.creates&&test.messages==1,"no wrong-architecture child");
  if(failure==5)Require(test.message.find(L"ARM processor")!=std::wstring::npos,"ARM64 explains x64 and x86 only");
 }
 auto host=DetectArchitecture(GetProcAddress,GetModuleHandleW);Require(host!=SuiteArchitecture::Unknown,"real host detection");
 using NativeProbe=BOOL(WINAPI*)(HANDLE,USHORT*,USHORT*);auto native=reinterpret_cast<NativeProbe>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"IsWow64Process2"));USHORT guest=0,machine=0;
 if(native&&native(GetCurrentProcess(),&guest,&machine))std::cout<<"REAL_HOST process=0x"<<std::hex<<guest<<" native=0x"<<machine<<std::dec<<"\n";
 std::cout<<"PASS: "<<scenarios<<" auto-launcher detection/routing scenarios. Real host detection exercised by this x86 test executable; other architectures simulated.\n";
}
