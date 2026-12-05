#define NOMINMAX
#define PSAPI_VERSION 1
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <cassert>
#include <cstring>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>
#include "process_provider.hpp"
namespace fixture {
DWORD error=0;unsigned index=0,opens=0,imageCalls=0,memoryCalls=0,ioCalls=0,handleCalls=0,sessionCalls=0;bool duplicate=false,malformedName=false,badImage=false;std::string fail;DWORD deniedPid=0;std::wstring image=L"C:\\fixture\\worker.exe";std::vector<DWORD> pids{10,20};std::set<HANDLE> owned;
void reset(){assert(owned.empty());error=0;index=opens=imageCalls=memoryCalls=ioCalls=handleCalls=sessionCalls=0;duplicate=malformedName=badImage=false;fail.clear();deniedPid=0;image=L"C:\\fixture\\worker.exe";pids={10,20};}
bool broken(const char* name){if(fail!=name)return false;error=ERROR_READ_FAULT;return true;}
HANDLE WINAPI snapshot(DWORD flags,DWORD pid){assert(flags==TH32CS_SNAPPROCESS&&pid==0);if(broken("snapshot"))return INVALID_HANDLE_VALUE;auto h=reinterpret_cast<HANDLE>(1);owned.insert(h);return h;}
void row(PROCESSENTRY32W* out){assert(out->dwSize==sizeof(*out));out->th32ProcessID=duplicate?10:pids[index];out->th32ParentProcessID=7;out->cntThreads=3;if(malformedName)for(auto& c:out->szExeFile)c=L'Z';else wcscpy_s(out->szExeFile,L"worker.exe");}
BOOL WINAPI first(HANDLE h,PROCESSENTRY32W* out){assert(owned.count(h));index=0;if(broken("first"))return FALSE;if(fail=="firstNoError"){error=0;return FALSE;}if(pids.empty()){error=ERROR_NO_MORE_FILES;return FALSE;}row(out);return TRUE;}
BOOL WINAPI next(HANDLE h,PROCESSENTRY32W* out){assert(owned.count(h));if(broken("next"))return FALSE;if(++index==pids.size()){error=ERROR_NO_MORE_FILES;return FALSE;}row(out);return TRUE;}
HANDLE WINAPI open(DWORD access,BOOL inherit,DWORD pid){assert(access==PROCESS_QUERY_LIMITED_INFORMATION&&!inherit);++opens;if(pid==deniedPid){error=ERROR_ACCESS_DENIED;return nullptr;}auto h=reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(100+pid));assert(owned.insert(h).second);return h;}
BOOL WINAPI close(HANDLE h){assert(owned.erase(h)==1);if(broken("close"))return FALSE;return TRUE;}
FILETIME ft(std::uint64_t v){return {static_cast<DWORD>(v),static_cast<DWORD>(v>>32)};}
BOOL WINAPI times(HANDLE h,LPFILETIME created,LPFILETIME exit,LPFILETIME kernel,LPFILETIME user){assert(owned.count(h));if(broken("times"))return FALSE;*created=ft(0x1234567800000000ULL+reinterpret_cast<ULONG_PTR>(h));if(fail=="zeroCreation")*created=ft(0);*exit=ft(~0ULL);*kernel=ft(500);*user=ft(200);return TRUE;}
BOOL WINAPI path(HANDLE h,DWORD flags,LPWSTR out,PDWORD size){assert(owned.count(h)&&flags==0);++imageCalls;if(broken("image"))return FALSE;if(*size<=image.size()){error=ERROR_INSUFFICIENT_BUFFER;return FALSE;}if(badImage){*size+=1;return TRUE;}std::memcpy(out,image.c_str(),(image.size()+1)*sizeof(wchar_t));*size=static_cast<DWORD>(image.size());return TRUE;}
BOOL WINAPI memory(HANDLE h,PPROCESS_MEMORY_COUNTERS out,DWORD size){assert(owned.count(h)&&size==sizeof(PROCESS_MEMORY_COUNTERS_EX));++memoryCalls;if(broken("memory"))return FALSE;auto& m=*reinterpret_cast<PROCESS_MEMORY_COUNTERS_EX*>(out);assert(m.cb==size);m.WorkingSetSize=12345;m.PeakWorkingSetSize=23456;m.PrivateUsage=34567;m.PageFaultCount=4;m.QuotaPagedPoolUsage=5;m.QuotaNonPagedPoolUsage=6;m.QuotaPeakPagedPoolUsage=7;m.QuotaPeakNonPagedPoolUsage=8;return TRUE;}
BOOL WINAPI io(HANDLE h,PIO_COUNTERS out){assert(owned.count(h));++ioCalls;if(broken("io"))return FALSE;*out={1,2,3,4,5,6};return TRUE;}
BOOL WINAPI handles(HANDLE h,PDWORD out){assert(owned.count(h));++handleCalls;if(broken("handles"))return FALSE;*out=42;return TRUE;}
BOOL WINAPI session(DWORD,PDWORD out){++sessionCalls;if(broken("session"))return FALSE;*out=2;return TRUE;}
ULONGLONG WINAPI tick(){return fail=="clockOverflow"?std::numeric_limits<ULONGLONG>::max():100;}
DWORD WINAPI last(){return error;}
}
#define CreateToolhelp32Snapshot fixture::snapshot
#define Process32FirstW fixture::first
#define Process32NextW fixture::next
#define OpenProcess fixture::open
#define CloseHandle fixture::close
#define GetProcessTimes fixture::times
#define QueryFullProcessImageNameW fixture::path
#define GetProcessMemoryInfo fixture::memory
#define GetProcessIoCounters fixture::io
#define GetProcessHandleCount fixture::handles
#define ProcessIdToSessionId fixture::session
#define GetTickCount64 fixture::tick
#define GetLastError fixture::last
#include "process_provider.cpp"
int main(){using namespace process_provider;namespace f=fixture;
 f::reset();auto frame=capture();assert(frame.state==State::Known&&frame.enumerationComplete&&frame.identitiesComplete&&frame.rows.size()==2);const auto& r=frame.rows[0];assert(r.pid==10&&r.parentPidUnverified==7&&r.threadsObserved==3&&r.snapshotName==L"worker.exe");assert(r.identity.value&&r.identity.value->creation>0xffffffffULL&&r.identity.value->pid==10);assert(r.times.value->kernel100ns==500&&r.times.value->user100ns==200&&r.times.value->monotonic100ns==1000000);assert(r.memory.value->privateCommitted==34567&&r.memory.value->workingSet==12345&&r.memory.value->pageFaults==4);assert(r.io.value->otherBytes==6&&r.handles.value==42ULL&&r.session.value==2UL&&r.image.value==f::image);assert(f::owned.empty());
 f::reset();frame=capture(0);assert(frame.state==State::Known&&frame.rows[0].identity.value&&!frame.rows[0].memory.value&&frame.rows[0].memory.state==Knowledge::Pending);assert(!f::imageCalls&&!f::memoryCalls&&!f::ioCalls&&!f::handleCalls&&!f::sessionCalls&&f::owned.empty());
 f::reset();f::fail="firstNoError";frame=capture();assert(frame.state==State::Failed&&frame.error==ERROR_GEN_FAILURE&&!frame.enumerationComplete&&f::owned.empty());
 f::reset();frame=capture(32);assert(frame.state==State::Failed&&frame.error==ERROR_INVALID_PARAMETER&&f::opens==0&&f::owned.empty());
 f::reset();f::pids.clear();frame=capture();assert(frame.state==State::Empty&&frame.enumerationComplete&&frame.identitiesComplete&&f::owned.empty());
 f::reset();f::deniedPid=10;frame=capture();assert(frame.state==State::Partial&&frame.enumerationComplete&&!frame.identitiesComplete&&frame.rows.size()==2);assert(frame.rows[0].identity.state==Knowledge::Denied&&!frame.rows[0].identity.value&&frame.rows[0].identity.error==ERROR_ACCESS_DENIED&&frame.rows[1].identity.value&&f::owned.empty());
 for(const auto stage:{"snapshot","first","next","times","zeroCreation","image","memory","io","handles","session","close","clockOverflow"}){f::reset();f::fail=stage;frame=capture();assert(frame.state!=State::Known&&frame.state!=State::Empty&&f::owned.empty());if(f::fail=="times"||f::fail=="zeroCreation")assert(!frame.identitiesComplete&&!frame.rows[0].identity.value);if(f::fail=="image")assert(frame.rows[0].identity.value&&!frame.rows[0].image.value);}
 f::reset();f::image=std::wstring(600,L'P');frame=capture(Image);assert(frame.state==State::Known&&frame.rows[0].image.value->size()==600&&f::imageCalls==4&&f::owned.empty());
 f::reset();f::badImage=true;frame=capture(Image);assert(frame.state==State::Partial&&frame.rows[0].image.error==ERROR_INVALID_DATA&&f::owned.empty());
 f::reset();f::malformedName=true;frame=capture();assert(frame.state==State::Partial&&!frame.enumerationComplete&&f::owned.empty());
 f::reset();f::duplicate=true;frame=capture();assert(frame.state==State::Partial&&!frame.enumerationComplete&&frame.error==ERROR_INVALID_DATA&&frame.rows.size()==1&&f::owned.empty());
 f::reset();frame=capture(All,[]{return true;});assert(frame.state==State::Canceled&&frame.rows.empty()&&f::opens==0&&f::owned.empty());
 f::reset();unsigned checks=0;frame=capture(All,[&]{return ++checks>2;});assert(frame.state==State::Canceled&&frame.rows.size()==1&&!frame.enumerationComplete&&f::owned.empty());
 f::reset();frame=capture(All,[]()->bool{throw 42;});assert(frame.state==State::Failed&&frame.error==ERROR_UNHANDLED_EXCEPTION&&f::owned.empty());
 f::reset();f::pids.resize(100001);for(DWORD i=0;i<100001;++i)f::pids[i]=i;frame=capture(0);assert(frame.state==State::Partial&&frame.error==ERROR_MORE_DATA&&frame.rows.size()==100000&&!frame.enumerationComplete&&!frame.identitiesComplete&&f::opens==100000&&f::owned.empty());
 f::reset();f::pids.resize(100000);for(DWORD i=0;i<100000;++i)f::pids[i]=i;f::image=std::wstring(600,L'P');frame=capture(Image);assert(frame.state==State::Partial&&frame.error==ERROR_MORE_DATA&&frame.rows.size()<100000&&!frame.enumerationComplete&&!frame.identitiesComplete&&f::owned.empty());
 std::cout<<"PASS read-only process provider bodies: identities, selected fields, denied/partial/cancel/errors and exact handle cleanup; no host collection\n";
}
