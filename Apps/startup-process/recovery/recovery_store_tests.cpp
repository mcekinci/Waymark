#define NOMINMAX
#include <windows.h>
#include <aclapi.h>
#include <bcrypt.h>
#include <atomic>
#include <map>
#include <set>
#include <mutex>
#include <string>
#include <vector>
namespace inject {
enum class Fail {None,LockCreate,TempCreate,Write,Flush,RenameBefore,RenameAfter,Readback,ParentChanged,CloseCommit,Read,Security,RootCreate,ReadOpen,Info,NonRegular,Reparse,Hardlink,WriteZero,WritePartial,FlushAfterRename,ReadbackMismatch,CorruptWrite,CloseLock,Hash};
std::atomic<Fail> mode{Fail::None};bool renamed=false,locked=false,fastClock=false;ULONGLONG ticks=0;std::wstring fixtureBase;std::mutex mapMutex;std::map<HANDLE,std::wstring> aliases;std::set<HANDLE> lockHandles;unsigned lockDeletes=0,parentWaits=0;
bool unc(const std::wstring& p){return p.rfind(L"\\\\fixture-session-a\\share",0)==0||p.rfind(L"\\\\fixture-session-b\\share",0)==0;}
std::wstring local(const std::wstring& p){if(!unc(p))return p;return fixtureBase+p.substr(p.find(L"\\share")+6);}
HANDLE WINAPI create(LPCWSTR name,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES sa,DWORD disposition,DWORD flags,HANDLE model){const std::wstring p=name;if(p.rfind(L"\\\\",0)==0&&!unc(p)){SetLastError(ERROR_BAD_NETPATH);return INVALID_HANDLE_VALUE;}const bool lock=p.find(L".waymark-startup-recovery-writer.lock")!=p.npos,temp=p.find(L".waymark-startup-prepared-")!=p.npos;if((mode==Fail::RootCreate&&(flags&FILE_FLAG_BACKUP_SEMANTICS))||(mode==Fail::ReadOpen&&p.find(L"startup-recovery.wmsr")!=p.npos)||(mode==Fail::LockCreate&&lock)||(mode==Fail::TempCreate&&temp)){SetLastError(ERROR_ACCESS_DENIED);return INVALID_HANDLE_VALUE;}if(lock&&mode==Fail::ParentChanged&&parentWaits++==0){SetLastError(ERROR_FILE_EXISTS);return INVALID_HANDLE_VALUE;}if(lock){if(disposition!=CREATE_NEW||share||!(flags&FILE_FLAG_DELETE_ON_CLOSE)||!(flags&FILE_FLAG_OPEN_REPARSE_POINT))std::abort();}HANDLE h=CreateFileW(local(p).c_str(),access,share,sa,disposition,flags,model);if(h!=INVALID_HANDLE_VALUE&&lock){std::lock_guard<std::mutex> guard(mapMutex);lockHandles.insert(h);}if(h!=INVALID_HANDLE_VALUE&&unc(p)){std::lock_guard<std::mutex> guard(mapMutex);aliases[h]=p;}if(lock&&h!=INVALID_HANDLE_VALUE&&mode==Fail::ParentChanged)locked=true;return h;}
BOOL WINAPI close(HANDLE h){{std::lock_guard<std::mutex> guard(mapMutex);if(mode==Fail::CloseLock&&renamed&&lockHandles.count(h)){mode=Fail::None;SetLastError(ERROR_INVALID_HANDLE);return FALSE;}lockHandles.erase(h);}if(mode==Fail::CloseCommit&&renamed){mode=Fail::None;SetLastError(ERROR_INVALID_HANDLE);return FALSE;}{std::lock_guard<std::mutex> guard(mapMutex);aliases.erase(h);}return CloseHandle(h);}
DWORD WINAPI longPath(LPCWSTR input,LPWSTR output,DWORD n){const std::wstring p=input;if(p.rfind(L"\\\\",0)==0&&!unc(p)){SetLastError(ERROR_BAD_NETPATH);return 0;}if(!unc(p))return GetLongPathNameW(input,output,n);if(n<=p.size())return static_cast<DWORD>(p.size()+1);std::copy(p.begin(),p.end(),output);output[p.size()]=0;return static_cast<DWORD>(p.size());}
DWORD WINAPI finalPath(HANDLE h,LPWSTR output,DWORD n,DWORD flags){std::lock_guard<std::mutex> guard(mapMutex);auto it=aliases.find(h);if(it==aliases.end())return GetFinalPathNameByHandleW(h,output,n,flags);const std::wstring p=L"\\\\?\\UNC\\"+it->second.substr(2);if(n<=p.size())return static_cast<DWORD>(p.size()+1);std::copy(p.begin(),p.end(),output);output[p.size()]=0;return static_cast<DWORD>(p.size());}
BOOL WINAPI info(HANDLE h,FILE_INFO_BY_HANDLE_CLASS cls,LPVOID value,DWORD n){if(mode==Fail::Info){SetLastError(ERROR_READ_FAULT);return FALSE;}const auto ok=GetFileInformationByHandleEx(h,cls,value,n);if(ok&&cls==FileIdInfo&&mode==Fail::ParentChanged&&locked)++static_cast<FILE_ID_INFO*>(value)->VolumeSerialNumber;return ok;}
BOOL WINAPI write(HANDLE h,LPCVOID p,DWORD n,LPDWORD count,LPOVERLAPPED o){if(mode==Fail::WriteZero){*count=0;return TRUE;}if(mode==Fail::WritePartial&&n>1)n/=2;if(mode==Fail::Write){SetLastError(ERROR_DISK_FULL);return FALSE;}if(mode==Fail::CorruptWrite&&n){const auto* first=static_cast<const BYTE*>(p);std::vector<BYTE> changed(first,first+n);changed[0]^=1;return WriteFile(h,changed.data(),n,count,o);}return WriteFile(h,p,n,count,o);}
BOOL WINAPI flush(HANDLE h){if(mode==Fail::Flush||(mode==Fail::FlushAfterRename&&renamed)){SetLastError(ERROR_WRITE_FAULT);return FALSE;}return FlushFileBuffers(h);}
BOOL WINAPI setInfo(HANDLE h,FILE_INFO_BY_HANDLE_CLASS cls,LPVOID p,DWORD n){if(cls!=FileRenameInfo)return SetFileInformationByHandle(h,cls,p,n);if(mode==Fail::RenameBefore){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}auto rename=static_cast<FILE_RENAME_INFO*>(p);const std::wstring destination(rename->FileName,rename->FileNameLength/sizeof(wchar_t));std::vector<BYTE> mapped;if(destination.rfind(L"\\\\",0)==0){if(!unc(destination)){SetLastError(ERROR_BAD_NETPATH);return FALSE;}const auto physical=local(destination);mapped.resize(sizeof(FILE_RENAME_INFO)+physical.size()*sizeof(wchar_t));auto info=reinterpret_cast<FILE_RENAME_INFO*>(mapped.data());info->ReplaceIfExists=rename->ReplaceIfExists;info->FileNameLength=static_cast<DWORD>(physical.size()*sizeof(wchar_t));std::copy(physical.begin(),physical.end(),info->FileName);p=info;n=static_cast<DWORD>(mapped.size());}const auto ok=SetFileInformationByHandle(h,cls,p,n);if(ok&&mode!=Fail::None)renamed=true;if(mode==Fail::RenameAfter&&ok){SetLastError(ERROR_WRITE_FAULT);return FALSE;}return ok;}
BOOL WINAPI read(HANDLE h,LPVOID p,DWORD n,LPDWORD count,LPOVERLAPPED o){if(mode==Fail::Read||(mode==Fail::Readback&&renamed)){SetLastError(ERROR_READ_FAULT);return FALSE;}const auto ok=ReadFile(h,p,n,count,o);if(ok&&*count&&mode==Fail::ReadbackMismatch&&renamed)static_cast<BYTE*>(p)[0]^=1;return ok;}
DWORD WINAPI fileType(HANDLE h){return mode==Fail::NonRegular?FILE_TYPE_PIPE:GetFileType(h);}
BOOL WINAPI basicInfo(HANDLE h,LPBY_HANDLE_FILE_INFORMATION p){const auto ok=GetFileInformationByHandle(h,p);if(ok&&mode==Fail::Reparse)p->dwFileAttributes|=FILE_ATTRIBUTE_REPARSE_POINT;if(ok&&mode==Fail::Hardlink)p->nNumberOfLinks=2;return ok;}
NTSTATUS WINAPI finish(BCRYPT_HASH_HANDLE h,PUCHAR p,ULONG n,ULONG flags){return mode==Fail::Hash?static_cast<NTSTATUS>(0xc0000001u):BCryptFinishHash(h,p,n,flags);}
DWORD WINAPI security(HANDLE h,SE_OBJECT_TYPE t,SECURITY_INFORMATION i,PSID* owner,PSID* group,PACL* dacl,PACL* sacl,PSECURITY_DESCRIPTOR* sd){if(mode==Fail::Security)return ERROR_ACCESS_DENIED;return GetSecurityInfo(h,t,i,owner,group,dacl,sacl,sd);}
ULONGLONG WINAPI clock(){return fastClock?ticks:GetTickCount64();}VOID WINAPI sleep(DWORD n){if(fastClock)ticks+=n;else Sleep(n);}
BOOL WINAPI remove(LPCWSTR p){if(std::wstring(p).find(L".waymark-startup-recovery-writer.lock")!=std::wstring::npos)++lockDeletes;return DeleteFileW(p);}
void reset(){mode=Fail::None;renamed=locked=false;parentWaits=0;}
}
#define GetFileType inject::fileType
#define GetFileInformationByHandle inject::basicInfo
#define BCryptFinishHash inject::finish
#define CreateFileW inject::create
#define CloseHandle inject::close
#define GetLongPathNameW inject::longPath
#define GetFinalPathNameByHandleW inject::finalPath
#define GetFileInformationByHandleEx inject::info
#define WriteFile inject::write
#define FlushFileBuffers inject::flush
#define SetFileInformationByHandle inject::setInfo
#define ReadFile inject::read
#define GetSecurityInfo inject::security
#define GetTickCount64 inject::clock
#define Sleep inject::sleep
#define DeleteFileW inject::remove
#include "recovery_store.hpp"
#undef GetFileType
#undef GetFileInformationByHandle
#undef BCryptFinishHash
#undef CreateFileW
#undef CloseHandle
#undef GetLongPathNameW
#undef GetFinalPathNameByHandleW
#undef GetFileInformationByHandleEx
#undef WriteFile
#undef FlushFileBuffers
#undef SetFileInformationByHandle
#undef ReadFile
#undef GetSecurityInfo
#undef GetTickCount64
#undef Sleep
#undef DeleteFileW
#include "fixtures.hpp"
#include <filesystem>
#include <thread>
#include <cstdio>
#include <cstdlib>
namespace fs=std::filesystem;using namespace startup_recovery;
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::printf("FAIL %d %s Windows=%lu\n",__LINE__,#x,GetLastError());std::exit(1);}}while(false)
Policy policyFor(const fs::path& explicitRoot){storage::Handle h(CreateFileW(explicitRoot.c_str(),READ_CONTROL,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));CHECK(h.value!=INVALID_HANDLE_VALUE);PSID owner=nullptr;PSECURITY_DESCRIPTOR sd=nullptr;CHECK(GetSecurityInfo(h.value,SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION,&owner,nullptr,nullptr,nullptr,&sd)==ERROR_SUCCESS);Policy p;p.machine=u"fixture";p.ownerSid.resize(GetLengthSid(owner));CHECK(CopySid(static_cast<DWORD>(p.ownerSid.size()),p.ownerSid.data(),owner));LocalFree(sd);return p;}
Ledger verified(const StoreSnapshot& before){auto next=before.ledger;++next.generation;auto& r=next.records.back();r.stage=Stage::AppliedVerified;r.after=r.plan.expected;r.after->raw=r.plan.intended;r.after->revision[0]=9;r.updated++;return next;}
Ledger append(const StoreSnapshot& before,unsigned id){auto next=before.ledger;++next.generation;next.records.push_back(registryRecord(id));return next;}
int wmain(int argc,wchar_t** argv){CHECK(argc==2);const auto parent=fs::absolute(argv[1]);CHECK(fs::is_directory(parent));fs::path run;for(unsigned i=1;i<10000;++i){auto candidate=parent/(L"r"+std::to_wstring(i));if(fs::create_directory(candidate)){run=std::move(candidate);break;}}CHECK(!run.empty());inject::fixtureBase=run.wstring();auto policy=policyFor(run);const auto directory=run/L"store";auto made=createDirectory(directory.wstring(),policy);if(!made.ok)std::printf("create error %lu %s\n",made.code,made.error);CHECK(made.ok);CHECK(!createDirectory(directory.wstring(),policy).ok);Store a(directory.wstring(),policy,0),b(directory.wstring(),policy,0);StoreSnapshot initial;CHECK(a.load(initial).ok&&!initial.exists);StoreSnapshot sentinel;sentinel.directory=L"sentinel";Store invalid(L"C:relative",policy);CHECK(!invalid.load(sentinel).ok&&sentinel.directory==L"sentinel");Policy machine=policy;machine.scope=Scope::Machine;Store wrongScope(directory.wstring(),machine);CHECK(!wrongScope.load(sentinel).ok&&sentinel.directory==L"sentinel");
 StoreSnapshot prepared;auto first=append(initial,1);CHECK(a.save(initial,first,prepared).ok&&prepared.exists&&prepared.ledger.records[0].stage==Stage::Prepared);StoreSnapshot reloaded;CHECK(a.load(reloaded).ok&&reloaded.hash==prepared.hash);CHECK(!b.save(initial,first,sentinel).ok&&sentinel.directory==L"sentinel");
 // An unresolved Prepared must be reconciled durably before preparing another mutation.
 auto premature=append(prepared,2);CHECK(!a.save(prepared,premature,sentinel).ok);StoreSnapshot stable;auto applied=verified(prepared);CHECK(a.save(prepared,applied,stable).ok);auto dropped=stable.ledger;++dropped.generation;dropped.records.clear();CHECK(!a.save(stable,dropped,sentinel).ok);auto altered=stable.ledger;++altered.generation;std::get<startup_core::RegistryState>(altered.records[0].plan.expected.raw).bytes[0]++;CHECK(!a.save(stable,altered,sentinel).ok);
 auto forged=stable;std::get<startup_core::RegistryState>(forged.ledger.records[0].plan.expected.raw).bytes[0]++;std::get<startup_core::RegistryState>(forged.ledger.records[0].plan.intended).bytes[0]++;std::get<startup_core::RegistryState>(forged.ledger.records[0].after->raw).bytes[0]++;auto forgedProposal=forged.ledger;++forgedProposal.generation;CHECK(!a.save(forged,forgedProposal,sentinel).ok);CHECK(a.load(reloaded).ok&&reloaded.hash==stable.hash);
 for(auto fail:{inject::Fail::LockCreate,inject::Fail::TempCreate,inject::Fail::Write,inject::Fail::Flush,inject::Fail::Read,inject::Fail::Security,inject::Fail::RootCreate,inject::Fail::ReadOpen,inject::Fail::Info,inject::Fail::NonRegular,inject::Fail::Reparse,inject::Fail::Hardlink,inject::Fail::WriteZero,inject::Fail::Hash}){inject::reset();inject::mode=fail;const auto result=a.save(stable,append(stable,2),sentinel);CHECK(!result.ok&&result.state==WriteState::Unchanged&&sentinel.directory==L"sentinel");inject::reset();CHECK(a.load(reloaded).ok&&reloaded.hash==stable.hash);}
 inject::reset();inject::mode=inject::Fail::CorruptWrite;
 const auto corrupted=a.save(stable,append(stable,2),sentinel);
 CHECK(!corrupted.ok&&corrupted.code==ERROR_CRC&&corrupted.state==WriteState::Unchanged&&!inject::renamed&&!a.uncertain());
 inject::reset();CHECK(a.load(reloaded).ok&&reloaded.hash==stable.hash);
 const auto payloadPath=(directory/L"folder-copy-fixture.saved").wstring();
 storage::Security payloadSecurity;CHECK(payloadSecurity.make(policy).ok);
 Bytes payload(131073);
 for(std::size_t i=0;i<payload.size();++i)payload[i]=static_cast<BYTE>(i%251);
 storage::Handle copy;
 FileIdentity copyId;
 unsigned cancelChecks=0;
 CHECK(storage::preparePayload(payloadPath,payload,payloadSecurity,copy,copyId,
   [&]{return ++cancelChecks==3;}).code==ERROR_CANCELLED);
 CHECK(copy.value==INVALID_HANDLE_VALUE&&GetFileAttributesW(payloadPath.c_str())==INVALID_FILE_ATTRIBUTES);
 CHECK(storage::preparePayload(payloadPath,payload,payloadSecurity,copy,copyId).ok);
 CHECK(payloadSecurity.inspect(copy.value,policy).ok);
 CHECK(copy.close().ok);
 storage::Handle unexpected;
 FileIdentity unexpectedId;
 const auto collision=storage::preparePayload(payloadPath,{},payloadSecurity,unexpected,unexpectedId);
 CHECK(!collision.ok&&collision.code==ERROR_FILE_EXISTS&&unexpected.value==INVALID_HANDLE_VALUE);
 copy=storage::Handle(CreateFileW(payloadPath.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
    OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
 FileIdentity reopenedId;
 CHECK(storage::information(copy.value,reopenedId,false).ok&&reopenedId==copyId);
 Bytes readback(payload.size());
 DWORD read=0;
 CHECK(ReadFile(copy.value,readback.data(),static_cast<DWORD>(readback.size()),&read,nullptr)&&
    read==readback.size()&&readback==payload);
 CHECK(copy.close().ok&&DeleteFileW(payloadPath.c_str()));
 // Unknown means no more writes until a successful protected reload; old recovery bytes remain represented.
 for(auto fail:{inject::Fail::RenameBefore,inject::Fail::RenameAfter,inject::Fail::Readback,inject::Fail::CloseCommit,inject::Fail::FlushAfterRename,inject::Fail::ReadbackMismatch}){inject::reset();inject::mode=fail;auto next=stable.ledger;++next.generation;next.records[0].updated++;const auto result=a.save(stable,next,sentinel);CHECK(!result.ok&&result.state==WriteState::Unknown&&a.uncertain()&&sentinel.directory==L"sentinel");CHECK(!a.save(stable,next,sentinel).ok);inject::reset();CHECK(a.load(reloaded).ok&&!a.uncertain()&&reloaded.ledger.records[0].plan.expected.raw==stable.ledger.records[0].plan.expected.raw);stable=reloaded;}
 inject::mode=inject::Fail::CloseLock;auto closeProposal=stable.ledger;++closeProposal.generation;closeProposal.records[0].updated++;const auto closeResult=a.save(stable,closeProposal,sentinel);CHECK(!closeResult.ok&&closeResult.state==WriteState::Committed&&a.uncertain()&&sentinel.directory==L"sentinel");inject::reset();CHECK(a.load(stable).ok&&!a.uncertain());inject::mode=inject::Fail::WritePartial;auto shortWrite=stable.ledger;++shortWrite.generation;shortWrite.records[0].updated++;CHECK(a.save(stable,shortWrite,reloaded).ok);inject::reset();stable=reloaded;
 auto wrongRoot=stable;wrongRoot.root.volume++;CHECK(!a.save(wrongRoot,append(wrongRoot,2),sentinel).ok);auto wrongHash=stable;wrongHash.hash[0]^=1;CHECK(!a.save(wrongHash,append(wrongHash,2),sentinel).ok);
 storage::Security security;Policy invalidPolicy=policy;invalidPolicy.ownerSid={1};CHECK(!security.make(invalidPolicy).ok);invalidPolicy=policy;invalidPolicy.scope=static_cast<Scope>(255);CHECK(!security.make(invalidPolicy).ok);Policy administrative=policy;administrative.scope=Scope::Machine;administrative.ownerSid.resize(SECURITY_MAX_SID_SIZE);DWORD sidSize=SECURITY_MAX_SID_SIZE;CHECK(CreateWellKnownSid(WinBuiltinAdministratorsSid,nullptr,administrative.ownerSid.data(),&sidSize));administrative.ownerSid.resize(sidSize);storage::Security adminSecurity;CHECK(adminSecurity.make(administrative).ok);PSID adminOwner=nullptr;BOOL defaulted=FALSE;CHECK(GetSecurityDescriptorOwner(&adminSecurity.descriptor,&adminOwner,&defaulted)&&EqualSid(adminOwner,administrative.ownerSid.data()));
 const auto unprotected=run/L"unprotected";CHECK(fs::create_directory(unprotected));Store untrusted(unprotected.wstring(),policy);CHECK(!untrusted.load(sentinel).ok&&sentinel.directory==L"sentinel");auto badTarget=append(stable,2);std::get<startup_core::RegistryId>(badTarget.records.back().plan.expected.id).hive=startup_core::Hive::Machine;CHECK(!a.save(stable,badTarget,sentinel).ok);CHECK(!storage::path(LR"(\\.\PhysicalDrive0)")&&!storage::path(LR"(C:\fixture\a:ads)")&&!storage::path(LR"(C:\fixture\..\other)")&&!storage::path(LR"(C:\fixture\NUL)"));
 inject::reset();inject::mode=inject::Fail::ParentChanged;inject::fastClock=true;inject::ticks=0;Store parentWait(directory.wstring(),policy,75);const auto changedParent=parentWait.save(stable,append(stable,2),sentinel);CHECK(!changedParent.ok&&changedParent.code==ERROR_REVISION_MISMATCH&&changedParent.state==WriteState::Unchanged&&inject::ticks==25&&sentinel.directory==L"sentinel");inject::fastClock=false;inject::reset();CHECK(a.load(reloaded).ok&&reloaded.hash==stable.hash);
 storage::Security lockSecurity;CHECK(lockSecurity.make(policy).ok);for(auto fail:{inject::Fail::NonRegular,inject::Fail::Info,inject::Fail::Reparse,inject::Fail::Hardlink}){inject::mode=fail;storage::Handle denied;CHECK(!storage::lock(directory.wstring(),lockSecurity,denied,0).ok&&denied.value==INVALID_HANDLE_VALUE);inject::reset();CHECK(a.load(reloaded).ok);}
 auto conflictBefore=stable.ledger;conflictBefore.records[0].stage=Stage::Conflict;auto conflictAfter=conflictBefore;++conflictAfter.generation;std::get<startup_core::RegistryState>(conflictAfter.records[0].after->raw).bytes[0]++;CHECK(!storage::changes(conflictBefore,conflictAfter,policy).ok);
 // Foreign/stale lock is not opened/deleted. Bounded wait simulated without actual sleep.
 const auto lock=directory/storage::lockName;storage::Handle foreign(CreateFileW(lock.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));CHECK(foreign.value!=INVALID_HANDLE_VALUE);inject::fastClock=true;inject::ticks=0;Store waiting(directory.wstring(),policy,75);CHECK(waiting.load(sentinel).code==ERROR_TIMEOUT&&inject::ticks==75&&inject::lockDeletes==0&&fs::exists(lock));inject::fastClock=false;CHECK(foreign.close().ok);CHECK(DeleteFileW(lock.c_str()));
 // Independently owned session/UNC-alias contexts use the same real private filesystem lock and CAS.
 Store clientA(L"\\\\fixture-session-a\\share\\store",policy),clientB(L"\\\\fixture-session-b\\share\\store",policy);StoreSnapshot oldA,oldB;CHECK(clientA.load(oldA).ok&&clientB.load(oldB).ok&&oldA.root==oldB.root&&oldA.hash==oldB.hash);auto proposalA=append(oldA,10),proposalB=append(oldB,11);WriteResult resultA{},resultB{};StoreSnapshot savedA,savedB;std::thread one([&]{resultA=clientA.save(oldA,proposalA,savedA);}),two([&]{resultB=clientB.save(oldB,proposalB,savedB);});one.join();two.join();if(!resultA.ok&&!resultB.ok)std::printf("alias A %lu %s; B %lu %s\n",resultA.code,resultA.error,resultB.code,resultB.error);CHECK(resultA.ok!=resultB.ok);CHECK((resultA.ok?resultB.code:resultA.code)==ERROR_REVISION_MISMATCH);CHECK(a.load(reloaded).ok&&reloaded.ledger.records.size()==2);auto finish=verified(reloaded);CHECK(a.save(reloaded,finish,stable).ok);
 // Undo Prepared survives a failed final ledger write after supplied source already matches original.
 auto undo=stable.ledger;++undo.generation;undo.records.back().stage=Stage::UndoPrepared;undo.records.back().updated++;StoreSnapshot undoPending;CHECK(a.save(stable,undo,undoPending).ok);auto restored=undoPending.ledger;++restored.generation;restored.records.back().stage=Stage::Undone;restored.records.back().updated++;inject::mode=inject::Fail::Flush;CHECK(!a.save(undoPending,restored,sentinel).ok);inject::reset();CHECK(a.load(reloaded).ok&&reloaded.ledger.records.back().stage==Stage::UndoPrepared);CHECK(reconcile(reloaded.ledger.records.back(),reloaded.ledger.records.back().plan.expected)==Stage::Undone);
 StoreSnapshot undone;CHECK(a.save(reloaded,restored,undone).ok);Store localA(directory.wstring(),policy),localB(directory.wstring(),policy);StoreSnapshot localOldA,localOldB;CHECK(localA.load(localOldA).ok&&localB.load(localOldB).ok);auto localNextA=append(localOldA,20),localNextB=append(localOldB,21);WriteResult localResultA{},localResultB{};StoreSnapshot localSavedA,localSavedB;std::thread localOne([&]{localResultA=localA.save(localOldA,localNextA,localSavedA);}),localTwo([&]{localResultB=localB.save(localOldB,localNextB,localSavedB);});localOne.join();localTwo.join();CHECK(localResultA.ok!=localResultB.ok&&(localResultA.ok?localResultB.code:localResultA.code)==ERROR_REVISION_MISMATCH);CHECK(a.load(reloaded).ok&&reloaded.ledger.records.size()==3);
 const auto folderStorePath=(run/L"folder-journal").wstring();
 const auto startupPath=(run/L"startup").u16string();
 auto folderPolicy=policy;
 folderPolicy.startupFolders.push_back(startupPath);
 CHECK(createDirectory(folderStorePath,folderPolicy).ok);
 Store folderStore(folderStorePath,folderPolicy);
 StoreSnapshot emptyFolder,folderPrepared,copyPrepared;
 CHECK(folderStore.load(emptyFolder).ok&&!emptyFolder.exists);
 auto folder=registryRecord();
 auto stash=storage::child(folderStorePath,L"folder-fixture.saved");
 CHECK(storage::preparePayload(stash,payload,payloadSecurity,copy,copyId).ok);
 const auto otherVolume=copyId.volume==1?2ull:1ull;
 folder.plan.expected={startup_core::FolderId{policy.machine,startupPath+u"\\fixture.lnk",false,otherVolume,1,2},
     startup_core::FolderState{true,payload,{1},true},startup_core::State::Known,{}};
 auto intended=std::get<startup_core::FolderState>(folder.plan.expected.raw);
 intended.active=false;
 folder.plan.intended=intended;
 auto firstFolder=Ledger{1,{folder}};
 firstFolder.records.front().savedCopy=copyId;
 CHECK(!folderStore.save(emptyFolder,firstFolder,sentinel).ok);
 firstFolder.records.front().savedCopy.reset();
 CHECK(folderStore.save(emptyFolder,firstFolder,folderPrepared).ok);
 auto skippedPreparation=verified(folderPrepared);
 skippedPreparation.records.front().savedCopy=copyId;
 CHECK(!folderStore.save(folderPrepared,skippedPreparation,sentinel).ok);
 auto withCopy=folderPrepared.ledger;
 ++withCopy.generation;withCopy.records.front().savedCopy=copyId;
 CHECK(folderStore.save(folderPrepared,withCopy,copyPrepared).ok&&copyPrepared.ledger.records.front().savedCopy==copyId);
 auto swappedCopy=copyPrepared.ledger;
 ++swappedCopy.generation;swappedCopy.records.front().savedCopy->id[0]^=1;
 CHECK(!folderStore.save(copyPrepared,swappedCopy,sentinel).ok);
 swappedCopy.records.front().savedCopy.reset();
 CHECK(!folderStore.save(copyPrepared,swappedCopy,sentinel).ok);
 auto appliedFolder=verified(copyPrepared);
 StoreSnapshot folderApplied,undoPrepared,restorePrepared;
 CHECK(folderStore.save(copyPrepared,appliedFolder,folderApplied).ok);
 auto undoFolder=folderApplied.ledger;
 ++undoFolder.generation;undoFolder.records.front().stage=Stage::UndoPrepared;
 undoFolder.records.front().restoredCopy=FileIdentity{otherVolume,{9}};
 CHECK(!folderStore.save(folderApplied,undoFolder,sentinel).ok);
 undoFolder.records.front().restoredCopy.reset();
 CHECK(folderStore.save(folderApplied,undoFolder,undoPrepared).ok);
 ++undoFolder.generation;undoFolder.records.front().restoredCopy=FileIdentity{otherVolume,{9}};
 CHECK(folderStore.save(undoPrepared,undoFolder,restorePrepared).ok);
 CHECK(folderStore.load(reloaded).ok&&reloaded.ledger.records.front().restoredCopy==undoFolder.records.front().restoredCopy);
 ++undoFolder.generation;undoFolder.records.front().restoredCopy->id[0]^=1;
 CHECK(!folderStore.save(restorePrepared,undoFolder,sentinel).ok);
 CHECK(copy.close().ok&&DeleteFileW(stash.c_str()));
 std::printf("PASS recovery store %u checks; private fixture retained\n",checks);return 0;}
