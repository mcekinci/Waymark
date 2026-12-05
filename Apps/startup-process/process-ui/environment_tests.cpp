#define NOMINMAX
#include "process_environment.hpp"
#include "../environment-layout-spike/candidate_images.hpp"
#include <winternl.h>
#include <tlhelp32.h>
#include <cassert>
#include <cstring>
#include <iostream>
namespace fake {
constexpr ULONG_PTR base=0x10000,peb=base+512,parameters=base+4096,image=base+65536;std::vector<BYTE> memory;unsigned captures=0,releases=0,reads=0,times=0;bool mismatch=false,badImage=false,guard=false,changed=false;DWORD captureError=0,releaseError=0;
const auto& layout=sizeof(void*)==8?environment_spike::x64:environment_spike::x86;const auto& profile=sizeof(void*)==8?environment_spike::image_x64:environment_spike::image_x86;
void put(ULONG_PTR at,std::uint64_t value,std::size_t count){for(std::size_t n=0;n<count;++n){memory.at(at-base+n)=static_cast<BYTE>(value);value>>=8;}}
void reset(){memory.assign(262144,0);captures=releases=reads=times=0;mismatch=badImage=guard=changed=false;captureError=releaseError=0;put(peb+layout.pebParameters,parameters,layout.pointerBytes);put(parameters+layout.maximumLength,layout.parametersBytes+512,4);put(parameters+layout.length,layout.parametersBytes+512,4);put(parameters+layout.flags,1,4);
 auto string=[&](DWORD field,ULONG_PTR address,const std::u16string& text){put(parameters+field+layout.unicodeLength,text.size()*2,2);put(parameters+field+layout.unicodeMaximum,text.size()*2,2);put(parameters+field+layout.unicodeBuffer,address,layout.pointerBytes);for(std::size_t i=0;i<text.size();++i)put(address+i*2,text[i],2);};string(layout.cwd,base+14000,u"C:\\Synthetic\\");string(layout.image,base+15000,u"C:\\fixture.exe");string(layout.command,base+16000,u"fixture.exe --synthetic");std::u16string env=u"ALPHA=a=b";env.push_back(0);env.push_back(0);put(parameters+layout.environment,base+20000,layout.pointerBytes);put(parameters+layout.environmentBytes,env.size()*2,layout.pointerBytes);for(std::size_t i=0;i<env.size();++i)put(base+20000+i*2,env[i],2);
 put(image,0x5a4d,2);put(image+60,128,4);const auto nt=image+128;put(nt,0x4550,4);put(nt+4,profile.machine,2);put(nt+8,profile.timestamp,4);put(nt+24,sizeof(void*)==8?0x20b:0x10b,2);put(nt+24+56,profile.imageBytes,4);const auto debug=nt+24+(sizeof(void*)==8?112:96)+6*8;put(debug,768,4);put(debug+4,28,4);put(image+768+12,2,4);put(image+768+16,24,4);put(image+768+20,1024,4);put(image+1024,0x53445352,4);for(unsigned i=0;i<16;++i)put(image+1024+4+i,profile.guid[i],1);put(image+1024+20,profile.age,4);
}
HMODULE WINAPI module(LPCWSTR){return reinterpret_cast<HMODULE>(44);}
BOOL WINAPI machine(HANDLE process,USHORT* target,USHORT* native){const USHORT own=sizeof(void*)==8?IMAGE_FILE_MACHINE_AMD64:IMAGE_FILE_MACHINE_I386;*target=mismatch&&process==reinterpret_cast<HANDLE>(1)?static_cast<USHORT>(own==IMAGE_FILE_MACHINE_AMD64?IMAGE_FILE_MACHINE_I386:IMAGE_FILE_MACHINE_AMD64):own;*native=IMAGE_FILE_MACHINE_AMD64;return TRUE;}
NTSTATUS NTAPI basic(HANDLE process,PROCESSINFOCLASS kind,PVOID out,ULONG size,PULONG got){assert(process==reinterpret_cast<HANDLE>(1)&&kind==ProcessBasicInformation&&size==sizeof(PROCESS_BASIC_INFORMATION));auto p=static_cast<PROCESS_BASIC_INFORMATION*>(out);*p={};p->PebBaseAddress=reinterpret_cast<PPEB>(peb);p->UniqueProcessId=42;*got=sizeof(*p);return 0;}
FARPROC WINAPI resolve(HMODULE,LPCSTR name){if(!std::strcmp(name,"IsWow64Process2"))return reinterpret_cast<FARPROC>(reinterpret_cast<void*>(machine));if(!std::strcmp(name,"NtQueryInformationProcess"))return reinterpret_cast<FARPROC>(reinterpret_cast<void*>(basic));return nullptr;}
DWORD WINAPI pid(HANDLE){return 42;}BOOL WINAPI processTimes(HANDLE,LPFILETIME created,LPFILETIME,LPFILETIME,LPFILETIME){created->dwLowDateTime=changed&&++times>1?101:100;return TRUE;}DWORD WINAPI wait(HANDLE,DWORD ms){assert(ms==0);return WAIT_TIMEOUT;}ULONGLONG WINAPI clock(){return 1000;}
HANDLE WINAPI modules(DWORD flags,DWORD target){assert(flags==(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32)&&target==42);return reinterpret_cast<HANDLE>(3);}
BOOL WINAPI first(HANDLE,LPMODULEENTRY32W out){out->dwSize=sizeof(*out);out->th32ProcessID=42;wcscpy_s(out->szModule,L"ntdll.dll");out->modBaseAddr=reinterpret_cast<BYTE*>(image);out->modBaseSize=profile.imageBytes;return TRUE;}BOOL WINAPI next(HANDLE,LPMODULEENTRY32W){SetLastError(ERROR_NO_MORE_FILES);return FALSE;}BOOL WINAPI close(HANDLE h){assert(h==reinterpret_cast<HANDLE>(3));return TRUE;}
void WINAPI system(LPSYSTEM_INFO out){out->lpMinimumApplicationAddress=reinterpret_cast<LPVOID>(base);out->lpMaximumApplicationAddress=reinterpret_cast<LPVOID>(base+memory.size()-1);}
SIZE_T WINAPI region(HANDLE process,LPCVOID,PMEMORY_BASIC_INFORMATION out,SIZE_T size){assert(process==reinterpret_cast<HANDLE>(2)&&size==sizeof(*out));*out={};out->BaseAddress=reinterpret_cast<LPVOID>(base);out->RegionSize=memory.size();out->State=MEM_COMMIT;out->Protect=guard?PAGE_NOACCESS:PAGE_READWRITE;return sizeof(*out);}
BOOL WINAPI read(HANDLE process,LPCVOID address,LPVOID out,SIZE_T count,SIZE_T* got){assert(process==reinterpret_cast<HANDLE>(2));++reads;const auto at=reinterpret_cast<ULONG_PTR>(address);if(at<base||at-base>memory.size()||count>memory.size()-(at-base)){SetLastError(ERROR_NOACCESS);return FALSE;}std::memcpy(out,memory.data()+at-base,count);if(badImage&&at==image+1024)static_cast<BYTE*>(out)[4]^=1;*got=count;return TRUE;}
DWORD WINAPI capture(HANDLE process,PSS_CAPTURE_FLAGS flags,DWORD,HPSS* out){assert(process==reinterpret_cast<HANDLE>(1)&&flags==PSS_CAPTURE_VA_CLONE);++captures;if(captureError)return captureError;*out=reinterpret_cast<HPSS>(4);return 0;}DWORD WINAPI release(HANDLE process,HPSS){assert(process==GetCurrentProcess());++releases;return releaseError;}
DWORD WINAPI marker(const PSS_ALLOCATOR*,HPSSWALK*){return ERROR_NOT_SUPPORTED;}DWORD WINAPI releaseMarker(HPSSWALK){return 0;}DWORD WINAPI walk(HPSS,PSS_WALK_INFORMATION_CLASS,HPSSWALK,void*,DWORD){return ERROR_NO_MORE_ITEMS;}
DWORD WINAPI query(HPSS,PSS_QUERY_INFORMATION_CLASS kind,void* out,DWORD){if(kind==PSS_QUERY_PROCESS_INFORMATION){auto info=static_cast<PSS_PROCESS_INFORMATION*>(out);info->ProcessId=42;info->CreateTime.dwLowDateTime=100;}else if(kind==PSS_QUERY_VA_CLONE_INFORMATION)static_cast<PSS_VA_CLONE_INFORMATION*>(out)->VaCloneHandle=reinterpret_cast<HANDLE>(2);else return ERROR_INVALID_PARAMETER;return 0;}
}
namespace processes_ui {SnapshotApi snapshotApi(){return {fake::capture,fake::release,fake::marker,fake::releaseMarker,fake::walk,fake::query};}}
#define GetModuleHandleW fake::module
#define GetProcAddress fake::resolve
#define GetProcessId fake::pid
#define GetProcessTimes fake::processTimes
#define WaitForSingleObject fake::wait
#define GetTickCount64 fake::clock
#define CreateToolhelp32Snapshot fake::modules
#define Module32FirstW fake::first
#define Module32NextW fake::next
#define CloseHandle fake::close
#define GetSystemInfo fake::system
#define VirtualQueryEx fake::region
#define ReadProcessMemory fake::read
#include "process_environment.cpp"
int main(){using namespace processes_ui;const auto process=reinterpret_cast<HANDLE>(1);auto op=std::make_shared<Operation>();fake::reset();auto data=collectEnvironment(process,{42,100},op);assert(data.state==Knowledge::Known&&data.values.cwd==u"C:\\Synthetic\\"&&data.values.environment.size()==1&&fake::releases==1);auto pane=environmentPane({42,100},data);assert(pane.rows.size()==4&&pane.rows[0].cells[1].sensitive&&pane.rows[3].cells[1].text==L"a=b"&&pane.rows[3].cells[1].sensitive);
 fake::reset();fake::mismatch=true;data=collectEnvironment(process,{42,100},op);assert(data.state==Knowledge::Unsupported&&data.error==ERROR_EXE_MACHINE_TYPE_MISMATCH&&!fake::captures&&!fake::reads);
 fake::reset();fake::badImage=true;data=collectEnvironment(process,{42,100},op);assert(data.state==Knowledge::Unsupported&&data.error==ERROR_REVISION_MISMATCH&&data.values.environment.empty()&&fake::releases==1);
 fake::reset();fake::guard=true;data=collectEnvironment(process,{42,100},op);assert(data.state==Knowledge::Failed&&data.error==ERROR_NOACCESS&&!fake::reads&&fake::releases==1);
 fake::reset();fake::captureError=ERROR_ACCESS_DENIED;data=collectEnvironment(process,{42,100},op);assert(data.state==Knowledge::Denied&&!fake::releases&&!fake::reads);
 fake::reset();fake::changed=true;data=collectEnvironment(process,{42,100},op);assert(data.state==Knowledge::Stale&&data.values.environment.empty()&&fake::releases==1);
 fake::reset();fake::releaseError=ERROR_ACCESS_DENIED;data=collectEnvironment(process,{42,100},op);assert(data.state==Knowledge::Failed&&data.values.environment.empty()&&fake::releases==1);
 fake::reset();op->cancel();data=collectEnvironment(process,{42,100},op);assert(data.state==Knowledge::Stale&&data.error==ERROR_CANCELLED&&!fake::captures&&!fake::reads);
 std::cout<<"PASS shared Environment provider: identity/machine/image gates, clone-only reads, masked values, guarded memory, cancellation and cleanup; target APIs simulated\n";
}
