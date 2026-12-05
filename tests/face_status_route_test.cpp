// Executes only our injected status bytes in a zeroed synthetic image.
// The fixture runs only the synthetic route and its stubs.
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
static bool haveModule=true,haveBox=true;
static unsigned boxes=0,resolves=0;
static HMODULE WINAPI Module(LPCWSTR name){assert(wcscmp(name,L"user32.dll")==0);return haveModule?reinterpret_cast<HMODULE>(1):nullptr;}
static int WINAPI Box(HWND owner,LPCWSTR text,LPCWSTR title,UINT flags){
 assert(!owner);assert(wcscmp(title,L"Waymark WDIAG - unavailable")==0);
 assert(wcsstr(text,L"WDIAG diagnostics are not ready"));assert(wcsstr(text,L"No diagnostic profile, malware scan, repair or restart was started"));
 assert(!wcsstr(text,L"guide")&&!wcsstr(text,L"Waymark-Help"));assert(flags==(MB_OK|MB_ICONINFORMATION|MB_TASKMODAL));++boxes;return IDOK;
}
static FARPROC WINAPI Resolve(HMODULE module,LPCSTR name){assert(module==reinterpret_cast<HMODULE>(1));assert(strcmp(name,"MessageBoxW")==0);++resolves;return haveBox?reinterpret_cast<FARPROC>(Box):nullptr;}
int wmain(int count,wchar_t** values){
 SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
 _set_error_mode(_OUT_TO_STDERR);_set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
 if(count!=4)return 2;
 std::ifstream input(values[1],std::ios::binary);std::vector<char> bytes{std::istreambuf_iterator<char>(input),{}};
 assert(bytes.size()>sizeof(IMAGE_DOS_HEADER));auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(bytes.data());
 assert(dos->e_magic==IMAGE_DOS_SIGNATURE&&dos->e_lfanew>0&&size_t(dos->e_lfanew)+sizeof(IMAGE_NT_HEADERS)<bytes.size());
 auto nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(bytes.data()+dos->e_lfanew);assert(nt->Signature==IMAGE_NT_SIGNATURE);
 assert(nt->OptionalHeader.Magic==(sizeof(void*)==8?IMAGE_NT_OPTIONAL_HDR64_MAGIC:IMAGE_NT_OPTIONAL_HDR32_MAGIC));
 DWORD size=nt->OptionalHeader.SizeOfImage;assert(size&&size<64*1024*1024);
 auto base=static_cast<BYTE*>(VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(base);
 auto sections=IMAGE_FIRST_SECTION(nt);DWORD status=0,sectionSize=0;
 for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i)if(memcmp(sections[i].Name,".wffstat",8)==0){
  status=sections[i].VirtualAddress;sectionSize=sections[i].SizeOfRawData;
  assert(size_t(sections[i].PointerToRawData)+sectionSize<=bytes.size()&&status+sectionSize<=size);
  memcpy(base+status,bytes.data()+sections[i].PointerToRawData,sectionSize);
 }
 assert(status&&sectionSize);DWORD resolve=wcstoul(values[2],nullptr,0),module=wcstoul(values[3],nullptr,0);
 assert(resolve+sizeof(void*)<=size&&module+sizeof(void*)<=size);
 *reinterpret_cast<decltype(&Resolve)*>(base+resolve)=Resolve;*reinterpret_cast<decltype(&Module)*>(base+module)=Module;
 DWORD previous=0;assert(VirtualProtect(base+status,sectionSize,PAGE_EXECUTE_READ,&previous));FlushInstructionCache(GetCurrentProcess(),base+status,sectionSize);
 auto call=reinterpret_cast<void(__cdecl*)()>(base+status);
 call();assert(boxes==1&&resolves==1);
 haveModule=false;call();assert(boxes==1&&resolves==1);
 haveModule=true;haveBox=false;call();assert(boxes==1&&resolves==2);
 VirtualFree(base,0,MEM_RELEASE);
 std::printf("PASS: dedicated FACE status dispatch and missing API guards, %u-bit; no real UI/guide/engine launched.\n",unsigned(sizeof(void*)*8));
 return 0;
}
