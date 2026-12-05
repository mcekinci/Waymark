#include "../src/name_patterns.hpp"
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
static bool Same(wchar_t a,wchar_t b) {
    if (a>=L'A' && a<=L'Z') a+=L'a'-L'A';
    if (b>=L'A' && b<=L'Z') b+=L'a'-L'A';
    return a==b;
}
static bool Reference(const std::wstring& name,const std::wstring& pattern) {
    bool dp[33][33]={}; dp[0][0]=true;
    for (unsigned p=1;p<=pattern.size();++p) {
        if (pattern[p-1]==L'*') dp[0][p]=dp[0][p-1];
        for (unsigned n=1;n<=name.size();++n)
            dp[n][p]=pattern[p-1]==L'*' ? dp[n][p-1]||dp[n-1][p] :
                (pattern[p-1]==L'?' || Same(name[n-1],pattern[p-1])) && dp[n-1][p-1];
    }
    return dp[name.size()][pattern.size()];
}
int main() {
    assert(NameMatches(L"photo.JPG",L"*.jpg;*.png",false,Same));
    assert(!NameMatches(L"notes.txt",L"*.jpg;*.png",false,Same));
    assert(NameMatches(L"temp-1",L"cache;temp*",false,Same));
    assert(NameMatches(L"資料.txt",L"資料.???",false,Same));
    assert(NameMatches(L"x",L"",true,Same) && !NameMatches(L"x",L"",false,Same));
    assert(!NameMatches(L"x",L";;",false,Same));
    unsigned random=7;
    for (unsigned i=0;i<25000;++i) {
        std::wstring name,pattern;
        for (unsigned n=0;n<i%17;++n) { random=random*1664525u+1013904223u; name+=L"AbC"[random%3]; }
        for (unsigned p=0;p<(i/17)%17;++p) { random=random*1664525u+1013904223u; pattern+=L"*?aBc"[random%5]; }
        assert(NameWildcard(name.c_str(),pattern.c_str(),static_cast<unsigned>(pattern.size()),Same)==Reference(name,pattern));
    }
    std::puts("PASS: name include/exclude lists, wildcards, Unicode literals, 25000 comparisons against a separate DP matcher");
}

