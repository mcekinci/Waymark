// Execute only the shipped source-path thunk with recording API callbacks.
// No proprietary analyzer code, driver loading, or service operation executes.
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
static std::wstring modulePath,assigned;static bool heapFail,truncate;static std::string missing;static unsigned allocations,frees;
static void check(bool value,const char* why){if(!value){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
static HANDLE WINAPI Heap(){return reinterpret_cast<HANDLE>(1);}
static LPVOID WINAPI Allocate(HANDLE,DWORD,SIZE_T bytes){if(heapFail)return nullptr;++allocations;return std::calloc(1,bytes);}
static BOOL WINAPI Free(HANDLE,DWORD,LPVOID data){++frees;std::free(data);return TRUE;}
static DWORD WINAPI Filename(HMODULE,LPWSTR out,DWORD count){if(truncate||modulePath.size()>=count)return count;std::memcpy(out,modulePath.c_str(),(modulePath.size()+1)*sizeof(wchar_t));return static_cast<DWORD>(modulePath.size());}
static HMODULE WINAPI Module(LPCWSTR){return reinterpret_cast<HMODULE>(2);}
static FARPROC WINAPI Resolve(HMODULE,LPCSTR name){
 if(missing==name)return nullptr;
 if(!std::strcmp(name,"GetProcessHeap"))return reinterpret_cast<FARPROC>(Heap);
 if(!std::strcmp(name,"HeapAlloc"))return reinterpret_cast<FARPROC>(Allocate);
 if(!std::strcmp(name,"HeapFree"))return reinterpret_cast<FARPROC>(Free);
 if(!std::strcmp(name,"GetModuleFileNameW"))return reinterpret_cast<FARPROC>(Filename);
 return nullptr;
}
#ifdef _WIN64
static void* Assign(void* destination,const wchar_t* value){assigned=value;*static_cast<const wchar_t**>(destination)=assigned.c_str();return destination;}
using Thunk=void* (*)(void*,const wchar_t*);
#else
static void* __fastcall Assign(void* destination,void*,const wchar_t* value){assigned=value;*static_cast<const wchar_t**>(destination)=assigned.c_str();return destination;}
using Thunk=void* (__thiscall *)(void*,const wchar_t*);
#endif
int main(int argc,char** argv){
 check(argc==6||argc==7,"binary, four RVAs and optional relocation test");bool relocate=argc==7;std::ifstream f(argv[1],std::ios::binary);std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(f),{}};
 check(bytes.size()>4096,"fixture");auto dos=reinterpret_cast<IMAGE_DOS_HEADER*>(bytes.data());auto nt=reinterpret_cast<IMAGE_NT_HEADERS*>(bytes.data()+dos->e_lfanew);
 check(nt->OptionalHeader.Magic==IMAGE_NT_OPTIONAL_HDR_MAGIC,"native fixture architecture");
 auto image=static_cast<unsigned char*>(VirtualAlloc(relocate?nullptr:reinterpret_cast<void*>(nt->OptionalHeader.ImageBase),nt->OptionalHeader.SizeOfImage,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
 if(!image&&!relocate){std::cerr<<"SKIP preferred base is occupied by the host process\n";return 77;}check(image!=nullptr,"image base available");
 std::memcpy(image,bytes.data(),nt->OptionalHeader.SizeOfHeaders);auto section=IMAGE_FIRST_SECTION(nt);
 for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i)if(section[i].SizeOfRawData)std::memcpy(image+section[i].VirtualAddress,bytes.data()+section[i].PointerToRawData,section[i].SizeOfRawData);
 if(relocate){
  auto delta=reinterpret_cast<uintptr_t>(image)-static_cast<uintptr_t>(nt->OptionalHeader.ImageBase);check(delta!=0,"different load address");
  auto directory=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];DWORD at=0;
  while(at+sizeof(IMAGE_BASE_RELOCATION)<=directory.Size){
   auto block=reinterpret_cast<IMAGE_BASE_RELOCATION*>(image+directory.VirtualAddress+at);if(!block->SizeOfBlock)break;
   check(block->SizeOfBlock>=8&&at+block->SizeOfBlock<=directory.Size,"relocation bounds");auto entries=reinterpret_cast<WORD*>(block+1);
   for(DWORD j=0;j<(block->SizeOfBlock-8)/2;++j){auto kind=entries[j]>>12;auto location=image+block->VirtualAddress+(entries[j]&4095);
    if(kind==IMAGE_REL_BASED_HIGHLOW)*reinterpret_cast<DWORD*>(location)+=static_cast<DWORD>(delta);
    else if(kind==IMAGE_REL_BASED_DIR64)*reinterpret_cast<ULONGLONG*>(location)+=delta;
    else check(kind==0,"supported relocation");
   }
   at+=block->SizeOfBlock;
  }
 }
 *reinterpret_cast<void**>(image+std::stoul(argv[3]))=reinterpret_cast<void*>(Resolve);
 *reinterpret_cast<void**>(image+std::stoul(argv[4]))=reinterpret_cast<void*>(Module);
 *reinterpret_cast<void**>(image+std::stoul(argv[5]))=reinterpret_cast<void*>(Assign);
 auto target=image+std::stoul(argv[2]);std::vector<unsigned char> bridge;
#ifdef _WIN64
 // Recreate the original analyzer's frame with its CString at [rsp+58h].
 bridge={0x48,0x81,0xec,0x88,0,0,0,0x48,0xb8};auto address=reinterpret_cast<uintptr_t>(target);
 for(unsigned i=0;i<8;++i)bridge.push_back(static_cast<unsigned char>(address>>(8*i)));
 for(auto b:{0xff,0xd0,0x48,0x8b,0xc1,0x48,0x81,0xc4,0x88,0,0,0,0xc3})bridge.push_back(static_cast<unsigned char>(b));
#else
 // x86 uses [ebp-70h], EDX=source text and EDI=FileExists after the hook.
 bridge={0x55,0x8b,0xec,0x57,0x81,0xec,0x90,0,0,0,0xb8};auto address=reinterpret_cast<uintptr_t>(target);
 for(unsigned i=0;i<4;++i)bridge.push_back(static_cast<unsigned char>(address>>(8*i)));
 for(auto b:{0xff,0xd0,0x8b,0xc2,0x81,0xc4,0x90,0,0,0,0x5f,0x5d,0xc2,0x04,0})bridge.push_back(static_cast<unsigned char>(b));
#endif
 auto executable=VirtualAlloc(nullptr,bridge.size(),MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE);check(executable!=nullptr,"frame bridge");std::memcpy(executable,bridge.data(),bridge.size());auto thunk=reinterpret_cast<Thunk>(executable);unsigned scenarios=0;
 auto run=[&](const std::wstring& path,const std::wstring& expected){modulePath=path;assigned=L"untouched";auto result=static_cast<const wchar_t*>(thunk(nullptr,nullptr));check(result&&std::wstring(result)==expected,"native frame and source-register ABI");check(assigned==expected,"executable-relative source path");++scenarios;};
 run(L"C:\\Tools\\process-analyzer.exe",L"C:\\Tools\\GSProc.sys");
 run(L"D:\\D\u00e9plac\u00e9 \u6d4b\u8bd5\\process-analyzer.exe",L"D:\\D\u00e9plac\u00e9 \u6d4b\u8bd5\\GSProc.sys");
 run(L"\\\\server\\share\\Apps\\process-analyzer.exe",L"\\\\server\\share\\Apps\\GSProc.sys");
 run(L"process-analyzer.exe",L"");
 truncate=true;run(L"C:\\Tools\\process-analyzer.exe",L"");truncate=false;
 heapFail=true;run(L"C:\\Tools\\process-analyzer.exe",L"");heapFail=false;
 missing="GetModuleFileNameW";run(L"C:\\Tools\\process-analyzer.exe",L"");missing.clear();
 run(L"\\\\?\\C:\\"+std::wstring(32730,L'a')+L"\\process-analyzer.exe",L"\\\\?\\C:\\"+std::wstring(32730,L'a')+L"\\GSProc.sys");
 check(allocations==frees,"heap cleanup");VirtualFree(image,0,MEM_RELEASE);VirtualFree(executable,0,MEM_RELEASE);
 std::cout<<"PASS: "<<scenarios<<" shipped driver-source thunk scenarios ("<<(relocate?"relocated":"preferred")<<" base); no driver/service actions executed.\n";
}
