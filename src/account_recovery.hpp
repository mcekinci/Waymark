#pragma once
#include "registry_edit_export.hpp"

namespace account_recovery {
inline constexpr wchar_t users[]=L"SAM\\Domains\\Account\\Users";
inline constexpr wchar_t names[]=L"SAM\\Domains\\Account\\Users\\Names";
inline constexpr size_t ridOffset=0x30, flagsOffset=0x38, minRecord=0x50;
inline constexpr WORD disabled=0x0001, normal=0x0010, trust=0x01c0, autoLocked=0x0400;

struct Account {
 std::wstring name;
 DWORD rid=0;
 WORD flags=0;
 bool internet=false;
 registry_edit::Value record;
 DWORD readError=ERROR_SUCCESS;
};
inline std::wstring userKey(DWORD rid){
 wchar_t text[9]{};swprintf_s(text,L"%08lX",rid);
 return std::wstring(users)+L"\\"+text;
}
inline DWORD readAccount(HKEY hive,const std::wstring& name,Account& account){
 account={};account.name=name;
 if(name.empty()||name.find_first_of(L"\\")!=name.npos||name.find(L'\0')!=name.npos)return ERROR_INVALID_NAME;
 registry_edit::CloseKey index{};
 auto error=registry_edit::openKey(hive,std::wstring(names)+L"\\"+name,KEY_QUERY_VALUE,index.key);
 if(error)return error;
 DWORD rid=0,size=0;
 error=RegQueryValueExW(index.key,L"",nullptr,&rid,nullptr,&size);
 if(error)return error;
 if(!rid||size)return ERROR_INVALID_DATA;
 account.rid=rid;
 registry_edit::CloseKey key{};
 error=registry_edit::openKey(hive,userKey(rid),KEY_QUERY_VALUE,key.key);
 if(error)return error;
 registry_edit::Value record;
 error=registry_edit::query(key.key,L"F",record);
 if(error)return error;
 if(record.type!=REG_BINARY||record.bytes.size()<minRecord)return ERROR_INVALID_DATA;
 DWORD recordedRid=0;WORD flags=0;
 memcpy(&recordedRid,record.bytes.data()+ridOffset,sizeof(recordedRid));
 memcpy(&flags,record.bytes.data()+flagsOffset,sizeof(flags));
 if(recordedRid!=rid)return ERROR_INVALID_DATA;
 error=RegQueryValueExW(key.key,L"InternetUserName",nullptr,nullptr,nullptr,&size);
 if(error!=ERROR_SUCCESS&&error!=ERROR_FILE_NOT_FOUND)return error;
 account={name,rid,flags,error==ERROR_SUCCESS,std::move(record)};
 return ERROR_SUCCESS;
}
inline DWORD list(HKEY hive,std::vector<Account>& accounts){
 accounts.clear();
 registry_edit::CloseKey index{};
 const auto opened=registry_edit::openKey(hive,names,KEY_READ,index.key);
 if(opened)return opened;
 std::vector<Account> rows;
 for(DWORD i=0;;++i){
  wchar_t name[256]{};DWORD count=_countof(name);
  const auto error=RegEnumKeyExW(index.key,i,name,&count,nullptr,nullptr,nullptr,nullptr);
  if(error==ERROR_NO_MORE_ITEMS)break;
  if(error)return error;
  Account account;
  account.readError=readAccount(hive,std::wstring(name,count),account);
  rows.push_back(std::move(account));
 }
 accounts=std::move(rows);return ERROR_SUCCESS;
}
inline bool canEnable(const Account& account){
 return !account.readError&&!account.internet&&(account.rid==500||account.rid>=1000)&&(account.flags&normal)&&!(account.flags&trust)&&(account.flags&disabled)&&
  account.record.type==REG_BINARY&&account.record.bytes.size()>=minRecord;
}
inline registry_edit::Change enableChange(const std::wstring& source,const std::wstring& target,const Account& reviewed){
 registry_edit::Change change{source,target,userKey(reviewed.rid),L"F",reviewed.record,reviewed.record};
 change.after.bytes[flagsOffset]&=BYTE(~disabled);
 return change;
}
inline DWORD checkReviewed(HKEY hive,const Account& reviewed){
 Account current;
 if(readAccount(hive,reviewed.name,current)||!canEnable(current)||current.rid!=reviewed.rid||!registry_edit::same(current.record,reviewed.record))
  return ERROR_REVISION_MISMATCH;
 return ERROR_SUCCESS;
}
inline DWORD exportEnabled(const std::wstring& source,const std::wstring& target,const Account& reviewed){
 if(!canEnable(reviewed))return ERROR_NOT_SUPPORTED;
 return registry_edit::exportChange(enableChange(source,target,reviewed),RegFlushKey,
  [&](HKEY hive){return checkReviewed(hive,reviewed);});
}
inline registry_edit::Applied applyEnabled(const std::wstring& source,const Account& reviewed,bool pe,DWORD runningVolume){
 if(!canEnable(reviewed))return {ERROR_NOT_SUPPORTED};
 return registry_edit::applyChange(enableChange(source,{},reviewed),pe,runningVolume,ReplaceFileW,
  [&](HKEY hive){return checkReviewed(hive,reviewed);});
}
}
