#include "waymark.hpp"
#include <winioctl.h>
#include "tools.hpp"

// The executable uses the Windows API directly, without a C/C++ runtime DLL.

#ifndef _MSC_VER
extern "C" void* memset(void* destination, int value, size_t size) {
    volatile BYTE* p = static_cast<volatile BYTE*>(destination);
    for (SIZE_T i = 0; i < size; ++i) p[i] = static_cast<BYTE>(value);
    return destination;
}
extern "C" void* memcpy(void* destination, const void* source, size_t size) {
    BYTE* d = static_cast<BYTE*>(destination);
    const BYTE* s = static_cast<const BYTE*>(source);
    for (SIZE_T i = 0; i < size; ++i) d[i] = s[i];
    return destination;
}

#endif

void* Allocate(SIZE_T bytes) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes); }
void Release(void* p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
unsigned Length(const wchar_t* s) { return s ? static_cast<unsigned>(lstrlenW(s)) : 0; }
bool CopyText(wchar_t* d, unsigned capacity, const wchar_t* s) {
    if (!d || !s || !capacity || Length(s) >= capacity) return false;
    lstrcpynW(d, s, static_cast<int>(capacity));
    return true;
}
wchar_t* Duplicate(const wchar_t* s) {
    if (!s) return nullptr;
    unsigned n = Length(s) + 1;
    auto p = static_cast<wchar_t*>(Allocate(n * sizeof(wchar_t)));
    if (p) CopyText(p, n, s);
    return p;
}
wchar_t* CloneNavigationPath(const wchar_t* path) { return Duplicate(path); }
void ReleaseNavigationPath(wchar_t* path) { Release(path); }
bool Equal(const wchar_t* a, const wchar_t* b) {
    return a && b && CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL;
}
static unsigned TrimmedLength(const wchar_t* p) {
    unsigned n = Length(p);
    while (n && (p[n-1] == L'\\' || p[n-1] == L'/')) --n;
    return n;
}
bool Within(const wchar_t* candidate, const wchar_t* parent) {
    if (!candidate || !parent) return false;
    unsigned n = TrimmedLength(parent), m = TrimmedLength(candidate);
    if (!n || m < n) return false;
    if (CompareStringOrdinal(candidate, static_cast<int>(n), parent, static_cast<int>(n), TRUE) != CSTR_EQUAL) return false;
    return m == n || candidate[n] == L'\\' || candidate[n] == L'/';
}
wchar_t* Join(const wchar_t* parent, const wchar_t* child) {
    unsigned a = Length(parent), b = Length(child);
    bool separator = a && parent[a-1] != L'\\' && parent[a-1] != L'/';
    if (!a || !b || a+b+(separator ? 1 : 0) >= PATH_LIMIT) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return nullptr; }
    auto p = static_cast<wchar_t*>(Allocate((a+b+2)*sizeof(wchar_t)));
    if (!p) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return nullptr; }
    CopyText(p, a+b+2, parent);
    if (separator) p[a++] = L'\\';
    CopyText(p+a, b+1, child);
    return p;
}
const wchar_t* Leaf(const wchar_t* path) {
    const wchar_t* last = path;
    for (const wchar_t* p = path; p && *p; ++p) if (*p == L'\\' || *p == L'/') last = p+1;
    return last;
}
wchar_t* CanonicalDirectory(const wchar_t* path, HANDLE* pinned) {
    if (pinned) *pinned = INVALID_HANDLE_VALUE;
    auto full = static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
    auto extended = static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
    if (!full || !extended) { Release(full); Release(extended); SetLastError(ERROR_NOT_ENOUGH_MEMORY); return nullptr; }
    DWORD n = GetFullPathNameW(path, PATH_LIMIT, full, nullptr);
    if (!n || n >= PATH_LIMIT-8) { Release(full); Release(extended); SetLastError(ERROR_BAD_PATHNAME); return nullptr; }
    if (full[0]==L'\\' && full[1]==L'\\' && full[2]==L'?') CopyText(extended, PATH_LIMIT, full);
    else if (full[0]==L'\\' && full[1]==L'\\') {
        CopyText(extended, PATH_LIMIT, L"\\\\?\\UNC\\"); CopyText(extended+8, PATH_LIMIT-8, full+2);
    } else { CopyText(extended, PATH_LIMIT, L"\\\\?\\"); CopyText(extended+4, PATH_LIMIT-4, full); }
    // Metadata-only handles do not establish the sharing protection required
    // by a retained parent pin. Directory data access does.
    HANDLE h = CreateFileW(extended, FILE_READ_ATTRIBUTES|(pinned?FILE_LIST_DIRECTORY:0), FILE_SHARE_READ|FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    Release(extended);
    if (h == INVALID_HANDLE_VALUE) { DWORD e=GetLastError(); Release(full); SetLastError(e); return nullptr; }
    BY_HANDLE_FILE_INFORMATION info = {};
    if (!GetFileInformationByHandle(h, &info) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        CloseHandle(h); Release(full); SetLastError(ERROR_DIRECTORY); return nullptr;
    }
    // Never turn a shadow-device path into the corresponding live-volume GUID.
    // NT naming retains its snapshot identity even where DOS/GUID lookup fails.
    if (IsShadowPath(full)) {
        auto nt=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
        DWORD count=nt ? GetFinalPathNameByHandleW(h,nt,PATH_LIMIT,VOLUME_NAME_NT) : 0;
        n=0;
        if (count && count<PATH_LIMIT-14) {
            CopyText(full,PATH_LIMIT,L"\\\\?\\GLOBALROOT"); lstrcatW(full,nt);
            if (IsShadowPath(full)) n=Length(full);
        }
        Release(nt);
    } else {
        // Volume GUID names detect drive-letter aliases on ordinary volumes.
        n=GetFinalPathNameByHandleW(h,full,PATH_LIMIT,VOLUME_NAME_GUID);
        if (!n) n=GetFinalPathNameByHandleW(h,full,PATH_LIMIT,VOLUME_NAME_DOS);
    }
    if (!n || n >= PATH_LIMIT) { DWORD e=GetLastError(); CloseHandle(h); Release(full); SetLastError(e ? e : ERROR_BAD_PATHNAME); return nullptr; }
    if (pinned) *pinned=h; else CloseHandle(h);
    return full;
}
bool IsSafeName(const wchar_t* name) {
    unsigned n=Length(name);
    if (!n || n>255 || name[n-1]==L'.' || name[n-1]==L' ' || Equal(name,L".") || Equal(name,L"..")) return false;
    for (unsigned i=0; i<n; ++i) {
        wchar_t c=name[i];
        if (c<32 || c==L'<' || c==L'>' || c==L':' || c==L'"' || c==L'/' || c==L'\\' || c==L'|' || c==L'?' || c==L'*') return false;
    }
    wchar_t base[260]={}; unsigned i=0;
    while (i<n && name[i]!=L'.') { base[i]=name[i]; ++i; }
    while (i && base[i-1]==L' ') base[--i]=0;
    if (Equal(base,L"CON") || Equal(base,L"PRN") || Equal(base,L"AUX") || Equal(base,L"NUL") || Equal(base,L"CONIN$") || Equal(base,L"CONOUT$")) return false;
    for (wchar_t digit=L'1'; digit<=L'9'; ++digit) {
        wchar_t com[]={L'C',L'O',L'M',digit,0}, lpt[]={L'L',L'P',L'T',digit,0};
        if (Equal(base,com) || Equal(base,lpt)) return false;
    }
    const wchar_t superscripts[]={L'\u00b9',L'\u00b2',L'\u00b3'};
    for (wchar_t digit:superscripts) {
        wchar_t com[]={L'C',L'O',L'M',digit,0},lpt[]={L'L',L'P',L'T',digit,0};
        if (Equal(base,com) || Equal(base,lpt)) return false;
    }
    return true;
}
void Number(wchar_t* out, unsigned capacity, ULONGLONG value) {
    wchar_t reverse[32]; unsigned n=0;
    do { reverse[n++]=L'0'+static_cast<wchar_t>(value%10); value/=10; } while (value && n<31);
    if (n>=capacity) { if (capacity) out[0]=0; return; }
    for (unsigned i=0;i<n;++i) out[i]=reverse[n-i-1];
    out[n]=0;
}
void SizeText(wchar_t* out, unsigned capacity, ULONGLONG bytes) {
    const wchar_t* units[]={L" B",L" KB",L" MB",L" GB",L" TB"};
    unsigned unit=0; ULONGLONG scale=1;
    while (unit<4 && bytes/scale>=1000) { scale*=1000; ++unit; }
    wchar_t number[32]={}; Number(number,32,bytes/scale); CopyText(out,capacity,number);
    unsigned n=Length(out);
    if (unit && n+2<capacity) { out[n++]=L'.'; out[n++]=L'0'+static_cast<wchar_t>((bytes%scale)*10/scale); out[n]=0; }
    if (Length(out)+Length(units[unit])<capacity) lstrcatW(out,units[unit]);
}
void ErrorText(DWORD error, wchar_t* out, unsigned capacity) {
    if (!FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,error,0,out,capacity,nullptr)) {
        CopyText(out,capacity,L"Windows error "); Number(out+Length(out),capacity-Length(out),error);
    }
    unsigned n=Length(out); while (n && (out[n-1]==L'\r' || out[n-1]==L'\n')) out[--n]=0;
}
// Marks an opened object for deletion. Read-only files are deleted too (Windows 10 1809+);
// older Windows lacks the extended class, so fall back to the classic call there.
bool DeleteOpened(HANDLE handle) {
    struct { ULONG flags; } extended={0x1|0x10}; // FILE_DISPOSITION_FLAG_DELETE | IGNORE_READONLY_ATTRIBUTE
    if (SetFileInformationByHandle(handle,static_cast<FILE_INFO_BY_HANDLE_CLASS>(21),&extended,sizeof(extended))) return true; // FileDispositionInfoEx
    DWORD error=GetLastError();
    if (error!=ERROR_INVALID_PARAMETER && error!=ERROR_NOT_SUPPORTED && error!=ERROR_INVALID_FUNCTION) return false;
    FILE_DISPOSITION_INFO remove={TRUE}; return SetFileInformationByHandle(handle,FileDispositionInfo,&remove,sizeof(remove))!=FALSE;
}
// Locks and dismounts a volume so it can be unplugged.
// Eject is best effort: USB disks often refuse it, and a dismounted volume is already safe.
DWORD PrepareSafeRemoval(wchar_t letter) {
    wchar_t device[]={L'\\',L'\\',L'.',L'\\',letter,L':',0};
    HANDLE volume=CreateFileW(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
    if (volume==INVALID_HANDLE_VALUE) return GetLastError();
    DWORD got=0,error=ERROR_SUCCESS;
    if (!DeviceIoControl(volume,FSCTL_LOCK_VOLUME,nullptr,0,nullptr,0,&got,nullptr)) error=GetLastError();
    else if (!DeviceIoControl(volume,FSCTL_DISMOUNT_VOLUME,nullptr,0,nullptr,0,&got,nullptr)) error=GetLastError();
    else { PREVENT_MEDIA_REMOVAL allow={FALSE}; DeviceIoControl(volume,IOCTL_STORAGE_MEDIA_REMOVAL,&allow,sizeof(allow),nullptr,0,&got,nullptr); DeviceIoControl(volume,IOCTL_STORAGE_EJECT_MEDIA,nullptr,0,nullptr,0,&got,nullptr); }
    CloseHandle(volume); return error;
}
