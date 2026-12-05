#pragma once
#include "process_snapshot.hpp"
#include "../environment-layout-spike/environment_decode.hpp"
namespace processes_ui {
struct EnvironmentData {Knowledge state=Knowledge::Pending;DWORD error=0;std::wstring detail;std::uint64_t sampledMs=0;environment_spike::Values values;};
std::optional<USHORT> environmentMachine(HANDLE,DWORD&);
EnvironmentData collectEnvironment(HANDLE,Identity,const std::shared_ptr<Operation>&);
PaneData environmentPane(Identity,const EnvironmentData&);
}
