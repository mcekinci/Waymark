#pragma once
#include <string>
#include "checked_tool_launch.hpp"

namespace packed_runtime {
inline std::wstring elevationArguments(std::wstring args,const std::wstring& root,const std::wstring& owner) {
 if(!args.empty())args+=L" ";
 auto quotedRoot=root;
 // Windows needs doubled trailing backslashes before the closing quote.
 for(auto it=root.rbegin();it!=root.rend()&&*it==L'\\';++it)quotedRoot+=L'\\';
 return args+L"--packed-runtime \""+quotedRoot+L"\" --packed-owner \""+owner+L"\"";
}
inline bool restoreElevationContext(const std::wstring& root,const std::wstring& owner,const std::wstring& expectedRoot) {
 if(root.empty()||owner.empty()||expectedRoot.empty()||
    CompareStringOrdinal(root.c_str(),-1,expectedRoot.c_str(),-1,TRUE)!=CSTR_EQUAL)return false;
 wchar_t full[32768]{};
 const DWORD length=GetFullPathNameW(owner.c_str(),_countof(full),full,nullptr);
 if(!length||length>=_countof(full)||CompareStringOrdinal(owner.c_str(),-1,full,-1,TRUE)!=CSTR_EQUAL)return false;
 const DWORD attributes=GetFileAttributesW(owner.c_str());
 if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return false;
 if(!SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",owner.c_str()))return false;
 if(SetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",root.c_str()))return true;
 SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",nullptr);
 return false;
}
}
// Ask the launcher that started this process to prepare a component ("prepare-network") or check every file ("repair").
inline bool PortableEdition(){return GetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",nullptr,0)>0&&GetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",nullptr,0)>0;}
inline bool PlainEdition(){
 wchar_t edition[16]{};
 return GetEnvironmentVariableW(L"WAYMARK_EDITION",edition,_countof(edition))==5&&
        wcscmp(edition,L"Plain")==0;
}
inline bool PackedMaintenance(){return PortableEdition()&&!PlainEdition();}
inline bool PinPackedCallback(secure_launch::Pin& owner,const std::wstring& runtime){
 const auto base=checked_tools::root();
 if(!checked_tools::equal(base,runtime))return false;
 wchar_t local[MAX_PATH]{};
 const DWORD count=GetEnvironmentVariableW(L"LOCALAPPDATA",local,_countof(local));
 if(!count||count>=_countof(local))return false;
 const auto expected=std::wstring(local)+L"\\Waymark\\Runtime-";
 if(runtime.size()<=expected.size()||!checked_tools::equal(runtime.substr(0,expected.size()),expected)||
    runtime.find(L'\\',expected.size())!=runtime.npos)return false;
 secure_launch::DirectoryChain held;
 const auto callback=runtime+L"\\.waymark-maintenance.exe";
 if(!held.open(runtime,READ_CONTROL)||!secure_launch::protectedObject(held.parents.back().value,true)||
    !owner.open(callback))return false;
 secure_launch::Handle file(CreateFileW(callback.c_str(),READ_CONTROL,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
 return file&&secure_launch::protectedObject(file.value,true,false);
}
inline bool StartPackedRemoval(){
 if(!PackedMaintenance())return false;
 const auto root=checked_tools::root();
 secure_launch::Pin owner;
 if(!PinPackedCallback(owner,root))return false;
 return secure_launch::create(owner.path,L"--remove-from-pc --wait "+
                              std::to_wstring(GetCurrentProcessId()))==ERROR_SUCCESS;
}
inline bool EnsurePackedComponent(HWND parent,const wchar_t* action) {
 const bool preparation=!wcscmp(action,L"prepare-tools")||!wcscmp(action,L"prepare-network");
 if(!preparation&&wcscmp(action,L"repair"))return false;
 if(!PackedMaintenance())return preparation;
 const auto root=checked_tools::root();
 secure_launch::Pin owner;
 if(!PinPackedCallback(owner,root))return false;
 std::wstring command=L"\""+owner.path+L"\" --"+action+L" --runtime \""+root+L"\"";
 STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
 if(!CreateProcessW(owner.path.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi))return false;
 CloseHandle(pi.hThread);if(parent)EnableWindow(parent,FALSE);
 for(;;){DWORD wait=MsgWaitForMultipleObjects(1,&pi.hProcess,FALSE,100,QS_ALLINPUT);if(wait==WAIT_OBJECT_0)break;if(wait==WAIT_FAILED){CloseHandle(pi.hProcess);if(parent)EnableWindow(parent,TRUE);return false;}MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}}
 DWORD code=1;GetExitCodeProcess(pi.hProcess,&code);CloseHandle(pi.hProcess);if(parent)EnableWindow(parent,TRUE);return code==0;
}
