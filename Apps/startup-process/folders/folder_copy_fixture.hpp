#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <string>

namespace folder_copy_fixture {
inline std::wstring recoveryRoot;
inline std::wstring failRemovalOf;
inline bool failNextFlush=false;
inline BOOL WINAPI flush(HANDLE file){
    if(failNextFlush){failNextFlush=false;SetLastError(ERROR_WRITE_FAULT);return FALSE;}
    return FlushFileBuffers(file);
}
enum class SecurityFixture {Real,Denied,NoAudit,Audit};
inline SecurityFixture securityFixture=SecurityFixture::Real;

inline HANDLE WINAPI create(LPCWSTR path,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES attributes,
    DWORD disposition,DWORD flags,HANDLE templateFile) {
    if(securityFixture!=SecurityFixture::Real&&(access&ACCESS_SYSTEM_SECURITY)){
        HANDLE effective=nullptr;
        if(!OpenThreadToken(GetCurrentThread(),TOKEN_QUERY,TRUE,&effective))
            return INVALID_HANDLE_VALUE;
        CloseHandle(effective);
        access&=~ACCESS_SYSTEM_SECURITY;
    }
    return CreateFileW(path,access,share,attributes,disposition,flags,templateFile);
}

inline BOOL WINAPI adjust(HANDLE token,BOOL disable,PTOKEN_PRIVILEGES proposed,DWORD size,
    PTOKEN_PRIVILEGES previous,PDWORD returned) {
    if(securityFixture!=SecurityFixture::Real){
        SetLastError(securityFixture==SecurityFixture::Denied?ERROR_NOT_ALL_ASSIGNED:ERROR_SUCCESS);
        return TRUE;
    }
    return AdjustTokenPrivileges(token,disable,proposed,size,previous,returned);
}

inline BOOL WINAPI information(HANDLE file,FILE_INFO_BY_HANDLE_CLASS kind,LPVOID output,DWORD size) {
    const auto ok=GetFileInformationByHandleEx(file,kind,output,size);
    if(ok&&kind==FileIdInfo&&!recoveryRoot.empty()){
        wchar_t path[MAX_PATH]{};
        const auto used=GetFinalPathNameByHandleW(file,path,MAX_PATH,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
        if(used&&used<MAX_PATH){
            const std::wstring actual(path,used);
            if(actual==recoveryRoot||actual.rfind(recoveryRoot+L"\\",0)==0)
                static_cast<FILE_ID_INFO*>(output)->VolumeSerialNumber^=0x8000000000000000ull;
        }
    }
    return ok;
}

inline DWORD WINAPI security(HANDLE file,SE_OBJECT_TYPE object,SECURITY_INFORMATION flags,
    PSID* owner,PSID* group,PACL* dacl,PACL* sacl,PSECURITY_DESCRIPTOR* descriptor) {
    if(flags==BACKUP_SECURITY_INFORMATION&&securityFixture!=SecurityFixture::Real){
        if(securityFixture==SecurityFixture::Audit){
            return ConvertStringSecurityDescriptorToSecurityDescriptorW(
                L"S:(AU;SA;FR;;;WD)",SDDL_REVISION_1,descriptor,nullptr)?ERROR_SUCCESS:GetLastError();
        }
        flags=OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION;
    }
    return GetSecurityInfo(file,object,flags,owner,group,dacl,sacl,descriptor);
}

inline BOOL WINAPI setInformation(HANDLE file,FILE_INFO_BY_HANDLE_CLASS kind,LPVOID input,DWORD size) {
    if(kind==FileDispositionInfo&&!failRemovalOf.empty()){
        wchar_t path[MAX_PATH]{};
        const auto used=GetFinalPathNameByHandleW(file,path,MAX_PATH,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
        if(used&&used<MAX_PATH&&std::wstring(path,used)==failRemovalOf){
            SetLastError(ERROR_ACCESS_DENIED);
            return FALSE;
        }
    }
    return SetFileInformationByHandle(file,kind,input,size);
}
}
#define GetFileInformationByHandleEx folder_copy_fixture::information
#define GetSecurityInfo folder_copy_fixture::security
#define CreateFileW folder_copy_fixture::create
#define SetFileInformationByHandle folder_copy_fixture::setInformation
#define AdjustTokenPrivileges folder_copy_fixture::adjust
#define FlushFileBuffers folder_copy_fixture::flush
