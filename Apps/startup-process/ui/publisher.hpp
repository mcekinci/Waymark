#pragma once
// Path parsing for the read-only publisher lookup.
#include "controller.hpp"
#include <iterator>
namespace startup_ui {
inline std::wstring expandImagePath(std::wstring path){
 if(path.size()>=2&&path.front()==L'"'&&path.back()==L'"')path=path.substr(1,path.size()-2);
 wchar_t expanded[MAX_PATH*4]{};const auto count=ExpandEnvironmentStringsW(path.c_str(),expanded,static_cast<DWORD>(std::size(expanded)));if(!count||count>std::size(expanded))return {};
 path=expanded;if(path.rfind(L"\\\\",0)==0||path.find(L'\\')==path.npos)return {};
 return path;
}
// The program a startup command starts: a quoted path, or the text up to the first .exe/.com/.scr/.dll.
inline std::wstring programOf(std::wstring command){
 command.erase(0,command.find_first_not_of(L" \t"));const auto line=command.find_first_of(L"\r\n");if(line!=command.npos)command.resize(line);
 std::wstring path;
 if(!command.empty()&&command[0]==L'"'){const auto close=command.find(L'"',1);path=command.substr(1,close==command.npos?command.npos:close-1);}
 else{std::wstring lower=command;CharLowerBuffW(lower.data(),static_cast<DWORD>(lower.size()));std::size_t end=command.npos;for(const auto ext:{L".exe",L".com",L".scr",L".dll"}){const auto found=lower.find(ext);if(found!=lower.npos)end=std::min(end,found+4);}path=end==command.npos?command.substr(0,command.find(L' ')):command.substr(0,end);}
 if(path.empty())return {};
 return expandImagePath(path);
}
}
