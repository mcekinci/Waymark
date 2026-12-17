#pragma once
#include "network_catalog_runtime.hpp"
#include "install_plan.hpp"
#include "secure_launch.hpp"
#include <algorithm>
#include <atomic>
#include <sstream>
#include <functional>
#include <regex>
#include <setupapi.h>
#include <softpub.h>
#include <wincrypt.h>
#include <winhttp.h>
#include <wintrust.h>
#include <map>
#include <mutex>
#include "atomic_text_save.hpp"
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"crypt32.lib")
#pragma comment(lib,"setupapi.lib")
#pragma comment(lib,"winhttp.lib")
#pragma comment(lib,"wintrust.lib")

namespace network_catalog {
struct Download {
 fs::path destination;
 Row current;
 std::uint64_t bytes=0,total=0,transferred=0,started=0;
 size_t index=0,count=0,verified=0,reused=0,failed=0;
 bool portable=false,checking=true,expanding=false,done=false,cancelled=false,stopped=false;
 struct Failure {std::string id,name,reason;};
 std::vector<Failure> failures;
};
using Progress=std::function<void(const Download&)>;
using ByteProgress=std::function<void(std::uint64_t)>;
using Cancel=std::atomic_bool;

inline constexpr std::string_view dialog="https://www.catalog.update.microsoft.com/DownloadDialog.aspx";
inline bool allowedDownload(std::string_view url){
 constexpr std::string_view prefix="https://", suffix=".download.windowsupdate.com";
 if(url.substr(0,prefix.size())!=prefix||url.size()>4096||
    url.find_first_of("\\?#")!=url.npos)return false;
 for(unsigned char c:url)if(c<=32||c>126)return false;
 url.remove_prefix(prefix.size());
 const auto slash=url.find('/');
 if(slash==url.npos)return false;
 const auto host=url.substr(0,slash);
 if(host.empty()||host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-")!=host.npos)return false;
 std::string name(host), path(url.substr(slash));
 for(char& c:name)c=static_cast<char>(tolower(static_cast<unsigned char>(c)));
 for(char& c:path)c=static_cast<char>(tolower(static_cast<unsigned char>(c)));
 return (name==suffix.substr(1)||(name.size()>suffix.size()&&name.compare(name.size()-suffix.size(),suffix.size(),suffix)==0))&&
        path.size()>=4&&path.compare(path.size()-4,4,".cab")==0;
}
inline bool acceptedStatus(unsigned status){return status==200;}
inline std::string dialogUrl(const std::string& body){
 static const std::regex assignment(R"(downloadInformation\[\d+\]\.files\[\d+\]\.url\s*=\s*(['"])([^'"\s<>]+)\1\s*;)");
 std::string url;
 for(std::sregex_iterator it(body.begin(),body.end(),assignment),end;it!=end;++it){
  const auto next=(*it)[2].str();
  if(!allowedDownload(next)||(!url.empty()&&url!=next))return {};
  url=next;
 }
 return url;
}
inline void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
inline void active(const Cancel& cancel){check(!cancel.load(),"Download cancelled.");}
struct Http {
 HINTERNET handle=nullptr;
 explicit Http(HINTERNET value):handle(value){check(handle!=nullptr,"Could not open a Microsoft Catalog connection.");}
 ~Http(){WinHttpCloseHandle(handle);}
 Http(const Http&)=delete;
 Http& operator=(const Http&)=delete;
};
inline std::uint64_t fetch(std::string_view url,std::uint64_t maximum,std::string body,
                           std::ostream& out,const Cancel& cancel,bool cabinet,const ByteProgress& progress={}){
 active(cancel);
 check(cabinet?allowedDownload(url):url==dialog,"Catalog URL is outside the allow-list.");
 const auto slash=url.find('/',8);
 const std::wstring host(url.begin()+8,url.begin()+slash),path(url.begin()+slash,url.end());
 const auto expires=GetTickCount64()+(cabinet?120000:20000);
 Http session(WinHttpOpen(L"Waymark/" WAYMARK_VERSION_TEXT,WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                          WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
 check(WinHttpSetTimeouts(session.handle,8000,8000,8000,8000)!=FALSE,"Could not set Catalog timeouts.");
 Http connection(WinHttpConnect(session.handle,host.c_str(),INTERNET_DEFAULT_HTTPS_PORT,0));
 Http request(WinHttpOpenRequest(connection.handle,cabinet?L"GET":L"POST",path.c_str(),nullptr,
                               WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE));
 DWORD flags=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
 check(WinHttpSetOption(request.handle,WINHTTP_OPTION_DISABLE_FEATURE,&flags,sizeof(flags))!=FALSE,
       "Could not set Catalog request policy.");
 const DWORD bytes=static_cast<DWORD>(body.size());
 check(WinHttpSendRequest(request.handle,cabinet?WINHTTP_NO_ADDITIONAL_HEADERS:
                          L"Content-Type: application/x-www-form-urlencoded",cabinet?0:DWORD(-1),
                          cabinet?WINHTTP_NO_REQUEST_DATA:body.data(),bytes,bytes,0)!=FALSE,
       "Could not send the Microsoft Catalog request.");
 active(cancel);
 check(WinHttpReceiveResponse(request.handle,nullptr)!=FALSE,"Could not read the Microsoft Catalog response.");
 DWORD status=0,length=sizeof(status);
 check(WinHttpQueryHeaders(request.handle,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                           WINHTTP_HEADER_NAME_BY_INDEX,&status,&length,WINHTTP_NO_HEADER_INDEX)&&acceptedStatus(status),
       "Unexpected Microsoft Catalog response. Redirects are refused.");
 wchar_t header[32]{};
 length=sizeof(header);
 if(WinHttpQueryHeaders(request.handle,WINHTTP_QUERY_CONTENT_LENGTH,WINHTTP_HEADER_NAME_BY_INDEX,
                        header,&length,WINHTTP_NO_HEADER_INDEX)){
  wchar_t* end=nullptr;
  const auto count=wcstoull(header,&end,10);
  check(end!=header&&!*end&&count&&count<=maximum,"Catalog response exceeds its size limit.");
 }else check(GetLastError()==ERROR_WINHTTP_HEADER_NOT_FOUND,"Invalid Catalog response length.");
 char buffer[65536];
 std::uint64_t total=0;
 for(;;){
  active(cancel);
  check(GetTickCount64()<expires,"The Microsoft Catalog request timed out.");
  DWORD count=0;
  check(WinHttpReadData(request.handle,buffer,static_cast<DWORD>((std::min)(std::uint64_t(sizeof(buffer)),maximum-total+1)),&count)!=FALSE,
        "Microsoft Catalog download was interrupted.");
  active(cancel);
  check(GetTickCount64()<expires,"The Microsoft Catalog request timed out.");
  if(!count)return total;
  total+=count;
  check(total<=maximum,"Catalog response exceeds its size limit.");
  check(bool(out.write(buffer,count)),"Could not write the Catalog download.");
  if(progress)progress(total);
 }
}
inline std::string resolve(const Row& row,const Cancel& cancel){
 check(updateId(row.id),"Invalid Catalog update ID.");
 const auto body="updateIDs=%5B%7B%22size%22%3A0%2C%22languages%22%3A%22%22%2C%22uidInfo%22%3A%22"+
    row.id+"%22%2C%22updateID%22%3A%22"+row.id+"%22%7D%5D";
 std::ostringstream response;
 fetch(dialog,2*1024*1024,body,response,cancel,false);
 auto url=dialogUrl(response.str());
 check(!url.empty(),"Microsoft Catalog did not return one allowed CAB URL.");
 return url;
}

inline std::string digest(const fs::path& file,const Cancel& cancel){
 const DWORD attributes=GetFileAttributesW(file.c_str());
 if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))return {};
 std::ifstream in(file,std::ios::binary);
 if(!in)return {};
 HCRYPTPROV provider=0;
 if(!CryptAcquireContextW(&provider,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT))return {};
 HCRYPTHASH hash=0;
 bool ok=CryptCreateHash(provider,CALG_SHA_256,0,0,&hash)!=FALSE;
 char buffer[65536];
 while(ok&&!cancel.load()&&in){
  in.read(buffer,sizeof(buffer));
  ok=CryptHashData(hash,reinterpret_cast<const BYTE*>(buffer),static_cast<DWORD>(in.gcount()),0)!=FALSE;
 }
 BYTE bytes[32]{};
 DWORD size=sizeof(bytes);
 ok=ok&&!cancel.load()&&in.eof()&&!in.bad()&&CryptGetHashParam(hash,HP_HASHVAL,bytes,&size,0)&&size==32;
 if(hash)CryptDestroyHash(hash);
 CryptReleaseContext(provider,0);
 if(!ok)return {};
 constexpr char hex[]="0123456789abcdef";
 std::string result;
 for(auto byte:bytes){result+=hex[byte>>4];result+=hex[byte&15];}
 return result;
}
inline bool microsoftRoot(PCCERT_CONTEXT cert){
 if(!cert)return false;
 // Microsoft PKI Services repository and Trusted Root Program legacy root list.
 constexpr std::string_view pins[]={
  "cdd4eeae6000ac7f40c3802c171e30148030c072",
  "3b1efd3a66ea28b16697394703a72ca340a05bd5",
  "8f43288ad272f3103b6fb1428485ea3014c0bcfe",
  "06f1aa330b927b753a40e68cdf22e34bcbef3352"
 };
 BYTE thumb[20]{};
 DWORD size=sizeof(thumb);
 if(!CertGetCertificateContextProperty(cert,CERT_SHA1_HASH_PROP_ID,thumb,&size)||size!=sizeof(thumb))return false;
 constexpr char hex[]="0123456789abcdef";
 std::string identity;
 for(auto byte:thumb){identity+=hex[byte>>4];identity+=hex[byte&15];}
 return std::find(std::begin(pins),std::end(pins),identity)!=std::end(pins);
}
inline bool microsoftSignature(const fs::path& cabinet,bool* trusted=nullptr){
 WINTRUST_FILE_INFO file{};
 file.cbStruct=sizeof(file);
 file.pcwszFilePath=cabinet.c_str();
 WINTRUST_DATA trust{};
 trust.cbStruct=sizeof(trust);
 trust.dwUIChoice=WTD_UI_NONE;
 trust.dwUnionChoice=WTD_CHOICE_FILE;
 trust.pFile=&file;
 trust.dwStateAction=WTD_STATEACTION_VERIFY;
 trust.dwProvFlags=WTD_CACHE_ONLY_URL_RETRIEVAL;
 GUID policy=WINTRUST_ACTION_GENERIC_VERIFY_V2;
 bool accepted=false;
 const bool valid=WinVerifyTrust(nullptr,&policy,&trust)==ERROR_SUCCESS;
 if(trusted)*trusted=valid;
 if(valid){
  const auto provider=WTHelperProvDataFromStateData(trust.hWVTStateData);
  const auto signer=provider?WTHelperGetProvSignerFromChain(provider,0,FALSE,0):nullptr;
  const auto cert=signer?WTHelperGetProvCertFromChain(signer,0):nullptr;
  if(cert&&cert->pCert){
   wchar_t organization[128]{},commonName[128]{};
   CertGetNameStringW(cert->pCert,CERT_NAME_ATTR_TYPE,0,const_cast<char*>(szOID_ORGANIZATION_NAME),organization,_countof(organization));
   CertGetNameStringW(cert->pCert,CERT_NAME_ATTR_TYPE,0,const_cast<char*>(szOID_COMMON_NAME),commonName,_countof(commonName));
   const auto root=signer->csCertChain?WTHelperGetProvCertFromChain(signer,signer->csCertChain-1):nullptr;
   accepted=root&&microsoftRoot(root->pCert)&&wcscmp(organization,L"Microsoft Corporation")==0&&
       (wcscmp(commonName,L"Microsoft Windows Hardware Compatibility Publisher")==0||
        wcscmp(commonName,L"Microsoft Windows")==0||wcscmp(commonName,L"Microsoft Corporation")==0);
  }
 }
 trust.dwStateAction=WTD_STATEACTION_CLOSE;
 WinVerifyTrust(nullptr,&policy,&trust);
 return accepted;
}
inline bool safePath(const std::wstring& name){
 if(!install_plan::safeRelative(name))return false;
 for(const auto& component:fs::path(name)){
  const auto part=component.wstring();
  if(part.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_ .+(){}-")!=part.npos)return false;
  auto stem=part.substr(0,part.find(L'.'));
  while(!stem.empty()&&stem.back()==L' ')stem.pop_back();
  for(auto& c:stem)c=static_cast<wchar_t>(towupper(c));
  if(stem==L"CON"||stem==L"PRN"||stem==L"AUX"||stem==L"NUL"||
     (stem.size()==4&&(stem.substr(0,3)==L"COM"||stem.substr(0,3)==L"LPT")&&stem[3]>=L'0'&&stem[3]<=L'9'))return false;
 }
 return true;
}
struct Cabinet {
 fs::path root;
 const Cancel& cancel;
 std::uint64_t limit;
 std::uint64_t size=0;
 std::set<std::wstring,install_plan::PathLess> files{};
};
inline UINT CALLBACK cabinetFile(PVOID context,UINT event,UINT_PTR first,UINT_PTR){
 auto& cab=*static_cast<Cabinet*>(context);
 if(cab.cancel.load())return event==SPFILENOTIFY_FILEINCABINET?FILEOP_ABORT:ERROR_CANCELLED;
 try{
  if(event==SPFILENOTIFY_FILEINCABINET){
   auto& file=*reinterpret_cast<FILE_IN_CABINET_INFO_W*>(first);
   const std::wstring name=file.NameInCabinet;
   if(cab.files.size()>=8192||!safePath(name)||!cab.files.insert(name).second||
      _wcsicmp(name.c_str(),L"PROVENANCE.json")==0||file.FileSize>cab.limit-cab.size)return FILEOP_ABORT;
   const auto out=cab.root/name;
   if(out.native().size()>=_countof(file.FullTargetName))return FILEOP_ABORT;
   fs::create_directories(out.parent_path());
   if(fs::exists(out))return FILEOP_ABORT;
   cab.size+=file.FileSize;
   wcscpy_s(file.FullTargetName,out.c_str());
   return FILEOP_DOIT;
  }
  if(event==SPFILENOTIFY_FILEEXTRACTED)return reinterpret_cast<FILEPATHS_W*>(first)->Win32Error;
  if(event==SPFILENOTIFY_NEEDNEWCABINET)return ERROR_INVALID_DATA;
 }catch(...){return event==SPFILENOTIFY_FILEINCABINET?FILEOP_ABORT:ERROR_INVALID_DATA;}
 return NO_ERROR;
}
inline std::string infText(const fs::path& path){
 auto data=readBounded(path,16*1024*1024);
 if(data.size()>=2&&((data.substr(0,2)=="\xff\xfe")||(data.substr(0,2)=="\xfe\xff"))){
  const size_t low=static_cast<unsigned char>(data[0])==0xff?0:1;
  std::string ascii;
  for(size_t i=2;i+1<data.size();i+=2)ascii+=data[i+1-low]==0?data[i+low]:'?';
  data=std::move(ascii);
 }
 // Some signed INFs use a nonbreaking space before a model hardware ID.
 for(char& c:data)if(static_cast<unsigned char>(c)==0xa0)c=' ';
 return data;
}
inline std::string infToken(std::string value){
 const auto first=value.find_first_not_of(" \t\r\"");
 if(first==value.npos)return {};
 value=value.substr(first,value.find_last_not_of(" \t\r\"")-first+1);
 for(auto& c:value)c=static_cast<char>(toupper(static_cast<unsigned char>(c)));
 return value;
}
inline bool matchingInf(const fs::path& root,const std::set<std::wstring,install_plan::PathLess>& files,
                        const std::set<std::string>& expected,const Cancel& cancel,std::string_view arch={}){
 auto remaining=expected;
 for(const auto& file:files){
  active(cancel);
  if(_wcsicmp(fs::path(file).extension().c_str(),L".inf")!=0)continue;
  const auto text=infText(root/file);
  std::istringstream declarations(text);
  std::string line,section;
  std::set<std::string> models;
  bool network=false;
  while(std::getline(declarations,line)){
   if(line.size()>8192)continue;
   const auto token=infToken(line.substr(0,line.find(';')));
   if(token.size()>2&&token.front()=='['&&token.back()==']'){section=token.substr(1,token.size()-2);continue;}
   const auto eq=token.find('=');
   if(eq==token.npos)continue;
   if(section=="VERSION"&&infToken(token.substr(0,eq))=="CLASS"&&infToken(token.substr(eq+1))=="NET")network=true;
   if(section!="MANUFACTURER")continue;
   std::istringstream fields(token.substr(eq+1));
   std::string base,decoration;
   std::getline(fields,base,',');
   base=infToken(base);
   if(base.empty())continue;
   if(fields.eof())models.insert(base);
   while(std::getline(fields,decoration,',')){
    decoration=infToken(decoration);
    const auto platform=decoration.substr(0,decoration.find('.'));
    if(platform=="NT"||(platform=="NTAMD64"&&arch=="X64")||(platform=="NTX86"&&arch=="X86")||arch.empty())
     models.insert(base+"."+decoration);
   }
  }
  if(!network||models.empty())continue;
  std::istringstream lines(text);
  section.clear();
  while(std::getline(lines,line)){
   if(line.size()>8192)continue;
   const auto token=infToken(line.substr(0,line.find(';')));
   if(token.size()>2&&token.front()=='['&&token.back()==']'){section=token.substr(1,token.size()-2);continue;}
   if(!models.count(section))continue;
   const auto eq=token.find('=');
   if(eq==token.npos)continue;
   const auto comma=token.find(',',eq+1);
   if(comma==token.npos)continue;
   std::istringstream ids(token.substr(comma+1));
   std::string id;
   while(std::getline(ids,id,',')){
    remaining.erase(infToken(id));
    if(remaining.empty())return true;
   }
  }
 }
 return false;
}
inline void verifyCab(const fs::path& path,const Row& row,const Cancel& cancel){
 check(fs::file_size(path)==row.bytes&&digest(path,cancel)==row.digest,"CAB size or SHA-256 does not match the inventory.");
 active(cancel);
 check(microsoftSignature(path),"CAB Microsoft signature could not be verified.");
}
inline bool installed(const fs::path& target,const Row& row,const Cancel& cancel,
                      std::set<std::wstring,install_plan::PathLess>* files=nullptr){
 if(!plainFolders(target))return false;
 const auto attributes=GetFileAttributesW(target.c_str());
 if(attributes==INVALID_FILE_ATTRIBUTES||!(attributes&FILE_ATTRIBUTE_DIRECTORY)||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
 if(GetFileAttributesW((target/L"PROVENANCE.json").c_str())&FILE_ATTRIBUTE_REPARSE_POINT)return false;
 const auto bytes=readBounded(target/L"PROVENANCE.json",2*1024*1024);
 Json json(bytes);
 std::string origin,sha;
 size_t count=0;
 return object(json,[&](const auto& key){
  if(key=="origin")return json.string(origin);
  if(key=="archive_sha256")return json.string(sha);
  if(key!="files")return json.skip();
  return list(json,[&]{
   std::string name,expected;
   if(!object(json,[&](const auto& field){
    if(field=="name")return json.string(name);
    if(field=="sha256")return json.string(expected);
    return json.skip();
   }))return false;
   std::replace(name.begin(),name.end(),'/','\\');
   const auto path=fs::u8path(name);
   if(++count>8192||!safePath(path.native())||!hexString(expected,64)||!plainFolders((target/path).parent_path())||
      (GetFileAttributesW((target/path).c_str())&FILE_ATTRIBUTE_REPARSE_POINT)||digest(target/path,cancel)!=expected)return false;
   return !files||files->insert(path.native()).second;
  });
 })&&json.end()&&count&&origin=="catalog"&&sha==row.digest;
}
// Pack status on screen (Verified or Damaged) may reuse an earlier full check while every file's size and write time
// are unchanged. Copies, staging, planning and installs never use this: they call installed() and hash again, and an
// install also re-checks the Windows signature. Results for your own packs (portable, local) are kept between launches
// in %LOCALAPPDATA%\Waymark\WayNet; the shared pack, which other accounts can write, is reused within one scan only.
inline std::wstring folderStamp(const fs::path& folder){
 std::error_code ec;std::uint64_t count=0,bytes=0,times=0;
 for(fs::recursive_directory_iterator it(folder,ec),end;!ec&&it!=end;it.increment(ec)){
  WIN32_FILE_ATTRIBUTE_DATA a{};
  if(!GetFileAttributesExW(it->path().c_str(),GetFileExInfoStandard,&a)||(a.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))return {};
  if(a.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)continue;
  ++count;bytes+=(std::uint64_t(a.nFileSizeHigh)<<32)|a.nFileSizeLow;
  times+=((std::uint64_t(a.ftLastWriteTime.dwHighDateTime)<<32)|a.ftLastWriteTime.dwLowDateTime)*count;
 }
 return ec||!count?std::wstring{}:std::to_wstring(count)+L":"+std::to_wstring(bytes)+L":"+std::to_wstring(times);
}
struct PackCheck {std::wstring stamp;std::set<std::wstring,install_plan::PathLess> files;};
struct CheckMemo {std::mutex lock;std::map<std::wstring,PackCheck> scan,kept;bool loaded=false;fs::path file;};
inline CheckMemo& checkMemo(){static CheckMemo memo;return memo;}
inline void keptChecks(CheckMemo& m){
 if(m.loaded)return;
 m.loaded=true;
 if(m.file.empty()){const auto local=localData();if(!local.empty())m.file=local/L"WayNet"/L"pack-checks.txt";}
 if(m.file.empty())return;
 const auto bytes=readBounded(m.file,1024*1024);
 std::wstring text(bytes.size(),L'\0');
 text.resize(size_t(MultiByteToWideChar(CP_UTF8,0,bytes.data(),int(bytes.size()),text.data(),int(text.size()))));
 std::wistringstream lines(text);
 for(std::wstring line;std::getline(lines,line);){
  const auto tab=line.find(L'\t');
  if(tab!=line.npos&&m.kept.size()<4096)m.kept[line.substr(tab+1)]={line.substr(0,tab),{}};
 }
}
inline void beginScanChecks(){auto& m=checkMemo();std::lock_guard<std::mutex> hold(m.lock);m.scan.clear();}
inline bool checkedPackage(const fs::path& folder,const Row& row,const Cancel& cancel,bool keep,
                           std::set<std::wstring,install_plan::PathLess>* files=nullptr){
 auto& m=checkMemo();
 const auto key=folder.wstring()+L"|"+std::wstring(row.digest.begin(),row.digest.end());
 const auto stamp=folderStamp(folder);
 if(!stamp.empty()){
  std::lock_guard<std::mutex> hold(m.lock);keptChecks(m);
  if(const auto it=m.scan.find(key);it!=m.scan.end()&&it->second.stamp==stamp){if(files)*files=it->second.files;return true;}
  if(const auto it=m.kept.find(key);keep&&!files&&it!=m.kept.end()&&it->second.stamp==stamp)return true;
 }
 std::set<std::wstring,install_plan::PathLess> found;
 if(!installed(folder,row,cancel,&found))return false;
 if(files)*files=found;
 if(stamp.empty()||folderStamp(folder)!=stamp)return true; // changed while it was hashed: report this result, keep nothing
 std::lock_guard<std::mutex> hold(m.lock);
 m.scan[key]={stamp,std::move(found)};
 if(keep&&!m.file.empty()&&m.kept[key].stamp!=stamp){
  m.kept[key]={stamp,{}};
  std::wstring text;for(const auto& [k,v]:m.kept)text+=v.stamp+L"\t"+k+L"\n";
  std::error_code ec;fs::create_directories(m.file.parent_path(),ec);
  atomic_text_save::save(m.file.wstring(),text);
 }
 return true;
}
struct Staging {
 fs::path root;
 explicit Staging(const fs::path& parent){
  static std::atomic_uint sequence{0};
  for(unsigned retry=0;retry<16;++retry){
   const auto path=parent/(L".waymark-catalog-"+std::to_wstring(GetCurrentProcessId())+L"-"+
       std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(sequence++));
   if(fs::create_directory(path)){root=path;return;}
  }
  throw std::runtime_error("Could not create a Catalog staging folder.");
 }
 ~Staging(){if(!root.empty()){std::error_code error;fs::remove_all(root,error);}}
 Staging(const Staging&)=delete;
 Staging& operator=(const Staging&)=delete;
};
inline bool writable(const fs::path& base){
 if(base.empty())return false;
 try{
  fs::create_directories(base);
  Staging probe(base.parent_path());
  const auto file=probe.root/L"write-test";
  std::ofstream out(file,std::ios::binary);
  out.put('1');
  out.close();
  return bool(out);
 }catch(const std::exception&){return false;}
}
inline std::string quoted(std::string_view value){
 std::string out="\"";
 for(char c:value){if(c=='\\'||c=='"')out+='\\';out+=c;}
 return out+'"';
}
inline fs::path packagePath(const Row& row){
 return fs::u8path(row.arch)/fs::u8path("Catalog-"+row.name+"-"+row.digest.substr(0,12));
}
enum class PackState { Missing, Damaged, Verified, Older };
struct PackEntry {
 Row row;
 PackState state=PackState::Missing;
 fs::path folder;
 bool portable=false;
};
inline PackEntry inspectPackage(const Row& row,const fs::path& portable,const fs::path& local,const Cancel& cancel,const fs::path& shared={}){
 PackEntry result{row};
 for(const auto& base:{portable,local,shared}){
  if(base.empty())continue;
  const auto folder=base/packagePath(row);
  const auto flags=GetFileAttributesW(folder.c_str());
  if(flags==INVALID_FILE_ATTRIBUTES)continue;
  if((flags&FILE_ATTRIBUTE_DIRECTORY)&&!(flags&FILE_ATTRIBUTE_REPARSE_POINT)&&checkedPackage(folder,row,cancel,base!=shared))
   return {row,PackState::Verified,folder,base==portable};
  result={row,PackState::Damaged,folder,base==portable};
 }
 return result;
}
inline std::string packageFamily(const std::string& name){
 for(size_t pos=name.find('-');pos!=name.npos;pos=name.find('-',pos+1)){
  const auto end=name.find('-',pos+1);
  if(home_updates::versionParts(name.substr(pos+1,end==name.npos?end:end-pos-1)))return name.substr(0,pos);
 }
 return name;
}
inline std::vector<PackEntry> inspectPack(const std::vector<Row>& rows,const fs::path& portable,const fs::path& local,
                                          const Cancel& cancel,const fs::path& shared={}){
 std::vector<PackEntry> result;
 std::set<fs::path> pinned;
 for(const auto& row:rows){
  active(cancel);
  pinned.insert(packagePath(row));
  result.push_back(inspectPackage(row,portable,local,cancel,shared));
 }
 for(const auto& base:{portable,local,shared}){
  if(base.empty())continue;
  for(auto arch:{"X64","X86"}){
   std::error_code error;
   for(fs::directory_iterator dir(base/fs::u8path(arch),error),end;!error&&dir!=end;dir.increment(error)){
    active(cancel);
    const auto name=dir->path().filename().u8string();
    if(name.rfind("Catalog-",0)!=0||pinned.count(fs::u8path(arch)/dir->path().filename()))continue;
    const auto family=packageFamily(name.substr(8));
    std::vector<PackEntry*> candidates;
    for(auto& entry:result)if(entry.state==PackState::Missing&&entry.row.arch==arch&&packageFamily(entry.row.name)==family)
     candidates.push_back(&entry);
    if(candidates.empty())continue;
    const auto text=readBounded(dir->path()/L"PROVENANCE.json",2*1024*1024);
    Json json(text);
    Row previous;
    if(!object(json,[&](const auto& key){
     if(key=="archive_sha256")return json.string(previous.digest);
     if(key=="version")return json.string(previous.version);
     return json.skip();
    })||!json.end()||!hexString(previous.digest,64))continue;
    const auto version=home_updates::versionParts(previous.version);
    if(!version)continue;
    std::set<std::wstring,install_plan::PathLess> files;
    if(!checkedPackage(dir->path(),previous,cancel,false,&files))continue;
    for(auto entry:candidates){
     if(home_updates::versionParts(entry->row.version)<=version||
        !matchingInf(dir->path(),files,entry->row.models,cancel,arch))continue;
     entry->state=PackState::Older;entry->folder=dir->path();entry->portable=base==portable;
    }
   }
  }
 }
 return result;
}
inline void publishStaged(Staging& work,const fs::path& staged,const fs::path& target,const Row& row,const Cancel& cancel){
 active(cancel);
 if(installed(target,row,cancel))return;
 const auto previous=work.root/L"previous";
 const auto attributes=GetFileAttributesW(target.c_str());
 const bool replacing=attributes!=INVALID_FILE_ATTRIBUTES;
 std::error_code error;
 if(replacing){
  fs::rename(target,previous,error);
  check(!error,"Could not move the damaged Catalog package aside.");
 }
 fs::rename(staged,target,error);
 if(!error)return;
 if(replacing){
  fs::rename(previous,target,error);
  if(error){
   work.root.clear(); // Keep the recovery copy if the original name could not be restored.
   throw std::runtime_error("Could not restore the previous package after a failed replacement.");
  }
 }
 throw std::runtime_error("Could not publish the verified Catalog package.");
}
inline bool copyInstalled(const fs::path& source,const fs::path& base,const fs::path& target,
                          const Row& row,const Cancel& cancel){
 std::set<std::wstring,install_plan::PathLess> files;
 if(!installed(source,row,cancel,&files))return false;
 fs::create_directories(target.parent_path());
 Staging work(base);
 const auto staged=work.root/L"package";
 fs::create_directory(staged);
 fs::copy_file(source/L"PROVENANCE.json",staged/L"PROVENANCE.json");
 for(const auto& file:files){
  active(cancel);
  fs::create_directories((staged/file).parent_path());
  fs::copy_file(source/file,staged/file);
 }
 active(cancel);
 check(installed(staged,row,cancel),"The copied Catalog package could not be verified.");
 publishStaged(work,staged,target,row,cancel);
 return true;
}
inline void publish(const Row& row,const fs::path& base,const fs::path& target,
                    const Cancel& cancel,const ByteProgress& bytes,const std::function<void()>& expanding){
 const auto url=resolve(row,cancel);
 fs::create_directories(target.parent_path());
 Staging work(base);
 const auto cabinet=work.root/L"package.cab";
 std::ofstream out(cabinet,std::ios::binary);
 check(bool(out),"Could not create the Catalog CAB.");
 fetch(url,row.bytes,{},out,cancel,true,bytes);
 out.close();
 check(bool(out),"Could not save the Catalog CAB.");
 expanding();
 verifyCab(cabinet,row,cancel);
 Cabinet contents{work.root/L"package",cancel,row.extracted};
 fs::create_directory(contents.root);
 check(SetupIterateCabinetW(cabinet.c_str(),0,cabinetFile,&contents)!=FALSE,
       "Could not expand the verified Catalog CAB.");
 check(matchingInf(contents.root,contents.files,row.models,cancel,row.arch),"CAB does not contain the expected network INF hardware IDs.");
 std::ofstream provenance(contents.root/L"PROVENANCE.json",std::ios::binary);
 provenance<<"{\n\"origin\":\"catalog\",\n\"source_url\":"<<quoted(url)<<",\n\"update_id\":"<<quoted(row.id)
           <<",\n\"archive_sha256\":"<<quoted(row.digest)<<",\n\"archive_bytes\":"<<row.bytes
           <<",\n\"architecture\":"<<quoted(row.arch)<<",\n\"date\":"<<quoted(row.date)
           <<",\n\"version\":"<<quoted(row.version)<<",\n\"files\":[";
 bool first=true;
 for(const auto& name:contents.files){
  active(cancel);
  const auto hash=digest(contents.root/name,cancel);
  check(!hash.empty(),"Could not hash a file from the Catalog CAB.");
  if(!first)provenance<<',';
  first=false;
  provenance<<"\n{\"name\":"<<quoted(fs::path(name).generic_u8string())<<",\"sha256\":"<<quoted(hash)<<'}';
 }
 provenance<<"\n]}\n";
 provenance.close();
 check(bool(provenance),"Could not write Catalog provenance.");
 active(cancel);
 publishStaged(work,contents.root,target,row,cancel);
}
// Downloads each pending package. A package that fails is recorded with its reason and the rest continue,
// so one bad package never stops the pack; the next update retries only the missing ones. Cancelling stops at once.
template<class Publish> void downloadAll(const std::vector<std::pair<const Row*,fs::path>>& pending,Download& state,
                                         const Cancel& cancel,const Progress& progress,Publish publishOne){
 for(size_t i=0;i<pending.size();++i){
  const auto& [row,target]=pending[i];
  state.current=*row;
  state.current.models.clear();
  state.index=state.reused+i+1;
  state.expanding=false;
  progress(state);
  const auto before=state.bytes,transferred=state.transferred;
  auto reported=GetTickCount64();
  try{
   publishOne(*row,target,[&](std::uint64_t bytes){
    state.bytes=before+bytes;
    state.transferred=transferred+bytes;
    const auto now=GetTickCount64();
    if(now-reported>=125){progress(state);reported=now;}
   },[&]{state.expanding=true;progress(state);});
  }catch(const std::exception& error){
   state.expanding=false;
   if(cancel.load()){
    state.cancelled=true;
    progress(state);
    throw std::runtime_error(row->name+": "+error.what());
   }
   state.bytes=before+row->bytes;
   ++state.failed;
   state.failures.push_back({row->id,row->name,error.what()});
   progress(state);
   continue;
  }
  state.bytes=before+row->bytes;
  ++state.verified;
 }
 state.done=true;
 progress(state);
}
// Where the technician asked WayNet to keep the pack; Auto prefers the USB folder next to a portable Waymark.
enum class Where{Auto,Usb,ThisPc,Shared};
template<class Writable> fs::path writeRoot(const fs::path& portable,const fs::path& local,Writable write,Where where=Where::Auto,const fs::path& shared={}){
 if(where==Where::Shared)return !shared.empty()&&write(shared)?shared:fs::path{};
 if(where!=Where::ThisPc&&!portable.empty()&&write(portable))return portable;
 if(where!=Where::Usb&&!local.empty()&&write(local))return local;
 return {};
}
struct PackSpace {
 std::uint64_t download=0,required=0;
};
struct PackPlan {
 PackSpace space;
 std::uint64_t total=0,reusedBytes=0;
 size_t count=0,reused=0;
 std::vector<std::pair<const Row*,fs::path>> pending;
};
inline PackPlan planPack(const std::vector<Row>& rows,const std::set<std::string>& only,
                         const fs::path& base,const fs::path& other,Where where,const Cancel& cancel,const fs::path& third={}){
 PackPlan plan;
 const auto add=[](std::uint64_t& total,std::uint64_t amount){total+=(std::min)(amount,UINT64_MAX-total);};
 for(const auto& row:rows){
  active(cancel);
  if(!only.empty()&&!only.count(row.id))continue;
  const auto relative=packagePath(row);
  const auto target=base/relative;
  add(plan.total,row.bytes);
  ++plan.count;
  const bool here=installed(target,row,cancel);
  const bool elsewhere=!here&&((!other.empty()&&installed(other/relative,row,cancel))||
                                (!third.empty()&&installed(third/relative,row,cancel)));
  if(here||(where==Where::Auto&&!fs::exists(target)&&elsewhere)){
   add(plan.reusedBytes,row.bytes);
   ++plan.reused;
   continue;
  }
  plan.pending.emplace_back(&row,target);
  add(plan.space.required,row.extracted);
  if(where==Where::Auto||!elsewhere){
   add(plan.space.download,row.bytes);
   add(plan.space.required,row.bytes);
  }
 }
 return plan;
}
// Only remove a pack with our lock and catalog layout. Leave unrelated files alone.
inline bool removeCatalogTree(const fs::path& root){
 if(!plainFolders(root))return false;
 const auto lockPath=root/L".waymark-catalog.lock";
 secure_launch::Handle lock(CreateFileW(lockPath.c_str(),GENERIC_WRITE|DELETE,0,nullptr,OPEN_EXISTING,
                                         FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
 if(!lock)return false;
 std::error_code error;
 std::vector<fs::path> folders;
 for(fs::recursive_directory_iterator it(root,error),end;!error&&it!=end;it.increment(error)){
  const auto path=it->path();
  if(GetFileAttributesW(path.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)return false;
  if(path==lockPath)continue;
  if(path.parent_path()==root){
   if((path.filename()!=L"X64"&&path.filename()!=L"X86")||!directoryExists(path))return false;
  }else if(path.parent_path().parent_path()==root){
   if(path.filename().wstring().rfind(L"Catalog-",0)!=0||!fs::is_regular_file(path/L"PROVENANCE.json",error))return false;
   folders.push_back(path);
  }
 }
 if(error)return false;
 for(const auto& dir:folders)if(!fs::remove_all(dir,error)||error)return false;
 for(auto arch:{L"X64",L"X86"}){fs::remove(root/arch,error);if(error)return false;}
 FILE_DISPOSITION_INFO disposition{TRUE};
 if(!SetFileInformationByHandle(lock.value,FileDispositionInfo,&disposition,sizeof(disposition)))return false;
 lock.reset();
 return fs::remove(root,error)&&!error;
}
inline bool build(const std::vector<Row>& rows,const std::set<std::string>& only,const Cancel& cancel,const Progress& progress,Where where=Where::Auto){
 const auto portable=packRoot(portableData()),local=packRoot(localData());
 active(cancel);
 const auto shared=where==Where::Shared?sharedRoot():sharedSource();
 const auto base=writeRoot(portable,local,[&](const fs::path& path){
  if(where==Where::Shared)return prepareShared(path,true);
  return plainFolders(path,true)&&writable(path);
 },where,shared);
 check(!base.empty(),where==Where::Shared?"Shared storage requires administrator permission and a safe, writable folder.":where==Where::Usb?"The Waymark-Data folder next to Waymark cannot be written. Choose This PC instead.":
                     where==Where::ThisPc?"The Waymark folder on this PC cannot be written.":"No writable network driver pack folder is available.");
 const auto lockPath=base/L".waymark-catalog.lock";
 const auto lock=CreateFileW(lockPath.c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
 check(lock!=INVALID_HANDLE_VALUE,"Another WayNet window is updating this driver pack, or the pack folder is unavailable.");
 const secure_launch::Handle held(lock);
 BY_HANDLE_FILE_INFORMATION lockInfo{};
 check(GetFileInformationByHandle(lock,&lockInfo)&&!(lockInfo.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT),
       "The driver pack lock is not a regular file.");
 const bool fallback=where==Where::Auto&&!portable.empty()&&base!=portable;
 Download state;
 state.destination=base;
 state.portable=base==portable;
 progress(state);
 const auto other=base==portable?local:portable;
 const auto third=where==Where::Shared?local:shared;
 for(const auto& row:rows)check(plainFolders(base/packagePath(row),true),"The driver pack contains an inaccessible or redirected folder.");
 const auto plan=planPack(rows,only,base,other,where,cancel,third);
 check(plan.count!=0,"The verified Catalog inventory has no matching package.");
 check(fs::space(base).available>=plan.space.required,"Insufficient free space for the driver pack.");
 state.total=plan.total;
 state.bytes=plan.reusedBytes;
 state.count=plan.count;
 state.reused=plan.reused;
 state.checking=false;
 state.started=GetTickCount64();
 downloadAll(plan.pending,state,cancel,progress,[&](const Row& row,const fs::path& target,const ByteProgress& bytes,const std::function<void()>& expanding){
  if(where!=Where::Auto)for(const auto& source:{other,third})
   if(!source.empty()&&copyInstalled(source/packagePath(row),base,target,row,cancel))return;
  const auto available=fs::space(base).available;
  check(available>=row.extracted&&available-row.extracted>=row.bytes,"Insufficient free space for the driver pack.");
  publish(row,base,target,cancel,bytes,expanding);
 });
 return fallback;
}
}
