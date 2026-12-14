#pragma once
// One CSV line per operation in Waymark-activity-log.csv (Waymark-bench-log.csv before 0.9.2), in the folder the technician keeps images or reports in. WayDisk and
// Windows Recovery write the same columns, so a bench session reads as one log in Excel.
#include <windows.h>
#include <algorithm>
#include <cwchar>
#include <initializer_list>
#include <string>
#include <vector>
#include "legacy_registry.hpp"
#include "portable_settings.hpp"
#include "waymark_local.hpp"
namespace bench_log {
// Shared bench state: the folder of the last bench log, which Preferences shows as Report folder. Since 0.9.8.5 it is in
// %LOCALAPPDATA%\Waymark\settings.ini ([BenchLog] Folder); until 0.9.8 it was under HKCU\<key()>\BenchLog. Tests use their own file and key.
inline std::wstring&settingsFile(){static std::wstring f=waymark_local::settingsFile();return f;}
inline std::wstring&key(){static std::wstring k=L"Software\\Waymark";return k;}
inline bool readText(const wchar_t*sub,const wchar_t*name,std::wstring&out){wchar_t v[512]{};DWORD n=sizeof(v);if(RegGetValueW(HKEY_CURRENT_USER,(key()+L"\\"+sub).c_str(),name,RRF_RT_REG_SZ,nullptr,v,&n)!=ERROR_SUCCESS)return false;out=v;return true;}
inline std::wstring readText(const wchar_t*sub,const wchar_t*name){std::wstring out;readText(sub,name,out);return out;}
// Before 0.9.2 the log was Waymark-bench-log.csv. It is renamed in place the first time Waymark finds it, so the history continues.
inline void adoptOldLog(const std::wstring&folder){if(folder.empty())return;const auto base=folder+(folder.back()==L'\\'?L"":L"\\");const auto now=base+L"Waymark-activity-log.csv",old=base+L"Waymark-bench-log.csv";
 if(GetFileAttributesW(now.c_str())==INVALID_FILE_ATTRIBUTES&&GetFileAttributesW(old.c_str())!=INVALID_FILE_ATTRIBUTES)MoveFileExW(old.c_str(),now.c_str(),MOVEFILE_WRITE_THROUGH);}
// Reading never renames: the old name is read as it is and adopted only when a tool next appends a row.
inline std::wstring lastFolder();
inline std::wstring lastLog(){const auto folder=lastFolder();if(folder.empty())return L"";const auto base=folder+(folder.back()==L'\\'?L"":L"\\");
 for(auto name:{L"Waymark-activity-log.csv",L"Waymark-bench-log.csv"}){const auto path=base+name;if(GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES)return path;}return L"";}
constexpr const wchar_t*header=L"Date,Operation,Image,Source serial,Disk size,SHA-256,Result";
template<class Fields> inline std::wstring csvLine(const Fields&fields){std::wstring out;bool first=true;for(auto v:fields){if(!first)out+=L',';first=false;const bool quote=v.find_first_of(L",\"\r\n\t")!=std::wstring::npos;for(size_t at=0;(at=v.find(L'"',at))!=std::wstring::npos;at+=2)v.insert(at,1,L'"');out+=quote?L"\""+v+L"\"":v;}return out;}
inline std::wstring line(std::initializer_list<std::wstring> fields){return csvLine(fields);}
inline std::wstring line(const std::vector<std::wstring>&fields){return csvLine(fields);}
inline std::wstring now(){SYSTEMTIME t{};GetLocalTime(&t);wchar_t b[32];swprintf_s(b,L"%04u-%02u-%02u %02u:%02u:%02u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond);return b;}
enum class FolderSave { Saved, Unchanged, Unverified };
inline std::wstring savedFolder(){return portable_settings::read(settingsFile(),L"BenchLog",L"Folder").value_or(L"");}
inline FolderSave writeFolder(std::wstring f){
 while(f.size()>3&&f.back()==L'\\')f.pop_back();
 portable_settings::Lock lock;
 if(lock.error||!portable_settings::write(settingsFile(),L"BenchLog",L"Folder",f.c_str()))return FolderSave::Unchanged;
 return portable_settings::read(settingsFile(),L"BenchLog",L"Folder")==f?FolderSave::Saved:FolderSave::Unverified;
}
// The file wins; an old HKCU folder is moved there once, then deleted from the registry.
inline std::wstring lastFolder(){
 if(auto folder=savedFolder();!folder.empty())return folder;
 std::wstring old;
 if(!readText(L"BenchLog",L"Folder",old)||old.empty())return L"";
 if(writeFolder(old)==FolderSave::Saved)legacy_registry::forget(key()+L"\\BenchLog",L"Folder");
 return old;
}
inline bool rememberFolder(const std::wstring& f){return writeFolder(f)==FolderSave::Saved;}
// The log folder comes from HKCU (a user can edit it, and the tools may run elevated), so the folder and the log file are checked before anything is written: neither may be a link
// (junction or symlink), and each real path must equal its long path (no link, subst or mapped drive on the way). A failed check means no log row, never a failed job.
inline std::wstring finalPathOf(HANDLE h){std::wstring b(512,L'\0');DWORD n=GetFinalPathNameByHandleW(h,b.data(),DWORD(b.size()),VOLUME_NAME_DOS|FILE_NAME_NORMALIZED);if(n>=b.size()){b.resize(n+1);n=GetFinalPathNameByHandleW(h,b.data(),DWORD(b.size()),VOLUME_NAME_DOS|FILE_NAME_NORMALIZED);}if(!n||n>=b.size())return L"";b.resize(n);
 if(b.compare(0,8,L"\\\\?\\UNC\\")==0)b=L"\\"+b.substr(7);else if(b.compare(0,4,L"\\\\?\\")==0)b=b.substr(4);while(b.size()>3&&b.back()==L'\\')b.pop_back();return b;}
inline std::wstring longPathOf(const std::wstring&p){std::wstring b(512,L'\0');DWORD n=GetLongPathNameW(p.c_str(),b.data(),DWORD(b.size()));if(n>=b.size()){b.resize(n+1);n=GetLongPathNameW(p.c_str(),b.data(),DWORD(b.size()));}if(!n||n>=b.size())return L"";b.resize(n);while(b.size()>3&&b.back()==L'\\')b.pop_back();return b;}
inline bool plainHandle(HANDLE h,const std::wstring&expected){BY_HANDLE_FILE_INFORMATION bi{};if(!GetFileInformationByHandle(h,&bi)||(bi.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;const auto fin=finalPathOf(h);return !fin.empty()&&!expected.empty()&&_wcsicmp(fin.c_str(),expected.c_str())==0;}
inline bool plainFolder(const std::wstring&folder){HANDLE h=CreateFileW(folder.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);if(h==INVALID_HANDLE_VALUE)return false;const bool ok=plainHandle(h,longPathOf(folder));CloseHandle(h);return ok;}
inline bool append(const std::wstring&folder,std::initializer_list<std::wstring> fields){if(folder.empty()||!plainFolder(folder))return false;adoptOldLog(folder);const auto path=folder+(folder.back()==L'\\'?L"":L"\\")+L"Waymark-activity-log.csv";const bool fresh=GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES;
 const auto text=(fresh?std::wstring(header)+L"\r\n":L"")+line(fields)+L"\r\n";HANDLE h=CreateFileW(path.c_str(),FILE_APPEND_DATA|FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);if(h==INVALID_HANDLE_VALUE)return false;
 const auto longFolder=longPathOf(folder);if(longFolder.empty()||!plainHandle(h,longFolder+(longFolder.back()==L'\\'?L"":L"\\")+L"Waymark-activity-log.csv")){CloseHandle(h);return false;}
 const int n=WideCharToMultiByte(CP_UTF8,0,text.c_str(),int(text.size()),nullptr,0,nullptr,nullptr);std::string data(size_t(n),'\0');WideCharToMultiByte(CP_UTF8,0,text.c_str(),int(text.size()),data.data(),n,nullptr,nullptr);DWORD wrote=0;const bool ok=WriteFile(h,data.data(),DWORD(n),&wrote,nullptr)&&wrote==DWORD(n);CloseHandle(h);
 if(ok)rememberFolder(folder);return ok;}
// Appends one row to the log in the last bench folder; no bench folder chosen yet: nothing to append to. Shared by the cores that log a run.
inline void appendToLast(std::initializer_list<std::wstring> fields){const auto folder=lastFolder();if(!folder.empty())append(folder,fields);}
// CSV text parsed into rows: header skipped, every row padded to the header's 7 columns, newest first.
inline std::vector<std::vector<std::wstring>> rows(const std::wstring&text){std::vector<std::vector<std::wstring>> out;std::vector<std::wstring> row;std::wstring cell;bool quoted=false,any=false;
 auto endRow=[&]{if(any||!cell.empty()||!row.empty()){row.push_back(cell);row.resize(std::max<size_t>(row.size(),7));out.push_back(row);}row.clear();cell.clear();any=false;};
 for(size_t i=0;i<text.size();++i){const wchar_t c=text[i];
  if(quoted){if(c==L'"'&&i+1<text.size()&&text[i+1]==L'"'){cell+=L'"';++i;}else if(c==L'"')quoted=false;else cell+=c;continue;}
  if(c==L'"'){quoted=true;any=true;}else if(c==L','){row.push_back(cell);cell.clear();any=true;}else if(c==L'\n')endRow();else if(c!=L'\r')cell+=c;}
 endRow();if(!out.empty()&&out[0][0]==L"Date"&&out[0][1]==L"Operation")out.erase(out.begin());std::reverse(out.begin(),out.end());return out;}
}
