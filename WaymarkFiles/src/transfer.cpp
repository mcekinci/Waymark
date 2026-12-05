#include "../../resources/build_version.hpp"
#include "waymark.hpp"
#include "progress_math.hpp"
#include "name_patterns.hpp"
#include "folder_compare.hpp"

static volatile LONG nextJobId=0;

Job* NewJob() {
    auto j=static_cast<Job*>(Allocate(sizeof(Job)));
    if (!j) return nullptr;
    j->id=static_cast<unsigned>(InterlockedIncrement(&nextJobId));
    j->pauseEvent=CreateEventW(nullptr,TRUE,TRUE,nullptr);
    j->reviewEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    j->log=INVALID_HANDLE_VALUE; j->destinationPin=INVALID_HANDLE_VALUE;
    j->verify=true;
    j->bufferA=static_cast<BYTE*>(Allocate(BUFFER_SIZE));
    j->bufferB=static_cast<BYTE*>(Allocate(BUFFER_SIZE));
    if (!j->pauseEvent || !j->reviewEvent || !j->bufferA || !j->bufferB) { FreeJob(j); return nullptr; }
    return j;
}
void FreeJob(Job* j) {
    if (!j) return;
    Task* p=j->first;
    while (p) { Task* next=p->next; Release(p->source); Release(p->destination); Release(p); p=next; }
    if (j->pauseEvent) CloseHandle(j->pauseEvent);
    if (j->reviewEvent) CloseHandle(j->reviewEvent);
    if (j->thread) CloseHandle(j->thread);
    if (j->log!=INVALID_HANDLE_VALUE) CloseHandle(j->log);
    if (j->destinationPin!=INVALID_HANDLE_VALUE) CloseHandle(j->destinationPin);
    FreeFailures(j->failures);
    Release(j->sourceLabel); Release(j->destinationLabel);
    Release(j->bufferA); Release(j->bufferB); Release(j);
}
bool AddTask(Job* j,const wchar_t* src,const wchar_t* dst) {
    auto t=static_cast<Task*>(Allocate(sizeof(Task)));
    if (!t) return false;
    t->source=Duplicate(src); t->destination=Duplicate(dst);
    if (!t->source || !t->destination) { Release(t->source); Release(t->destination); Release(t); return false; }
    Task** end=&j->first; while (*end) end=&(*end)->next; *end=t; return true;
}
bool Continue(Job* j) {
    if (InterlockedCompareExchange(&j->canceled,0,0)) return false;
    DWORD paused=GetTickCount();
    while (WaitForSingleObject(j->pauseEvent,100)!=WAIT_OBJECT_0) {
        if (InterlockedCompareExchange(&j->canceled,0,0)) { j->pausedMilliseconds+=GetTickCount()-paused; return false; }
    }
    j->pausedMilliseconds+=GetTickCount()-paused;
    return !InterlockedCompareExchange(&j->canceled,0,0);
}
void Notify(Job* j,bool finished) {
    if (!j->window) return;
    DWORD now=GetTickCount();
    if (!finished && now-j->lastUpdate<120) return;
    j->lastUpdate=now;
    auto u=static_cast<JobUpdate*>(Allocate(sizeof(JobUpdate)));
    if (!u) return;
    u->jobId=j->id; u->completedBytes=j->completedBytes; u->skippedBytes=j->skippedBytes;
    u->activeMilliseconds=j->copyStarted ? GetTickCount()-j->copyStarted-j->pausedMilliseconds : 0;
    u->copied=j->copied; u->skipped=j->skipped; u->errors=j->errors; u->directories=j->directories;
    u->percent=j->currentSize ? RatioPixels(j->currentDone,j->currentSize,100) : 0;
    if (u->percent>100) u->percent=100;
    u->finished=finished; u->canceled=j->canceled!=0; u->logFailed=j->logFailed;
    u->scanning=j->scanning; u->plannedFiles=j->plannedFiles; u->plannedBytes=j->plannedBytes; u->collisions=j->collisions;
    CopyText(u->current,1024,j->current);
    if (!PostMessageW(j->window,WM_JOB_UPDATE,0,reinterpret_cast<LPARAM>(u))) Release(u);
}
static bool WriteUtf8(HANDLE h,const wchar_t* text) {
    int size=WideCharToMultiByte(CP_UTF8,0,text,-1,nullptr,0,nullptr,nullptr);
    if (size<=0) return false;
    auto bytes=static_cast<char*>(Allocate(static_cast<SIZE_T>(size)));
    if (!bytes) return false;
    WideCharToMultiByte(CP_UTF8,0,text,-1,bytes,size,nullptr,nullptr);
    DWORD wrote=0; bool ok=WriteFile(h,bytes,static_cast<DWORD>(size-1),&wrote,nullptr) && wrote==static_cast<DWORD>(size-1);
    Release(bytes); return ok;
}
void Log(Job* j,const wchar_t* action,const wchar_t* path,DWORD error) {
    if (j->log==INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t prefix[160], number[32];
    wsprintfW(prefix,L"%04u-%02u-%02u %02u:%02u:%02u\t",st.wYear,st.wMonth,st.wDay,st.wHour,st.wMinute,st.wSecond);
    bool ok=WriteUtf8(j->log,prefix) && WriteUtf8(j->log,action) && WriteUtf8(j->log,L"\t") && WriteUtf8(j->log,path);
    if (error) {
        Number(number,32,error); wchar_t message[512]={}; ErrorText(error,message,512);
        ok=ok && WriteUtf8(j->log,L"\t") && WriteUtf8(j->log,number) && WriteUtf8(j->log,L"\t") && WriteUtf8(j->log,message);
    }
    if (!WriteUtf8(j->log,L"\r\n") || !ok) j->logFailed=true;
}
bool OpenJobLog(Job* j) {
    auto folder=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
    if (!folder) return false;
    // %LOCALAPPDATA%\Waymark\Logs, as Network Rescue uses: the packed app itself runs from a temp cache.
    DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",folder,PATH_LIMIT);
    wchar_t* logs=nullptr;
    if (n && n<PATH_LIMIT) { auto waymark=Join(folder,L"Waymark"); if (waymark && (CreateDirectoryW(waymark,nullptr) || GetLastError()==ERROR_ALREADY_EXISTS)) logs=Join(waymark,L"Logs"); Release(waymark); }
    else {
        n=GetModuleFileNameW(nullptr,folder,PATH_LIMIT);
        if (!n || n>=PATH_LIMIT) { Release(folder); return false; }
        wchar_t* end=folder+n; while (end>folder && end[-1]!=L'\\') --end; *end=0;
        logs=Join(folder,L"Waymark Logs");
    }
    Release(folder);
    if (!logs) return false;
    if (!CreateDirectoryW(logs,nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS) { Release(logs); return false; }
    SYSTEMTIME st; GetLocalTime(&st); wchar_t name[120];
    wsprintfW(name,L"transfer-%04u%02u%02u-%02u%02u%02u-%lu-%lu.tsv",st.wYear,st.wMonth,st.wDay,st.wHour,st.wMinute,st.wSecond,GetCurrentProcessId(),GetTickCount());
    wchar_t* path=Join(logs,name); Release(logs);
    if (!path) return false;
    j->log=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (j->log!=INVALID_HANDLE_VALUE) CopyText(j->logPath,PATH_LIMIT,path);
    Release(path);
    if (j->log==INVALID_HANDLE_VALUE) return false;
    return WriteUtf8(j->log,L"WayFile " WAYMARK_VERSION_TEXT L"\r\nTime\tAction\tPath\tWindows error\tDetails\r\n");
}
void FreeFailures(FailedItem* first) {
    while (first) { auto next=first->next; Release(first->source); Release(first->destination); Release(first); first=next; }
}
unsigned CountFailures(const FailedItem* first) { unsigned count=0; for (;first;first=first->next) ++count; return count; }
bool MergeFailures(FailedItem*& first,FailedItem*& incoming) {
    bool complete=true;
    while (incoming) {
        auto item=incoming; incoming=incoming->next; item->next=nullptr;
        FailedItem* duplicate=nullptr;
        for (auto at=first;at;at=at->next) if (Equal(at->source,item->source) && Equal(at->destination,item->destination)) { duplicate=at; break; }
        if (duplicate) { duplicate->error=item->error;duplicate->fromMove=duplicate->fromMove||item->fromMove; FreeFailures(item); }
        else if (CountFailures(first)>=1000) { complete=false; FreeFailures(item); }
        else { item->next=first; first=item; }
    }
    return complete;
}
static void Fail(Job* j,const wchar_t* path,DWORD error) {
    ++j->errors; j->lastFailure=error; Log(j,L"ERROR",path,error);
    if (j->retryAllowed && !j->committed && j->failureSource && j->failureDestination &&
        error!=ERROR_NOT_SUPPORTED && error!=ERROR_INVALID_PARAMETER && error!=ERROR_DIRECTORY) {
        Log(j,L"RETRY_SOURCE",j->failureSource);
        Log(j,L"RETRY_DESTINATION",j->failureDestination);
        auto item=static_cast<FailedItem*>(Allocate(sizeof(FailedItem)));
        if (item) {
            item->source=Duplicate(j->failureSource); item->destination=Duplicate(j->failureDestination); item->error=error;item->fromMove=j->moving||j->recoveryCopy;
            if (!item->source || !item->destination) { FreeFailures(item); item=nullptr; }
        }
        if (!item || !MergeFailures(j->failures,item)) j->queueIncomplete=true;
    }
    Notify(j);
}
static bool SameNameCharacter(wchar_t a,wchar_t b) { return CompareStringOrdinal(&a,1,&b,1,TRUE)==CSTR_EQUAL; }
// Category filter: with no filter every file is included.
static bool Included(const Job* j,const wchar_t* path) { return !j->filter || NameMatches(Leaf(path),j->filter,true,SameNameCharacter); }
static UINT VolumeType(const wchar_t* path,wchar_t* fileSystem,DWORD capacity) {
    auto volume=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t))); UINT type=DRIVE_UNKNOWN;
    if (volume && GetVolumePathNameW(path,volume,PATH_LIMIT)) { type=GetDriveTypeW(volume); if (fileSystem && !GetVolumeInformationW(volume,nullptr,0,nullptr,nullptr,nullptr,fileSystem,capacity)) *fileSystem=0; }
    Release(volume); return type;
}
// FAT and FAT32 cannot hold a file of 4 GiB or more; exFAT and NTFS can.
static bool TooLargeForTarget(const wchar_t* destination,ULONGLONG size) {
    if (size<=0xFFFFFFFFull) return false;
    wchar_t fileSystem[16]={}; VolumeType(destination,fileSystem,16); return Equal(fileSystem,L"FAT") || Equal(fileSystem,L"FAT32");
}
static bool SameIdentity(HANDLE a,HANDLE b) {
    BY_HANDLE_FILE_INFORMATION x={},y={};
    return GetFileInformationByHandle(a,&x) && GetFileInformationByHandle(b,&y) &&
        x.dwVolumeSerialNumber==y.dwVolumeSerialNumber && x.nFileIndexHigh==y.nFileIndexHigh && x.nFileIndexLow==y.nFileIndexLow;
}
static bool ResolveConflict(Job* j,const wchar_t* source,const wchar_t* destination) {
    if (!j->askOnConflict) return true;
    if (!j->window) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return false; }
    auto request=static_cast<ConflictRequest*>(Allocate(sizeof(ConflictRequest)));
    if (!request) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return false; }
    request->answered=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    request->source=source; request->destination=destination; request->choice=ConflictChoice::Cancel;
    if (!request->answered || !PostMessageW(j->window,WM_JOB_CONFLICT,0,reinterpret_cast<LPARAM>(request))) {
        DWORD error=GetLastError(); if (request->answered) CloseHandle(request->answered); Release(request); SetLastError(error); return false;
    }
    // The UI owns the pending message until it signals. Do not free the request
    // early on cancellation: a queued UI message would otherwise reference it.
    DWORD waited=WaitForSingleObject(request->answered,INFINITE);
    ConflictChoice choice=request->choice;
    CloseHandle(request->answered); Release(request);
    if (waited!=WAIT_OBJECT_0) { SetLastError(ERROR_INVALID_HANDLE); return false; }
    if (InterlockedCompareExchange(&j->canceled,0,0)) { SetLastError(ERROR_REQUEST_ABORTED); return false; }
    j->askOnConflict=false; j->conflictChoice=choice; j->replace=choice==ConflictChoice::OverwriteAll;
    if (choice==ConflictChoice::Cancel) { InterlockedExchange(&j->canceled,1); SetLastError(ERROR_REQUEST_ABORTED); return false; }
    Log(j,choice==ConflictChoice::OverwriteAll ? L"POLICY_OVERWRITE_ALL" : choice==ConflictChoice::KeepBoth ? L"POLICY_KEEP_BOTH" : L"POLICY_SKIP_ALL",destination);
    return true;
}
static wchar_t* UniqueTarget(const wchar_t* destination) {
    unsigned length=Length(destination);
    if (length+24>=PATH_LIMIT) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return nullptr; }
    const wchar_t* name=Leaf(destination); unsigned extension=length;
    for (const wchar_t* p=name+1;*p;++p) if (*p==L'.') extension=static_cast<unsigned>(p-destination);
    auto result=static_cast<wchar_t*>(Allocate((length+24)*sizeof(wchar_t)));
    if (!result) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return nullptr; }
    auto volume=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));DWORD component=0;
    bool known=volume && GetVolumePathNameW(destination,volume,PATH_LIMIT) && GetVolumeInformationW(volume,nullptr,0,nullptr,&component,nullptr,nullptr,0);
    DWORD volumeError=GetLastError();Release(volume);
    if(!known || component<8){Release(result);SetLastError(known?ERROR_FILENAME_EXCED_RANGE:volumeError);return nullptr;}
    unsigned prefix=static_cast<unsigned>(name-destination),extLength=length-extension;
    for (unsigned number=1;number<=9999;++number) {
        wchar_t suffix[24]; wsprintfW(suffix,L" (%u)",number);unsigned suffixLength=Length(suffix);
        unsigned keepExt=extLength<component-suffixLength-1?extLength:component-suffixLength-1;
        unsigned base=extension-prefix;if(base>component-suffixLength-keepExt)base=component-suffixLength-keepExt;
        if(base && name[base-1]>=0xd800 && name[base-1]<=0xdbff)--base;
        lstrcpynW(result,destination,static_cast<int>(prefix+base+1));lstrcatW(result,suffix);
        unsigned end=Length(result);CopyText(result+end,keepExt+1,destination+extension);
        DWORD attributes=GetFileAttributesW(result),error=GetLastError();
        if (attributes==INVALID_FILE_ATTRIBUTES && error==ERROR_FILE_NOT_FOUND) return result;
        if (attributes==INVALID_FILE_ATTRIBUTES) { Release(result); SetLastError(error); return nullptr; }
    }
    Release(result); SetLastError(ERROR_FILE_EXISTS); return nullptr;
}
// Small-file workers wait while the job is paused and stop on cancel, without touching the job's counters.
static bool Running(Job* j) {
    while (WaitForSingleObject(j->pauseEvent,100)!=WAIT_OBJECT_0) if (InterlockedCompareExchange(&j->canceled,0,0)) return false;
    return !InterlockedCompareExchange(&j->canceled,0,0);
}
static bool SameContent(Job* j,const wchar_t* source,const wchar_t* destination,BYTE* bufferA,BYTE* bufferB,bool worker) {
    HANDLE a=CreateFileW(source,GENERIC_READ,FILE_SHARE_READ|(j->moving ? FILE_SHARE_DELETE : 0),nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (a==INVALID_HANDLE_VALUE) return false;
    HANDLE b=CreateFileW(destination,GENERIC_READ,FILE_SHARE_READ|(j->moving ? FILE_SHARE_DELETE : 0),nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (b==INVALID_HANDLE_VALUE) { DWORD e=GetLastError(); CloseHandle(a); SetLastError(e); return false; }
    bool good=true; DWORD error=ERROR_CRC; LARGE_INTEGER sa={},sb={};
    if (!GetFileSizeEx(a,&sa) || !GetFileSizeEx(b,&sb)) { good=false; error=GetLastError(); }
    else if (sa.QuadPart!=sb.QuadPart) good=false;
    else for (;;) {
        if (!(worker ? Running(j) : Continue(j))) { good=false; error=ERROR_REQUEST_ABORTED; break; }
        DWORD na=0,nb=0;
        if (!ReadFile(a,bufferA,BUFFER_SIZE,&na,nullptr) || !ReadFile(b,bufferB,BUFFER_SIZE,&nb,nullptr)) { good=false; error=GetLastError(); break; }
        if (na!=nb) { good=false; break; }
        for (DWORD i=0;i<na;++i) if (bufferA[i]!=bufferB[i]) { good=false; break; }
        if (!good || !na) break;
        if (!worker) Notify(j);
    }
    CloseHandle(b); CloseHandle(a); if (!good) SetLastError(error); return good;
}
bool CompareFiles(Job* j,const wchar_t* source,const wchar_t* destination) { return SameContent(j,source,destination,j->bufferA,j->bufferB,false); }
static bool VerifyStreams(Job* j,const wchar_t* source,const wchar_t* target,BYTE* bufferA=nullptr,BYTE* bufferB=nullptr) {
    const bool worker=bufferA!=nullptr; if (!worker) { bufferA=j->bufferA; bufferB=j->bufferB; }
    if (!SameContent(j,source,target,bufferA,bufferB,worker)) return false;
    WIN32_FIND_STREAM_DATA data={};
    HANDLE streams=FindFirstStreamW(source,FindStreamInfoStandard,&data,0);
    if (streams==INVALID_HANDLE_VALUE) {
        DWORD e=GetLastError();
        if (e==ERROR_HANDLE_EOF) return true;
        // A filesystem without named streams has only the primary stream.
        auto volume=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
        DWORD flags=0;
        bool noStreams=volume && GetVolumePathNameW(source,volume,PATH_LIMIT) &&
            GetVolumeInformationW(volume,nullptr,0,nullptr,nullptr,&flags,nullptr,0) && !(flags&FILE_NAMED_STREAMS);
        Release(volume); if (noStreams) return true;
        SetLastError(e); return false;
    }
    bool ok=true;
    do {
        if (Equal(data.cStreamName,L"::$DATA")) continue;
        unsigned a=Length(source),b=Length(target),n=Length(data.cStreamName);
        if (a+n>=PATH_LIMIT || b+n>=PATH_LIMIT) { SetLastError(ERROR_FILENAME_EXCED_RANGE); ok=false; break; }
        auto s=static_cast<wchar_t*>(Allocate((a+n+1)*sizeof(wchar_t)));
        auto t=static_cast<wchar_t*>(Allocate((b+n+1)*sizeof(wchar_t)));
        if (!s || !t) { Release(s); Release(t); SetLastError(ERROR_NOT_ENOUGH_MEMORY); ok=false; break; }
        CopyText(s,a+n+1,source); lstrcatW(s,data.cStreamName);
        CopyText(t,b+n+1,target); lstrcatW(t,data.cStreamName);
        ok=SameContent(j,s,t,bufferA,bufferB,worker); DWORD e=GetLastError(); Release(s); Release(t); SetLastError(e);
        if (!ok) break;
    } while (FindNextStreamW(streams,&data));
    DWORD e=GetLastError();
    if (ok && e!=ERROR_HANDLE_EOF) ok=false;
    FindClose(streams); if (!ok) SetLastError(e); return ok;
}
static DWORD CALLBACK CopyProgress(LARGE_INTEGER total,LARGE_INTEGER transferred,LARGE_INTEGER,LARGE_INTEGER,DWORD,DWORD,HANDLE,HANDLE,LPVOID context) {
    auto j=static_cast<Job*>(context);
    j->currentDone=static_cast<ULONGLONG>(transferred.QuadPart); j->currentSize=static_cast<ULONGLONG>(total.QuadPart);
    if (j->testCancelOnProgress && transferred.QuadPart>0) InterlockedExchange(&j->canceled,1);
    Notify(j); return Continue(j) ? PROGRESS_CONTINUE : PROGRESS_CANCEL;
}
static void RemoveTemporary(const wchar_t* path) {
    DWORD attr=GetFileAttributesW(path);
    if (attr!=INVALID_FILE_ATTRIBUTES && (attr&FILE_ATTRIBUTE_READONLY)) SetFileAttributesW(path,attr&~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY));
    DeleteFileW(path);
}
static bool SameFileInfo(const BY_HANDLE_FILE_INFORMATION& a,const BY_HANDLE_FILE_INFORMATION& b) {
    return a.dwVolumeSerialNumber==b.dwVolumeSerialNumber && a.nFileIndexHigh==b.nFileIndexHigh && a.nFileIndexLow==b.nFileIndexLow &&
        a.nFileSizeHigh==b.nFileSizeHigh && a.nFileSizeLow==b.nFileSizeLow && CompareFileTime(&a.ftLastWriteTime,&b.ftLastWriteTime)==0;
}
static bool RemoveMovedSource(Job* j,const wchar_t* src,const wchar_t* dst,const BY_HANDLE_FILE_INFORMATION& original,bool directory) {
    if (!Continue(j)) return false;
    HANDLE guard=CreateFileW(src,GENERIC_READ|DELETE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    BY_HANDLE_FILE_INFORMATION current={};
    if (guard==INVALID_HANDLE_VALUE) return false;
    if (!GetFileInformationByHandle(guard,&current)) { DWORD error=GetLastError(); CloseHandle(guard); SetLastError(error); return false; }
    bool ok=!(current.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) && SameFileInfo(original,current);
    if (!ok) { CloseHandle(guard); SetLastError(ERROR_FILE_INVALID); return false; }
    HANDLE target=directory ? INVALID_HANDLE_VALUE : CreateFileW(dst,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (!directory) ok=target!=INVALID_HANDLE_VALUE && VerifyStreams(j,src,dst);
    if (ok && Continue(j)) ok=DeleteOpened(guard);
    else ok=false;
    DWORD error=GetLastError();
    if (target!=INVALID_HANDLE_VALUE) CloseHandle(target);
    CloseHandle(guard);
    if (ok) { if (!directory) ++j->moved; Log(j,L"MOVE_SOURCE_REMOVED",src); }
    else SetLastError(error ? error : ERROR_REQUEST_ABORTED);
    return ok;
}
static bool CopyOneFile(Job* j,const wchar_t* src,const wchar_t* dst) {
    wchar_t* unique=nullptr; bool replace=j->replace;
    // "Rename existing to .old": the original's new name, so any failure before the commit can give it its name back.
    wchar_t* renamedOld=nullptr;
    // A rename-back that fails (another program created the name meanwhile) is logged with the backup's path, never overwritten.
    auto restoreOld=[&]{ if (!renamedOld) return; if (MoveFileExW(renamedOld,dst,MOVEFILE_WRITE_THROUGH)) Log(j,L"EXISTING_RESTORED",dst); else Log(j,L"EXISTING_KEPT_AS_OLD",renamedOld); Release(renamedOld); renamedOld=nullptr; };
    HANDLE pin=CreateFileW(src,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if (pin==INVALID_HANDLE_VALUE) { Fail(j,src,GetLastError()); return false; }
    BY_HANDLE_FILE_INFORMATION info={};
    if (!GetFileInformationByHandle(pin,&info) || (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_ENCRYPTED))) {
        CloseHandle(pin); Fail(j,src,ERROR_NOT_SUPPORTED); return false;
    }
    if (TooLargeForTarget(dst,(static_cast<ULONGLONG>(info.nFileSizeHigh)<<32)|info.nFileSizeLow)) { CloseHandle(pin); Fail(j,dst,ERROR_FILE_TOO_LARGE); return false; }
    DWORD dstAttr=GetFileAttributesW(dst);
    if (dstAttr!=INVALID_FILE_ATTRIBUTES) {
        HANDLE dh=CreateFileW(dst,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        bool same=dh!=INVALID_HANDLE_VALUE && SameIdentity(pin,dh);
        if (dh!=INVALID_HANDLE_VALUE) CloseHandle(dh);
        if (same || (dstAttr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))) { CloseHandle(pin); Fail(j,dst,ERROR_INVALID_PARAMETER); return false; }
        if (!ResolveConflict(j,src,dst)) {
            DWORD error=GetLastError(); CloseHandle(pin);
            if (!j->canceled) Fail(j,dst,error);
            return false;
        }
        replace=j->replace;
        if (!replace && j->conflictChoice==ConflictChoice::UpdateNewer) {
            WIN32_FILE_ATTRIBUTE_DATA existing={};
            replace=GetFileAttributesExW(dst,GetFileExInfoStandard,&existing) && folder_compare::newer(info.ftLastWriteTime,existing.ftLastWriteTime)>0;
        }
        if (!replace && j->conflictChoice==ConflictChoice::RenameOld) {
            // Keep the existing file as "name.old" (numbered if that exists too), then copy normally.
            unsigned n=Length(dst); auto old=static_cast<wchar_t*>(Allocate((n+5)*sizeof(wchar_t))); wchar_t* aside=nullptr;
            if (old) { CopyText(old,n+5,dst); lstrcatW(old,L".old"); if (GetFileAttributesW(old)!=INVALID_FILE_ATTRIBUTES) aside=UniqueTarget(old); }
            bool renamed=old && (aside || GetFileAttributesW(old)==INVALID_FILE_ATTRIBUTES) && MoveFileExW(dst,aside ? aside : old,MOVEFILE_WRITE_THROUGH);
            DWORD error=GetLastError();
            if (renamed) { Log(j,L"EXISTING_RENAMED_OLD",aside ? aside : old); renamedOld=Duplicate(aside ? aside : old);
                // Without a copy of the backup's name there is no way back later: put the original back now and stop.
                if (!renamedOld) { MoveFileExW(aside ? aside : old,dst,MOVEFILE_WRITE_THROUGH); Release(old); Release(aside); CloseHandle(pin); Fail(j,dst,ERROR_NOT_ENOUGH_MEMORY); return false; } }
            Release(old); Release(aside);
            if (!renamed) { CloseHandle(pin); Fail(j,dst,error ? error : ERROR_NOT_ENOUGH_MEMORY); return false; }
        } else if (!replace && j->conflictChoice==ConflictChoice::KeepBoth) {
            unique=UniqueTarget(dst);
            if (!unique) { DWORD error=GetLastError(); CloseHandle(pin); Fail(j,dst,error); return false; }
            dst=unique;
        } else if (!replace) { j->skippedBytes=SaturatingSizeAdd(j->skippedBytes,(static_cast<ULONGLONG>(info.nFileSizeHigh)<<32)|info.nFileSizeLow); ++j->skipped; Log(j,L"SKIP_EXISTS",dst); CloseHandle(pin); return true; }
    } else if (GetLastError()!=ERROR_FILE_NOT_FOUND && GetLastError()!=ERROR_PATH_NOT_FOUND) {
        DWORD e=GetLastError(); CloseHandle(pin); Fail(j,dst,e); return false;
    }
    // Place the temporary file beside the target, then commit on the same volume.
    auto parent=Duplicate(dst);
    if (!parent) { CloseHandle(pin); Fail(j,dst,ERROR_NOT_ENOUGH_MEMORY); Release(unique); restoreOld(); return false; }
    wchar_t* leaf=const_cast<wchar_t*>(Leaf(parent)); *leaf=0;
    wchar_t name[128];
    wsprintfW(name,L".waymark-%lu-%lu-%lu.partial",GetCurrentProcessId(),GetTickCount(),j->copied+j->skipped+j->errors);
    wchar_t* temp=Join(parent,name); Release(parent);
    if (!temp) { CloseHandle(pin); Fail(j,dst,GetLastError()); Release(unique); restoreOld(); return false; }
    CopyText(j->current,1024,Leaf(src)); j->currentDone=0; j->currentSize=0; Notify(j);
    BOOL cancel=FALSE;
    bool copied=CopyFileExW(src,temp,CopyProgress,j,&cancel,COPY_FILE_FAIL_IF_EXISTS)!=FALSE;
    DWORD error=GetLastError();
    if (!copied) {
        // A collision belongs to somebody else; never remove that file.
        if (error!=ERROR_FILE_EXISTS && error!=ERROR_ALREADY_EXISTS) RemoveTemporary(temp);
        if (j->canceled) Log(j,L"CANCELED",src); else Fail(j,src,error);
        Release(temp); Release(unique); CloseHandle(pin); restoreOld(); return false;
    }
    DWORD attributes=GetFileAttributesW(temp);
    bool ready=attributes!=INVALID_FILE_ATTRIBUTES;
    if (ready && (attributes&FILE_ATTRIBUTE_READONLY)) ready=SetFileAttributesW(temp,attributes&~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY))!=FALSE;
    if (ready) {
        HANDLE flush=CreateFileW(temp,GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (flush==INVALID_HANDLE_VALUE) ready=false;
        else { ready=FlushFileBuffers(flush)!=FALSE; error=GetLastError(); CloseHandle(flush); SetLastError(error); }
    }
    if (ready && (j->verify || j->moving)) {
        wchar_t text[1024]=L"Verifying: ";
        lstrcpynW(text+11,Leaf(src),1013); CopyText(j->current,1024,text); Notify(j);
        ready=VerifyStreams(j,src,temp);
    }
    // CopyFileEx preserves last-write time but does not promise creation time.
    // Apply the pinned source metadata before committing the temporary file.
    if (ready) {
        HANDLE metadata=CreateFileW(temp,FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(metadata==INVALID_HANDLE_VALUE) ready=false;
        else { ready=SetFileTime(metadata,&info.ftCreationTime,&info.ftLastAccessTime,&info.ftLastWriteTime)!=FALSE; DWORD metadataError=GetLastError(); CloseHandle(metadata); SetLastError(metadataError); }
    }
    if (ready && !Continue(j)) { ready=false; SetLastError(ERROR_REQUEST_ABORTED); }
    error=GetLastError();
    if (ready) {
        DWORD flags=MOVEFILE_WRITE_THROUGH|(replace ? MOVEFILE_REPLACE_EXISTING : 0);
        ready=MoveFileExW(temp,dst,flags)!=FALSE; error=GetLastError();
    }
    if (!ready) {
        RemoveTemporary(temp);
        if (j->canceled) Log(j,L"CANCELED",src);
        else if (!replace && (error==ERROR_FILE_EXISTS || error==ERROR_ALREADY_EXISTS)) { ++j->skipped; Log(j,L"SKIP_EXISTS",dst); }
        else Fail(j,dst,error);
        restoreOld();
    } else {
        Release(renamedOld); renamedOld=nullptr; // committed: the original stays as name.old, as chosen
        j->committed=true;
        j->completedBytes=SaturatingSizeAdd(j->completedBytes,(static_cast<ULONGLONG>(info.nFileSizeHigh)<<32)|info.nFileSizeLow);
        ++j->copied; Log(j,j->verify ? L"COPIED_VERIFIED" : L"COPIED_UNVERIFIED",dst);
        // CD/DVD files are always read-only; copies of them should be editable.
        if ((attributes&FILE_ATTRIBUTE_READONLY) && VolumeType(src,nullptr,0)==DRIVE_CDROM) { attributes&=~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY); Log(j,L"READONLY_CLEARED_OPTICAL_SOURCE",dst); }
        if (!SetFileAttributesW(dst,attributes)) Fail(j,dst,GetLastError());
    }
    CloseHandle(pin);
    if (ready && j->moving && !RemoveMovedSource(j,src,dst,info,false)) {
        Fail(j,src,GetLastError()); ready=false; // Destination is kept; original is never retried as a blind delete.
    }
    Release(temp); Release(unique); Notify(j); return ready;
}
// Same-volume file move: rename the pinned source instead of copying its bytes. Folders are
// recreated and emptied as before so counts stay exact. Any refusal
// (other volume, existing target, open children) returns false and the verified copy path runs.
static bool RenameWithinVolume(Job* j,const wchar_t* src,const wchar_t* dst) {
    if (j->testCancelOnProgress) return false; // That self-test exercises cancellation of the copy path.
    if (GetFileAttributesW(dst)!=INVALID_FILE_ATTRIBUTES || GetLastError()!=ERROR_FILE_NOT_FOUND) return false;
    HANDLE pin=CreateFileW(src,DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if (pin==INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info={};
    SIZE_T bytes=Length(dst)*sizeof(wchar_t);
    auto rename=static_cast<FILE_RENAME_INFO*>(Allocate(sizeof(FILE_RENAME_INFO)+bytes));
    bool ok=rename && GetFileInformationByHandle(pin,&info) && !(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_ENCRYPTED|FILE_ATTRIBUTE_DIRECTORY)) && Continue(j);
    if (ok) { rename->ReplaceIfExists=FALSE; rename->RootDirectory=nullptr; rename->FileNameLength=static_cast<DWORD>(bytes); memcpy(rename->FileName,dst,bytes);
        ok=SetFileInformationByHandle(pin,FileRenameInfo,rename,static_cast<DWORD>(sizeof(FILE_RENAME_INFO)+bytes))!=FALSE; }
    Release(rename); CloseHandle(pin);
    if (!ok) return false;
    j->committed=true;
    ++j->copied; ++j->moved; j->completedBytes=SaturatingSizeAdd(j->completedBytes,(static_cast<ULONGLONG>(info.nFileSizeHigh)<<32)|info.nFileSizeLow);
    Log(j,L"MOVED_BY_RENAME",dst); Notify(j); return true;
}
// Multi-threaded small-file copy: in a copy (not a move), files under 8 MiB whose destination does not exist yet are
// copied, flushed, verified and committed by up to four workers, the same steps as CopyOneFile. Every decision (conflicts,
// counters, the log, the retry queue) stays on the job thread, which applies the results in folder order; anything
// unusual found by a worker goes back to the job thread's usual copy.
constexpr ULONGLONG SmallFileBytes=8ull<<20; constexpr unsigned BatchFiles=64,BatchWorkers=4;
enum class SmallOutcome { Serial, Copied, Exists, Canceled, SourceFailed, DestinationFailed };
struct SmallItem { wchar_t* source; wchar_t* destination; SmallOutcome outcome; DWORD error,attributesError; ULONGLONG size; bool opticalCleared; };
struct SmallBatch { Job* job; volatile LONG next; unsigned count; SmallItem items[BatchFiles]; };
static volatile LONG partialSequence=0;
static DWORD CALLBACK SmallProgress(LARGE_INTEGER,LARGE_INTEGER,LARGE_INTEGER,LARGE_INTEGER,DWORD,DWORD,HANDLE,HANDLE,LPVOID context) {
    return Running(static_cast<Job*>(context)) ? PROGRESS_CONTINUE : PROGRESS_CANCEL;
}
static void CopySmall(Job* j,SmallItem& it,BYTE* bufferA,BYTE* bufferB) {
    HANDLE pin=CreateFileW(it.source,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    BY_HANDLE_FILE_INFORMATION info={};
    bool usual=pin!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(pin,&info) && !(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_ENCRYPTED));
    it.size=(static_cast<ULONGLONG>(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
    if (usual) { usual=GetFileAttributesW(it.destination)==INVALID_FILE_ATTRIBUTES; DWORD e=GetLastError(); usual=usual && (e==ERROR_FILE_NOT_FOUND || e==ERROR_PATH_NOT_FOUND); }
    usual=usual && it.size<SmallFileBytes && !TooLargeForTarget(it.destination,it.size);
    auto parent=usual ? Duplicate(it.destination) : nullptr; wchar_t* temp=nullptr;
    if (parent) { *const_cast<wchar_t*>(Leaf(parent))=0; wchar_t name[128]; wsprintfW(name,L".waymark-%lu-%lu-s%ld.partial",GetCurrentProcessId(),GetTickCount(),InterlockedIncrement(&partialSequence)); temp=Join(parent,name); Release(parent); }
    if (!temp) { if (pin!=INVALID_HANDLE_VALUE) CloseHandle(pin); it.outcome=SmallOutcome::Serial; return; } // the job thread copies (or reports) it the usual way
    BOOL cancel=FALSE;
    if (!CopyFileExW(it.source,temp,SmallProgress,j,&cancel,COPY_FILE_FAIL_IF_EXISTS)) {
        it.error=GetLastError();
        if (it.error!=ERROR_FILE_EXISTS && it.error!=ERROR_ALREADY_EXISTS) RemoveTemporary(temp); // a collision belongs to somebody else
        it.outcome=j->canceled ? SmallOutcome::Canceled : SmallOutcome::SourceFailed; Release(temp); CloseHandle(pin); return;
    }
    DWORD attributes=GetFileAttributesW(temp);
    bool ready=attributes!=INVALID_FILE_ATTRIBUTES;
    if (ready && (attributes&FILE_ATTRIBUTE_READONLY)) ready=SetFileAttributesW(temp,attributes&~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY))!=FALSE;
    if (ready) {
        HANDLE flush=CreateFileW(temp,GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (flush==INVALID_HANDLE_VALUE) ready=false;
        else { ready=FlushFileBuffers(flush)!=FALSE; DWORD e=GetLastError(); CloseHandle(flush); SetLastError(e); }
    }
    if (ready && j->verify) ready=VerifyStreams(j,it.source,temp,bufferA,bufferB);
    if (ready) {
        HANDLE metadata=CreateFileW(temp,FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if (metadata==INVALID_HANDLE_VALUE) ready=false;
        else { ready=SetFileTime(metadata,&info.ftCreationTime,&info.ftLastAccessTime,&info.ftLastWriteTime)!=FALSE; DWORD e=GetLastError(); CloseHandle(metadata); SetLastError(e); }
    }
    if (ready && !Running(j)) { ready=false; SetLastError(ERROR_REQUEST_ABORTED); }
    DWORD error=GetLastError();
    if (ready) { ready=MoveFileExW(temp,it.destination,MOVEFILE_WRITE_THROUGH)!=FALSE; error=GetLastError(); }
    if (!ready) {
        RemoveTemporary(temp); it.error=error;
        it.outcome=j->canceled ? SmallOutcome::Canceled : error==ERROR_FILE_EXISTS || error==ERROR_ALREADY_EXISTS ? SmallOutcome::Exists : SmallOutcome::DestinationFailed;
    } else {
        it.outcome=SmallOutcome::Copied;
        if ((attributes&FILE_ATTRIBUTE_READONLY) && VolumeType(it.source,nullptr,0)==DRIVE_CDROM) { attributes&=~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY); it.opticalCleared=true; }
        if (!SetFileAttributesW(it.destination,attributes)) it.attributesError=GetLastError();
    }
    Release(temp); CloseHandle(pin);
}
static DWORD WINAPI SmallWorker(void* parameter) {
    auto batch=static_cast<SmallBatch*>(parameter);
    auto a=static_cast<BYTE*>(Allocate(BUFFER_SIZE)),b=static_cast<BYTE*>(Allocate(BUFFER_SIZE));
    for (LONG i=InterlockedIncrement(&batch->next)-1;i<static_cast<LONG>(batch->count);i=InterlockedIncrement(&batch->next)-1)
        if (a && b) CopySmall(batch->job,batch->items[i],a,b);
    Release(a); Release(b); return 0;
}
static bool RunSmallBatch(Job* j,SmallBatch& batch,unsigned depth) {
    if (!batch.count) return true;
    bool ok=true;
    if (InterlockedCompareExchange(&j->canceled,0,0)) ok=false; // not started: nothing to apply
    else {
        batch.job=j; batch.next=0; HANDLE threads[BatchWorkers]={}; DWORD started=0;
        for (unsigned i=0;i<BatchWorkers && i<batch.count;++i) if ((threads[started]=CreateThread(nullptr,0,SmallWorker,&batch,0,nullptr))!=nullptr) ++started;
        wsprintfW(j->current,L"Copying %u small files",batch.count); j->currentDone=0; j->currentSize=0;
        while (started && WaitForMultipleObjects(started,threads,TRUE,120)==WAIT_TIMEOUT) Notify(j);
        for (DWORD i=0;i<started;++i) CloseHandle(threads[i]);
        for (unsigned i=0;i<batch.count;++i) {
            auto& it=batch.items[i];
            if (it.outcome==SmallOutcome::Serial || it.outcome==SmallOutcome::Exists) { if (!CopyNode(j,it.source,it.destination,depth)) ok=false; continue; }
            // The same retry context CopyNode gives a file.
            auto oldSource=j->failureSource; auto oldDestination=j->failureDestination; bool oldAllowed=j->retryAllowed,oldCommitted=j->committed;
            j->failureSource=it.source; j->failureDestination=it.destination; j->retryAllowed=true; j->committed=false;
            if (it.outcome==SmallOutcome::Copied) {
                j->committed=true; j->completedBytes=SaturatingSizeAdd(j->completedBytes,it.size);
                ++j->copied; Log(j,j->verify ? L"COPIED_VERIFIED" : L"COPIED_UNVERIFIED",it.destination);
                if (it.opticalCleared) Log(j,L"READONLY_CLEARED_OPTICAL_SOURCE",it.destination);
                if (it.attributesError) Fail(j,it.destination,it.attributesError);
            } else if (it.outcome==SmallOutcome::Canceled) { Log(j,L"CANCELED",it.source); ok=false; }
            else { Fail(j,it.outcome==SmallOutcome::SourceFailed ? it.source : it.destination,it.error); ok=false; }
            j->failureSource=oldSource; j->failureDestination=oldDestination; j->retryAllowed=oldAllowed; j->committed=oldCommitted;
        }
    }
    for (unsigned i=0;i<batch.count;++i) { Release(batch.items[i].source); Release(batch.items[i].destination); }
    batch.count=0; Notify(j); return ok;
}
static bool CopyNodeInternal(Job* j,const wchar_t* src,const wchar_t* dst,unsigned depth) {
    if (!Continue(j)) return false;
    if (depth>256) { Fail(j,src,ERROR_DIRECTORY); return false; }
    DWORD attributes=GetFileAttributesW(src);
    if (attributes==INVALID_FILE_ATTRIBUTES) { Fail(j,src,GetLastError()); return false; }
    if (attributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_ENCRYPTED)) {
        ++j->skipped; Log(j,L"SKIP_LINK_OR_ENCRYPTED",src); Notify(j); return false;
    }
    if (!(attributes&FILE_ATTRIBUTE_DIRECTORY)) {
        if (!Included(j,src)) { ++j->filtered; Log(j,L"SKIP_FILTER",src); return true; }
        return (j->moving && RenameWithinVolume(j,src,dst)) || CopyOneFile(j,src,dst);
    }
    HANDLE sourcePin=INVALID_HANDLE_VALUE;
    wchar_t* canonicalSource=CanonicalDirectory(src,&sourcePin);
    if (!canonicalSource) { Fail(j,src,GetLastError()); return false; }
    // Recheck the opened object; a junction may have replaced the selected path.
    HANDLE noFollow=CreateFileW(src,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION ni={};
    bool sourceSafe=noFollow!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(noFollow,&ni) && !(ni.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) && SameIdentity(sourcePin,noFollow);
    if (noFollow!=INVALID_HANDLE_VALUE) CloseHandle(noFollow);
    if (!sourceSafe) { Release(canonicalSource); CloseHandle(sourcePin); Fail(j,src,ERROR_NOT_SUPPORTED); return false; }
    // The destination may not exist yet: canonicalize its parent first.
    auto parent=Duplicate(dst); wchar_t* prospective=nullptr;
    if (parent) {
        wchar_t* at=const_cast<wchar_t*>(Leaf(parent)); auto name=Duplicate(at); *at=0;
        auto cp=CanonicalDirectory(parent);
        if (cp && name) prospective=Join(cp,name);
        Release(cp); Release(name); Release(parent);
    }
    if (!prospective || Within(prospective,canonicalSource)) {
        Release(prospective); Release(canonicalSource); CloseHandle(sourcePin); Fail(j,dst,ERROR_INVALID_PARAMETER); return false;
    }
    Release(prospective); Release(canonicalSource);
    DWORD da=GetFileAttributesW(dst);
    if (da!=INVALID_FILE_ATTRIBUTES && (!(da&FILE_ATTRIBUTE_DIRECTORY) || (da&FILE_ATTRIBUTE_REPARSE_POINT))) {
        CloseHandle(sourcePin); Fail(j,dst,ERROR_NOT_SUPPORTED); return false;
    }
    if (da==INVALID_FILE_ATTRIBUTES && !CreateDirectoryW(dst,nullptr)) { DWORD e=GetLastError(); CloseHandle(sourcePin); Fail(j,dst,e); return false; }
    HANDLE destinationPin=CreateFileW(dst,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION di={};
    if (destinationPin==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(destinationPin,&di) || (di.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)) {
        DWORD e=GetLastError(); if (destinationPin!=INVALID_HANDLE_VALUE) CloseHandle(destinationPin); CloseHandle(sourcePin); Fail(j,dst,e ? e : ERROR_NOT_SUPPORTED); return false;
    }
    ++j->directories;
    wchar_t* pattern=Join(src,L"*");
    if (!pattern) { CloseHandle(destinationPin); CloseHandle(sourcePin); Fail(j,src,ERROR_NOT_ENOUGH_MEMORY); return false; }
    WIN32_FIND_DATAW data={}; HANDLE find=FindFirstFileW(pattern,&data); Release(pattern);
    unsigned errorsBefore=j->errors,skippedBefore=j->skipped; ULONGLONG filteredBefore=j->filtered;
    bool ok=true;
    if (find==INVALID_HANDLE_VALUE) {
        DWORD e=GetLastError(); if (e!=ERROR_FILE_NOT_FOUND) { Fail(j,src,e); ok=false; }
    } else {
        j->retryAllowed=false; // Partial directory retries must use failed children, never the whole tree.
        auto batch=j->moving || j->isRetry || j->testCancelOnProgress ? nullptr : static_cast<SmallBatch*>(Allocate(sizeof(SmallBatch)));
        do {
            if (Equal(data.cFileName,L".") || Equal(data.cFileName,L"..")) continue;
            if (!Continue(j)) { ok=false; break; }
            wchar_t* a=Join(src,data.cFileName); wchar_t* b=Join(dst,data.cFileName);
            const ULONGLONG size=(static_cast<ULONGLONG>(data.nFileSizeHigh)<<32)|data.nFileSizeLow;
            if (batch && a && b && !(data.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_ENCRYPTED)) && size<SmallFileBytes && Included(j,a)) {
                batch->items[batch->count++]={a,b,SmallOutcome::Serial};
                if (batch->count==BatchFiles && !RunSmallBatch(j,*batch,depth+1)) ok=false;
                continue;
            }
            if (batch && !RunSmallBatch(j,*batch,depth+1)) ok=false; // the log keeps folder order
            if (!a || !b) { Fail(j,src,ERROR_NOT_ENOUGH_MEMORY); ok=false; }
            else if (!CopyNode(j,a,b,depth+1)) ok=false;
            Release(a); Release(b);
        } while (FindNextFileW(find,&data));
        DWORD e=GetLastError();
        if (batch) { if (!RunSmallBatch(j,*batch,depth+1)) ok=false; Release(batch); }
        if (!j->canceled && e!=ERROR_NO_MORE_FILES) { Fail(j,src,e); ok=false; }
        FindClose(find);
    }
    // Children change the folder's times, so the source folder's times are applied last.
    HANDLE stamp=CreateFileW(dst,FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    bool stamped=stamp!=INVALID_HANDLE_VALUE && SameIdentity(stamp,destinationPin) && SetFileTime(stamp,&ni.ftCreationTime,&ni.ftLastAccessTime,&ni.ftLastWriteTime);
    if (stamp!=INVALID_HANDLE_VALUE) CloseHandle(stamp);
    if (!stamped) Log(j,L"DIRECTORY_TIMES_NOT_SET",dst,GetLastError());
    Log(j,L"DIRECTORY",dst); CloseHandle(destinationPin); CloseHandle(sourcePin);
    if (j->moving && ok && !j->canceled && j->errors==errorsBefore && j->skipped==skippedBefore && j->filtered==filteredBefore) {
        // File size/mtime changes as children move; identity is still checked.
        HANDLE cleanup=CreateFileW(src,DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        BY_HANDLE_FILE_INFORMATION now={};
        bool same=cleanup!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(cleanup,&now) && !(now.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) &&
            now.dwVolumeSerialNumber==ni.dwVolumeSerialNumber && now.nFileIndexHigh==ni.nFileIndexHigh && now.nFileIndexLow==ni.nFileIndexLow;
        bool removed=same && DeleteOpened(cleanup); DWORD error=GetLastError();
        if (cleanup!=INVALID_HANDLE_VALUE) CloseHandle(cleanup);
        if (!removed) { Fail(j,src,error ? error : ERROR_DIR_NOT_EMPTY); ok=false; }
        else Log(j,L"MOVE_EMPTY_DIRECTORY_REMOVED",src);
    }
    return ok;
}
static bool PinTaskParent(Job* j,const wchar_t* path,HANDLE& pin) {
    auto parent=Duplicate(path);
    if (parent) *const_cast<wchar_t*>(Leaf(parent))=0;
    auto canonical=parent ? CanonicalDirectory(parent,&pin) : nullptr;
    const DWORD error=GetLastError();
    const bool permitted=canonical && Within(canonical,parent) && Within(parent,canonical);
    if (!permitted) Fail(j,path,canonical ? ERROR_NOT_SUPPORTED : error ? error : ERROR_PATH_NOT_FOUND);
    Release(canonical); Release(parent);
    return permitted;
}
bool CopyNode(Job* j,const wchar_t* src,const wchar_t* dst,unsigned depth) {
    auto oldSource=j->failureSource; auto oldDestination=j->failureDestination;
    bool oldAllowed=j->retryAllowed,oldCommitted=j->committed;
    j->failureSource=src; j->failureDestination=dst; j->retryAllowed=true; j->committed=false;
    HANDLE sourceParent=INVALID_HANDLE_VALUE,destinationParent=INVALID_HANDLE_VALUE;
    const bool compareTask=j->compareCopy && depth==0;
    const bool permitted=(!compareTask || PinTaskParent(j,src,sourceParent)) &&
        (!(j->isRetry || compareTask) || PinTaskParent(j,dst,destinationParent));
    bool ok=permitted && CopyNodeInternal(j,src,dst,depth);
    if (sourceParent!=INVALID_HANDLE_VALUE) CloseHandle(sourceParent);
    if (destinationParent!=INVALID_HANDLE_VALUE) CloseHandle(destinationParent);
    j->failureSource=oldSource; j->failureDestination=oldDestination; j->retryAllowed=oldAllowed; j->committed=oldCommitted;
    return ok;
}
static bool ScanNode(Job* j,const wchar_t* src,const wchar_t* dst,unsigned depth) {
    if (!Continue(j)) return false;
    CopyText(j->current,1024,Leaf(src)); Notify(j);
    WIN32_FILE_ATTRIBUTE_DATA data={};
    if (depth>256 || !GetFileAttributesExW(src,GetFileExInfoStandard,&data)) { ++j->scanErrors; return true; }
    if (data.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_ENCRYPTED)) { ++j->scanSkipped; return true; }
    DWORD target=GetFileAttributesW(dst),targetError=GetLastError();
    if (target==INVALID_FILE_ATTRIBUTES && targetError!=ERROR_FILE_NOT_FOUND && targetError!=ERROR_PATH_NOT_FOUND) ++j->scanErrors;
    if (!(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) {
        ++j->plannedFiles;
        ULONGLONG size=(static_cast<ULONGLONG>(data.nFileSizeHigh)<<32)|data.nFileSizeLow;
        if (TooLargeForTarget(dst,size)) ++j->oversized;
        if (~static_cast<ULONGLONG>(0)-j->plannedBytes<size) { ++j->scanErrors; return true; }
        j->plannedBytes+=size;
        if (target!=INVALID_FILE_ATTRIBUTES) {
            if (target&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) ++j->scanErrors;
            else ++j->collisions;
        }
        return true;
    }
    // Pin the source and inspect the opened object without following reparse
    // points. Preflight must not walk out through a junction or create targets.
    HANDLE pin=CreateFileW(src,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION info={};
    if (pin==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(pin,&info) || (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) || !(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) {
        if (pin!=INVALID_HANDLE_VALUE) CloseHandle(pin);
        ++j->scanErrors; return true;
    }
    ++j->plannedDirectories;
    if (target!=INVALID_FILE_ATTRIBUTES && (!(target&FILE_ATTRIBUTE_DIRECTORY) || (target&FILE_ATTRIBUTE_REPARSE_POINT))) ++j->scanErrors;
    wchar_t* pattern=Join(src,L"*");
    if (!pattern) { CloseHandle(pin); ++j->scanErrors; return true; }
    WIN32_FIND_DATAW child={}; HANDLE find=FindFirstFileW(pattern,&child); Release(pattern);
    bool ok=true;
    if (find==INVALID_HANDLE_VALUE) { if (GetLastError()!=ERROR_FILE_NOT_FOUND) ++j->scanErrors; }
    else {
        for (;;) {
            if (!Equal(child.cFileName,L".") && !Equal(child.cFileName,L"..")) {
                wchar_t* a=Join(src,child.cFileName); wchar_t* b=Join(dst,child.cFileName);
                if (!a || !b) ++j->scanErrors;
                else ok=ScanNode(j,a,b,depth+1);
                Release(a); Release(b);
                if (!ok) break;
            }
            if (!FindNextFileW(find,&child)) { if (GetLastError()!=ERROR_NO_MORE_FILES) ++j->scanErrors; break; }
        }
        FindClose(find);
    }
    CloseHandle(pin); return ok;
}
bool ScanJob(Job* j) {
    j->plannedFiles=0; j->plannedDirectories=0; j->plannedBytes=0;
    j->collisions=0; j->scanSkipped=0; j->scanErrors=0; j->oversized=0; j->scanning=true;
    bool ok=true;
    for (Task* t=j->first;t && ok;t=t->next) ok=ScanNode(j,t->source,t->destination,0);
    j->scanning=false; return ok && !j->canceled;
}
DWORD WINAPI RunJob(void* parameter) {
    auto j=static_cast<Job*>(parameter);
    if (j->moving) j->verify=true;
    while (!SizeServiceIdle() && Continue(j)) { CopyText(j->current,1024,L"Waiting for folder-size scans to release their handles..."); Notify(j); Sleep(20); }
    if (j->preflight) {
        bool ready=ScanJob(j);
        if (ready && j->window) {
            ready=PostMessageW(j->window,WM_JOB_REVIEW,0,reinterpret_cast<LPARAM>(j))!=FALSE;
            if (ready) ready=WaitForSingleObject(j->reviewEvent,INFINITE)==WAIT_OBJECT_0 && j->reviewAccepted;
        } else ready=false;
        if (!ready) InterlockedExchange(&j->canceled,1);
    }
    j->copyStarted=GetTickCount(); j->pausedMilliseconds=0;
    for (Task* t=j->first; t && Continue(j); t=t->next) {
        t->attempted=true;
        const auto skipped=j->skipped,errors=j->errors;
        const auto filtered=j->filtered;
        const bool ok=CopyNode(j,t->source,t->destination);
        t->recovered=ok && j->skipped==skipped && j->errors==errors && j->filtered==filtered;
        j->currentDone=0; j->currentSize=0;
    }
    if (j->log!=INVALID_HANDLE_VALUE) { Log(j,j->canceled ? L"JOB_CANCELED" : L"JOB_FINISHED",L""); if (!FlushFileBuffers(j->log)) j->logFailed=true; }
    Notify(j,true);
    if (j->window) PostMessageW(j->window,WM_JOB_FINISHED,j->id,0);
    return 0;
}
