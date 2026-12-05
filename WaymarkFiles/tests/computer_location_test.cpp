#include "../src/computer_location.hpp"
#include "../src/navigation_model.hpp"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cstdio>

wchar_t* CloneNavigationPath(const wchar_t* path) {
    auto length=std::wcslen(path)+1;
    auto copy=static_cast<wchar_t*>(std::malloc(length*sizeof(wchar_t)));
    if (copy) std::wmemcpy(copy,path,length);
    return copy;
}
void ReleaseNavigationPath(wchar_t* pointer) { std::free(pointer); }
int main() {
    assert(IsComputerLocation(L"This PC") && IsComputerLocation(L"this pc") && IsComputerLocation(L"My Computer"));
    const wchar_t* folders[]={nullptr,L"",L"C:\\",L"C:\\Windows\\System32",L"C:\\This PC",L"\\\\server\\This PC",L"This PC\\folder",L"My Computer2"};
    for (auto folder:folders) assert(!IsComputerLocation(folder));
    NavigationHistory<24> history;
    assert(history.Push(L"C:\\Windows\\System32") && history.Push(ComputerLocation) && history.Push(L"E:\\"));
    assert(std::wcscmp(history.Target(-1),ComputerLocation)==0);
    history.Move(-1); assert(IsComputerLocation(history.Current()));
    assert(std::wcscmp(history.Target(1),L"E:\\")==0);
    history.Move(-1); assert(std::wcscmp(history.Current(),L"C:\\Windows\\System32")==0);
    history.Clear();
    std::puts("PASS: virtual drive-home aliases do not match filesystem paths; back/forward crosses home without losing real addresses");
}
