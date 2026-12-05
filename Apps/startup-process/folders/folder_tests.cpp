#include "folder_fixture.hpp"
#include "startup_folders.cpp"
#include <cstdio>
using namespace startup_folders;
using namespace folder_fixture;
static void clean(){assert(f.handles.empty()&&f.allocations.empty());}
int main(){
 reset();auto result=enumerate(Scope::User);assert(result.state==State::Known&&result.entries.size()==1&&result.entries[0].rawComplete);assert(std::get<startup_core::FolderState>(result.entries[0].snapshot.raw).content==f.bytes&&!std::get<startup_core::FolderState>(result.entries[0].snapshot.raw).restoreScopeProved);const auto id=std::get<startup_core::FolderId>(result.entries[0].snapshot.id);assert(result.entries[0].metadata.ownerGroupDacl.size()==20&&result.entries[0].metadata.streamsComplete&&!result.entries[0].metadata.securityComplete);clean();
 reset();result=enumerate(Scope::Common);assert(result.state==State::Known&&std::get<startup_core::FolderId>(result.entries[0].snapshot.id).common);clean();
 reset();result=inspect(id);assert(result.state==State::Known&&result.entries.size()==1);clean();
 reset();auto stale=id;stale.fileLow++;f.fail="security";result=inspect(stale);assert(result.state==State::Stale&&result.entries[0].snapshot.state==State::Stale&&result.error.code==ERROR_REVISION_MISMATCH);clean();
 for(const auto name:{"known","create.root","create.file","info.id","info.basic","info.standard","find.first","find.next","read","security","security.control","stream.first","stream.next","close","find.close","local.free"}){reset();f.fail=name;result=enumerate(Scope::User);assert(result.state!=State::Known&&result.state!=State::Empty&&(result.error.code||result.cleanupError));clean();}
 reset();f.names.clear();result=enumerate(Scope::User);assert(result.state==State::Empty&&!result.error.code&&result.entries.empty());clean();
 reset();f.zeroRead=true;result=enumerate(Scope::User);assert(result.state==State::Partial&&!result.entries[0].rawComplete&&result.entries[0].error.code==ERROR_HANDLE_EOF);clean();
 for(DWORD bit:{FILE_ATTRIBUTE_REPARSE_POINT,FILE_ATTRIBUTE_DIRECTORY,FILE_ATTRIBUTE_ENCRYPTED,FILE_ATTRIBUTE_COMPRESSED,FILE_ATTRIBUTE_SPARSE_FILE,FILE_ATTRIBUTE_OFFLINE}){reset();f.fileAttributes=bit;result=enumerate(Scope::User);assert(result.state==State::Partial&&result.entries[0].snapshot.state==State::Unsupported&&!result.entries[0].rawComplete&&f.calls["read"]==0);clean();}
 reset();f.rootAttributes|=FILE_ATTRIBUTE_REPARSE_POINT;result=enumerate(Scope::User);assert(result.state==State::Unsupported&&result.entries.empty());clean();
 reset();f.size=maxFileBytes+1;result=enumerate(Scope::User);assert(result.state==State::Partial&&result.entries[0].error.code==ERROR_FILE_TOO_LARGE&&f.calls["read"]==0);clean();
 reset();f.links=2;result=enumerate(Scope::User);assert(result.entries[0].restoreReason.find(u"Multiple")!=std::u16string::npos&&!std::get<startup_core::FolderState>(result.entries[0].snapshot.raw).restoreScopeProved);clean();
 reset();f.streamCount=2;result=enumerate(Scope::User);assert(result.entries[0].metadata.hasNamedStreams&&result.entries[0].metadata.streamsComplete&&result.entries[0].restoreReason.find(u"Named streams")!=std::u16string::npos);clean();
 reset();f.streamCount=maxStreams+1;result=enumerate(Scope::User);assert(result.state==State::Partial&&result.entries[0].metadata.streamError.code==ERROR_MORE_DATA);clean();
 reset();f.invalidSecurity=true;result=enumerate(Scope::User);assert(result.state==State::Partial&&result.entries[0].metadata.securityError.code==ERROR_INVALID_SECURITY_DESCR);clean();
 reset();f.absoluteSecurity=true;result=enumerate(Scope::User);assert(result.state==State::Partial&&result.entries[0].metadata.securityError.code==ERROR_BAD_DESCRIPTOR_FORMAT&&result.entries[0].metadata.ownerGroupDacl.empty());clean();
 reset();f.securityOversize=true;result=enumerate(Scope::User);assert(result.state==State::Partial&&result.entries[0].metadata.securityError.code==ERROR_FILE_TOO_LARGE);clean();
 for(unsigned change=0;change<4;++change){reset();f.changedRoot=change==0;f.changedFile=change==1;f.replacedRoot=change==2;f.replacedFile=change==3;result=enumerate(Scope::User);assert(result.state==State::Stale&&result.entries[0].snapshot.state==State::Stale);clean();}
 reset();f.names={L"fixture.lnk",L"FIXTURE.LNK"};result=enumerate(Scope::User);assert(result.state==State::Stale&&result.error.code==ERROR_DUP_NAME);clean();
 reset();f.path=L"relative";result=enumerate(Scope::User);assert(result.state==State::Failed&&result.error.code==ERROR_INVALID_DATA&&f.calls["create.root"]==0);clean();
 reset();result=enumerate(Scope::User,[]{return true;});assert(result.cancelled&&result.error.code==ERROR_CANCELLED&&f.calls.empty());clean();
 reset();result=enumerate(Scope::User,[]()->bool{throw 42;});assert(result.state==State::Failed&&result.error.code==ERROR_UNHANDLED_EXCEPTION);clean();
 reset();auto wrong=id;wrong.machine=u"other";result=inspect(wrong);assert(result.error.code==ERROR_INVALID_PARAMETER&&f.calls["create.root"]==0);clean();
 reset();f.names={L"CON"};result=enumerate(Scope::User);assert(result.error.code==ERROR_INVALID_NAME&&f.calls["create.file"]==0);clean();
 reset();f.size=maxFileBytes;f.names.assign(10,L"fixture.lnk");result=enumerate(Scope::User);std::size_t retained=0;for(const auto& e:result.entries)retained+=std::get<startup_core::FolderState>(e.snapshot.raw).content.capacity();assert(retained<=maxTotalBytes);clean();
 puts("PASS Startup folder query-only provider: raw bytes, identity, metadata refusal, bounds/errors/cancellation and cleanup; no host folder access");
}
