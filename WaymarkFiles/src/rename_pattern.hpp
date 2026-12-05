#pragma once
// Multi-rename: new names from a pattern, checked before anything is renamed.
// [N] the name without its extension, [E] the extension (without the dot), [C] a counter, [C3] the counter padded to 3
// digits. Find / replace (any case) then runs on the result. Trailing dots and spaces are dropped, as Windows would.
#include <windows.h>
#include <string>
#include <vector>
namespace rename_pattern {
struct Planned { std::wstring from,to; const wchar_t* problem; };
inline bool same(const std::wstring&a,const std::wstring&b){return CompareStringOrdinal(a.c_str(),int(a.size()),b.c_str(),int(b.size()),TRUE)==CSTR_EQUAL;}
inline std::wstring make(const std::wstring&pattern,const std::wstring&name,unsigned counter,const std::wstring&find=L"",const std::wstring&replace=L""){
 const auto dot=name.find_last_of(L'.');const bool hasExt=dot!=std::wstring::npos&&dot>0;
 const std::wstring base=hasExt?name.substr(0,dot):name,ext=hasExt?name.substr(dot+1):L"";std::wstring out;
 for(size_t i=0;i<pattern.size();){
  const auto close=pattern[i]==L'['?pattern.find(L']',i):std::wstring::npos;
  if(close!=std::wstring::npos){const auto token=pattern.substr(i+1,close-i-1);bool known=true;
   if(token==L"N"||token==L"n")out+=base;else if(token==L"E"||token==L"e")out+=ext;
   else if((token[0]==L'C'||token[0]==L'c')&&(token.size()==1||(token.size()==2&&token[1]>=L'1'&&token[1]<=L'9'))){auto digits=std::to_wstring(counter);const size_t width=token.size()==2?size_t(token[1]-L'0'):1;if(digits.size()<width)digits.insert(0,width-digits.size(),L'0');out+=digits;}
   else known=false;
   if(known){i=close+1;continue;}}
  out+=pattern[i++];}
 if(!find.empty())for(size_t at=0;at+find.size()<=out.size();){if(same(out.substr(at,find.size()),find)){out.replace(at,find.size(),replace);at+=replace.size();}else ++at;}
 while(!out.empty()&&(out.back()==L'.'||out.back()==L' '))out.pop_back();
 return out;}
// names: the selected items, in display order; others: every other name in the folder.
inline std::vector<Planned> plan(const std::vector<std::wstring>&names,const std::vector<std::wstring>&others,const std::wstring&pattern,const std::wstring&find,const std::wstring&replace,unsigned start,bool(*valid)(const wchar_t*)){
 std::vector<Planned> out;for(size_t i=0;i<names.size();++i)out.push_back({names[i],make(pattern,names[i],start+unsigned(i),find,replace),nullptr});
 for(size_t i=0;i<out.size();++i){auto&p=out[i];
  if(!valid(p.to.c_str())){p.problem=L"Not a valid file name";continue;}
  for(size_t k=0;k<out.size()&&!p.problem;++k)if(k!=i&&same(out[k].to,p.to))p.problem=L"Two items would get this name";
  for(auto&o:others)if(!p.problem&&same(o,p.to))p.problem=L"Another item already has this name";}
 return out;}
inline bool ready(const std::vector<Planned>&plan){bool change=false;for(auto&p:plan){if(p.problem)return false;change|=p.from!=p.to;}return change;}
}
