#pragma once
// Finds an offline Windows by itself: every connected disk's \Windows folder other than the running Windows, with the registry
// file a tool needs (SAM for accounts, SOFTWARE for keys and the registry). People choose a Windows, never a file: one found is
// used as it is, several are offered as choices, and "Another location" picks a Windows folder (or its drive). Nothing is written.
#include "native_ui.hpp"
#include "offline_windows.hpp"
#include <commdlg.h>
#include <shlobj.h>
#include <string>
#include <vector>
#pragma comment(lib,"comdlg32.lib")
#pragma comment(lib,"shell32.lib")
namespace hive_chooser {
struct Found {std::wstring windows,hive,label;};
// "D:\Windows  ·  last used 2026-11-10 14:02", so two installations can be told apart.
inline std::wstring labelFor(const std::wstring& windows,const std::wstring& file){WIN32_FILE_ATTRIBUTE_DATA a{};const auto when=GetFileAttributesExW(file.c_str(),GetFileExInfoStandard,&a)?offline_windows::stamp(a.ftLastWriteTime):std::wstring();
 return windows+(when.empty()?L"":L"  \x00B7  last used "+when);}
inline bool isFile(const std::wstring& p){const DWORD a=GetFileAttributesW(p.c_str());return a!=INVALID_FILE_ATTRIBUTES&&!(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));}
inline std::vector<Found> find(const wchar_t* hive){
 std::vector<Found> out;wchar_t running[MAX_PATH]{};GetWindowsDirectoryW(running,MAX_PATH);
 DWORD previous=0;SetThreadErrorMode(SEM_FAILCRITICALERRORS,&previous); // an empty card reader stays quiet instead of asking for a disk
 const DWORD mask=GetLogicalDrives();
 for(int i=0;i<26;++i){if(!(mask&(1u<<i)))continue;const wchar_t root[]={wchar_t(L'A'+i),L':',L'\\',0};const UINT type=GetDriveTypeW(root);if(type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE)continue;
  const std::wstring windows=std::wstring(root)+L"Windows";if(!_wcsicmp(windows.c_str(),running))continue;
  const auto path=windows+L"\\System32\\config\\"+hive;if(isFile(path))out.push_back({windows,path,labelFor(windows,path)});}
 SetThreadErrorMode(previous,nullptr);return out;}
// The Windows in a folder someone picked: the Windows folder itself, the drive it is on, or its System32\config folder.
inline bool fromFolder(const std::wstring& folder,const wchar_t* hive,Found& found){
 std::wstring base=folder;while(base.size()>3&&(base.back()==L'\\'||base.back()==L'/'))base.pop_back();const std::wstring slash=base.back()==L'\\'?L"":L"\\";
 for(const auto& windows:{base,base+slash+L"Windows"}){const auto path=windows+L"\\System32\\config\\"+hive;if(isFile(path)){found={windows,path,labelFor(windows,path)};return true;}}
 const auto direct=base+slash+hive;if(isFile(direct)){found={base,direct,labelFor(base,direct)};return true;}return false;}
// Picks a folder with the file dialog (COM is started here; Home's tools run without it) or, where that dialog is missing, the older one.
inline bool pickFolder(HWND owner,const wchar_t* title,std::wstring& folder){
 const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);bool picked=false,ran=false;
 IFileOpenDialog* dialog=nullptr;
 if(SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)))){ran=true;DWORD options=0;dialog->GetOptions(&options);dialog->SetOptions(options|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_DONTADDTORECENT);dialog->SetTitle(title);
  if(SUCCEEDED(dialog->Show(owner))){IShellItem* item=nullptr;if(SUCCEEDED(dialog->GetResult(&item))){PWSTR name=nullptr;if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&name))){folder=name;CoTaskMemFree(name);picked=true;}item->Release();}}dialog->Release();}
 if(!ran){BROWSEINFOW b{};b.hwndOwner=owner;b.lpszTitle=title;b.ulFlags=BIF_RETURNONLYFSDIRS|BIF_NEWDIALOGSTYLE;if(auto list=SHBrowseForFolderW(&b)){wchar_t path[MAX_PATH]{};if(SHGetPathFromIDListW(list,path)){folder=path;picked=true;}CoTaskMemFree(list);}}
 if(SUCCEEDED(com))CoUninitialize();return picked;}
inline bool pickWindows(HWND owner,const wchar_t* hive,Found& found){
 std::wstring folder;if(!pickFolder(owner,L"Choose the Windows folder (for example D:\\Windows) or the drive it is on",folder))return false;
 if(fromFolder(folder,hive,found))return true;
 ui::notify(owner,L"Waymark",L"No Windows was found there.",(L"Choose the Windows folder of the installation, for example D:\\Windows, or the drive it is on.\n\nChosen: "+folder).c_str());return false;}
// windows (optional) receives the chosen Windows folder.
inline bool choose(HWND owner,const wchar_t* title,const wchar_t* hive,std::wstring& path,std::wstring* windows=nullptr){
 const auto found=find(hive);
 if(found.size()==1){path=found[0].hive;if(windows)*windows=found[0].windows;return true;}
 std::vector<TASKDIALOG_BUTTON> buttons;for(size_t i=0;i<found.size()&&i<20;++i)buttons.push_back({int(1000+i),found[i].label.c_str()});
 constexpr int Other=999;buttons.push_back({Other,L"Another location\nChoose its Windows folder, for example on a mounted image."});
 const wchar_t* content=found.empty()?L"No other Windows was found on the connected disks. Connect its disk and open this again, or choose its Windows folder.":L"These Windows installations are on the connected disks. Choose one.";
 TASKDIALOGCONFIG c{sizeof(c)};c.hwndParent=owner;c.dwFlags=TDF_USE_COMMAND_LINKS|TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;c.dwCommonButtons=TDCBF_CANCEL_BUTTON;
 c.pszWindowTitle=L"Waymark";c.pszMainInstruction=title;c.pszContent=content;c.cButtons=UINT(buttons.size());c.pButtons=buttons.data();c.nDefaultButton=found.empty()?Other:1000;
 const int pressed=ui::askConfig(c);
 if(pressed>=1000&&size_t(pressed-1000)<found.size()){path=found[size_t(pressed-1000)].hive;if(windows)*windows=found[size_t(pressed-1000)].windows;return true;}
 Found picked;if(pressed!=Other||!pickWindows(owner,hive,picked))return false;path=picked.hive;if(windows)*windows=picked.windows;return true;}
}
