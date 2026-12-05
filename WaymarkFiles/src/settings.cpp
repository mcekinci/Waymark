#include "settings.hpp"
void* SessionAllocate(size_t bytes) { return Allocate(bytes); }
void SessionRelease(void* pointer) { Release(pointer); }
char16_t* ToSessionText(const wchar_t* text) {
    unsigned n=Length(text); auto result=static_cast<char16_t*>(Allocate((static_cast<SIZE_T>(n)+1)*sizeof(char16_t)));
    if (result) { for (unsigned i=0;i<n;++i) result[i]=static_cast<char16_t>(text[i]); result[n]=0; }
    return result;
}
wchar_t* FromSessionText(const char16_t* text) {
    if (!text) return nullptr;
    unsigned n=0; while (n<32768 && text[n]) ++n;
    if (n>=32768) return nullptr;
    auto result=static_cast<wchar_t*>(Allocate((static_cast<SIZE_T>(n)+1)*sizeof(wchar_t)));
    if (result) { for (unsigned i=0;i<n;++i) result[i]=static_cast<wchar_t>(text[i]); result[n]=0; }
    return result;
}
static wchar_t* SettingsPath() {
    auto module=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
    if (!module) return nullptr;
    DWORD n=GetModuleFileNameW(nullptr,module,PATH_LIMIT);
    if (!n || n>=PATH_LIMIT) { Release(module); return nullptr; }
    *const_cast<wchar_t*>(Leaf(module))=0;
    auto path=Join(module,L"Waymark.session"); Release(module); return path;
}
bool WorkspaceVolumeReadOnly() {
    auto module=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
    if (!module) return false;
    DWORD n=GetModuleFileNameW(nullptr,module,PATH_LIMIT);
    HANDLE file=n && n<PATH_LIMIT ? CreateFileW(module,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,0,nullptr) : INVALID_HANDLE_VALUE;
    Release(module);
    if (file==INVALID_HANDLE_VALUE) return false;
    DWORD flags=0;
    bool readOnly=GetVolumeInformationByHandleW(file,nullptr,0,nullptr,nullptr,&flags,nullptr,0) && (flags&FILE_READ_ONLY_VOLUME);
    CloseHandle(file);
    return readOnly;
}
SessionLoad LoadWorkspace(SavedSession& session) {
    auto path=SettingsPath(); if (!path) return SessionLoad::Unavailable;
    DWORD attributes=GetFileAttributesW(path),error=GetLastError();
    if (attributes==INVALID_FILE_ATTRIBUTES) { Release(path); return error==ERROR_FILE_NOT_FOUND ? SessionLoad::Missing : SessionLoad::Unavailable; }
    if (attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) { Release(path); return SessionLoad::Invalid; }
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr); Release(path);
    if (file==INVALID_HANDLE_VALUE) return SessionLoad::Unavailable;
    LARGE_INTEGER size={}; bool valid=GetFileSizeEx(file,&size) && size.QuadPart>=16 && size.QuadPart<=4*1024*1024;
    DWORD read=0; auto bytes=valid ? static_cast<uint8_t*>(Allocate(static_cast<SIZE_T>(size.QuadPart))) : nullptr;
    bool ok=bytes && ReadFile(file,bytes,static_cast<DWORD>(size.QuadPart),&read,nullptr) && read==static_cast<DWORD>(size.QuadPart) && DecodeSession(bytes,read,session);
    CloseHandle(file); Release(bytes); return ok ? SessionLoad::Loaded : SessionLoad::Invalid;
}
bool SaveWorkspace(const SavedSession& session) {
    auto path=SettingsPath(); if (!path) return false;
    DWORD attributes=GetFileAttributesW(path);
    if (attributes!=INVALID_FILE_ATTRIBUTES && (attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))) { Release(path); SetLastError(ERROR_NOT_SUPPORTED); return false; }
    auto bytes=static_cast<uint8_t*>(Allocate(4*1024*1024)); size_t length=0;
    bool ok=bytes && EncodeSession(session,bytes,4*1024*1024,length);
    auto temp=static_cast<wchar_t*>(Allocate(PATH_LIMIT*sizeof(wchar_t)));
    wchar_t suffix[80]; wsprintfW(suffix,L".tmp-%lu-%lu",GetCurrentProcessId(),GetTickCount());
    if (!temp || Length(path)+Length(suffix)>=PATH_LIMIT) ok=false;
    if (ok) { CopyText(temp,PATH_LIMIT,path); lstrcatW(temp,suffix); }
    HANDLE file=ok ? CreateFileW(temp,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr) : INVALID_HANDLE_VALUE;
    bool created=file!=INVALID_HANDLE_VALUE; DWORD wrote=0;
    ok=created && WriteFile(file,bytes,static_cast<DWORD>(length),&wrote,nullptr) && wrote==length && FlushFileBuffers(file);
    DWORD error=GetLastError(); if (created) CloseHandle(file);
    if (ok) { ok=MoveFileExW(temp,path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE; error=GetLastError(); }
    if (!ok && created) DeleteFileW(temp);
    Release(bytes); Release(temp); Release(path); if (!ok) SetLastError(error ? error : ERROR_INVALID_DATA); return ok;
}
