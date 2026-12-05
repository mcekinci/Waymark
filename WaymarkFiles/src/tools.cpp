#include "tools.hpp"
#include "system_overview.hpp"
#include "ui_theme.hpp"
#include "toolbar_icons.hpp"
#include "name_patterns.hpp"
#include "computer_location.hpp"
#include "folder_compare.hpp"
#include "checksum_list.hpp"
#include <shlobj.h>
#pragma comment(lib,"uuid.lib")
#include <vss.h>
#include <initializer_list>
#include <vswriter.h>
#include <vsbackup.h>

static bool SameNameCharacter(wchar_t a,wchar_t b) { return CompareStringOrdinal(&a,1,&b,1,TRUE)==CSTR_EQUAL; }
bool IsShadowPath(const wchar_t* path) {
    const wchar_t prefix[]=L"\\\\?\\GLOBALROOT\\Device\\HarddiskVolumeShadowCopy";
    unsigned n=Length(prefix);
    if (!path || Length(path)<=n || CompareStringOrdinal(path,static_cast<int>(n),prefix,-1,TRUE)!=CSTR_EQUAL) return false;
    unsigned at=n; while (path[at]>=L'0' && path[at]<=L'9') ++at;
    return at>n && (path[at]==L'\\' || !path[at]);
}
void FreeToolAction(ToolAction& a) { FreeShellPaths(a.files); Release(a.destination); Release(a.navigate); FreeJob(a.copyJob); a={}; }

struct History {
    History* next;
    unsigned id,copied,skipped,errors,moved;
    bool canceled,complete,moving,compareCopy;
    const wchar_t* filter;
    SIZE_T bytes;
    Task* tasks;
    wchar_t* source;
    wchar_t* destination;
    wchar_t* log;
};
static History* history=nullptr;
static unsigned historyCount=0;
static SIZE_T historyBytes=0;
unsigned CompletedJobCount(){return historyCount;}
// Transfers keep \\?\Volume{...}\ paths so a repeat finds the same disk; people read drive letters.
wchar_t* DriveLetterPath(const wchar_t* path) {
    if (!path || Length(path)<12 || CompareStringOrdinal(path,11,L"\\\\?\\Volume{",11,TRUE)!=CSTR_EQUAL) return Duplicate(path ? path : L"");
    unsigned end=11; while (end<62 && path[end] && path[end]!=L'}') ++end;
    if (path[end]!=L'}' || path[end+1]!=L'\\') return Duplicate(path);
    wchar_t volume[65]={},mounts[2048]={}; DWORD needed=0;
    for (unsigned i=0;i<end+2;++i) volume[i]=path[i];
    if (!GetVolumePathNamesForVolumeNameW(volume,mounts,2048,&needed)) return Duplicate(path);
    for (unsigned at=0;at<2048 && mounts[at];) {
        if (Length(mounts+at)==3 && mounts[at+1]==L':') return path[end+2] ? Join(mounts+at,path+end+2) : Duplicate(mounts+at); // a drive letter, not a folder mount
        while (at<2048 && mounts[at]) ++at; ++at;
    }
    return Duplicate(path);
}
static void FreeHistory(History* h) {
    if (!h) return;
    while (h->tasks) { auto t=h->tasks; h->tasks=t->next; Release(t->source); Release(t->destination); Release(t); }
    Release(h->source); Release(h->destination); Release(h->log); Release(h);
}
void FreeCompletedJobs() { while (history) { auto h=history; history=h->next; FreeHistory(h); } historyCount=0; historyBytes=0; }
void RememberCompletedJob(const Job* j) {
    auto h=static_cast<History*>(Allocate(sizeof(History))); if (!h) return;
    h->id=j->id; h->copied=j->copied; h->skipped=j->skipped; h->errors=j->errors; h->moved=j->moved;
    h->canceled=j->canceled!=0; h->moving=j->moving; h->complete=true; h->bytes=sizeof(History);
    h->compareCopy=j->compareCopy;
    h->filter=j->filter; // Category patterns are static for the life of the session.
    h->source=Duplicate(j->sourceLabel); h->destination=Duplicate(j->destinationLabel); h->log=Duplicate(j->logPath);
    if (!h->source || !h->destination || !h->log) { FreeHistory(h); return; }
    h->bytes+=(Length(h->source)+Length(h->destination)+Length(h->log)+3)*sizeof(wchar_t);
    Task** tail=&h->tasks; unsigned count=0;
    for (auto t=j->first;t;t=t->next) {
        SIZE_T bytes=sizeof(Task)+(Length(t->source)+Length(t->destination)+2)*sizeof(wchar_t);
        if (++count>4096 || h->bytes+bytes>2*1024*1024) { h->complete=false; break; }
        auto copy=static_cast<Task*>(Allocate(sizeof(Task)));
        if (copy) { copy->source=Duplicate(t->source); copy->destination=Duplicate(t->destination); }
        if (!copy || !copy->source || !copy->destination) {
            if (copy) { Release(copy->source); Release(copy->destination); Release(copy); }
            h->complete=false; break;
        }
        *tail=copy; tail=&copy->next; h->bytes+=bytes;
    }
    h->next=history; history=h; ++historyCount; historyBytes+=h->bytes;
    while (historyCount>16 || historyBytes>4*1024*1024) {
        History** at=&history; while ((*at)->next) at=&(*at)->next;
        auto last=*at; *at=nullptr; --historyCount; historyBytes-=last->bytes; FreeHistory(last);
    }
}
Job* RepeatCompletedJob(unsigned id) {
    for (auto h=history;h;h=h->next) if (h->id==id && h->complete && !h->moving) {
        auto j=NewJob(); if (!j) return nullptr;
        j->preflight=true; j->isRetry=true; j->verify=true; j->askOnConflict=true;
        j->compareCopy=h->compareCopy;
        j->filter=h->filter;
        j->sourceLabel=Duplicate(h->source); j->destinationLabel=Duplicate(h->destination);
        bool ok=j->sourceLabel && j->destinationLabel;
        for (auto t=h->tasks;t && ok;t=t->next) ok=AddTask(j,t->source,t->destination);
        if (!ok) { FreeJob(j); return nullptr; }
        return j;
    }
    SetLastError(ERROR_NOT_SUPPORTED); return nullptr;
}
struct ToolRow { ToolRow* next; wchar_t* name; wchar_t* detail; wchar_t* path; wchar_t* other; unsigned id; };
struct ToolState {
    HWND window,owner,list,status,header,description,labels[4],root,include,exclude,target,start,stop,open,copy,close,extra,checks[7];
    HFONT font,headingFont,boldFont;
    HBRUSH canvasBrush,cardBrush;
    RECT frames[4]; // painted frames of root, include, exclude and target
    bool plain; // high contrast: standard controls, system colours
    unsigned dpi;
    ToolMode mode;
    ToolAction action;
    ShellPaths selection;
    HANDLE* deletePins;
    BY_HANDLE_FILE_INFORMATION* deleteIds;
    HANDLE thread;
    CRITICAL_SECTION lock;
    ToolRow* first;
    ToolRow* last;
    ToolRow* displayed;
    bool renderPending;
    volatile LONG cancel,done;
    bool closing,finished,limited,failed,started,confirmed;
    unsigned count,errors,visited,deleted;
    SIZE_T bytes;
    wchar_t* scanRoot;
    wchar_t* otherRoot; // Compare folders: the right-hand folder of the last comparison
    wchar_t* compareRoots[2]; // Canonical roots of the displayed results.
    bool verifyList; // Checksum list: verify (true) or create
    std::wstring approvedChecksumList;
    wchar_t summary[700];
    wchar_t patterns[256],exclusions[256];
};
static constexpr unsigned MAX_RESULTS=5000;
static bool Canceled(ToolState* s) { return InterlockedCompareExchange(&s->cancel,0,0)!=0; }
static bool Active(ToolState* s) { return s->thread && WaitForSingleObject(s->thread,0)!=WAIT_OBJECT_0; }
static bool AddRow(ToolState* s,const wchar_t* name,const wchar_t* detail,const wchar_t* path,const wchar_t* other=L"",unsigned id=0) {
    SIZE_T bytes=sizeof(ToolRow)+(Length(name)+Length(detail)+Length(path)+Length(other)+4)*sizeof(wchar_t);
    EnterCriticalSection(&s->lock);
    bool limited=s->count>=MAX_RESULTS || s->bytes+bytes>8*1024*1024;
    LeaveCriticalSection(&s->lock);
    if (limited) { s->limited=true; return false; }
    auto r=static_cast<ToolRow*>(Allocate(sizeof(ToolRow)));
    if (r) { r->name=Duplicate(name); r->detail=Duplicate(detail); r->path=Duplicate(path); r->other=Duplicate(other); r->id=id; }
    if (!r || !r->name || !r->detail || !r->path || !r->other) {
        if (r) { Release(r->name); Release(r->detail); Release(r->path); Release(r->other); Release(r); }
        s->limited=true; return false;
    }
    EnterCriticalSection(&s->lock);
    if (s->last) s->last->next=r; else s->first=r;
    s->last=r; ++s->count; s->bytes+=bytes;
    LeaveCriticalSection(&s->lock); return true;
}
static void Problem(ToolState* s,const wchar_t* path,DWORD code) {
    ++s->errors; wchar_t error[512]={}; ErrorText(code,error,512);
    AddRow(s,L"Unavailable / incomplete",error,path,L"",0xffffffffu);
}
static void Search(ToolState* s,const wchar_t* root,unsigned depth) {
    if (Canceled(s) || s->limited) return;
    if (depth>128 || s->visited>=200000) { s->limited=true; return; }
    HANDLE pin=CreateFileW(root,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION info={};
    if (pin==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(pin,&info) || (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)) {
        DWORD error=GetLastError(); if (pin!=INVALID_HANDLE_VALUE) CloseHandle(pin); Problem(s,root,error ? error : ERROR_NOT_SUPPORTED); return;
    }
    auto pattern=Join(root,L"*"); WIN32_FIND_DATAW data={};
    HANDLE find=pattern ? FindFirstFileW(pattern,&data) : INVALID_HANDLE_VALUE; Release(pattern);
    if (find==INVALID_HANDLE_VALUE) { if (GetLastError()!=ERROR_FILE_NOT_FOUND) Problem(s,root,GetLastError()); }
    else {
        do {
            if (Canceled(s) || s->limited) break;
            if (Equal(data.cFileName,L".") || Equal(data.cFileName,L"..")) continue;
            if (++s->visited>200000) { s->limited=true; break; }
            if (NameMatches(data.cFileName,s->exclusions,false,SameNameCharacter)) continue;
            auto path=Join(root,data.cFileName); if (!path) { s->limited=true; break; }
            bool link=(data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)!=0;
            if (NameMatches(data.cFileName,s->patterns,true,SameNameCharacter)) {
                wchar_t size[64]={};
                if (data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) CopyText(size,64,link ? L"Link (not followed)" : L"Folder");
                else SizeText(size,64,(static_cast<ULONGLONG>(data.nFileSizeHigh)<<32)|data.nFileSizeLow);
                AddRow(s,data.cFileName,size,path);
            }
            if (!link && (data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) Search(s,path,depth+1);
            Release(path);
        } while (FindNextFileW(find,&data));
        DWORD error=GetLastError();
        if (!Canceled(s) && !s->limited && error!=ERROR_NO_MORE_FILES) Problem(s,root,error);
        FindClose(find);
    }
    CloseHandle(pin);
}
static void Streams(ToolState* s) {
    HANDLE pin=CreateFileW(s->scanRoot,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION info={};
    if (pin==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(pin,&info) || (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)) {
        DWORD error=GetLastError(); if (pin!=INVALID_HANDLE_VALUE) CloseHandle(pin); Problem(s,s->scanRoot,error ? error : ERROR_NOT_SUPPORTED); return;
    }
    WIN32_FIND_STREAM_DATA data={}; HANDLE find=FindFirstStreamW(s->scanRoot,FindStreamInfoStandard,&data,0);
    if (find==INVALID_HANDLE_VALUE) { if (GetLastError()!=ERROR_HANDLE_EOF) Problem(s,s->scanRoot,GetLastError()); }
    else {
        do {
            if (Canceled(s) || s->limited) break;
            wchar_t size[64]; SizeText(size,64,static_cast<ULONGLONG>(data.StreamSize.QuadPart));
            AddRow(s,data.cStreamName,size,s->scanRoot,L"Read only; stream content is not opened or executed");
        } while (FindNextStreamW(find,&data));
        DWORD error=GetLastError(); if (!Canceled(s) && !s->limited && error!=ERROR_HANDLE_EOF) Problem(s,s->scanRoot,error);
        FindClose(find);
    }
    CloseHandle(pin);
}
static bool Directory(const wchar_t* path) {
    DWORD a=GetFileAttributesW(path); return a!=INVALID_FILE_ATTRIBUTES && (a&FILE_ATTRIBUTE_DIRECTORY) && !(a&FILE_ATTRIBUTE_REPARSE_POINT);
}
static std::wstring ProfileKnownFolder(REFKNOWNFOLDERID id) {
    PWSTR value=nullptr;
    const HRESULT result=SHGetKnownFolderPath(id,KF_FLAG_DONT_VERIFY,nullptr,&value);
    const std::wstring path=SUCCEEDED(result)&&value?value:L"";
    CoTaskMemFree(value);
    return path;
}
static bool IsCurrentProfile(const wchar_t* profile) {
    const auto current=ProfileKnownFolder(FOLDERID_Profile);
    if (current.empty()) return false;
    auto currentPath=CanonicalDirectory(current.c_str());
    auto selectedPath=CanonicalDirectory(profile);
    const bool same=currentPath&&selectedPath&&CompareStringOrdinal(currentPath,-1,selectedPath,-1,TRUE)==CSTR_EQUAL;
    Release(currentPath);
    Release(selectedPath);
    return same;
}
static std::wstring ProfileBackupSource(bool current,const std::wstring& known,const std::wstring& local) {
    const auto& source=current?known:local;
    return !source.empty()&&Directory(source.c_str())?source:std::wstring{};
}
static void ProfilesIn(ToolState* s,const wchar_t* users,const wchar_t* installation) {
    auto pattern=Join(users,L"*"); WIN32_FIND_DATAW data={};
    HANDLE find=pattern ? FindFirstFileW(pattern,&data) : INVALID_HANDLE_VALUE; Release(pattern);
    if (find==INVALID_HANDLE_VALUE) { Problem(s,users,GetLastError()); return; }
    do {
        if (Canceled(s) || s->limited) break;
        if (!(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) || (data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) ||
            Equal(data.cFileName,L".") || Equal(data.cFileName,L"..") || Equal(data.cFileName,L"Default") || Equal(data.cFileName,L"Default User") || Equal(data.cFileName,L"All Users")) continue;
        auto path=Join(users,data.cFileName);
        if (path) { AddRow(s,data.cFileName,L"Profile folder candidate",path,installation); Release(path); }
        else s->limited=true;
    } while (FindNextFileW(find,&data));
    DWORD error=GetLastError();
    if (!Canceled(s) && !s->limited && error!=ERROR_NO_MORE_FILES) Problem(s,users,error);
    FindClose(find);
}
static void Profiles(ToolState* s) {
    if (s->scanRoot && *s->scanRoot) {
        auto users=Join(s->scanRoot,L"Users");
        if (users && Directory(users)) ProfilesIn(s,users,s->scanRoot);
        else ProfilesIn(s,s->scanRoot,L"Manually supplied profile-container folder");
        Release(users); return;
    }
    DWORD drives=GetLogicalDrives();
    for (unsigned i=0;i<26 && !Canceled(s) && !s->limited;++i) if (drives&(1u<<i)) {
        wchar_t root[]={static_cast<wchar_t>(L'A'+i),L':',L'\\',0};
        UINT type=GetDriveTypeW(root); if (type!=DRIVE_FIXED && type!=DRIVE_REMOVABLE) continue;
        auto hive=Join(root,L"Windows\\System32\\config\\SYSTEM"),users=Join(root,L"Users");
        DWORD a=hive ? GetFileAttributesW(hive) : INVALID_FILE_ATTRIBUTES;
        if (a!=INVALID_FILE_ATTRIBUTES && !(a&FILE_ATTRIBUTE_DIRECTORY) && users && Directory(users)) ProfilesIn(s,users,root);
        Release(hive); Release(users);
    }
}
static HMODULE SystemLibrary(const wchar_t* name) {
    wchar_t root[MAX_PATH+1]={}; UINT n=GetSystemDirectoryW(root,MAX_PATH+1);
    auto path=n && n<=MAX_PATH ? Join(root,name) : nullptr;
    HMODULE module=path ? LoadLibraryW(path) : nullptr; Release(path); return module;
}
static void Shadows(ToolState* s) {
    HMODULE ole=SystemLibrary(L"ole32.dll"),vss=SystemLibrary(L"vssapi.dll");
    using Initialize=HRESULT(WINAPI*)(LPVOID,DWORD); using Uninitialize=void(WINAPI*)();
    using Security=HRESULT(WINAPI*)(PSECURITY_DESCRIPTOR,LONG,SOLE_AUTHENTICATION_SERVICE*,void*,DWORD,DWORD,void*,DWORD,void*);
    using Create=HRESULT(WINAPI*)(IVssBackupComponents**); using Free=void(WINAPI*)(VSS_SNAPSHOT_PROP*);
    auto initialize=ole ? reinterpret_cast<Initialize>(reinterpret_cast<ULONG_PTR>(GetProcAddress(ole,"CoInitializeEx"))) : nullptr;
    auto uninitialize=ole ? reinterpret_cast<Uninitialize>(reinterpret_cast<ULONG_PTR>(GetProcAddress(ole,"CoUninitialize"))) : nullptr;
    auto create=vss ? reinterpret_cast<Create>(reinterpret_cast<ULONG_PTR>(GetProcAddress(vss,"CreateVssBackupComponentsInternal"))) : nullptr;
    auto free=vss ? reinterpret_cast<Free>(reinterpret_cast<ULONG_PTR>(GetProcAddress(vss,"VssFreeSnapshotPropertiesInternal"))) : nullptr;
    HRESULT hr=E_NOTIMPL; IVssBackupComponents* backup=nullptr; IVssEnumObject* enumeration=nullptr;
    bool initialized=initialize && uninitialize && SUCCEEDED(hr=initialize(nullptr,COINIT_MULTITHREADED));
    if (initialized) {
        auto security=reinterpret_cast<Security>(reinterpret_cast<ULONG_PTR>(GetProcAddress(ole,"CoInitializeSecurity")));
        if (security) {
            HRESULT result=security(nullptr,-1,nullptr,nullptr,RPC_C_AUTHN_LEVEL_PKT_PRIVACY,RPC_C_IMP_LEVEL_IMPERSONATE,nullptr,EOAC_NONE,nullptr);
            if (FAILED(result) && result!=RPC_E_TOO_LATE) hr=result;
        }
    }
    if (initialized && SUCCEEDED(hr) && create && free) {
        hr=create(&backup);
        if (SUCCEEDED(hr)) hr=backup->InitializeForBackup(nullptr);
        if (SUCCEEDED(hr)) hr=backup->SetContext(static_cast<LONG>(VSS_CTX_ALL));
        const GUID zero={};
        if (SUCCEEDED(hr)) hr=backup->Query(zero,VSS_OBJECT_NONE,VSS_OBJECT_SNAPSHOT,&enumeration);
        if (SUCCEEDED(hr) && enumeration) {
            while (!Canceled(s) && !s->limited) {
                VSS_OBJECT_PROP object={}; ULONG fetched=0;
                hr=enumeration->Next(1,&object,&fetched);
                if (!fetched) break;
                if (object.Type==VSS_OBJECT_SNAPSHOT) {
                    auto& snapshot=object.Obj.Snap;
                    wchar_t date[80]={}; FILETIME ft={static_cast<DWORD>(snapshot.m_tsCreationTimestamp),static_cast<DWORD>(static_cast<ULONGLONG>(snapshot.m_tsCreationTimestamp)>>32)};
                    SYSTEMTIME st={};
                    if (FileTimeToSystemTime(&ft,&st)) wsprintfW(date,L"%04u-%02u-%02u %02u:%02u UTC",st.wYear,st.wMonth,st.wDay,st.wHour,st.wMinute);
                    auto path=snapshot.m_pwszSnapshotDeviceObject ? Join(snapshot.m_pwszSnapshotDeviceObject,L"\\") : nullptr;
                    if (path && IsShadowPath(path)) AddRow(s,date,L"Existing read-only snapshot",path,snapshot.m_pwszOriginalVolumeName ? snapshot.m_pwszOriginalVolumeName : L"Unknown volume");
                    Release(path); free(&snapshot);
                }
                if (FAILED(hr)) break;
            }
        }
    }
    if (initialized && (!create || !free)) hr=E_NOTIMPL;
    if (FAILED(hr)) Problem(s,L"Existing shadow copies: optional VSS service; Windows administrator rights may be required. No snapshots are created, exposed or deleted.",static_cast<DWORD>(hr));
    if (enumeration) enumeration->Release();
    if (backup) backup->Release();
    if (initialized) uninitialize();
    if (vss) FreeLibrary(vss);
    if (ole) FreeLibrary(ole);
}
static bool DeleteNode(ToolState* s,const wchar_t* path,unsigned depth,const BY_HANDLE_FILE_INFORMATION* expected=nullptr) {
    if (Canceled(s)) return false;
    if (depth>128 || ++s->visited>200000) { s->limited=true; return false; }
    HANDLE pin=CreateFileW(path,DELETE|FILE_READ_ATTRIBUTES|FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    // FILE_LIST_DIRECTORY is FILE_READ_DATA for files and can unnecessarily fail
    // on ACLs that allow deletion. Deletion still requires a stable identity.
    if (pin==INVALID_HANDLE_VALUE) pin=CreateFileW(path,DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION info={};
    if (pin==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(pin,&info)) {
        DWORD error=GetLastError(); if (pin!=INVALID_HANDLE_VALUE) CloseHandle(pin); Problem(s,path,error); return false;
    }
    if (expected && (expected->dwVolumeSerialNumber!=info.dwVolumeSerialNumber || expected->nFileIndexHigh!=info.nFileIndexHigh || expected->nFileIndexLow!=info.nFileIndexLow)) {
        CloseHandle(pin); Problem(s,path,ERROR_FILE_INVALID); return false;
    }
    bool ok=true;
    if ((info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) && !(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)) {
        auto pattern=Join(path,L"*"); WIN32_FIND_DATAW data={};
        HANDLE find=pattern ? FindFirstFileW(pattern,&data) : INVALID_HANDLE_VALUE; Release(pattern);
        if (find==INVALID_HANDLE_VALUE) {
            DWORD error=GetLastError(); if (error!=ERROR_FILE_NOT_FOUND) { Problem(s,path,error); ok=false; }
        } else {
            do {
                if (Canceled(s) || s->limited) { ok=false; break; }
                if (Equal(data.cFileName,L".") || Equal(data.cFileName,L"..")) continue;
                auto child=Join(path,data.cFileName);
                if (!child || !DeleteNode(s,child,depth+1)) ok=false;
                Release(child);
            } while (FindNextFileW(find,&data));
            DWORD error=GetLastError();
            if (!Canceled(s) && !s->limited && error!=ERROR_NO_MORE_FILES) { Problem(s,path,error); ok=false; }
            FindClose(find);
        }
    }
    if (ok && !Canceled(s) && !s->limited) {
        ok=DeleteOpened(pin);
        if (!ok) Problem(s,path,GetLastError()); else ++s->deleted;
    } else ok=false;
    CloseHandle(pin); return ok;
}
static void CompareFolders(ToolState* s) {
    auto left=CanonicalDirectory(s->scanRoot),right=CanonicalDirectory(s->otherRoot);
    if (!left || !right) Problem(s,!left ? s->scanRoot : s->otherRoot,GetLastError());
    else if (Equal(left,right) || Within(left,right) || Within(right,left)) Problem(s,right,ERROR_INVALID_PARAMETER);
    else {
        auto walk=folder_compare::compare(left,right,&s->cancel,MAX_RESULTS);
        for (auto& d:walk.out) {
            if (d.kind==folder_compare::Kind::Unreadable) { ++s->errors; AddRow(s,d.relative.empty() ? L"(top folder)" : d.relative.c_str(),folder_compare::label(d.kind),left,right,0xffffffffu); continue; }
            auto l=Join(s->scanRoot,d.relative.c_str()),r=Join(s->otherRoot,d.relative.c_str());
            wchar_t detail[96]; wsprintfW(detail,L"%s%s",folder_compare::label(d.kind),d.folder ? L" (folder)" : L"");
            if (l && r) AddRow(s,d.relative.c_str(),detail,l,r,static_cast<unsigned>(d.kind));
            Release(l); Release(r);
        }
        if (walk.limited) s->limited=true;
    }
    Release(s->compareRoots[0]); Release(s->compareRoots[1]);
    s->compareRoots[0]=left; s->compareRoots[1]=right;
}
static void Checksums(ToolState* s) {
    auto root=CanonicalDirectory(s->scanRoot);
    if (!root) { Problem(s,s->scanRoot,GetLastError()); return; }
    const auto list=checksum_list::listPath(root);
    auto r=s->verifyList ? checksum_list::verify(root,&s->cancel) : checksum_list::create(root,&s->cancel,list==s->approvedChecksumList);
    for (auto& p:r.problems) {
        wchar_t error[512]={}; if (p.error) ErrorText(p.error,error,512);
        wchar_t detail[700]; wsprintfW(detail,p.error ? L"%s: %s" : L"%s",checksum_list::label(p.kind),error);
        auto path=Join(s->scanRoot,p.relative.c_str()); if (p.kind==checksum_list::Kind::Unreadable) ++s->errors;
        AddRow(s,p.relative.empty() ? L"(top folder)" : p.relative.c_str(),detail,path ? path : root,L"",p.kind==checksum_list::Kind::Unreadable ? 0xffffffffu : 0); Release(path);
    }
    wchar_t size[64]={}; SizeText(size,64,r.bytes); wchar_t error[512]={}; if (r.listFailed) ErrorText(r.listError,error,512);
    const unsigned differences=static_cast<unsigned>(r.problems.size());
    if (r.canceled) lstrcpynW(s->summary,L"Canceled. No list was written or changed.",700);
    else if (r.listErrorLine) swprintf_s(s->summary,700,L"Invalid checksum list %ls at line %zu.",list.c_str(),r.listErrorLine);
    else if (r.listFailed) swprintf_s(s->summary,700,s->verifyList ? L"The list %ls could not be read: %ls" : L"The list %ls could not be written: %ls",list.c_str(),error);
    else if (s->verifyList && !differences) swprintf_s(s->summary,700,L"Every file matches %ls (%u files, %ls).",list.c_str(),r.files,size);
    else if (s->verifyList) swprintf_s(s->summary,700,L"%u differences from %ls are listed above (%u files hashed, %ls).",differences,list.c_str(),r.files,size);
    else swprintf_s(s->summary,700,L"Wrote %ls: %u files, %ls.%ls",list.c_str(),r.files,size,differences ? L" Files that could not be read are listed above and are not in the list." : L"");
    Release(root);
}
static DWORD WINAPI ToolWorker(void* parameter) {
    auto s=static_cast<ToolState*>(parameter);
    if (s->mode==ToolMode::Delete) while (!SizeServiceIdle() && !Canceled(s)) Sleep(20);
    if (s->mode==ToolMode::Search) {
        auto root=CanonicalDirectory(s->scanRoot);
        if (!root) Problem(s,s->scanRoot,GetLastError()); else { Search(s,root,0); Release(root); }
    } else if (s->mode==ToolMode::Streams) Streams(s);
    else if (s->mode==ToolMode::Profiles) Profiles(s);
    else if (s->mode==ToolMode::Shadows) Shadows(s);
    else if (s->mode==ToolMode::Compare) CompareFolders(s);
    else if (s->mode==ToolMode::Checksums) Checksums(s);
    else if (s->mode==ToolMode::Delete) for (unsigned i=0;i<s->selection.count && !Canceled(s) && !s->limited;++i) DeleteNode(s,s->selection.paths[i],0,&s->deleteIds[i]);
    InterlockedExchange(&s->done,1); return 0;
}
static HWND Widget(ToolState* s,const wchar_t* type,const wchar_t* label,DWORD style,int id) {
    const bool boxed=Equal(type,WC_LISTVIEWW) || Equal(type,L"EDIT"),command=!s->plain && Equal(type,L"BUTTON") && (style&BS_TYPEMASK)!=BS_AUTOCHECKBOX;
    HWND h=CreateWindowExW(boxed && s->plain ? WS_EX_CLIENTEDGE : 0,type,label,WS_CHILD|WS_VISIBLE|style|(command ? BS_OWNERDRAW : 0),0,0,1,1,s->window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
    SendMessageW(h,WM_SETFONT,reinterpret_cast<WPARAM>(s->font),TRUE); if (command) TrackHover(h); return h;
}
static wchar_t* ReadEdit(HWND edit) {
    auto text=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t))); if (text) GetWindowTextW(edit,text,PATH_LIMIT); return text;
}
static ToolRow* SelectedRow(ToolState* s) {
    int row=ListView_GetNextItem(s->list,-1,LVNI_SELECTED); LVITEMW item={}; item.mask=LVIF_PARAM; item.iItem=row;
    return row>=0 && ListView_GetItem(s->list,&item) ? reinterpret_cast<ToolRow*>(item.lParam) : nullptr;
}
static void SelectionActions(ToolState* s){
    auto selected=SelectedRow(s);bool ready=selected && !Active(s);
    EnableWindow(s->open,ready && s->mode!=ToolMode::Streams && s->mode!=ToolMode::Delete);
    bool repeat=ready;
    if(s->mode==ToolMode::History){repeat=false;for(auto h=history;h;h=h->next)if(ready && h->id==selected->id){repeat=h->complete && !h->moving && h->tasks;break;}}
    EnableWindow(s->copy,(s->mode==ToolMode::History?repeat:ready) && (s->mode==ToolMode::Search || s->mode==ToolMode::Profiles || s->mode==ToolMode::History));
    EnableWindow(s->extra,ready && s->mode==ToolMode::History);
    if (s->mode==ToolMode::Compare) { bool compared=!Active(s) && s->otherRoot && s->count; EnableWindow(s->copy,compared); EnableWindow(s->extra,compared); }
    if (s->mode==ToolMode::Checksums) EnableWindow(s->extra,!Active(s));
}
static wchar_t* ParentPath(const wchar_t* path) {
    auto p=Duplicate(path); if (p) *const_cast<wchar_t*>(Leaf(p))=0; return p;
}
static const wchar_t historyStatus[]=L"Last 16 jobs from this session (up to 4 MB). Select a job to inspect its source/destination or repeat an eligible copy.";
static void RenderRows(ToolState* s) {
    EnterCriticalSection(&s->lock); auto row=s->displayed ? s->displayed->next : s->first; LeaveCriticalSection(&s->lock);
    s->renderPending=false;if (!row) return;
    unsigned batch=0; SendMessageW(s->list,WM_SETREDRAW,FALSE,0);
    while (row && batch++<128) {
        LVITEMW item={}; item.mask=LVIF_TEXT|LVIF_PARAM; item.iItem=ListView_GetItemCount(s->list); item.pszText=row->name; item.lParam=reinterpret_cast<LPARAM>(row);
        int index=ListView_InsertItem(s->list,&item);
        if(index<0){s->renderPending=true;break;}
        if (index>=0) {
            ListView_SetItemText(s->list,index,1,row->detail); ListView_SetItemText(s->list,index,2,row->path); ListView_SetItemText(s->list,index,3,row->other);
        }
        s->displayed=row;
        EnterCriticalSection(&s->lock); row=row->next; LeaveCriticalSection(&s->lock);
    }
    s->renderPending=row!=nullptr;
    SendMessageW(s->list,WM_SETREDRAW,TRUE,0); InvalidateRect(s->list,nullptr,FALSE);
}
static void CancelTool(ToolState* s) {
    InterlockedExchange(&s->cancel,1);
    using Cancel=BOOL(WINAPI*)(HANDLE);
    auto cancel=reinterpret_cast<Cancel>(reinterpret_cast<ULONG_PTR>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"CancelSynchronousIo")));
    if (cancel && s->thread) cancel(s->thread);
}
static void StartWorker(ToolState* s) {
    if (Active(s)) return;
    if (s->thread) {
        CloseHandle(s->thread); s->thread=nullptr;
        ListView_DeleteAllItems(s->list);
        while (s->first) { auto r=s->first; s->first=r->next; Release(r->name); Release(r->detail); Release(r->path); Release(r->other); Release(r); }
        s->last=s->displayed=nullptr; s->count=s->errors=s->visited=s->deleted=0; s->bytes=0; s->limited=false;
        InterlockedExchange(&s->cancel,0); InterlockedExchange(&s->done,0);
    }
    Release(s->scanRoot); s->scanRoot=ReadEdit(s->root);
    if (!s->scanRoot) return;
    if (s->mode==ToolMode::Compare) { Release(s->otherRoot); s->otherRoot=ReadEdit(s->target); if (!s->otherRoot) return; EnableWindow(s->target,FALSE); }
    s->approvedChecksumList.clear();
    if (s->mode==ToolMode::Checksums && !s->verifyList) {
        auto root=CanonicalDirectory(s->scanRoot);
        if (root) {
            const auto list=checksum_list::listPath(root);
            Release(root);
            const DWORD attributes=GetFileAttributesW(list.c_str());
            if (attributes!=INVALID_FILE_ATTRIBUTES && !(attributes&FILE_ATTRIBUTE_DIRECTORY)) {
                const auto prompt=L"Replace the existing checksum list?\r\n\r\n"+list+
                    L"\r\n\r\nChoose No to keep it. Use Verify against list to check the existing baseline.";
                if (UiAsk(s->window,prompt.c_str(),L"Replace checksum list",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return;
                s->approvedChecksumList=list;
            }
        }
    }
    GetWindowTextW(s->include,s->patterns,256); GetWindowTextW(s->exclude,s->exclusions,256);
    if (s->mode==ToolMode::Delete && !s->confirmed) {
        if (UiAsk(s->window,L"Permanently delete every selected path shown in this window and its contents? There is no Recycle Bin or Undo. Links themselves are removed; their targets are not traversed. Cancel stops remaining work but cannot restore deleted items.",L"Confirm permanent deletion",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return;
    }
    s->thread=CreateThread(nullptr,0,ToolWorker,s,0,nullptr);
    if (!s->thread) { Problem(s,L"Could not start background work",GetLastError()); return; }
    s->started=true; EnableWindow(s->start,FALSE); EnableWindow(s->root,FALSE); EnableWindow(s->include,FALSE); EnableWindow(s->exclude,FALSE);
    EnableWindow(s->stop,TRUE); EnableWindow(s->open,FALSE); EnableWindow(s->copy,FALSE); SetWindowTextW(s->status,L"Working in the background. Stop cancels remaining work; close waits for the worker.");
}
static Job* PrepareCompareCopy(const ToolState& s,bool toLeft) {
    const auto from=s.compareRoots[toLeft ? 1 : 0],to=s.compareRoots[toLeft ? 0 : 1];
    const auto missing=static_cast<unsigned>(toLeft ? folder_compare::Kind::OnlyRight : folder_compare::Kind::OnlyLeft);
    const auto newer=static_cast<unsigned>(toLeft ? folder_compare::Kind::NewerRight : folder_compare::Kind::NewerLeft);
    unsigned count=0;
    for (auto row=s.first;row;row=row->next) if (row->id==missing || row->id==newer) ++count;
    if (!count || !from || !to) { SetLastError(ERROR_NO_MORE_ITEMS); return nullptr; }
    if (count>4096) { SetLastError(ERROR_BUFFER_OVERFLOW); return nullptr; }
    ShellPaths files={0,static_cast<wchar_t**>(Allocate(count*sizeof(wchar_t*)))};
    if (!files.paths) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return nullptr; }
    for (auto row=s.first;row;row=row->next) if (row->id==missing || row->id==newer) {
        auto path=Join(from,row->name);
        if (!path) break;
        files.paths[files.count++]=path;
    }
    auto job=files.count==count ? PrepareFileJob(files,to,false,false,0,from) : nullptr;
    const DWORD error=GetLastError();
    FreeShellPaths(files);
    if (!job) { SetLastError(error); return nullptr; }
    job->askOnConflict=false;
    job->conflictChoice=ConflictChoice::UpdateNewer;
    return job;
}
static void CopyNewer(ToolState* s,bool toLeft) {
    if (Active(s) || !s->otherRoot) return;
    s->action.copyJob=PrepareCompareCopy(*s,toLeft);
    if (!s->action.copyJob) {
        const DWORD error=GetLastError();
        if (error==ERROR_NO_MORE_ITEMS) UiAsk(s->window,toLeft ? L"Nothing is missing or newer on the right." : L"Nothing is missing or newer on the left.",L"Nothing to copy",MB_OK|MB_ICONINFORMATION);
        else UiAsk(s->window,error==ERROR_BUFFER_OVERFLOW ? L"More than 4,096 items need copying. Compare smaller folders one at a time." : L"The comparison results could not be prepared safely. Compare the folders again.",L"Copy not started",MB_OK|MB_ICONINFORMATION);
        return;
    }
    DestroyWindow(s->window); s->finished=true;
}
static void ChooseAction(ToolState* s,bool copy,bool alternate=false) {
    if (s->mode==ToolMode::Compare && copy) { CopyNewer(s,alternate); return; }
    auto row=SelectedRow(s); if (!row || Active(s)) return;
    if (row->id==0xffffffffu) { UiAsk(s->window,L"This row reports an error, not an actionable filesystem result.",L"Choose a result",MB_OK|MB_ICONINFORMATION); return; }
    if (s->mode==ToolMode::History) {
        if (copy) { auto j=RepeatCompletedJob(row->id); if (!j) { UiAsk(s->window,L"This job cannot be repeated: move jobs and incomplete history records are summary-only.",L"Repeat unavailable",MB_OK|MB_ICONINFORMATION); return; } FreeJob(j); s->action.historyId=row->id; }
        else s->action.navigate=Duplicate(alternate ? row->other : row->path);
    } else if (!copy) {
        s->action.navigate=s->mode==ToolMode::Search || s->mode==ToolMode::Checksums ? ParentPath(row->path) : s->mode==ToolMode::Compare ? ParentPath(GetFileAttributesW(row->path)!=INVALID_FILE_ATTRIBUTES ? row->path : row->other) : Duplicate(row->path);
    } else if (s->mode==ToolMode::Profiles) {
        const wchar_t* names[]={L"Desktop",L"Documents",L"Downloads",L"Pictures",L"Music",L"Videos",L"Favorites"};
        const KNOWNFOLDERID* ids[]={&FOLDERID_Desktop,&FOLDERID_Documents,&FOLDERID_Downloads,&FOLDERID_Pictures,&FOLDERID_Music,&FOLDERID_Videos,&FOLDERID_Favorites};
        const bool current=IsCurrentProfile(row->path);
        s->action.files.paths=static_cast<wchar_t**>(Allocate(7*sizeof(wchar_t*)));
        if (!s->action.files.paths) return;
        std::wstring sources,excluded;
        for (unsigned i=0;i<7;++i) if (SendMessageW(s->checks[i],BM_GETCHECK,0,0)==BST_CHECKED) {
            const auto known=current?ProfileKnownFolder(*ids[i]):std::wstring{};
            const auto local=std::wstring(row->path)+L"\\"+names[i];
            const auto source=ProfileBackupSource(current,known,local);
            auto path=source.empty()?nullptr:Duplicate(source.c_str());
            if (path) {
                s->action.files.paths[s->action.files.count++]=path;
                sources+=std::wstring(names[i])+L": "+source+L"\r\n";
            } else {
                excluded+=std::wstring(names[i])+(known.empty()?L"":L": "+known)+L"\r\n";
            }
        }
        if (!s->action.files.count) {
            FreeToolAction(s->action);
            const auto note=L"No selected folders are available. Locate the intended folders and copy them directly."+ 
                (excluded.empty()?std::wstring{}:L"\r\n\r\nUnavailable:\r\n"+excluded);
            UiAsk(s->window,note.c_str(),L"No folders to copy",MB_OK|MB_ICONINFORMATION);
            return;
        }
        if (!current || !excluded.empty()) {
            auto note=current?std::wstring{}:std::wstring(L"Windows cannot verify folder redirection for this profile. Confirm these local paths are the intended sources. Use a direct copy for any folders stored elsewhere.\r\n\r\n");
            note+=L"Include:\r\n"+sources;
            if (!excluded.empty()) note+=L"\r\nUnavailable and excluded:\r\n"+excluded;
            if (UiAsk(s->window,note.c_str(),L"Confirm profile backup sources",MB_OKCANCEL|MB_ICONWARNING|MB_DEFBUTTON2)!=IDOK) {
                FreeToolAction(s->action);
                return;
            }
        }
        s->action.destination=ReadEdit(s->target);
    } else if (s->mode==ToolMode::Search) {
        unsigned count=static_cast<unsigned>(ListView_GetSelectedCount(s->list));
        s->action.files.paths=count<=4096 ? static_cast<wchar_t**>(Allocate(count*sizeof(wchar_t*))) : nullptr;
        if (!s->action.files.paths) { UiAsk(s->window,L"Select no more than 4,096 filesystem results.",L"Selection limit",MB_OK|MB_ICONINFORMATION); return; }
        for (int i=ListView_GetNextItem(s->list,-1,LVNI_SELECTED);i>=0;i=ListView_GetNextItem(s->list,i,LVNI_SELECTED)) {
            LVITEMW item={}; item.mask=LVIF_PARAM; item.iItem=i; ListView_GetItem(s->list,&item);
            auto r=reinterpret_cast<ToolRow*>(item.lParam);
            if (!r || r->id==0xffffffffu) { FreeToolAction(s->action); UiAsk(s->window,L"Select filesystem results without error rows.",L"Check selection",MB_OK|MB_ICONINFORMATION); return; }
            auto path=Duplicate(r->path);
            if (!path) { FreeToolAction(s->action); return; }
            s->action.files.paths[s->action.files.count++]=path;
        }
        s->action.destination=ReadEdit(s->target);
    }
    if (s->action.files.count) {
        DWORD attributes=s->action.destination && *s->action.destination ? GetFileAttributesW(s->action.destination) : INVALID_FILE_ATTRIBUTES;
        if (attributes==INVALID_FILE_ATTRIBUTES || !(attributes&FILE_ATTRIBUTE_DIRECTORY)) {
            FreeToolAction(s->action); UiAsk(s->window,L"Enter an existing destination folder before starting the reviewed copy.",L"Choose a destination",MB_OK|MB_ICONINFORMATION); return;
        }
    }
    if ((s->action.files.count && !s->action.destination) || (!s->action.files.count && !s->action.navigate && !s->action.historyId)) { FreeToolAction(s->action); return; }
    DestroyWindow(s->window); s->finished=true;
}
static int ToolScale(ToolState* s,int value) { return MulDiv(value,static_cast<int>(s->dpi),96); }
static void PlaceTool(ToolState* s,HWND h,int x,int y,int w,int height) { MoveWindow(h,ToolScale(s,x),ToolScale(s,y),ToolScale(s,w>0 ? w : 0),ToolScale(s,height>0 ? height : 0),TRUE); }
static void ToolFont(ToolState* s) {
    HFONT old=s->font;
    s->font=UiMakeFont(UiRole::Body,s->dpi);
    for (HWND child=GetWindow(s->window,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)) SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(s->font),TRUE);
    if(s->headingFont)DeleteObject(s->headingFont);
    s->headingFont=UiMakeFont(UiRole::Section,s->dpi);
    if(s->boldFont)DeleteObject(s->boldFont);
    s->boldFont=UiMakeFont(UiRole::Strong,s->dpi);
    SendMessageW(s->header,WM_SETFONT,reinterpret_cast<WPARAM>(s->headingFont),TRUE);
    if (old) DeleteObject(old);
}
// A flat field: the window paints its rounded frame and the edit sits inside it.
static void PlaceField(ToolState* s,unsigned index,int x,int y,int w,int height) {
    HWND edit=index==0 ? s->root : index==1 ? s->include : index==2 ? s->exclude : s->target;
    if (s->plain) { PlaceTool(s,edit,x,y,w,height); return; }
    RECT f={ToolScale(s,x),ToolScale(s,y),ToolScale(s,x+(w>0 ? w : 0)),ToolScale(s,y+height)}; s->frames[index]=f;
    const int inner=ToolScale(s,18),width=f.right-f.left-ToolScale(s,18);
    MoveWindow(edit,f.left+ToolScale(s,9),f.top+(f.bottom-f.top-inner)/2,width>0 ? width : 0,inner,TRUE);
}
static void LayoutTool(ToolState* s) {
    RECT r={}; GetClientRect(s->window,&r); int w=MulDiv(r.right,96,static_cast<int>(s->dpi)),h=MulDiv(r.bottom,96,static_cast<int>(s->dpi));
    // The tool's icon and title on the canvas; fields and results on one white card; status and commands below it.
    PlaceTool(s,s->header,68,12,w-88,30);PlaceTool(s,s->description,68,42,w-88,22);
    const int L=28,F=L+80,R=28,T=10,fw=w-F-R;
    int listTop=78;
    if(s->mode==ToolMode::Search || s->mode==ToolMode::Profiles){
        bool search=s->mode==ToolMode::Search;
        PlaceTool(s,s->labels[0],L,78+T,76,26);PlaceField(s,0,F,74+T,fw,28);
        if(search){int half=(fw-32)/2;PlaceTool(s,s->labels[1],L,114+T,76,26);PlaceField(s,1,F,110+T,half,28);PlaceTool(s,s->labels[2],F+half+16,114+T,64,26);PlaceField(s,2,F+half+80,110+T,fw-half-80,28);}
        int y=search?146:110;PlaceTool(s,s->labels[3],L,y+4+T,76,26);PlaceField(s,3,F,y+T,fw,28);
        if(!search)for(unsigned i=0;i<7;++i)PlaceTool(s,s->checks[i],L+static_cast<int>(i)*(w-L-R)/7,148+T,(w-L-R)/7,26);
        listTop=184;
    }else if(s->mode==ToolMode::Compare){PlaceTool(s,s->labels[0],L,78+T,76,26);PlaceField(s,0,F,74+T,fw,28);PlaceTool(s,s->labels[3],L,114+T,76,26);PlaceField(s,3,F,110+T,fw,28);listTop=146;
    }else if(s->mode==ToolMode::Checksums){PlaceTool(s,s->labels[0],L,78+T,76,26);PlaceField(s,0,F,74+T,fw,28);listTop=112;
    }else if(s->mode==ToolMode::Streams){PlaceField(s,0,L,74+T,w-L-R,28);listTop=112;}
    HWND buttons[6]={};int widths[6]={};int count=0;
    auto add=[&](HWND button,int width){buttons[count]=button;widths[count++]=width;};
    if(s->mode!=ToolMode::History){add(s->start,s->mode==ToolMode::Delete?168:s->mode==ToolMode::Checksums?120:100);add(s->stop,72);}
    if(s->mode==ToolMode::Search || s->mode==ToolMode::Profiles || s->mode==ToolMode::Shadows || s->mode==ToolMode::History || s->mode==ToolMode::Compare || s->mode==ToolMode::Checksums)add(s->open,112);
    if(s->mode==ToolMode::Search || s->mode==ToolMode::Profiles || s->mode==ToolMode::History || s->mode==ToolMode::Compare)add(s->copy,s->mode==ToolMode::Compare?136:152);
    if(s->mode==ToolMode::History || s->mode==ToolMode::Compare || s->mode==ToolMode::Checksums)add(s->extra,s->mode==ToolMode::Compare?136:s->mode==ToolMode::Checksums?160:144);add(s->close,88);
    // A row that does not fit (a small work area at high DPI) wraps: as many buttons as fit go on an upper row and
    // the list and status move up to make room. Each row stays right-aligned, in the same order.
    int total=0;for(int i=0;i<count;++i)total+=widths[i]+8;
    int split=count,used=0;if(total>w-24){split=0;while(split<count&&used+widths[split]+8<=w-24)used+=widths[split++]+8;}
    const int extra=split<count?38:0;
    auto row=[&](int from,int to,int y){int t=0;for(int i=from;i<to;++i)t+=widths[i]+8;int x=w-12-t;for(int i=from;i<to;++i){PlaceTool(s,buttons[i],x,y,widths[i],30);x+=widths[i]+8;}};
    row(0,split,h-44-extra);row(split,count,h-44);
    PlaceTool(s,s->list,L,listTop+T,w-L-R,h-106-listTop-T-extra);PlaceTool(s,s->status,20,h-84-extra,w-40,36);
    if(!s->plain)InvalidateRect(s->window,nullptr,FALSE);
    // Column widths from the list's own client width (less room for a vertical scroll bar), so they never add up to more than it shows.
    RECT inside={}; GetClientRect(s->list,&inside); const int bar=UiScrollbarWidth(s->list),cw=inside.right>bar+2 ? inside.right-bar-2 : 0; const bool three=s->mode==ToolMode::Search || s->mode==ToolMode::Checksums;
    ListView_SetColumnWidth(s->list,0,cw/5);ListView_SetColumnWidth(s->list,1,cw/5);ListView_SetColumnWidth(s->list,2,three ? cw-2*(cw/5) : cw*3/10);ListView_SetColumnWidth(s->list,3,three ? 0 : cw-2*(cw/5)-cw*3/10);
}
static ToolbarIcon ToolIcon(ToolMode mode) {
    switch (mode) {
    case ToolMode::Search: return ToolbarIcon::Search;
    case ToolMode::Profiles: return ToolbarIcon::Copy;
    case ToolMode::History: case ToolMode::Shadows: return ToolbarIcon::History;
    case ToolMode::Delete: return ToolbarIcon::Delete;
    case ToolMode::Compare: return ToolbarIcon::Compare;
    case ToolMode::Checksums: return ToolbarIcon::Checksum;
    default: return ToolbarIcon::Log;
    }
}
// Canvas, the card, the icon tile, field frames and the results frame, drawn off-screen in one pass.
static void PaintTool(ToolState* s) {
    PAINTSTRUCT ps; HDC dc=BeginPaint(s->window,&ps); RECT c={}; GetClientRect(s->window,&c);
    HDC mem=CreateCompatibleDC(dc); HBITMAP bitmap=CreateCompatibleBitmap(dc,c.right>0 ? c.right : 1,c.bottom>0 ? c.bottom : 1); HGDIOBJ oldBitmap=SelectObject(mem,bitmap);
    UiColors colors; const COLORREF surface=ColorRef(colors.surface),edge=ColorRef(colors.hairline);
    FillRect(mem,&c,s->canvasBrush);
    RECT card={ToolScale(s,12),ToolScale(s,70),c.right-ToolScale(s,12),c.bottom-ToolScale(s,94)}; FillRound(mem,card,ToolScale(s,8),surface,edge);
    RECT tile={ToolScale(s,20),ToolScale(s,14),ToolScale(s,56),ToolScale(s,50)}; FillRound(mem,tile,ToolScale(s,8),surface,edge);
    DrawLineIcon(mem,ToolIcon(s->mode),ToolScale(s,26),ToolScale(s,20),ToolScale(s,24),s->mode==ToolMode::Delete ? ColorRef(colors.danger) : ColorRef(colors.accent),ToolScale(s,2));
    HWND fields[4]={s->root,s->include,s->exclude,s->target}; HWND focus=GetFocus();
    for (unsigned i=0;i<4;++i) if (IsWindowVisible(fields[i]) && s->frames[i].right>s->frames[i].left) PaintField(mem,s->frames[i],ToolScale(s,5),focus==fields[i],IsWindowEnabled(fields[i])!=FALSE,ToolScale(s,2));
    if (IsWindowVisible(s->list)) { RECT l={}; GetWindowRect(s->list,&l); MapWindowPoints(nullptr,s->window,reinterpret_cast<POINT*>(&l),2); InflateRect(&l,1,1); FillRound(mem,l,ToolScale(s,3),surface,edge); }
    BitBlt(dc,0,0,c.right,c.bottom,mem,0,0,SRCCOPY); SelectObject(mem,oldBitmap); DeleteObject(bitmap); DeleteDC(mem); EndPaint(s->window,&ps);
}
static void RefreshToolTheme(ToolState* s) {
    s->plain=HighContrastOn(); UiColors colors;
    if (s->canvasBrush) DeleteObject(s->canvasBrush);
    if (s->cardBrush) DeleteObject(s->cardBrush);
    s->canvasBrush=CreateSolidBrush(s->plain ? GetSysColor(COLOR_WINDOW) : ColorRef(colors.canvas));
    s->cardBrush=CreateSolidBrush(s->plain ? GetSysColor(COLOR_WINDOW) : ColorRef(colors.surface));
    for (HWND child=GetWindow(s->window,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)) {
        wchar_t type[32]={}; GetClassNameW(child,type,32); LONG style=GetWindowLongW(child,GWL_STYLE);
        if (Equal(type,L"BUTTON") && (style&BS_TYPEMASK)!=BS_AUTOCHECKBOX) {
            SetWindowLongW(child,GWL_STYLE,(style&~BS_TYPEMASK)|(s->plain ? BS_PUSHBUTTON : BS_OWNERDRAW));
            if (!s->plain) TrackHover(child);
        }
        if (Equal(type,L"EDIT") || Equal(type,WC_LISTVIEWW)) {
            LONG edge=GetWindowLongW(child,GWL_EXSTYLE);
            SetWindowLongW(child,GWL_EXSTYLE,s->plain ? edge|WS_EX_CLIENTEDGE : edge&~WS_EX_CLIENTEDGE);
            SetWindowPos(child,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
        }
    }
    if (s->list) {
        HMODULE theme=LoadLibraryExW(L"uxtheme.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        using SetTheme=HRESULT(WINAPI*)(HWND,LPCWSTR,LPCWSTR);
        auto set=theme ? reinterpret_cast<SetTheme>(reinterpret_cast<void*>(GetProcAddress(theme,"SetWindowTheme"))) : nullptr;
        if (set) set(s->list,s->plain ? nullptr : L"Explorer",nullptr);
        if (theme) FreeLibrary(theme);
        if (s->plain) RemoveWindowSubclass(s->list,QuietHeaderProc,8); else QuietHeader(s->list,&s->boldFont);
        const COLORREF surface=s->plain ? GetSysColor(COLOR_WINDOW) : ColorRef(colors.surface);
        ListView_SetBkColor(s->list,surface); ListView_SetTextBkColor(s->list,surface);
        ListView_SetTextColor(s->list,s->plain ? GetSysColor(COLOR_WINDOWTEXT) : ColorRef(colors.ink));
    }
    CanvasFrame(s->window,s->plain);
}
static LRESULT CALLBACK ToolProc(HWND h,UINT message,WPARAM w,LPARAM l) {
    auto s=reinterpret_cast<ToolState*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (message==WM_NCCREATE) { s=static_cast<ToolState*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams); SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(s)); s->window=h; }
    if (!s) return DefWindowProcW(h,message,w,l);
    if (message==WM_CREATE) {
        RefreshToolTheme(s);
        const wchar_t* help=s->mode==ToolMode::Search ? L"Root path; include and exclude NAME patterns separated by ; (excludes prune folders); destination for copies."
            : s->mode==ToolMode::Profiles ? L"Optional Windows-volume / Users-container path; blank scans local drives. Select one profile and standard folders."
            : s->mode==ToolMode::Shadows ? L"Existing snapshots visible to the running Windows VSS provider. This does not scan offline-volume restore points."
            : s->mode==ToolMode::History ? L"Session history: last 16 jobs, 4 MB limit. Jump to folders or repeat a copy with fresh preflight and conflict review."
            : s->mode==ToolMode::Checksums ? L"Create writes <folder>.sha256 beside the folder (sha256sum format). Verify reports missing, changed and extra files. Links are not followed."
            : s->mode==ToolMode::Compare ? L"Files missing on one side, or newer on one side (last-write time). Nothing changes until you copy; links are not followed."
            : s->mode==ToolMode::Delete ? L"Review every path below. Delete permanently removes contents without Recycle Bin or Undo. No links are traversed."
            : L"Read-only alternate-stream names and logical sizes for the selected filesystem item. No stream content is executed.";
        s->header=Widget(s,L"STATIC",s->mode==ToolMode::Search?L"Search files":s->mode==ToolMode::Profiles?L"Profile backup":s->mode==ToolMode::History?L"Transfer history":s->mode==ToolMode::Streams?L"Data streams":s->mode==ToolMode::Shadows?L"Shadow copies":s->mode==ToolMode::Compare?L"Compare folders":s->mode==ToolMode::Checksums?L"SHA-256 checksum list":L"Delete permanently",SS_LEFT|SS_NOPREFIX,0);
        SendMessageW(s->header,WM_SETFONT,reinterpret_cast<WPARAM>(s->headingFont),TRUE);
        s->description=Widget(s,L"STATIC",s->mode==ToolMode::Search?L"Find files by name, then open their folder or review a copy.":s->mode==ToolMode::Profiles?L"Discover customer profiles and copy selected standard folders.":s->mode==ToolMode::History?L"Completed jobs from this session. Repeat copies always receive a fresh review.":help,SS_LEFT|SS_ENDELLIPSIS|SS_NOPREFIX,0);
        const bool compare=s->mode==ToolMode::Compare;
        const wchar_t* fieldNames[]={s->mode==ToolMode::Profiles?L"Look in":compare?L"Left":s->mode==ToolMode::Checksums?L"Folder":L"Search in",L"Include",L"Exclude",compare?L"Right":L"Copy to"};
        for(unsigned i=0;i<4;++i){s->labels[i]=Widget(s,L"STATIC",fieldNames[i],SS_LEFT,0);ShowWindow(s->labels[i],(s->mode==ToolMode::Search || ((s->mode==ToolMode::Profiles || compare) && (i==0 || i==3)) || (s->mode==ToolMode::Checksums && i==0))?SW_SHOW:SW_HIDE);}
        s->root=Widget(s,L"EDIT",s->scanRoot ? s->scanRoot : L"",WS_TABSTOP|ES_AUTOHSCROLL,10); SendMessageW(s->root,EM_SETLIMITTEXT,PATH_LIMIT-1,0);
        s->include=Widget(s,L"EDIT",L"*",WS_TABSTOP|ES_AUTOHSCROLL,11); s->exclude=Widget(s,L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL,12);
        SendMessageW(s->include,EM_SETLIMITTEXT,255,0); SendMessageW(s->exclude,EM_SETLIMITTEXT,255,0);
        SendMessageW(s->root,EM_SETCUEBANNER,0,reinterpret_cast<LPARAM>(L"Root folder; leave blank in profile discovery to scan local Windows volumes"));
        SendMessageW(s->include,EM_SETCUEBANNER,0,reinterpret_cast<LPARAM>(L"Include name patterns, for example *.jpg;*.png"));
        SendMessageW(s->exclude,EM_SETCUEBANNER,0,reinterpret_cast<LPARAM>(L"Exclude name patterns, for example cache;temp*"));
        s->target=Widget(s,L"EDIT",s->action.destination ? s->action.destination : L"",WS_TABSTOP|ES_AUTOHSCROLL,13); SendMessageW(s->target,EM_SETLIMITTEXT,PATH_LIMIT-1,0); SendMessageW(s->target,EM_SETCUEBANNER,0,reinterpret_cast<LPARAM>(L"Existing destination folder for reviewed copies"));
        const wchar_t* names[]={L"Desktop",L"Documents",L"Downloads",L"Pictures",L"Music",L"Videos",L"Favorites"};
        for (unsigned i=0;i<7;++i) { s->checks[i]=Widget(s,L"BUTTON",names[i],WS_TABSTOP|BS_AUTOCHECKBOX,30+static_cast<int>(i)); SendMessageW(s->checks[i],BM_SETCHECK,BST_CHECKED,0); ShowWindow(s->checks[i],s->mode==ToolMode::Profiles ? SW_SHOW : SW_HIDE); }
        s->list=Widget(s,WC_LISTVIEWW,L"",WS_TABSTOP|LVS_REPORT|LVS_SHOWSELALWAYS|(s->mode==ToolMode::Profiles || s->mode==ToolMode::History || s->mode==ToolMode::Shadows ? LVS_SINGLESEL : 0),20);
        ListView_SetExtendedListViewStyle(s->list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_INFOTIP);
        if (!s->plain) { using SetTheme=HRESULT(WINAPI*)(HWND,LPCWSTR,LPCWSTR); HMODULE theme=GetModuleHandleW(L"uxtheme.dll");
            auto set=theme ? reinterpret_cast<SetTheme>(reinterpret_cast<void*>(GetProcAddress(theme,"SetWindowTheme"))) : nullptr; if (set) set(s->list,L"Explorer",nullptr); QuietHeader(s->list,&s->boldFont); }
        const wchar_t* columns[]={L"Name",L"Size / status",L"Full path",L"Details"};
        if(s->mode==ToolMode::History){columns[0]=L"Job";columns[1]=L"Result";columns[2]=L"Source";columns[3]=L"Destination";}
        if(s->mode==ToolMode::Checksums){columns[0]=L"File";columns[1]=L"Result";columns[2]=L"Full path";columns[3]=L"";}
        if(compare){columns[0]=L"File";columns[1]=L"Difference";columns[2]=L"Left";columns[3]=L"Right";}
        if(s->mode==ToolMode::Profiles){columns[0]=L"Profile";columns[1]=L"Status";columns[2]=L"Profile folder";columns[3]=L"Windows volume";}
        for (int i=0;i<4;++i) { LVCOLUMNW c={}; c.mask=LVCF_TEXT|LVCF_WIDTH; c.cx=180; c.pszText=const_cast<wchar_t*>(columns[i]); ListView_InsertColumn(s->list,i,&c); }
        s->status=Widget(s,L"STATIC",s->mode==ToolMode::Profiles ? L"Current account folders use Windows paths. Confirm local paths for other profiles. Choose an existing destination to review the copy." : L"Results are bounded to 5,000 rows / 8 MB. Work is not a filesystem snapshot.",SS_LEFT|SS_NOPREFIX,0);
        s->start=Widget(s,L"BUTTON",s->mode==ToolMode::Delete ? L"Delete permanently..." : s->mode==ToolMode::Profiles?L"Find profiles":compare?L"Compare":s->mode==ToolMode::Checksums?L"Create list":L"Search",WS_TABSTOP,100);
        s->stop=Widget(s,L"BUTTON",L"Stop",WS_TABSTOP,101); EnableWindow(s->stop,FALSE);
        s->open=Widget(s,L"BUTTON",s->mode==ToolMode::History ? L"Jump to source" : L"Open folder",WS_TABSTOP,102);
        s->copy=Widget(s,L"BUTTON",s->mode==ToolMode::History ? L"Repeat copy..." : s->mode==ToolMode::Profiles ? L"Back up selected..." : compare ? L"Copy to right..." : L"Copy selected...",WS_TABSTOP,103);
        s->extra=Widget(s,L"BUTTON",compare?L"Copy to left...":s->mode==ToolMode::Checksums?L"Verify against list":L"Jump to destination",WS_TABSTOP,104);
        s->close=Widget(s,L"BUTTON",L"Close",WS_TABSTOP,IDCANCEL);
        bool searchable=s->mode==ToolMode::Search,profiles=s->mode==ToolMode::Profiles;
        ShowWindow(s->include,searchable ? SW_SHOW : SW_HIDE); ShowWindow(s->exclude,searchable ? SW_SHOW : SW_HIDE);
        ShowWindow(s->target,searchable || profiles || compare ? SW_SHOW : SW_HIDE); ShowWindow(s->extra,s->mode==ToolMode::History || compare || s->mode==ToolMode::Checksums ? SW_SHOW : SW_HIDE);
        ShowWindow(s->root,s->mode==ToolMode::Search || profiles || compare || s->mode==ToolMode::Checksums || s->mode==ToolMode::Streams ? SW_SHOW : SW_HIDE);
        EnableWindow(s->copy,searchable || profiles || s->mode==ToolMode::History); EnableWindow(s->open,s->mode!=ToolMode::Streams && s->mode!=ToolMode::Delete);
        ShowWindow(s->start,s->mode==ToolMode::History ? SW_HIDE : SW_SHOW);
        ShowWindow(s->stop,s->mode==ToolMode::History ? SW_HIDE : SW_SHOW);
        ShowWindow(s->open,s->mode==ToolMode::Streams || s->mode==ToolMode::Delete ? SW_HIDE : SW_SHOW);
        ShowWindow(s->copy,searchable || profiles || compare || s->mode==ToolMode::History ? SW_SHOW : SW_HIDE);
        if(compare){SendMessageW(s->target,EM_SETCUEBANNER,0,reinterpret_cast<LPARAM>(L"Folder to compare with"));SetWindowTextW(s->status,L"Copy to right / Copy to left copies what is missing or newer on the other side, through the usual transfer review. Files that differ only in size are listed, not copied.");}
        if(s->mode==ToolMode::History)SetWindowTextW(s->status,historyStatus);
        HWND formOrder[]={s->labels[0],s->root,s->labels[1],s->include,s->labels[2],s->exclude,s->labels[3],s->target};
        for(HWND field:formOrder)SetWindowPos(field,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        RefreshToolTheme(s); SelectionActions(s);SetTimer(h,1,100,nullptr); return 0;
    }
    if (message==WM_SYSCOLORCHANGE || message==WM_SETTINGCHANGE || message==WM_THEMECHANGED) {
        RefreshToolTheme(s); LayoutTool(s); RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN); return 0;
    }
    if(message==WM_CTLCOLORSTATIC && s->plain){HDC dc=reinterpret_cast<HDC>(w);SetTextColor(dc,GetSysColor(COLOR_WINDOWTEXT));SetBkColor(dc,GetSysColor(COLOR_WINDOW));return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));}
    if(message==WM_CTLCOLORSTATIC){HDC dc=reinterpret_cast<HDC>(w);HWND control=reinterpret_cast<HWND>(l);UiColors colors;const bool canvas=control==s->header || control==s->description || control==s->status;
        SetTextColor(dc,control==s->header ? ColorRef(colors.ink) : ColorRef(colors.muted));SetBkColor(dc,canvas ? ColorRef(colors.canvas) : ColorRef(colors.surface));return reinterpret_cast<LRESULT>(canvas ? s->canvasBrush : s->cardBrush);}
    if(message==WM_ERASEBKGND && !s->plain)return 1;
    if(message==WM_PAINT && !s->plain){PaintTool(s);return 0;}
    if(message==WM_DRAWITEM && !s->plain){auto d=reinterpret_cast<DRAWITEMSTRUCT*>(l);UiColors colors;const bool start=d->CtlID==100;
        PaintButton(d,s->font,s->boldFont,ToolScale(s,6),ColorRef(colors.canvas),start && s->mode!=ToolMode::Delete,start && s->mode==ToolMode::Delete,HotButton(d->hwndItem));return TRUE;}
    if (message==WM_SIZE) { LayoutTool(s); return 0; }
    if (message==WM_GETMINMAXINFO) { auto m=reinterpret_cast<MINMAXINFO*>(l); RECT work={}; SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
        int width=ToolScale(s,800),height=ToolScale(s,520);
        if (work.right-work.left>24 && width>work.right-work.left-24) width=work.right-work.left-24;
        if (work.bottom-work.top>24 && height>work.bottom-work.top-24) height=work.bottom-work.top-24;
        m->ptMinTrackSize={width,height}; return 0; }
    if (message==WM_DPICHANGED) {
        s->dpi=HIWORD(w); ToolFont(s); auto rect=reinterpret_cast<RECT*>(l);
        SetWindowPos(h,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOZORDER|SWP_NOACTIVATE); LayoutTool(s); return 0;
    }
    if (message==WM_CONTEXTMENU && reinterpret_cast<HWND>(w)==s->list) {
        auto row=SelectedRow(s); if (!row || row->id==0xffffffffu) return 0;
        POINT point={static_cast<short>(LOWORD(l)),static_cast<short>(HIWORD(l))};
        if (point.x==-1 && point.y==-1) { RECT r={}; GetWindowRect(s->list,&r); point={r.left+20,r.top+30}; }
        HMENU menu=CreatePopupMenu(); AppendMenuW(menu,MF_STRING,1,L"Copy full path as text"); AppendMenuW(menu,MF_STRING,2,L"Windows properties");
        UINT choice=static_cast<UINT>(TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point.x,point.y,0,h,nullptr)); DestroyMenu(menu);
        if (choice==1) {
            SIZE_T bytes=(Length(row->path)+1)*sizeof(wchar_t); HGLOBAL data=GlobalAlloc(GMEM_MOVEABLE,bytes);
            auto text=data ? static_cast<wchar_t*>(GlobalLock(data)) : nullptr;
            bool copied=text!=nullptr;
            if (text) { CopyText(text,Length(row->path)+1,row->path); GlobalUnlock(data); }
            if (copied && OpenClipboard(h)) { copied=EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,data); CloseClipboard(); }
            else copied=false;
            if (!copied && data) GlobalFree(data);
        } else if (choice==2 && !OpenShellFile(h,row->path,true)) UiAsk(h,L"Properties is unavailable for this path or Windows environment.",L"Properties",MB_OK|MB_ICONINFORMATION);
        return 0;
    }
    if (message==WM_NOTIFY) {
        auto n=reinterpret_cast<NMHDR*>(l);
        if(n->hwndFrom==s->list && n->code==LVN_ITEMCHANGED){SelectionActions(s);return 0;}
        if(n->hwndFrom==s->list && n->code==LVN_GETEMPTYMARKUP){auto empty=reinterpret_cast<NMLVEMPTYMARKUP*>(l);empty->dwFlags=EMF_CENTERED;lstrcpynW(empty->szMarkup,s->mode==ToolMode::History?L"No transfers recorded in this session.":s->mode==ToolMode::Profiles?L"Choose a Windows volume or Users folder, then Find profiles.":s->mode==ToolMode::Compare?L"No differences found.":s->mode==ToolMode::Checksums?L"Create a list, or verify the folder against its list.":L"Choose a folder and select Search to see results.",L_MAX_URL_LENGTH);return TRUE;}
        if (n->hwndFrom==s->list && n->code==LVN_GETINFOTIPW) {
            auto tip=reinterpret_cast<NMLVGETINFOTIPW*>(l); LVITEMW item={}; item.mask=LVIF_PARAM; item.iItem=tip->iItem;
            if (ListView_GetItem(s->list,&item)) { auto row=reinterpret_cast<ToolRow*>(item.lParam); lstrcpynW(tip->pszText,row->path,tip->cchTextMax); }
        }
        return 0;
    }
    if (message==WM_COMMAND) {
        unsigned id=LOWORD(w);
        if (!s->plain && (HIWORD(w)==EN_SETFOCUS || HIWORD(w)==EN_KILLFOCUS)) { InvalidateRect(h,nullptr,FALSE); return 0; } // the field frame follows the focus
        if (id==100) { s->verifyList=false; StartWorker(s); }
        else if (id==101) { CancelTool(s); SetWindowTextW(s->status,s->mode==ToolMode::Delete?L"Stopping at the next safe point. Completed deletions cannot be undone.":L"Stopping at the next safe point."); }
        else if (id==102) ChooseAction(s,false);
        else if (id==103) ChooseAction(s,true);
        else if (id==104) { if (s->mode==ToolMode::Checksums) { s->verifyList=true; StartWorker(s); } else ChooseAction(s,s->mode==ToolMode::Compare,true); }
        else if (id==IDCANCEL) SendMessageW(h,WM_CLOSE,0,0);
        return 0;
    }
    if (message==WM_TIMER) {
        const bool wasPending=s->renderPending;RenderRows(s);
        if (s->thread && WaitForSingleObject(s->thread,0)==WAIT_OBJECT_0 && (s->started || (wasPending&&!s->renderPending))) {
            s->started=false; EnableWindow(s->stop,FALSE);
            bool search=s->mode==ToolMode::Search,profile=s->mode==ToolMode::Profiles;
            EnableWindow(s->open,s->mode==ToolMode::History || search || profile || s->mode==ToolMode::Shadows || s->mode==ToolMode::Compare || s->mode==ToolMode::Checksums); EnableWindow(s->target,TRUE);
            EnableWindow(s->copy,search || profile || s->mode==ToolMode::History);
            if (s->mode!=ToolMode::Delete) { EnableWindow(s->start,TRUE); EnableWindow(s->root,TRUE); EnableWindow(s->include,TRUE); EnableWindow(s->exclude,TRUE); }
            wchar_t status[420]; const wchar_t* result=s->cancel ? L"Canceled" : s->limited ? L"LIMIT REACHED: work/results are incomplete" : L"Finished";
            if (s->mode==ToolMode::Checksums) lstrcpynW(status,s->summary,420);
            else if (s->mode==ToolMode::Delete) wsprintfW(status,L"%s. %u objects deleted; %u errors. Completed deletions cannot be undone. Remaining selected paths are retained.",result,s->deleted,s->errors);
            else wsprintfW(status,L"%s. %u results; %u errors. %s",result,s->count,s->errors,
                s->mode==ToolMode::Profiles ? L"No candidates? Choose a Windows or Users root above. Redirected/cloud-only folders require manual review." : s->mode==ToolMode::Shadows ? L"No rows with no errors means no visible snapshots." : s->mode==ToolMode::Compare ? L"Copy to right / Copy to left copies what is missing or newer on the other side." : L"Hover a result for its full path. Start can run another query.");
            SetWindowTextW(s->status,status); if (!s->plain) InvalidateRect(h,nullptr,FALSE); // fields are enabled again
            if (s->mode==ToolMode::Delete && s->confirmed && !s->errors && !s->cancel) PostMessageW(h,WM_CLOSE,0,0); // nothing to review: back to WayFile
        }
        if(s->renderPending)SetWindowTextW(s->status,L"Results are incomplete: waiting to display remaining rows. Retrying...");
        else if(wasPending&&!s->thread)SetWindowTextW(s->status,s->mode==ToolMode::History?historyStatus:L"All results are displayed."); // rows listed without a worker (History, Delete review) have no completion pass
        SelectionActions(s);
        if (s->closing && !Active(s)) { DestroyWindow(h); s->finished=true; }
        return 0;
    }
    if (message==WM_CLOSE) {
        if (Active(s)) { s->closing=true; CancelTool(s); SetWindowTextW(s->status,L"Waiting for the background operation to stop..."); }
        else { DestroyWindow(h); s->finished=true; }
        return 0;
    }
    if (message==WM_DESTROY) { KillTimer(h,1); if (s->canvasBrush) DeleteObject(s->canvasBrush); if (s->cardBrush) DeleteObject(s->cardBrush); s->canvasBrush=s->cardBrush=nullptr; return 0; }
    return DefWindowProcW(h,message,w,l);
}
ToolAction ShowToolkit(HWND owner,ToolMode mode,const wchar_t* source,const wchar_t* destination,const ShellPaths* selection,bool confirmed) {
    ToolState s={}; s.owner=owner; s.mode=mode; s.scanRoot=Duplicate(mode==ToolMode::Profiles ? L"" : source);
    s.action.destination=Duplicate(IsComputerLocation(destination)?L"":destination); InitializeCriticalSection(&s.lock);
    HDC dc=GetDC(owner); s.dpi=static_cast<unsigned>(GetDeviceCaps(dc,LOGPIXELSX)); ReleaseDC(owner,dc);
    using WindowDpi=UINT(WINAPI*)(HWND);
    auto windowDpi=reinterpret_cast<WindowDpi>(reinterpret_cast<ULONG_PTR>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetDpiForWindow")));
    if (windowDpi) s.dpi=windowDpi(owner);
    if (!s.dpi) s.dpi=96;
    ToolFont(&s);
    WNDCLASSEXW wc={}; wc.cbSize=sizeof(wc); wc.hInstance=GetModuleHandleW(nullptr); wc.lpfnWndProc=ToolProc; wc.lpszClassName=L"WaymarkTools";
    wc.hIcon=(HICON)LoadImageW(wc.hInstance,MAKEINTRESOURCEW(1),IMAGE_ICON,32,32,LR_SHARED);wc.hIconSm=(HICON)LoadImageW(wc.hInstance,MAKEINTRESOURCEW(1),IMAGE_ICON,16,16,LR_SHARED);
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1); RegisterClassExW(&wc);
    const wchar_t* title=mode==ToolMode::Search ? L"Waymark - Search Files" : mode==ToolMode::Profiles ? L"Waymark - Profile Backup" : mode==ToolMode::History ? L"Waymark - Transfer History" : mode==ToolMode::Shadows ? L"Waymark - Shadow Copies" : mode==ToolMode::Delete ? L"Waymark - Delete Permanently" : mode==ToolMode::Compare ? L"Waymark - Compare Folders" : mode==ToolMode::Checksums ? L"Waymark - SHA-256 Checksum List" : L"Waymark - Data Streams";
    bool valid=s.scanRoot && s.action.destination;
    if (mode==ToolMode::Delete && selection) {
        s.selection.paths=static_cast<wchar_t**>(Allocate(selection->count*sizeof(wchar_t*)));
        s.deletePins=static_cast<HANDLE*>(Allocate(selection->count*sizeof(HANDLE)));
        s.deleteIds=static_cast<BY_HANDLE_FILE_INFORMATION*>(Allocate(selection->count*sizeof(BY_HANDLE_FILE_INFORMATION)));
        valid=valid && s.selection.paths && s.deletePins && s.deleteIds;
        for (unsigned i=0;i<selection->count && valid;++i) {
            auto parent=ParentPath(selection->paths[i]);
            HANDLE pin=INVALID_HANDLE_VALUE;
            auto canonical=parent ? CanonicalDirectory(parent,&pin) : nullptr;
            auto path=canonical && IsSafeName(Leaf(selection->paths[i])) ? Join(canonical,Leaf(selection->paths[i])) : nullptr;
            valid=path && !IsShadowPath(path);
            HANDLE object=valid ? CreateFileW(path,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr) : INVALID_HANDLE_VALUE;
            BY_HANDLE_FILE_INFORMATION identity={};
            valid=valid && object!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(object,&identity);
            if (object!=INVALID_HANDLE_VALUE) CloseHandle(object);
            if (valid) {
                s.deleteIds[s.selection.count]=identity; s.deletePins[s.selection.count]=pin; s.selection.paths[s.selection.count++]=path;
                AddRow(&s,Leaf(path),(identity.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) ? L"Link only; target is not traversed" : L"Selected for permanent deletion",path);
            }
            else { Release(path); if (pin!=INVALID_HANDLE_VALUE) CloseHandle(pin); }
            Release(parent); Release(canonical);
        }
        valid=valid && s.selection.count!=0;
    }
    if (mode==ToolMode::History) for (auto job=history;job;job=job->next) {
        wchar_t name[80],detail[180]; wsprintfW(name,L"Job %u%s",job->id,job->moving ? L" (move)" : L"");
        wsprintfW(detail,L"%u copied / %u moved / %u skipped / %u errors%s",job->copied,job->moved,job->skipped,job->errors,job->canceled ? L" / canceled" : L"");
        auto parentFrom=job->tasks ? ParentPath(job->tasks->source) : Duplicate(job->source);
        auto parentTo=job->tasks ? ParentPath(job->tasks->destination) : Duplicate(job->destination);
        auto from=DriveLetterPath(parentFrom),to=DriveLetterPath(parentTo); Release(parentFrom); Release(parentTo);
        AddRow(&s,name,detail,from ? from : L"",to ? to : L"",job->id); Release(from); Release(to);
    }
    RECT rect={}; GetWindowRect(owner,&rect);
    EnableWindow(owner,FALSE);
    s.confirmed=confirmed;
    int width=ToolScale(&s,confirmed?620:920),height=ToolScale(&s,confirmed?360:600); RECT work={}; SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    if (work.right-work.left>24 && width>work.right-work.left-24) width=work.right-work.left-24;
    if (work.bottom-work.top>24 && height>work.bottom-work.top-24) height=work.bottom-work.top-24;
    int x=rect.left+20,y=rect.top+20; if (x+width>work.right) x=work.right-width; if (y+height>work.bottom) y=work.bottom-height;
    HWND dialog=valid ? CreateWindowExW(WS_EX_DLGMODALFRAME,L"WaymarkTools",title,WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN|WS_VISIBLE,
        x,y,width,height,owner,nullptr,wc.hInstance,&s) : nullptr;
    // The destination edit owns its initial copy; release before an action reads it.
    Release(s.action.destination); s.action.destination=nullptr;
    bool quit=false; int quitCode=0;
    if (dialog) {
        LayoutTool(&s); RenderRows(&s);
        if (confirmed) PostMessageW(dialog,WM_COMMAND,MAKEWPARAM(100,BN_CLICKED),reinterpret_cast<LPARAM>(s.start)); // already confirmed in WayFile
        if (mode!=ToolMode::Search && mode!=ToolMode::Delete && mode!=ToolMode::History && mode!=ToolMode::Checksums) StartWorker(&s);
        MSG message={};
        while (!s.finished) {
            int result=GetMessageW(&message,nullptr,0,0);
            if (result<=0) {
                quit=!result; quitCode=static_cast<int>(message.wParam); CancelTool(&s);
                while (Active(&s)) {
                    MsgWaitForMultipleObjects(1,&s.thread,FALSE,100,QS_ALLINPUT);
                    MSG pending={};
                    while (PeekMessageW(&pending,nullptr,0,0,PM_REMOVE)) {
                        if (pending.message==WM_QUIT) { quit=true; quitCode=static_cast<int>(pending.wParam); }
                        else { TranslateMessage(&pending); DispatchMessageW(&pending); }
                    }
                }
                if (IsWindow(dialog)) DestroyWindow(dialog);
                s.finished=true; break;
            }
            if(RouteSystemOverviewMessage(message))continue;
            if ((message.hwnd==dialog || IsChild(dialog,message.hwnd)) && message.message==WM_KEYDOWN && message.wParam==VK_ESCAPE) { SendMessageW(dialog,WM_CLOSE,0,0); continue; }
            if (!IsDialogMessageW(dialog,&message)) { TranslateMessage(&message); DispatchMessageW(&message); }
        }
    } else UiAsk(owner,L"The tool could not be opened or the selected paths could not be prepared safely.",L"Waymark tools",MB_OK|MB_ICONWARNING);
    EnableWindow(owner,TRUE); SetActiveWindow(owner);
    if (s.thread) CloseHandle(s.thread);
    while (s.first) { auto r=s.first; s.first=r->next; Release(r->name); Release(r->detail); Release(r->path); Release(r->other); Release(r); }
    for (unsigned i=0;i<s.selection.count;++i) if (s.deletePins[i]!=INVALID_HANDLE_VALUE) CloseHandle(s.deletePins[i]);
    Release(s.deleteIds); Release(s.deletePins); FreeShellPaths(s.selection); Release(s.scanRoot); Release(s.otherRoot); Release(s.compareRoots[0]); Release(s.compareRoots[1]); DeleteObject(s.font); DeleteObject(s.headingFont); DeleteObject(s.boldFont); DeleteCriticalSection(&s.lock);
    if (quit) PostQuitMessage(quitCode);
    return s.action;
}
bool TestCompareCopy(const wchar_t* root) {
    auto left=Join(root,L"compare-left"),right=Join(root,L"compare-right");
    auto leftSub=left ? Join(left,L"nested") : nullptr,rightSub=right ? Join(right,L"nested") : nullptr;
    auto changed=leftSub ? Join(leftSub,L"left.txt") : nullptr,target=rightSub ? Join(rightSub,L"left.txt") : nullptr;
    auto reverse=rightSub ? Join(rightSub,L"right.txt") : nullptr,reverseTarget=leftSub ? Join(leftSub,L"right.txt") : nullptr;
    bool ok=left && right && leftSub && rightSub && changed && target && reverse && reverseTarget &&
        CreateDirectoryW(left,nullptr) && CreateDirectoryW(right,nullptr) &&
        CreateDirectoryW(leftSub,nullptr) && CreateDirectoryW(rightSub,nullptr);
    auto fixture=[](const wchar_t* path) {
        HANDLE file=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);
        return file!=INVALID_HANDLE_VALUE && CloseHandle(file);
    };
    ok=ok && fixture(changed) && fixture(reverse);
    ToolState state={}; InitializeCriticalSection(&state.lock);
    state.scanRoot=left; state.otherRoot=right;
    if (ok) CompareFolders(&state);
    for (bool toLeft:{false,true}) {
        auto job=ok ? PrepareCompareCopy(state,toLeft) : nullptr;
        ok=ok && job && job->first && !job->first->next && job->preflight && job->conflictChoice==ConflictChoice::UpdateNewer &&
            Equal(job->first->source,toLeft ? reverse : changed) && Equal(job->first->destination,toLeft ? reverseTarget : target);
        if (ok) {
            ok=ScanJob(job) && job->plannedFiles==1 && job->plannedDirectories==0;
            job->preflight=false; RunJob(job);
            ok=ok && job->copied==1 && !job->errors && GetFileAttributesW(toLeft ? reverseTarget : target)!=INVALID_FILE_ATTRIBUTES;
        }
        FreeJob(job);
    }
    while (state.first) {
        auto row=state.first; state.first=row->next;
        Release(row->name); Release(row->detail); Release(row->path); Release(row->other); Release(row);
    }
    DeleteCriticalSection(&state.lock);
    for (auto path:{left,right,leftSub,rightSub,changed,target,reverse,reverseTarget,state.compareRoots[0],state.compareRoots[1]}) Release(path);
    return ok;
}
bool TestToolOperations(const wchar_t* root) {
    bool ok=NameMatches(L"photo.JPG",L"*.jpg;*.png",false,SameNameCharacter) && !NameMatches(L"notes.txt",L"*.jpg;*.png",false,SameNameCharacter) &&
        NameMatches(L"cache",L"cache;temp*",false,SameNameCharacter) && NameMatches(L"a",L"*?*",false,SameNameCharacter);
    auto folder=Join(root,L"tools-fixture"),child=folder ? Join(folder,L"sub") : nullptr,file=child ? Join(child,L"match.txt") : nullptr;
    if (!folder || !child || !file) { Release(folder); Release(child); Release(file); return false; }
    ok=ok && CreateDirectoryW(folder,nullptr) && CreateDirectoryW(child,nullptr);
    const auto localDocuments=std::wstring(folder);
    const auto redirectedDocuments=std::wstring(child);
    ok=ok && ProfileBackupSource(true,redirectedDocuments,localDocuments)==redirectedDocuments;
    ok=ok && ProfileBackupSource(true,std::wstring(child)+L"\\missing",localDocuments).empty();
    ok=ok && ProfileBackupSource(true,L"",localDocuments).empty();
    ok=ok && ProfileBackupSource(false,L"",localDocuments)==localDocuments;
    HANDLE h=CreateFileW(file,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (h!=INVALID_HANDLE_VALUE) CloseHandle(h); else ok=false;
    ToolState s={}; InitializeCriticalSection(&s.lock); CopyText(s.patterns,256,L"*.txt"); Search(&s,folder,0);
    ok=ok && s.count==1 && s.first && Equal(s.first->name,L"match.txt");
    while (s.first) { auto r=s.first; s.first=r->next; Release(r->name); Release(r->detail); Release(r->path); Release(r->other); Release(r); }
    s.last=nullptr; s.count=0; s.bytes=0;
    InterlockedExchange(&s.cancel,1);
    bool canceled=DeleteNode(&s,folder,0); ok=ok && !canceled && GetFileAttributesW(file)!=INVALID_FILE_ATTRIBUTES && s.deleted==0;
    InterlockedExchange(&s.cancel,0);
    HANDLE locked=CreateFileW(file,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    bool removed=locked!=INVALID_HANDLE_VALUE ? DeleteNode(&s,folder,0) : true;
    ok=ok && !removed && GetFileAttributesW(file)!=INVALID_FILE_ATTRIBUTES;
        BY_HANDLE_FILE_INFORMATION original={}; bool identity=locked!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(locked,&original);
    if (locked!=INVALID_HANDLE_VALUE) CloseHandle(locked);
    auto previous=Join(child,L"original-before-replacement.txt");
    bool swapped=identity && previous && MoveFileW(file,previous);
    HANDLE replacement=swapped ? CreateFileW(file,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr) : INVALID_HANDLE_VALUE;
    if (replacement!=INVALID_HANDLE_VALUE) CloseHandle(replacement);
    bool refused=replacement!=INVALID_HANDLE_VALUE && !DeleteNode(&s,file,0,&original);
    ok=ok && refused && GetFileAttributesW(file)!=INVALID_FILE_ATTRIBUTES;
    Release(previous);
    auto outside=Join(root,L"tools-link-target"),link=Join(folder,L"link-outside");
    bool outsideReady=outside && link && CreateDirectoryW(outside,nullptr);
    auto sentinel=outsideReady ? Join(outside,L"must-stay.txt") : nullptr;
    HANDLE keep=sentinel ? CreateFileW(sentinel,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr) : INVALID_HANDLE_VALUE;
    if (keep!=INVALID_HANDLE_VALUE) CloseHandle(keep);
    bool linked=outsideReady && keep!=INVALID_HANDLE_VALUE && CreateSymbolicLinkW(link,outside,3);
    if (!linked && outsideReady && keep!=INVALID_HANDLE_VALUE) linked=CreateSymbolicLinkW(link,outside,1)!=FALSE;
    // Read-only children (git objects, CD copies) must not stop a permanent delete.
    auto readOnly=Join(child,L"read-only.txt");HANDLE ro=readOnly ? CreateFileW(readOnly,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_READONLY,nullptr) : INVALID_HANDLE_VALUE;
    if (ro!=INVALID_HANDLE_VALUE) CloseHandle(ro); else ok=false;
    Release(readOnly);
    removed=DeleteNode(&s,folder,0);
    ok=ok && removed && GetFileAttributesW(folder)==INVALID_FILE_ATTRIBUTES && s.deleted==(linked ? 6u : 5u) && sentinel && GetFileAttributesW(sentinel)!=INVALID_FILE_ATTRIBUTES;
    while (s.first) { auto r=s.first; s.first=r->next; Release(r->name); Release(r->detail); Release(r->path); Release(r->other); Release(r); }
    DeleteCriticalSection(&s.lock); Release(outside); Release(link); Release(sentinel); Release(folder); Release(child); Release(file); return ok;
}


bool TestToolLayouts(){
 INITCOMMONCONTROLSEX common={sizeof(common),ICC_LISTVIEW_CLASSES};if(!InitCommonControlsEx(&common))return false;
 WNDCLASSW cls={};cls.lpfnWndProc=ToolProc;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"WaymarkToolLayoutTest";if(!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
 bool ok=true;
 for(auto mode:{ToolMode::Search,ToolMode::Profiles,ToolMode::History,ToolMode::Compare,ToolMode::Checksums})for(unsigned dpi:{96u,144u,192u}){
  ToolState state={};state.dpi=dpi;state.mode=mode;InitializeCriticalSection(&state.lock);ToolFont(&state);
  HWND h=CreateWindowW(cls.lpszClassName,L"",WS_OVERLAPPEDWINDOW,0,0,1200,900,nullptr,nullptr,cls.hInstance,&state);ok=ok && h;
  if(h)for(int width:{800,920}){RECT outer={0,0,ToolScale(&state,width),ToolScale(&state,560)};AdjustWindowRect(&outer,WS_OVERLAPPEDWINDOW,FALSE);SetWindowPos(h,nullptr,0,0,outer.right-outer.left,outer.bottom-outer.top,SWP_NOMOVE|SWP_NOZORDER);LayoutTool(&state);RECT client;GetClientRect(h,&client);
   for(HWND child=GetWindow(h,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))if(GetWindowLongW(child,GWL_STYLE)&WS_VISIBLE){RECT r;GetWindowRect(child,&r);MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&r),2);ok=ok && r.left>=0 && r.top>=0 && r.right<=client.right && r.bottom<=client.bottom;}
  }
  if(h)DestroyWindow(h);DeleteObject(state.font);DeleteObject(state.headingFont);DeleteObject(state.boldFont);DeleteCriticalSection(&state.lock);
 }
 return ok;
}
