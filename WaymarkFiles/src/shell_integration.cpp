#include "shell_integration.hpp"
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <new>

static constexpr unsigned MAX_FILES=4096;
static constexpr SIZE_T MAX_DROP_BYTES=16*1024*1024;
static const GUID unknownId={0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID dataId={0x10e,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID sourceId={0x121,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID targetId={0x122,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static const GUID enumId={0x103,0,0,{0xc0,0,0,0,0,0,0,0x46}};
static bool GuidEqual(REFIID a,const GUID& b) {
    if (a.Data1!=b.Data1 || a.Data2!=b.Data2 || a.Data3!=b.Data3) return false;
    for (unsigned i=0;i<8;++i) if (a.Data4[i]!=b.Data4[i]) return false;
    return true;
}
void FreeShellPaths(ShellPaths& f) { for (unsigned i=0;i<f.count;++i) Release(f.paths[i]); Release(f.paths); f={}; }
void FreeImportedFiles(ImportedFiles* f) { if (f) { FreeShellPaths(f->files); Release(f->destination); Release(f); } }
static HMODULE SystemModule(const wchar_t* name) {
    wchar_t dir[MAX_PATH+1]; UINT n=GetSystemDirectoryW(dir,MAX_PATH+1); if (!n || n>MAX_PATH) return nullptr;
    auto path=Join(dir,name); HMODULE module=path ? LoadLibraryW(path) : nullptr; Release(path); return module;
}
static HGLOBAL Pack(const ShellPaths& f) {
    if (!f.count || f.count>MAX_FILES) return nullptr;
    SIZE_T bytes=sizeof(DROPFILES)+sizeof(wchar_t);
    for (unsigned i=0;i<f.count;++i) {
        unsigned n=Length(f.paths[i]); if (!n || n>=PATH_LIMIT) return nullptr;
        bytes+=(static_cast<SIZE_T>(n)+1)*sizeof(wchar_t); if (bytes>MAX_DROP_BYTES) return nullptr;
    }
    HGLOBAL block=GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,bytes); if (!block) return nullptr;
    auto header=static_cast<DROPFILES*>(GlobalLock(block)); if (!header) { GlobalFree(block); return nullptr; }
    header->pFiles=sizeof(DROPFILES); header->fWide=TRUE;
    auto out=reinterpret_cast<wchar_t*>(reinterpret_cast<BYTE*>(header)+sizeof(DROPFILES));
    for (unsigned i=0;i<f.count;++i) { unsigned n=Length(f.paths[i]); CopyText(out,n+1,f.paths[i]); out+=n+1; }
    GlobalUnlock(block); return block;
}
static bool Unpack(HGLOBAL block,ShellPaths& f) {
    SIZE_T bytes=GlobalSize(block); if (bytes<sizeof(DROPFILES)+2 || bytes>MAX_DROP_BYTES) return false;
    auto h=static_cast<DROPFILES*>(GlobalLock(block)); if (!h) return false;
    bool ok=false; ShellPaths decoded={};
    // Only bounded UTF-16 filesystem lists. Virtual Shell objects are not file paths.
    if (h->fWide && h->pFiles>=sizeof(DROPFILES) && h->pFiles%2==0 && h->pFiles<bytes) {
        auto p=reinterpret_cast<const wchar_t*>(reinterpret_cast<const BYTE*>(h)+h->pFiles);
        SIZE_T left=(bytes-h->pFiles)/sizeof(wchar_t);
        decoded.paths=static_cast<wchar_t**>(Allocate(MAX_FILES*sizeof(wchar_t*)));
        if (decoded.paths) while (left) {
            if (!*p) { ok=decoded.count!=0; break; }
            unsigned n=0; while (n<left && n<PATH_LIMIT && p[n]) ++n;
            if (!n || n>=left || n>=PATH_LIMIT || decoded.count>=MAX_FILES) break;
            auto copy=static_cast<wchar_t*>(Allocate((static_cast<SIZE_T>(n)+1)*sizeof(wchar_t)));
            if (!copy) break;
            CopyText(copy,n+1,p); decoded.paths[decoded.count++]=copy; p+=n+1; left-=n+1;
        }
    }
    GlobalUnlock(block); if (!ok) FreeShellPaths(decoded); else f=decoded; return ok;
}
static FORMATETC FileFormat() { FORMATETC f={}; f.cfFormat=CF_HDROP; f.dwAspect=DVASPECT_CONTENT; f.lindex=-1; f.tymed=TYMED_HGLOBAL; return f; }
static bool Supports(const FORMATETC* f) { return f && f->cfFormat==CF_HDROP && f->dwAspect==DVASPECT_CONTENT && f->lindex==-1 && (f->tymed&TYMED_HGLOBAL); }
class FormatEnum final:public IEnumFORMATETC {
    LONG refs=1; ULONG position=0;
public:
    explicit FormatEnum(ULONG p=0):position(p) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if (!out) return E_POINTER;
        *out=nullptr;
        if (!GuidEqual(id,unknownId) && !GuidEqual(id,enumId)) return E_NOINTERFACE;
        *out=static_cast<IEnumFORMATETC*>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs)); }
    ULONG STDMETHODCALLTYPE Release() override { LONG n=InterlockedDecrement(&refs); if (!n) { this->~FormatEnum(); ::Release(this); } return static_cast<ULONG>(n); }
    HRESULT STDMETHODCALLTYPE Next(ULONG n,FORMATETC* out,ULONG* fetched) override {
        if (!out || (!fetched && n!=1)) return E_POINTER;
        ULONG got=0; if (n && !position) { *out=FileFormat(); position=1; got=1; }
        if (fetched) *fetched=got;
        return got==n ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Skip(ULONG n) override { if (!n) return S_OK; bool one=!position && n==1; position=1; return one ? S_OK : S_FALSE; }
    HRESULT STDMETHODCALLTYPE Reset() override { position=0; return S_OK; }
    HRESULT STDMETHODCALLTYPE Clone(IEnumFORMATETC** out) override {
        if (!out) return E_POINTER;
        auto p=Allocate(sizeof(FormatEnum)); *out=p ? new(p) FormatEnum(position) : nullptr; return *out ? S_OK : E_OUTOFMEMORY;
    }
};
class FileData final:public IDataObject {
    LONG refs=1; HGLOBAL files;
public:
    explicit FileData(HGLOBAL f):files(f) {}
    ~FileData() { GlobalFree(files); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if (!out) return E_POINTER;
        *out=nullptr;
        if (!GuidEqual(id,unknownId) && !GuidEqual(id,dataId)) return E_NOINTERFACE;
        *out=static_cast<IDataObject*>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs)); }
    ULONG STDMETHODCALLTYPE Release() override { LONG n=InterlockedDecrement(&refs); if (!n) { this->~FileData(); ::Release(this); } return static_cast<ULONG>(n); }
    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* format,STGMEDIUM* out) override {
        if (!out) return E_POINTER;
        *out={}; if (!Supports(format)) return DV_E_FORMATETC;
        ShellPaths f={}; if (!Unpack(files,f)) return E_OUTOFMEMORY;
        out->hGlobal=Pack(f); FreeShellPaths(f); if (!out->hGlobal) return E_OUTOFMEMORY;
        out->tymed=TYMED_HGLOBAL; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*,STGMEDIUM*) override { return DATA_E_FORMATETC; }
    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* f) override { return Supports(f) ? S_OK : DV_E_FORMATETC; }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*,FORMATETC* f) override { if (f) f->ptd=nullptr; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC*,STGMEDIUM*,BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction,IEnumFORMATETC** out) override {
        if (!out) return E_POINTER;
        *out=nullptr; if (direction!=DATADIR_GET) return E_NOTIMPL;
        auto p=Allocate(sizeof(FormatEnum)); if (!p) return E_OUTOFMEMORY; *out=new(p) FormatEnum(); return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*,DWORD,IAdviseSink*,DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }
};
class FileSource final:public IDropSource {
    LONG refs=1;
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if (!out) return E_POINTER;
        *out=nullptr;
        if (!GuidEqual(id,unknownId) && !GuidEqual(id,sourceId)) return E_NOINTERFACE;
        *out=static_cast<IDropSource*>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs)); }
    ULONG STDMETHODCALLTYPE Release() override { LONG n=InterlockedDecrement(&refs); if (!n) { this->~FileSource(); ::Release(this); } return static_cast<ULONG>(n); }
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape,DWORD keys) override { return escape ? DRAGDROP_S_CANCEL : !(keys&MK_LBUTTON) ? DRAGDROP_S_DROP : S_OK; }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }
};
static struct ShellState {
    HMODULE ole,shell; HWND owner,targets[5]; unsigned count; bool initialized,dragging;
    DropDestination resolve;
    DropFeedback feedback;
    HRESULT (WINAPI* initialize)(void*);
    void (WINAPI* uninitialize)();
    HRESULT (WINAPI* registerDrop)(HWND,IDropTarget*);
    HRESULT (WINAPI* revoke)(HWND);
    HRESULT (WINAPI* drag)(IDataObject*,IDropSource*,DWORD,DWORD*);
    void (WINAPI* releaseMedium)(STGMEDIUM*);
    BOOL (WINAPI* execute)(SHELLEXECUTEINFOW*);
    HRESULT (WINAPI* openWith)(HWND,const OPENASINFO*);
} shell={};
class FileTarget final:public IDropTarget {
    LONG refs=1; bool acceptable=false;
    wchar_t* Destination(POINTL point,DWORD allowed) {
        return acceptable && (allowed&DROPEFFECT_COPY) ? shell.resolve(POINT{point.x,point.y}) : nullptr;
    }
    DWORD Effect(POINTL point,DWORD allowed) {
        auto path=Destination(point,allowed);
        if (shell.feedback) shell.feedback(path);
        bool valid=path!=nullptr; ::Release(path);
        return valid ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    }
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if (!out) return E_POINTER;
        *out=nullptr;
        if (!GuidEqual(id,unknownId) && !GuidEqual(id,targetId)) return E_NOINTERFACE;
        *out=static_cast<IDropTarget*>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs)); }
    ULONG STDMETHODCALLTYPE Release() override { LONG n=InterlockedDecrement(&refs); if (!n) { this->~FileTarget(); ::Release(this); } return static_cast<ULONG>(n); }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data,DWORD,POINTL point,DWORD* effect) override {
        if (!effect) return E_POINTER;
        auto f=FileFormat(); acceptable=data && SUCCEEDED(data->QueryGetData(&f)); *effect=Effect(point,*effect); return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD,POINTL point,DWORD* effect) override { if (!effect) return E_POINTER;
        *effect=Effect(point,*effect); return S_OK; }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        acceptable=false;
        if (shell.feedback) shell.feedback(nullptr);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data,DWORD,POINTL point,DWORD* effect) override {
        if (!effect) return E_POINTER;
        auto destination=data ? Destination(point,*effect) : nullptr;
        *effect=DROPEFFECT_NONE;
        DragLeave();
        if (!destination) return S_OK;
        auto packet=static_cast<ImportedFiles*>(Allocate(sizeof(ImportedFiles)));
        if (!packet) { ::Release(destination); return E_OUTOFMEMORY; }
        packet->destination=destination; STGMEDIUM medium={}; auto f=FileFormat();
        bool ok=SUCCEEDED(data->GetData(&f,&medium));
        if (ok) ok=medium.tymed==TYMED_HGLOBAL && Unpack(medium.hGlobal,packet->files);
        if (medium.tymed) shell.releaseMedium(&medium);
        if (ok) ok=PostMessageW(shell.owner,WM_IMPORTED_FILES,0,reinterpret_cast<LPARAM>(packet))!=0;
        if (ok) *effect=DROPEFFECT_COPY; else FreeImportedFiles(packet); return S_OK;
    }
};
#define RESOLVE(member,module,name) shell.member=reinterpret_cast<decltype(shell.member)>(reinterpret_cast<void*>(GetProcAddress(shell.module,name)))
bool StartShellIntegration(HWND owner,const HWND* targets,unsigned count,DropDestination resolve,DropFeedback feedback) {
    shell.owner=owner; shell.resolve=resolve; shell.feedback=feedback; shell.ole=SystemModule(L"ole32.dll"); shell.shell=SystemModule(L"shell32.dll");
    if (shell.shell) { RESOLVE(execute,shell,"ShellExecuteExW"); RESOLVE(openWith,shell,"SHOpenWithDialog"); }
    if (!shell.ole) return false;
    RESOLVE(initialize,ole,"OleInitialize"); RESOLVE(uninitialize,ole,"OleUninitialize"); RESOLVE(registerDrop,ole,"RegisterDragDrop");
    RESOLVE(revoke,ole,"RevokeDragDrop"); RESOLVE(drag,ole,"DoDragDrop"); RESOLVE(releaseMedium,ole,"ReleaseStgMedium");
    if (!shell.initialize || !shell.uninitialize || !shell.registerDrop || !shell.revoke || !shell.drag || !shell.releaseMedium) return false;
    shell.initialized=SUCCEEDED(shell.initialize(nullptr)); if (!shell.initialized) return false;
    for (unsigned i=0;i<count && shell.count<5;++i) {
        auto memory=Allocate(sizeof(FileTarget)); if (!memory) continue; auto target=new(memory) FileTarget();
        if (SUCCEEDED(shell.registerDrop(targets[i],target))) shell.targets[shell.count++]=targets[i];
        target->Release();
    }
    return shell.count!=0;
}
void StopShellIntegration() {
    for (unsigned i=0;i<shell.count;++i) shell.revoke(shell.targets[i]);
    if (shell.initialized) shell.uninitialize();
    if (shell.ole) FreeLibrary(shell.ole);
    if (shell.shell) FreeLibrary(shell.shell);
    shell={};
}
bool DragShellFiles(const ShellPaths& f) {
    if (!shell.initialized || shell.dragging) return false;
    auto packed=Pack(f); auto d=Allocate(sizeof(FileData)),s=Allocate(sizeof(FileSource));
    if (!packed || !d || !s) { if (packed) GlobalFree(packed); Release(d); Release(s); return false; }
    auto data=new(d) FileData(packed); auto source=new(s) FileSource(); DWORD effect=0;
    shell.dragging=true; HRESULT result=shell.drag(data,source,DROPEFFECT_COPY,&effect); shell.dragging=false;
    source->Release(); data->Release(); return result==DRAGDROP_S_DROP || result==DRAGDROP_S_CANCEL;
}
bool CopyShellFiles(HWND owner,const ShellPaths& files,bool cut) {
    auto block=Pack(files); if (!block) return false;
    HGLOBAL preferred=GlobalAlloc(GMEM_MOVEABLE,sizeof(DWORD));
    auto value=preferred ? static_cast<DWORD*>(GlobalLock(preferred)) : nullptr;
    if (!value) { if (preferred) GlobalFree(preferred); GlobalFree(block); return false; }
    *value=cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY; GlobalUnlock(preferred);
    UINT format=RegisterClipboardFormatW(L"Preferred DropEffect");
    if (!format) { GlobalFree(preferred); GlobalFree(block); return false; }
    if (!OpenClipboard(owner)) { GlobalFree(preferred); GlobalFree(block); return false; }
    bool ok=EmptyClipboard() && SetClipboardData(CF_HDROP,block)!=nullptr;
    if (!ok) GlobalFree(block);
    if (ok && !SetClipboardData(format,preferred)) { EmptyClipboard(); ok=false; GlobalFree(preferred); }
    else if (!ok) GlobalFree(preferred);
    CloseClipboard(); return ok;
}
bool ReadShellClipboard(HWND owner,ShellPaths& files,bool* cut,DWORD* sequence) {
    if (sequence) *sequence=0;
    if (cut) *cut=false;
    if (!OpenClipboard(owner)) return false;
    HANDLE block=GetClipboardData(CF_HDROP); bool ok=block && Unpack(block,files);
    UINT format=RegisterClipboardFormatW(L"Preferred DropEffect");
    HANDLE preference=format ? GetClipboardData(format) : nullptr;
    if (ok && cut && preference && GlobalSize(preference)>=sizeof(DWORD)) {
        auto effect=static_cast<const DWORD*>(GlobalLock(preference));
        if (effect) { *cut=(*effect&DROPEFFECT_MOVE)!=0; GlobalUnlock(preference); }
    }
    if (ok && sequence) *sequence=GetClipboardSequenceNumber();
    CloseClipboard(); return ok;
}
void ClearShellClipboard(HWND owner,DWORD expectedSequence) {
    if (expectedSequence && GetClipboardSequenceNumber()==expectedSequence && OpenClipboard(owner)) {
        if (GetClipboardSequenceNumber()==expectedSequence) EmptyClipboard();
        CloseClipboard();
    }
}
bool OpenShellFile(HWND owner,const wchar_t* path,bool properties) {
    if (!shell.execute) { SetLastError(ERROR_CALL_NOT_IMPLEMENTED); return false; }
    SHELLEXECUTEINFOW info={}; info.cbSize=sizeof(info); info.hwnd=owner; info.lpFile=path;
    info.lpVerb=properties ? L"properties" : L"open"; info.nShow=SW_SHOWNORMAL;
    info.fMask=SEE_MASK_FLAG_NO_UI|(properties ? SEE_MASK_INVOKEIDLIST : 0); return shell.execute(&info)!=FALSE;
}
HRESULT OpenShellWithFile(HWND owner,const wchar_t* path) {
    if (!path || !*path) return E_INVALIDARG;
    if (!shell.openWith) return HRESULT_FROM_WIN32(ERROR_CALL_NOT_IMPLEMENTED);
    OPENASINFO info={}; info.pcszFile=path; info.oaifInFlags=OAIF_EXEC;
    return shell.openWith(owner,&info);
}
static void WINAPI ReleaseFixtureDrop(STGMEDIUM* medium) { GlobalFree(medium->hGlobal); }
bool TestShellPaths() {
    wchar_t one[]=L"C:\\folder\\\u015f.txt",two[]=L"\\\\server\\share\\file"; wchar_t* paths[]={one,two}; ShellPaths input{2,paths},output{};
    auto packed=Pack(input); bool ok=packed && Unpack(packed,output) && output.count==2 && Equal(output.paths[0],one) && Equal(output.paths[1],two);
    FreeShellPaths(output);
    if (packed) { auto header=static_cast<DROPFILES*>(GlobalLock(packed)); if (header) { header->pFiles=0xffffffff; GlobalUnlock(packed); ok=ok && !Unpack(packed,output); } else ok=false; GlobalFree(packed); }
    HWND receiver=CreateWindowW(L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,nullptr,nullptr);
    auto dragBlock=Pack(input);
    if (!receiver || !dragBlock) {
        if (receiver) DestroyWindow(receiver);
        if (dragBlock) GlobalFree(dragBlock);
        return false;
    }
    auto saved=shell;
    static unsigned resolves=0;
    static bool feedback=false;
    resolves=0; feedback=false;
    shell.owner=receiver;
    shell.resolve=[](POINT point) -> wchar_t* {
        ++resolves;
        return point.x==1 ? Duplicate(L"C:\\Left") : point.x==2 ? Duplicate(L"C:\\Right") : nullptr;
    };
    shell.feedback=[](const wchar_t* path) { feedback=path!=nullptr; };
    shell.releaseMedium=ReleaseFixtureDrop;
    FileTarget target;
    FileData data(dragBlock);
    DWORD effect=DROPEFFECT_COPY;
    target.DragEnter(&data,0,{1,0},&effect);
    ok=ok && effect==DROPEFFECT_COPY && feedback;
    target.DragLeave();
    ok=ok && !feedback;
    effect=DROPEFFECT_COPY; target.DragEnter(&data,0,{1,0},&effect);
    effect=DROPEFFECT_COPY; target.DragOver(0,{0,0},&effect);
    ok=ok && effect==DROPEFFECT_NONE && !feedback;
    unsigned beforeDrop=resolves;
    effect=DROPEFFECT_COPY; target.Drop(&data,0,{2,0},&effect);
    MSG posted={};
    bool received=PeekMessageW(&posted,receiver,WM_IMPORTED_FILES,WM_IMPORTED_FILES,PM_REMOVE)!=FALSE;
    auto packet=received ? reinterpret_cast<ImportedFiles*>(posted.lParam) : nullptr;
    ok=ok && effect==DROPEFFECT_COPY && !feedback && resolves==beforeDrop+1 &&
       packet && Equal(packet->destination,L"C:\\Right") && packet->files.count==2;
    FreeImportedFiles(packet);
    DestroyWindow(receiver);
    shell=saved;
    return ok;
}
