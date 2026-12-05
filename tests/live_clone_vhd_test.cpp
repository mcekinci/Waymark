// Elevated end-to-end live (VSS) clone between two disposable VHDX disks.
// Usage: live-clone-vhd-test.exe <source disk number> <destination disk number> <source drive letter>
// Refuses any disk that is not a file-backed virtual disk, so it can never touch real hardware.
#include "../src/disk_image_clone.cpp"
#include "../src/disk_inventory_native.hpp"
#include <iostream>
int wmain(int argc,wchar_t**argv){
 if(argc!=4){std::wcerr<<L"usage: <source disk> <destination disk> <source drive letter>\n";return 2;}
 DWORD from=_wtoi(argv[1]),to=_wtoi(argv[2]);wchar_t letter=argv[3][0];
 try{
  auto disks=physical::inventory();const physical::Disk*s=nullptr,*d=nullptr;
  for(auto&disk:disks){if(disk.state.number==from)s=&disk;if(disk.state.number==to)d=&disk;}
  diskclone::need(s&&d,"Fixture disks not found.");
  diskclone::need(s->bus==L"VHD"&&d->bus==L"VHD","Both disks must be file-backed virtual disks (VHD/VHDX).");
  auto r=physical::review(*s,*d,true);std::wcout<<live::describe(r->volumes)<<L"\n";
  // Keep writing to the live source volume for the whole clone.
  std::atomic<bool> stop{false};std::thread churn([&]{std::wstring dir=std::wstring(1,letter)+L":\\churn";CreateDirectoryW(dir.c_str(),nullptr);std::vector<char> data(1<<20,'x');for(unsigned i=0;!stop;++i){auto path=dir+L"\\f"+std::to_wstring(i%64)+L".bin";image::Handle f(CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr));DWORD wrote=0;if(f.valid()){data[0]=char(i);WriteFile(f.h,data.data(),DWORD(data.size()),&wrote,nullptr);}Sleep(20);}});
  std::atomic<bool> cancel{false};image::Progress progress;auto result=physical::run(r,cancel,progress);stop=true;churn.join();
  std::wcout<<(result.success?L"PASS ":L"FAIL ")<<result.message<<L"\nbytes "<<result.bytes<<L" sha256 "<<result.sha256<<L"\n";
  return result.success?0:1;
 }catch(const std::exception&e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}
}
