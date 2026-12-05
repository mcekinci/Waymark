#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
namespace face_native {
using Fields=std::vector<std::pair<std::string,std::string>>;
inline Fields decode(const unsigned char* bytes, unsigned length, const std::vector<std::string>& strings) {
    Fields fields;
    auto number=[&](unsigned offset,unsigned count)->std::uint32_t {
        if(offset+count>length)return 0;
        std::uint32_t result=0;for(unsigned i=0;i<count;++i)result|=std::uint32_t(bytes[offset+i])<<(i*8);
        return result;
    };
    auto text=[&](const char* key,unsigned offset){
        unsigned index=number(offset,1);
        if(index && index<=strings.size())fields.emplace_back(key,strings[index-1]);
    };
    if(length<4)return fields;
    switch(bytes[0]) {
    case 0:text("manufacturer",4);text("bios_version",5);text("release_date",8);break;
    case 1:text("manufacturer",4);text("model",5);text("version",6);break;
    case 2:text("manufacturer",4);text("model",5);text("version",6);break;
    case 4:
        text("socket",4);text("manufacturer",7);text("processor",16);
        if(number(22,2))fields.emplace_back("current_mhz",std::to_string(number(22,2)));
        for(auto item: {std::pair<const char*,unsigned>{"cores",35},{"threads",37}}) {
            unsigned value=number(item.second,1);
            if(value==255)value=number(item.second==35?42:46,2);
            if(value)fields.emplace_back(item.first,std::to_string(value));
        }
        break;
    case 17: {
        text("slot",16);text("bank",17);text("manufacturer",23);
        auto size=number(12,2);std::uint64_t bytesCount=0;
        if(length<14 || size==0xffff || (size==0x7fff&&(length<32||!(number(28,4)&0x7fffffffu))))fields.emplace_back("capacity","unknown");
        else {
            if(size==0x7fff)bytesCount=std::uint64_t(number(28,4)&0x7fffffffu)*1024*1024;
            else bytesCount=std::uint64_t(size&0x7fffu)*(size&0x8000u?1024:1024*1024);
            fields.emplace_back("capacity_bytes",std::to_string(bytesCount));
        }
        auto speed=number(21,2);
        if(speed==0xffff){
            auto extended=number(84,4);
            fields.emplace_back("speed_mts",length>=88&&extended?std::to_string(extended):"unknown");
        }else if(speed)fields.emplace_back("speed_mts",std::to_string(speed));
        break;
    }
    }
    return fields;
}
}
