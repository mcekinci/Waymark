#include "../src/session_codec.hpp"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <string>
#include <vector>
static int live=0,failAfter=-1;
void* SessionAllocate(size_t n) {
    if (failAfter==0) return nullptr;
    if (failAfter>0) --failAfter;
    auto p=std::calloc(1,n); if (p) ++live; return p;
}
void SessionRelease(void* p) { if (p) { --live; std::free(p); } }
static void Word(std::vector<uint8_t>& bytes,size_t offset,uint32_t value) {
    for (unsigned i=0;i<4;++i) bytes[offset+i]=static_cast<uint8_t>(value>>(i*8));
}
static void UpdateCrc(std::vector<uint8_t>& bytes,size_t length) { Word(bytes,12,SessionCrc(bytes.data()+16,length-16)); }
int main() {
    SavedSession original; original.view=2; original.splitView=1; original.active=1; original.flags=61;
    original.tabCount[0]=2; original.selected[0]=1; original.favoriteCount=2;
    original.tabs[0][0]={const_cast<char16_t*>(u"C:\\Data"),const_cast<char16_t*>(u"")};
    original.tabs[0][1]={const_cast<char16_t*>(u"D:\\Örnek-ş\\資料"),const_cast<char16_t*>(u"report")};
    original.tabs[1][0]={const_cast<char16_t*>(u"\\\\server\\share"),const_cast<char16_t*>(u".txt")};
    original.favorites[0]=const_cast<char16_t*>(u"D:\\Archive"); original.favorites[1]=const_cast<char16_t*>(u"C:\\Profiles");
    std::vector<uint8_t> bytes(4096),again(4096); size_t length=0,second=0;
    assert(EncodeSession(original,bytes.data(),bytes.size(),length));
    SavedSession decoded; assert(DecodeSession(bytes.data(),length,decoded));
    assert(decoded.flags==61);
    assert(decoded.view==2 && decoded.splitView==1 && decoded.active==1 && decoded.tabCount[0]==2 && decoded.selected[0]==1);
    assert(std::u16string(decoded.tabs[0][1].path)==u"D:\\Örnek-ş\\資料");
    assert(EncodeSession(decoded,again.data(),again.size(),second) && second==length && !std::memcmp(bytes.data(),again.data(),length));
    FreeSession(decoded); assert(live==0);
    auto v2=bytes; Word(v2,4,2); Word(v2,28,29); UpdateCrc(v2,length);
    SavedSession old; assert(DecodeSession(v2.data(),length,old) && old.flags==29 && old.splitView==1); FreeSession(old); assert(live==0);
    Word(v2,28,61); UpdateCrc(v2,length); SavedSession badFlags; assert(!DecodeSession(v2.data(),length,badFlags) && live==0);
    // Prior schema has no remembered split orientation. Preserve tabs/data,
    // derive orientation from an existing dual-pane view, default stacked for single.
    auto legacy=bytes; legacy.erase(legacy.begin()+32,legacy.begin()+36);
    size_t legacyLength=length-4;
    Word(legacy,4,1); Word(legacy,28,29); Word(legacy,8,static_cast<uint32_t>(legacyLength-16)); UpdateCrc(legacy,legacyLength);
    SavedSession migrated; assert(DecodeSession(legacy.data(),legacyLength,migrated));
    assert(migrated.view==2 && migrated.splitView==0 && migrated.active==1 && migrated.favoriteCount==2 &&
        std::u16string(migrated.tabs[0][1].path)==u"D:\\Örnek-ş\\資料");
    FreeSession(migrated); assert(live==0);
    Word(legacy,16,1); UpdateCrc(legacy,legacyLength);
    SavedSession columns; assert(DecodeSession(legacy.data(),legacyLength,columns));
    assert(columns.view==1 && columns.splitView==1); FreeSession(columns); assert(live==0);
    for (size_t n=0;n<length;++n) { SavedSession s; assert(!DecodeSession(bytes.data(),n,s)); assert(live==0); }
    for (size_t at=16;at<length;++at) {
        auto broken=bytes; broken[at]^=0x80; SavedSession s;
        assert(!DecodeSession(broken.data(),length,s)); assert(live==0);
    }
    for (size_t at:{size_t(16),size_t(32),size_t(36),size_t(40)}) {
        auto broken=bytes; Word(broken,at,0xffffffffu); UpdateCrc(broken,length); SavedSession s;
        assert(!DecodeSession(broken.data(),length,s)); assert(live==0);
    }
    for (int allocation=0;allocation<8;++allocation) {
        failAfter=allocation; SavedSession s; assert(!DecodeSession(bytes.data(),length,s)); assert(live==0);
    }
    failAfter=-1;
    auto broken=bytes; Word(broken,4,4); SavedSession unknown; assert(!DecodeSession(broken.data(),length,unknown));
    SavedSession invalid=original; invalid.favoriteCount=13; assert(!EncodeSession(invalid,bytes.data(),bytes.size(),second));
    assert(!EncodeSession(original,bytes.data(),20,second));
    uint32_t random=42;
    for (unsigned sample=0;sample<2000;++sample) {
        unsigned n=sample%257;
        for (unsigned i=0;i<n;++i) { random=random*1664525u+1013904223u; bytes[i]=static_cast<uint8_t>(random>>24); }
        SavedSession s; bool ok=DecodeSession(bytes.data(),n,s); if (ok) FreeSession(s); assert(live==0);
    }
    std::puts("PASS: v3 logarithmic setting + v2/v1 migration, UTF-16 session round-trip, truncation, corruption, invalid bounds/version, allocation failure, 2000 malformed inputs, ownership");
}
