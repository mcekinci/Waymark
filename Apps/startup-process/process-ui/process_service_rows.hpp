#pragma once
#include "controller.hpp"
#include "../services/startup_services.hpp"
namespace processes_ui {
inline Knowledge serviceKnowledge(startup_core::State state){switch(state){case startup_core::State::Known:case startup_core::State::Empty:return Knowledge::Known;case startup_core::State::Pending:return Knowledge::Pending;case startup_core::State::Denied:return Knowledge::Denied;case startup_core::State::Unsupported:return Knowledge::Unsupported;case startup_core::State::Stale:return Knowledge::Stale;default:return Knowledge::Failed;}}
inline const wchar_t* serviceStatus(std::uint32_t state){switch(state){case SERVICE_RUNNING:return L"Running";case SERVICE_STOPPED:return L"Stopped";case SERVICE_PAUSED:return L"Paused";case SERVICE_START_PENDING:return L"Starting";case SERVICE_STOP_PENDING:return L"Stopping";case SERVICE_PAUSE_PENDING:return L"Pausing";case SERVICE_CONTINUE_PENDING:return L"Resuming";default:return L"Unknown";}}
inline const wchar_t* serviceStart(std::uint32_t start){switch(start){case SERVICE_AUTO_START:return L"Automatic";case SERVICE_DEMAND_START:return L"Manual";case SERVICE_DISABLED:return L"Disabled";case SERVICE_BOOT_START:return L"Boot";case SERVICE_SYSTEM_START:return L"System";default:return L"Unknown";}}
inline PaneData serviceRows(Identity target,const startup_services::Result& result){PaneData out;out.target=target;out.pane=Pane::Services;out.error=result.error?result.error:result.cleanupError;out.source=L"Shared query-only local service reader";out.columns={L"Service key",L"Display name",L"Status",L"Start type",L"Command"};out.state=serviceKnowledge(result.state);out.limit=L"";
 if(!target.pid||!target.creation){out.state=Knowledge::Stale;out.error=ERROR_INVALID_PARAMETER;return out;}if(result.cancelled){out.state=Knowledge::Stale;out.error=ERROR_CANCELLED;out.limit=L"Reading services was cancelled; the list is incomplete.";return out;}
 std::size_t unknown=0;for(const auto& entry:result.entries){if(entry.status.state!=startup_core::State::Known){++unknown;continue;}if(entry.status.value.pid!=target.pid)continue;const auto id=std::get_if<startup_core::ServiceId>(&entry.snapshot.id);if(!id||!id->machine.empty()){out.rows.clear();out.state=Knowledge::Failed;out.error=ERROR_INVALID_DATA;return out;}
  const auto start=entry.startType.state==startup_core::State::Known?std::wstring(serviceStart(entry.startType.value))+(entry.startType.value==SERVICE_AUTO_START&&entry.delayedAuto.state==startup_core::State::Known&&entry.delayedAuto.value?L" (delayed)":L""):L"Unavailable";
  out.rows.push_back({{{startup_ui::wide(id->key),Knowledge::Known,0,false},{startup_ui::wide(entry.displayName.value),serviceKnowledge(entry.displayName.state),entry.displayName.error,false},{serviceStatus(entry.status.value.current),Knowledge::Known,0,false},{start,serviceKnowledge(entry.startType.state),entry.startType.error,false},{startup_ui::wide(entry.binaryPath.value),serviceKnowledge(entry.binaryPath.state),entry.binaryPath.error,entry.binaryPath.state==startup_core::State::Known}}, {}});
 }
 if(out.error&&out.state==Knowledge::Known)out.state=Knowledge::Failed;
 if(result.state==startup_core::State::Partial||unknown){out.state=Knowledge::Failed;if(!out.error)out.error=ERROR_MORE_DATA;out.limit+=L" The service list is partial: "+std::to_wstring(unknown)+L" services could not be matched to a process.";}else if(out.state==Knowledge::Known&&out.rows.empty())out.limit=L"This process hosts no services.";
 return out;
}
}
