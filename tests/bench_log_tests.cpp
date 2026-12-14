// Bench log CSV rows: text written by bench_log::line is parsed back exactly. Private temp files only.
#include "../src/bench_log.hpp"
#include <cassert>
#include <cstdio>
int wmain(){
 const std::wstring tricky=L"Disk 2, \"system\"\r\nsecond line";
 const auto text=std::wstring(bench_log::header)+L"\r\n"+bench_log::line({L"2026-11-03 09:00:00",L"Capture disk",L"a.wimg",L"",L"",L"",L"done"})+L"\r\n"+bench_log::line({L"2026-11-03 10:00:00",L"Registry restore",tricky,L"",L"",L"",L"failed"})+L"\r\n";
 auto rows=bench_log::rows(text);
 assert(rows.size()==2&&"the header is not a row");
 assert(rows[0][0]==L"2026-11-03 10:00:00"&&rows[0][2]==tricky&&rows[0][6]==L"failed"&&"newest first; quotes, commas and line breaks survive");
 assert(rows[1][1]==L"Capture disk"&&rows[1].size()==7);
 assert(bench_log::rows(L"").empty()&&bench_log::rows(std::wstring(bench_log::header)+L"\r\n").empty());
 auto ragged=bench_log::rows(std::wstring(bench_log::header)+L"\nonly,two\n\"unterminated,quote\n");assert(ragged.size()==2&&ragged[1].size()==7&&ragged[1][1]==L"two"&&"short rows are padded; a broken quote ends at the file end");
 wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);const std::wstring folder=std::wstring(temp)+L"waymark-benchlog-"+std::to_wstring(GetCurrentProcessId());CreateDirectoryW(folder.c_str(),nullptr);
 DeleteFileW((folder+L"\\Waymark-activity-log.csv").c_str());RemoveDirectoryW(folder.c_str());
 {// the log folder comes from HKCU: a plain folder is written, a folder that is a junction is never followed (no row, no file created behind the link)
  bench_log::key()=L"Software\\WaymarkTest-benchlog-"+std::to_wstring(GetCurrentProcessId());
  bench_log::settingsFile()=folder+L"-settings.ini";DeleteFileW(bench_log::settingsFile().c_str());
  const std::wstring real=folder+L"-real",link=folder+L"-link",csv=real+L"\\Waymark-activity-log.csv";CreateDirectoryW(real.c_str(),nullptr);
  assert(bench_log::append(real,{L"2026-11-05 09:00:00",L"Windows Fixes",L"Fix",L"",L"",L"",L"done"})&&GetFileAttributesW(csv.c_str())!=INVALID_FILE_ATTRIBUTES&&"a plain folder is written");
  DeleteFileW(csv.c_str());std::wstring cmd=L"cmd.exe /c mklink /J \""+link+L"\" \""+real+L"\" >nul";STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
  if(CreateProcessW(nullptr,cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)){WaitForSingleObject(pi.hProcess,10000);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);}
  assert(GetFileAttributesW(link.c_str())!=INVALID_FILE_ATTRIBUTES&&"the junction was made");
  assert(!bench_log::append(link,{L"2026-11-05 09:00:00",L"Windows Fixes",L"Fix",L"",L"",L"",L"done"})&&GetFileAttributesW(csv.c_str())==INVALID_FILE_ATTRIBUTES&&"a junction folder is skipped and nothing is created behind it");
  bench_log::appendToLast({L"a",L"b",L"c",L"",L"",L"",L"d"}); // no folder remembered: a quiet no-op
  assert(bench_log::lastFolder()==real&&"the folder of the last row is kept in the settings file");
  // An HKCU folder from 0.9.8 or earlier moves to the settings file once and leaves the registry.
  DeleteFileW(bench_log::settingsFile().c_str());const auto old=bench_log::key()+L"\\BenchLog";
  assert(RegSetKeyValueW(HKEY_CURRENT_USER,old.c_str(),L"Folder",REG_SZ,real.c_str(),DWORD((real.size()+1)*sizeof(wchar_t)))==ERROR_SUCCESS);
  assert(bench_log::lastFolder()==real&&bench_log::savedFolder()==real&&"the old folder is moved to the settings file");
  HKEY gone=nullptr;assert(RegOpenKeyExW(HKEY_CURRENT_USER,bench_log::key().c_str(),0,KEY_READ,&gone)==ERROR_FILE_NOT_FOUND&&"the emptied registry key is removed");
  RemoveDirectoryW(link.c_str());RemoveDirectoryW(real.c_str());RegDeleteTreeW(HKEY_CURRENT_USER,bench_log::key().c_str());DeleteFileW(bench_log::settingsFile().c_str());}
 puts("PASS bench log rows parse newest first with quotes, commas, line breaks and ragged rows");return 0;}
