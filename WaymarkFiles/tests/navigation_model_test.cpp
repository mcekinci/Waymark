#include "../src/navigation_model.hpp"
#include <cassert>
#include <cstdlib>
#include <cwchar>
#include <cstdio>
static unsigned allocations=0;
static bool failAllocation=false;
wchar_t* CloneNavigationPath(const wchar_t* path) {
    if (failAllocation) return nullptr;
    auto n=std::wcslen(path)+1;
    auto p=static_cast<wchar_t*>(std::malloc(n*sizeof(wchar_t)));
    if (p) { std::wmemcpy(p,path,n); ++allocations; }
    return p;
}
void ReleaseNavigationPath(wchar_t* p) { if (p) { --allocations; std::free(p); } }
int main() {
    NavigationHistory<3> h{};
    assert(!h.Current() && !h.Move(-1) && !h.Move(1));
    assert(h.Push(L"C:\\") && h.Push(L"C:\\Profiles") && h.Push(L"C:\\Profiles\\Fixture"));
    assert(h.Move(-1));
    failAllocation=true;
    assert(!h.Push(L"D:\\") && h.count==3 && h.Target(1));
    failAllocation=false;
    assert(h.Push(L"D:\\") && h.count==3 && !h.Target(1));
    assert(h.Push(L"E:\\") && h.count==3 && !std::wcscmp(h.entries[0],L"C:\\Profiles"));
    assert(h.Push(L"E:\\") && h.count==3);
    assert(h.Move(-1) && h.Move(-1) && !h.Move(-1));
    assert(!std::wcscmp(h.Current(),L"C:\\Profiles"));
    assert(h.Push(L"\\\\server\\share\\\u8cc7\u6599") && h.count==2);
    h.Clear(); assert(!h.Current() && !h.count && allocations==0);
    std::puts("PASS: navigation branches, capacity, Unicode, allocation failure, ownership");
}
