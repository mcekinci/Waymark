#pragma once

// A virtual navigation location, never a filesystem source or destination.
constexpr wchar_t ComputerLocation[]=L"This PC";
constexpr bool LocationNameEquals(const wchar_t* a,const wchar_t* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        wchar_t x=*a++,y=*b++;
        if (x>=L'A' && x<=L'Z') x=static_cast<wchar_t>(x-L'A'+L'a');
        if (y>=L'A' && y<=L'Z') y=static_cast<wchar_t>(y-L'A'+L'a');
        if (x!=y) return false;
    }
    return *a==*b;
}
constexpr bool IsComputerLocation(const wchar_t* path) {
    return LocationNameEquals(path,ComputerLocation) || LocationNameEquals(path,L"My Computer");
}
