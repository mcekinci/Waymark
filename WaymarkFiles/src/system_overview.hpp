#pragma once
#include <windows.h>
#ifdef WAYMARK_SYSTEM_OVERVIEW
void ShowSystemOverview(HINSTANCE instance,HWND owner);
bool TestNativeSystemOverview();
bool TestWebcamDetection();
bool TestProductionReport();
bool RouteSystemOverviewMessage(MSG& message);
bool SystemOverviewOpen();
#else
inline bool RouteSystemOverviewMessage(MSG&) { return false; }
#endif
