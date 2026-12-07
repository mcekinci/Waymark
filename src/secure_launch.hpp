#pragma once
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <winnetwk.h>
#include <string>
#include <utility>
#include <vector>
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"mpr.lib")

namespace secure_launch {
struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE h = INVALID_HANDLE_VALUE) : value(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(std::exchange(other.value, INVALID_HANDLE_VALUE)) {}
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) {
            reset();
            value = std::exchange(other.value, INVALID_HANDLE_VALUE);
        }
        return *this;
    }
    ~Handle() { reset(); }
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
    void reset() {
        if (*this) CloseHandle(value);
        value = INVALID_HANDLE_VALUE;
    }
};

inline Handle pinExecutable(const std::wstring& path) {
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    BY_HANDLE_FILE_INFORMATION attributes{};
    if (!file || !GetFileInformationByHandle(file.value, &attributes) ||
        (attributes.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        return Handle();
    return file;
}

inline size_t pathRoot(const std::wstring& path) {
    if (path.size()>=3 && path[1]==L':' && path[2]==L'\\' &&
        path.find(L':',2)==path.npos) return 3;
    if (path.rfind(L"\\\\",0)!=0 || path.size()<5 || path[2]==L'?' ||
        path[2]==L'.' || path.find(L':')!=path.npos) return 0;
    const auto server=path.find(L'\\',2);
    if (server==path.npos || server==2 || server+1==path.size()) return 0;
    const auto share=path.find(L'\\',server+1);
    return share==server+1 ? 0 : share==path.npos ? path.size() : share;
}
inline std::wstring launchPath(const std::wstring& candidate) {
    wchar_t full[32768]{};
    const DWORD length=GetFullPathNameW(candidate.c_str(),_countof(full),full,nullptr);
    if (!length || length>=_countof(full)) return {};
    std::wstring path(full,length);
    if (!pathRoot(path)) return {};
    if (path[1]==L':' && GetDriveTypeW(path.substr(0,3).c_str())==DRIVE_REMOTE) {
        // Resolve the session's mapping before checking or starting the image.
        std::vector<wchar_t> buffer(32768);
        DWORD bytes=static_cast<DWORD>(buffer.size()*sizeof(wchar_t));
        if (WNetGetUniversalNameW(path.c_str(),UNIVERSAL_NAME_INFO_LEVEL,buffer.data(),&bytes)!=NO_ERROR)
            return {};
        path=reinterpret_cast<UNIVERSAL_NAME_INFOW*>(buffer.data())->lpUniversalName;
    }
    return path;
}

// Keep each path component open without delete sharing while its descendants are used.
struct DirectoryChain {
    std::wstring path;
    std::vector<Handle> parents;
    static Handle openDirectory(const std::wstring& name,DWORD access) {
        Handle dir(CreateFileW(name.c_str(), access, FILE_SHARE_READ,
                               nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS |
                               FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if (!dir) return Handle();
        if (!GetFileInformationByHandle(dir.value,&info)) {
            const auto error=GetLastError();
            dir.reset();
            SetLastError(error);
            return Handle();
        }
        if (!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) ||
            (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)) {
            dir.reset();
            SetLastError(ERROR_CANT_ACCESS_FILE);
            return Handle();
        }
        return dir;
    }
    static Handle openBackupDirectory(const std::wstring& name) {
        HANDLE token=nullptr;
        if (OpenThreadToken(GetCurrentThread(),TOKEN_QUERY,TRUE,&token)) {
            CloseHandle(token);
            return Handle();
        }
        if (GetLastError()!=ERROR_NO_TOKEN ||
            !OpenProcessToken(GetCurrentProcess(),TOKEN_DUPLICATE,&token)) return Handle();
        Handle processToken(token);
        HANDLE impersonation=nullptr;
        if (!DuplicateTokenEx(token,TOKEN_ADJUST_PRIVILEGES|TOKEN_IMPERSONATE|TOKEN_QUERY,
                              nullptr,SecurityImpersonation,TokenImpersonation,&impersonation))
            return Handle();
        Handle threadToken(impersonation);
        TOKEN_PRIVILEGES privilege{};
        privilege.PrivilegeCount=1;
        privilege.Privileges[0].Attributes=SE_PRIVILEGE_ENABLED;
        if (!LookupPrivilegeValueW(nullptr,L"SeBackupPrivilege",&privilege.Privileges[0].Luid) ||
            !AdjustTokenPrivileges(impersonation,FALSE,&privilege,0,nullptr,nullptr) ||
            GetLastError()!=ERROR_SUCCESS || !SetThreadToken(nullptr,impersonation)) return Handle();
        // The privilege applies only to opening this ancestor. Hashing and
        // process creation use the caller's ordinary access.
        auto directory=openDirectory(name,FILE_LIST_DIRECTORY);
        if (!RevertToSelf()) TerminateProcess(GetCurrentProcess(),ERROR_ACCESS_DENIED);
        return directory;
    }
    bool open(const std::wstring& candidate,DWORD access=0,bool launch=false) {
        wchar_t full[32768]{};
        const DWORD length=GetFullPathNameW(candidate.c_str(),_countof(full),full,nullptr);
        if (!length || length>=_countof(full)) return false;
        DirectoryChain held;
        held.path.assign(full,length);
        const auto root=pathRoot(held.path);
        if (!root || (!launch && full[1]!=L':') ||
            (length>root && full[length-1]==L'\\')) return false;
        const auto pinDirectory=[&](const std::wstring& name) {
            if (!launch) return openDirectory(name,access);
            // Metadata-only opens do not reserve sharing. Try traverse access
            // first so an ancestor does not have to grant directory listing.
            auto directory=openDirectory(name,FILE_TRAVERSE);
            if (!directory && GetLastError()==ERROR_ACCESS_DENIED)
                directory=openDirectory(name,FILE_LIST_DIRECTORY);
            if (!directory && GetLastError()==ERROR_ACCESS_DENIED && full[1]==L':')
                directory=openBackupDirectory(name);
            return directory;
        };
        auto volume=pinDirectory(held.path.substr(0,root));
        if (!volume) return false;
        held.parents.push_back(std::move(volume));
        for (size_t first=root+(full[1]!=L':');first<held.path.size();) {
            const auto slash=held.path.find(L'\\',first);
            const auto end=slash==held.path.npos?held.path.size():slash;
            auto directory=pinDirectory(held.path.substr(0,end));
            if (!directory) return false;
            held.parents.push_back(std::move(directory));
            first=end+1;
        }
        *this=std::move(held);
        return true;
    }
};
struct Pin {
    std::wstring path;
    DirectoryChain parents;
    Handle file;
    bool open(const std::wstring& candidate) {
        Pin held;
        held.path=launchPath(candidate);
        const auto root=pathRoot(held.path);
        if (!root || held.path.size()<=root) return false;
        const auto slash=held.path.find_last_of(L'\\');
        if (slash==held.path.npos || slash+1==held.path.size() ||
            !held.parents.open(held.path.substr(0,slash<root?root:slash),0,true)) return false;
        held.file=pinExecutable(held.path);
        if (!held.file) return false;
        *this=std::move(held);
        return true;
    }
};

inline bool privilegedSid(PSID sid) {
    return IsWellKnownSid(sid,WinBuiltinAdministratorsSid)||IsWellKnownSid(sid,WinLocalSystemSid)||
           IsWellKnownSid(sid,WinCreatorOwnerSid) ||
           (IsValidSid(sid)&&*GetSidSubAuthorityCount(sid)==6&&
            *GetSidSubAuthority(sid,0)==80&&*GetSidSubAuthority(sid,1)==956008885&&
            *GetSidSubAuthority(sid,2)==3418522649&&*GetSidSubAuthority(sid,3)==1831038044&&
            *GetSidSubAuthority(sid,4)==1853292631&&*GetSidSubAuthority(sid,5)==2271478464);
}
inline bool protectedObject(HANDLE file,bool leaf,bool directory=true) {
    PSID owner=nullptr;
    PACL acl=nullptr;
    PSECURITY_DESCRIPTOR security=nullptr;
    if (GetSecurityInfo(file,SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,
                        &owner,nullptr,&acl,nullptr,&security)!=ERROR_SUCCESS) return false;
    bool ok=owner&&acl&&privilegedSid(owner)&&!IsWellKnownSid(owner,WinCreatorOwnerSid);
    constexpr DWORD change=FILE_WRITE_ATTRIBUTES|FILE_WRITE_EA|DELETE|WRITE_DAC|WRITE_OWNER;
    const DWORD forbidden=change|(directory?FILE_DELETE_CHILD:0)|
                          (leaf?FILE_WRITE_DATA|FILE_APPEND_DATA:0);
    for (DWORD i=0;ok&&i<acl->AceCount;++i) {
        void* item=nullptr;
        if (!GetAce(acl,i,&item)) {ok=false;break;}
        const auto header=static_cast<ACE_HEADER*>(item);
        if (header->AceFlags&INHERIT_ONLY_ACE) continue;
        if (header->AceType==ACCESS_DENIED_ACE_TYPE) continue;
        if (header->AceType!=ACCESS_ALLOWED_ACE_TYPE) {ok=false;break;}
        const auto ace=static_cast<ACCESS_ALLOWED_ACE*>(item);
        if (privilegedSid(const_cast<DWORD*>(&ace->SidStart))) continue;
        GENERIC_MAPPING mapping{FILE_GENERIC_READ,FILE_GENERIC_WRITE,FILE_GENERIC_EXECUTE,FILE_ALL_ACCESS};
        DWORD rights=ace->Mask;
        MapGenericMask(&rights,&mapping);
        ok=(rights&forbidden)==0;
    }
    LocalFree(security);
    return ok;
}
inline bool protectedChain(const DirectoryChain& chain) {
    for (size_t i=0;i<chain.parents.size();++i)
        if (!protectedObject(chain.parents[i].value,i+1==chain.parents.size())) return false;
    return !chain.parents.empty();
}
inline bool createProtectedDirectory(const std::wstring& path) {
    PSECURITY_DESCRIPTOR descriptor=nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
          L"O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;BU)",
          SDDL_REVISION_1,&descriptor,nullptr)) return false;
    SECURITY_ATTRIBUTES security{sizeof(security),descriptor,FALSE};
    const BOOL created=CreateDirectoryW(path.c_str(),&security);
    LocalFree(descriptor);
    return created!=FALSE;
}

// Unknown access is treated as a writable folder for review and launch policy.
inline bool folderMayBeUserWritable(std::wstring folder) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE, &token)) return true;
    Handle processToken(token);
    TOKEN_ELEVATION_TYPE type{};
    DWORD returned = 0;
    if (!GetTokenInformation(token, TokenElevationType, &type, sizeof(type), &returned)) return true;
    Handle linkedToken;
    if (type == TokenElevationTypeFull) {
        TOKEN_LINKED_TOKEN linked{};
        if (!GetTokenInformation(token, TokenLinkedToken, &linked, sizeof(linked), &returned)) return true;
        linkedToken = Handle(linked.LinkedToken);
        token = linkedToken.value;
    } else if (type == TokenElevationTypeDefault) {
        TOKEN_ELEVATION elevation{};
        if (!GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &returned)) return true;
        if (elevation.TokenIsElevated) {
            // With UAC disabled there is no linked token. Remove the enabled
            // Administrators SID and privileges from the token used to check the DACL.
            BYTE sid[SECURITY_MAX_SID_SIZE]{};
            DWORD bytes = sizeof(sid);
            HANDLE restricted = nullptr;
            SID_AND_ATTRIBUTES administrators{sid, 0};
            if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, sid, &bytes) ||
                !CreateRestrictedToken(token, DISABLE_MAX_PRIVILEGE, 1, &administrators, 0, nullptr,
                                       0, nullptr, &restricted)) return true;
            linkedToken = Handle(restricted);
            token = linkedToken.value;
        }
    }
    HANDLE impersonation = nullptr;
    if (!DuplicateToken(token, SecurityImpersonation, &impersonation)) return true;
    Handle accessToken(impersonation);
    PSECURITY_DESCRIPTOR security = nullptr;
    const DWORD result = GetNamedSecurityInfoW(folder.data(), SE_FILE_OBJECT,
        OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
        nullptr, nullptr, nullptr, nullptr, &security);
    if (result != ERROR_SUCCESS) return true;
    GENERIC_MAPPING mapping{FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS};
    DWORD rights = 0, size = sizeof(PRIVILEGE_SET);
    PRIVILEGE_SET privileges{};
    BOOL allowed = FALSE;
    const BOOL checked = AccessCheck(security, impersonation, MAXIMUM_ALLOWED, &mapping, &privileges, &size,
                                     &rights, &allowed);
    LocalFree(security);
    constexpr DWORD changes = FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY | FILE_DELETE_CHILD |
        DELETE | WRITE_DAC | WRITE_OWNER;
    return !checked || (allowed && (rights & changes) != 0);
}
}
