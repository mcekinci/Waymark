#include "startup_folder_actions.hpp"
#include "startup_folder_move.hpp"
#include <exception>

namespace startup_folders {
namespace {
using namespace startup_core;
using namespace startup_recovery;

DWORD effectiveToken(DWORD access,storage::Handle& token,bool& impersonating) {
    HANDLE raw=nullptr;
    impersonating=OpenThreadToken(GetCurrentThread(),access,TRUE,&raw)!=FALSE;
    if(!impersonating){
        const auto error=GetLastError();
        if(error!=ERROR_NO_TOKEN)return error;
        if(!OpenProcessToken(GetCurrentProcess(),access&~TOKEN_IMPERSONATE,&raw))return GetLastError();
    }
    token=storage::Handle(raw);
    return ERROR_SUCCESS;
}

DWORD copyTokenLevel(HANDLE token,bool impersonating) {
    if(!impersonating)return ERROR_SUCCESS;
    SECURITY_IMPERSONATION_LEVEL level{};
    DWORD size=0;
    if(!GetTokenInformation(token,TokenImpersonationLevel,&level,sizeof(level),&size))return GetLastError();
    return level<SecurityImpersonation?ERROR_BAD_IMPERSONATION_LEVEL:ERROR_SUCCESS;
}

HANDLE WINAPI openCopyFile(LPCWSTR path,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES attributes,
    DWORD disposition,DWORD flags,HANDLE model) {
    HANDLE file=INVALID_HANDLE_VALUE;
    const auto error=[&]()->DWORD {
        storage::Handle original;
        bool impersonating=false;
        auto result=effectiveToken(TOKEN_QUERY|TOKEN_DUPLICATE|TOKEN_IMPERSONATE,original,impersonating);
        if(result)return result;
        result=copyTokenLevel(original.value,impersonating);
        if(result)return result;
        HANDLE raw=nullptr;
        if(!DuplicateTokenEx(original.value,TOKEN_ADJUST_PRIVILEGES|TOKEN_IMPERSONATE|TOKEN_QUERY,
            nullptr,SecurityImpersonation,TokenImpersonation,&raw))return GetLastError();
        storage::Handle scoped(raw);
        TOKEN_PRIVILEGES privilege{};
        privilege.PrivilegeCount=1;
        privilege.Privileges[0].Attributes=SE_PRIVILEGE_ENABLED;
        if(!LookupPrivilegeValueW(nullptr,L"SeSecurityPrivilege",&privilege.Privileges[0].Luid))
            return GetLastError();
        if(!AdjustTokenPrivileges(scoped.value,FALSE,&privilege,0,nullptr,nullptr))return GetLastError();
        result=GetLastError();
        if(result)return result==ERROR_NOT_ALL_ASSIGNED?ERROR_PRIVILEGE_NOT_HELD:result;
        if(!SetThreadToken(nullptr,scoped.value))return GetLastError();
        file=CreateFileW(path,access,share,attributes,disposition,flags,model);
        result=file==INVALID_HANDLE_VALUE?GetLastError():ERROR_SUCCESS;
        // This worker must never continue if Windows refuses to restore its previous identity.
        if(!SetThreadToken(nullptr,impersonating?original.value:nullptr))std::terminate();
        return result;
    }();
    SetLastError(error);
    return file;
}

std::wstring stashName(const Id& token) {
    std::wstring name=L"folder-";
    for(const auto byte:token) {
        name+=L"0123456789abcdef"[byte>>4];
        name+=L"0123456789abcdef"[byte&15];
    }
    return name+L".saved";
}

bool samePayload(const FolderState& observed,const FolderState& reviewed) {
    if(observed.content!=reviewed.content||observed.restoreMetadata.size()!=reviewed.restoreMetadata.size())
        return false;
    // The v1 observation envelope includes access and change timestamps that a read or rename can change.
    const auto& a=observed.restoreMetadata;
    const auto& b=reviewed.restoreMetadata;
    return a.size()>=58&&a[0]==1&&b[0]==1&&
        std::equal(a.begin(),a.begin()+20,b.begin())&&
        std::equal(a.begin()+28,a.begin()+36,b.begin()+28)&&
        std::equal(a.begin()+44,a.end(),b.begin()+44);
}

struct RestoreMetadata {
    FILE_BASIC_INFO basic{};
    Bytes descriptor;
    SECURITY_DESCRIPTOR_RELATIVE header{};
};

startup_recovery::Result verifyCopyStreams(HANDLE file,const Bytes& reviewed,const Cancel& cancelled) {
    constexpr auto headerSize=offsetof(WIN32_STREAM_ID,cStreamName);
    if(reviewed.size()>maxFileBytes)return {false,ERROR_FILE_TOO_LARGE,"Startup copy exceeds its size bound"};
    LARGE_INTEGER beginning{};
    if(!SetFilePointerEx(file,beginning,nullptr,FILE_BEGIN))
        return {false,GetLastError(),"Cannot seek the Startup backup stream"};
    const auto limit=headerSize+reviewed.size();
    Bytes backup(limit);
    std::array<BYTE,65536> buffer;
    struct BackupContext {
        HANDLE file;
        LPVOID value=nullptr;
        ~BackupContext(){if(value){DWORD ignored=0;BackupRead(file,nullptr,0,&ignored,TRUE,FALSE,&value);}}
    } context{file};
    std::size_t size=0;
    for(;;){
        if(cancelled&&cancelled())return {false,ERROR_CANCELLED,"Startup backup verification cancelled"};
        DWORD count=0;
        if(!BackupRead(file,buffer.data(),static_cast<DWORD>(buffer.size()),&count,FALSE,FALSE,&context.value))
            return {false,GetLastError(),"Cannot enumerate Startup backup streams"};
        if(!count)break;
        if(count>buffer.size()||count>limit-size)
            return {false,ERROR_NOT_SUPPORTED,"Startup file contains additional backup streams"};
        std::copy_n(buffer.data(),count,backup.data()+size);
        size+=count;
    }
    if(!size&&reviewed.empty())return {true,0,nullptr};
    if(size!=limit)return {false,ERROR_REVISION_MISMATCH,"Startup backup stream size differs from review"};
    WIN32_STREAM_ID header{};
    std::memcpy(&header,backup.data(),headerSize);
    if(header.dwStreamId!=BACKUP_DATA||header.dwStreamAttributes!=0||header.dwStreamNameSize||
        header.Size.QuadPart!=static_cast<LONGLONG>(reviewed.size()))
        return {false,ERROR_NOT_SUPPORTED,"Startup backup metadata cannot be recreated"};
    if(!std::equal(reviewed.begin(),reviewed.end(),backup.begin()+headerSize))
        return {false,ERROR_REVISION_MISMATCH,"Startup backup bytes differ from review"};
    return {true,0,nullptr};
}

bool decodeRestoreMetadata(const FolderState& reviewed,RestoreMetadata& result) {
    const auto& bytes=reviewed.restoreMetadata;
    if(bytes.size()<58||reviewed.content.size()>maxFileBytes)return false;
    const auto number=[&](std::size_t at,unsigned size){
        std::uint64_t value=0;
        for(unsigned i=0;i<size;++i)value|=std::uint64_t(bytes[at+i])<<(8*i);
        return value;
    };
    const auto descriptorSize=number(52,4);
    if(number(0,4)!=1||number(8,4)!=1||number(44,8)!=reviewed.content.size()||
        descriptorSize<sizeof(SECURITY_DESCRIPTOR_RELATIVE)||descriptorSize>maxSecurityBytes||
        descriptorSize!=bytes.size()-58||bytes[bytes.size()-2]!=1||bytes.back()!=0)return false;
    constexpr DWORD restorable=FILE_ATTRIBUTE_ARCHIVE|FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_NORMAL|
        FILE_ATTRIBUTE_NOT_CONTENT_INDEXED|FILE_ATTRIBUTE_READONLY|FILE_ATTRIBUTE_SYSTEM;
    result.basic.FileAttributes=static_cast<DWORD>(number(4,4));
    if(!result.basic.FileAttributes||(result.basic.FileAttributes&~restorable))return false;
    result.basic.CreationTime.QuadPart=static_cast<LONGLONG>(number(12,8));
    result.basic.LastAccessTime.QuadPart=static_cast<LONGLONG>(number(20,8));
    result.basic.LastWriteTime.QuadPart=static_cast<LONGLONG>(number(28,8));
    if(result.basic.CreationTime.QuadPart<=0||result.basic.LastAccessTime.QuadPart<0||
        result.basic.LastWriteTime.QuadPart<=0)return false;

    result.descriptor.assign(bytes.begin()+56,bytes.end()-2);
    std::memcpy(&result.header,result.descriptor.data(),sizeof(result.header));
    const auto& header=result.header;
    if(header.Revision!=SECURITY_DESCRIPTOR_REVISION||!(header.Control&SE_SELF_RELATIVE)||
        !(header.Control&SE_DACL_PRESENT)||(header.Control&SE_SACL_PRESENT)||header.Sacl)return false;
    const auto available=[&](DWORD offset,std::size_t size){
        return offset>=sizeof(header)&&offset%4==0&&offset<=result.descriptor.size()&&
            size<=result.descriptor.size()-offset;
    };
    const auto sid=[&](DWORD offset){
        if(!available(offset,8))return false;
        auto* data=result.descriptor.data()+offset;
        return available(offset,8+4*std::size_t(data[1]))&&IsValidSid(data);
    };
    if(!sid(header.Owner)||!sid(header.Group)||!available(header.Dacl,sizeof(ACL)))return false;
    const auto acl=reinterpret_cast<PACL>(result.descriptor.data()+header.Dacl);
    return acl->AclSize>=sizeof(ACL)&&available(header.Dacl,acl->AclSize)&&IsValidAcl(acl);
}

struct Location {
    storage::Handle handle;
    bool absent=false, matches=false;
    DWORD error=0;
};

FileIdentity fileIdentity(const FolderId& id) {
    FileIdentity file;
    file.volume=id.volume;
    std::memcpy(file.id.data(),&id.fileLow,8);
    std::memcpy(file.id.data()+8,&id.fileHigh,8);
    return file;
}

Location observe(const std::wstring& path,const FolderId& id,const FolderState& expected,
    bool move,const Cancel& cancelled,const FileIdentity* copy=nullptr,const WriterLease* protectedStore=nullptr,
    bool fullSecurity=false) {
    Location result;
    const auto access=GENERIC_READ|READ_CONTROL|(move?DELETE:0)|(fullSecurity?ACCESS_SYSTEM_SECURITY:0);
    const auto open=fullSecurity?openCopyFile:CreateFileW;
    result.handle=storage::Handle(open(path.c_str(),access,
        FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));
    if(result.handle.value==INVALID_HANDLE_VALUE) {
        const auto code=GetLastError();
        result.absent=code==ERROR_FILE_NOT_FOUND;
        result.error=result.absent?0:code;
        return result;
    }
    auto read=inspectPinned(result.handle.value,path,id.common?Scope::Common:Scope::User,cancelled);
    if(read.error.code||read.cleanupError) {
        result.error=read.error.code?read.error.code:read.cleanupError;
        return result;
    }
    if(read.entries.size()!=1||!eligibleForMove(read.entries.front()))return result;
    const auto& observed=read.entries.front().snapshot;
    if(!(fileIdentity(std::get<FolderId>(observed.id))==(copy?*copy:fileIdentity(id))))return result;
    const auto& raw=std::get<FolderState>(observed.raw);
    if(protectedStore){
        const auto checked=protectedStore->security.inspect(result.handle.value,protectedStore->policy);
        if(!checked.ok){result.error=checked.code;return result;}
        result.matches=raw.content==expected.content;
    }else result.matches=samePayload(raw,expected);
    if(result.matches&&(fullSecurity||copy||protectedStore)){
        const auto streams=fullSecurity?verifyCopyMetadata(result.handle.value,expected,cancelled):
            verifyCopyStreams(result.handle.value,expected.content,cancelled);
        if(!streams.ok){result.matches=false;result.error=streams.code;}
    }
    return result;
}

Record* find(Ledger& ledger,const Id& token) {
    auto record=std::find_if(ledger.records.begin(),ledger.records.end(),
        [&](const Record& item){return item.id==token;});
    return record==ledger.records.end()?nullptr:&*record;
}

WriteResult persist(WriterLease& writer,Record record) {
    auto next=writer.current.ledger;
    if(auto* existing=find(next,record.id))*existing=std::move(record);
    else next.records.push_back(std::move(record));
    ++next.generation;
    return writer.commit(std::move(next));
}

ChangeResult recordRecheck(WriterLease& writer,Record& record,Stage stage,
    const std::function<bool()>& commit) {
    const bool conflict=stage==Stage::Conflict||stage==Stage::UndoConflict;
    if(!transition(record.stage,stage))
        return {ChangeOutcome::Conflict,ERROR_REVISION_MISMATCH,"Startup locations changed since this recovery record closed"};
    if(stage==record.stage)return {conflict?ChangeOutcome::Conflict:ChangeOutcome::Recorded,
        conflict?DWORD{ERROR_REVISION_MISMATCH}:0,"Startup history already matches the observed locations"};
    if(!commit())return {ChangeOutcome::Cancelled,ERROR_CANCELLED,"Startup folder recheck cancelled"};
    record.stage=stage;
    record.error=conflict?ERROR_REVISION_MISMATCH:0;
    if(stage==Stage::AppliedVerified&&!record.after){
        record.after=record.plan.expected;
        record.after->raw=record.plan.intended;
    }
    const auto written=persist(writer,record);
    if(!written.ok)return {ChangeOutcome::Refused,written.code,written.error};
    return {conflict?ChangeOutcome::Conflict:ChangeOutcome::Recorded,record.error,
        conflict?"Startup files disagree with the recovery record":"Startup locations checked without moving a file"};
}

ChangeResult recheckCopies(WriterLease& writer,Record& record,const FolderId& id,
    const std::wstring& activePath,const std::wstring& savedPath,const std::wstring& stagedPath,
    const Cancel& cancelled,const std::function<bool()>& commit) {
    const auto& expected=std::get<FolderState>(record.plan.expected.raw);
    const auto* restored=record.restoredCopy?&*record.restoredCopy:nullptr;
    const auto* savedId=record.savedCopy?&*record.savedCopy:nullptr;
    const auto active=observe(activePath,id,expected,false,cancelled,restored);
    const auto saved=observe(savedPath,id,expected,false,cancelled,savedId,&writer);
    const auto staged=stagedPath.empty()?Location{storage::Handle{},true,false,0}:observe(stagedPath,id,expected,false,cancelled,restored);
    for(const auto* location:{&active,&saved,&staged}){
        if(location->error==ERROR_CANCELLED)return {ChangeOutcome::Cancelled,ERROR_CANCELLED,"Startup folder recheck cancelled"};
        if(location->error)return {ChangeOutcome::Conflict,location->error,"A Startup copy could not be verified"};
    }
    const auto conflict=undoStage(record.stage)?Stage::UndoConflict:Stage::Conflict;
    auto stage=conflict;
    if(restored){
        if(active.matches&&saved.absent&&staged.absent)stage=Stage::Undone;
        else if(record.stage!=Stage::Undone&&saved.matches&&
            ((active.matches&&staged.absent)||(active.absent&&staged.matches)))
            return {ChangeOutcome::Recorded,0,"Restore is pending. The recovery copy and verified restore file both remain."};
    }else if(staged.absent){
        if(active.absent&&saved.matches&&record.stage!=Stage::NotApplied)stage=Stage::AppliedVerified;
        else if(!record.after&&active.matches){
            if(saved.absent)stage=Stage::NotApplied;
            else if(saved.matches&&record.stage!=Stage::NotApplied)
                return {ChangeOutcome::Recorded,0,"Disable is pending. The original and verified recovery copy both remain."};
        }
    }
    return recordRecheck(writer,record,stage,commit);
}
}

bool eligibleForMove(const Entry& entry) {
    return entry.snapshot.state==State::Known&&entry.identityComplete&&entry.rawComplete&&
        entry.metadata.links==1&&!entry.metadata.ownerGroupDacl.empty()&&
        entry.metadata.streamsComplete&&!entry.metadata.hasNamedStreams;
}

bool copySecurityAvailable() {
    storage::Handle token;
    bool impersonating=false;
    if(effectiveToken(TOKEN_QUERY,token,impersonating)||copyTokenLevel(token.value,impersonating))return false;
    LUID required{};
    if(!LookupPrivilegeValueW(nullptr,L"SeSecurityPrivilege",&required))return false;
    alignas(TOKEN_PRIVILEGES) std::array<BYTE,4096> buffer;
    DWORD size=0;
    if(!GetTokenInformation(token.value,TokenPrivileges,buffer.data(),static_cast<DWORD>(buffer.size()),&size)||
        size<offsetof(TOKEN_PRIVILEGES,Privileges)||size>buffer.size())return false;
    constexpr auto offset=offsetof(TOKEN_PRIVILEGES,Privileges);
    DWORD count=0;
    std::memcpy(&count,buffer.data(),sizeof(count));
    if(count>(size-offset)/sizeof(LUID_AND_ATTRIBUTES))return false;
    for(DWORD i=0;i<count;++i){
        LUID_AND_ATTRIBUTES item{};
        std::memcpy(&item,buffer.data()+offset+i*sizeof(item),sizeof(item));
        if(item.Luid.LowPart==required.LowPart&&item.Luid.HighPart==required.HighPart)
            return !(item.Attributes&SE_PRIVILEGE_REMOVED);
    }
    return false;
}

bool canResolveCopy(const startup_recovery::Record& record) {
    if(!record.savedCopy)return false;
    if(record.restoredCopy)
        return record.stage==Stage::UndoPrepared||record.stage==Stage::UndoUnverified||record.stage==Stage::UndoConflict;
    return !record.after&&(record.stage==Stage::Prepared||record.stage==Stage::ChangedUnverified||record.stage==Stage::Conflict);
}

startup_recovery::Result verifyCopyMetadata(HANDLE file,const FolderState& reviewed,const Cancel& cancelled) {
    RestoreMetadata metadata;
    if(!decodeRestoreMetadata(reviewed,metadata))
        return {false,ERROR_INVALID_DATA,"Startup restore metadata is invalid or unsupported"};
    if(cancelled&&cancelled())return {false,ERROR_CANCELLED,"Startup backup verification cancelled"};
    PSECURITY_DESCRIPTOR descriptor=nullptr;
    const auto error=GetSecurityInfo(file,SE_FILE_OBJECT,BACKUP_SECURITY_INFORMATION,
        nullptr,nullptr,nullptr,nullptr,&descriptor);
    struct OwnedDescriptor {
        PSECURITY_DESCRIPTOR value;
        ~OwnedDescriptor(){if(value)LocalFree(value);}
    } owned{descriptor};
    if(error)return {false,error,"Complete Startup security metadata could not be read"};
    SECURITY_DESCRIPTOR_CONTROL control{};
    DWORD revision=0;
    BOOL present=FALSE,defaulted=FALSE;
    PACL sacl=nullptr;
    if(!descriptor||!IsValidSecurityDescriptor(descriptor)||
        !GetSecurityDescriptorControl(descriptor,&control,&revision)||
        !GetSecurityDescriptorSacl(descriptor,&present,&sacl,&defaulted))
        return {false,ERROR_INVALID_SECURITY_DESCR,"Cannot verify the Startup security descriptor"};
    if(present||sacl||defaulted||(control&(SE_SACL_PROTECTED|SE_SACL_AUTO_INHERITED|SE_SACL_AUTO_INHERIT_REQ)))
        return {false,ERROR_NOT_SUPPORTED,"Startup auditing or security attributes require a lossless restore format"};
    PSID owner=nullptr,group=nullptr;
    PACL dacl=nullptr;
    if(!GetSecurityDescriptorOwner(descriptor,&owner,&defaulted)||!owner||
        !GetSecurityDescriptorGroup(descriptor,&group,&defaulted)||!group||
        !GetSecurityDescriptorDacl(descriptor,&present,&dacl,&defaulted)||!present||!dacl||!IsValidAcl(dacl))
        return {false,ERROR_INVALID_SECURITY_DESCR,"Cannot verify Startup owner, group and permissions"};
    const auto* reviewedDescriptor=metadata.descriptor.data();
    const auto& header=metadata.header;
    const auto* reviewedDacl=reinterpret_cast<const ACL*>(reviewedDescriptor+header.Dacl);
    constexpr auto daclFlags=SE_DACL_PROTECTED|SE_DACL_DEFAULTED|SE_DACL_AUTO_INHERITED|SE_DACL_AUTO_INHERIT_REQ;
    if(!EqualSid(owner,metadata.descriptor.data()+header.Owner)||
        !EqualSid(group,metadata.descriptor.data()+header.Group)||
        (control&daclFlags)!=(header.Control&daclFlags)||dacl->AclSize!=reviewedDacl->AclSize||
        std::memcmp(dacl,reviewedDacl,dacl->AclSize)!=0)
        return {false,ERROR_REVISION_MISMATCH,"Startup owner, group or permissions changed"};
    return verifyCopyStreams(file,reviewed.content,cancelled);
}

startup_recovery::Result prepareRestoreCopy(const std::wstring& path,const FolderState& reviewed,
    storage::Security& security,storage::Handle& output,FileIdentity& identity,const Cancel& cancelled,bool fullSecurity) {
    RestoreMetadata metadata;
    if(!decodeRestoreMetadata(reviewed,metadata))
        return {false,ERROR_INVALID_DATA,"Startup restore metadata is invalid or unsupported"};
    storage::Handle staged;
    FileIdentity original;
    const auto prepared=storage::preparePayload(path,reviewed.content,security,staged,original,
        cancelled,WRITE_DAC|WRITE_OWNER|(fullSecurity?ACCESS_SYSTEM_SECURITY:0),
        fullSecurity?openCopyFile:CreateFileW);
    if(!prepared.ok)return prepared;
    const auto discard=[&](startup_recovery::Result failure){
        if(metadata.basic.FileAttributes&FILE_ATTRIBUTE_READONLY){
            FILE_BASIC_INFO writable{};
            writable.FileAttributes=FILE_ATTRIBUTE_NORMAL;
            if(!SetFileInformationByHandle(staged.value,FileBasicInfo,&writable,sizeof(writable)))
                return startup_recovery::Result{false,GetLastError(),"Cannot clear read-only staging file for cleanup"};
        }
        return storage::discardPayload(staged,failure);
    };
    const auto& header=metadata.header;
    auto* descriptor=metadata.descriptor.data();
    const auto daclMode=(header.Control&SE_DACL_PROTECTED)?
        PROTECTED_DACL_SECURITY_INFORMATION:UNPROTECTED_DACL_SECURITY_INFORMATION;
    const auto changed=SetSecurityInfo(staged.value,SE_FILE_OBJECT,
        OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION|daclMode,
        descriptor+header.Owner,descriptor+header.Group,reinterpret_cast<PACL>(descriptor+header.Dacl),nullptr);
    if(changed)return discard({false,changed,"Cannot restore Startup owner, group and permissions"});
    if(!SetFileInformationByHandle(staged.value,FileBasicInfo,&metadata.basic,sizeof(metadata.basic))||
        !FlushFileBuffers(staged.value))
        return discard({false,GetLastError(),"Cannot flush Startup restore metadata"});
    LARGE_INTEGER beginning{};
    if(!SetFilePointerEx(staged.value,beginning,nullptr,FILE_BEGIN))
        return discard({false,GetLastError(),"Cannot read the staged Startup file back"});
    const auto checked=inspectPinned(staged.value,path,Scope::User,cancelled);
    if(checked.error.code||checked.cleanupError)
        return discard({false,checked.error.code?checked.error.code:checked.cleanupError,"Cannot verify the staged Startup file"});
    if(checked.entries.size()!=1||!eligibleForMove(checked.entries.front()))
        return discard({false,ERROR_INVALID_DATA,"The staged Startup file is ineligible"});
    const auto& snapshot=checked.entries.front().snapshot;
    if(!(fileIdentity(std::get<FolderId>(snapshot.id))==original)||
        !samePayload(std::get<FolderState>(snapshot.raw),reviewed))
        return discard({false,ERROR_REVISION_MISMATCH,"The staged Startup file differs from the reviewed data or metadata"});
    const auto streams=fullSecurity?verifyCopyMetadata(staged.value,reviewed,cancelled):
        verifyCopyStreams(staged.value,reviewed.content,cancelled);
    if(!streams.ok)return discard(streams);
    identity=original;
    output=std::move(staged);
    return {true,0,nullptr};
}

namespace {
ChangeResult crossFailure(const startup_recovery::Result& result,ChangeOutcome outcome=ChangeOutcome::Refused) {
    return {result.code==ERROR_CANCELLED?ChangeOutcome::Cancelled:outcome,result.code,result.error};
}

ChangeResult finishCross(WriterLease& writer,Record& record,Stage stage) {
    record.stage=stage;
    record.error=0;
    if(stage==Stage::AppliedVerified&&!record.after){
        record.after=record.plan.expected;
        record.after->raw=record.plan.intended;
    }
    const auto written=persist(writer,record);
    if(!written.ok)return {ChangeOutcome::Unverified,written.code,written.error};
    const char* detail="Startup entry copied to protected recovery";
    if(stage==Stage::Undone)detail="Startup entry restored";
    if(stage==Stage::NotApplied)detail="Interrupted disable cancelled. The original Startup entry was kept";
    return {ChangeOutcome::Moved,0,detail};
}

ChangeResult cancelCross(WriterLease& writer,Record& record,storage::Handle& copy,Stage prior) {
    const auto removed=storage::discardPayload(copy,{true,0,nullptr});
    if(!removed.ok)return crossFailure(removed,ChangeOutcome::Unverified);
    record.stage=prior;
    record.error=prior==Stage::NotApplied?ERROR_CANCELLED:0;
    const auto written=persist(writer,record);
    if(!written.ok)return {ChangeOutcome::Unverified,written.code,written.error};
    return {ChangeOutcome::Cancelled,ERROR_CANCELLED,"Startup action cancelled before changing the active file"};
}

ChangeResult removeVerifiedCopy(WriterLease& writer,Record& record,const FolderId& id,
    const std::wstring& savedPath,storage::Handle& saved,Stage stage) {
    const auto removed=storage::discardPayload(saved,{true,0,nullptr});
    if(!removed.ok)return crossFailure(removed,ChangeOutcome::Unverified);
    const auto& expected=std::get<FolderState>(record.plan.expected.raw);
    if(!observe(savedPath,id,expected,false,{}).absent)
        return {ChangeOutcome::Unverified,ERROR_REVISION_MISMATCH,"Cannot verify removal of the redundant recovery copy"};
    return finishCross(writer,record,stage);
}

ChangeResult publishRestore(WriterLease& writer,Record& record,const FolderId& id,
    const std::wstring& activePath,const std::wstring& savedPath,HANDLE directory,const std::wstring& leaf,
    storage::Handle& staged,storage::Handle& saved) {
    const auto& copyId=*record.restoredCopy;
    const auto renamed=renameEntry(staged.value,directory,copyId,leaf);
    if(!renamed.ok)return crossFailure(renamed,ChangeOutcome::Unverified);
    const auto closed=staged.close();
    if(!closed.ok)return crossFailure(closed,ChangeOutcome::Unverified);
    const auto& expected=std::get<FolderState>(record.plan.expected.raw);
    const auto active=observe(activePath,id,expected,false,{},&copyId,nullptr,true);
    if(!active.matches)
        return {ChangeOutcome::Unverified,active.error?active.error:DWORD{ERROR_REVISION_MISMATCH},
            "Restored Startup entry could not be verified. The recovery copy was retained"};
    return removeVerifiedCopy(writer,record,id,savedPath,saved,Stage::Undone);
}

ChangeResult changeCopies(WriterLease& writer,Record& record,const FolderId& id,Change change,
    const std::wstring& activePath,const std::wstring& savedPath,const std::wstring& stagedPath,
    HANDLE activeDirectory,const std::wstring& leaf,const Cancel& cancelled,const std::function<bool()>& commit) {
    const auto& expected=std::get<FolderState>(record.plan.expected.raw);
    RestoreMetadata metadata;
    if(!decodeRestoreMetadata(expected,metadata)||(metadata.basic.FileAttributes&FILE_ATTRIBUTE_READONLY))
        return {ChangeOutcome::Refused,ERROR_NOT_SUPPORTED,"Startup metadata cannot be safely copied and removed"};
    const bool disabling=change==Change::Disable;
    const bool resolving=!disabling&&canResolveCopy(record);
    if(!disabling&&!resolving&&(!record.savedCopy||record.restoredCopy))
        return {ChangeOutcome::Conflict,ERROR_REVISION_MISMATCH,"Recheck the exact Startup recovery copy before restoring"};
    const auto* restored=record.restoredCopy?&*record.restoredCopy:nullptr;
    auto active=observe(activePath,id,expected,disabling,cancelled,restored,nullptr,disabling||resolving);
    auto saved=observe(savedPath,id,expected,!disabling,cancelled,
        record.savedCopy?&*record.savedCopy:nullptr,&writer);
    auto staged=observe(stagedPath,id,expected,resolving&&restored,cancelled,restored,nullptr,resolving&&restored);
    if(const auto error=active.error?active.error:saved.error?saved.error:staged.error)
        return crossFailure({false,error,"Cannot verify the Startup files or obtain complete security access"});
    if(resolving){
        const bool keepActive=active.matches&&staged.absent;
        const bool publish=restored&&active.absent&&staged.matches;
        if(!saved.matches||(!keepActive&&!publish))
            return {ChangeOutcome::Conflict,ERROR_REVISION_MISMATCH,"The interrupted copy no longer matches. Recheck Startup history"};
        if(!commit())return {ChangeOutcome::Cancelled,ERROR_CANCELLED,"Startup copy resolution cancelled"};
        if(publish)return publishRestore(writer,record,id,activePath,savedPath,activeDirectory,leaf,staged.handle,saved.handle);
        return removeVerifiedCopy(writer,record,id,savedPath,saved.handle,restored?Stage::Undone:Stage::NotApplied);
    }
    if(!staged.absent||(disabling?(!active.matches||!saved.absent):(!active.absent||!saved.matches)))
        return {ChangeOutcome::Conflict,ERROR_REVISION_MISMATCH,"Startup files changed or a copy already occupies the destination"};

    storage::Handle copy;
    FileIdentity copyId;
    if(disabling){
        // Prove that the reviewed bytes and permissions can be restored on the source volume.
        const auto probe=prepareRestoreCopy(stagedPath,expected,writer.security,copy,copyId,cancelled,true);
        if(!probe.ok)return crossFailure(probe);
        const auto discarded=storage::discardPayload(copy,{true,0,nullptr});
        if(!discarded.ok)return crossFailure(discarded);
        if(copyId.volume!=id.volume)
            return {ChangeOutcome::Refused,ERROR_NOT_SAME_DEVICE,"Startup restore staging is on the wrong volume"};
    }else record.stage=Stage::UndoPrepared;
    const auto prepared=persist(writer,record);
    if(!prepared.ok)return {ChangeOutcome::Refused,prepared.code,prepared.error};

    if(disabling){
        const auto copied=storage::preparePayload(savedPath,expected.content,writer.security,copy,copyId,cancelled);
        if(!copied.ok)return crossFailure(copied,ChangeOutcome::Unverified);
        const auto secured=writer.security.inspect(copy.value,writer.policy);
        if(!secured.ok||copyId.volume!=writer.identity.volume){
            const auto rejected=secured.ok?startup_recovery::Result{false,ERROR_NOT_SAME_DEVICE,
                "Recovery copy is on the wrong volume"}:secured;
            return crossFailure(storage::discardPayload(copy,rejected));
        }
        const auto streams=verifyCopyStreams(copy.value,expected.content,cancelled);
        if(!streams.ok)return crossFailure(storage::discardPayload(copy,streams));
        record.savedCopy=copyId;
        const auto bound=persist(writer,record);
        if(!bound.ok)return {ChangeOutcome::Unverified,bound.code,bound.error};
        if(!commit())return cancelCross(writer,record,copy,Stage::NotApplied);
        const auto removed=storage::discardPayload(active.handle,{true,0,nullptr});
        if(!removed.ok)return crossFailure(removed,ChangeOutcome::Unverified);
        if(!observe(activePath,id,expected,false,{}).absent)
            return {ChangeOutcome::Unverified,ERROR_REVISION_MISMATCH,"Cannot verify removal of the original Startup entry"};
        return finishCross(writer,record,Stage::AppliedVerified);
    }

    const auto copied=prepareRestoreCopy(stagedPath,expected,writer.security,copy,copyId,cancelled,true);
    if(!copied.ok)return crossFailure(copied,ChangeOutcome::Unverified);
    if(copyId.volume!=id.volume)
        return crossFailure(storage::discardPayload(copy,{false,ERROR_NOT_SAME_DEVICE,"Restore copy is on the wrong volume"}));
    if(!commit())return cancelCross(writer,record,copy,Stage::AppliedVerified);
    record.restoredCopy=copyId;
    const auto bound=persist(writer,record);
    if(!bound.ok){
        if(bound.state==WriteState::Unchanged)
            return crossFailure(storage::discardPayload(copy,{false,bound.code,bound.error}),ChangeOutcome::Unverified);
        return {ChangeOutcome::Unverified,bound.code,bound.error};
    }
    return publishRestore(writer,record,id,activePath,savedPath,activeDirectory,leaf,copy,saved.handle);
}
}

ChangeResult changeEntry(WriterLease& writer, Change change,const Id& token,std::uint64_t time,
    const ReviewPlan* request,const Cancel& cancelled,const std::function<bool()>& beginCommit) {
    const auto stopped=[&]{return cancelled&&cancelled();};
    if(stopped())return {ChangeOutcome::Cancelled,ERROR_CANCELLED,"Startup folder action cancelled"};
    if(writer.writer.value==INVALID_HANDLE_VALUE||writer.uncertain||token==Id{}||!time)
        return {ChangeOutcome::Refused,ERROR_INVALID_STATE,"No checked recovery writer"};
    const bool disabling=change==Change::Disable, restoring=change==Change::Restore;
    if(!disabling&&!restoring&&change!=Change::Recheck)
        return {ChangeOutcome::Refused,ERROR_INVALID_PARAMETER,"Unknown Startup folder action"};
    const auto* existing=find(writer.current.ledger,token);
    if(disabling?(!request||existing):(!existing||request))
        return {ChangeOutcome::Conflict,ERROR_REVISION_MISMATCH,"The Startup recovery record changed"};
    Record record;
    if(disabling) {
        record.id=token;
        record.created=record.updated=time;
        record.plan=*request;
        if(request->action!=Action::Disable&&request->action!=Action::DeleteEntry)
            return {ChangeOutcome::Refused,ERROR_NOT_SUPPORTED,"This action does not remove a Startup entry"};
    }else record=*existing;
    const auto* id=std::get_if<FolderId>(&record.plan.expected.id);
    if(!id||id->common!=(writer.policy.scope==startup_recovery::Scope::Machine)||
        !storage::target(*id,writer.policy)||!codec::valid(record)||
        !std::get<FolderState>(record.plan.expected.raw).active)
        return {ChangeOutcome::Refused,ERROR_ACCESS_DENIED,"Startup source is outside the reviewed recovery scope"};
    if(restoring&&record.stage!=Stage::AppliedVerified&&!canResolveCopy(record))
        return {ChangeOutcome::Refused,ERROR_INVALID_STATE,"Recheck the Startup recovery record before restoring"};

    const std::wstring path(id->path.begin(),id->path.end());
    const auto split=path.find_last_of(L'\\');
    const auto leaf=path.substr(split+1), savedLeaf=stashName(token);
    if(!safeName(leaf)||leaf.size()>255)
        return {ChangeOutcome::Refused,ERROR_INVALID_NAME,"Invalid Startup filename"};
    std::wstring directory;
    std::vector<storage::Handle> pins;
    FileIdentity root;
    const auto pinned=storage::pin(path.substr(0,split),directory,pins,root);
    if(!pinned.ok)return {ChangeOutcome::Refused,pinned.code,pinned.error};
    if(root.volume!=id->volume||root==writer.identity||
        (record.savedCopy&&record.savedCopy->volume!=writer.identity.volume))
        return {ChangeOutcome::Conflict,ERROR_REVISION_MISMATCH,"The Startup or recovery volume changed"};
    const auto activePath=storage::child(directory,leaf.c_str());
    const auto savedPath=storage::child(writer.canonical,savedLeaf.c_str());
    const auto commit=[&]{return !stopped()&&(!beginCommit||beginCommit());};
    if(root.volume!=writer.identity.volume||record.savedCopy){
        // Restore staging is a sibling of the active folder, outside the Startup enumeration.
        const auto parent=directory.substr(0,directory.find_last_of(L'\\')+1);
        const auto legacyLeaf=savedLeaf+L".restore";
        std::wstring stagedPath;
        if(record.restoredCopy){
            stagedPath=storage::child(parent,(legacyLeaf+L"-"+std::to_wstring(record.updated)).c_str());
            if(GetFileAttributesW(stagedPath.c_str())==INVALID_FILE_ATTRIBUTES&&GetLastError()==ERROR_FILE_NOT_FOUND){
                const auto legacy=storage::child(parent,legacyLeaf.c_str());
                const auto& expected=std::get<FolderState>(record.plan.expected.raw);
                if(observe(legacy,*id,expected,false,cancelled,&*record.restoredCopy).matches)stagedPath=legacy;
            }
        }
        if(change==Change::Recheck)return recheckCopies(writer,record,*id,activePath,savedPath,stagedPath,cancelled,commit);
        if(!record.restoredCopy){
            // UndoPrepared records this attempt before a restore file can be created.
            // An unbound file from an interrupted attempt is never reused or removed.
            if(restoring){
                if(record.updated==UINT64_MAX)return {ChangeOutcome::Refused,ERROR_ARITHMETIC_OVERFLOW,"Startup restore attempt identity exhausted"};
                record.updated=std::max(time,record.updated+1);
            }
            stagedPath=storage::child(parent,(legacyLeaf+L"-"+std::to_wstring(record.updated)).c_str());
        }
        if(directory[0]==L'\\'||writer.canonical[0]==L'\\')
            return {ChangeOutcome::Refused,ERROR_NOT_SUPPORTED,"Cross-volume Startup changes require local folders"};
        return changeCopies(writer,record,*id,change,activePath,savedPath,stagedPath,pins.back().value,leaf,cancelled,commit);
    }
    const auto& expected=std::get<FolderState>(record.plan.expected.raw);
    record.updated=std::max(time,record.updated);
    auto active=observe(activePath,*id,expected,disabling, cancelled);
    auto saved=observe(savedPath,*id,expected,restoring, cancelled);
    const auto error=active.error?active.error:saved.error;
    if(error)return {error==ERROR_CANCELLED?ChangeOutcome::Cancelled:ChangeOutcome::Refused,error,"Could not read both Startup locations"};
    const bool before=active.matches&&saved.absent, after=active.absent&&saved.matches;
    auto observation=record.plan.expected;
    if(after)observation.raw=record.plan.intended;
    if(!before&&!after)observation.state=State::Stale;

    if(change==Change::Recheck) {
        auto stage=startup_recovery::reconcile(record,observation);
        if(stage==Stage::NotApplied&&record.after)stage=Stage::Conflict;
        return recordRecheck(writer,record,stage,commit);
    }
    if(disabling?!before:!after)
        return {ChangeOutcome::Conflict,ERROR_REVISION_MISMATCH,"Startup file or destination changed since review"};
    if(stopped())return {ChangeOutcome::Cancelled,ERROR_CANCELLED,"Startup folder action cancelled"};
    if(restoring)record.stage=Stage::UndoPrepared;
    const auto prepared=persist(writer,record);
    if(!prepared.ok)return {ChangeOutcome::Refused,prepared.code,prepared.error};
    if(!commit()) {
        record.stage=disabling?Stage::NotApplied:Stage::AppliedVerified;
        record.error=disabling?ERROR_CANCELLED:0;
        const auto written=persist(writer,record);
        return written.ok?ChangeResult{ChangeOutcome::Cancelled,ERROR_CANCELLED,"Startup folder action cancelled"}:
            ChangeResult{ChangeOutcome::Refused,written.code,written.error};
    }

    auto& moving=disabling?active.handle:saved.handle;
    const auto moved=renameEntry(moving.value,disabling?writer.pins.back().value:pins.back().value,
        fileIdentity(*id),disabling?savedLeaf:leaf);
    const auto closed=moving.close();
    active=observe(activePath,*id,expected,false,{});
    saved=observe(savedPath,*id,expected,false,{});
    const bool unchanged=disabling?(active.matches&&saved.absent):(active.absent&&saved.matches);
    const bool verified=closed.ok&&(disabling?(active.absent&&saved.matches):(active.matches&&saved.absent));
    record.stage=verified?(disabling?Stage::AppliedVerified:Stage::Undone):
        unchanged?(disabling?Stage::NotApplied:Stage::AppliedVerified):
        disabling?Stage::ChangedUnverified:Stage::UndoUnverified;
    if(verified&&disabling) {
        observation=record.plan.expected;
        observation.raw=record.plan.intended;
        record.after=std::move(observation);
    }
    const auto moveError=verified?0:!moved.ok?moved.code:!closed.ok?closed.code:
        active.error?active.error:saved.error?saved.error:ERROR_REVISION_MISMATCH;
    record.error=record.stage==Stage::AppliedVerified?0:moveError;
    const auto completed=persist(writer,record);
    if(!completed.ok)return {ChangeOutcome::Unverified,completed.code,completed.error};
    if(verified)return {ChangeOutcome::Moved,0,disabling?"Startup entry moved to recovery":"Startup entry restored"};
    if(unchanged)return {ChangeOutcome::Refused,moveError,"Startup entry remained in its previous location"};
    return {ChangeOutcome::Unverified,record.error,"Startup move could not be verified. Recheck history."};
}
}
