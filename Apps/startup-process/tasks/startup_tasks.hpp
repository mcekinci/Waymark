#pragma once
#include "../startup_core.hpp"
#include <functional>
namespace startup_tasks {
using startup_core::State;using Cancel=std::function<bool()>;
enum class ErrorKind {HResult,NtStatus};
struct Error {std::uint32_t code=0;ErrorKind kind=ErrorKind::HResult;};
struct Principal {std::u16string id,user,group;std::int32_t logonType=0,runLevel=0;};
struct Trigger {std::int32_t type=0;std::u16string id,start,end,logonUser;bool enabled=false;};
struct Action {std::int32_t type=0;std::u16string id,path,arguments,workingDirectory,classId,data;};
struct Entry {startup_core::Snapshot snapshot;Principal principal;std::vector<Trigger> triggers;std::vector<Action> actions;bool rawComplete=false,hasLogonTrigger=false;Error error;};
struct Issue {std::u16string folder;Error error;};
struct Result {State state=State::Pending;Error error;bool cancelled=false;std::size_t foldersVisited=0,tasksVisited=0;std::vector<Entry> entries;std::vector<Issue> issues;};
constexpr std::size_t maxTasks=4096,maxFolders=1024,maxDepth=32,maxXmlChars=1024*1024,maxTotalXmlChars=8*1024*1024,maxFieldChars=65536,maxPathChars=32767,maxTriggers=256,maxActions=64;
// Local query-only COM; requires its own worker thread. No credentials/mutations.
Result enumerate(const Cancel& cancel={});
Result inspect(const startup_core::TaskId& identity,const Cancel& cancel={});
enum class ToggleOutcome {Refused, Cancelled, Conflict, Unchanged, Verified, Unverified};
struct ToggleResult {
 ToggleOutcome outcome=ToggleOutcome::Refused;
 Error error;
 bool attempted=false;
 std::optional<startup_core::Snapshot> observed;
};
// Prepare durable recovery and authorize the write in beforeWrite. The provider
// reopens and compares the registration again after that callback returns.
ToggleResult toggle(const startup_core::Snapshot& reviewed,bool enable,
 const std::function<bool()>& beforeWrite,const Cancel& cancel={});
ToggleResult inspectToggle(const startup_core::Snapshot& reviewed,bool enable,const Cancel& cancel={});
}
