#pragma once
#include "waymark.hpp"
constexpr UINT WM_IMPORTED_FILES=WM_APP+16;
struct ShellPaths { unsigned count; wchar_t** paths; };
struct ImportedFiles { ShellPaths files; wchar_t* destination; };
void FreeShellPaths(ShellPaths& files);
void FreeImportedFiles(ImportedFiles* files);
// Resolves a screen point to an owned destination path; nullptr rejects the drop.
using DropDestination=wchar_t* (*)(POINT point);
using DropFeedback=void (*)(const wchar_t* destination);
bool StartShellIntegration(HWND owner,const HWND* targets,unsigned count,DropDestination resolve,DropFeedback feedback=nullptr);
void StopShellIntegration();
bool DragShellFiles(const ShellPaths& files);
bool CopyShellFiles(HWND owner,const ShellPaths& files,bool cut=false);
bool ReadShellClipboard(HWND owner,ShellPaths& files,bool* cut=nullptr,DWORD* sequence=nullptr);
void ClearShellClipboard(HWND owner,DWORD expectedSequence);
bool OpenShellFile(HWND owner,const wchar_t* path,bool properties=false);
HRESULT OpenShellWithFile(HWND owner,const wchar_t* path);
bool TestShellPaths();
