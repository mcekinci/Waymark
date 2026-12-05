#pragma once
#include "process_environment.hpp"
namespace processes_ui {
EnvironmentData routedProfileExpansion(const std::wstring&,const std::function<bool()>& cancel={});
EnvironmentData routedEnvironment(Identity,const std::shared_ptr<Operation>&);
}
