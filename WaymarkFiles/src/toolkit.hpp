#pragma once
#include "tools.hpp"
// Opens another Waymark program from WayFile: a second WayFile window, Waymark Home or Processes.
enum class SuiteApp { Files, Home, Processes };
bool WaymarkHomeAvailable();
bool LaunchSuiteApplication(HWND owner,SuiteApp target);

