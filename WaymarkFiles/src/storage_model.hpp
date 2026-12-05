#pragma once
#include <cstdint>
// UNC and volume GUID paths are mapped to drive letters by the Win32 caller.
constexpr uint32_t PathDriveMask(const wchar_t* p) {
    if (!p) return 0;
    if ((p[0]==L'\\' && p[1]==L'\\' && p[2]==L'?' && p[3]==L'\\') ||
        (p[0]==L'\\' && p[1]==L'?' && p[2]==L'?' && p[3]==L'\\')) p+=4;
    wchar_t c=p[0];
    if (c>=L'a' && c<=L'z') c=static_cast<wchar_t>(c-L'a'+L'A');
    return c>=L'A' && c<=L'Z' && p[1]==L':' && (p[2]==L'\\' || p[2]==L'/') ? 1u<<static_cast<unsigned>(c-L'A') : 0;
}
struct StorageDelta { uint32_t removed,arrived; };
constexpr StorageDelta CompareStorage(uint32_t previous,uint32_t current) {
    return {previous&~current,current&~previous};
}
constexpr bool StorageAffects(uint32_t dependencies,uint32_t removed) { return (dependencies&removed)!=0; }
