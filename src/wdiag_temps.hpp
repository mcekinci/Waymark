#pragma once
// Temperatures for WDIAG's Burn-in. Without a driver: drives (their own health log) and graphics cards that report one,
// read the way Task Manager reads them. The processor: through PawnIO, a signed driver that Waymark installs only when
// the technician agrees, from the unmodified setup shipped beside WDIAG ("This installer can be redistributed
// unmodified."). Only named reads are sent to it; there is no call that writes to the processor.
#include <windows.h>
#include <cmath>
#include <bcrypt.h>
#include <d3dkmthk.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
#include "drive_health.hpp"
#include "secure_launch.hpp"
#pragma comment(lib,"bcrypt.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"advapi32.lib")
namespace pawnio {
inline const wchar_t* gateName(){
#if defined(FACE_DIAGNOSTICS_UI_TEST) || defined(WAYMARK_FACE_ENGINE_TEST)
 static const auto name=L"Local\\Waymark WDIAG PawnIO fixture "+std::to_wstring(GetCurrentProcessId());
 return name.c_str();
#else
 return L"Local\\Waymark WDIAG PawnIO";
#endif
}
// Acquire and release on the same thread. A crashed WDIAG leaves an abandoned mutex that the next owner may take.
class Gate {
 HANDLE handle=nullptr;
public:
 Gate()=default;
 Gate(const Gate&)=delete;
 Gate& operator=(const Gate&)=delete;
 ~Gate(){release();}
 DWORD acquire(DWORD timeout){
  HANDLE mutex=CreateMutexW(nullptr,FALSE,gateName());if(!mutex)return WAIT_FAILED;
  const DWORD result=WaitForSingleObject(mutex,timeout);
  if(result==WAIT_OBJECT_0||result==WAIT_ABANDONED){handle=mutex;return WAIT_OBJECT_0;}
  CloseHandle(mutex);return result;}
 bool held()const{return handle!=nullptr;}
 void release(){if(handle){ReleaseMutex(handle);CloseHandle(handle);handle=nullptr;}}
};
// PawnIO_setup.exe 2.2.0 from github.com/namazso/PawnIO.Setup, as GitHub publishes it (checked 22 Nov 2026).
constexpr const char* SetupSha256="1f519a22e47187f70a1379a48ca604981c4fcf694f4e65b734aaa74a9fba3032";
constexpr const wchar_t* UninstallKey=L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PawnIO";
// The folder beside the running program that holds PawnIO_setup.exe and the modules (x64 only).
inline std::wstring folder(){wchar_t path[MAX_PATH*4]{};const DWORD n=GetModuleFileNameW(nullptr,path,DWORD(std::size(path)));if(!n||n>=std::size(path))return L"";
 std::wstring p(path,n);const auto cut=p.find_last_of(L'\\');return cut==std::wstring::npos?L"":p.substr(0,cut+1)+L"PawnIO\\";}
// A run of WDIAG that installed PawnIO without "keep" leaves this file until it has removed PawnIO again.
inline std::wstring marker(){wchar_t local[32768]{};const DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768);
 return n&&n<32768?std::wstring(local)+L"\\Waymark\\PawnIO\\remove-after-use.txt":L"";}
// Opened without write or delete sharing: while the handle is open, nobody can change, rename or replace the file.
inline HANDLE lockedRead(const std::wstring& path){return CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);}
inline std::string sha256(HANDLE file){
 BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;std::string hex;unsigned char digest[32];std::vector<unsigned char> buffer(1<<16);bool ok=false;
 if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0&&BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)==0){
  DWORD got=0;ok=true;while(ok&&ReadFile(file,buffer.data(),DWORD(buffer.size()),&got,nullptr)&&got)ok=BCryptHashData(hash,buffer.data(),got,0)==0;
  ok=ok&&BCryptFinishHash(hash,digest,32,0)==0;}
 if(hash)BCryptDestroyHash(hash);if(alg)BCryptCloseAlgorithmProvider(alg,0);
 if(ok)for(unsigned char b:digest){const char* digits="0123456789abcdef";hex+=digits[b>>4];hex+=digits[b&15];}
  return hex;}
inline std::string sha256(const std::wstring& path){HANDLE file=lockedRead(path);if(file==INVALID_HANDLE_VALUE)return {};auto hex=sha256(file);CloseHandle(file);return hex;}
// Replaceable for tests: is PawnIO installed, and run a command line, returning its exit code (or a Windows error).
inline std::function<bool()> present=[]{HKEY key=nullptr;
 if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,UninstallKey,0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&key))return false;
 const bool found=RegQueryValueExW(key,L"DisplayVersion",nullptr,nullptr,nullptr,nullptr)==ERROR_SUCCESS;RegCloseKey(key);return found;};
inline std::function<DWORD(std::wstring,DWORD)> launch=[](std::wstring command,DWORD timeout){
 STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
 if(!CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi))return GetLastError();
 DWORD code=WaitForSingleObject(pi.hProcess,timeout);
 if(code==WAIT_OBJECT_0){if(!GetExitCodeProcess(pi.hProcess,&code))code=GetLastError();}
 else if(code==WAIT_FAILED)code=GetLastError();
 CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return code;};
inline bool shipped(const std::wstring& at=folder()){return !at.empty()&&GetFileAttributesW((at+L"PawnIO_setup.exe").c_str())!=INVALID_FILE_ATTRIBUTES;}
inline bool succeeded(DWORD code){return code==ERROR_SUCCESS||code==ERROR_SUCCESS_REBOOT_REQUIRED;}
// Runs the shipped setup with -install or -uninstall, silently, only when its SHA-256 is the pinned one. The file stays
// locked from the check until the setup has finished, so the checked file is the one that runs.
inline std::string expected=SetupSha256; // tests point it at a stand-in file
inline DWORD runSetup(const std::wstring& at,const wchar_t* verb,DWORD timeout){const auto setup=at+L"PawnIO_setup.exe";
 secure_launch::Pin held;
 if(!held.open(setup)||sha256(held.file.value)!=expected)return ERROR_INVALID_IMAGE_HASH;
 return launch(L"\""+held.path+L"\" "+verb+L" -silent",timeout);}
inline std::wstring said(DWORD code){
 if(code==ERROR_INVALID_IMAGE_HASH)return L"the PawnIO setup beside WDIAG is missing or not the expected file";
 if(code==WAIT_TIMEOUT)return L"the PawnIO setup did not finish within two minutes";
 return L"the PawnIO setup ended with code "+std::to_wstring(code);}
// Installs PawnIO. Without keep, the marker is written first, so a crash still leads to removal on a later start.
inline bool install(bool keep,std::wstring& why,const std::wstring& at=folder(),bool* installedHere=nullptr){
 if(installedHere)*installedHere=false;
 if(present())return true;
 const auto mark=marker();bool marked=false;
 if(!keep&&!mark.empty()){std::error_code ignored;std::filesystem::create_directories(mark.substr(0,mark.find_last_of(L'\\')),ignored);
  HANDLE f=CreateFileW(mark.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(f!=INVALID_HANDLE_VALUE){marked=true;CloseHandle(f);}
  else{why=L"Waymark could not note that PawnIO must be removed afterwards, so it was not installed";return false;}}
 const DWORD code=runSetup(at,L"-install",120000);
 if(succeeded(code)&&present()){if(installedHere)*installedHere=true;return true;}
 if(marked&&!present())DeleteFileW(mark.c_str());
 why=said(code);return false;}
// Removes PawnIO only when this WDIAG (or an earlier one that ended early) installed it without keep.
inline bool removeIfOurs(const std::wstring& at=folder()){
 const auto mark=marker();if(mark.empty()||GetFileAttributesW(mark.c_str())==INVALID_FILE_ATTRIBUTES)return false;
 Gate gate;if(gate.acquire(INFINITE)!=WAIT_OBJECT_0)return false;
 if(GetFileAttributesW(mark.c_str())==INVALID_FILE_ATTRIBUTES)return false;
 // The uninstaller can still be changing the driver as long as its process is alive.
 if(present()&&!succeeded(runSetup(at,L"-uninstall",INFINITE)))return false; // the marker stays: the next start tries again
 if(!present())DeleteFileW(mark.c_str());
 return true;}
// One loaded signed module. The processor reads use only ioctl_read_msr / ioctl_read_smn; waysense_board.hpp keeps
// its own short list of calls for the board chip and the memory bus.
class Device {
 static constexpr DWORD LoadBinary=0xA1B20000u|(0x821u<<2),Execute=0xA1B20000u|(0x841u<<2);
 HANDLE h=INVALID_HANDLE_VALUE;
 bool call(const char* name,ULONG64 in,ULONG64& out)const{return run(name,&in,1,&out,1);}
public:
 // A module function with n inputs and m outputs (each 64 bits).
 bool run(const char* name,const ULONG64* in,size_t n,ULONG64* out,size_t m)const{
  if(h==INVALID_HANDLE_VALUE||n>8)return false;
  unsigned char buffer[32+8*8]{};strcpy_s(reinterpret_cast<char*>(buffer),32,name);if(n)memcpy(buffer+32,in,n*8);
  DWORD got=0;return DeviceIoControl(h,Execute,buffer,DWORD(32+n*8),out,DWORD(m*8),&got,nullptr)&&got==m*8;}
 Device()=default;Device(const Device&)=delete;Device& operator=(const Device&)=delete;
 ~Device(){close();}
 void close(){if(h!=INVALID_HANDLE_VALUE){CloseHandle(h);h=INVALID_HANDLE_VALUE;}}
 bool open(){close();h=CreateFileW(L"\\\\?\\GLOBALROOT\\Device\\PawnIO",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);return h!=INVALID_HANDLE_VALUE;}
 bool load(const std::wstring& module){HANDLE f=CreateFileW(module.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);if(f==INVALID_HANDLE_VALUE)return false;
  LARGE_INTEGER size{};std::vector<unsigned char> blob;DWORD got=0;
  if(GetFileSizeEx(f,&size)&&size.QuadPart>0&&size.QuadPart<(1<<20)){blob.resize(size_t(size.QuadPart));if(!ReadFile(f,blob.data(),DWORD(blob.size()),&got,nullptr)||got!=blob.size())blob.clear();}
  CloseHandle(f);return !blob.empty()&&DeviceIoControl(h,LoadBinary,blob.data(),DWORD(blob.size()),nullptr,0,&got,nullptr);}
 bool msr(DWORD index,ULONG64& value)const{return call("ioctl_read_msr",index,value);}
 bool smn(DWORD address,ULONG64& value)const{return call("ioctl_read_smn",address,value);}
};
}

namespace temps {
// Why the processor temperature is missing this session (the technician chose to go without, or the install failed);
// set by the window, read by the Burn-in result. Empty: the reader says why.
inline std::mutex noteLock;inline std::wstring noteText;
inline void note(const std::wstring& why){std::lock_guard<std::mutex> hold(noteLock);noteText=why;}
inline std::wstring note(){std::lock_guard<std::mutex> hold(noteLock);return noteText;}
// Intel: digital readout below TjMax (IA32_PACKAGE_THERM_STATUS 0x1B1, IA32_THERM_STATUS 0x19C, MSR_TEMPERATURE_TARGET 0x1A2).
inline int tjMax(ULONG64 target){const int t=int((target>>16)&0xFF);return t>=60&&t<=130?t:100;}
inline int belowTjMax(ULONG64 status,int tjmax){return tjmax-int((status>>16)&0x7F);}
// AMD family 17h-1Ah: Tctl from SMN 0x59800, in 1/8 degree steps; the range-select bit moves it down by 49 degrees.
inline double tctl(ULONG64 v){double t=double((v>>21)&0x7FF)/8.0;if(v&(1u<<19))t-=49;return t;}
enum Vendor {Other,Intel,Amd};
inline Vendor vendor(){int r[4]{};__cpuid(r,0);char id[13]{};memcpy(id,&r[1],4);memcpy(id+4,&r[3],4);memcpy(id+8,&r[2],4);
 return !strcmp(id,"GenuineIntel")?Intel:!strcmp(id,"AuthenticAMD")?Amd:Other;}
// Every active logical processor, across processor groups.
inline std::vector<GROUP_AFFINITY> processors(){
 std::vector<GROUP_AFFINITY> out;DWORD bytes=0;GetLogicalProcessorInformationEx(RelationGroup,nullptr,&bytes);std::vector<BYTE> buffer(bytes);auto info=reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data());
 if(bytes&&GetLogicalProcessorInformationEx(RelationGroup,info,&bytes))for(WORD g=0;g<info->Group.ActiveGroupCount;++g){KAFFINITY mask=info->Group.GroupInfo[g].ActiveProcessorMask;for(unsigned bit=0;bit<sizeof(KAFFINITY)*8;++bit)if(mask&(KAFFINITY(1)<<bit)){GROUP_AFFINITY one{};one.Group=g;one.Mask=KAFFINITY(1)<<bit;out.push_back(one);}}
 if(out.empty())out.push_back(GROUP_AFFINITY{});  // Mask 0: run unpinned.
 return out;
}
// Visit the same targets as the test and restore the calling thread's group affinity.
template<class Bind,class Read>
void readCores(std::vector<int>& out,const std::vector<GROUP_AFFINITY>& targets,size_t count,Bind bind,Read read){
 out.assign((std::min)(count,targets.size()),-1);
 GROUP_AFFINITY original{};
 bool pinned=false;
 for(size_t i=0;i<out.size();++i){
  GROUP_AFFINITY previous{};
  if(!targets[i].Mask||!bind(targets[i],&previous))continue;
  if(!pinned){original=previous;pinned=true;}
  out[i]=read();
 }
 if(pinned)bind(original,nullptr);
}
struct Processor {
 pawnio::Device device;Vendor kind=Other;int limit=-1;bool ready=false;std::wstring why;
 // Opens the driver and loads the module for this processor; why says what is missing when it fails.
 bool start(const std::wstring& at=pawnio::folder()){
#ifndef _WIN64
  (void)at;why=L"processor temperature needs the 64-bit edition";return false;
#else
  kind=vendor();if(kind==Other){why=L"this processor is not supported";return false;}
  if(!pawnio::present()){why=L"PawnIO is not installed";return false;}
  if(!device.open()){why=L"the PawnIO driver did not answer";return false;}
  if(!device.load(at+(kind==Intel?L"IntelMSR.bin":L"AMDFamily17.bin"))){why=L"PawnIO does not support this processor";return false;}
  ULONG64 v=0;
  if(kind==Intel){if(!device.msr(0x1A2,v)){why=L"the processor did not report its temperature limit";return false;}limit=tjMax(v);}
  ready=true;return true;
#endif
 }
 // Package temperature now; throttled when the processor reports it is at its heat limit (Intel only).
 bool read(int& celsius,bool& throttled)const{ULONG64 v=0;throttled=false;if(!ready)return false;
  if(kind==Intel){if(!device.msr(0x1B1,v))return false;celsius=belowTjMax(v,limit);throttled=(v&1)!=0;return true;}
  if(!device.smn(0x59800,v))return false;celsius=int(tctl(v)+0.5);return celsius>0&&celsius<150;}
 // Per logical processor (Intel only): the calling thread visits each processor in turn.
 void cores(std::vector<int>& out,const std::vector<GROUP_AFFINITY>& targets,size_t count)const{
  if(!ready||kind!=Intel){out.clear();return;}
  const HANDLE thread=GetCurrentThread();
  readCores(out,targets,count,[thread](const GROUP_AFFINITY& target,GROUP_AFFINITY* previous){return SetThreadGroupAffinity(thread,&target,previous)!=FALSE;},
   [&]{ULONG64 v=0;return device.msr(0x19C,v)&&(v>>31&1)?belowTjMax(v,limit):-1;});
 }
};
// Intel RAPL and AMD package energy counters wrap at 32 bits. Use two readings on one package.
struct PackagePower {
 double joules=0,lastSecond=0;DWORD lastEnergy=0;bool haveReading=false,initialized=false;
 double read(const Processor& cpu,double second){
  ULONG64 raw=0;
  if(!initialized){
   initialized=true;
   if(cpu.device.msr(cpu.kind==Intel?0x606u:0xC0010299u,raw))
    joules=std::ldexp(1.0,-static_cast<int>((raw>>8)&0x1F));
  }
  if(!joules||!cpu.device.msr(cpu.kind==Intel?0x611u:0xC001029Bu,raw)){haveReading=false;return 0;}
  const DWORD energy=static_cast<DWORD>(raw);
  const double elapsed=second-lastSecond;
  const double watts=haveReading&&elapsed>0.2?static_cast<DWORD>(energy-lastEnergy)*joules/elapsed:0;
  lastSecond=second;lastEnergy=energy;haveReading=true;
  return watts;
 }
};
// The hottest graphics adapter that reports a temperature (WDDM 2.4 and later), or -1.
inline int graphics(){D3DKMT_ENUMADAPTERS2 list{};if(D3DKMTEnumAdapters2(&list)!=0||!list.NumAdapters)return -1;
 std::vector<D3DKMT_ADAPTERINFO> adapters(list.NumAdapters);list.pAdapters=adapters.data();if(D3DKMTEnumAdapters2(&list)!=0)return -1;
 int hottest=-1;
 for(UINT i=0;i<list.NumAdapters;++i){D3DKMT_ADAPTER_PERFDATA p{};D3DKMT_QUERYADAPTERINFO q{};q.hAdapter=adapters[i].hAdapter;q.Type=KMTQAITYPE_ADAPTERPERFDATA;q.pPrivateDriverData=&p;q.PrivateDriverDataSize=sizeof(p);
  if(D3DKMTQueryAdapterInfo(&q)==0&&p.Temperature>0&&p.Temperature<1500)hottest=(std::max)(hottest,int(p.Temperature/10));
  D3DKMT_CLOSEADAPTER close{adapters[i].hAdapter};D3DKMTCloseAdapter(&close);}
 return hottest;}
// The hottest drive that reports a temperature, or -1. Needs administrator, like Drive Health.
inline int drives(){int hottest=-1;unsigned char log[512];
 for(int n=0;n<32;++n){const auto path=L"\\\\.\\PhysicalDrive"+std::to_wstring(n);
  HANDLE h=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(h==INVALID_HANDLE_VALUE)continue;
  drive_health::Verdict v;
  if(drive_health::nvmeLog(h,2,log,sizeof(log)))v=drive_health::judgeNvme(log);
  else{std::vector<BYTE> a(512);if(drive_health::smartRead(h,READ_ATTRIBUTES,0,1,a.data()))v=drive_health::judgeAta(-1,a.data());}
  CloseHandle(h);if(v.celsius>0&&v.celsius<120)hottest=(std::max)(hottest,v.celsius);}
 return hottest;}
}
