#include "image_metadata.hpp"
#include "pe_version.hpp"
#include <wintrust.h>
#include <softpub.h>
#include <mscat.h>
#include <wincrypt.h>
#pragma comment(lib,"wintrust.lib")
#pragma comment(lib,"crypt32.lib")
namespace image_metadata {namespace {
struct Failure {DWORD error;};
void need(bool ok,DWORD error=0){if(!ok)throw Failure{error?error:GetLastError()};}
State failed(DWORD error){return error==ERROR_NOT_SUPPORTED?State::Unsupported:error==ERROR_ACCESS_DENIED?State::Denied:error==ERROR_CANCELLED||error==ERROR_REVISION_MISMATCH?State::Stale:State::Failed;}
Identity identity(HANDLE file){FILE_ID_INFO id{};FILE_STANDARD_INFO size{};FILE_BASIC_INFO times{};need(GetFileInformationByHandleEx(file,FileIdInfo,&id,sizeof(id))&&GetFileInformationByHandleEx(file,FileStandardInfo,&size,sizeof(size))&&GetFileInformationByHandleEx(file,FileBasicInfo,&times,sizeof(times)));need(!size.Directory&&!size.DeletePending&&size.EndOfFile.QuadPart>=0,ERROR_INVALID_DATA);FILE_ATTRIBUTE_TAG_INFO tag{};need(GetFileInformationByHandleEx(file,FileAttributeTagInfo,&tag,sizeof(tag)));need(!(tag.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT),ERROR_REPARSE_TAG_INVALID);Identity out;out.file.volume=id.VolumeSerialNumber;std::copy(std::begin(id.FileId.Identifier),std::end(id.FileId.Identifier),out.file.id.begin());out.size=static_cast<std::uint64_t>(size.EndOfFile.QuadPart);out.created=static_cast<std::uint64_t>(times.CreationTime.QuadPart);out.written=static_cast<std::uint64_t>(times.LastWriteTime.QuadPart);return out;}
void seek(HANDLE file,std::uint64_t at){LARGE_INTEGER offset{};offset.QuadPart=static_cast<LONGLONG>(at);need(SetFilePointerEx(file,offset,nullptr,FILE_BEGIN)!=FALSE);}
void bytes(HANDLE file,void* output,DWORD count){DWORD got=0;need(ReadFile(file,output,count,&got,nullptr)&&got==count,ERROR_HANDLE_EOF);}
template<class T>Field<T> error(DWORD code){return {failed(code),{},code};}
Field<USHORT> architecture(HANDLE file,std::uint64_t size,Field<bool>& isDll){try{need(size>=64,ERROR_BAD_EXE_FORMAT);std::array<BYTE,64> dos{};seek(file,0);bytes(file,dos.data(),static_cast<DWORD>(dos.size()));DWORD at=0;std::memcpy(&at,dos.data()+60,4);need(dos[0]=='M'&&dos[1]=='Z'&&at>=64&&at<=size&&size-at>=26,ERROR_BAD_EXE_FORMAT);std::array<BYTE,26> nt{};seek(file,at);bytes(file,nt.data(),static_cast<DWORD>(nt.size()));WORD machine=0,optional=0,characteristics=0,magic=0;std::memcpy(&machine,nt.data()+4,2);std::memcpy(&optional,nt.data()+20,2);std::memcpy(&characteristics,nt.data()+22,2);std::memcpy(&magic,nt.data()+24,2);need(!std::memcmp(nt.data(),"PE\0\0",4)&&optional>=2&&optional<=size-at-24&&(characteristics&IMAGE_FILE_EXECUTABLE_IMAGE),ERROR_BAD_EXE_FORMAT);need((machine==IMAGE_FILE_MACHINE_I386||machine==IMAGE_FILE_MACHINE_ARMNT)?magic==0x10b:(machine==IMAGE_FILE_MACHINE_AMD64||machine==IMAGE_FILE_MACHINE_ARM64)&&magic==0x20b,ERROR_BAD_EXE_FORMAT);isDll={State::Known,(characteristics&IMAGE_FILE_DLL)!=0,0};return {State::Known,machine,0};}catch(const Failure& value){isDll=error<bool>(value.error);return error<USHORT>(value.error);}}
Field<std::wstring> digest(HANDLE file,std::uint64_t size,const Cancel& cancel){BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;struct Close {BCRYPT_ALG_HANDLE& algorithm;BCRYPT_HASH_HANDLE& hash;~Close(){if(hash)BCryptDestroyHash(hash);if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);}} close{algorithm,hash};try{need(size<=512ull*1024*1024,ERROR_FILE_TOO_LARGE);need(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0&&BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0,ERROR_GEN_FAILURE);seek(file,0);std::array<BYTE,65536> buffer{};std::uint64_t at=0;const auto deadline=GetTickCount64()+5000;while(at<size){need(!(cancel&&cancel()),ERROR_CANCELLED);need(GetTickCount64()<deadline,ERROR_TIMEOUT);const auto count=static_cast<DWORD>(std::min<std::uint64_t>(buffer.size(),size-at));bytes(file,buffer.data(),count);need(BCryptHashData(hash,buffer.data(),count,0)>=0,ERROR_GEN_FAILURE);at+=count;}std::array<BYTE,32> value{};need(BCryptFinishHash(hash,value.data(),static_cast<ULONG>(value.size()),0)>=0,ERROR_GEN_FAILURE);const wchar_t hex[]=L"0123456789abcdef";std::wstring text;for(auto b:value){text+=hex[b>>4];text+=hex[b&15];}return {State::Known,std::move(text),0};}catch(const Failure& value){return error<std::wstring>(value.error);}}
Field<std::wstring> certificate(PCCERT_CONTEXT cert,DWORD flags,DWORD type=CERT_NAME_SIMPLE_DISPLAY_TYPE,void* attribute=nullptr){const auto count=CertGetNameStringW(cert,type,flags,attribute,nullptr,0);if(count<2||count>4096)return error<std::wstring>(ERROR_INVALID_DATA);std::wstring value(count,L'\0');if(CertGetNameStringW(cert,type,flags,attribute,value.data(),count)!=count||value.back()!=0)return error<std::wstring>(ERROR_INVALID_DATA);value.pop_back();return {State::Known,std::move(value),0};}
bool signature(WINTRUST_DATA& trust,Facts& out,bool catalog){trust.dwUIChoice=WTD_UI_NONE;trust.fdwRevocationChecks=WTD_REVOKE_NONE;trust.dwStateAction=WTD_STATEACTION_VERIFY;trust.dwProvFlags=WTD_CACHE_ONLY_URL_RETRIEVAL|WTD_REVOCATION_CHECK_NONE|WTD_DISABLE_MD2_MD4;GUID action=WINTRUST_ACTION_GENERIC_VERIFY_V2;const auto status=WinVerifyTrust(reinterpret_cast<HWND>(INVALID_HANDLE_VALUE),&action,&trust);struct Close {WINTRUST_DATA& data;GUID& action;~Close(){data.dwStateAction=WTD_STATEACTION_CLOSE;WinVerifyTrust(reinterpret_cast<HWND>(INVALID_HANDLE_VALUE),&action,&data);}} close{trust,action};out.signature=status==0?Field<std::wstring>{State::Known,catalog?L"Catalog signature verified (local cache; revocation not checked)":L"Embedded signature verified (local cache; revocation not checked)",0}:status==TRUST_E_NOSIGNATURE?Field<std::wstring>{State::Empty,L"No embedded signature; catalog signing not evaluated",static_cast<DWORD>(status)}:Field<std::wstring>{State::Failed,L"Embedded signature could not be verified",static_cast<DWORD>(status)};out.signer=out.issuer=out.signerOrganization={State::Empty,L"Not available",0};if(auto provider=WTHelperProvDataFromStateData(trust.hWVTStateData))if(auto signer=WTHelperGetProvSignerFromChain(provider,0,FALSE,0))if(signer->csCertChain&&signer->pasCertChain&&signer->pasCertChain[0].pCert){out.signer=certificate(signer->pasCertChain[0].pCert,0);out.issuer=certificate(signer->pasCertChain[0].pCert,CERT_NAME_ISSUER_FLAG);if(status==0){char organization[]=szOID_ORGANIZATION_NAME;out.signerOrganization=certificate(signer->pasCertChain[0].pCert,0,CERT_NAME_ATTR_TYPE,organization);}}return status==0;}
bool embeddedSignature(const Lease& lease,Facts& out){
 WINTRUST_FILE_INFO file{sizeof(file)};file.pcwszFilePath=lease.path.c_str();file.hFile=lease.file.value;
 WINTRUST_DATA trust{sizeof(trust)};trust.dwUnionChoice=WTD_CHOICE_FILE;trust.pFile=&file;
 return signature(trust,out,false);
}
bool catalogSignature(const Lease& lease,const wchar_t* algorithm,Facts& out,const Cancel& cancel){
 struct Context {HCATADMIN admin=nullptr;~Context(){if(admin)CryptCATAdminReleaseContext(admin,0);}} context;
 if(!CryptCATAdminAcquireContext2(&context.admin,nullptr,algorithm,nullptr,0))return false;
 const HANDLE file=lease.file.value;
 DWORD size=0;
 seek(file,0);
 CryptCATAdminCalcHashFromFileHandle2(context.admin,file,&size,nullptr,0);
 if(!size||size>64)return false;
 std::array<BYTE,64> hash{};
 seek(file,0);
 if(!CryptCATAdminCalcHashFromFileHandle2(context.admin,file,&size,hash.data(),0)||size>hash.size())return false;
 const wchar_t hex[]=L"0123456789ABCDEF";
 std::wstring tag;
 for(DWORD i=0;i<size;++i){tag+=hex[hash[i]>>4];tag+=hex[hash[i]&15];}
 struct Catalog {HCATADMIN admin;HCATINFO info;~Catalog(){if(info)CryptCATAdminReleaseCatalogContext(admin,info,0);}};
 Catalog catalog{context.admin,CryptCATAdminEnumCatalogFromHash(context.admin,hash.data(),size,0,nullptr)};
 while(catalog.info){
  if(cancel&&cancel())return false;
  CATALOG_INFO details{sizeof(details)};
  if(CryptCATCatalogInfoFromContext(catalog.info,&details,0)){
   WINTRUST_CATALOG_INFO member{sizeof(member)};
   member.pcwszCatalogFilePath=details.wszCatalogFile;member.pcwszMemberTag=tag.c_str();
   member.pcwszMemberFilePath=lease.path.c_str();member.hMemberFile=file;
   member.pbCalculatedFileHash=hash.data();member.cbCalculatedFileHash=size;member.hCatAdmin=context.admin;
   WINTRUST_DATA trust{sizeof(trust)};trust.dwUnionChoice=WTD_CHOICE_CATALOG;trust.pCatalog=&member;
   Facts candidate;
   if(signature(trust,candidate,true)){
    out.signature=std::move(candidate.signature);out.signer=std::move(candidate.signer);
    out.issuer=std::move(candidate.issuer);out.signerOrganization=std::move(candidate.signerOrganization);
    return true;
   }
  }
  catalog.info=CryptCATAdminEnumCatalogFromHash(context.admin,hash.data(),size,0,&catalog.info);
 }
 return false;
}
std::wstring physicalPath(const std::wstring& path){
#if !defined(_WIN64)
 BOOL wow=FALSE;need(IsWow64Process(GetCurrentProcess(),&wow)!=FALSE);if(wow){wchar_t root[32768]{};const auto count=GetSystemWindowsDirectoryW(root,32768);need(count&&count<32768,ERROR_BAD_PATHNAME);const auto prefix=std::wstring(root)+L"\\System32";if(path.size()>=prefix.size()&&CompareStringOrdinal(path.data(),static_cast<int>(prefix.size()),prefix.data(),static_cast<int>(prefix.size()),TRUE)==CSTR_EQUAL&&(path.size()==prefix.size()||path[prefix.size()]==L'\\'))return std::wstring(root)+L"\\Sysnative"+path.substr(prefix.size());}
#endif
 return path;
}
}
Opened open(const std::wstring& input){try{need(startup_recovery::storage::path(input)&&input.back()!=L'\\',ERROR_INVALID_NAME);const auto path=physicalPath(input);need(path[0]!=L'\\',ERROR_NOT_SUPPORTED);const auto drive=GetDriveTypeW(path.substr(0,3).c_str());need(drive!=DRIVE_REMOTE,ERROR_NOT_SUPPORTED);const auto slash=path.find_last_of(L'\\');need(slash!=path.npos&&slash+1<path.size(),ERROR_INVALID_NAME);auto lease=std::make_shared<Lease>();std::size_t end=2;for(;;){const auto prefix=path.substr(0,end==2?3:end);startup_recovery::storage::Handle parent(CreateFileW(prefix.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));need(parent.value!=INVALID_HANDLE_VALUE);FILE_ATTRIBUTE_TAG_INFO tag{};need(GetFileInformationByHandleEx(parent.value,FileAttributeTagInfo,&tag,sizeof(tag)));need(!(tag.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT),ERROR_REPARSE_TAG_INVALID);need((tag.FileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0,ERROR_DIRECTORY);lease->parents.push_back(std::move(parent));need(lease->parents.size()<=256,ERROR_BUFFER_OVERFLOW);if(end==slash)break;end=path.find(L'\\',end+1);need(end!=path.npos&&end<=slash,ERROR_INVALID_NAME);}lease->file=startup_recovery::storage::Handle(CreateFileW(path.c_str(),GENERIC_READ|FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));need(lease->file.value!=INVALID_HANDLE_VALUE);lease->identity=identity(lease->file.value);std::vector<wchar_t> final(32768);const auto count=GetFinalPathNameByHandleW(lease->file.value,final.data(),static_cast<DWORD>(final.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);need(count&&count<final.size(),ERROR_BAD_PATHNAME);lease->path.assign(final.data(),count);return {State::Known,0,std::move(lease)};}catch(const Failure& value){return {failed(value.error),value.error,{}};}catch(...){return {State::Failed,ERROR_NOT_ENOUGH_MEMORY,{}};}}
// Inventory-only lookup. Catalog evidence does not change action authorization.
Facts readPublisher(const std::wstring& absolutePath,const Cancel& cancel){
 const auto opened=open(absolutePath);
 if(!opened.lease)return {};
 const auto& lease=*opened.lease;
 try{
  if((cancel&&cancel())||lease.identity.size>512ull*1024*1024)return {};
  Facts out;
  out.machine=architecture(lease.file.value,lease.identity.size,out.isDll);
  if(out.machine.state!=State::Known)return {};
  seek(lease.file.value,0);
  if(!embeddedSignature(lease,out)&&
     !catalogSignature(lease,BCRYPT_SHA256_ALGORITHM,out,cancel))
   catalogSignature(lease,BCRYPT_SHA1_ALGORITHM,out,cancel);
  if((cancel&&cancel())||!(identity(lease.file.value)==lease.identity))return {};
  out.state=State::Known;
  return out;
 }catch(const Failure&){return {};}
}
Facts read(const std::shared_ptr<Lease>& lease,const Cancel& cancel){Facts out;try{need(lease&&lease->file.value!=INVALID_HANDLE_VALUE,ERROR_INVALID_HANDLE);std::lock_guard<std::mutex> lock(lease->mutex);out.path=lease->path;out.identity=lease->identity;need(!(cancel&&cancel()),ERROR_CANCELLED);need(identity(lease->file.value)==lease->identity,ERROR_REVISION_MISMATCH);out.machine=architecture(lease->file.value,lease->identity.size,out.isDll);out.sha256=digest(lease->file.value,lease->identity.size,cancel);need(out.sha256.error!=ERROR_CANCELLED,ERROR_CANCELLED);need(!(cancel&&cancel()),ERROR_CANCELLED);auto version=read_pe_version(lease->file.value,lease->identity.size);out.company=std::move(version.company);out.version=std::move(version.version);need(!(cancel&&cancel()),ERROR_CANCELLED);if(lease->identity.size>512ull*1024*1024)out.signature=out.signer=out.issuer=out.signerOrganization=error<std::wstring>(ERROR_FILE_TOO_LARGE);else{seek(lease->file.value,0);embeddedSignature(*lease,out);}need(!(cancel&&cancel()),ERROR_CANCELLED);need(identity(lease->file.value)==lease->identity,ERROR_REVISION_MISMATCH);out.state=State::Known;return out;}catch(const Failure& value){out.state=failed(value.error);out.error=value.error;out.machine=error<USHORT>(value.error);out.isDll=error<bool>(value.error);out.sha256=out.company=out.version=out.signature=out.signer=out.issuer=out.signerOrganization=error<std::wstring>(value.error);return out;}catch(...){out.state=State::Failed;out.error=ERROR_NOT_ENOUGH_MEMORY;out.machine=error<USHORT>(out.error);out.isDll=error<bool>(out.error);out.sha256=out.company=out.version=out.signature=out.signer=out.issuer=out.signerOrganization=error<std::wstring>(out.error);return out;}}
}
