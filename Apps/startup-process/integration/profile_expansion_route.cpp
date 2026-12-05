#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "profile_expansion.hpp"
#include "../process-ui/environment_route.hpp"
namespace startup_owner {
Expansion nativeProfileExpansion(const startup_core::RegistryId& source,const std::wstring& command,const startup_registry::Cancel& cancel){using startup_core::State;if(cancel&&cancel())return {State::Stale,ERROR_CANCELLED,{}};SYSTEM_INFO info{};GetNativeSystemInfo(&info);
#if defined(_M_ARM64)
 const WORD own=PROCESSOR_ARCHITECTURE_ARM64;
#elif defined(_M_X64)
 const WORD own=PROCESSOR_ARCHITECTURE_AMD64;
#else
 const WORD own=PROCESSOR_ARCHITECTURE_INTEL;
#endif
 if(info.wProcessorArchitecture==own){auto expanded=profileExpansion(source,command);if(cancel&&cancel())return {State::Stale,ERROR_CANCELLED,{}};return expanded;}
#if defined(_M_ARM64)
 return {State::Unsupported,ERROR_EXE_MACHINE_TYPE_MISMATCH,{}};
#else
 const auto data=processes_ui::routedProfileExpansion(command,cancel);if(data.state==processes_ui::Knowledge::Known)return {State::Known,0,startup_ui::wide(data.values.command)};const auto state=data.state==processes_ui::Knowledge::Denied?State::Denied:data.state==processes_ui::Knowledge::Unsupported?State::Unsupported:data.state==processes_ui::Knowledge::Stale?State::Stale:State::Failed;return {state,data.error,{}};
#endif
}
}
