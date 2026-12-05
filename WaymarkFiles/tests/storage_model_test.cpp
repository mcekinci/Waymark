#include "../src/storage_model.hpp"
#include <cassert>
#include <cstdio>
#include <cwchar>
int main() {
    const wchar_t* invalid[]={nullptr,L"",L"\\",L"\\\\",L"\\\\?",L"\\\\?\\",L"\\?",L"\\??",L"\\??\\",L"C",L"C:",L"C:file",L"1:\\",L"[ :\\",L"\\\\server\\share",L"\\\\?\\Volume{abc}\\folder"};
    for (auto p:invalid) assert(!PathDriveMask(p));
    unsigned cases=0;
    for (unsigned i=0;i<26;++i) {
        wchar_t path[]={static_cast<wchar_t>(L'A'+i),L':',L'\\',0};
        const auto bit=1u<<i;
        assert(PathDriveMask(path)==bit);
        path[0]=static_cast<wchar_t>(L'a'+i); path[2]=L'/';
        assert(PathDriveMask(path)==bit);
        wchar_t extended[16]=L"\\\\?\\"; std::wcscat(extended,path);
        assert(PathDriveMask(extended)==bit);
        extended[1]=L'?'; assert(PathDriveMask(extended)==bit);
        for (unsigned j=0;j<26;++j) {
            const auto other=1u<<j;
            auto removal=CompareStorage(bit|other,other);
            assert(removal.removed==(bit&~other) && !removal.arrived);
            auto arrival=CompareStorage(other,bit|other);
            assert(!arrival.removed && arrival.arrived==(bit&~other));
            assert(StorageAffects(bit,other)==(i==j));
            assert(StorageAffects(bit|other,other));
            ++cases;
        }
    }
    const auto multi=CompareStorage(0x03ffffffu,0x00000005u);
    assert(multi.removed==0x03fffffau && !multi.arrived);
    const auto unchanged=CompareStorage(0x00555555u,0x00555555u);
    assert(!unchanged.removed && !unchanged.arrived);
    std::printf("PASS: short/invalid paths, DOS/NT/UNC/GUID paths, all letters and %u removal/arrival/dependency pairs\n",cases);
}
