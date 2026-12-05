#pragma once
template<class EqualChar> bool NameWildcard(const wchar_t* text,const wchar_t* pattern,unsigned n,EqualChar equal) {
    unsigned t=0,p=0,star=0xffffffffu,retry=0;
    while (text[t]) {
        if (p<n && pattern[p]!=L'*' && (pattern[p]==L'?' || equal(text[t],pattern[p]))) { ++t; ++p; }
        else if (p<n && pattern[p]==L'*') { star=p++; retry=t; }
        else if (star!=0xffffffffu) { p=star+1; t=++retry; }
        else return false;
    }
    while (p<n && pattern[p]==L'*') ++p;
    return p==n;
}
template<class EqualChar> bool NameMatches(const wchar_t* name,const wchar_t* list,bool empty,EqualChar equal) {
    if (!*list) return empty;
    const wchar_t* start=list;
    for (const wchar_t* p=list;;++p) if (!*p || *p==L';') {
        if (p>start && NameWildcard(name,start,static_cast<unsigned>(p-start),equal)) return true;
        if (!*p) break;
        start=p+1;
    }
    return false;
}
