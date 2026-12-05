#include "process_extras.hpp"
#include <cassert>
#include <iostream>
using namespace processes_ui;
int main(){
 DWORD pid=0;std::wstring engine;
 assert(extras::parseInstance(L"pid_1234_luid_0x00000000_0x0000D1A2_phys_0_eng_3_engtype_VideoDecode",pid,engine)&&pid==1234&&engine==L"VideoDecode");
 assert(extras::parseInstance(L"pid_77_luid_0x00000000_0x0000D1A2_phys_0",pid,engine)&&pid==77&&engine.empty());
 assert(!extras::parseInstance(L"luid_0x0_pid_5",pid,engine)&&!extras::parseInstance(L"pid__luid",pid,engine)&&!extras::parseInstance(L"pid_99999999999_x",pid,engine));
 extras::Gpu gpu;extras::addEngine(gpu,L"3D",30.0);extras::addEngine(gpu,L"3D",12.0);extras::addEngine(gpu,L"VideoDecode",50.0);extras::addEngine(gpu,L"Copy",-1.0);
 assert(gpu.engine3d==42.0&&gpu.video==50.0&&gpu.copy==0.0&&gpu.busiest()==50.0);
 // Trust on real files: a Windows program (catalog or embedded signature) and an unsigned scratch file.
 wchar_t system[MAX_PATH]{};GetSystemDirectoryW(system,MAX_PATH);const auto signedFile=extras::trust(std::wstring(system)+L"\\notepad.exe");
 assert(signedFile.state==verdicts::Signed::Signed&&signedFile.publisher.find(L"Microsoft")!=std::wstring::npos);
 const auto host=extras::trust(std::wstring(system)+L"\\svchost.exe");assert(host.state==verdicts::Signed::Signed);
 wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);const std::wstring scratch=std::wstring(temp)+L"waymon-unsigned-test.exe";
 {HANDLE f=CreateFileW(scratch.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_TEMPORARY,nullptr);assert(f!=INVALID_HANDLE_VALUE);DWORD n=0;const char text[]="not a program";WriteFile(f,text,sizeof(text),&n,nullptr);CloseHandle(f);}
 const auto plain=extras::trust(scratch);
 const std::wstring root=std::wstring(temp)+L"waymon-runtime-test-"+std::to_wstring(GetCurrentProcessId());
 assert(CreateDirectoryW(root.c_str(),nullptr));
 const auto own=root+L"\\WaymarkHome.exe";assert(CopyFileW(scratch.c_str(),own.c_str(),TRUE));
 const auto digest=extras::runtimeDigest(own);
 assert(digest.size()==64&&extras::matchesRuntimeFile(root,own,L"WaymarkHome.exe",digest));
 assert(!extras::matchesRuntimeFile(root,own,L"WaymarkHome.exe",std::wstring(64,L'0')));
 assert(!extras::matchesRuntimeFile(root,scratch,L"WaymarkHome.exe",digest));
 DeleteFileW(own.c_str());RemoveDirectoryW(root.c_str());DeleteFileW(scratch.c_str());assert(plain.state==verdicts::Signed::Unsigned&&plain.publisher.empty());
 assert(extras::trust(L"").state==verdicts::Signed::Unknown&&extras::trust(std::wstring(temp)+L"waymon-missing.exe").state==verdicts::Signed::Unknown);
 extras::Reader reader;reader.read();Sleep(300);const auto reading=reader.read();
 // Live leak and hang inputs: at least this test's own process must be counted and windows must be checked.
 assert(reading.windowsRead&&reading.counts.count(GetCurrentProcessId())&&reading.counts.at(GetCurrentProcessId()).handles>0.f);
 std::cout<<"PASS WayMon extras: GPU instance parsing and engine sums, catalog/embedded trust with publisher, unsigned and missing files; live read gpu="<<reading.gpuRead<<" net="<<reading.netRead<<" processes with GPU="<<reading.gpu.size()<<" with sockets="<<reading.net.size()
  <<" counted="<<reading.counts.size()<<" windows="<<reading.windows.size()<<" pagesIn/s="<<reading.pressure.pagesIn<<" diskBusy%="<<reading.pressure.diskBusy<<" diskMs="<<reading.pressure.diskMs
  <<" crash log read="<<reading.crashesRead<<" programs with crashes="<<reading.crashes.size()<<"\n";
 // The Application log is readable without administrator rights; print what it holds so a live check can be compared with Event Viewer.
 assert(reading.crashesRead);
 for(const auto& [program,c]:reading.crashes)std::wcout<<L"  "<<program<<L": "<<c.crashes<<L" crashes"<<(c.module.empty()?L"":L" in "+c.module)<<L", "<<c.hangs<<L" closed while hung\n";
}
