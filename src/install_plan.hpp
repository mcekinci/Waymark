#pragma once
// What Waymark Setup installs and exactly what its uninstaller removes. Pure file and path rules, no UI.
#include <windows.h>
#include <filesystem>
#include <set>
#include <string>
#include <vector>
#include "atomic_text_save.hpp"
#include "runtime_home.hpp"
namespace install_plan {
struct Shortcut {const wchar_t*title;const wchar_t*x64;const wchar_t*x86;const wchar_t* previousTitle=nullptr;};
inline const std::vector<Shortcut>&shortcuts(){static const std::vector<Shortcut> list={
 {L"Waymark",L"Apps\\Legacy\\X64\\WaymarkHome.exe",L"Apps\\Legacy\\X86\\WaymarkHome.exe"},
 {L"WayDisk",L"Apps\\Support\\X64\\WaymarkDiskImageClone.exe",L"Apps\\Support\\X86\\WaymarkDiskImageClone.exe",L"Disk Image and Clone"},
 {L"Windows Recovery",L"Apps\\Support\\X64\\WaymarkWindowsRecovery.exe",L"Apps\\Support\\X86\\WaymarkWindowsRecovery.exe"},
 {L"WayNet",L"Apps\\Support\\X64\\WaymarkNetworkRescue.exe",L"Apps\\Support\\X86\\WaymarkNetworkRescue.exe",L"Network Rescue"},
 {L"WayFile",L"Apps\\Files\\X64\\WaymarkFileManager.exe",L"Apps\\Files\\X86\\WaymarkFileManager.exe",L"Waymark File Manager"}};return list;}
// Start menu shortcuts earlier versions made that no longer exist; Setup and the uninstaller delete them.
inline constexpr const wchar_t* retiredShortcuts[]={L"Waymark Support Tools"};
constexpr const wchar_t*uninstaller=L"Uninstall Waymark.exe";
constexpr const wchar_t*fileList=L"waymark-files.txt"; // every file setup wrote; the uninstaller removes these and nothing else
constexpr const wchar_t*marker=L"waymark-install.ini";
inline constexpr const wchar_t* workFolder=L".waymark-setup";
inline bool safeRelative(const std::wstring& path){
 if(path.empty()||path.back()==L'\\'||path.find_first_of(L"<>:\"/|?*")!=path.npos)return false;
 for(wchar_t c:path)if(c<32)return false;
 for(size_t at=0;at<path.size();){
  const auto end=path.find(L'\\',at);
  const auto part=path.substr(at,end==path.npos?path.npos:end-at);
  if(part.empty()||part.back()==L' '||part.back()==L'.')return false;
  at=end==path.npos?path.size():end+1;
 }
 return true;
}
struct PathLess {
 bool operator()(const std::wstring& a,const std::wstring& b) const {
  return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_LESS_THAN;
 }
};
inline bool managedPath(const std::wstring& path){
 if(!safeRelative(path))return false;
 const auto first=path.substr(0,path.find(L'\\'));
 return CompareStringOrdinal(first.c_str(),-1,workFolder,-1,TRUE)!=CSTR_EQUAL;
}
// These retired subtrees must never be selected from an older Setup payload.
inline bool retiredVendorPath(const std::wstring& path){
 for(const auto prefix:{L"Apps\\Revo\\",L"Apps\\Recovery\\",L"Apps\\Support\\BlueScreenView\\",L"Apps\\Support\\HWMonitor\\"}){
  const int length=lstrlenW(prefix);
  if(path.size()>size_t(length)&&CompareStringOrdinal(path.c_str(),length,prefix,length,TRUE)==CSTR_EQUAL)return true;
 }
 return false;
}
inline std::vector<std::wstring> retiredFiles(const std::vector<std::wstring>& previous,
                                              const std::vector<std::wstring>& files){
 const std::set<std::wstring,PathLess> current(files.begin(),files.end());
 std::vector<std::wstring> retired;
 for(const auto& file:previous)if(managedPath(file)&&!current.count(file))retired.push_back(file);
 return retired;
}
inline bool absent(DWORD error){return error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND;}
enum class Entry {Missing,File,Directory,Blocked};
inline Entry entry(const std::wstring& path){
 const DWORD attributes=GetFileAttributesW(path.c_str());
 if(attributes==INVALID_FILE_ATTRIBUTES)return absent(GetLastError())?Entry::Missing:Entry::Blocked;
 if(attributes&FILE_ATTRIBUTE_REPARSE_POINT)return Entry::Blocked;
 return attributes&FILE_ATTRIBUTE_DIRECTORY?Entry::Directory:Entry::File;
}
inline void removeEmptyParents(const std::wstring& root,const std::wstring& file){
 for(auto end=file.find_last_of(L'\\');end!=file.npos;){
  const auto dir=file.substr(0,end), path=root+L"\\"+dir;
  const Entry kind=entry(path);
  if(kind!=Entry::Missing&&(kind!=Entry::Directory||!RemoveDirectoryW(path.c_str())))break;
  end=dir.find_last_of(L'\\');
 }
}
inline bool safeTree(const std::wstring& root,const std::wstring& relative){
 if(!safeRelative(relative))return false;
 std::wstring dir=root;
 size_t at=0;
 while(true){
  const Entry kind=entry(dir);
  if(kind!=Entry::Directory&&kind!=Entry::Missing)return false;
  const auto end=relative.find(L'\\',at);
  if(end==relative.npos)return true;
  dir+=L"\\"+relative.substr(at,end-at);
  at=end+1;
 }
}
inline std::wstring listText(const std::vector<std::wstring>& files){
 std::wstring text;
 for(const auto& file:files)text+=file+L"\r\n";
 return text;
}
inline bool writeList(const std::wstring& path,const std::vector<std::wstring>& files){
 return atomic_text_save::save(path,listText(files));
}
inline bool readList(const std::wstring& path,std::vector<std::wstring>& out,bool strict){
 out.clear();
 HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
 if(h==INVALID_HANDLE_VALUE)return false;
 LARGE_INTEGER size{};
 BY_HANDLE_FILE_INFORMATION info{};
 bool ok=GetFileInformationByHandle(h,&info)&&!(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))&&
         GetFileSizeEx(h,&size)&&size.QuadPart>=0&&size.QuadPart<(16<<20);
 std::string data(ok?size_t(size.QuadPart):0,'\0');
 DWORD got=0;
 if(ok&&!data.empty())ok=ReadFile(h,data.data(),DWORD(data.size()),&got,nullptr)&&got==data.size();
 CloseHandle(h);
 if(!ok)return false;
 if(data.empty())return true;
 const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,data.data(),int(got),nullptr,0);
 if(!n)return false;
 std::wstring text(size_t(n),L'\0');
 if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,data.data(),int(got),text.data(),n)!=n)return false;
 for(size_t at=0;at<text.size();){
  auto end=text.find(L'\n',at);
  if(end==text.npos)end=text.size();
  auto line=text.substr(at,end-at);
  if(!line.empty()&&line.back()==L'\r')line.pop_back();
  if(safeRelative(line))out.push_back(std::move(line));
  else if(strict)return false;
  at=end+1;
 }
 return true;
}
inline bool readUninstallList(const std::wstring& root,std::vector<std::wstring>& files){
 if(!readList(root+L"\\"+fileList,files,true)||files.empty())return false;
 std::set<std::wstring,PathLess> seen;
 for(const auto& file:files)if(!managedPath(file)||!seen.insert(file).second)return false;
 return true;
}
inline std::vector<std::wstring> readList(const std::wstring& path){
 std::vector<std::wstring> files;
 readList(path,files,false);
 return files;
}

// A closed journal covers every file before the first rename. A backup means the old file moved.
// For a new path, absence from staging means the new file moved. Restoring either state is repeatable.
inline std::wstring workPath(const std::wstring& root){return root+L"\\"+workFolder;}
inline constexpr std::string_view ownerSignature="Waymark Setup transaction v1\r\n";
inline bool writeNew(const std::wstring& path,std::string_view bytes){
 HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
 if(file==INVALID_HANDLE_VALUE)return false;
 DWORD written=0;
 const bool saved=WriteFile(file,bytes.data(),DWORD(bytes.size()),&written,nullptr)&&written==bytes.size()&&FlushFileBuffers(file);
 const bool closed=CloseHandle(file)!=FALSE;
 if(!saved||!closed)DeleteFileW(path.c_str());
 return saved&&closed;
}
inline bool ownsWork(const std::wstring& work){
 const auto path=work+L"\\owner";
 if(entry(work)!=Entry::Directory||entry(path)!=Entry::File)return false;
 HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
 if(file==INVALID_HANDLE_VALUE)return false;
 char signature[ownerSignature.size()+1]{};
 DWORD read=0;
 const bool owned=ReadFile(file,signature,sizeof(signature),&read,nullptr)&&std::string_view(signature,read)==ownerSignature;
 CloseHandle(file);
 return owned;
}
inline bool begin(const std::wstring& root){
 const auto work=workPath(root);
 if(!CreateDirectoryW(work.c_str(),nullptr))return false;
 if(!writeNew(work+L"\\owner",ownerSignature)){RemoveDirectoryW(work.c_str());return false;}
 return CreateDirectoryW((work+L"\\stage").c_str(),nullptr)!=FALSE;
}
inline bool discardUninitializedWork(const std::wstring& work){
 const auto owner=work+L"\\owner";
 if(entry(owner)==Entry::Missing)return RemoveDirectoryW(work.c_str())!=FALSE;
 WIN32_FILE_ATTRIBUTE_DATA attributes{};
 if(!GetFileAttributesExW(owner.c_str(),GetFileExInfoStandard,&attributes)||
    attributes.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)||
    attributes.nFileSizeHigh||attributes.nFileSizeLow)return false;
 // Setup can stop between creating the ownership marker and writing its signature.
 std::error_code error;
 std::filesystem::directory_iterator child(work,error), end;
 if(error||child==end||child->path().filename()!=L"owner")return false;
 child.increment(error);
 return !error&&child==end&&DeleteFileW(owner.c_str())&&RemoveDirectoryW(work.c_str());
}
inline bool discard(const std::wstring& root){
 const auto work=workPath(root);
 const Entry kind=entry(work);
 if(kind==Entry::Missing)return true;
 if(kind!=Entry::Directory||entry(work+L"\\moves")!=Entry::Missing)return false;
 if(!ownsWork(work))return discardUninitializedWork(work);
 bool clean=true;
 for(auto folder:{L"stage",L"backup"}){
  const auto path=work+L"\\"+folder;
  const Entry state=entry(path);
  if(state!=Entry::Missing)clean&=state==Entry::Directory&&runtime_home::removeTree(path)==0;
 }
 const auto pending=work+L"\\moves.new";
 const Entry pendingKind=entry(pending);
 if(pendingKind!=Entry::Missing)clean&=pendingKind==Entry::File&&DeleteFileW(pending.c_str())!=FALSE;
 return clean&&DeleteFileW((work+L"\\owner").c_str())&&RemoveDirectoryW(work.c_str());
}
enum class Recovery {Ready,Restored,Blocked};
inline Recovery recover(const std::wstring& root){
 const auto work=workPath(root), journal=work+L"\\moves";
 if(entry(work)==Entry::Directory&&entry(journal)==Entry::File){
  std::vector<std::wstring> rows;
  if(!ownsWork(work)||entry(work+L"\\stage")!=Entry::Directory||
     entry(work+L"\\backup")!=Entry::Directory||!readList(journal,rows,true)||rows.empty())return Recovery::Blocked;
  std::set<std::wstring,PathLess> paths;
  for(const auto& row:rows){
   if(row.compare(0,2,L"o\\")!=0&&row.compare(0,2,L"n\\")!=0)return Recovery::Blocked;
   const auto file=row.substr(2);
   if(!managedPath(file)||!safeTree(root,file)||!safeTree(work+L"\\stage",file)||
      !paths.insert(file).second)return Recovery::Blocked;
  }
  bool restored=true;
  for(size_t i=rows.size();i-->0;){
   const auto file=rows[i].substr(2);
   const auto live=root+L"\\"+file, staged=work+L"\\stage\\"+file;
   const auto backup=work+L"\\backup\\"+std::to_wstring(i);
   const Entry liveKind=entry(live), stagedKind=entry(staged), backupKind=entry(backup);
   const auto regularOrMissing=[](Entry kind){return kind==Entry::File||kind==Entry::Missing;};
   if(!regularOrMissing(liveKind)||!regularOrMissing(stagedKind)||!regularOrMissing(backupKind)){
    restored=false;continue;
   }
   if(rows[i][0]==L'o'){
    if(backupKind==Entry::File){
     // A live file can only belong to this transaction when the staged file has moved.
     if(stagedKind==Entry::File&&liveKind==Entry::File){restored=false;continue;}
     restored&=MoveFileExW(backup.c_str(),live.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;
    }else restored&=liveKind==Entry::File;
   }else if(stagedKind==Entry::Missing&&liveKind==Entry::File){
    restored&=MoveFileExW(live.c_str(),staged.c_str(),MOVEFILE_WRITE_THROUGH)!=FALSE;
   }
  }
  if(!restored)return Recovery::Blocked;
  if(entry(root+L"\\"+fileList)==Entry::Missing)
   for(const auto& row:rows)if(row[0]==L'n')removeEmptyParents(root,row.substr(2));
  if(!DeleteFileW(journal.c_str())||!discard(root))return Recovery::Blocked;
  return Recovery::Restored;
 }
 return discard(root)?Recovery::Ready:Recovery::Blocked;
}
inline bool commit(const std::wstring& root,const std::vector<std::wstring>& files,
                   const std::vector<std::wstring>& previous,std::wstring& failed,void (*replaced)()=nullptr){
 const auto work=workPath(root), stage=work+L"\\stage", backups=work+L"\\backup", journal=work+L"\\moves";
 const std::set<std::wstring,PathLess> owned(previous.begin(),previous.end());
 std::set<std::wstring,PathLess> planned;
 std::vector<std::wstring> rows;
 for(const auto& file:files){
  failed=file;
  if(!managedPath(file)||!safeTree(root,file)||!safeTree(stage,file)||
     !planned.insert(file).second||entry(stage+L"\\"+file)!=Entry::File)return false;
  const Entry before=entry(root+L"\\"+file);
  if(before!=Entry::Missing&&(before!=Entry::File||!owned.count(file)))return false;
  rows.push_back((before==Entry::File?L"o\\":L"n\\")+file);
 }
 failed=L"Setup's recovery records";
 const auto text=listText(rows), pending=journal+L".new";
 if(rows.empty()||text.size()>INT_MAX||!ownsWork(work)||entry(journal)!=Entry::Missing||
    !CreateDirectoryW(backups.c_str(),nullptr))return false;
 const int bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0,nullptr,nullptr);
 if(!bytes)return false;
 std::string encoded(size_t(bytes),'\0');
 if(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),int(text.size()),encoded.data(),bytes,nullptr,nullptr)!=bytes||
    !writeNew(pending,encoded)||!MoveFileExW(pending.c_str(),journal.c_str(),MOVEFILE_WRITE_THROUGH))return false;
 for(size_t i=0;i<files.size();++i){
  const auto& file=files[i];
  failed=file;
  if(!safeTree(root,file))return false;
  const auto live=root+L"\\"+file;
  if(rows[i][0]==L'o'){
   if(entry(live)!=Entry::File||
      !MoveFileExW(live.c_str(),(backups+L"\\"+std::to_wstring(i)).c_str(),MOVEFILE_WRITE_THROUGH))return false;
  }else{
   const auto parent=live.substr(0,live.find_last_of(L'\\'));
   std::error_code error;
   std::filesystem::create_directories(parent,error);
   if(error||!safeTree(root,file))return false;
  }
  if(!MoveFileExW((stage+L"\\"+file).c_str(),live.c_str(),MOVEFILE_WRITE_THROUGH))return false;
  if(replaced)replaced();
 }
 failed=L"Setup's recovery records";
 return DeleteFileW(journal.c_str())!=FALSE;
}
struct FinalRemoval {
 HANDLE files[2]{INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE};
 ~FinalRemoval(){for(HANDLE file:files)if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);}
 bool open(const std::wstring& root,const std::vector<std::wstring>& owned){
  const wchar_t* names[]{uninstaller,fileList};
  for(size_t i=0;i<2;++i){
   bool listed=false;
   for(const auto& path:owned)if(!_wcsicmp(path.c_str(),names[i])){listed=true;break;}
   if(!listed)continue;
   const auto path=root+L"\\"+names[i];
   if(!safeTree(root,names[i]))return false;
   const Entry kind=entry(path);
   if(kind==Entry::Missing)continue;
   if(kind!=Entry::File)return false;
   const DWORD attributes=GetFileAttributesW(path.c_str());
   if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_READONLY))
    SetFileAttributesW(path.c_str(),attributes&~FILE_ATTRIBUTE_READONLY);
   files[i]=CreateFileW(path.c_str(),DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,
                       OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
   if(files[i]==INVALID_HANDLE_VALUE)return false;
  }
  return true;
 }
 bool remove(){
  FILE_DISPOSITION_INFO disposition{TRUE};
  for(size_t i=0;i<2;++i){
   if(files[i]==INVALID_HANDLE_VALUE)continue;
   if(SetFileInformationByHandle(files[i],FileDispositionInfo,&disposition,sizeof(disposition)))continue;
   disposition.DeleteFile=FALSE;
   for(size_t j=0;j<i;++j)if(files[j]!=INVALID_HANDLE_VALUE)
    SetFileInformationByHandle(files[j],FileDispositionInfo,&disposition,sizeof(disposition));
   return false;
  }
  return true;
 }
};
// Deletes exactly the listed files, then each folder they leave empty, up to the install folder. Anything else (images,
// reports, logs a user saved there) keeps its folder alive. Returns how many listed files could not be removed.
inline size_t removeInstalled(const std::wstring& root,const std::vector<std::wstring>& files,
                              std::vector<std::wstring>* remaining=nullptr){
 size_t failed=0;
 FinalRemoval final;
 // Keep the uninstaller and ownership list available together if either one is locked.
 if(!remaining&&!final.open(root,files))return 1;
 auto remove=[&](const std::wstring& file){
  const auto path=root+L"\\"+file;
  if(safeTree(root,file)){
   const Entry kind=entry(path);
   if(kind==Entry::Missing)return;
   if(kind==Entry::File){
    const DWORD attributes=GetFileAttributesW(path.c_str());
    if(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_READONLY))
     SetFileAttributesW(path.c_str(),attributes&~FILE_ATTRIBUTE_READONLY);
    if(DeleteFileW(path.c_str())||absent(GetLastError()))return;
   }
  }
  ++failed;
  if(remaining)remaining->push_back(file);
 };
 auto order=[](const std::wstring& file){
  if(!_wcsicmp(file.c_str(),fileList))return 3;
  if(!_wcsicmp(file.c_str(),uninstaller))return 2;
  if(!_wcsicmp(file.c_str(),marker)||!_wcsicmp(file.c_str(),L".waymark-verified"))return 1;
  return 0;
 };
 for(int pass=0;pass<(remaining?4:2);++pass){
  for(const auto& file:files)if(managedPath(file)&&order(file)==pass)remove(file);
  if(failed&&!remaining)return failed;
 }
 if(!remaining&&!final.remove())return 1;
 for(const auto& file:files){
  if(!managedPath(file)||!safeTree(root,file))continue;
  for(auto end=file.find_last_of(L'\\');end!=file.npos;){
   const auto dir=file.substr(0,end);
   if(entry(root+L"\\"+dir)!=Entry::Directory||!RemoveDirectoryW((root+L"\\"+dir).c_str()))break;
   end=dir.find_last_of(L'\\');
  }
 }
 return failed;
}
}
