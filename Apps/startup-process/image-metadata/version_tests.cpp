#include "pe_version.hpp"
#include <cassert>
#include <iostream>
#include <cstdlib>
namespace {
using Bytes=std::vector<BYTE>;
void put16(Bytes& b,std::size_t p,WORD n){assert(p+2<=b.size());b[p]=static_cast<BYTE>(n);b[p+1]=static_cast<BYTE>(n>>8);}
void put32(Bytes& b,std::size_t p,DWORD n){put16(b,p,LOWORD(n));put16(b,p+2,HIWORD(n));}
void pad(Bytes& b){while(b.size()%4)b.push_back(0);}
Bytes text(const wchar_t* s){Bytes b;do{const auto p=b.size();b.resize(p+2);put16(b,p,static_cast<WORD>(*s));}while(*s++);return b;}
Bytes node(const wchar_t* key,WORD type,const Bytes& value,const std::vector<Bytes>& children={}){
 Bytes b(6);auto k=text(key);b.insert(b.end(),k.begin(),k.end());pad(b);b.insert(b.end(),value.begin(),value.end());
 for(const auto& c:children){pad(b);b.insert(b.end(),c.begin(),c.end());}
 assert(b.size()<=MAXWORD);put16(b,0,static_cast<WORD>(b.size()));put16(b,2,static_cast<WORD>(value.size()/(type?2:1)));put16(b,4,type);return b;
}
Bytes info(bool company=true,bool fixed=true){
 Bytes value(fixed?52:0);if(fixed){put32(value,0,0xfeef04bd);put32(value,4,0x10000);put32(value,8,0x00010002);put32(value,12,0x00030004);}
 Bytes translation(4);put16(translation,0,0x409);put16(translation,2,0x4b0);
 const auto strings=node(L"StringFileInfo",1,{}, {node(L"040904b0",1,{},company?std::vector<Bytes>{node(L"CompanyName",1,text(L"Owned fixture"))}:std::vector<Bytes>{})});
 return node(L"VS_VERSION_INFO",0,value,{strings,node(L"VarFileInfo",1,{}, {node(L"Translation",0,translation)})});
}
Bytes fixture(bool x64,const Bytes& payload){
 Bytes b(1536);put16(b,0,IMAGE_DOS_SIGNATURE);put32(b,60,128);put32(b,128,IMAGE_NT_SIGNATURE);put16(b,132,x64?IMAGE_FILE_MACHINE_AMD64:IMAGE_FILE_MACHINE_I386);put16(b,134,1);put16(b,148,x64?240:224);put16(b,150,IMAGE_FILE_EXECUTABLE_IMAGE);
 const std::size_t opt=152,dirs=x64?112:96,section=opt+(x64?240:224);put16(b,opt,x64?0x20b:0x10b);put32(b,opt+60,512);put32(b,opt+dirs-4,16);put32(b,opt+dirs+16,0x1000);put32(b,opt+dirs+20,static_cast<DWORD>(96+payload.size()));
 put32(b,section+8,1024);put32(b,section+12,0x1000);put32(b,section+16,1024);put32(b,section+20,512);
 put16(b,512+14,1);put32(b,512+16,16);put32(b,512+20,0x80000018);put16(b,512+24+14,1);put32(b,512+40,1);put32(b,512+44,0x80000030);put16(b,512+48+14,1);put32(b,512+64,0x409);put32(b,512+68,72);put32(b,512+72,0x1060);put32(b,512+76,static_cast<DWORD>(payload.size()));
 assert(payload.size()<=1024-96);std::copy(payload.begin(),payload.end(),b.begin()+608);return b;
}
image_metadata::PeVersion read(const Bytes& b){
 wchar_t temp[MAX_PATH]{},path[MAX_PATH]{};assert(GetTempPathW(MAX_PATH,temp)&&GetTempFileNameW(temp,L"wpv",0,path));
 startup_recovery::storage::Handle file(CreateFileW(path,GENERIC_READ|GENERIC_WRITE,0,nullptr,TRUNCATE_EXISTING,FILE_FLAG_DELETE_ON_CLOSE,nullptr));assert(file.value!=INVALID_HANDLE_VALUE);DWORD written=0;assert(WriteFile(file.value,b.data(),static_cast<DWORD>(b.size()),&written,nullptr)&&written==b.size());return image_metadata::read_pe_version(file.value,b.size());
}
void bad(const Bytes& b){const auto result=read(b);assert(result.version.state==image_metadata::State::Failed&&result.company.state==image_metadata::State::Failed&&result.version.error);}
void compare(const wchar_t* path){
 startup_recovery::storage::Handle file(CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));assert(file.value!=INVALID_HANDLE_VALUE);LARGE_INTEGER size{};assert(GetFileSizeEx(file.value,&size));const auto got=image_metadata::read_pe_version(file.value,static_cast<std::uint64_t>(size.QuadPart));
 assert(got.version.state==image_metadata::State::Known&&got.company.state==image_metadata::State::Known);
 DWORD ignored=0;const auto count=GetFileVersionInfoSizeExW(FILE_VER_GET_NEUTRAL,path,&ignored);assert(count);Bytes data(count);assert(GetFileVersionInfoExW(FILE_VER_GET_NEUTRAL,path,0,count,data.data()));
 void* raw=nullptr;UINT bytes=0;assert(VerQueryValueW(data.data(),L"\\",&raw,&bytes)&&bytes>=52);const auto fixed=static_cast<const VS_FIXEDFILEINFO*>(raw);assert(got.version.value==std::to_wstring(HIWORD(fixed->dwFileVersionMS))+L"."+std::to_wstring(LOWORD(fixed->dwFileVersionMS))+L"."+std::to_wstring(HIWORD(fixed->dwFileVersionLS))+L"."+std::to_wstring(LOWORD(fixed->dwFileVersionLS)));
 assert(VerQueryValueW(data.data(),L"\\VarFileInfo\\Translation",&raw,&bytes)&&bytes>=4);const auto translation=static_cast<const WORD*>(raw);wchar_t key[80]{};swprintf_s(key,L"\\StringFileInfo\\%04x%04x\\CompanyName",translation[0],translation[1]);assert(VerQueryValueW(data.data(),key,&raw,&bytes));assert(got.company.value==static_cast<const wchar_t*>(raw));
 std::wcout<<L"PASS owned PE matches neutral Win32 version/company: "<<got.version.value<<L" / "<<got.company.value<<L"\n";
}
}
int wmain(int argc,wchar_t** argv){
 SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);_set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
 using image_metadata::State;
 for(bool x64:{false,true}){
  const auto good=fixture(x64,info());const auto result=read(good);assert(result.version.state==State::Known&&result.version.value==L"1.2.3.4"&&result.company.state==State::Known&&result.company.value==L"Owned fixture");
  // Native where.exe has 16 zero bytes after the declared root block.
  auto padded=info();padded.resize(padded.size()+16,0);const auto linked=read(fixture(x64,padded));assert(linked.version.value==L"1.2.3.4"&&linked.company.value==L"Owned fixture");padded.back()=1;bad(fixture(x64,padded));
  auto absent=read(fixture(x64,info(false,false)));assert(absent.version.state==State::Empty&&absent.company.state==State::Empty);
  auto b=good;const std::size_t dirs=x64?112:96,section=152+(x64?240:224);
  put32(b,152+dirs+16,0);put32(b,152+dirs+20,0);absent=read(b);assert(absent.version.state==State::Empty&&absent.company.state==State::Empty);
  b=good;put32(b,512+16,24);absent=read(b);assert(absent.version.state==State::Empty);
  for(const auto length:{std::size_t(0),std::size_t(63),std::size_t(151),std::size_t(607),std::size_t(700)}){b=good;b.resize(length);bad(b);}
  b=good;put32(b,60,MAXDWORD);bad(b);
  b=good;put16(b,152,0x999);bad(b);
  b=good;put16(b,134,97);bad(b);
  b=good;put32(b,section+20,MAXDWORD);bad(b);
  b=good;put32(b,section+12,0xfffffff0);bad(b);
  b=good;put16(b,134,2);std::copy_n(b.begin()+section,40,b.begin()+section+40);bad(b);
  b=good;put32(b,152+dirs+20,4*1024*1024+1);bad(b);
  b=good;put32(b,512+20,0x80000000);bad(b);
  b=good;put16(b,512+14,2);put32(b,512+24,16);put32(b,512+28,0x80000018);bad(b);
  b=good;put32(b,512+44,0x80000018);bad(b);
  b=good;put16(b,512+24+14,2);bad(b);
  b=good;put32(b,512+68,0x80000048);bad(b);
  b=good;put32(b,512+72,0x13ff);bad(b);
  b=good;put32(b,512+76,4*1024*1024+1);bad(b);
  b=good;put32(b,512+84,1);bad(b);
  b=good;put16(b,608,MAXWORD);bad(b);
  b=good;put16(b,608+2,51);bad(b);
  b=good;put16(b,608+4,2);bad(b);
  b=good;b[608+40]=0;bad(b);
  auto payload=info();const auto company=text(L"Owned fixture");const auto where=std::search(payload.begin(),payload.end(),company.begin(),company.end());assert(where!=payload.end());*(where+static_cast<std::ptrdiff_t>(company.size())-2)=1;bad(fixture(x64,payload));
  payload=info();payload[40]=0;bad(fixture(x64,payload));
  const auto emptyCompany=node(L"CompanyName",1,{});auto emptyStrings=node(L"StringFileInfo",1,{}, {node(L"040904b0",1,{}, {emptyCompany})});
  absent=read(fixture(x64,node(L"VS_VERSION_INFO",0,{}, {emptyStrings})));assert(absent.company.state==State::Empty);
  const auto duplicate=node(L"StringFileInfo",1,{}, {node(L"040904b0",1,{}, {node(L"CompanyName",1,text(L"A")),node(L"companyname",1,text(L"B"))})});bad(fixture(x64,node(L"VS_VERSION_INFO",0,{}, {duplicate})));
  // An unselected language must not hide malformed VERSIONINFO.
  b=good;payload=info();assert(112+2*payload.size()<=1024);std::fill(b.begin()+584,b.end(),BYTE{});put16(b,512+48+14,2);
  put32(b,512+68,80);put32(b,512+72,0x40c);put32(b,512+76,96);
  put32(b,512+80,0x1070);put32(b,512+84,static_cast<DWORD>(payload.size()));put32(b,512+96,static_cast<DWORD>(0x1070+payload.size()));put32(b,512+100,static_cast<DWORD>(payload.size()));
  std::copy(payload.begin(),payload.end(),b.begin()+624);std::copy(payload.begin(),payload.end(),b.begin()+624+payload.size());put32(b,152+dirs+20,static_cast<DWORD>(112+2*payload.size()));
  assert(read(b).company.value==L"Owned fixture");b[624+payload.size()+40]=0;bad(b);
 }
 assert(image_metadata::read_pe_version(INVALID_HANDLE_VALUE,0).version.error==ERROR_INVALID_HANDLE);
 assert(argc==2||argc==3);compare(argv[1]);if(argc==3)compare(argv[2]);std::cout<<"PASS PE32/PE32+ fixtures: values, missing fields, malformed/truncated/overlapping sections, RVA/resource bounds, cycles, duplicates, VERSIONINFO validation; retained handle only\n";
}
