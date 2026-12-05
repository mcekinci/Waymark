#pragma once
#include "candidate_layouts.hpp"
#include <functional>
#include <string>
#include <vector>
#include <utility>
#include <optional>
#include <algorithm>
#include <limits>
namespace environment_spike {
using Bytes=std::vector<std::uint8_t>;
using Read=std::function<bool(std::uint64_t,void*,std::size_t)>;
struct Values {std::u16string cwd,image,command;std::vector<std::pair<std::u16string,std::u16string>> environment;};
inline std::optional<std::uint64_t> integer(const Bytes& bytes,std::size_t at,std::size_t count){if(!count||count>8||at>bytes.size()||count>bytes.size()-at)return {};std::uint64_t value=0;for(std::size_t i=0;i<count;++i)value|=static_cast<std::uint64_t>(bytes[at+i])<<(i*8);return value;}
inline bool decode(const Layout& layout,std::uint64_t peb,const Read& read,Values& output){try{
 if(!read||(layout.pointerBytes!=4&&layout.pointerBytes!=8)||layout.parametersBytes<12||layout.parametersBytes>8192||layout.pebParameters+layout.pointerBytes>layout.pebSize)return false;
 const auto load=[&](std::uint64_t address,std::size_t count,Bytes& bytes){const auto limit=layout.pointerBytes==4?std::uint64_t{1}<<32:(std::numeric_limits<std::uint64_t>::max)();if(!address||address>=limit||count>limit-address)return false;Bytes next(count);if(!read(address,next.data(),count))return false;bytes=std::move(next);return true;};
 if(peb>(std::numeric_limits<std::uint64_t>::max)()-layout.pebParameters)return false;Bytes pointer;if(!load(peb+layout.pebParameters,layout.pointerBytes,pointer))return false;const auto params=integer(pointer,0,layout.pointerBytes);if(!params||!*params||*params%layout.pointerBytes)return false;
 const auto prefix=std::max({layout.maximumLength+4,layout.length+4,layout.flags+4});if(prefix>layout.parametersBytes)return false;Bytes header;if(!load(*params,prefix,header))return false;const auto length=integer(header,layout.length,4),maximum=integer(header,layout.maximumLength,4),flags=integer(header,layout.flags,4);if(!length||!maximum||!flags||*length<layout.parametersBytes||*maximum<*length||*maximum>16*1024*1024||!(*flags&1))return false;if(!load(*params,layout.parametersBytes,header))return false;if(integer(header,layout.length,4)!=length||integer(header,layout.maximumLength,4)!=maximum||integer(header,layout.flags,4)!=flags)return false;
 Values values;const auto unicode=[&](std::uint32_t field,std::u16string& text){const auto length=integer(header,field+layout.unicodeLength,2),maximum=integer(header,field+layout.unicodeMaximum,2),address=integer(header,field+layout.unicodeBuffer,layout.pointerBytes);if(!length||!maximum||!address||*length%2||*maximum%2||*length>*maximum||(*maximum&&!*address)||*address%2)return false;Bytes bytes;if(*length&&!load(*address,static_cast<std::size_t>(*length),bytes))return false;std::u16string next;for(std::size_t i=0;i<bytes.size();i+=2)next.push_back(static_cast<char16_t>(bytes[i]|(static_cast<unsigned>(bytes[i+1])<<8)));text=std::move(next);return true;};
 if(!unicode(layout.cwd,values.cwd)||!unicode(layout.image,values.image)||!unicode(layout.command,values.command))return false;
 const auto address=integer(header,layout.environment,layout.pointerBytes),extent=integer(header,layout.environmentBytes,layout.pointerBytes);if(!address||!extent||!*address||*address%2||*extent<4||*extent>2*1024*1024||*extent%2)return false;Bytes bytes;if(!load(*address,static_cast<std::size_t>(*extent),bytes))return false;std::u16string block;block.reserve(bytes.size()/2);for(std::size_t i=0;i<bytes.size();i+=2)block.push_back(static_cast<char16_t>(bytes[i]|(static_cast<unsigned>(bytes[i+1])<<8)));
 if(block[0]==0){if(block[1]!=0)return false;}else{std::size_t at=0;for(;;){const auto end=block.find(u'\0',at);if(end==block.npos||end-at>32767||end+1>=block.size()||values.environment.size()>=100000)return false;const auto variable=block.substr(at,end-at);const auto equal=variable.find(u'=',variable[0]==u'='?1:0);if(equal==variable.npos||!equal)return false;values.environment.push_back({variable.substr(0,equal),variable.substr(equal+1)});if(block[end+1]==0)break;at=end+1;}}
 output=std::move(values);return true;
 }catch(...){return false;}}
}
