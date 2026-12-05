#pragma once
#include <stdint.h>
#include <stddef.h>

void* SessionAllocate(size_t bytes);
void SessionRelease(void* pointer);
struct SavedTab { char16_t* path=nullptr; char16_t* filter=nullptr; };
struct SavedSession {
    uint32_t splitView=0;
    uint32_t view=0,active=0,split=500,treeWidths[2]={200,200},flags=21;
    uint32_t tabCount[2]={1,1},selected[2]={},favoriteCount=0;
    SavedTab tabs[2][12];
    char16_t* favorites[12]={};
};
inline void FreeSession(SavedSession& s) {
    for (auto& pane:s.tabs) for (auto& tab:pane) { SessionRelease(tab.path); SessionRelease(tab.filter); tab={}; }
    for (auto& path:s.favorites) { SessionRelease(path); path=nullptr; }
}
inline uint32_t SessionCrc(const uint8_t* bytes,size_t length) {
    uint32_t crc=0xffffffffu;
    for (size_t i=0;i<length;++i) {
        crc^=bytes[i];
        for (unsigned j=0;j<8;++j) crc=(crc>>1)^(0xedb88320u & (0u-(crc&1u)));
    }
    return ~crc;
}
struct SessionWriter {
    uint8_t* data; size_t capacity,position=0; bool ok=true;
    void Word(uint32_t value) {
        if (!ok || capacity-position<4) { ok=false; return; }
        for (unsigned i=0;i<4;++i) data[position++]=static_cast<uint8_t>(value>>(i*8));
    }
    void Text(const char16_t* value,unsigned limit) {
        unsigned length=0;
        if (value) { while (length<=limit && value[length]) ++length; }
        if (length>limit) { ok=false; return; }
        Word(length);
        if (!ok || capacity-position<static_cast<size_t>(length)*2) { ok=false; return; }
        for (unsigned i=0;i<length;++i) {
            uint16_t c=static_cast<uint16_t>(value[i]);
            data[position++]=static_cast<uint8_t>(c); data[position++]=static_cast<uint8_t>(c>>8);
        }
    }
};
struct SessionReader {
    const uint8_t* data; size_t length,position=0; bool ok=true;
    uint32_t Word() {
        if (!ok || length-position<4) { ok=false; return 0; }
        uint32_t value=0; for (unsigned i=0;i<4;++i) value|=static_cast<uint32_t>(data[position++])<<(i*8);
        return value;
    }
    char16_t* Text(unsigned limit) {
        uint32_t n=Word();
        if (!ok || n>limit || length-position<static_cast<size_t>(n)*2) { ok=false; return nullptr; }
        auto value=static_cast<char16_t*>(SessionAllocate((static_cast<size_t>(n)+1)*sizeof(char16_t)));
        if (!value) { ok=false; return nullptr; }
        for (uint32_t i=0;i<n;++i) {
            value[i]=static_cast<char16_t>(data[position]|(static_cast<uint16_t>(data[position+1])<<8)); position+=2;
            if (!value[i]) ok=false;
        }
        value[n]=0; return value;
    }
};
inline bool ValidSession(const SavedSession& s) {
    if (s.splitView>1 || s.view>2 || s.active>1 || s.split>1000 || s.favoriteCount>12 || s.flags>63) return false;
    for (unsigned i=0;i<2;++i) if (s.tabCount[i]<1 || s.tabCount[i]>12 || s.selected[i]>=s.tabCount[i] ||
        s.treeWidths[i]<130 || s.treeWidths[i]>280) return false;
    return true;
}
inline bool EncodeSession(const SavedSession& s,uint8_t* data,size_t capacity,size_t& length) {
    length=0; if (!ValidSession(s) || capacity<16) return false;
    SessionWriter w={data,capacity};
    w.Word(0x534b4d57); w.Word(3); w.Word(0); w.Word(0);
    w.Word(s.view); w.Word(s.active); w.Word(s.split); w.Word(s.flags); w.Word(s.splitView);
    for (unsigned i=0;i<2;++i) {
        w.Word(s.treeWidths[i]); w.Word(s.tabCount[i]); w.Word(s.selected[i]);
        for (unsigned j=0;j<s.tabCount[i];++j) { w.Text(s.tabs[i][j].path,32767); w.Text(s.tabs[i][j].filter,127); }
    }
    w.Word(s.favoriteCount);
    for (unsigned i=0;i<s.favoriteCount;++i) w.Text(s.favorites[i],32767);
    if (!w.ok || w.position>4*1024*1024) return false;
    length=w.position;
    SessionWriter header={data+8,8}; header.Word(static_cast<uint32_t>(length-16)); header.Word(SessionCrc(data+16,length-16));
    return true;
}
// Decode into an empty session. Failed decodes release all partially read strings.
inline bool DecodeSession(const uint8_t* data,size_t length,SavedSession& s) {
    if (length<16 || length>4*1024*1024) return false;
    SessionReader r={data,length};
    uint32_t magic=r.Word(),version=r.Word();
    if (magic!=0x534b4d57 || (version!=1 && version!=2 && version!=3) || r.Word()!=length-16 || r.Word()!=SessionCrc(data+16,length-16)) return false;
    s.view=r.Word(); s.active=r.Word(); s.split=r.Word(); s.flags=r.Word();
    if (version<3 && s.flags>31) return false;
    s.splitView=version>=2 ? r.Word() : s.view==1 ? 1u : 0u;
    for (unsigned i=0;i<2 && r.ok;++i) {
        s.treeWidths[i]=r.Word(); s.tabCount[i]=r.Word(); s.selected[i]=r.Word();
        if (s.tabCount[i]<1 || s.tabCount[i]>12 || s.selected[i]>=s.tabCount[i]) { r.ok=false; break; }
        for (unsigned j=0;j<s.tabCount[i] && r.ok;++j) { s.tabs[i][j].path=r.Text(32767); s.tabs[i][j].filter=r.Text(127); }
    }
    s.favoriteCount=r.Word();
    if (s.favoriteCount>12) r.ok=false;
    for (unsigned i=0;i<s.favoriteCount && r.ok;++i) s.favorites[i]=r.Text(32767);
    if (!r.ok || r.position!=length || !ValidSession(s)) { FreeSession(s); return false; }
    return true;
}
