#pragma once
#include "disk_clone_engine.hpp"
#include <cwchar>

namespace lockedntfs {
using diskclone::ClusterRun;
using diskclone::need;
using diskclone::u32;
using diskclone::u64;
using Read = std::function<size_t(uint64_t,void*,size_t)>;

struct Candidate {
    uint64_t reference = 0;
    std::vector<ClusterRun> runs;
};
inline constexpr std::array<const wchar_t*,3> names{L"hiberfil.sys",L"pagefile.sys",L"swapfile.sys"};
using Candidates = std::array<Candidate,names.size()>;
struct Result { bool mapped=false, coldBoot=false; uint64_t excluded=0; };
struct Geometry {
    uint64_t cluster, clusters, record, mft, mirror, serial;
};

inline uint16_t u16(const unsigned char* p) { return uint16_t(p[0] | unsigned(p[1])<<8); }

struct Stream {
    std::vector<ClusterRun> runs;
    uint64_t size=0, initialized=0;
};

inline bool intersects(const ClusterRun& a,const ClusterRun& b) {
    return a.first < b.first+b.count && b.first < a.first+a.count;
}

class Volume {
    const Read& read;
    uint64_t volumeBytes;
    uint64_t recordBytes=0;
    Stream mft, bitmap;
    std::vector<ClusterRun> protectedRuns;

    void readExact(uint64_t offset,void* data,size_t bytes) const {
        need(offset<=volumeBytes && bytes<=volumeBytes-offset && read(offset,data,bytes)==bytes,"Cannot read locked NTFS metadata.");
    }

    void readStream(const Stream& stream,uint64_t offset,void* output,size_t bytes) const {
        auto* data=static_cast<unsigned char*>(output);
        for(const auto& run:stream.runs) {
            const auto runBytes=run.count*cluster;
            if(offset>=runBytes) { offset-=runBytes; continue; }
            const auto count=static_cast<size_t>(std::min<uint64_t>(bytes,runBytes-offset));
            readExact(run.first*cluster+offset,data,count);
            data+=count; bytes-=count; offset=0;
            if(!bytes)return;
        }
        need(!bytes,"The locked NTFS metadata stream is incomplete.");
    }

    Stream dataRuns(const unsigned char* attr,size_t length) const {
        need(length>=65 && attr[8]==1 && u16(attr+12)==0 && u64(attr+16)==0 && u16(attr+34)==0,
             "Unsupported NTFS data attribute.");
        const uint64_t last=u64(attr+24), allocated=u64(attr+40);
        Stream info;
        info.size=u64(attr+48); info.initialized=u64(attr+56);
        size_t offset=u16(attr+32);
        need(offset>=64 && offset<length && last<clusters && allocated==(last+1)*cluster &&
             info.initialized<=info.size && info.size<=allocated,"Invalid NTFS stream length.");
        uint64_t previous=0, remaining=last+1;
        while(offset<length && attr[offset]) {
            const unsigned widths=attr[offset++], countBytes=widths&15, deltaBytes=widths>>4;
            need(countBytes && countBytes<=8 && deltaBytes && deltaBytes<=8 && countBytes+deltaBytes<=length-offset,
                 "Unsupported NTFS mapping pair.");
            uint64_t count=0, delta=0;
            for(unsigned i=0;i<countBytes;++i)count|=uint64_t(attr[offset++])<<(8*i);
            for(unsigned i=0;i<deltaBytes;++i)delta|=uint64_t(attr[offset++])<<(8*i);
            if(attr[offset-1]&0x80) {
                const uint64_t signMask=UINT64_MAX>>(64-8*deltaBytes);
                const uint64_t distance=(delta^signMask)+1;
                need(distance<=previous,"Negative NTFS cluster.");
                previous-=distance;
            } else {
                need(delta<clusters && previous<clusters-delta,"Invalid NTFS cluster.");
                previous+=delta;
            }
            need(count && count<=remaining && count<=clusters-previous,"Invalid NTFS cluster range.");
            const ClusterRun run{previous,count};
            for(const auto& seen:info.runs)need(!intersects(run,seen),"Overlapping NTFS data runs.");
            info.runs.push_back(run);
            remaining-=count;
        }
        need(offset<length && !remaining,"Incomplete NTFS mapping pairs.");
        return info;
    }

    template<class Visit> void attributes(std::vector<unsigned char>& record,uint64_t id,Visit visit) const {
        auto* p=record.data();
        need(!std::memcmp(p,"FILE",4) && (u16(p+22)&1) && !u64(p+32) &&
             u32(p+44)==id && u32(p+28)==recordBytes,"Unexpected NTFS file record.");
        const size_t first=u16(p+20), end=u32(p+24), fixups=u16(p+4), words=u16(p+6);
        need(first>=48 && first%8==0 && first<=end && end<=record.size() && end-first>=4 &&
             fixups>=48 && fixups<=first && words==recordBytes/512+1 && words*2<=first-fixups,
             "Invalid NTFS file record bounds.");
        const uint16_t marker=u16(p+fixups);
        need(marker!=0,"Invalid NTFS update sequence.");
        for(size_t i=1;i<words;++i) {
            auto* tail=p+i*512-2;
            need(u16(tail)==marker,"Torn NTFS file record.");
            std::memcpy(tail,p+fixups+2*i,2);
        }
        for(size_t at=first;end-at>=4;) {
            const auto* attr=p+at;
            const auto type=u32(attr);
            if(type==0xffffffffu)return;
            need(type!=0x20 && end-at>=24,"Unsupported NTFS attribute list.");
            const auto bytes=u32(attr+4);
            need(bytes>=24 && bytes%8==0 && bytes<=end-at,"Invalid NTFS attribute length.");
            visit(type,attr,bytes);
            at+=bytes;
        }
        need(false,"Missing NTFS file record terminator.");
    }

    static const unsigned char* resident(const unsigned char* attr,size_t size,size_t minimum) {
        const auto at=u16(attr+20);
        const auto bytes=u32(attr+16);
        need(!attr[8] && !attr[9] && !u16(attr+12) && at>=24 && at<=size &&
             bytes>=minimum && bytes<=size-at,"Invalid NTFS resident attribute.");
        return attr+at;
    }

    std::vector<unsigned char> record(uint64_t id) const {
        need(id<mft.initialized/recordBytes,"NTFS file reference is beyond the MFT.");
        std::vector<unsigned char> data(static_cast<size_t>(recordBytes));
        readStream(mft,id*recordBytes,data.data(),data.size());
        return data;
    }

    Stream unnamedData(std::vector<unsigned char>& bytes,uint64_t id) const {
        Stream data;
        attributes(bytes,id,[&](uint32_t type,const unsigned char* attr,size_t length) {
            if(type!=0x80 || attr[9])return;
            need(data.runs.empty(),"Multiple unnamed NTFS data attributes.");
            data=dataRuns(attr,length);
        });
        need(!data.runs.empty(),"Missing NTFS data attribute.");
        return data;
    }

public:
    uint64_t cluster=0, clusters=0;
    // shortcut: uncommon sector sizes and extended records fall back to a full copy until covered by real fixtures.
    Volume(const Read& reader,uint64_t bytes,const Geometry& expected):read(reader),volumeBytes(bytes) {
        std::array<unsigned char,512> boot{}, backup{};
        readExact(0,boot.data(),boot.size());
        const auto* b=boot.data();
        const uint64_t sectors=u64(b+40), first=u64(b+48), mirror=u64(b+56);
        const unsigned spc=b[13];
        need(!std::memcmp(b+3,"NTFS    ",8) && u16(b+11)==512 && u16(b+510)==0xaa55 &&
             spc && (spc&(spc-1))==0 && sectors<volumeBytes/512,"Unsupported NTFS boot sector.");
        readExact(sectors*512,backup.data(),backup.size());
        need(boot==backup,"NTFS boot sectors disagree.");
        cluster=spc*512ull; clusters=sectors/spc;
        need(b[64]>=240 && b[64]<=247,"Unsupported NTFS record size.");
        recordBytes=uint64_t(1)<<(256-b[64]);
        need(recordBytes<=cluster && first && first<clusters && mirror && mirror<clusters && first!=mirror &&
             expected.cluster==cluster && expected.clusters==clusters && expected.record==recordBytes &&
             expected.mft==first && expected.mirror==mirror && expected.serial==u64(b+72),
             "Locked NTFS geometry changed.");
        std::vector<unsigned char> primary(static_cast<size_t>(recordBytes)), reflected(primary.size());
        readExact(first*cluster,primary.data(),primary.size());
        readExact(mirror*cluster,reflected.data(),reflected.size());
        need(primary==reflected,"NTFS MFT and mirror disagree.");
        mft=unnamedData(primary,0);
        need(mft.runs.front().first==first,"The MFT mapping disagrees with the boot sector.");
        auto volume=record(3);
        bool clean=false;
        attributes(volume,3,[&](uint32_t type,const unsigned char* attr,size_t length) {
            if(type!=0x70)return;
            const auto* data=resident(attr,length,12);
            // The clean WinPE format sets 0x80. Refuse other volume flags.
            need(!clean && data[8]==3 && data[9]==1 && (u16(data+10)&~0x0080u)==0,"The NTFS volume is dirty or unsupported.");
            clean=true;
        });
        need(clean,"The NTFS volume information is missing.");
        auto bits=record(6);
        bitmap=unnamedData(bits,6);
        protectedRuns=mft.runs;
        protectedRuns.push_back({0,1});
        protectedRuns.push_back({mirror,std::max<uint64_t>(1,4*recordBytes/cluster)});
        for(const auto& run:bitmap.runs) {
            for(const auto& reserved:protectedRuns)need(!intersects(run,reserved),"Overlapping NTFS metadata.");
            protectedRuns.push_back(run);
        }
    }

    std::vector<unsigned char> used() const {
        const uint64_t needed=clusters/8+(clusters%8!=0), padded=(needed+511)&~511ull;
        need(padded<=SIZE_MAX && needed<=bitmap.initialized && bitmap.size<=((needed+7)&~7ull),
             "Incomplete NTFS volume bitmap.");
        std::vector<unsigned char> result(static_cast<size_t>(padded));
        readStream(bitmap,0,result.data(),result.size());
        result.resize(static_cast<size_t>(needed));
        for(const auto& run:protectedRuns) {
            need(run.first<clusters && run.count<=clusters-run.first,"NTFS metadata is beyond the volume.");
            for(uint64_t c=run.first;c<run.first+run.count;++c)
                need(result[size_t(c/8)]&(1u<<(c%8)),"The NTFS bitmap marks its own metadata free.");
        }
        diskclone::padUsed(result,clusters);
        return result;
    }

    std::vector<ClusterRun> systemFile(const Candidate& candidate,const wchar_t* name) const {
        if(!candidate.reference || candidate.runs.empty())return {};
        try {
            const auto id=candidate.reference&0x0000ffffffffffffull;
            auto bytes=record(id);
            need(id>=24 && u16(bytes.data()+16)==(candidate.reference>>48) && u16(bytes.data()+18)==1 &&
                 u16(bytes.data()+22)==1,"The NTFS system file identity changed.");
            Stream data;
            bool attributesValid=false, nameValid=false;
            constexpr unsigned required=6, rejected=0x100|0x200|0x400|0x800|0x1000|0x4000;
            attributes(bytes,id,[&](uint32_t type,const unsigned char* attr,size_t length) {
                if(type==0x10) {
                    const auto flags=u32(resident(attr,length,36)+32);
                    need(!attributesValid && (flags&required)==required && !(flags&rejected),"Invalid NTFS system file attributes.");
                    attributesValid=true;
                } else if(type==0x30) {
                    const size_t n=std::wcslen(name);
                    const auto* file=resident(attr,length,66+n*2);
                    need(!nameValid && (u64(file)&0x0000ffffffffffffull)==5 && file[64]==n,
                         "The NTFS system file moved or was renamed.");
                    for(size_t i=0;i<n;++i) {
                        auto letter=u16(file+66+2*i);
                        if(letter>='A' && letter<='Z')letter+='a'-'A';
                        need(letter==name[i],"The NTFS system file name changed.");
                    }
                    nameValid=true;
                } else if(type==0x80) {
                    need(!attr[9] && data.runs.empty(),"The NTFS system file has multiple streams.");
                    data=dataRuns(attr,length);
                }
            });
            need(attributesValid && nameValid && data.size>=cluster && data.runs.size()==candidate.runs.size(),
                 "Incomplete NTFS system file metadata.");
            for(size_t i=0;i<data.runs.size();++i) {
                const auto& run=data.runs[i];
                need(run.first==candidate.runs[i].first && run.count==candidate.runs[i].count,
                     "The NTFS system file allocation changed.");
                for(const auto& reserved:protectedRuns)need(!intersects(run,reserved),"The NTFS system file overlaps metadata.");
            }
            return data.runs;
        } catch(const std::exception&) { return {}; }
    }
};

inline Result load(const Read& read,diskclone::Frozen& frozen,const Geometry& expected,const Candidates& candidates) {
    try {
        const Volume volume(read,frozen.length,expected);
        diskclone::Frozen map;
        map.length=frozen.length; map.cluster=volume.cluster; map.used=volume.used();
        Result result{true};
        result.excluded=diskclone::excludeFileRuns(map,volume.clusters,volume.systemFile(candidates[0],names[0]),true);
        result.coldBoot=map.zeroCluster!=UINT64_MAX;
        if(result.coldBoot) {
            for(size_t i=1;i<names.size();++i)
                result.excluded+=diskclone::excludeFileRuns(map,volume.clusters,volume.systemFile(candidates[i],names[i]),false);
        }
        frozen.cluster=map.cluster; frozen.used=std::move(map.used); frozen.zeroCluster=map.zeroCluster;
        return result;
    } catch(const std::exception&) { return {}; }
}
}
