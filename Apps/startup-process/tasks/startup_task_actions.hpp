#pragma once
#include "startup_tasks.hpp"
#include "../recovery/recovery_writer.hpp"

namespace startup_tasks {
enum class RecoveryAction {Apply, Restore, Recheck};
// The caller owns the reviewed writer lease and confirms the exact record or plan.
ToggleResult changeTask(startup_recovery::WriterLease& writer,RecoveryAction action,
 const startup_recovery::Id& token,std::uint64_t time,const startup_core::ReviewPlan* request,
 const Cancel& cancel={},const std::function<bool()>& commit={});
}
