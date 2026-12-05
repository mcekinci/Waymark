#include "waymark.hpp"
#include "progress_math.hpp"

namespace {
struct Service {
    CRITICAL_SECTION lock;
    bool initialized;
    HWND window;
    HANDLE wake[2],thread[2];
    SizeRequest* pending[2];
    volatile LONG generation[2],completed[2],active[2],stopping;
} service={};
struct Scan {
    unsigned pane;
    LONG generation;
    DWORD started;
    uint64_t bytes,entries,limit;
    bool partial,canceled,test;
};
bool KeepScanning(Scan& s) {
    if (!s.test && (InterlockedCompareExchange(&service.stopping,0,0) ||
        InterlockedCompareExchange(&service.generation[s.pane],0,0)!=s.generation)) {
        s.canceled=true; return false;
    }
    if (s.entries>=s.limit || GetTickCount()-s.started>30000) { s.partial=true; return false; }
    return true;
}
void ScanDirectory(Scan& s,const wchar_t* path,unsigned depth) {
    if (!KeepScanning(s)) return;
    if (depth>128) { s.partial=true; return; }
    HANDLE pin=CreateFileW(path,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION info={};
    if (pin==INVALID_HANDLE_VALUE || !GetFileInformationByHandle(pin,&info) ||
        (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) || !(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) {
        if (pin!=INVALID_HANDLE_VALUE) CloseHandle(pin);
        s.partial=true; return;
    }
    auto pattern=Join(path,L"*"); WIN32_FIND_DATAW data={};
    HANDLE find=pattern ? FindFirstFileW(pattern,&data) : INVALID_HANDLE_VALUE;
    DWORD error=pattern ? GetLastError() : ERROR_NOT_ENOUGH_MEMORY; Release(pattern);
    if (find==INVALID_HANDLE_VALUE) { if (error!=ERROR_FILE_NOT_FOUND) s.partial=true; }
    else {
        for (;;) {
            if (!KeepScanning(s)) break;
            if (!Equal(data.cFileName,L".") && !Equal(data.cFileName,L"..")) {
                ++s.entries;
                if (data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) s.partial=true;
                else if (data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) {
                    auto child=Join(path,data.cFileName);
                    if (child) ScanDirectory(s,child,depth+1); else s.partial=true;
                    Release(child);
                } else if (!AddSize(s.bytes,(static_cast<uint64_t>(data.nFileSizeHigh)<<32)|data.nFileSizeLow)) s.partial=true;
            }
            if (!FindNextFileW(find,&data)) { if (GetLastError()!=ERROR_NO_MORE_FILES) s.partial=true; break; }
        }
        FindClose(find);
    }
    CloseHandle(pin);
}
void SendBatch(SizeBatch*& batch,bool finished) {
    if (!batch) return;
    batch->finished=finished;
    if (!PostMessageW(service.window,WM_SIZE_BATCH,0,reinterpret_cast<LPARAM>(batch))) Release(batch);
    batch=nullptr;
}
SizeBatch* NewBatch(const SizeRequest* request) {
    auto batch=static_cast<SizeBatch*>(Allocate(sizeof(SizeBatch)));
    if (batch) { batch->pane=request->pane; batch->generation=request->generation; }
    return batch;
}
DWORD WINAPI Worker(void* parameter) {
    unsigned pane=static_cast<unsigned>(reinterpret_cast<ULONG_PTR>(parameter));
    for (;;) {
        WaitForSingleObject(service.wake[pane],INFINITE);
        if (InterlockedCompareExchange(&service.stopping,0,0)) break;
        EnterCriticalSection(&service.lock);
        auto request=service.pending[pane]; service.pending[pane]=nullptr;
        if (request) InterlockedExchange(&service.active[pane],1);
        LeaveCriticalSection(&service.lock);
        if (!request) continue;
        auto batch=NewBatch(request); uint64_t totalEntries=0; DWORD lastBatch=GetTickCount();
        auto resolved=request->canonical ? nullptr : CanonicalDirectory(request->root);
        const auto root=request->canonical ? request->root : resolved;
        for (auto item=root ? request->first : nullptr;item && batch;item=item->next) {
            Scan scan={}; scan.pane=pane; scan.generation=request->generation; scan.started=GetTickCount();
            scan.limit=totalEntries<1000000 ? (1000000-totalEntries<200000 ? 1000000-totalEntries : 200000) : 0;
            auto path=Join(root,item->name);
            if (path) ScanDirectory(scan,path,0); else scan.partial=true;
            Release(path); totalEntries+=scan.entries;
            if (scan.canceled) break;
            auto& result=batch->results[batch->count++]; CopyText(result.name,260,item->name);
            result.bytes=scan.bytes; result.state=scan.partial ? FolderSizeState::Partial : FolderSizeState::Complete;
            if (batch->count==32 || GetTickCount()-lastBatch>=250) {
                SendBatch(batch,false); batch=NewBatch(request); lastBatch=GetTickCount();
            }
        }
        SendBatch(batch,true);
        InterlockedExchange(&service.completed[pane],request->generation);
        Release(resolved); FreeSizeRequest(request);
        InterlockedExchange(&service.active[pane],0);
    }
    return 0;
}
}
void FreeSizeRequest(SizeRequest* request) {
    if (!request) return;
    auto item=request->first;
    while (item) { auto next=item->next; Release(item); item=next; }
    Release(request->root); Release(request);
}
bool StartSizeService(HWND window) {
    if (!InitializeCriticalSectionAndSpinCount(&service.lock,1000)) return false;
    service.initialized=true; service.window=window;
    for (unsigned i=0;i<2;++i) {
        service.wake[i]=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if (service.wake[i]) service.thread[i]=CreateThread(nullptr,0,Worker,reinterpret_cast<void*>(static_cast<ULONG_PTR>(i)),0,nullptr);
        if (!service.thread[i]) {
            StopSizeService();
            for (unsigned j=0;j<2;++j) if (service.thread[j]) WaitForSingleObject(service.thread[j],INFINITE);
            SizeServiceStopped(); return false;
        }
    }
    return true;
}
void CancelSizeScan(unsigned pane) {
    if (!service.initialized || pane>1) return;
    EnterCriticalSection(&service.lock);
    InterlockedIncrement(&service.generation[pane]);
    auto old=service.pending[pane]; service.pending[pane]=nullptr;
    LeaveCriticalSection(&service.lock); FreeSizeRequest(old);
    using CancelIo=BOOL(WINAPI*)(HANDLE);
    auto cancel=reinterpret_cast<CancelIo>(reinterpret_cast<ULONG_PTR>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"CancelSynchronousIo")));
    if (cancel && service.thread[pane]) cancel(service.thread[pane]);
}
void SubmitSizeRequest(SizeRequest* request) {
    if (!request) return;
    unsigned pane=request->pane;
    if (!service.initialized || pane>1 || service.stopping) { FreeSizeRequest(request); return; }
    EnterCriticalSection(&service.lock);
    auto old=service.pending[pane]; service.pending[pane]=request;
    InterlockedExchange(&service.generation[pane],request->generation);
    LeaveCriticalSection(&service.lock); FreeSizeRequest(old); SetEvent(service.wake[pane]);
}
void StopSizeService() {
    if (!service.initialized) return;
    InterlockedExchange(&service.stopping,1);
    using CancelIo=BOOL(WINAPI*)(HANDLE);
    auto cancel=reinterpret_cast<CancelIo>(reinterpret_cast<ULONG_PTR>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"CancelSynchronousIo")));
    for (unsigned i=0;i<2;++i) {
        CancelSizeScan(i); if (service.wake[i]) SetEvent(service.wake[i]);
        if (cancel && service.thread[i]) cancel(service.thread[i]);
    }
}
bool SizeServiceIdle() {
    if (!service.initialized) return true;
    EnterCriticalSection(&service.lock);
    bool idle=!service.pending[0] && !service.pending[1] && !InterlockedCompareExchange(&service.active[0],0,0) && !InterlockedCompareExchange(&service.active[1],0,0);
    LeaveCriticalSection(&service.lock); return idle;
}
bool SizeScanFinished(unsigned pane,LONG generation) {
    return !service.initialized || (pane<2 && InterlockedCompareExchange(&service.completed[pane],0,0)==generation);
}
bool SizeServiceStopped() {
    if (!service.initialized) return true;
    for (auto thread:service.thread) if (thread && WaitForSingleObject(thread,0)!=WAIT_OBJECT_0) return false;
    for (unsigned i=0;i<2;++i) {
        if (service.thread[i]) CloseHandle(service.thread[i]);
        if (service.wake[i]) CloseHandle(service.wake[i]);
        service.thread[i]=service.wake[i]=nullptr;
    }
    DeleteCriticalSection(&service.lock); service.initialized=false; return true;
}
bool TestFolderSizes(const wchar_t* fixtureRoot) {
    auto root=Join(fixtureRoot,L"size-fixture"),child=root ? Join(root,L"nested") : nullptr;
    auto file=child ? Join(child,L"sample.bin") : nullptr;
    bool ok=root && child && file && CreateDirectoryW(root,nullptr) && CreateDirectoryW(child,nullptr);
    if (ok) {
        HANDLE h=CreateFileW(file,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        BYTE bytes[37]={}; DWORD wrote=0;
        ok=h!=INVALID_HANDLE_VALUE && WriteFile(h,bytes,37,&wrote,nullptr) && wrote==37;
        if (h!=INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    if (ok) {
        Scan scan={}; scan.test=true; scan.started=GetTickCount(); scan.limit=200000;
        ScanDirectory(scan,root,0); ok=scan.bytes==37 && !scan.partial && !scan.canceled;
        Scan limited={}; limited.test=true; limited.started=GetTickCount(); limited.limit=1;
        ScanDirectory(limited,root,0); ok=ok && limited.partial && limited.bytes<=37;
    }
    Release(root); Release(child); Release(file); return ok;
}
