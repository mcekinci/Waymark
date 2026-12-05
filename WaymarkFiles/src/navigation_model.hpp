#pragma once

// Kept independent of Win32 so branching, bounds, and ownership can be checked
// on the build host as well as in the native application.
wchar_t* CloneNavigationPath(const wchar_t* path);
void ReleaseNavigationPath(wchar_t* path);

template<unsigned Capacity> struct NavigationHistory {
    wchar_t* entries[Capacity]{};
    unsigned count{}, position{};
    const wchar_t* Current() const { return count ? entries[position] : nullptr; }
    const wchar_t* Target(int direction) const {
        if (direction<0) return position ? entries[position-1] : nullptr;
        return count && position+1<count ? entries[position+1] : nullptr;
    }
    bool Push(const wchar_t* path) {
        if (!path || !*path) return false;
        const wchar_t* current=Current();
        if (current) {
            unsigned i=0;
            while (path[i] && current[i]==path[i]) ++i;
            if (!path[i] && !current[i]) return true;
        }
        wchar_t* copy=CloneNavigationPath(path);
        if (!copy) return false; // Preserve the existing branch on allocation failure.
        while (count && count>position+1) ReleaseNavigationPath(entries[--count]);
        if (count==Capacity) {
            ReleaseNavigationPath(entries[0]);
            for (unsigned i=1;i<count;++i) entries[i-1]=entries[i];
            --count;
        }
        entries[count++]=copy; position=count-1; return true;
    }
    bool Move(int direction) {
        if (!Target(direction)) return false;
        if (direction<0) --position; else ++position;
        return true;
    }
    void Clear() {
        while (count) { ReleaseNavigationPath(entries[--count]); entries[count]=nullptr; }
        position=0;
    }
};
