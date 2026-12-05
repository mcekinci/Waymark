#pragma once
#include "network_catalog_paths.hpp"
#include "home_updates.hpp"
#include "../resources/build_version.hpp"
#include <fstream>
#include <iterator>
#include <netlistmgr.h>
#include <set>
#include <vector>
#pragma comment(lib,"ole32.lib")

namespace network_catalog {
constexpr std::uint64_t cabLimit=128ull*1024*1024;
constexpr std::uint64_t unpackLimit=1024ull*1024*1024;
using Json=home_updates::detail::Json;

inline bool online() {
 INetworkListManager* manager=nullptr;
 if(FAILED(CoCreateInstance(__uuidof(NetworkListManager),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&manager))))return false;
 NLM_CONNECTIVITY state=NLM_CONNECTIVITY_DISCONNECTED;
 manager->GetConnectivity(&state);
 manager->Release();
 return (state&(NLM_CONNECTIVITY_IPV4_INTERNET|NLM_CONNECTIVITY_IPV6_INTERNET))!=0;
}
inline fs::path imagePath(){
 wchar_t module[32768]{};
 const DWORD used=GetModuleFileNameW(nullptr,module,_countof(module));
 return used&&used<_countof(module)?fs::path(module):fs::path{};
}
inline fs::path runtime(){
 const auto image=imagePath();
 return image.empty()?fs::path{}:image.parent_path().parent_path().parent_path().parent_path();
}
inline std::string readBounded(const fs::path& path,size_t maximum){
 std::error_code error;
 const auto size=fs::file_size(path,error);
 if(error||size>maximum)return {};
 std::ifstream in(path,std::ios::binary);
 std::string bytes(static_cast<size_t>(size),'\0');
 if(!in.read(bytes.data(),static_cast<std::streamsize>(size))||in.peek()!=EOF)return {};
 return bytes;
}
template<class Read> bool list(Json& json,Read read){
 if(!json.take('['))return false;
 if(json.take(']'))return true;
 do{if(!read())return false;}while(json.take(','));
 return json.take(']');
}
template<class Read> bool object(Json& json,Read read){
 if(!json.take('{'))return false;
 if(json.take('}'))return true;
 std::set<std::string> keys;
 do{
  std::string key;
  if(!json.string(key)||!keys.insert(key).second||!json.take(':')||!read(key))return false;
 }while(json.take(','));
 return json.take('}');
}
inline bool hexString(std::string_view value,size_t length){
 return value.size()==length&&value.find_first_not_of("0123456789abcdef")==value.npos;
}
inline bool updateId(std::string_view value){
 return value.size()==36&&hexString(value.substr(0,8),8)&&value[8]=='-'&&
  hexString(value.substr(9,4),4)&&value[13]=='-'&&hexString(value.substr(14,4),4)&&
  value[18]=='-'&&hexString(value.substr(19,4),4)&&value[23]=='-'&&hexString(value.substr(24),12);
}
struct Row {
 std::string arch,name,id,version,date,digest;
 std::uint64_t bytes=0,extracted=0;
 std::set<std::string> models;
 std::set<std::uint64_t> windows;
};
inline std::vector<Row> inventoryRows(std::string_view bytes){
 std::vector<Row> rows;
 std::set<std::string> ids;
 Json json(bytes);
 const bool ok=list(json,[&]{
  Row row;
  std::string folder;
  bool verified=true;
  if(!object(json,[&](const auto& key){
   if(key=="verified")return json.boolean(verified);
   if(key=="folder")return json.string(folder);
   if(key=="architecture")return json.string(row.arch);
   if(key=="update_id")return json.string(row.id);
   if(key=="version")return json.string(row.version);
   if(key=="date")return json.string(row.date);
   if(key=="archive_sha256")return json.string(row.digest);
   if(key=="archive_bytes")return json.unsignedInteger(row.bytes);
   if(key=="extracted_bytes")return json.unsignedInteger(row.extracted);
   if(key=="windows")return list(json,[&]{std::uint64_t value=0;if(!json.unsignedInteger(value))return false;row.windows.insert(value);return true;});
   if(key=="hardware_ids")return list(json,[&]{std::string value;if(!json.string(value))return false;row.models.insert(std::move(value));return true;});
   return json.skip();
  }))return false;
  if(!verified)return true;
  if(rows.size()>=1024||!updateId(row.id)||!ids.insert(row.id).second||
     (row.arch!="X64"&&row.arch!="X86")||folder.rfind(row.arch+"/",0)!=0||
     !hexString(row.digest,64)||!row.bytes||row.bytes>cabLimit||!row.extracted||row.extracted>unpackLimit||
     row.models.empty()||row.windows.empty()||!home_updates::versionParts(row.version)||
     row.date.empty()||row.date.find_first_not_of("0123456789/-")!=row.date.npos)return false;
  row.name=folder.substr(4);
  if(row.name.empty()||row.name.size()>100||row.name.back()=='.'||
     row.name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-+")!=row.name.npos)return false;
  rows.push_back(std::move(row));
  return true;
 });
 if(!ok||!json.end())return {};
 return rows;
}
inline std::vector<Row> loadInventory(const fs::path& root){
 if(root.empty())return {};
 return inventoryRows(readBounded(root/L"resources"/L"driver-packages"/L"microsoft-update-catalog.json",5000000));
}
inline unsigned estimateMB(const fs::path& root) {
 std::uint64_t bytes=0;
 for(const auto& row:loadInventory(root))bytes+=row.bytes;
 return static_cast<unsigned>((bytes+999999)/1000000);
}
}
