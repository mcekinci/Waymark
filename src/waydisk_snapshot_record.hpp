#pragma once
// Included after the image engine and VSS support.
#include <aclapi.h>
#include <sddl.h>
#pragma comment(lib,"advapi32.lib")

namespace snapshot_record {
constexpr wchar_t securityText[]=L"O:BAD:P(A;;FA;;;SY)(A;;FA;;;BA)";
struct Security {
 PSECURITY_DESCRIPTOR value=nullptr;
 ~Security(){if(value)LocalFree(value);}
};

inline bool protectedRecord(HANDLE handle,bool directory){
 FILE_ATTRIBUTE_TAG_INFO attributes{};
 if(!GetFileInformationByHandleEx(handle,FileAttributeTagInfo,&attributes,sizeof(attributes))||
    bool(attributes.FileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=directory||
    (attributes.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
 if(!directory){BY_HANDLE_FILE_INFORMATION info{};if(!GetFileInformationByHandle(handle,&info)||info.nNumberOfLinks!=1)return false;}
 Security descriptor;PSID owner=nullptr;PACL acl=nullptr;
 if(GetSecurityInfo(handle,SE_FILE_OBJECT,OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,&owner,nullptr,&acl,nullptr,&descriptor.value)!=ERROR_SUCCESS||
    !owner||(!IsWellKnownSid(owner,WinBuiltinAdministratorsSid)&&!IsWellKnownSid(owner,WinLocalSystemSid))||!acl||acl->AceCount!=2)return false;
 SECURITY_DESCRIPTOR_CONTROL control=0;DWORD revision=0;
 if(!GetSecurityDescriptorControl(descriptor.value,&control,&revision)||!(control&SE_DACL_PROTECTED))return false;
 bool system=false,administrators=false;
 for(DWORD i=0;i<acl->AceCount;++i){
  void* entry=nullptr;if(!GetAce(acl,i,&entry))return false;
  const auto ace=static_cast<const ACCESS_ALLOWED_ACE*>(entry);
  if(ace->Header.AceType!=ACCESS_ALLOWED_ACE_TYPE||ace->Header.AceFlags!=0||ace->Mask!=FILE_ALL_ACCESS)return false;
  auto sid=const_cast<DWORD*>(&ace->SidStart);
  system|=IsWellKnownSid(sid,WinLocalSystemSid)!=FALSE;
  administrators|=IsWellKnownSid(sid,WinBuiltinAdministratorsSid)!=FALSE;
 }
 return system&&administrators;
}

// Length-prefix each field so every snapshot set is bound to its image and source.
inline std::string contents(const std::wstring& imagePath,const std::wstring& source,const std::vector<std::wstring>& snapshots){
 std::string data="WayDisk snapshots 1\n";
 const auto add=[&](const std::wstring& value){const auto bytes=image::utf8(value);data+=std::to_string(bytes.size())+"\n"+bytes;};
 add(imagePath);add(source);
 for(const auto& snapshot:snapshots)add(snapshot);
 return data;
}
template<class OnMatch> inline bool withAuthorized(const std::string& expected,const std::string& protectedContents,OnMatch matched){
 return !expected.empty()&&expected==protectedContents&&matched();
}

inline bool access(const std::wstring& path,const std::wstring& source,const std::vector<std::wstring>& snapshots,bool create,bool discard=false){
 if(snapshots.empty())return true;
 try{
  wchar_t windows[MAX_PATH]{};
  const UINT length=GetSystemWindowsDirectoryW(windows,MAX_PATH);
  if(length<4||length>=MAX_PATH||windows[1]!=L':'||windows[2]!=L'\\')return false;
  const auto base=std::filesystem::path(std::wstring(windows,3))/L"ProgramData";
  image::Handle basePin;image::pinJournalFolder(basePin,base);
  const auto folder=base/L"WaymarkDiskSnapshotRecords";
  Security security;
  if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(securityText,SDDL_REVISION_1,&security.value,nullptr))return false;
  SECURITY_ATTRIBUTES attributes{sizeof(attributes),security.value,FALSE};
  if(create&&!CreateDirectoryW(folder.c_str(),&attributes)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
  image::Handle directory(CreateFileW(folder.c_str(),READ_CONTROL|FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
  if(!directory.valid()||!protectedRecord(directory.h,true))return false;
  const auto data=contents(image::fullPath(path),source,snapshots);
  if(data.size()>65536)return false;
  image::Sha256 hash;hash.add(reinterpret_cast<const BYTE*>(data.data()),DWORD(data.size()));
  const auto file=folder/(image::hex(hash.finish())+L".record");
  image::Handle handle(CreateFileW(file.c_str(),READ_CONTROL|(create?GENERIC_WRITE|DELETE:GENERIC_READ|(discard?DELETE:0)),FILE_SHARE_READ,
      create?&attributes:nullptr,create?CREATE_NEW:OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
  if(!handle.valid())return false;
  FILE_DISPOSITION_INFO remove{TRUE};
  if(create){
   const bool saved=protectedRecord(handle.h,false)&&image::writeText(handle.h,data)&&FlushFileBuffers(handle.h);
   if(!saved)SetFileInformationByHandle(handle.h,FileDispositionInfo,&remove,sizeof(remove));
   return saved;
  }
  if(!protectedRecord(handle.h,false))return false;
  std::string recorded(data.size()+1,'\0');DWORD got=0;
  if(!ReadFile(handle.h,recorded.data(),DWORD(recorded.size()),&got,nullptr))return false;
  recorded.resize(got);
  return withAuthorized(data,recorded,[&]{return !discard||(live::removeSnapshots(snapshots)&&
      SetFileInformationByHandle(handle.h,FileDispositionInfo,&remove,sizeof(remove))!=FALSE);});
 }catch(const std::exception&){return false;}
}
}
