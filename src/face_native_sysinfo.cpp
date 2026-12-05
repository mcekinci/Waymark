// Original FACE SMBIOS compatibility adapter; deliberately inventory-only.
// No task dispatcher, scripts, repairs, scanner, driver or elevation entrypoint.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <wincrypt.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <io.h>
#include <fcntl.h>
#include "face_native_status.hpp"
#include "face_native_decode.hpp"
#include "face_native_runtime_hashes.hpp"
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"advapi32.lib")

namespace {
constexpr char coreHash[]="286adcc163970a9a6d21c4e6962e83ccdfe10647c9fc562c33ba72a57e71540b";
struct Record { unsigned char type, length; unsigned short handle; };
static_assert(sizeof(Record)==4);
struct Collected { Record header; face_native::Fields fields; };
struct Context { std::vector<Collected> records; bool malformed=false; };
std::string clean(const char* value,size_t length) {
    std::string result;
    for(size_t i=0;i<length;++i){unsigned char c=value[i];result.push_back(c<32||c==127?' ':c>=128?'?':char(c));}
    return result;
}
void jsonString(const std::string& text) {
    std::putchar('"');for(char c:text){if(c=='"'||c=='\\')std::putchar('\\');std::putchar(c);}std::putchar('"');
}
// Read the pinned VC90 iterator-debug vector layout (begin/end at 24/32).
// Copy borrowed strings during callback; never own/free original CRT objects.
int callback(Record* header, void* nativeStrings, __int64 data) noexcept {
    auto& context=*reinterpret_cast<Context*>(data);
    if(!header || header->length<4 || context.records.size()>=65536) {
        context.malformed=true; return 0;
    }
    try {
        if(!nativeStrings){context.malformed=true;return 0;}
        uintptr_t begin=0,end=0;
        std::memcpy(&begin,static_cast<unsigned char*>(nativeStrings)+24,8);
        std::memcpy(&end,static_cast<unsigned char*>(nativeStrings)+32,8);
        if(end<begin || (end-begin)%8 || (end-begin)/8>256){context.malformed=true;return 0;}
        std::vector<std::string> strings;
        for(uintptr_t slot=begin;slot<end;slot+=8) {
            const char* text=nullptr;std::memcpy(&text,reinterpret_cast<void*>(slot),8);
            if(!text){context.malformed=true;return 0;}
            size_t length=strnlen_s(text,1024);
            if(length==1024){context.malformed=true;return 0;}
            strings.push_back(clean(text,length));
        }
        context.records.push_back({*header,face_native::decode(reinterpret_cast<unsigned char*>(header),header->length,strings)});
    }
    catch(...) { context.malformed=true; return 0; }
    return 1;
}
bool knownFile(HANDLE file,const char* expected) {
    HCRYPTPROV provider=0;HCRYPTHASH hash=0;
    if(!CryptAcquireContextW(&provider,nullptr,MS_ENH_RSA_AES_PROV_W,PROV_RSA_AES,CRYPT_VERIFYCONTEXT))return false;
    bool ok=CryptCreateHash(provider,CALG_SHA_256,0,0,&hash)!=FALSE;
    unsigned char buffer[32768],digest[32]; DWORD read=0;
    while(ok) {
        if(!ReadFile(file,buffer,sizeof(buffer),&read,nullptr)){ok=false;break;}
        if(!read)break;
        ok=CryptHashData(hash,buffer,read,0)!=FALSE;
    }
    DWORD digestBytes=sizeof(digest);
    if(ok)ok=CryptGetHashParam(hash,HP_HASHVAL,digest,&digestBytes,0)!=FALSE&&digestBytes==sizeof(digest);
    if(hash)CryptDestroyHash(hash);
    CryptReleaseContext(provider,0);
    if(!ok)return false;
    char hex[65]{};
    for(unsigned i=0;i<32;++i)sprintf_s(hex+i*2,sizeof(hex)-i*2,"%02x",digest[i]);
    return std::strcmp(hex,expected)==0;
}
struct RuntimeLocks {
    std::vector<HANDLE> files;
    ~RuntimeLocks(){for(HANDLE file:files)CloseHandle(file);}
};
bool sameLoadedFile(HMODULE module,HANDLE expected) {
    wchar_t path[32768];DWORD length=GetModuleFileNameW(module,path,32768);
    if(!length||length>=32768)return false;
    HANDLE actual=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(actual==INVALID_HANDLE_VALUE)return false;
    BY_HANDLE_FILE_INFORMATION a{},b{};
    bool equal=GetFileInformationByHandle(actual,&a)&&GetFileInformationByHandle(expected,&b)
        &&a.dwVolumeSerialNumber==b.dwVolumeSerialNumber&&a.nFileIndexHigh==b.nFileIndexHigh&&a.nFileIndexLow==b.nFileIndexLow;
    CloseHandle(actual);return equal;
}
int run(const wchar_t* path,bool report=false) {
    if(report && _setmode(_fileno(stdout),_O_BINARY)==-1)return 18;
    static_assert(sizeof(void*)==8,"Original core adapter requires x64");
    std::wstring directory=path;
    auto slash=directory.find_last_of(L"\\/");
    if(slash==std::wstring::npos)return 3;
    directory.resize(slash+1);
    if(_wcsicmp((directory+L"wm-core.dll").c_str(),path)!=0)return 3;
    // Neither application directory nor CWD participates in native/dynamic loads.
    if(!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32))return 12;
    // Hold every verified original file without write/delete sharing through unload.
    RuntimeLocks locks;
    for(const auto& entry:face_native::runtimeFiles){
        HANDLE file=CreateFileW((directory+entry.name).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)return 10;
        locks.files.push_back(file);
        if(!knownFile(file,entry.sha256))return 11;
    }
    // The pinned core's embedded activation context binds VC90 CRT through the
    // two verified private assembly manifests. Loading CRT directly without that
    // context is invalid (R6034). All other imports/dynamic bare names search only
    // System32; application directory and CWD are never search candidates.
    HMODULE core=LoadLibraryExW(path,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!core)return 13;
    if(!sameLoadedFile(core,locks.files[0])){FreeLibrary(core);return 13;}
    for(const wchar_t* name:{L"msvcr90.dll",L"msvcp90.dll"}) {
        HANDLE verified=nullptr;
        for(size_t i=0;i<sizeof(face_native::runtimeFiles)/sizeof(face_native::runtimeFiles[0]);++i)
            if(_wcsicmp(face_native::runtimeFiles[i].name,name)==0)verified=locks.files[i];
        HMODULE module=GetModuleHandleW((directory+name).c_str());
        if(!module||!verified||!sameLoadedFile(module,verified)){FreeLibrary(core);return 13;}
    }
    using Init=LONG(*)(); using Construct=void*(*)(void*,LONG*); using Destroy=void(*)(void*);
    using Enum=int(*)(int(*)(Record*,void*,__int64),__int64);
    auto initialize=reinterpret_cast<Init>(GetProcAddress(core,"?Initialize@GSCore@@YAJXZ"));
    auto uninitialize=reinterpret_cast<Init>(GetProcAddress(core,"?Uninitialize@GSCore@@YAJXZ"));
    auto construct=reinterpret_cast<Construct>(GetProcAddress(core,"??0CSMBIOS@SMBios@Hardware@@QEAA@AEAJ@Z"));
    auto destroy=reinterpret_cast<Destroy>(GetProcAddress(core,"??1CSMBIOS@SMBios@Hardware@@QEAA@XZ"));
    auto enumerate=reinterpret_cast<Enum>(GetProcAddress(core,"?EnumSMBiosStructures@SMBios@Hardware@@YAHP6AHPEAU_SMBIOS_STRUCTURE_HEADER@@AEAV?$vector@PEADV?$allocator@PEAD@std@@@std@@_J@Z2@Z"));
    if(!initialize||!uninitialize||!construct||!destroy||!enumerate){FreeLibrary(core);return 14;}
    LONG init=initialize();
    if(init<0){FreeLibrary(core);return 15;}
    // The fresh worker owns MTA; never change the UI thread's apartment.
    HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(FAILED(com)){uninitialize();FreeLibrary(core);return 16;}
    alignas(16) unsigned char object[128]{}; LONG output=E_UNEXPECTED,member=E_UNEXPECTED;
    construct(object,&output);std::memcpy(&member,object,sizeof(member));
    LONG effective=face_native::status(output,member,object[4]!=0);
    Context context; int enumResult=0;
    if(effective>=0)enumResult=enumerate(callback,reinterpret_cast<__int64>(&context));
    bool valid=enumResult!=0 && face_native::has_inventory(effective,static_cast<unsigned>(context.records.size()),context.malformed);
    if(report) {
        if(valid) {
            std::printf("Original WDIAG inventory\r\n\r\nInventory collected: %zu SMBIOS records.\r\nCoverage: firmware, system, processor and memory inventory only.\r\nNo health verdict; no hardware tests, scanners, repairs or boot actions were run.\r\nValues are firmware declarations, not independent hardware measurements.\r\n\r\n",context.records.size());
            for(const auto& record:context.records) {
                if(record.fields.empty())continue;
                const char* label=record.header.type==0?"BIOS":record.header.type==1?"System":record.header.type==2?"Mainboard":record.header.type==4?"Processor":"Memory device";
                std::printf("%s (record %u)\r\n",label,record.header.handle);
                for(const auto& field:record.fields)std::printf("  %s: %s\r\n",field.first.c_str(),field.second.c_str());
                std::printf("\r\n");
            }
            std::printf("Method: preserved original CSMBIOS / EnumSMBiosStructures, Task10 method.\r\nOriginal constructor member: 0x%08lX; output/effective status: 0x%08lX / 0x%08lX.\r\nThe full original WDIAG profile scheduler remains unavailable.\r\n",static_cast<unsigned long>(member),static_cast<unsigned long>(output),static_cast<unsigned long>(effective));
        }
    } else {
    std::printf("{\"schema\":1,\"method\":\"original-CSMBIOS-EnumSMBiosStructures\",\"task_id\":10,\"coverage\":\"SMBIOS inventory only\",\"health_tested\":false,\"core_sha256\":\"%s\",\"ctor_output\":%ld,\"member_original\":%ld,\"member_effective\":%ld,\"present\":%s,\"enum_return\":%d,\"malformed\":%s,\"state\":\"%s\",\"records\":[",coreHash,output,member,effective,object[4]?"true":"false",enumResult,context.malformed?"true":"false",valid?"inventory-collected":"unavailable");
    for(size_t i=0;i<context.records.size();++i){
        auto& r=context.records[i];std::printf("%s{\"type\":%u,\"length\":%u,\"handle\":%u,\"fields\":{",i?",":"",r.header.type,r.header.length,r.header.handle);
        for(size_t j=0;j<r.fields.size();++j){if(j)std::putchar(',');jsonString(r.fields[j].first);std::putchar(':');jsonString(r.fields[j].second);}
        std::printf("}}");
    }
    std::printf("]}\n");
    }
    destroy(object);CoUninitialize();uninitialize();FreeLibrary(core);
    return valid?0:17;
}
}
int FaceNativeCollectReport(const wchar_t* path) { return run(path,true); }
#ifndef FACE_NATIVE_GUI
int wmain(int argc,wchar_t** argv) {
    if(argc!=3||wcscmp(argv[1],L"--sysinfo-only")!=0)return 2;
    // This standalone process is the disposable MTA worker. x64 original ABI only.
    static_assert(sizeof(void*)==8,"Original core adapter requires x64");
    if(wcslen(argv[2])<3 || !(argv[2][1]==L':'|| (argv[2][0]==L'\\'&&argv[2][1]==L'\\')))return 3;
    return run(argv[2]);
}

#endif
