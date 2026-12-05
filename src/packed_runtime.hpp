#pragma once
#include <string>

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
inline bool EnsurePackedComponent(HWND parent,const wchar_t* action) {
 wchar_t owner[32768]{},root[32768]{};
 DWORD a=GetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",owner,32768),b=GetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",root,32768);
 if(!a||!b)return true; // A fully extracted, independently opened toolkit has no packed context.
 if(a>=32768||b>=32768)return false;
 DWORD attr=GetFileAttributesW(owner);if(attr==INVALID_FILE_ATTRIBUTES||(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return false;
 std::wstring command=L"\""+std::wstring(owner)+L"\" --"+action+L" --runtime \""+root+L"\"";
 STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
 if(!CreateProcessW(owner,command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi))return false;
 CloseHandle(pi.hThread);if(parent)EnableWindow(parent,FALSE);
 for(;;){DWORD wait=MsgWaitForMultipleObjects(1,&pi.hProcess,FALSE,100,QS_ALLINPUT);if(wait==WAIT_OBJECT_0)break;if(wait==WAIT_FAILED){CloseHandle(pi.hProcess);if(parent)EnableWindow(parent,TRUE);return false;}MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}}
 DWORD code=1;GetExitCodeProcess(pi.hProcess,&code);CloseHandle(pi.hProcess);if(parent)EnableWindow(parent,TRUE);return code==0;
}
