#pragma once
#include <string>

namespace startup_services {
inline bool validName(const std::u16string& name){
 if(name.empty()||name.size()>256||name.find_first_of(u"\\/")!=name.npos)return false;
 for(const auto ch:name)if(ch<32||ch==127)return false;
 return name!=u"."&&name!=u"..";
}
}
