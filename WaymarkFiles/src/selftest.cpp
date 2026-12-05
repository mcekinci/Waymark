#include "waymark.hpp"
#include "system_overview.hpp"
#include "tools.hpp"
#include "shell_integration.hpp"

static HANDLE report=INVALID_HANDLE_VALUE;
static unsigned passed=0,failed=0,skipped=0;
static void Report(const char* text) {
    DWORD length=0; while (text[length]) ++length;
    DWORD wrote=0; if (report!=INVALID_HANDLE_VALUE) WriteFile(report,text,length,&wrote,nullptr);
}
void ReportSelfTestDetail(const wchar_t* text){char bytes[4096];int count=WideCharToMultiByte(CP_UTF8,0,text,-1,bytes,4096,nullptr,nullptr);if(count)Report(bytes);}
static void Check(bool value,const char* name) {
    Report(value ? "PASS  " : "FAIL  "); Report(name); Report("\r\n");
    if (value) ++passed; else ++failed;
}
static void Skip(const char* name) { ++skipped; Report("SKIP  "); Report(name); Report("\r\n"); }
static bool Fixture(const wchar_t* path,BYTE seed,unsigned length=200003) {
    HANDLE h=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (h==INVALID_HANDLE_VALUE) return false;
    BYTE block[1024]; for (unsigned i=0;i<1024;++i) block[i]=static_cast<BYTE>((i*17+seed)%256);
    unsigned left=length; bool good=true;
    while (left) { DWORD count=left>1024 ? 1024 : left,wrote=0; if (!WriteFile(h,block,count,&wrote,nullptr) || wrote!=count) { good=false; break; } left-=count; }
    good=FlushFileBuffers(h)!=FALSE && good; CloseHandle(h); return good;
}
static bool Exists(const wchar_t* path) { return GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES; }
static bool NoPartials(const wchar_t* directory) {
    wchar_t* pattern=Join(directory,L".waymark-*.partial"); if (!pattern) return false;
    WIN32_FIND_DATAW data={}; HANDLE h=FindFirstFileW(pattern,&data); Release(pattern);
    if (h!=INVALID_HANDLE_VALUE) { FindClose(h); return false; }
    return GetLastError()==ERROR_FILE_NOT_FOUND;
}
static bool SameData(const wchar_t* a,const wchar_t* b) { Job* j=NewJob(); if (!j) return false; bool ok=CompareFiles(j,a,b); FreeJob(j); return ok; }
static bool TestReviewedRename(const wchar_t* root){
    auto original=Join(root,L"rename-original.bin"),retained=Join(root,L"rename-retained.bin"),renamed=Join(root,L"rename-result.bin");
    ReviewedRename target={};bool ok=original && retained && renamed && Fixture(original,22,31) && PrepareReviewedRename(original,target);
    if(ok){ok=MoveFileW(original,retained) && Fixture(original,23,32) && !ApplyReviewedRename(target,L"rename-result.bin") && Exists(original) && !Exists(renamed);}
    FreeReviewedRename(target);
    if(ok){ok=PrepareReviewedRename(original,target) && ApplyReviewedRename(target,L"rename-result.bin") && Exists(renamed) && !Exists(original);}
    FreeReviewedRename(target);Release(original);Release(retained);Release(renamed);return ok;
}
static wchar_t* TestFolder(const wchar_t* root,const wchar_t* name) {
    wchar_t* p=Join(root,name); if (p && !CreateDirectoryW(p,nullptr)) { Release(p); return nullptr; } return p;
}
static ULONGLONG SizeOf(const wchar_t* path){WIN32_FILE_ATTRIBUTE_DATA d={};return GetFileAttributesExW(path,GetFileExInfoStandard,&d)?(static_cast<ULONGLONG>(d.nFileSizeHigh)<<32)|d.nFileSizeLow:~0ull;}
static bool TestMultiRename(const wchar_t* root){
    auto dir=TestFolder(root,L"multi-rename");if(!dir)return false;
    auto a=Join(dir,L"a.txt"),b=Join(dir,L"b.txt"),c=Join(dir,L"c.txt");
    bool ok=a && b && c && Fixture(a,1,10) && Fixture(b,2,20);
    const wchar_t* from[]={L"a.txt",L"b.txt"};const wchar_t* swapped[]={L"b.txt",L"a.txt"};const wchar_t* fresh[]={L"c.txt",L"d.txt"};
    ReviewedRename reviewed[2]{};ok=ok&&PrepareReviewedRename(a,reviewed[0])&&PrepareReviewedRename(b,reviewed[1]);
    ok=ok && RenameMany(dir,2,from,swapped,reviewed) && SizeOf(a)==20 && SizeOf(b)==10; // swapped names
    ok=ok && RenameMany(dir,2,swapped,from,reviewed) && SizeOf(a)==10 && SizeOf(b)==20; // undo
    HANDLE held=ok?CreateFileW(b,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr):INVALID_HANDLE_VALUE; // no delete sharing: b cannot be renamed
    ok=ok && held!=INVALID_HANDLE_VALUE && !RenameMany(dir,2,from,fresh,reviewed) && SizeOf(a)==10 && !Exists(c);
    if(held!=INVALID_HANDLE_VALUE)CloseHandle(held);
    auto leftovers=Join(dir,L".waymark-rename-*");WIN32_FIND_DATAW data={};HANDLE find=leftovers?FindFirstFileW(leftovers,&data):INVALID_HANDLE_VALUE;
    ok=ok && leftovers && find==INVALID_HANDLE_VALUE;if(find!=INVALID_HANDLE_VALUE)FindClose(find);
    for(auto& item:reviewed)FreeReviewedRename(item);
    Release(leftovers);Release(a);Release(b);Release(c);Release(dir);return ok;
}
static bool TestParentPin(const wchar_t* root){
    auto parent=TestFolder(root,L"directory-pin"),moved=Join(root,L"directory-pin-relocated");HANDLE pin=INVALID_HANDLE_VALUE;
    auto canonical=parent?CanonicalDirectory(parent,&pin):nullptr;
    bool ok=canonical&&moved&&pin!=INVALID_HANDLE_VALUE&&!MoveFileW(parent,moved);
    if(pin!=INVALID_HANDLE_VALUE)CloseHandle(pin);
    ok=ok&&MoveFileW(parent,moved)&&Exists(moved)&&!Exists(parent);Release(canonical);Release(parent);Release(moved);return ok;
}
static bool TestLongKeepBoth(const wchar_t* root){
    wchar_t leaf[256];for(unsigned i=0;i<251;++i)leaf[i]=L'a';CopyText(leaf+251,5,L".bin");
    auto source=Join(root,L"long-name-source"),target=Join(root,L"long-name-target");
    bool ok=source&&target&&CreateDirectoryW(source,nullptr)&&CreateDirectoryW(target,nullptr);
    auto a=source?Join(source,leaf):nullptr,b=target?Join(target,leaf):nullptr;auto job=NewJob();
    ok=ok&&a&&b&&Fixture(a,27,51)&&Fixture(b,33,71)&&job;
    if(ok){job->conflictChoice=ConflictChoice::KeepBoth;ok=CopyNode(job,a,b)&&job->copied==1&&!job->errors&&Exists(a)&&Exists(b);}
    FreeJob(job);Release(a);Release(b);Release(source);Release(target);return ok;
}
static FILETIME YearTime(WORD year){SYSTEMTIME st={year,1,0,1,12,0,0,0};FILETIME ft={};SystemTimeToFileTime(&st,&ft);return ft;}
static void Stamp(const wchar_t* path,WORD year){FILETIME ft=YearTime(year);HANDLE h=CreateFileW(path,FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);if(h!=INVALID_HANDLE_VALUE){SetFileTime(h,&ft,&ft,&ft);CloseHandle(h);}}
static bool WrittenIn(const wchar_t* path,WORD year){WIN32_FILE_ATTRIBUTE_DATA d={};FILETIME ft=YearTime(year);return GetFileAttributesExW(path,GetFileExInfoStandard,&d)&&CompareFileTime(&d.ftLastWriteTime,&ft)==0;}
// Transfer policies: update-if-newer, rename-to-.old, category filter (moves keep unmatched files) and folder timestamps.
static bool TestTransferPolicies(const wchar_t* root){
    auto src=TestFolder(root,L"policy-source"),dst=TestFolder(root,L"policy-target");bool ok=src&&dst;
    auto a=src?Join(src,L"newer.bin"):nullptr,b=dst?Join(dst,L"newer.bin"):nullptr,c=src?Join(src,L"older.bin"):nullptr,d=dst?Join(dst,L"older.bin"):nullptr;
    ok=ok&&a&&b&&c&&d&&Fixture(a,1,100)&&Fixture(b,2,100)&&Fixture(c,3,100)&&Fixture(d,4,100);
    if(ok){Stamp(a,2020);Stamp(b,2010);Stamp(c,2010);Stamp(d,2020);}
    auto j=NewJob();if(j){j->conflictChoice=ConflictChoice::UpdateNewer;ok=ok&&CopyNode(j,a,b)&&CopyNode(j,c,d)&&j->copied==1&&j->skipped==1&&SameData(a,b)&&!SameData(c,d);}else ok=false;FreeJob(j);
    auto e=src?Join(src,L"kept.bin"):nullptr,f=dst?Join(dst,L"kept.bin"):nullptr,g=dst?Join(dst,L"kept.bin.old"):nullptr,ref=root?Join(root,L"kept-reference.bin"):nullptr;
    ok=ok&&e&&f&&g&&ref&&Fixture(e,5,100)&&Fixture(f,6,100)&&Fixture(ref,6,100);
    j=NewJob();if(j){j->conflictChoice=ConflictChoice::RenameOld;ok=ok&&CopyNode(j,e,f)&&SameData(e,f)&&SameData(g,ref);}else ok=false;FreeJob(j);
    auto tree=src?TestFolder(src,L"tree"):nullptr,doc=tree?Join(tree,L"report.PDF"):nullptr,app=tree?Join(tree,L"setup.exe"):nullptr;
    auto treeTarget=dst?Join(dst,L"tree"):nullptr,docTarget=treeTarget?Join(treeTarget,L"report.PDF"):nullptr,appTarget=treeTarget?Join(treeTarget,L"setup.exe"):nullptr;
    ok=ok&&doc&&app&&treeTarget&&Fixture(doc,7,100)&&Fixture(app,8,100);if(ok)Stamp(tree,2005);
    j=NewJob();if(j){j->moving=true;j->filter=L"*.pdf;*.doc?";ok=ok&&CopyNode(j,tree,treeTarget)&&j->filtered==1&&Exists(docTarget)&&!Exists(doc)&&!Exists(appTarget)&&Exists(app)&&Exists(tree)&&WrittenIn(treeTarget,2005);}else ok=false;FreeJob(j);
    wchar_t* all[]={a,b,c,d,e,f,g,ref,doc,app,docTarget,appTarget,treeTarget,tree,src,dst};for(auto p:all)Release(p);return ok;
}
static bool TestMoveRecovery(const wchar_t* root){
    auto a=Join(root,L"retry-move-source.bin"),b=Join(root,L"retry-move-target.bin");auto original=NewJob();
    HANDLE lock=a&&Fixture(a,68,89)?CreateFileW(a,GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr):INVALID_HANDLE_VALUE;
    bool ok=a&&b&&original&&lock!=INVALID_HANDLE_VALUE;
    if(ok){original->moving=true;ok=!CopyNode(original,a,b)&&original->failures&&original->failures->fromMove;}
    if(lock!=INVALID_HANDLE_VALUE)CloseHandle(lock);
    auto retry=ok?PrepareFailureRetry(original->failures,false):nullptr;
    if(retry){retry->preflight=false;retry->askOnConflict=false;RunJob(retry);ok=retry->recoveryCopy&&retry->verify&&!retry->moving&&retry->copied==1&&retry->moved==0&&Exists(a)&&SameData(a,b);}else ok=false;
    FreeJob(retry);FreeJob(original);Release(a);Release(b);return ok;
}
static bool TestRetryQueue(const wchar_t* root) {
    auto directory=TestFolder(root,L"retry-tree"),destination=Join(root,L"retry-tree-copy");
    auto good=directory ? Join(directory,L"good.bin") : nullptr,bad=directory ? Join(directory,L"locked.bin") : nullptr;
    auto goodTarget=destination ? Join(destination,L"good.bin") : nullptr,badTarget=destination ? Join(destination,L"locked.bin") : nullptr;
    bool ok=directory && destination && good && bad && goodTarget && badTarget && Fixture(good,17,41) && Fixture(bad,31,83);
    HANDLE locked=ok ? CreateFileW(bad,GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr) : INVALID_HANDLE_VALUE;
    auto job=NewJob(); ok=ok && locked!=INVALID_HANDLE_VALUE && job;
    if (ok) {
        bool copied=CopyNode(job,directory,destination);
        ok=!copied && job->copied==1 && job->errors==1 && CountFailures(job->failures)==1 &&
            Equal(job->failures->source,bad) && Equal(job->failures->destination,badTarget) && SameData(good,goodTarget);
        CopyNode(job,bad,badTarget);
        ok=ok && job->errors==2 && CountFailures(job->failures)==1;
    }
    if (locked!=INVALID_HANDLE_VALUE) CloseHandle(locked);
    auto retry=NewJob();
    if (ok && retry) {
        retry->isRetry=true;
        ok=AddTask(retry,job->failures->source,job->failures->destination);
        if (ok) {
            auto skipped=PrepareFailureRetry(job->failures,true);
            ok=skipped && Fixture(badTarget,19,53);
            if (ok) {
                skipped->preflight=false; skipped->askOnConflict=false;
                RunJob(skipped);
                ok=skipped->first->attempted && !skipped->first->recovered && skipped->skipped==1 && skipped->copied==0;
            }
            FreeJob(skipped);
            ok=ok && DeleteFileW(badTarget);
        }
        if (ok) { RunJob(retry); ok=retry->first->recovered && retry->copied==1 && retry->completedBytes==83 && !retry->errors && SameData(bad,badTarget) && SameData(good,goodTarget); }
    } else ok=false;
    auto canceled=NewJob();
    if (ok && canceled && AddTask(canceled,bad,badTarget)) {
        InterlockedExchange(&canceled->canceled,1); RunJob(canceled);
        ok=!canceled->first->attempted && !canceled->first->recovered && !canceled->copied;
    } else ok=false;
    FreeJob(canceled); FreeJob(retry); FreeJob(job);
    Release(directory); Release(destination); Release(good); Release(bad); Release(goodTarget); Release(badTarget); return ok;
}
static bool TestFileCommands(const wchar_t* root) {
    auto source=TestFolder(root,L"command-source"),target=TestFolder(root,L"command-target");
    auto file=source ? Join(source,L"dropped.txt") : nullptr,copy=target ? Join(target,L"dropped.txt") : nullptr;
    auto sub=target ? TestFolder(target,L"folder-under-pointer") : nullptr;
    bool ok=source && target && file && copy && sub && Fixture(file,44,137);
    wchar_t* paths[]={file}; ShellPaths files={1,paths};
    auto j=ok ? PrepareFileJob(files,target,false,true,0) : nullptr;
    if (j) { j->preflight=false; RunJob(j); ok=j->copied==1 && !j->errors && Exists(file) && SameData(file,copy); }
    else ok=false;
    FreeJob(j);
    auto bad=source ? PrepareFileJob(files,source,false,true,0) : nullptr;
    ok=ok && !bad; FreeJob(bad);
    // Skip conflicts must never remove a cut source.
    j=ok ? PrepareFileJob(files,target,true,false,2) : nullptr;
    if (j) { j->preflight=false; RunJob(j); ok=j->verify && j->skipped==1 && j->moved==0 && Exists(file); }
    else ok=false;
    FreeJob(j);
    auto both=source ? Join(source,L"both.bin") : nullptr,bothTarget=target ? Join(target,L"both.bin") : nullptr;
    auto numbered=target ? Join(target,L"both (1).bin") : nullptr,expected=root ? Join(root,L"move-expected.bin") : nullptr,oldExpected=root ? Join(root,L"move-old-target.bin") : nullptr;
    bool bothFixtures=both && bothTarget && numbered && expected && oldExpected && Fixture(both,19,411) && Fixture(bothTarget,66,411) && Fixture(expected,19,411) && Fixture(oldExpected,66,411);
    wchar_t* bothPaths[]={both}; ShellPaths bothFiles={1,bothPaths};
    j=bothFixtures ? PrepareFileJob(bothFiles,target,true,false,3) : nullptr;
    if (j) { j->preflight=false; RunJob(j); ok=ok && j->copied==1 && j->moved==1 && !j->errors && !Exists(both) && SameData(numbered,expected) && SameData(bothTarget,oldExpected); }
    else ok=false;
    FreeJob(j); Release(both); Release(bothTarget); Release(numbered); Release(expected); Release(oldExpected);
    // A second handle that allows reading but denies DELETE must leave the
    // source in place even after the destination is verified and committed.
    auto locked=source ? Join(source,L"locked-source.bin") : nullptr,lockedTarget=target ? Join(target,L"locked-source.bin") : nullptr;
    HANDLE lock=locked && Fixture(locked,81,291) ? CreateFileW(locked,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr) : INVALID_HANDLE_VALUE;
    j=NewJob(); if (j) j->moving=true;
    bool moved=j && lock!=INVALID_HANDLE_VALUE && CopyNode(j,locked,lockedTarget);
    ok=ok && !moved && j && j->copied==1 && !j->moved && j->errors && Exists(locked) && SameData(locked,lockedTarget);
    if (lock!=INVALID_HANDLE_VALUE) CloseHandle(lock);
    FreeJob(j);
    // Repeat as an ordinary copy after releasing the lock, then perform a real move.
    j=ok ? PrepareFileJob(files,target,true,false,1) : nullptr;
    if (j) { j->preflight=false; RunJob(j); ok=j->copied==1 && j->moved==1 && !j->errors && !Exists(file) && Exists(copy); }
    else ok=false;
    FreeJob(j);
    auto tree=source ? TestFolder(source,L"move-tree") : nullptr,treeTarget=target ? Join(target,L"move-tree") : nullptr;
    auto child=tree ? Join(tree,L"child.bin") : nullptr;
    j=NewJob(); if (j) j->moving=true;
    ok=ok && tree && treeTarget && child && Fixture(child,77,333) && j && CopyNode(j,tree,treeTarget) && !Exists(tree) && j->moved==1;
    // Same-volume moves rename instead of copying bytes.
    auto movedChild=treeTarget ? Join(treeTarget,L"child.bin") : nullptr;HANDLE renamed=movedChild ? CreateFileW(movedChild,FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr) : INVALID_HANDLE_VALUE;
    ok=ok && renamed!=INVALID_HANDLE_VALUE && j->completedBytes==333 && j->currentSize==0; /* currentSize stays 0: no byte copy ran. */if (renamed!=INVALID_HANDLE_VALUE) CloseHandle(renamed);Release(movedChild);
    FreeJob(j);
    auto cancel=source ? Join(source,L"cancel-move.bin") : nullptr,cancelTarget=target ? Join(target,L"cancel-move.bin") : nullptr;
    j=NewJob(); if (j) { j->moving=true; j->testCancelOnProgress=true; }
    bool cancelFixture=cancel && Fixture(cancel,16,BUFFER_SIZE*8);
    moved=j && cancelFixture && CopyNode(j,cancel,cancelTarget);
    ok=ok && !moved && Exists(cancel) && !Exists(cancelTarget) && j && !j->moved;
    FreeJob(j);
    Release(cancel); Release(cancelTarget); Release(source); Release(target); Release(file); Release(copy); Release(sub); Release(locked); Release(lockedTarget); Release(tree); Release(treeTarget); Release(child);
    return ok;
}
static unsigned conflictPrompts=0;
static unsigned reviewPrompts=0;
static bool approveReview=false;
static ConflictChoice testChoice=ConflictChoice::SkipAll;
static LRESULT CALLBACK TestResponder(HWND h,UINT message,WPARAM w,LPARAM l) {
    if (message==WM_JOB_CONFLICT) {
        auto request=reinterpret_cast<ConflictRequest*>(l); ++conflictPrompts;
        request->choice=testChoice; SetEvent(request->answered); return 0;
    }
    if (message==WM_JOB_UPDATE) { Release(reinterpret_cast<JobUpdate*>(l)); return 0; }
    if (message==WM_JOB_REVIEW) {
        auto job=reinterpret_cast<Job*>(l); ++reviewPrompts;
        job->reviewAccepted=approveReview; SetEvent(job->reviewEvent); return 0;
    }
    return DefWindowProcW(h,message,w,l);
}
static bool PumpJob(Job* job) {
    DWORD started=GetTickCount(); bool timedOut=false;
    for (;;) {
        MSG message={};
        while (PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
        if (WaitForSingleObject(job->thread,5)==WAIT_OBJECT_0) {
            while (PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
            return !timedOut;
        }
        if (GetTickCount()-started>15000) { timedOut=true; InterlockedExchange(&job->canceled,1); SetEvent(job->pauseEvent); }
    }
}
int RunSelfTests() {
    auto executable=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
    auto temporary=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
    if (!executable || !temporary) return 3;
    DWORD n=GetModuleFileNameW(nullptr,executable,PATH_LIMIT); if (!n || n>=PATH_LIMIT) return 3;
    wchar_t* end=const_cast<wchar_t*>(Leaf(executable)); *end=0;
    wchar_t* reportPath=Join(executable,L"Waymark-self-test.txt"); Release(executable);
    if (!reportPath) return 3;
    report=CreateFileW(reportPath,GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr); Release(reportPath);
    if (report==INVALID_HANDLE_VALUE) return 3;
    Report("Waymark " WAYMARK_VERSION_ASCII " native self-test\r\nNo existing user files are used. Fixtures are left in a unique temporary folder.\r\n\r\n");
    n=GetTempPathW(PATH_LIMIT,temporary); if (!n || n>=PATH_LIMIT) return 3;
    wchar_t suffix[100]; wsprintfW(suffix,L"Waymark-tests-%lu-%lu",GetCurrentProcessId(),GetTickCount());
    wchar_t* rawRoot=TestFolder(temporary,suffix); Release(temporary);
    wchar_t* root=rawRoot ? CanonicalDirectory(rawRoot) : nullptr; Release(rawRoot);
    if (!root) { Report("FAIL  Cannot create isolated fixtures\r\n"); CloseHandle(report); return 3; }

    Check(TestNativeIcons(),"folder and file icons render at 16/18/24/27/32/36 pixels and survive shared-control destruction");
    Check(TestNativeFolderTree(root),"folder tree lazily expands Unicode fixtures, avoids duplicate loading, and releases deleted node payloads");
    Check(TestToolLayouts(),"compact Search, Profile Backup and History: control bounds at 800/920 widths and 96/144/192 DPI");
#ifdef WAYMARK_SYSTEM_OVERVIEW
    Check(TestProductionReport(),"Production Report: header on top, padded labels, 80-column wrapping, SMBIOS/EDID parsing and a live sheet from this PC");
    Check(TestNativeSystemOverview(),"System Overview: grouped read-only inventory, background refresh, modeless routing, single instance and resize");
    Check(TestWebcamDetection(),"Webcams: exclude scanners, keep legacy video cameras, and report Installed No when absent");
#endif
    Check(TestFileMenus(),"file menus label Paste and Delete to match their shared commands");
    Check(TestSavedWorkspaceLayout(root),"restored single pane toggles back to the saved side-by-side layout");
    Check(TestNativeFolderTabs(root),"folder tabs: independent A/B history, ordering, all-items reset, close fallback, final tab and open-drive-in-tab");
    Check(TestNativeStorageEvents(),"synthetic volume removal plus This PC: clears stale rows, lists drives, rejects drive-root file commands, and retains history");
    Check(TestNativeTransferReview(),"review dropdown applies all conflict policies; copy verification is optional, move verification mandatory, and canceled reviews cannot accept");
    Check(TestTransferCompletionPolicies(root),"unlogged and failed log opens preserve the saved log, and filtered moves retain the cut clipboard");
    Check(TestCompletionOwnership(),"completion warnings observe detached job ownership before pumping UI messages");
    Check(TestTransferQueue(),"a transfer added while one runs is queued and starts when that one finishes");
    Check(TestCommandAndDriveSorting(),"Home Transfers dispatches running/completed/canceled jobs; drive sorting uses capacity, usage and free space");
    Check(TestLongKeepBoth(root),"Keep both accepts a legal 255-character filename and preserves both original files");
    Check(TestMoveRecovery(root),"failed moves retry as verified recovery copies and retain their original source");
    Check(TestTransferPolicies(root),"Transfer policies: update-if-newer, rename-to-.old, category-filtered move keeps unmatched files, folder timestamps preserved");
    DWORD access=0;Check(QueryFileAccess(root,access) && (access&FILE_GENERIC_READ)==FILE_GENERIC_READ,"permissions inspection evaluates owner/group/DACL successfully on a disposable directory");
    Check(TestReviewedRename(root),"reviewed rename rejects replaced objects and commits the unchanged selected object by handle");
    Check(TestMultiRename(root),"multi-rename swaps two names, undoes them, and puts every name back when one item cannot be renamed");
    Check(TestParentPin(root),"retained directory data-access handles prevent parent replacement until release");
    Check(TestRetryQueue(root),"partial directory failures queue only the failed leaf, deduplicate it, retry it alone and retain unattempted canceled work");
    Check(TestShellPaths(),"Shell file lists, drag feedback and one-time drop destination capture");
    Check(TestCompareCopy(root),"Compare queues only the reported rows in each direction and copies nested files to their relative destinations");
    Check(TestToolOperations(root),"recursive wildcard search, permanent deletion, cancellation and locked-object protection in isolated fixtures");
    Check(TestFileCommands(root),"shared button/drop/paste job builder, move-skip/source-lock protection, verified file/tree moves and move cancellation");
    Check(TestFolderSizes(root),"recursive logical folder size totals and bounded partial results");
    Check(Within(L"C:\\Data",L"c:\\data"),"case-insensitive same-directory detection");
    Check(Within(L"C:\\Data\\child",L"C:\\Data"),"descendant directory detected");
    Check(!Within(L"C:\\Database",L"C:\\Data"),"similar sibling name is not a descendant");
    Check(Within(L"C:\\Data\\child\\",L"C:\\Data\\"),"trailing separators handled");
    Check(Within(L"C:\\DATA\\child",L"C:\\data"),"case-insensitive descendant detection");
    Check(!Within(L"D:\\Data",L"C:\\Data"),"different drive is not a descendant");
    Check(IsSafeName(L"Fixture - backup 2026"),"ordinary folder name accepted");
    Check(IsSafeName(L"m\u00fc\u015fteri.txt"),"Unicode filename accepted");
    Check(!IsSafeName(L"..\\escape"),"path traversal in names rejected");
    Check(!IsSafeName(L"CON.txt") && !IsSafeName(L"LPT1"),"reserved device names rejected");
    Check(!IsSafeName(L"trailing. ") && !IsSafeName(L"bad:name"),"ambiguous or stream-like rename rejected");

    wchar_t* source=Join(root,L"source.bin"),*target=Join(root,L"target.bin"),*other=Join(root,L"other.bin");
    Check(source && target && other && Fixture(source,11),"binary fixture created");
    Job* j=NewJob(); bool ok=j && CopyNode(j,source,target);
    Check(ok && j->copied==1 && j->errors==0 && SameData(source,target),"verified binary copy preserves every byte"); FreeJob(j);
    HANDLE sh=CreateFileW(source,FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr),th=CreateFileW(target,FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    FILETIME sc={},sw={},tc={},tw={}; bool times=sh!=INVALID_HANDLE_VALUE && th!=INVALID_HANDLE_VALUE && GetFileTime(sh,&sc,nullptr,&sw) && GetFileTime(th,&tc,nullptr,&tw);
    Check(times && CompareFileTime(&sw,&tw)==0 && CompareFileTime(&sc,&tc)==0,"file creation and modification timestamps preserved");
    if (sh!=INVALID_HANDLE_VALUE) CloseHandle(sh);
    if (th!=INVALID_HANDLE_VALUE) CloseHandle(th);

    Check(Fixture(other,93),"different-content fixture created");
    j=NewJob(); ok=j && CopyNode(j,other,target);
    Check(ok && j->skipped==1 && j->copied==0 && SameData(source,target),"default conflict policy leaves existing target untouched"); FreeJob(j);
    j=NewJob(); if (j) j->replace=true; ok=j && CopyNode(j,other,target);
    Check(ok && j->copied==1 && SameData(other,target),"explicit replacement commits verified content"); FreeJob(j);
    Check(!SameData(source,target),"byte verifier detects different content");
    wchar_t* alongside=Join(root,L"target (1).bin");
    j=NewJob(); if (j) j->conflictChoice=ConflictChoice::KeepBoth;
    ok=j && CopyNode(j,source,target);
    Check(ok && j->copied==1 && alongside && SameData(source,alongside) && SameData(other,target),"keep-both policy creates a numbered copy and preserves the existing target"); FreeJob(j);

    wchar_t* unicode=Join(root,L"m\u00fc\u015fteri-\u8cc7\u6599.txt"),*unicodeTarget=Join(root,L"kopya-\u00e9.txt");
    j=NewJob(); ok=unicode && unicodeTarget && Fixture(unicode,23,177) && j && CopyNode(j,unicode,unicodeTarget);
    Check(ok && SameData(unicode,unicodeTarget),"Unicode source and target filenames copy correctly"); FreeJob(j);

    WNDCLASSW responderClass={}; responderClass.hInstance=GetModuleHandleW(nullptr); responderClass.lpfnWndProc=TestResponder; responderClass.lpszClassName=L"WaymarkSelfTestResponder";
    RegisterClassW(&responderClass);
    HWND responder=CreateWindowExW(0,responderClass.lpszClassName,L"",0,0,0,0,0,nullptr,nullptr,responderClass.hInstance,nullptr);
    conflictPrompts=0; testChoice=ConflictChoice::SkipAll; j=NewJob();
    if (j && responder && AddTask(j,source,target) && AddTask(j,source,unicodeTarget)) {
        j->window=responder; j->askOnConflict=true; j->thread=CreateThread(nullptr,0,RunJob,j,0,nullptr);
    }
    ok=j && j->thread && PumpJob(j);
    Check(ok && conflictPrompts==1 && j->skipped==2 && j->copied==0 && SameData(other,target) && SameData(unicode,unicodeTarget),"one conflict answer applies to two conflicts in the same job"); FreeJob(j);
    conflictPrompts=0; testChoice=ConflictChoice::Cancel; j=NewJob();
    if (j && responder && AddTask(j,source,target)) {
        j->window=responder; j->askOnConflict=true; j->thread=CreateThread(nullptr,0,RunJob,j,0,nullptr);
    }
    ok=j && j->thread && PumpJob(j);
    Check(ok && conflictPrompts==1 && j->canceled && j->copied==0 && SameData(other,target),"canceling the first conflict stops the job without replacing the target"); FreeJob(j);

    wchar_t* directory=TestFolder(root,L"tree"),*treeTarget=Join(root,L"tree-copy");
    wchar_t* nested=directory ? TestFolder(directory,L"nested") : nullptr,*empty=directory ? TestFolder(directory,L"empty") : nullptr;
    wchar_t* nestedFile=nested ? Join(nested,L"payload.bin") : nullptr;
    j=NewJob(); ok=j && directory && treeTarget && nested && empty && nestedFile && Fixture(nestedFile,22,3111) && CopyNode(j,directory,treeTarget);
    wchar_t* copiedNested=treeTarget ? Join(treeTarget,L"nested\\payload.bin") : nullptr,*copiedEmpty=treeTarget ? Join(treeTarget,L"empty") : nullptr;
    Check(ok && j->copied==1 && j->directories==3 && copiedNested && SameData(nestedFile,copiedNested) && copiedEmpty && Exists(copiedEmpty),"nested and empty folders copied"); FreeJob(j);
    wchar_t* scanTarget=Join(root,L"preflight-only");
    j=NewJob(); ok=j && scanTarget && AddTask(j,directory,scanTarget) && ScanJob(j);
    Check(ok && j->plannedFiles==1 && j->plannedDirectories==3 && j->plannedBytes==3111 && j->collisions==0 && j->scanErrors==0 && !Exists(scanTarget),"preflight counts nested data and empty folders without creating a destination"); FreeJob(j);
    j=NewJob(); ok=j && AddTask(j,directory,treeTarget) && ScanJob(j);
    Check(ok && j->collisions==1 && j->plannedFiles==1 && j->plannedBytes==3111 && SameData(nestedFile,copiedNested),"preflight reports existing-file collisions without changing them"); FreeJob(j);
    reviewPrompts=0; approveReview=false; j=NewJob();
    if (j && responder && AddTask(j,directory,scanTarget)) {
        j->preflight=true; j->window=responder; j->thread=CreateThread(nullptr,0,RunJob,j,0,nullptr);
    }
    ok=j && j->thread && PumpJob(j);
    Check(ok && reviewPrompts==1 && j->canceled && j->copied==0 && !Exists(scanTarget),"declining preflight review creates no destination and copies nothing"); FreeJob(j);
    reviewPrompts=0; approveReview=true; j=NewJob();
    if (j && responder && AddTask(j,directory,scanTarget)) {
        j->preflight=true; j->window=responder; j->thread=CreateThread(nullptr,0,RunJob,j,0,nullptr);
    }
    ok=j && j->thread && PumpJob(j);
    Check(ok && reviewPrompts==1 && !j->canceled && j->copied==1 && Exists(scanTarget),"approving preflight review allows the verified transfer"); FreeJob(j);
    if (responder) DestroyWindow(responder);
    Release(scanTarget);
    wchar_t* selfChild=directory ? Join(directory,L"must-not-exist") : nullptr;
    j=NewJob(); ok=j && selfChild && CopyNode(j,directory,selfChild);
    Check(!ok && j && j->errors==1 && !Exists(selfChild),"copying a directory into itself rejected before creation"); FreeJob(j);
    j=NewJob(); ok=j && CopyNode(j,source,source);
    Check(!ok && j && j->errors==1 && Exists(source),"copying a file onto itself rejected"); FreeJob(j);

    wchar_t* hardlink=Join(root,L"hardlink.bin");
    if (hardlink && CreateHardLinkW(hardlink,source,nullptr)) {
        j=NewJob(); if (j) j->replace=true; ok=j && CopyNode(j,source,hardlink);
        Check(!ok && j && j->errors==1 && SameData(source,hardlink),"hard-link alias cannot overwrite the source"); FreeJob(j);
    } else Skip("hard-link fixture unavailable on this filesystem");

    wchar_t* canceled=Join(root,L"canceled.bin");
    j=NewJob(); if (j) InterlockedExchange(&j->canceled,1); ok=j && CopyNode(j,source,canceled);
    Check(!ok && !Exists(canceled),"canceled job creates no target"); FreeJob(j);
    wchar_t* large=Join(root,L"large.bin"); Check(large && Fixture(large,44,8*1024*1024),"large transfer fixture created");
    j=NewJob(); if (j) j->testCancelOnProgress=true; ok=j && CopyNode(j,large,canceled);
    Check(!ok && j && j->canceled && !Exists(canceled) && NoPartials(root),"mid-copy cancellation removes only its temporary file"); FreeJob(j);

    wchar_t* paused=Join(root,L"paused.bin"); j=NewJob();
    if (j && paused && AddTask(j,source,paused)) { ResetEvent(j->pauseEvent); j->thread=CreateThread(nullptr,0,RunJob,j,0,nullptr); }
    bool held=j && j->thread && WaitForSingleObject(j->thread,80)==WAIT_TIMEOUT && !Exists(paused);
    Check(held,"paused job waits without writing a target");
    if (j) SetEvent(j->pauseEvent);
    ok=j && j->thread && WaitForSingleObject(j->thread,15000)==WAIT_OBJECT_0;
    Check(ok && j->copied==1 && SameData(source,paused),"resuming a paused job completes copying");
    if (!ok && j) { InterlockedExchange(&j->canceled,1); SetEvent(j->pauseEvent); if (j->thread) WaitForSingleObject(j->thread,INFINITE); }
    FreeJob(j);

    HANDLE exclusive=CreateFileW(source,GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    j=NewJob(); if (j) j->replace=true; ok=j && CopyNode(j,source,target);
    Check(exclusive!=INVALID_HANDLE_VALUE && !ok && j && j->errors==1 && SameData(other,target),"locked source fails without replacing an existing destination");
    bool queued=j && j->failures && Equal(j->failures->source,source) && Equal(j->failures->destination,target) && CountFailures(j->failures)==1;
    Check(queued,"failed copy records exactly its source, destination and error for manual retry");
    if (exclusive!=INVALID_HANDLE_VALUE) CloseHandle(exclusive);
    Job* retry=NewJob();
    if (retry && queued) {
        retry->isRetry=true; retry->replace=true;
        if (AddTask(retry,j->failures->source,j->failures->destination)) RunJob(retry);
    }
    Check(retry && retry->first && retry->first->attempted && retry->first->recovered && retry->copied==1 && retry->errors==0 &&
        retry->completedBytes==200003 && SameData(source,target),"retry after unlock revalidates the original destination and copies successfully");
    FreeJob(retry);
    FreeJob(j);

    wchar_t* missing=Join(root,L"missing\\cannot-copy.bin");
    j=NewJob(); ok=j && CopyNode(j,source,missing);
    Check(!ok && j && j->errors==1 && !Exists(missing) && NoPartials(root),"destination errors are counted without leaving a partial file"); FreeJob(j);

    wchar_t* readonly=Join(root,L"readonly.bin");
    bool readonlyMade=readonly && Fixture(readonly,88,17) && SetFileAttributesW(readonly,FILE_ATTRIBUTE_READONLY);
    j=NewJob(); if (j) j->replace=true; ok=j && readonlyMade && CopyNode(j,source,readonly);
    Check(readonlyMade && !ok && j && j->errors==1 && Exists(readonly) && NoPartials(root),"read-only conflict keeps the old target and cleans up the temporary copy"); FreeJob(j);
    if (readonly) SetFileAttributesW(readonly,FILE_ATTRIBUTE_NORMAL);

    wchar_t* streamSrc=Join(root,L"streams.bin"),*streamDst=Join(root,L"streams-copy.bin");
    wchar_t* namedSrc=streamSrc ? Join(root,L"streams.bin:notes") : nullptr,*namedDst=streamDst ? Join(root,L"streams-copy.bin:notes") : nullptr;
    const bool namedStreams=streamSrc && streamDst && namedSrc && namedDst && Fixture(streamSrc,21,21) && Fixture(namedSrc,54,54);
    if (namedStreams) {
        j=NewJob(); ok=j && CopyNode(j,streamSrc,streamDst);
        Check(ok && j->copied==1 && SameData(namedSrc,namedDst),"named data stream copied and verified"); FreeJob(j);
    } else Skip("named streams unavailable on this filesystem");

    auto marked=Join(root,L"marked.bin"),mark=Join(root,L"marked.bin:Zone.Identifier");
    auto copiedMark=Join(root,L"marked-copy.bin:Zone.Identifier"),movedMark=Join(root,L"marked-move.bin:Zone.Identifier");
    auto copiedFile=Join(root,L"marked-copy.bin"),movedFile=Join(root,L"marked-move.bin");
    if(namedStreams) {
        const char zone[]="[ZoneTransfer]\r\nZoneId=3\r\nHostUrl=https://example.org/file\r\n";
        HANDLE ads=Fixture(marked,21,21)?CreateFileW(mark,GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr):INVALID_HANDLE_VALUE;
        DWORD written=0;
        ok=ads!=INVALID_HANDLE_VALUE && WriteFile(ads,zone,sizeof(zone)-1,&written,nullptr) && written==sizeof(zone)-1;
        if(ads!=INVALID_HANDLE_VALUE)CloseHandle(ads);
        j=NewJob(); if(j)j->verify=true;
        Check(ok && j && CopyNode(j,marked,copiedFile) && SameData(mark,copiedMark),"WayFile copy preserves Zone.Identifier bytes");
        FreeJob(j);
        j=NewJob(); if(j)j->moving=j->verify=true;
        Check(ok && j && CopyNode(j,marked,movedFile) && !Exists(marked) && SameData(copiedMark,movedMark),"WayFile move preserves Zone.Identifier bytes");
        FreeJob(j);
    } else Skip("Zone.Identifier transfer fixture requires a filesystem with named streams");
    Release(marked); Release(mark); Release(copiedFile); Release(copiedMark); Release(movedFile); Release(movedMark);

    wchar_t* symbolic=Join(root,L"source-link");
    if (symbolic && CreateSymbolicLinkW(symbolic,source,2)) {
        wchar_t* linkDst=Join(root,L"link-copy"); j=NewJob(); ok=j && CopyNode(j,symbolic,linkDst);
        Check(!ok && j && j->skipped==1 && !Exists(linkDst),"source reparse points are skipped without following them"); FreeJob(j); Release(linkDst);
    } else Skip("symbolic-link fixture unavailable in this environment");

    wchar_t segment[101]; for (unsigned i=0;i<100;++i) segment[i]=L'a'; segment[100]=0;
    wchar_t* longA=TestFolder(root,segment),*longB=longA ? TestFolder(longA,segment) : nullptr,*longC=longB ? TestFolder(longB,segment) : nullptr;
    wchar_t* longSource=longC ? Join(longC,L"unicode-\u015f.bin") : nullptr,*longTarget=Join(root,L"longpath-copy.bin");
    j=NewJob(); ok=j && longSource && longTarget && Fixture(longSource,78,1922) && CopyNode(j,longSource,longTarget);
    Check(ok && SameData(longSource,longTarget),"source path longer than 260 characters supported"); FreeJob(j);
    Check(NoPartials(root),"all completed or failed test copies leave no temporary files");

    wchar_t summary[256],a[32],b[32],c[32]; Number(a,32,passed); Number(b,32,failed); Number(c,32,skipped);
    wsprintfW(summary,L"\r\n%s passed, %s failed, %s skipped\r\n",a,b,c);
    char utf8[1024]; WideCharToMultiByte(CP_UTF8,0,summary,-1,utf8,1024,nullptr,nullptr); Report(utf8);
    Report("Fixture directory: ");
    int bytes=WideCharToMultiByte(CP_UTF8,0,root,-1,nullptr,0,nullptr,nullptr);
    auto path8=static_cast<char*>(Allocate(static_cast<SIZE_T>(bytes)));
    if (path8) { WideCharToMultiByte(CP_UTF8,0,root,-1,path8,bytes,nullptr,nullptr); Report(path8); Release(path8); }
    Report("\r\n"); FlushFileBuffers(report); CloseHandle(report); report=INVALID_HANDLE_VALUE;
    wchar_t* pointers[]={root,source,target,other,alongside,unicode,unicodeTarget,directory,treeTarget,nested,empty,nestedFile,copiedNested,copiedEmpty,selfChild,hardlink,canceled,large,paused,missing,readonly,streamSrc,streamDst,namedSrc,namedDst,symbolic,longA,longB,longC,longSource,longTarget};
    for (auto p:pointers) Release(p);
    return failed ? 1 : 0;
}
