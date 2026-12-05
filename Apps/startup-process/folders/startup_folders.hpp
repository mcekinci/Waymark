#pragma once
#include "../startup_core.hpp"
#include <functional>
namespace startup_folders {
using startup_core::State;
enum class Scope {User,Common};
enum class ErrorKind {Win32,HResult};
struct Error {std::uint32_t code=0;ErrorKind kind=ErrorKind::Win32;};
using Cancel=std::function<bool()>;
struct Metadata {std::uint32_t attributes=0,links=0;std::int64_t creation=0,access=0,write=0,change=0;std::uint64_t size=0;startup_core::Bytes ownerGroupDacl;bool securityComplete=false,streamsComplete=false,hasNamedStreams=false;Error securityError,streamError;};
struct Entry {startup_core::Snapshot snapshot;Metadata metadata;bool rawComplete=false,identityComplete=false;Error error;std::u16string restoreReason=u"Restore implementation and complete metadata preservation are not proved";};
struct Result {Scope scope=Scope::User;State state=State::Pending;Error error;std::uint32_t cleanupError=0;bool cancelled=false;std::u16string sourcePath;std::vector<Entry> entries;};
constexpr std::size_t maxFileBytes=4*1024*1024,maxTotalBytes=16*1024*1024,maxEntries=4096,maxSecurityBytes=1024*1024,maxStreams=128,maxPathChars=32767;
// Production resolves only the Windows per-user/common Startup known folders.
// No arbitrary-source path overload, target following, execution or mutation.
Result enumerate(Scope scope,const Cancel& cancel={});
Result inspect(const startup_core::FolderId& identity,const Cancel& cancel={});
std::u16string knownPath(Scope scope);
// Caller pins the ancestry and retains a handle that excludes writers and deletion.
Result inspectPinned(void* file,const std::wstring& path,Scope scope,const Cancel& cancel={});
}
