#pragma once
#include "../resources/publisher_identity.hpp"

#define WAYMARK_RELEASE_URL "https://github.com/" WAYMARK_PUBLIC_REPOSITORY "/releases/"
#include <array>
#include <algorithm>
#include <vector>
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
enum class Dot { Hidden, Green, Spinner };

inline State responseState(unsigned status) {
 return status==404?State::NoReleases:State::Error;
}
inline Dot dot(bool pe,bool checking,bool checked,bool showResult,State state) {
 if(pe)return Dot::Hidden;
 if(checking)return Dot::Spinner;
 // The dot only announces a newer release; the panel explains every other result.
 return checked&&showResult&&state==State::Newer?Dot::Green:Dot::Hidden;
}
struct Asset {std::string name,url;std::uint64_t size=0;};
struct Result {
 State state=State::Error;
 std::string version, url, notes;
 std::int64_t checkedMs=0;
 std::string published;
 std::vector<Asset> assets;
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
 bool null(){return literal("null");}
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

inline bool releaseDate(std::string_view date){
 if(date.size()!=10||date[4]!='-'||date[7]!='-')return false;
 for(size_t i=0;i<date.size();++i)
  if(i!=4&&i!=7&&(date[i]<'0'||date[i]>'9'))return false;
 constexpr std::array<int,12> days{31,29,31,30,31,30,31,31,30,31,30,31};
 const int month=(date[5]-'0')*10+date[6]-'0',dayOfMonth=(date[8]-'0')*10+date[9]-'0';
 return month>=1&&month<=12&&dayOfMonth>=1&&dayOfMonth<=days[size_t(month-1)];
}

namespace detail {
struct Release {Result data;bool draft=false,prerelease=false;};

inline bool readAssets(Json& json,std::vector<Asset>& assets){
 if(!json.take('['))return false;
 if(json.take(']'))return true;
 do{
  if(assets.size()>=128||!json.take('{'))return false;
  Asset item;
  unsigned seen=0;
  do{
   std::string key;
   if(!json.string(key)||!json.take(':'))return false;
   unsigned bit=0;
   if(key=="name"){bit=1;if(!json.string(item.name))return false;}
   else if(key=="browser_download_url"){bit=2;if(!json.string(item.url))return false;}
   else if(key=="size"){bit=4;if(!json.unsignedInteger(item.size))return false;}
   else if(!json.skip())return false;
   if(seen&bit)return false;
   seen|=bit;
  }while(json.take(','));
  if(!json.take('}')||seen!=7)return false;
  assets.push_back(std::move(item));
 }while(json.take(','));
 return json.take(']');
}

inline std::optional<Release> readRelease(Json& json){
 if(!json.take('{'))return {};
 Release release;
 unsigned fields=0;
 do{
  std::string key;
  if(!json.string(key)||!json.take(':'))return {};
  unsigned field=0;
  bool valid=false;
  if(key=="tag_name"){field=1;valid=json.string(release.data.version);}
  else if(key=="html_url"){field=2;valid=json.string(release.data.url);}
  else if(key=="body"){field=4;valid=json.null()||json.string(release.data.notes);}
  else if(key=="draft"){field=8;valid=json.boolean(release.draft);}
  else if(key=="prerelease"){field=16;valid=json.boolean(release.prerelease);}
  else if(key=="assets"){field=64;valid=readAssets(json,release.data.assets);}
  else if(key=="published_at"){
   field=32;
   std::string published;
   valid=json.null()||json.string(published);
   if(releaseDate(std::string_view(published).substr(0,10)))release.data.published=published.substr(0,10);
  }else valid=json.skip();
  if(!valid||(fields&field))return {};
  fields|=field;
 }while(json.take(','));
 if(!json.take('}')||(fields&31)!=31)return {};
 return release;
}

inline Result compared(Result release,std::string_view build){
 if(release.version.size()>48||!safeUrl(release.url))return {};
 const auto order=compare(release.version,build);
 if(!order)return {};
 if(*order<=0)return {State::Current};
 if(release.version.front()=='v')release.version.erase(0,1);
 release.state=State::Newer;
 return release;
}
}

inline Result parse(std::string_view payload,std::string_view build){
 if(payload.size()>maxResponse)return {};
 detail::Json json(payload);
 auto release=detail::readRelease(json);
 if(!release||!json.end())return {};
 if(release->draft||release->prerelease)return {State::Current};
 return detail::compared(std::move(release->data),build);
}

inline Result parseReleaseList(std::string_view payload,std::string_view build){
 if(payload.size()>maxResponse)return {};
 detail::Json json(payload);
 if(!json.take('['))return {};
 std::optional<Result> newest;
 if(!json.take(']')){
  do{
   auto release=detail::readRelease(json);
   if(!release)return {};
   if(!release->draft&&!release->prerelease&&!newest)newest=std::move(release->data);
  }while(json.take(','));
  if(!json.take(']'))return {};
 }
 if(!json.end())return {};
 return newest?detail::compared(std::move(*newest),build):Result{State::NoReleases};
}

struct Highlights {
 std::array<std::string,4> items;
 size_t more=0;
};
inline std::string_view trim(std::string_view text){
 const auto first=text.find_first_not_of(" \t\r");
 if(first==text.npos)return {};
 return text.substr(first,text.find_last_not_of(" \t\r")-first+1);
}
inline std::string plainNotes(std::string_view text){
 std::string plain;
 for(size_t i=0;i<text.size();++i){
  const char ch=text[i];
  if(ch=='['){
   const auto label=text.find("](",i+1);
   if(label!=text.npos){
    const auto end=text.find(')',label+2);
    if(end!=text.npos){plain.append(text.substr(i+1,label-i-1));i=end;continue;}
   }
  }
  if(ch=='<'){
   const auto end=text.find('>',i+1);
   if(end!=text.npos){i=end;continue;}
  }
  if(ch!='*'&&ch!='\x60'&&static_cast<unsigned char>(ch)>=32)plain+=ch;
 }
 return std::string(trim(plain));
}
inline std::string reviewNotes(std::string_view notes){
 constexpr size_t limit=12288;
 std::string out;
 while(!notes.empty()&&out.size()<limit){
  auto n=notes.find('\n');
  auto line=trim(notes.substr(0,n));
  notes=n==notes.npos?std::string_view{}:notes.substr(n+1);
  while(!line.empty()&&(line.front()=='#'||line.front()=='>'))line.remove_prefix(1);
  if(line.substr(0,2)=="* "||line.substr(0,2)=="+ "){out+="- ";line.remove_prefix(2);}
  out+=plainNotes(line.substr(0,limit));
  out+="\r\n";
 }
 if(out.size()>limit||!notes.empty()){
  size_t end=(std::min)(limit-5,out.size());
  while(end&&end<out.size()&&(static_cast<unsigned char>(out[end])&192)==128)--end;
  out.resize(end);out+="\r\n...";
 }
 out.erase(std::remove(out.begin(),out.end(),'\0'),out.end());
 return out;
}
inline Highlights highlights(std::string_view notes){
 std::vector<std::string> featured,leading;
 std::string paragraph;
 bool inFeatures=false,leadingDone=false,paragraphDone=false;
 while(!notes.empty()){
  const auto newline=notes.find('\n');
  const auto line=trim(notes.substr(0,newline));
  notes=newline==notes.npos?std::string_view{}:notes.substr(newline+1);
  if(line.empty()){
   if(!leading.empty())leadingDone=true;
   if(!paragraph.empty())paragraphDone=true;
   continue;
  }
  if(line.front()=='#'){
   std::string heading(trim(line.substr(line.find_first_not_of('#')==line.npos?line.size():line.find_first_not_of('#'))));
   for(auto& ch:heading)if(ch>='A'&&ch<='Z')ch=char(ch-'A'+'a');
   inFeatures=heading.compare(0,10,"what's new")==0||heading.compare(0,12,"what\xE2\x80\x99s new")==0;
   if(!leading.empty())leadingDone=true;
   if(!paragraph.empty())paragraphDone=true;
   continue;
  }
  if(line.front()=='|'||line.front()=='<'||line.find_first_not_of("-:| \t")==line.npos){
   if(!leading.empty())leadingDone=true;
   if(!paragraph.empty())paragraphDone=true;
   continue;
  }
  const bool bullet=line.size()>2&&(line[0]=='-'||line[0]=='*'||line[0]=='+')&&line[1]==' ';
  auto plain=plainNotes(bullet?line.substr(2):line);
  if(plain.empty())continue;
  if(bullet){
   if(inFeatures)featured.push_back(plain);
   if(!leadingDone)leading.push_back(std::move(plain));
   if(!paragraph.empty())paragraphDone=true;
  }else{
   leadingDone=true;
   if(!paragraphDone){
    if(!paragraph.empty())paragraph+=' ';
    paragraph+=plain;
   }
  }
 }
 auto& items=featured.empty()?leading:featured;
 Highlights result;
 if(items.empty())result.items.front()=std::move(paragraph);
 else{
  const auto count=(std::min)(items.size(),result.items.size());
  for(size_t i=0;i<count;++i)result.items[i]=std::move(items[i]);
  result.more=items.size()-count;
 }
 return result;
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
