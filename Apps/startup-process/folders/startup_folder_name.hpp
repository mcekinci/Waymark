#pragma once
#include <string>

namespace startup_folders {
inline bool safeName(const std::wstring& name){
 if(name.empty()||name.back()==L'.'||name.back()==L' '||name.find_first_of(L"<>:\"/\\|?*")!=name.npos)return false;
 for(auto c:name)if(c<32)return false;
 auto stem=name.substr(0,name.find(L'.'));for(auto& c:stem)if(c>=L'a'&&c<=L'z')c=static_cast<wchar_t>(c-L'a'+L'A');
 if(stem==L"CON"||stem==L"PRN"||stem==L"AUX"||stem==L"NUL"||stem==L"CONIN$"||stem==L"CONOUT$")return false;
 if(stem.size()==4&&(stem.substr(0,3)==L"COM"||stem.substr(0,3)==L"LPT")&&((stem[3]>=L'1'&&stem[3]<=L'9')||stem[3]==0xb9||stem[3]==0xb2||stem[3]==0xb3))return false;
 return true;
}
}
