#pragma once
#include <windows.h>
#include <string>
#include <vector>
#pragma comment(lib,"version.lib")
// A file's own version resource, read as data (never run). GetFileVersionInfo reports 6.2 for Windows files to programs
// without a Windows 10 manifest; this block keeps the real numbers. Query it with VerQueryValueW.
inline std::vector<BYTE> fileVersionBlock(const std::wstring& path){
 std::vector<BYTE> block;
 const HMODULE file=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE);if(!file)return block;
 if(const HRSRC found=FindResourceW(file,MAKEINTRESOURCEW(VS_VERSION_INFO),MAKEINTRESOURCEW(16)))if(const HGLOBAL loaded=LoadResource(file,found))
  if(const auto* bytes=static_cast<const BYTE*>(LockResource(loaded)))block.assign(bytes,bytes+SizeofResource(file,found));
 FreeLibrary(file);return block;}
