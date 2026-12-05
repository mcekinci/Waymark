#pragma once
#include "../resources/publisher_identity.hpp"

#define WAYMARK_RELEASE_URL "https://github.com/" WAYMARK_PUBLIC_REPOSITORY "/releases/"
#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace home_updates {
constexpr size_t maxResponse=256*1024;
constexpr std::int64_t day=24*60*60*1000;
enum class State { Error, Offline, Current, Newer, NoReleases };
enum class Dot { Hidden, Grey, Green, Amber, Spinner };

inline State responseState(unsigned status) {
 return status==404?State::NoReleases:State::Error;
}
inline Dot dot(bool pe,bool checking,bool checked,bool showResult,State state) {
 if(pe)return Dot::Hidden;
 if(checking)return Dot::Spinner;
 if(!checked||!showResult)return Dot::Grey;
 if(state==State::Newer)return Dot::Green;
 return state==State::Offline||state==State::Error?Dot::Amber:Dot::Grey;
}
struct Result {
 State state=State::Error;
 std::string version, url, notes;
 std::int64_t checkedMs=0;
};

inline auto versionParts(std::string_view text) -> std::optional<std::array<unsigned,4>> {
 if(!text.empty()&&text.front()=='v')text.remove_prefix(1);
 std::array<unsigned,4> parts{};
 for(auto& part:parts){
  if(text.empty())return {};
  const auto dot=text.find('.');
  const auto component=text.substr(0,dot);
  const auto end=component.data()+component.size();
  const auto parsed=std::from_chars(component.data(),end,part);
  if(parsed.ec!=std::errc{}||parsed.ptr!=end)return {};
  if(dot==text.npos)return parts;
  text.remove_prefix(dot+1);
 }
 return {};
}
inline std::optional<int> compare(std::string_view candidate,std::string_view build) {
 const auto a=versionParts(candidate),b=versionParts(build);
 if(!a||!b)return {};
 return *a==*b?0:(*a>*b?1:-1);
}
inline bool safeUrl(std::string_view url) {
 constexpr std::string_view prefix=WAYMARK_RELEASE_URL;
 if(url.size()<=prefix.size()||url.size()>512||url.substr(0,prefix.size())!=prefix)return false;
 url.remove_prefix(prefix.size());
 // A release tag with a numeric version needs no escaping or path normalization.
 if(url.substr(0,4)!="tag/")return false;
 url.remove_prefix(4);
 return url.size()<=48&&versionParts(url).has_value();
}

namespace detail {
class Json {
 std::string_view input;
 void space() {while(!input.empty()&&std::string_view(" \t\r\n").find(input.front())!=input.npos)input.remove_prefix(1);}
 bool literal(std::string_view word) {
  space();
  if(input.substr(0,word.size())!=word)return false;
  input.remove_prefix(word.size());return true;
 }
 bool hex(unsigned& value) {
  if(input.size()<4)return false;
  value=0;
  for(char c:input.substr(0,4)){
   if(c>='0'&&c<='9')value=value*16+unsigned(c-'0');
   else if(c>='a'&&c<='f')value=value*16+unsigned(c-'a'+10);
   else if(c>='A'&&c<='F')value=value*16+unsigned(c-'A'+10);
   else return false;
  }
  input.remove_prefix(4);return true;
 }
 static void utf8(std::string& out,unsigned cp) {
  if(cp<0x80){out+=char(cp);return;}
  if(cp>=0x10000){out+=char(0xf0|(cp>>18));out+=char(0x80|((cp>>12)&63));}
  else if(cp>=0x800)out+=char(0xe0|(cp>>12));
  out+=char((cp<0x800?0xc0:0x80)|((cp>>6)&63));
  out+=char(0x80|(cp&63));
 }
 bool digits(){
  const auto first=input.size();
  while(!input.empty()&&input.front()>='0'&&input.front()<='9')input.remove_prefix(1);
  return input.size()!=first;
 }
 bool number(){
  if(input.front()=='-')input.remove_prefix(1);
  if(!input.empty()&&input.front()=='0')input.remove_prefix(1);
  else if(!digits())return false;
  if(!input.empty()&&input.front()=='.'){input.remove_prefix(1);if(!digits())return false;}
  if(!input.empty()&&(input.front()=='e'||input.front()=='E')){
   input.remove_prefix(1);
   if(!input.empty()&&(input.front()=='+'||input.front()=='-'))input.remove_prefix(1);
   if(!digits())return false;
  }
  return true;
 }
public:
 explicit Json(std::string_view text):input(text){}
 bool take(char c){space();if(input.empty()||input.front()!=c)return false;input.remove_prefix(1);return true;}
 bool end(){space();return input.empty();}
 bool unsignedInteger(std::uint64_t& value){
  space();
  if(input.empty()||input.front()<'0'||input.front()>'9')return false;
  if(input.front()=='0'&&input.size()>1&&input[1]>='0'&&input[1]<='9')return false;
  const auto result=std::from_chars(input.data(),input.data()+input.size(),value);
  if(result.ec!=std::errc{})return false;
  input.remove_prefix(static_cast<size_t>(result.ptr-input.data()));
  return true;
 }
 bool boolean(bool& value){if(literal("true")){value=true;return true;}if(literal("false")){value=false;return true;}return false;}
 bool string(std::string& out) {
  if(!take('"'))return false;
  out.clear();
  while(!input.empty()){
   const auto c=static_cast<unsigned char>(input.front());input.remove_prefix(1);
   if(c=='"')return true;
   if(c<32)return false;
   if(c>=128){
    unsigned cp=0, extra=0, minimum=0;
    if(c>=0xc2&&c<=0xdf){cp=c&31;extra=1;minimum=0x80;}
    else if(c>=0xe0&&c<=0xef){cp=c&15;extra=2;minimum=0x800;}
    else if(c>=0xf0&&c<=0xf4){cp=c&7;extra=3;minimum=0x10000;}
    else return false;
    if(input.size()<extra)return false;
    for(unsigned i=0;i<extra;++i){
     const auto next=static_cast<unsigned char>(input[i]);
     if((next&0xc0)!=0x80)return false;
     cp=(cp<<6)|(next&63);
    }
    if(cp<minimum||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return false;
    out+=char(c);out.append(input.substr(0,extra));input.remove_prefix(extra);continue;
   }
   if(c!='\\'){out+=char(c);continue;}
   if(input.empty())return false;
   const char escape=input.front();input.remove_prefix(1);
   const auto simple=std::string_view("\"\\/bfnrt").find(escape);
   if(simple!=input.npos){out+="\"\\/\b\f\n\r\t"[simple];continue;}
   unsigned cp=0;
   if(escape!='u'||!hex(cp))return false;
   if(cp>=0xd800&&cp<=0xdbff){
    if(input.substr(0,2)!="\\u")return false;
    input.remove_prefix(2);
    unsigned low=0;if(!hex(low)||low<0xdc00||low>0xdfff)return false;
    cp=0x10000+((cp-0xd800)<<10)+(low-0xdc00);
   }else if(cp>=0xdc00&&cp<=0xdfff)return false;
   utf8(out,cp);
  }
  return false;
 }
 bool skip(unsigned depth=0) {
  if(depth>=24)return false;
  space();if(input.empty())return false;
  const char head=input.front();
  std::string ignored;
  if(head=='"')return string(ignored);
  if(head=='{'||head=='['){
   const char close=head=='{'?'}':']';
   input.remove_prefix(1);
   if(take(close))return true;
   do{
    if(head=='{'&&(!string(ignored)||!take(':')))return false;
    if(!skip(depth+1))return false;
   }while(take(','));
   return take(close);
  }
  if(head=='t'||head=='f'||head=='n')return literal("true")||literal("false")||literal("null");
  return number();
 }
};
}

inline Result parse(std::string_view payload,std::string_view build) {
 if(payload.size()>maxResponse)return {};
 detail::Json json(payload);
 if(!json.take('{'))return {};
 Result release;
 bool draft=false,prerelease=false;
 unsigned fields=0;
 do{
  std::string key;
  if(!json.string(key)||!json.take(':'))return {};
  unsigned field=0;
  bool valid=false;
  if(key=="tag_name"){field=1;valid=json.string(release.version);}
  else if(key=="html_url"){field=2;valid=json.string(release.url);}
  else if(key=="body"){field=4;valid=json.string(release.notes);}
  else if(key=="draft"){field=8;valid=json.boolean(draft);}
  else if(key=="prerelease"){field=16;valid=json.boolean(prerelease);}
  else valid=json.skip();
  if(!valid||(fields&field))return {};
  fields|=field;
 }while(json.take(','));
 if(!json.take('}')||!json.end()||fields!=31)return {};
 if(draft||prerelease)return {State::Current};
 if(release.version.size()>48||!safeUrl(release.url))return {};
 const auto order=compare(release.version,build);
 if(!order)return {};
 if(*order<=0)return {State::Current};
 if(release.version.front()=='v')release.version.erase(0,1);
 release.state=State::Newer;
 return release;
}

template<class Clock,class Fetch>
std::optional<Result> scheduled(bool manual,bool automatic,bool pe,bool online,std::int64_t last,Clock clock,Fetch fetch) {
 if(pe||(!manual&&!automatic))return {};
 if(!online)return manual?std::optional<Result>(Result{State::Offline}):std::nullopt;
 const auto now=clock();
 if(!manual&&last>0&&(now<last||now-last<day))return {};
 return fetch();
}
}
