#pragma once
// Publisher column: the CompanyName in the program file's version information. Read only: the file is never run, and network paths are skipped.
#include "controller.hpp"
#include <iterator>
#include <map>
#include <mutex>
#include <vector>
#pragma comment(lib,"version.lib")
namespace startup_ui {
// The program a startup command starts: a quoted path, or the text up to the first .exe/.com/.scr/.dll; task rows start with "Action type N: ".
inline std::wstring programOf(std::wstring command){
 if(command.rfind(L"Action type",0)==0){const auto colon=command.find(L": ");if(colon==command.npos)return {};command.erase(0,colon+2);}
 command.erase(0,command.find_first_not_of(L" \t"));const auto line=command.find_first_of(L"\r\n");if(line!=command.npos)command.resize(line);
 std::wstring path;
 if(!command.empty()&&command[0]==L'"'){const auto close=command.find(L'"',1);path=command.substr(1,close==command.npos?command.npos:close-1);}
 else{std::wstring lower=command;CharLowerBuffW(lower.data(),static_cast<DWORD>(lower.size()));std::size_t end=command.npos;for(const auto ext:{L".exe",L".com",L".scr",L".dll"}){const auto found=lower.find(ext);if(found!=lower.npos)end=std::min(end,found+4);}path=end==command.npos?command.substr(0,command.find(L' ')):command.substr(0,end);}
 if(path.empty())return {};
 wchar_t expanded[MAX_PATH*4]{};const auto count=ExpandEnvironmentStringsW(path.c_str(),expanded,static_cast<DWORD>(std::size(expanded)));if(!count||count>std::size(expanded))return {};
 path=expanded;if(path.rfind(L"\\\\",0)==0||path.find(L'\\')==path.npos)return {}; // no network paths, and a bare name has no known folder to read
 return path;
}
inline std::wstring companyOf(const std::wstring& path){
 DWORD ignored=0;const DWORD size=GetFileVersionInfoSizeExW(FILE_VER_GET_NEUTRAL,path.c_str(),&ignored);if(!size||size>(1u<<20))return {};
 std::vector<BYTE> data(size);if(!GetFileVersionInfoExW(FILE_VER_GET_NEUTRAL,path.c_str(),0,size,data.data()))return {};
 std::vector<std::pair<WORD,WORD>> tries;struct Translation{WORD language,page;};Translation* found=nullptr;UINT length=0;
 if(VerQueryValueW(data.data(),L"\\VarFileInfo\\Translation",reinterpret_cast<LPVOID*>(&found),&length)&&found)for(UINT n=0;n<length/sizeof(Translation);++n)tries.push_back({found[n].language,found[n].page});
 tries.push_back({WORD(0x0409),WORD(0x04b0)});tries.push_back({WORD(0x0409),WORD(0x04e4)});
 for(const auto& t:tries){wchar_t name[64]{};swprintf_s(name,L"\\StringFileInfo\\%04x%04x\\CompanyName",t.first,t.second);wchar_t* value=nullptr;UINT chars=0;if(VerQueryValueW(data.data(),name,reinterpret_cast<LPVOID*>(&value),&chars)&&value&&chars>1){std::wstring company(value,wcsnlen(value,chars));while(!company.empty()&&company.back()==L' ')company.pop_back();if(!company.empty())return company;}}
 return {};
}
// Fills the Publisher column for every entry that has none. Runs on the inventory worker; stop() lets Esc end it early.
template<class Stop> void fillPublishers(Inventory& data,Stop stop){static std::mutex lock;static std::map<std::wstring,std::wstring> known;
 for(auto& entry:data.entries){if(stop())return;if(!entry.company.empty()||entry.snapshot.state!=State::Known)continue;const auto path=programOf(entry.command);if(path.empty())continue;
  auto key=path;CharLowerBuffW(key.data(),static_cast<DWORD>(key.size()));{std::lock_guard<std::mutex> guard(lock);const auto hit=known.find(key);if(hit!=known.end()){entry.company=hit->second;continue;}}
  auto company=companyOf(path);{std::lock_guard<std::mutex> guard(lock);known.emplace(key,company);}entry.company=std::move(company);}
}
}
