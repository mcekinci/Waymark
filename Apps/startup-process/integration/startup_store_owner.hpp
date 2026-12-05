#pragma once
#include "startup_history.hpp"
#include "../registry-actions/startup_registry_actions.hpp"
namespace startup_owner {
using startup_recovery::Scope;
bool machineGuid(const std::wstring&);
startup_recovery::Result context(Scope,const startup_core::Bytes& trustedSid,const std::wstring& trustedMachineGuid,const std::wstring& knownFolder,startup_registry_actions::Context&);
startup_recovery::Result resolve(Scope,startup_registry_actions::Context&);
startup_sources::History history(const startup_registry_actions::Context&,const startup_registry::Cancel& cancel={});
startup_sources::History history(Scope,const startup_registry::Cancel& cancel={});
}
