#include "../src/face_native_status.hpp"
#include "../src/face_native_decode.hpp"
#include <cstdio>
int main() {
    using namespace face_native;
    constexpr std::int32_t fail = static_cast<std::int32_t>(0x80004005u);
    constexpr std::int32_t changed = static_cast<std::int32_t>(0x80010106u);
    int failures=0;
    auto check=[&](bool value,const char* label){if(!value){std::printf("FAIL %s\n",label);++failures;}};
    check(status(1,fail,true)==1,"successful S_FALSE output must replace stale E_FAIL");
    check(status(changed,fail,false)==changed,"COM apartment failure must survive");
    check(status(1,fail,false)==fail,"absent SMBIOS must not be promoted");
    check(status(1,changed,true)==changed,"unexpected member failure must survive");
    check(!has_inventory(0,0,false),"zero exit and zero records are not inventory");
    check(!has_inventory(fail,12,false),"failed constructor invalidates records");
    check(!has_inventory(0,12,true),"malformed callback invalidates result");
    check(has_inventory(1,12,false),"S_FALSE and actual records are valid inventory");
    unsigned char memory[32]{};memory[0]=17;memory[12]=0xff;memory[13]=0x7f;memory[28]=0;memory[29]=0x80;
    auto decoded=decode(memory,32,{});
    check(decoded.size()==1 && decoded[0].second=="34359738368","extended 32GiB DIMM capacity");
    memory[12]=0xff;memory[13]=0xff;
    check(decode(memory,32,{})[0].second=="unknown","unknown DIMM size is not capacity");
    unsigned char cpu[50]{};cpu[0]=4;cpu[35]=0xff;cpu[42]=16;cpu[37]=0xff;cpu[46]=32;
    decoded=decode(cpu,50,{});
    check(decoded.size()==2 && decoded[0].second=="16" && decoded[1].second=="32","extended CPU core/thread counts");
    unsigned char system[8]={1,8,0,0,1,2,0,3};
    decoded=decode(system,8,{"Maker","Model","serial-sensitive"});
    check(decoded.size()==2 && decoded[1].second=="Model","system manufacturer/model excludes serial");
    check(decode(system,4,{"Maker"}).empty(),"short records do not decode out of bounds");
    unsigned char dimm[88]{};dimm[0]=17;dimm[12]=0xff;dimm[13]=0x7f;
    check(decode(dimm,30,{})[0].second=="unknown","truncated extended DIMM size is unknown");
    dimm[12]=0;dimm[13]=0;
    check(decode(dimm,13,{})[0].second=="unknown","truncated DIMM size is unknown, not empty slot");
    dimm[21]=0xff;dimm[22]=0xff;dimm[84]=0;dimm[85]=25;
    decoded=decode(dimm,88,{});
    check(decoded.size()==2 && decoded[1].second=="6400","DIMM sentinel uses extended speed");
    decoded=decode(dimm,32,{});
    check(decoded.size()==2 && decoded[1].second=="unknown","truncated extended speed is unknown");
    std::printf("face native status: %d failures\n",failures);
    return failures?1:0;
}
