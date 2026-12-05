#include "profile_expansion.hpp"
#include <cassert>
#include <iostream>
int main(){const startup_core::RegistryId source{};for(const auto name:{L"%ProgramFiles%",L"%ProgramW6432%",L"%SystemRoot%"}){const auto expanded=startup_owner::nativeProfileExpansion(source,name);assert(expanded.state==startup_core::State::Known);std::wcout<<name<<L"="<<expanded.value<<L"\n";}return 0;}
