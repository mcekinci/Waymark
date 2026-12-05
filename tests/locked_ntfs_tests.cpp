#include "../src/disk_clone_engine.hpp"
#include "../src/locked_ntfs.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>

static void check(bool pass, const char* why) {
    if (!pass) throw std::runtime_error(why);
}

int wmain(int argc, wchar_t** argv) {
    try {
        check(argc == 2, "Pass the WinPE-generated waydisk.raw fixture.");
        std::ifstream input(std::filesystem::path(argv[1]), std::ios::binary);
        std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(input)), {});
        check(bytes.size() == 64u*1024*1024, "Unexpected probe disk size.");
        constexpr uint64_t start = 128*512, length = 128896*512, cluster = 4096;
        constexpr uint64_t mft = start + 5370*cluster, bitmap = start + 5368*cluster;
        constexpr uint64_t sample = mft + 36*1024, lcn = 1416;
        auto read = [&](uint64_t off, void* out, size_t n) {
            if (off > length || n > length-off) return size_t(0);
            std::memcpy(out, bytes.data()+start+off, n);
            return n;
        };
        diskclone::Frozen mapped;
        mapped.length = length;
        const lockedntfs::Geometry geometry{cluster,16111,1024,5370,2,
            diskclone::u64(bytes.data()+start+72)};
        lockedntfs::Candidates candidates{};
        candidates[0] = {0x0001000000000024ull, {{lcn,16}}};
        auto initial = lockedntfs::load(read, mapped, geometry, candidates);
        check(initial.mapped && !initial.coldBoot && !initial.excluded, "A real ordinary file cannot be omitted.");
        check(mapped.cluster==cluster && mapped.used.size()==2014 &&
            std::memcmp(mapped.used.data(), bytes.data()+bitmap, mapped.used.size()-1)==0 &&
            mapped.used.back()==(bytes[bitmap+2013]|0x80), "The map must match the real volume bitmap.");
        auto record=bytes.data()+sample;
        record[56+24+32]=6;
        auto name=record+56+96+24;
        const char label[]="hiberfil.sys";
        name[64]=sizeof(label)-1;
        for(size_t i=0;i<sizeof(label)-1;++i){name[66+i*2]=label[i];name[67+i*2]=0;}
        name[56]=6;
        auto masked=lockedntfs::load(read, mapped, geometry, candidates);
        check(masked.mapped && masked.coldBoot && masked.excluded==15*cluster && mapped.zeroCluster==lcn,
            "Matching root name, generation and runs must retain the first cluster as zeros.");
        check(!diskclone::freeIn(mapped,lcn*cluster,cluster) &&
            diskclone::freeIn(mapped,(lcn+1)*cluster,15*cluster), "Only the verified body becomes unused.");
        auto mismatch=candidates;
        ++mismatch[0].runs[0].first;
        check(!lockedntfs::load(read, mapped, geometry, mismatch).coldBoot, "The pre-lock run must match the current file.");
        mismatch=candidates;
        mismatch[0].reference+=1ull<<48;
        check(!lockedntfs::load(read, mapped, geometry, mismatch).coldBoot, "A stale file reference is refused.");
        auto wrong=geometry;
        ++wrong.serial;
        diskclone::Frozen wrongVolume;
        wrongVolume.length=length;
        check(!lockedntfs::load(read, wrongVolume, wrong, candidates).mapped &&
            wrongVolume.used.empty(), "A different volume cannot supply the allocation map.");
        diskclone::Frozen noMap;
        noMap.length=length;
        const size_t volumeFlags=mft+3*1024+56+96+104+56+24+10;
        bytes[volumeFlags]^=1;
        check(!lockedntfs::load(read, noMap, geometry, candidates).mapped && noMap.used.empty(),
            "A dirty volume keeps the entire allocation.");
        bytes[volumeFlags]^=1;
        bytes[bitmap+5370/8]^=1u<<(5370%8);
        check(!lockedntfs::load(read, noMap, geometry, candidates).mapped && noMap.used.empty(),
            "The bitmap must account for its own metadata.");
        bytes[bitmap+5370/8]^=1u<<(5370%8);
        const size_t dataRunOffset=sample+56+96+128+64;
        auto normalRun=bytes[dataRunOffset];
        bytes[dataRunOffset]&=0x0f;
        check(!lockedntfs::load(read, mapped, geometry, candidates).coldBoot, "A sparse mapping is refused.");
        bytes[dataRunOffset]=normalRun;
        record[510]^=1;
        check(!lockedntfs::load(read, mapped, geometry, candidates).coldBoot, "An unreadable file record keeps its data.");
        bytes[mft+510]^=1;
        check(!lockedntfs::load(read, noMap, geometry, candidates).mapped && noMap.used.empty(), "A torn MFT keeps the whole volume.");
        std::cout<<"PASS locked NTFS fixture and refusal cases\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<"\n";
        return 1;
    }
}
