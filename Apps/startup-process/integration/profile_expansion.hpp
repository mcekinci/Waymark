#pragma once
#include "../registry/startup_registry.hpp"
#include <windows.h>
namespace startup_owner {
struct Expansion {startup_core::State state=startup_core::State::Pending;DWORD error=0;std::wstring value;};
Expansion nativeProfileExpansion(const startup_core::RegistryId&,const std::wstring&,const startup_registry::Cancel& cancel={});
Expansion profileExpansion(const startup_core::RegistryId&,const std::wstring&);
}
