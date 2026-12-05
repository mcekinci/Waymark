#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <aclapi.h>
#include <cassert>
#include <cstring>
#include <cwctype>
#include <map>
#include <set>
#include <string>
#include <vector>
namespace folder_fixture {
struct Fixture {std::vector<BYTE> bytes{1,2,3};std::map<HANDLE,std::string> handles;std::map<HANDLE,std::size_t> offsets;std::set<void*> allocations;std::map<std::string,unsigned> calls;DWORD last=0,error=ERROR_ACCESS_DENIED;std::string fail;unsigned failAt=1;std::vector<std::wstring> names{L"fixture.lnk"};std::wstring path;DWORD rootAttributes=FILE_ATTRIBUTE_DIRECTORY,fileAttributes=FILE_ATTRIBUTE_NORMAL;bool changedRoot=false,changedFile=false,replacedRoot=false,replacedFile=false,zeroRead=false,invalidSecurity=false,securityOversize=false,absoluteSecurity=false;std::int64_t size=-1;DWORD links=1;unsigned streamCount=1;};
inline Fixture f;
inline bool hit(const std::string& name){const auto count=++f.calls[name];if(f.fail==name&&count==f.failAt){f.last=f.error;return true;}return false;}
inline void reset(){assert(f.handles.empty()&&f.allocations.empty());f=Fixture{};}
inline HANDLE handle(const char* kind){auto h=reinterpret_cast<HANDLE>(UINT_PTR(100+f.calls["new"]++));f.handles[h]=kind;return h;}
inline HRESULT WINAPI known(REFKNOWNFOLDERID id,DWORD flags,HANDLE token,PWSTR* out){assert((id==FOLDERID_Startup||id==FOLDERID_CommonStartup)&&flags==KF_FLAG_DONT_VERIFY&&!token);if(hit("known"))return E_ACCESSDENIED;const std::wstring path=!f.path.empty()?f.path:id==FOLDERID_Startup?L"C:\\fixture-user-startup":L"C:\\fixture-common-startup";auto p=new wchar_t[path.size()+1];std::memcpy(p,path.c_str(),(path.size()+1)*2);f.allocations.insert(p);*out=p;return S_OK;}
inline void WINAPI freeTask(LPVOID p){assert(f.allocations.erase(p));delete[] static_cast<wchar_t*>(p);}
inline DWORD WINAPI lastError(){return f.last;}
inline HANDLE WINAPI create(LPCWSTR name,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES security,DWORD disposition,DWORD flags,HANDLE pattern){assert(!security&&disposition==OPEN_EXISTING&&!pattern&&(flags&FILE_FLAG_OPEN_REPARSE_POINT)&&(flags&FILE_FLAG_BACKUP_SEMANTICS)&&!(share&FILE_SHARE_DELETE));const bool root=std::wstring(name).find(L"\\fixture.lnk")==std::wstring::npos&&std::wstring(name).find(L"\\FIXTURE.LNK")==std::wstring::npos;assert(root?(access==(FILE_LIST_DIRECTORY|FILE_READ_ATTRIBUTES)||access==FILE_READ_ATTRIBUTES):(access==(GENERIC_READ|READ_CONTROL)||access==FILE_READ_ATTRIBUTES));if(!root)assert(share==FILE_SHARE_READ);if(hit(root?"create.root":"create.file"))return INVALID_HANDLE_VALUE;return handle(root?"root":"file");}
inline BOOL WINAPI close(HANDLE h){assert(f.handles.erase(h)==1);f.offsets.erase(h);return hit("close")?FALSE:TRUE;}
inline BOOL WINAPI info(HANDLE h,FILE_INFO_BY_HANDLE_CLASS kind,LPVOID data,DWORD size){assert(f.handles.count(h));const bool root=f.handles[h]=="root";if(hit(kind==FileIdInfo?"info.id":kind==FileBasicInfo?"info.basic":"info.standard"))return FALSE;
 if(kind==FileIdInfo){assert(size==sizeof(FILE_ID_INFO));auto p=static_cast<FILE_ID_INFO*>(data);*p={};p->VolumeSerialNumber=9;const std::uint64_t id=root?100+(f.replacedRoot&&f.calls["create.root"]>1?1:0):200+(f.replacedFile&&f.calls["create.file"]>1?1:0);std::memcpy(p->FileId.Identifier,&id,8);}
 else if(kind==FileBasicInfo){assert(size==sizeof(FILE_BASIC_INFO));auto p=static_cast<FILE_BASIC_INFO*>(data);*p={};p->FileAttributes=root?f.rootAttributes:f.fileAttributes;p->CreationTime.QuadPart=10;p->LastAccessTime.QuadPart=11;p->LastWriteTime.QuadPart=12;p->ChangeTime.QuadPart=(root&&f.changedRoot&&f.calls["info.basic"]>3)||(!root&&f.changedFile&&f.calls["info.basic"]>2)?14:13;}
 else {assert(kind==FileStandardInfo&&size==sizeof(FILE_STANDARD_INFO));auto p=static_cast<FILE_STANDARD_INFO*>(data);*p={};p->NumberOfLinks=root?1:f.links;p->Directory=root||(f.fileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;p->EndOfFile.QuadPart=root?0:f.size>=0?f.size:static_cast<LONGLONG>(f.bytes.size());}return TRUE;}
inline void fileData(WIN32_FIND_DATAW* data,std::size_t index){*data={};assert(index<f.names.size()&&f.names[index].size()<_countof(data->cFileName));std::memcpy(data->cFileName,f.names[index].c_str(),(f.names[index].size()+1)*2);data->dwFileAttributes=f.fileAttributes;}
inline HANDLE WINAPI first(LPCWSTR pattern,FINDEX_INFO_LEVELS level,LPVOID data,FINDEX_SEARCH_OPS search,LPVOID filter,DWORD flags){assert(std::wstring(pattern).find(L"\\*")!=std::wstring::npos&&level==FindExInfoBasic&&search==FindExSearchNameMatch&&!filter&&!flags);if(hit("find.first"))return INVALID_HANDLE_VALUE;if(f.names.empty()){f.last=ERROR_FILE_NOT_FOUND;return INVALID_HANDLE_VALUE;}fileData(static_cast<WIN32_FIND_DATAW*>(data),0);return handle("find");}
inline BOOL WINAPI next(HANDLE h,LPWIN32_FIND_DATAW data){assert(f.handles[h]=="find");if(hit("find.next"))return FALSE;const auto index=++f.offsets[h];if(index>=f.names.size()){f.last=ERROR_NO_MORE_FILES;return FALSE;}fileData(data,index);return TRUE;}
inline BOOL WINAPI findClose(HANDLE h){assert(f.handles.count(h)&&(f.handles[h]=="find"||f.handles[h]=="streams"));f.handles.erase(h);f.offsets.erase(h);return hit("find.close")?FALSE:TRUE;}
inline BOOL WINAPI read(HANDLE h,LPVOID data,DWORD size,LPDWORD count,LPOVERLAPPED overlap){assert(f.handles[h]=="file"&&!overlap);if(hit("read"))return FALSE;const auto remaining=f.bytes.size()-f.offsets[h];*count=f.zeroRead?0:static_cast<DWORD>(std::min<std::size_t>(size,remaining));if(*count)std::memcpy(data,f.bytes.data()+f.offsets[h],*count);f.offsets[h]+=*count;return TRUE;}
inline DWORD WINAPI security(HANDLE h,SE_OBJECT_TYPE type,SECURITY_INFORMATION selected,PSID* owner,PSID* group,PACL* dacl,PACL* sacl,PSECURITY_DESCRIPTOR* out){assert(f.handles[h]=="file"&&type==SE_FILE_OBJECT&&selected==(OWNER_SECURITY_INFORMATION|GROUP_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION)&&!owner&&!group&&!dacl&&!sacl);if(hit("security"))return f.error;auto p=new BYTE[20]{};p[0]=1;p[3]=f.absoluteSecurity?0:0x80;f.allocations.insert(p);*out=p;return 0;}
inline BOOL WINAPI validSecurity(PSECURITY_DESCRIPTOR p){assert(f.allocations.count(p));hit("security.valid");return f.invalidSecurity?FALSE:TRUE;}
inline BOOL WINAPI securityControl(PSECURITY_DESCRIPTOR p,PSECURITY_DESCRIPTOR_CONTROL control,LPDWORD revision){assert(f.allocations.count(p));if(hit("security.control"))return FALSE;*control=static_cast<SECURITY_DESCRIPTOR_CONTROL>(static_cast<BYTE*>(p)[3]<<8);*revision=1;return TRUE;}
inline DWORD WINAPI securityLength(PSECURITY_DESCRIPTOR p){assert(f.allocations.count(p));hit("security.length");return f.securityOversize?2*1024*1024:20;}
inline HLOCAL WINAPI localFree(HLOCAL p){assert(f.allocations.erase(p));delete[] static_cast<BYTE*>(p);return hit("local.free")?p:nullptr;}
inline void streamData(WIN32_FIND_STREAM_DATA* data,std::size_t index){*data={};const auto name=index?L":fixture:$DATA":L"::$DATA";std::memcpy(data->cStreamName,name,(std::wcslen(name)+1)*2);data->StreamSize.QuadPart=3;}
inline HANDLE WINAPI firstStream(LPCWSTR path,STREAM_INFO_LEVELS level,LPVOID data,DWORD flags){assert((std::wstring(path).find(L".lnk")!=std::wstring::npos||std::wstring(path).find(L".LNK")!=std::wstring::npos)&&level==FindStreamInfoStandard&&!flags);if(hit("stream.first"))return INVALID_HANDLE_VALUE;streamData(static_cast<WIN32_FIND_STREAM_DATA*>(data),0);return handle("streams");}
inline BOOL WINAPI nextStream(HANDLE h,LPVOID data){assert(f.handles[h]=="streams");if(hit("stream.next"))return FALSE;const auto index=++f.offsets[h];if(index>=f.streamCount){f.last=ERROR_HANDLE_EOF;return FALSE;}streamData(static_cast<WIN32_FIND_STREAM_DATA*>(data),index);return TRUE;}
inline int WINAPI compare(LPCWCH a,int an,LPCWCH b,int bn,BOOL ignore){assert(ignore);const std::wstring left(a,an<0?std::wcslen(a):static_cast<std::size_t>(an)),right(b,bn<0?std::wcslen(b):static_cast<std::size_t>(bn));if(left.size()!=right.size())return CSTR_LESS_THAN;for(std::size_t i=0;i<left.size();++i)if(std::towlower(left[i])!=std::towlower(right[i]))return CSTR_LESS_THAN;return CSTR_EQUAL;}
}
#define SHGetKnownFolderPath folder_fixture::known
#define CoTaskMemFree folder_fixture::freeTask
#define GetLastError folder_fixture::lastError
#define CreateFileW folder_fixture::create
#define CloseHandle folder_fixture::close
#define GetFileInformationByHandleEx folder_fixture::info
#define FindFirstFileExW folder_fixture::first
#define FindNextFileW folder_fixture::next
#define FindClose folder_fixture::findClose
#define ReadFile folder_fixture::read
#define GetSecurityInfo folder_fixture::security
#define IsValidSecurityDescriptor folder_fixture::validSecurity
#define GetSecurityDescriptorLength folder_fixture::securityLength
#define LocalFree folder_fixture::localFree
#define FindFirstStreamW folder_fixture::firstStream
#define FindNextStreamW folder_fixture::nextStream
#define CompareStringOrdinal folder_fixture::compare

#define GetSecurityDescriptorControl folder_fixture::securityControl
