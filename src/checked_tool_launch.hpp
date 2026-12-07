#pragma once
#include "secure_launch.hpp"
#include <bcrypt.h>
#include <cwchar>
#include <string_view>
#pragma comment(lib,"bcrypt.lib")

namespace secure_launch {
struct HashRange {ULONGLONG offset;DWORD size;};

inline std::wstring sha256Ranges(HANDLE file,ULONGLONG length,const std::vector<HashRange>& omit) {
    const auto seek=[&](ULONGLONG offset) {
        LARGE_INTEGER position{};
        position.QuadPart=static_cast<LONGLONG>(offset);
        return SetFilePointerEx(file,position,nullptr,FILE_BEGIN)!=FALSE;
    };
    ULONGLONG previous=0;
    for (const auto& range:omit) {
        if (range.offset<previous||range.offset>length||range.size>length-range.offset) return {};
        previous=range.offset+range.size;
    }
    if (!seek(0)) return {};
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_HASH_HANDLE hash{};
    bool ok=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0 &&
            BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    BYTE buffer[65536], digest[32];
    std::size_t next=0;
    for (ULONGLONG at=0;ok&&at<length;) {
        if (next<omit.size()&&at==omit[next].offset) {
            at+=omit[next++].size;
            ok=seek(at);
            continue;
        }
        const auto end=next<omit.size()?omit[next].offset:length;
        const auto want=static_cast<DWORD>(end-at<sizeof(buffer)?end-at:sizeof(buffer));
        DWORD read=0;
        ok=ReadFile(file,buffer,want,&read,nullptr)&&read==want&&
           BCryptHashData(hash,buffer,read,0)>=0;
        at+=read;
    }
    ok=ok&&BCryptFinishHash(hash,digest,sizeof(digest),0)>=0;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm,0);
    if (!ok) return {};
    std::wstring result;
    for (BYTE byte:digest) {
        result+=L"0123456789abcdef"[byte>>4];
        result+=L"0123456789abcdef"[byte&15];
    }
    return result;
}

inline std::wstring sha256(HANDLE file,ULONGLONG skip=0,DWORD skipBytes=0) {
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(file,&length)) return {};
    if (!skipBytes) return sha256Ranges(file,static_cast<ULONGLONG>(length.QuadPart),{});
    return sha256Ranges(file,static_cast<ULONGLONG>(length.QuadPart),{{skip,skipBytes}});
}

inline bool check(const std::wstring& path,std::wstring_view expected,std::vector<Pin>& held) {
    Pin pin;
    if (expected.size()!=64 || !pin.open(path) || sha256(pin.file.value)!=expected) return false;
    held.push_back(std::move(pin));
    return true;
}

inline DWORD create(const std::wstring& path,std::wstring_view args,int show=SW_SHOWNORMAL) {
    std::wstring line=L"\""+path+L"\"";
    if (!args.empty()) {line+=L' ';line+=args;}
    const auto root=pathRoot(path), slash=path.find_last_of(L'\\');
    const auto directory=path.substr(0,slash<root?root:slash);
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags=STARTF_USESHOWWINDOW;
    startup.wShowWindow=static_cast<WORD>(show);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(path.c_str(),line.data(),nullptr,nullptr,FALSE,0,nullptr,
                        directory.c_str(),&startup,&process)) return GetLastError();
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return ERROR_SUCCESS;
}
}

namespace checked_tools {
// The release stage fills the reserved image bytes after linking. Each copy
// lives in the executable's mapped image. Its hash covers all bytes outside
// this slot, and a launch compares the entire slot byte for byte as well.
inline constexpr DWORD catalogSize=49152;
inline const volatile char catalog[catalogSize]="WAYMARK-LAUNCH-CATALOG-20261206\n";
inline constexpr std::string_view magic="WAYMARK-LAUNCH-CATALOG-20261206\n";

inline std::string catalogBytes() {
    std::string bytes(catalogSize,'\0');
    for (DWORD i=0;i<catalogSize;++i) bytes[i]=catalog[i];
    return bytes;
}
inline bool equal(std::wstring_view a,std::wstring_view b) {
    return CompareStringOrdinal(a.data(),static_cast<int>(a.size()),b.data(),
                                static_cast<int>(b.size()),TRUE)==CSTR_EQUAL;
}
inline std::wstring fullPath(const std::wstring& path) {
    wchar_t full[32768]{};
    const auto count=GetFullPathNameW(path.c_str(),_countof(full),full,nullptr);
    return count&&count<_countof(full)?std::wstring(full,count):std::wstring();
}
inline std::wstring root() {
    wchar_t module[32768]{};
    const auto length=GetModuleFileNameW(nullptr,module,_countof(module));
    if (!length||length>=_countof(module)) return {};
    std::wstring path(module,length);
    auto directory=path.substr(0,path.find_last_of(L'\\'));
    auto arch=directory.find_last_of(L'\\');
    if(arch!=directory.npos&&equal(std::wstring_view(directory).substr(arch+1),L"Processes"))
        arch=directory.find_last_of(L'\\',arch-1);
    const auto group=arch==directory.npos?arch:directory.find_last_of(L'\\',arch-1);
    if (group!=directory.npos&&group>=5&&
        equal(std::wstring_view(directory).substr(group-5,5),L"\\Apps"))
        return directory.substr(0,group-5);
    return directory;
}

struct Entry {
    std::wstring name,digest;
    ULONGLONG offset=0;
};
inline bool readCatalog(const std::string& bytes,std::vector<Entry>& entries) {
    if (bytes.compare(0,magic.size(),magic)!=0) return false;
    for (auto at=magic.size();at<bytes.size()&&bytes[at];) {
        const auto first=bytes.find('\t',at);
        const auto second=first==bytes.npos?first:bytes.find('\t',first+1);
        const auto end=second==bytes.npos?second:bytes.find('\n',second+1);
        if (end==bytes.npos||second-first!=65||end==second+1||end-second>12) return false;
        const auto number=bytes.substr(second+1,end-second-1);
        if (number.find_first_not_of("0123456789")!=number.npos) return false;
        entries.push_back({std::wstring(bytes.begin()+at,bytes.begin()+first),
                           std::wstring(bytes.begin()+first+1,bytes.begin()+second),
                           _strtoui64(number.c_str(),nullptr,10)});
        at=end+1;
    }
    return !entries.empty();
}
inline bool checkEntry(const std::wstring& base,const Entry& entry,const std::string& expected,
                       std::vector<secure_launch::Pin>& held) {
    const auto path=base+L"\\"+entry.name;
    if (!entry.offset) return secure_launch::check(path,entry.digest,held);
    secure_launch::Pin pin;
    if (!pin.open(path)||secure_launch::sha256(pin.file.value,entry.offset,catalogSize)!=entry.digest)
        return false;
    LARGE_INTEGER at{};
    at.QuadPart=static_cast<LONGLONG>(entry.offset);
    std::string actual(catalogSize,'\0');
    DWORD read=0;
    if (!SetFilePointerEx(pin.file.value,at,nullptr,FILE_BEGIN)||
        !ReadFile(pin.file.value,actual.data(),catalogSize,&read,nullptr)||
        read!=catalogSize||actual!=expected) return false;
    held.push_back(std::move(pin));
    return true;
}

inline bool pin(const std::wstring& base,const std::wstring& target,
                std::vector<secure_launch::Pin>& held,std::wstring& executable) {
    auto path=fullPath(target);
    auto normalBase=fullPath(base);
    if (base.empty()||normalBase.empty()) return false;
    if (normalBase.back()!=L'\\') normalBase+=L'\\';
    if (path.size()<=normalBase.size()||
        !equal(std::wstring_view(path).substr(0,normalBase.size()),normalBase)) return false;
    const auto relative=path.substr(normalBase.size());
    normalBase=secure_launch::launchPath(normalBase.substr(0,normalBase.size()-
        (secure_launch::pathRoot(normalBase)==normalBase.size()?0:1)));
    if (normalBase.empty()) return false;
    if (normalBase.back()==L'\\') normalBase.pop_back();
    const auto slash=relative.find_last_of(L'\\');
    const auto directory=slash==relative.npos?std::wstring():relative.substr(0,slash+1);
    const auto bytes=catalogBytes();
    std::vector<Entry> entries;
    if (!readCatalog(bytes,entries)) return false;
    std::vector<secure_launch::Pin> verified;
    std::wstring imagePath;
    for (const auto& entry:entries) {
        const bool image=equal(entry.name,relative);
        const bool directDll=entry.name.size()>directory.size()+4&&
            (directory.empty()||equal(std::wstring_view(entry.name).substr(0,directory.size()),directory))&&
            entry.name.find(L'\\',directory.size())==entry.name.npos&&
            equal(std::wstring_view(entry.name).substr(entry.name.size()-4),L".dll");
        const bool worker=entry.name.size()>directory.size()&&
            equal(std::wstring_view(entry.name).substr(0,directory.size()),directory)&&
            std::wstring_view(entry.name).substr(directory.size()).find(L"WaymarkProcessEnv-")==0&&
            std::wstring_view(relative).find(L"WaymarkProcesses.exe")!=relative.npos;
        const bool archive=std::wstring_view(relative).find(L"WaymarkFileManager.exe")!=relative.npos&&
            std::wstring_view(entry.name).find(directory+L"Archive\\")==0;
        if (image||directDll||worker||archive) {
            if (!checkEntry(normalBase,entry,bytes,verified)) return false;
            if (image) imagePath=verified.back().path;
        }
    }
    if (imagePath.empty()) return false;
    executable=std::move(imagePath);
    held=std::move(verified);
    return true;
}
inline std::wstring blocked(const std::wstring& tool) {
    return L"Waymark blocked "+tool+
        L" because its files could not be verified. Re-extract Waymark or reinstall it from a trusted copy.";
}
inline DWORD start(const std::wstring& base,const std::wstring& target,const wchar_t* args,
                   int show=SW_SHOWNORMAL) {
    std::vector<secure_launch::Pin> held;
    std::wstring image;
    if (!pin(base,target,held,image)) return ERROR_INVALID_IMAGE_HASH;
    return secure_launch::create(image,args?args:L"",show);
}
}
