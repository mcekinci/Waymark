#pragma once
#include "startup_services.hpp"
#include "../recovery/recovery_writer.hpp"

namespace startup_services {
enum class RecoveryAction {Apply, Restore, Recheck};
StartupResult changeService(startup_recovery::WriterLease&,RecoveryAction,const startup_recovery::Id&,
 std::uint64_t time,const startup_core::ReviewPlan* request,const Authorize&,
 const std::function<bool()>& commit,const Cancel& cancel={});
}
