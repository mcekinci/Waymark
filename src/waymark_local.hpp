#pragma once
#include <windows.h>
#include <string>
#pragma comment(lib, "advapi32.lib")

namespace waymark_local {
inline std::wstring folder() {
 wchar_t local[32768]{};
 const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", local, _countof(local));
 if (count < 3 || count >= _countof(local) || local[1] != L':' || local[2] != L'\\') return {};
 std::wstring root(local, count);
 if (root.back() != L'\\') root += L'\\';
 root += L"Waymark";
 if (!CreateDirectoryW(root.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return {};
 const DWORD attrs = GetFileAttributesW(root.c_str());
 if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY) || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return {};
 return root;
}
// The one settings file every Waymark tool shares; empty when Local AppData is unusable.
inline std::wstring settingsFile() {
 const auto root = folder();
 return root.empty() ? root : root + L"\\settings.ini";
}
// Keep the same lock for clear, uninstall and read/merge/replace. Pin the directories
// against rename while working and never follow a junction into another store.
struct HealthFiles {
 std::wstring path;
 HANDLE root=INVALID_HANDLE_VALUE,dir=INVALID_HANDLE_VALUE,lock=INVALID_HANDLE_VALUE;
 HealthFiles()=default;
 HealthFiles(const HealthFiles&)=delete;
 static void close(HANDLE& h){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);h=INVALID_HANDLE_VALUE;}
 ~HealthFiles(){close(lock);close(dir);close(root);}
 static bool pin(HANDLE& h,const std::wstring& p,bool create){
  if(create&&!CreateDirectoryW(p.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
  h=CreateFileW(p.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
  BY_HANDLE_FILE_INFORMATION i{};
  return h!=INVALID_HANDLE_VALUE&&GetFileInformationByHandle(h,&i)&&(i.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)
         &&!(i.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT);
 }
 bool open(bool create){
  wchar_t local[32768]{};
  DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,_countof(local));
  if(n<3||n>=_countof(local)||local[1]!=L':'||local[2]!=L'\\')return false;
  path.assign(local,n);
  if(path.back()==L'\\')path.pop_back();
  for(size_t end=path.find(L'\\',3);;end=path.find(L'\\',end+1)){
   auto part=path.substr(0,end);
   auto a=GetFileAttributesW(part.c_str());
   if(a==INVALID_FILE_ATTRIBUTES||(a&FILE_ATTRIBUTE_REPARSE_POINT))return false;
   if(end==path.npos)break;
  }
  path+=L"\\Waymark";
  if(!pin(root,path,create))return false;
  path+=L"\\DriveHealth";
  if(!pin(dir,path,create))return false;
  for(int i=0;i<25;++i){
   lock=CreateFileW((path+L"\\history.lock").c_str(),DELETE,0,nullptr,CREATE_NEW,
                    FILE_FLAG_DELETE_ON_CLOSE|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
   if(lock!=INVALID_HANDLE_VALUE)return true;
   if(GetLastError()!=ERROR_FILE_EXISTS&&GetLastError()!=ERROR_ACCESS_DENIED)return false;
   Sleep(10);
  }
  return false;
 }
 std::wstring file(bool temp=false)const{return path+(temp?L"\\history-v1.tmp":L"\\history-v1.dat");}
 static bool removeFile(const std::wstring& p){
  auto a=GetFileAttributesW(p.c_str());
  if(a==INVALID_FILE_ATTRIBUTES)return GetLastError()==ERROR_FILE_NOT_FOUND;
  return !(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))&&DeleteFileW(p.c_str());
 }
};
inline bool clearHealth(){
 HealthFiles f;
 if(!f.open(false))return GetLastError()==ERROR_FILE_NOT_FOUND||GetLastError()==ERROR_PATH_NOT_FOUND;
 if(!f.removeFile(f.file(true))||!f.removeFile(f.file()))return false;
 f.close(f.lock);f.close(f.dir);RemoveDirectoryW(f.path.c_str());
 return true;
}
// Removal ("Remove from this PC", Setup's uninstall): the settings file and the old HKCU\Software\Waymark settings.
// Unlike folder(), it never creates the Waymark folder.
inline void removeSettings() {
 clearHealth();
 RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Waymark");
 wchar_t local[32768]{};
 const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", local, _countof(local));
 if (count && count < _countof(local)) DeleteFileW((std::wstring(local, count) + L"\\Waymark\\settings.ini").c_str());
}
}
