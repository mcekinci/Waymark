#pragma once
#include "waymark.hpp"
#include "session_codec.hpp"
enum class SessionLoad { Missing, Loaded, Invalid, Unavailable };
SessionLoad LoadWorkspace(SavedSession& session);
bool SaveWorkspace(const SavedSession& session);
bool WorkspaceVolumeReadOnly();
char16_t* ToSessionText(const wchar_t* text);
wchar_t* FromSessionText(const char16_t* text);
