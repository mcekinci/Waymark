#pragma once
#include <string>

namespace startup_tasks {
inline bool canonicalPath(const std::u16string& path,bool folder=false){
 if(path.empty()||path.size()>32767||path.front()!=u'\\'||path.find(u'/')!=path.npos)return false;
 if(path==u"\\")return folder;
 if(path.back()==u'\\')return false;
 for(const auto ch:path)if(ch<32||ch==127)return false;
 std::size_t start=1;
 while(start<path.size()){
  const auto end=path.find(u'\\',start);
  const auto part=path.substr(start,end==path.npos?end:end-start);
  if(part.empty()||part==u"."||part==u"..")return false;
  if(end==path.npos)break;
  start=end+1;
 }
 return true;
}
inline bool recoverablePath(const std::u16string& path){
 if(!canonicalPath(path))return false;
 const auto end=path.find(u'\\',1);
 auto root=path.substr(1,end==path.npos?end:end-1);
 for(auto& ch:root)if(ch>=u'A'&&ch<=u'Z')ch+=u'a'-u'A';
 return root!=u"microsoft";
}
}
