#include "pe_version.hpp"
#include <set>
namespace image_metadata { namespace {
constexpr std::size_t limit=4*1024*1024;
struct Failure { DWORD code; };
void require(bool ok,DWORD code=ERROR_BAD_EXE_FORMAT) { if(!ok)throw Failure{code}; }
using Bytes=std::vector<BYTE>;
WORD u16(const Bytes& b,std::size_t p) { require(p<=b.size()&&b.size()-p>=2);return static_cast<WORD>(b[p]|(static_cast<WORD>(b[p+1])<<8)); }
DWORD u32(const Bytes& b,std::size_t p) { return static_cast<DWORD>(u16(b,p))|(static_cast<DWORD>(u16(b,p+2))<<16); }
std::size_t align4(std::size_t p) { return (p+3)&~std::size_t(3); }
struct Reader {
 HANDLE file;std::uint64_t size;
 Bytes read(std::uint64_t offset,std::size_t count) const {
  require(count<=limit,ERROR_FILE_TOO_LARGE);require(offset<=size&&count<=size-offset);
  require(offset<=static_cast<std::uint64_t>(MAXLONGLONG));LARGE_INTEGER at{};at.QuadPart=static_cast<LONGLONG>(offset);
  if(!SetFilePointerEx(file,at,nullptr,FILE_BEGIN))throw Failure{GetLastError()};
  Bytes result(count);DWORD got=0;
  if(count&&!ReadFile(file,result.data(),static_cast<DWORD>(count),&got,nullptr))throw Failure{GetLastError()};
  require(got==count,ERROR_HANDLE_EOF);return result;
 }
};
struct Section { DWORD rva,virtualSize,raw,size; };
struct Image {
 Reader reader;std::vector<Section> sections;DWORD headers=0;
 std::uint64_t offset(DWORD rva,DWORD count) const {
  require(count&&static_cast<std::uint64_t>(rva)+count<=0x100000000ull);
  unsigned matches=0;std::uint64_t found=0;
  if(rva<headers&&count<=headers-rva) { ++matches;found=rva; }
  for(const auto& s:sections)if(rva>=s.rva&&static_cast<std::uint64_t>(rva)-s.rva<s.size&&count<=s.size-(rva-s.rva)) { ++matches;found=static_cast<std::uint64_t>(s.raw)+(rva-s.rva); }
  require(matches==1&&found<=reader.size&&count<=reader.size-found);return found;
 }
 Bytes resource() {
  const auto dos=reader.read(0,64);require(u16(dos,0)==IMAGE_DOS_SIGNATURE);const auto pe=u32(dos,60);require(pe>=64);
  const auto nt=reader.read(pe,24);require(u32(nt,0)==IMAGE_NT_SIGNATURE);const auto count=u16(nt,6),optionalSize=u16(nt,20);
  require(count&&count<=96&&optionalSize>=96&&optionalSize<=4096);
  const auto optional=reader.read(static_cast<std::uint64_t>(pe)+24,optionalSize);const auto magic=u16(optional,0);
  require(magic==0x10b||magic==0x20b);const std::size_t directories=magic==0x10b?96:112;
  require(optional.size()>=directories);headers=u32(optional,60);require(headers&&headers<=reader.size);
  const auto sectionAt=static_cast<std::uint64_t>(pe)+24+optionalSize;
  require(sectionAt+static_cast<std::uint64_t>(count)*40<=headers);
  const auto table=reader.read(sectionAt,static_cast<std::size_t>(count)*40);
  for(std::size_t i=0;i<count;++i) {
   const auto p=i*40;Section s{u32(table,p+12),u32(table,p+8),u32(table,p+20),u32(table,p+16)};
   const auto span=std::max(s.virtualSize,s.size);require(static_cast<std::uint64_t>(s.rva)+span<=0x100000000ull);
   require(!span||s.rva>=headers);require(!s.size||(s.raw>=headers&&s.raw<=reader.size&&s.size<=reader.size-s.raw));
   for(const auto& t:sections) {
    const auto other=std::max(t.virtualSize,t.size);
    require(!span||!other||static_cast<std::uint64_t>(s.rva)+span<=t.rva||static_cast<std::uint64_t>(t.rva)+other<=s.rva);
    require(!s.size||!t.size||static_cast<std::uint64_t>(s.raw)+s.size<=t.raw||static_cast<std::uint64_t>(t.raw)+t.size<=s.raw);
   }
   sections.push_back(s);
  }
  const auto number=u32(optional,directories-4);require(number<=(optional.size()-directories)/8);
  if(number<=IMAGE_DIRECTORY_ENTRY_RESOURCE)return {};
  const auto rva=u32(optional,directories+16),size=u32(optional,directories+20);require((rva==0)==(size==0));
  if(!size)return {};require(size<=limit,ERROR_FILE_TOO_LARGE);return reader.read(offset(rva,size),size);
 }
};
struct Entry { DWORD name,target; };
std::vector<Entry> directory(const Bytes& b,DWORD at) {
 require(at%4==0&&at<=b.size()&&b.size()-at>=16);const auto named=u16(b,at+12),ids=u16(b,at+14);
 const auto count=static_cast<std::size_t>(named)+ids;require(count<=4096&&count<=(b.size()-at-16)/8);
 std::vector<Entry> result;std::set<std::wstring> names;std::set<DWORD> numbers;
 for(std::size_t i=0;i<count;++i) {
  Entry e{u32(b,at+16+i*8),u32(b,at+20+i*8)};require(((e.name&0x80000000u)!=0)==(i<named));
  if(i<named) { const auto p=e.name&0x7fffffffu;const auto length=u16(b,p);require(length&&length<=4096&&p+2ull+length*2ull<=b.size());std::wstring name;for(std::size_t n=0;n<length;++n){const auto c=u16(b,p+2+n*2);require(c!=0);name+=static_cast<wchar_t>(c);}require(names.insert(name).second); }
  else require((e.name&0xffff0000u)==0&&numbers.insert(e.name).second);
  result.push_back(e);
 }
 return result;
}
PeVersion parse(const Bytes& b);
Bytes version_resource(Image& image,const Bytes& data) {
 if(data.empty())return {};
 const auto root=directory(data,0);const Entry* version=nullptr;
 for(const auto& entry:root)if(entry.name==16){require(!version);version=&entry;}
 if(!version)return {};require((version->target&0x80000000u)!=0);
 const auto names=directory(data,version->target&0x7fffffffu);require(names.size()==1);
 require((names[0].target&0x80000000u)!=0);const auto languageAt=names[0].target&0x7fffffffu;
 require(languageAt!=(version->target&0x7fffffffu)&&languageAt!=0);
 const auto languages=directory(data,languageAt);require(!languages.empty());
 Bytes selected;DWORD selectedLanguage=MAXDWORD;std::set<DWORD> locations;std::size_t total=0;
 for(const auto& lang:languages) {
  require((lang.name&0xffff0000u)==0&&(lang.target&0x80000003u)==0&&locations.insert(lang.target).second);
  require(lang.target<=data.size()&&data.size()-lang.target>=16);const auto rva=u32(data,lang.target),size=u32(data,lang.target+4);
  require(u32(data,lang.target+12)==0&&size);require(size<=limit-total,ERROR_FILE_TOO_LARGE);total+=size;
  auto payload=image.reader.read(image.offset(rva,size),size);
  (void)parse(payload);
  if(lang.name<selectedLanguage){selectedLanguage=lang.name;selected=std::move(payload);}
 }
 return selected;
}
struct Block { std::wstring key;WORD type=0;std::size_t value=0,bytes=0;std::vector<Block> children; };
struct KeyLess { bool operator()(const std::wstring& a,const std::wstring& b) const { return _wcsicmp(a.c_str(),b.c_str())<0; } };
Block block(const Bytes& b,std::size_t at,std::size_t end,unsigned depth,std::size_t& nodes) {
 require(depth<=4&&++nodes<=4096&&at%4==0&&at<=end&&end-at>=6);
 const auto length=u16(b,at),valueLength=u16(b,at+2),type=u16(b,at+4);require(length>=8&&length<=end-at&&type<=1);
 const auto stop=at+length;Block out;out.type=type;std::size_t p=at+6;
 for(;;){require(p<=stop&&stop-p>=2);const auto c=u16(b,p);p+=2;if(!c)break;require(out.key.size()<4096);out.key+=static_cast<wchar_t>(c);}
 if(!valueLength&&p==stop){out.value=p;return out;}
 out.value=align4(p);out.bytes=static_cast<std::size_t>(valueLength)*(type?2:1);
 require(out.value<=stop&&out.bytes<=stop-out.value);p=out.value+out.bytes;std::set<std::wstring,KeyLess> keys;
 while(align4(p)<stop) { p=align4(p);require(stop-p>=6);auto child=block(b,p,stop,depth+1,nodes);require(keys.insert(child.key).second);const auto size=u16(b,p);out.children.push_back(std::move(child));p+=size; }
 require(p<=stop);return out;
}
const Block* child(const Block& b,const wchar_t* key) { for(const auto& c:b.children)if(_wcsicmp(c.key.c_str(),key)==0)return &c;return nullptr; }
std::wstring string_value(const Bytes& b,const Block& node) {
 require(node.type==1&&node.bytes<=8192&&node.children.empty());std::wstring text;
 for(std::size_t p=0;p<node.bytes;p+=2){const auto c=u16(b,node.value+p);require((p+2==node.bytes)==(c==0));if(c)text+=static_cast<wchar_t>(c);}return text;
}
PeVersion parse(const Bytes& b) {
 PeVersion out{{State::Empty,L"Not provided",0},{State::Empty,L"Not provided",0}};
 std::size_t nodes=0;const auto root=block(b,0,b.size(),0,nodes);require(root.key==L"VS_VERSION_INFO"&&root.type==0);
 // Linked resources can retain zero padding beyond VS_VERSION_INFO.wLength.
 require(std::all_of(b.begin()+u16(b,0),b.end(),[](BYTE value){return value==0;}));
 require(root.bytes==0||root.bytes==sizeof(VS_FIXEDFILEINFO));
 if(root.bytes){const auto p=root.value;require(u32(b,p)==0xfeef04bd&&u32(b,p+4)==0x10000);const auto ms=u32(b,p+8),ls=u32(b,p+12);out.version={State::Known,std::to_wstring(HIWORD(ms))+L"."+std::to_wstring(LOWORD(ms))+L"."+std::to_wstring(HIWORD(ls))+L"."+std::to_wstring(LOWORD(ls)),0};}
 const auto strings=child(root,L"StringFileInfo"),vars=child(root,L"VarFileInfo");
 if(strings){require(strings->bytes==0&&strings->type==1);for(const auto& table:strings->children){require(table.key.size()==8&&table.bytes==0&&table.type==1);for(auto c:table.key)require((c>=L'0'&&c<=L'9')||(c>=L'A'&&c<=L'F')||(c>=L'a'&&c<=L'f'));for(const auto& s:table.children)(void)string_value(b,s);}}
 if(!vars)return out;require(vars->bytes==0&&vars->type==1);const auto translation=child(*vars,L"Translation");if(!translation)return out;
 require(translation->type==0&&translation->bytes%4==0&&translation->bytes<=4096&&translation->children.empty());
 if(!strings)return out;
 for(std::size_t p=0;p<translation->bytes;p+=4){wchar_t key[9]{};swprintf_s(key,L"%04x%04x",u16(b,translation->value+p),u16(b,translation->value+p+2));for(const auto& table:strings->children)if(_wcsicmp(table.key.c_str(),key)==0)if(const auto company=child(table,L"CompanyName")){auto value=string_value(b,*company);if(!value.empty()){out.company={State::Known,std::move(value),0};return out;}}}
 return out;
}
}
PeVersion read_pe_version(HANDLE file,std::uint64_t fileSize) noexcept {
 try { require(file&&file!=INVALID_HANDLE_VALUE,ERROR_INVALID_HANDLE);Image image{{file,fileSize},{},0};const auto resources=image.resource();const auto payload=version_resource(image,resources);if(payload.empty())return {{State::Empty,L"Not provided",ERROR_RESOURCE_DATA_NOT_FOUND},{State::Empty,L"Not provided",ERROR_RESOURCE_DATA_NOT_FOUND}};return parse(payload); }
 catch(const Failure& e){const auto state=e.code==ERROR_ACCESS_DENIED?State::Denied:State::Failed;return {{state,{},e.code},{state,{},e.code}};}
 catch(...){return {{State::Failed,{},ERROR_NOT_ENOUGH_MEMORY},{State::Failed,{},ERROR_NOT_ENOUGH_MEMORY}};}
}
}
