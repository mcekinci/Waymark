#pragma once
#include "native_ui.hpp"

namespace pe_keyboard {
struct Layout {const wchar_t* name;const wchar_t* argument;};
inline constexpr Layout layouts[]={
 {L"English (United States)",L"0409:00000409"},
 {L"French (Canada)",L"0C0C:00001009"},
 {L"Spanish (Mexico)",L"080A:0000080A"},
};
inline int preset(const wchar_t* argument){
 for(int i=0;i<int(_countof(layouts));++i)if(!wcscmp(argument,layouts[i].argument))return i;
 return -1;
}
inline bool isPE(){
 HKEY key=nullptr;
 const bool present=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\MiniNT",0,KEY_READ,&key)==ERROR_SUCCESS;
 if(key)RegCloseKey(key);
 return present;
}
inline std::wstring command(const std::wstring& executable,int selected){
 if(selected<0||selected>=int(_countof(layouts))||executable.empty())return {};
 return L"\""+executable+L"\" SetKeyboardLayout "+layouts[selected].argument;
}
inline DWORD apply(int selected){
 if(!isPE())return ERROR_NOT_SUPPORTED;
 wchar_t system[32768]{};
 const UINT size=GetSystemDirectoryW(system,_countof(system));
 if(!size||size>=_countof(system))return ERROR_PATH_NOT_FOUND;
 const std::wstring directory(system,size),path=directory+L"\\wpeutil.exe";
 const DWORD attributes=GetFileAttributesW(path.c_str());
 if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return ERROR_FILE_NOT_FOUND;
 auto line=command(path,selected);
 if(line.empty())return ERROR_INVALID_PARAMETER;
 STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION process{};
 if(!CreateProcessW(path.c_str(),line.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,directory.c_str(),&startup,&process))return GetLastError();
 CloseHandle(process.hThread);
 const auto waited=WaitForSingleObject(process.hProcess,15000);
 DWORD result=waited==WAIT_TIMEOUT?ERROR_TIMEOUT:ERROR_GEN_FAILURE;
 if(waited==WAIT_OBJECT_0&&!GetExitCodeProcess(process.hProcess,&result))result=GetLastError();
 CloseHandle(process.hProcess);return result;
}
inline int show(HWND owner,int selected,bool available,DWORD (*execute)(int)=apply,int* remembered=nullptr){
 constexpr wchar_t title[]=L"Waymark - Windows PE keyboard";
 if(!available){ui::notify(owner,title,L"This tool runs in Windows PE.",L"Start Waymark Recovery from your PE media to change its keyboard.");return 0;}
 if(selected<0||selected>=int(_countof(layouts)))return ERROR_INVALID_PARAMETER;
 TASKDIALOG_BUTTON radios[]={{110,layouts[0].name},{111,layouts[1].name},{112,layouts[2].name}};
 TASKDIALOG_BUTTON buttons[]={{IDOK,L"Apply keyboard"},{IDCANCEL,L"Cancel"}};
 TASKDIALOGCONFIG config{};
 config.cbSize=sizeof(config);config.hwndParent=owner;config.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT|TDF_USE_HICON_MAIN;
 config.hMainIcon=(HICON)LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(129),IMAGE_ICON,GetSystemMetrics(SM_CXICON),GetSystemMetrics(SM_CYICON),LR_SHARED); // its own keyboard logo; null (no gallery) shows none
 config.pszWindowTitle=title;config.pszMainInstruction=L"Choose a keyboard for this PE session";
 config.pszContent=L"The layout applies to programs you open after the change. Choose a different layout here if you need to switch back.";
 config.cRadioButtons=_countof(radios);config.pRadioButtons=radios;config.nDefaultRadioButton=110+selected;
 config.cButtons=_countof(buttons);config.pButtons=buttons;config.nDefaultButton=IDCANCEL;
 int button=IDCANCEL,radio=0;
 if(FAILED(ui::taskDialog(&config,&button,&radio,nullptr))||button!=IDOK||radio<110||radio>112)return 0;
 const DWORD error=execute(radio-110);
 if(error==ERROR_SUCCESS){
  if(remembered)*remembered=radio-110;
  ui::notify(owner,title,L"Windows PE accepted the keyboard change.",L"Open a new program to check the layout.",TD_INFORMATION_ICON);
 }
 else{
  const auto detail=error==ERROR_TIMEOUT?std::wstring(L"The keyboard command is still running or has not responded. Check the layout before retrying."):
    L"Windows error "+std::to_wstring(error)+L". Check that this PE image includes the selected layout and Wpeutil.";
  ui::notify(owner,title,L"Could not confirm the keyboard change.",detail.c_str(),TD_ERROR_ICON);
 }
 return 0;
}
}
