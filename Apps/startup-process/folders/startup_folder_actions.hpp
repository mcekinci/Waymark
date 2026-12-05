#pragma once
#include "startup_folders.hpp"
#include "../recovery/recovery_writer.hpp"

namespace startup_folders {
enum class Change {Disable, Restore, Recheck};
enum class ChangeOutcome {Refused, Cancelled, Conflict, Recorded, Moved, Unverified};
struct ChangeResult {
    ChangeOutcome outcome=ChangeOutcome::Refused;
    DWORD error=0;
    const char* detail=nullptr;
};

// The writer must hold the exact reviewed ledger. The request is used only for a new Disable.
ChangeResult changeEntry(startup_recovery::WriterLease& writer, Change change,
    const startup_recovery::Id& token, std::uint64_t time,
    const startup_core::ReviewPlan* request, const Cancel& cancelled={},
    const std::function<bool()>& beginCommit={});
bool eligibleForMove(const Entry& entry);
bool canResolveCopy(const startup_recovery::Record& record);
bool copySecurityAvailable();
// After checking identity and basic metadata, verify security and streams on the same pinned
// synchronous file handle. The handle needs READ_CONTROL and ACCESS_SYSTEM_SECURITY.
startup_recovery::Result verifyCopyMetadata(HANDLE file,const startup_core::FolderState& reviewed,
    const Cancel& cancelled={});
// The caller pins the staging parent outside Startup. Only the v1 observed metadata is verified here.
startup_recovery::Result prepareRestoreCopy(const std::wstring& path,const startup_core::FolderState& reviewed,
    startup_recovery::storage::Security& security,startup_recovery::storage::Handle& output,
    startup_recovery::FileIdentity& identity,const Cancel& cancelled={},bool fullSecurity=false);
}
