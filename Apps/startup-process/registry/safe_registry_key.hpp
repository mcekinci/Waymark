#pragma once
#include "startup_registry.hpp"
#include <windows.h>
namespace startup_registry::safe {
struct Opened {HKEY key=nullptr;DWORD error=0,cleanupError=0;};
inline bool source(const startup_core::RegistryId& id,Source& out){if(!id.machine.empty()||id.name.size()>maxNameChars||id.name.find(u'\0')!=id.name.npos)return false;for(auto value:sources()){const auto path=value.location==Location::Run?u"Software\\Microsoft\\Windows\\CurrentVersion\\Run":u"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";if(id.hive==value.hive&&id.view==value.view&&id.key==path){out=value;return true;}}return false;}
// Only fixed local Startup sources; every component is opened without following links.
inline Opened open(Source source,REGSAM access,bool createUserRun=false){
 Opened result;
 if((source.hive!=Hive::User&&source.hive!=Hive::Machine)||(source.view!=View::Native32&&source.view!=View::Native64)||(source.location!=Location::Run&&source.location!=Location::RunOnce)||(access!=KEY_QUERY_VALUE&&access!=(KEY_QUERY_VALUE|KEY_SET_VALUE))){result.error=ERROR_INVALID_PARAMETER;return result;}
 if(createUserRun&&(source.hive!=Hive::User||source.location!=Location::Run||access!=(KEY_QUERY_VALUE|KEY_SET_VALUE))){result.error=ERROR_INVALID_PARAMETER;return result;}
 const std::array<const wchar_t*,5> names{L"Software",L"Microsoft",L"Windows",L"CurrentVersion",source.location==Location::Run?L"Run":L"RunOnce"};
 std::array<HKEY,5> held{};HKEY parent=source.hive==Hive::User?HKEY_CURRENT_USER:HKEY_LOCAL_MACHINE;
 const auto view=source.view==View::Native32?KEY_WOW64_32KEY:KEY_WOW64_64KEY;
 for(std::size_t i=0;i<names.size();++i){
  const bool leaf=i+1==names.size();
  const REGSAM rights=(leaf?access:KEY_QUERY_VALUE|(createUserRun&&i+2==names.size()?KEY_CREATE_SUB_KEY:0))|view;
  result.error=static_cast<DWORD>(RegOpenKeyExW(parent,names[i],REG_OPTION_OPEN_LINK,rights,&held[i]));
  if(leaf&&createUserRun&&result.error==ERROR_FILE_NOT_FOUND){
   DWORD disposition=0;
   result.error=static_cast<DWORD>(RegCreateKeyExW(parent,names[i],0,nullptr,REG_OPTION_OPEN_LINK,rights,nullptr,&held[i],&disposition));
   if(!result.error&&disposition!=REG_CREATED_NEW_KEY){
    result.error=static_cast<DWORD>(RegCloseKey(held[i]));held[i]=nullptr;
    if(result.error)result.cleanupError=result.error;
    else result.error=static_cast<DWORD>(RegOpenKeyExW(parent,names[i],REG_OPTION_OPEN_LINK,rights,&held[i]));
   }
  }
  if(result.error)break;
  DWORD type=0,size=0;const auto queried=RegQueryValueExW(held[i],L"SymbolicLinkValue",nullptr,&type,nullptr,&size);
  if(queried!=ERROR_SUCCESS&&queried!=ERROR_FILE_NOT_FOUND&&queried!=ERROR_MORE_DATA){result.error=static_cast<DWORD>(queried);break;}
  if(queried!=ERROR_FILE_NOT_FOUND&&type==REG_LINK){result.error=ERROR_REPARSE_TAG_INVALID;break;}
  if(queried==ERROR_MORE_DATA){result.error=ERROR_MORE_DATA;break;}
  parent=held[i];
 }
 // Keep all parents until the checked leaf is bound; cleanup errors prevent use.
 for(std::size_t i=0;i+1<held.size();++i)if(held[i]){const auto error=RegCloseKey(held[i]);if(error&&!result.cleanupError)result.cleanupError=static_cast<DWORD>(error);}
 if(!result.error&&!result.cleanupError){result.key=held.back();return result;}
 if(held.back()){const auto error=RegCloseKey(held.back());if(error&&!result.cleanupError)result.cleanupError=static_cast<DWORD>(error);}
 if(!result.error)result.error=result.cleanupError;return result;
}
}
