#include "tools.hpp"
#include <aclapi.h>
#pragma comment(lib,"advapi32.lib")

bool QueryFileAccess(const wchar_t* path,DWORD& allowed){
    allowed=0;PSECURITY_DESCRIPTOR descriptor=nullptr;
    DWORD error=GetNamedSecurityInfoW(path,SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,nullptr,nullptr,nullptr,nullptr,&descriptor);
    HANDLE process=nullptr,token=nullptr;BOOL granted=FALSE;DWORD bytes=sizeof(PRIVILEGE_SET);
    auto privileges=static_cast<PRIVILEGE_SET*>(Allocate(bytes));
    GENERIC_MAPPING mapping={FILE_GENERIC_READ,FILE_GENERIC_WRITE,FILE_GENERIC_EXECUTE,FILE_ALL_ACCESS};
    bool ok=error==ERROR_SUCCESS && privileges && OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY|TOKEN_DUPLICATE,&process) && DuplicateToken(process,SecurityImpersonation,&token);
    if(ok){ok=AccessCheck(descriptor,token,MAXIMUM_ALLOWED,&mapping,privileges,&bytes,&allowed,&granted)!=FALSE;
        if(!ok && GetLastError()==ERROR_INSUFFICIENT_BUFFER){Release(privileges);privileges=static_cast<PRIVILEGE_SET*>(Allocate(bytes));ok=privileges && AccessCheck(descriptor,token,MAXIMUM_ALLOWED,&mapping,privileges,&bytes,&allowed,&granted);}
        error=GetLastError();if(ok&&!granted)allowed=0;
    }else if(error==ERROR_SUCCESS)error=GetLastError();
    Release(privileges);if(token)CloseHandle(token);if(process)CloseHandle(process);if(descriptor)LocalFree(descriptor);if(!ok)SetLastError(error);return ok;
}
Job* PrepareFailureRetry(FailedItem* failures,bool verify){
    auto j=NewJob();if(!j)return nullptr;
    bool recovery=false;for(auto item=failures;item;item=item->next)recovery=recovery||item->fromMove;
    j->preflight=true;j->isRetry=true;j->recoveryCopy=recovery;j->verify=verify||recovery;j->askOnConflict=true;
    j->sourceLabel=Duplicate(recovery?L"Verified recovery copy of failed move items; original sources will be retained":L"Queued failed source paths (see Failures)");
    j->destinationLabel=Duplicate(L"Original destination paths; no automatic retargeting");
    bool ok=failures && j->sourceLabel && j->destinationLabel;
    Task** tail=&j->first;
    for(auto item=failures;item && ok;item=item->next){ok=AddTask(j,item->source,item->destination);if(ok){while((*tail)->next)tail=&(*tail)->next;(*tail)->retryItem=item;tail=&(*tail)->next;}}
    if(!ok){FreeJob(j);SetLastError(ERROR_NOT_ENOUGH_MEMORY);return nullptr;}return j;
}

void FreeReviewedRename(ReviewedRename& target){
    DWORD error=GetLastError();
    if(target.parentPin && target.parentPin!=INVALID_HANDLE_VALUE)CloseHandle(target.parentPin);
    Release(target.directory);Release(target.path);target={};target.parentPin=INVALID_HANDLE_VALUE;SetLastError(error);
}
bool PrepareReviewedRename(const wchar_t* path,ReviewedRename& target){
    FreeReviewedRename(target);
    if(!path || !IsSafeName(Leaf(path))){SetLastError(ERROR_INVALID_NAME);return false;}
    auto parent=Duplicate(path);if(parent)*const_cast<wchar_t*>(Leaf(parent))=0;
    target.directory=parent?CanonicalDirectory(parent,&target.parentPin):nullptr;Release(parent);
    target.path=target.directory?Join(target.directory,Leaf(path)):nullptr;
    HANDLE file=target.path?CreateFileW(target.path,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr):INVALID_HANDLE_VALUE;
    bool ok=file!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(file,&target.identity);
    DWORD error=GetLastError();if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
    if(!ok){FreeReviewedRename(target);SetLastError(error?error:ERROR_NOT_ENOUGH_MEMORY);}return ok;
}
bool ApplyReviewedRename(const ReviewedRename& target,const wchar_t* name){
    if(!target.path || !target.directory || !IsSafeName(name)){SetLastError(ERROR_INVALID_NAME);return false;}
    HANDLE file=CreateFileW(target.path,DELETE|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    BY_HANDLE_FILE_INFORMATION current={};bool ok=GetFileInformationByHandle(file,&current)!=FALSE;
    if(ok && (current.dwVolumeSerialNumber!=target.identity.dwVolumeSerialNumber || current.nFileIndexHigh!=target.identity.nFileIndexHigh || current.nFileIndexLow!=target.identity.nFileIndexLow)){ok=false;SetLastError(ERROR_FILE_INVALID);}
    auto destination=ok?Join(target.directory,name):nullptr;
    SIZE_T bytes=destination?Length(destination)*sizeof(wchar_t):0;
    auto info=destination?static_cast<FILE_RENAME_INFO*>(Allocate(sizeof(FILE_RENAME_INFO)+bytes)):nullptr;
    if(ok && (!destination || !info)){ok=false;SetLastError(ERROR_NOT_ENOUGH_MEMORY);}
    if(ok){info->ReplaceIfExists=FALSE;info->RootDirectory=nullptr;info->FileNameLength=static_cast<DWORD>(bytes);memcpy(info->FileName,destination,bytes);ok=SetFileInformationByHandle(file,FileRenameInfo,info,static_cast<DWORD>(sizeof(FILE_RENAME_INFO)+bytes))!=FALSE;}
    DWORD error=GetLastError();Release(info);Release(destination);CloseHandle(file);if(!ok)SetLastError(error);return ok;
}

// Multi-rename: every item first gets a temporary name, then its new one, so swapped names work. Each step is a reviewed
// rename (the same object, never replacing a name). If any step fails, every item gets its earlier name back.
bool RenameMany(const wchar_t* directory,unsigned count,const wchar_t* const* from,const wchar_t* const* to,const ReviewedRename* reviewed) {
    if(!reviewed){SetLastError(ERROR_INVALID_PARAMETER);return false;}
    auto move=[directory,reviewed](unsigned index,const wchar_t* a,const wchar_t* b){
        auto path=Join(directory,a);ReviewedRename target=reviewed[index];target.path=path;
        bool done=path&&ApplyReviewedRename(target,b);DWORD error=GetLastError();Release(path);SetLastError(error);return done;
    };
    auto temp=count ? static_cast<wchar_t**>(Allocate(count*sizeof(wchar_t*))) : nullptr;
    bool ok=temp!=nullptr; DWORD error=ok ? 0 : ERROR_NOT_ENOUGH_MEMORY; unsigned first=0,second=0;
    for (;ok && first<count;++first) {
        wchar_t name[64]; wsprintfW(name,L".waymark-rename-%lu-%u.tmp",GetCurrentProcessId(),first);
        temp[first]=Duplicate(name);
        if (!temp[first] || !move(first,from[first],temp[first])) { error=GetLastError(); Release(temp[first]); ok=false; break; }
    }
    for (;ok && second<count;++second) if (!move(second,temp[second],to[second])) { error=GetLastError(); ok=false; break; }
    bool restored=true;
    if (!ok) { for (unsigned i=second;i-->0;) restored&=move(i,to[i],temp[i]); for (unsigned i=first;i-->0;) restored&=move(i,temp[i],from[i]); }
    if (!restored) error=ERROR_PARTIAL_COPY; // some items keep a .waymark-rename-*.tmp name
    for (unsigned i=0;i<first;++i) Release(temp[i]);
    Release(temp); if (!ok) SetLastError(error ? error : ERROR_GEN_FAILURE); return ok;
}

Job* PrepareFileJob(const ShellPaths& files,const wchar_t* destination,bool moving,bool verify,int policy,const wchar_t* relativeRoot) {
    if (!files.count || files.count>4096 || !files.paths || !destination) { SetLastError(ERROR_INVALID_PARAMETER); return nullptr; }
    auto j=NewJob(); if (!j) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return nullptr; }
    j->preflight=true; j->moving=moving; j->compareCopy=relativeRoot!=nullptr;
    j->replace=policy==1; j->askOnConflict=policy==0;
    j->conflictChoice=policy==3 ? ConflictChoice::KeepBoth : policy==1 ? ConflictChoice::OverwriteAll : ConflictChoice::SkipAll;
    j->verify=moving || verify;
    j->sourceLabel=Duplicate(files.count==1 ? files.paths[0] : L"Selected files and folders");
    j->destinationLabel=Duplicate(destination);
    auto dstRoot=CanonicalDirectory(destination,&j->destinationPin);
    bool valid=dstRoot && j->sourceLabel && j->destinationLabel && !IsShadowPath(dstRoot);
    if (relativeRoot) valid=valid && Within(dstRoot,destination) && Within(destination,dstRoot);
    unsigned prefix=Length(relativeRoot);
    while (prefix && relativeRoot[prefix-1]==L'\\') --prefix;
    for (unsigned i=0;i<files.count && valid;++i) {
        const auto input=files.paths[i]; unsigned length=Length(input);
        // Reject relative paths, volume roots, devices and stream syntax.
        bool absolute=length>=3 && ((input[1]==L':' && (input[2]==L'\\' || input[2]==L'/')) || (input[0]==L'\\' && input[1]==L'\\'));
        auto full=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
        DWORD n=absolute && full ? GetFullPathNameW(input,PATH_LIMIT,full,nullptr) : 0;
        valid=n && n<PATH_LIMIT;
        if (valid) while (n>3 && (full[n-1]==L'\\' || full[n-1]==L'/')) full[--n]=0;
        const wchar_t* name=valid ? Leaf(full) : L"";
        auto leaf=Duplicate(name);
        if (valid) valid=leaf && IsSafeName(leaf) && name>full;
        if (valid) *const_cast<wchar_t*>(name)=0;
        auto root=valid ? CanonicalDirectory(full) : nullptr;
        auto source=root ? Join(root,leaf) : nullptr;
        const wchar_t* relative=leaf;
        if (relativeRoot) {
            valid=valid && Within(input,relativeRoot) && length>prefix+1 && input[prefix]==L'\\' &&
                Within(root,full) && Within(full,root);
            if (valid) relative=input+prefix+1;
        }
        auto target=valid ? Join(dstRoot,relative) : nullptr;
        DWORD attributes=source ? GetFileAttributesW(source) : INVALID_FILE_ATTRIBUTES;
        valid=valid && root && source && target && (!moving || !IsShadowPath(source)) && attributes!=INVALID_FILE_ATTRIBUTES && !Equal(source,target) &&
            (!(attributes&FILE_ATTRIBUTE_DIRECTORY) || !Within(dstRoot,source));
        for (auto task=j->first;task && valid;task=task->next)
            if (Within(source,task->source) || Within(task->source,source) || Equal(target,task->destination)) valid=false;
        if (valid) valid=AddTask(j,source,target);
        Release(full); Release(leaf); Release(root); Release(source); Release(target);
    }
    Release(dstRoot);
    if (!valid) { FreeJob(j); SetLastError(ERROR_INVALID_PARAMETER); return nullptr; }
    return j;
}
