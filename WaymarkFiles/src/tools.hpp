#pragma once
#include "shell_integration.hpp"
enum class ToolMode { Search, Streams, Profiles, Shadows, History, Delete, Compare, Checksums };
struct ToolAction {
    ShellPaths files;
    wchar_t* destination;
    wchar_t* navigate;
    unsigned historyId;
    Job* copyJob; // Compare folders: reviewed transfer with explicit relative destinations
};
// confirmed: a Delete the technician already confirmed in WayFile; it starts at once in a small progress window and closes when done.
ToolAction ShowToolkit(HWND owner,ToolMode mode,const wchar_t* source,const wchar_t* destination,const ShellPaths* selection=nullptr,bool confirmed=false);
void FreeToolAction(ToolAction& action);
void RememberCompletedJob(const Job* job);
Job* RepeatCompletedJob(unsigned id);
void FreeCompletedJobs();
bool TestToolOperations(const wchar_t* root);
bool TestCompareCopy(const wchar_t* root);
bool IsShadowPath(const wchar_t* path);


Job* PrepareFileJob(const ShellPaths& files,const wchar_t* destination,bool moving,bool verify,int policy,const wchar_t* relativeRoot=nullptr);
unsigned CompletedJobCount();
bool TestToolLayouts();
