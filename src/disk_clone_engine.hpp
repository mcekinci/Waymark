#pragma once
#include <cstdint>
#include <functional>
#include <atomic>
#include <chrono>
#include <string>
#include <vector>
#include <array>
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <sstream>
#include <iomanip>
#include <future>
namespace diskclone {
struct State {std::string identity;uint32_t number=0;uint64_t bytes=0;uint32_t logical=0,physical=0;bool offline=false,readOnly=false,running=true;std::string layout,layoutIdentity;};
struct Endpoint {std::function<State()> state;std::function<size_t(uint64_t,void*,size_t)> read;std::function<size_t(uint64_t,const void*,size_t)> write;std::function<bool()> flush;std::function<bool(uint64_t,size_t)> unused; /* image: this range was free file-system space at capture */bool hashFree=false; /* images of format 1-2: free chunks count as zeros in the SHA-256 */};
struct Outcome {bool success=false,incomplete=false,cancelled=false,trimmed=false;uint64_t bytes=0,erased=0,unchanged=0 /* already held by the destination, not rewritten */,freeSkipped=0;std::wstring message,sha256;};
inline void need(bool value,const char*why){if(!value)throw std::runtime_error(why);}
// Compare before write: reads the destination into scratch. Any failure, short read or exception is "not readable", so the chunk is written.
inline bool readable(Endpoint&d,uint64_t off,unsigned char*scratch,size_t n){try{return d.read(off,scratch,n)==n;}catch(...){return false;}}
// Result sentences for chunks that were not written: bytes the destination already held, and free space (with the SSD trim hint).
inline std::wstring skippedNote(const Outcome&o){std::wstring m;
 if(o.unchanged)m+=L" "+std::to_wstring(o.unchanged/1000000)+L" MB already matched and was not rewritten; it was still read back and checked.";
 if(o.freeSkipped)m+=L" Unused copy ranges were not written ("+std::to_wstring(o.freeSkipped/1000000)+L" MB). For an SSD, Windows can trim free file-system space at its next drive optimisation. To request a trim now, run defrag X: /L in Windows (X is the destination's drive letter).";
 return m;}
inline uint32_t u32(const unsigned char*p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
inline uint64_t u64(const unsigned char*p){return u32(p)|(uint64_t(u32(p+4))<<32);}
inline void put32(unsigned char*p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=static_cast<unsigned char>(v>>(8*i));}
inline void put64(unsigned char*p,uint64_t v){for(unsigned i=0;i<8;++i)p[i]=static_cast<unsigned char>(v>>(8*i));}
inline uint32_t crc32(const unsigned char*p,size_t n){uint32_t c=~0u;while(n--){c^=*p++;for(unsigned i=0;i<8;++i)c=(c>>1)^(0xedb88320u&uint32_t(-int(c&1)));}return ~c;}
inline bool same(const State&a,const State&b){return a.identity==b.identity&&a.number==b.number&&a.bytes==b.bytes&&a.logical==b.logical&&a.physical==b.physical&&a.offline==b.offline&&a.readOnly==b.readOnly&&a.running==b.running&&a.layout==b.layout&&a.layoutIdentity==b.layoutIdentity;}
// live: the source stays online (it is read through a VSS snapshot). The destination may be online: its volumes are
// locked and dismounted at Start (target_lock.hpp), as Macrium does; its online/offline setting is never changed.
inline void eligible(const State&a,const State&b,bool live=false){
 need(!a.identity.empty()&&!b.identity.empty(),"Stable device identity is unavailable.");
 need(a.identity!=b.identity&&a.number!=b.number,"The destination is the source disk. Choose a different disk.");
 need(live||(a.offline&&!a.running),"The source must be offline, or tick Live clone to read a mounted disk.");need(!b.running,"The destination is the running Windows disk; restore or clone onto it from Waymark PE.");
 need(!b.readOnly,"Destination is read-only.");
 // Logical sectors define the on-disk addressing units and must match. The
 // native adapter uses buffered I/O and page-aligned buffers; 512n and 512e
 // devices can differ in physical atomic-write size without changing LBAs.
 auto physicalValid=[](const State&s){return s.physical>=s.logical&&s.physical<=4096&&(s.physical&(s.physical-1))==0;};
 need(a.logical>=512&&a.logical<=4096&&(a.logical&(a.logical-1))==0&&a.logical==b.logical&&physicalValid(a)&&physicalValid(b),"Disk logical sector sizes differ or sector sizes are unsupported.");
 // A smaller destination is allowed only when every partition fits; plan() checks that.
 need(a.bytes>=a.logical*4ull&&b.bytes>=a.logical*4ull&&a.bytes%a.logical==0&&b.bytes%b.logical==0,"Disk capacity is too small or not sector aligned.");
}
struct Patch {uint64_t offset;std::vector<unsigned char> data;};
inline std::vector<unsigned char> readExact(Endpoint&e,uint64_t offset,size_t bytes){std::vector<unsigned char>b(bytes);need(e.read(offset,b.data(),bytes)==bytes,"Disk metadata read failed or was short.");return b;}
inline void partitionRanges(const std::vector<std::pair<uint64_t,uint64_t>>&ranges){auto r=ranges;std::sort(r.begin(),r.end());for(size_t i=1;i<r.size();++i)need(r[i-1].second<r[i].first,"Partition ranges overlap.");}
// Parse on-disk metadata, never trust a layout label alone. Canonical basic GPT
// supports backup relocation on larger targets without resizing partitions.
inline std::vector<Patch> plan(Endpoint&s,const State&a,const State&b){
 auto m=readExact(s,0,a.logical);need(m[510]==0x55&&m[511]==0xaa,"Source has no supported MBR signature.");
 bool gpt=false;unsigned used=0;std::vector<std::pair<uint64_t,uint64_t>> ranges;
 for(unsigned i=0;i<4;++i){auto p=m.data()+446+16*i;auto type=p[4];if(!type){need(u32(p+8)==0&&u32(p+12)==0,"Malformed empty MBR entry.");continue;}++used;
  if(type==0xee){gpt=true;need(i==0&&u32(p+8)==1&&(u32(p+12)==std::min<uint64_t>(a.bytes/a.logical-1,0xffffffffull)||u32(p+12)==0xffffffffu),"Unsupported protective MBR slot or invalid bounds."); /* Windows writes 0xFFFFFFFF on GPT disks of every size; the UEFI form is the size minus one */continue;}
  need((p[0]==0||p[0]==0x80)&&type!=0x42&&type!=5&&type!=0xf&&type!=0x85,"Dynamic, extended, or malformed MBR disks are unsupported.");
  uint64_t first=u32(p+8),count=u32(p+12);need(first&&count&&first<a.bytes/a.logical&&count<=a.bytes/a.logical-first,"MBR partition exceeds disk bounds.");ranges.push_back({first,first+count-1});
 }
 if(!gpt){need(a.layout=="MBR","Source layout disagrees with MBR metadata.");partitionRanges(ranges);
  for(auto&r:ranges)need(r.second<b.bytes/b.logical,"Destination is too small: a source partition ends beyond its capacity.");
  // A larger destination can retain a former GPT backup header outside the
  // copied source range. Invalidate its final sector and verify that patch;
  // extra capacity otherwise remains unallocated, without a secure erase.
  if(b.bytes>a.bytes)return {{b.bytes-b.logical,std::vector<unsigned char>(b.logical,0)}};
  return {};
 }
 need(used==1&&a.layout=="GPT","Hybrid GPT/MBR layouts are unsupported.");
 const uint64_t last=a.bytes/a.logical-1;auto primary=readExact(s,a.logical,a.logical),backup=readExact(s,last*a.logical,a.logical);
 auto header=[&](std::vector<unsigned char>&h,uint64_t current,uint64_t alternate){
  need(memcmp(h.data(),"EFI PART",8)==0&&u32(h.data()+8)==0x10000&&u32(h.data()+12)==92&&u32(h.data()+20)==0,"Unsupported GPT header.");
  auto crc=u32(h.data()+16);put32(h.data()+16,0);need(crc32(h.data(),92)==crc,"GPT header CRC mismatch.");put32(h.data()+16,crc);
  need(u64(h.data()+24)==current&&u64(h.data()+32)==alternate,"GPT header locations disagree.");
 };
 header(primary,1,last);header(backup,last,1);
 auto p=primary.data(),q=backup.data();uint32_t count=u32(p+80),size=u32(p+84);uint64_t tableBytes=uint64_t(count)*size;
 need(count&&count<=131072&&size>=128&&size<=4096&&(size&(size-1))==0&&tableBytes<=16*1024*1024,"Unsupported GPT table dimensions.");
 uint64_t sectors=(tableBytes+a.logical-1)/a.logical,first=u64(p+40),end=u64(p+48);
 need(sectors<last/2&&u64(p+72)==2&&u64(q+72)==last-sectors&&first>=2+sectors&&first<=end&&end<last-sectors,"GPT table or usable bounds are invalid.");
 need(memcmp(p+40,q+40,32)==0&&memcmp(p+80,q+80,12)==0,"Primary and backup GPT metadata disagree.");
 need(std::any_of(p+56,p+72,[](unsigned char c){return c!=0;}),"GPT disk identity is empty.");
 auto table=readExact(s,2ull*a.logical,static_cast<size_t>(sectors*a.logical));auto second=readExact(s,(last-sectors)*a.logical,table.size());
 need(table==second&&crc32(table.data(),static_cast<size_t>(tableBytes))==u32(p+88),"GPT partition table CRC/content mismatch.");
 const unsigned char ldmData[16]={0xa0,0x60,0x9b,0xaf,0x31,0x14,0x62,0x4f,0xbc,0x68,0x33,0x11,0x71,0x4a,0x69,0xad};
 const unsigned char ldmMeta[16]={0xaa,0xc8,0x08,0x58,0x8f,0x7e,0xe0,0x42,0x85,0xd2,0xe1,0xe9,0x04,0x34,0xcf,0xb3};
 std::vector<std::array<unsigned char,16>> partitionIds;
 const unsigned char spaces[16]={0x8f,0xaf,0x5c,0xe7,0x80,0xf6,0xee,0x4c,0xaf,0xa3,0xb0,0x01,0xe5,0x6e,0xfc,0x2d};
 ranges.clear();for(uint32_t i=0;i<count;++i){auto e=table.data()+size_t(i)*size;bool empty=std::all_of(e,e+16,[](unsigned char c){return c==0;});if(empty)continue;
  need(memcmp(e,ldmData,16)&&memcmp(e,ldmMeta,16),"Dynamic GPT disks are unsupported.");
  need(memcmp(e,spaces,16)!=0,"Storage Spaces disks are unsupported.");
  std::array<unsigned char,16> id{};memcpy(id.data(),e+16,16);need(std::any_of(id.begin(),id.end(),[](unsigned char c){return c!=0;}),"GPT partition identity is empty.");partitionIds.push_back(id);
  uint64_t start=u64(e+32),finish=u64(e+40);need(start>=first&&finish>=start&&finish<=end,"GPT partition exceeds usable bounds.");ranges.push_back({start,finish});}
 std::sort(partitionIds.begin(),partitionIds.end());need(std::adjacent_find(partitionIds.begin(),partitionIds.end())==partitionIds.end(),"GPT partition identities are duplicated.");
 partitionRanges(ranges);if(a.bytes==b.bytes)return {};
 const uint64_t newLast=b.bytes/b.logical-1,newEnd=newLast-sectors-1;
 need(newLast>2*sectors+2&&newEnd>=first&&std::all_of(ranges.begin(),ranges.end(),[&](const std::pair<uint64_t,uint64_t>&r){return r.second<=newEnd;}),"Destination is too small: a source partition ends beyond its capacity.");
 put64(p+32,newLast);put64(p+48,newEnd);put64(q+24,newLast);put64(q+48,newEnd);put64(q+72,newLast-sectors);
 put32(p+16,0);put32(p+16,crc32(p,92));put32(q+16,0);put32(q+16,crc32(q,92));
 // Grow only the protective MBR coverage, never a user partition.
 put32(m.data()+446+12,static_cast<uint32_t>(std::min<uint64_t>(newLast,0xffffffffull)));
 return {{0,std::move(m)},{a.logical,std::move(primary)},{(newLast-sectors)*a.logical,std::move(table)},{newLast*a.logical,std::move(backup)}};
}
// Live clone: reads inside a snapshotted or locked volume come from its frozen device; partition tables, gaps and
// partitions without a map come from the raw disk, so any change there between the copy and verify passes fails the SHA-256 check.
// VSS does not preserve clusters that were free at snapshot time, and Intelligent sector copy skips free clusters on purpose,
// so free clusters (per the file system's own NTFS bitmap or FAT/exFAT allocation map) are returned as zeros.
// heap: volume offset of the cluster that bit 0 describes (FAT/exFAT cluster 2); everything before it is in use. NTFS: 0.
struct Frozen {uint64_t start=0,length=0,cluster=0,heap=0;std::vector<unsigned char> used;std::function<size_t(uint64_t,void*,size_t)> read;uint64_t zeroCluster=UINT64_MAX;};
struct ClusterRun {uint64_t first,count;};
// Validate the complete file before changing the bitmap. The hibernation header stays allocated so restore always writes zeros.
inline uint64_t excludeFileRuns(Frozen& f,uint64_t clusters,std::vector<ClusterRun> runs,bool keepHead){
 if(runs.empty()||!f.cluster||f.heap||clusters>f.length/f.cluster||clusters/8+(clusters%8!=0)>f.used.size()||(keepHead&&f.zeroCluster!=UINT64_MAX))return 0;
 const uint64_t head=keepHead?runs.front().first:UINT64_MAX;
 std::sort(runs.begin(),runs.end(),[](const ClusterRun& a,const ClusterRun& b){return a.first<b.first;});
 uint64_t previous=0,count=0;
 for(const auto& run:runs){
  if(!run.count||run.first<previous||run.first>=clusters||run.count>clusters-run.first)return 0;
  const uint64_t end=run.first+run.count;
  if(f.zeroCluster>=run.first&&f.zeroCluster<end)return 0;
  for(uint64_t c=run.first;c<end;++c)if(!(f.used[size_t(c/8)]&(1u<<(c%8))))return 0;
  previous=end;count+=run.count;
 }
 for(const auto& run:runs)for(uint64_t c=run.first;c<run.first+run.count;++c)
  if(c!=head)f.used[size_t(c/8)]&=static_cast<unsigned char>(~(1u<<(c%8)));
 if(keepHead)f.zeroCluster=head;
 return (count-uint64_t(keepHead))*f.cluster;
}
// The tail of a bitmap's last byte is not a cluster: mark it used, so the partition tail past the last cluster is never free.
inline void padUsed(std::vector<unsigned char>&used,uint64_t clusters){if(clusters%8)used[size_t(clusters/8)]|=static_cast<unsigned char>(0xff<<(clusters%8));}
// True when volume-relative [rel, rel+n) lies in the cluster area and every cluster it touches is free.
inline bool freeIn(const Frozen&f,uint64_t rel,uint64_t n){if(!f.cluster||n==0||rel<f.heap)return false;rel-=f.heap;
 for(uint64_t c=rel/f.cluster,last=(rel+n-1)/f.cluster;c<=last;++c)if(c/8>=f.used.size()||(f.used[size_t(c/8)]>>(c%8)&1))return false;return true;}
// True when [off, off+n) lies inside one frozen volume and every cluster it touches is free.
inline bool allFree(const std::vector<Frozen>&frozen,uint64_t off,uint64_t n){for(auto&f:frozen)if(off>=f.start&&off+n<=f.start+f.length)return freeIn(f,off-f.start,n);return false;}
inline void zeroFree(const Frozen&f,uint64_t rel,unsigned char*p,size_t n){
 if(!f.cluster||rel+n<=f.heap)return;const uint64_t from=std::max<uint64_t>(rel,f.heap)-f.heap,to=rel+n-f.heap;
 for(uint64_t c=from/f.cluster,last=(to-1)/f.cluster;c<=last;++c){if(c/8>=f.used.size())break;if(c!=f.zeroCluster&&(f.used[size_t(c/8)]>>(c%8)&1))continue;
  auto begin=std::max<uint64_t>(from,c*f.cluster),end=std::min<uint64_t>(to,(c+1)*f.cluster);memset(p+size_t(begin+f.heap-rel),0,size_t(end-begin));}}
// FAT12/16/32 or exFAT: the used-cluster map, parsed from the volume's own raw bytes. read(off,p,n) is volume-relative; f.length
// (partition bytes) must be set. Fills f.cluster, f.heap and f.used and returns the name Windows gives that file system (L"FAT"
// for FAT12/16, L"FAT32", L"exFAT"). Throws on any doubt; f is then unchanged and the volume is copied in full.
// shortcut: bad clusters stay used (copied); a device with sectors over 512 bytes fails the 512-byte boot read and is copied in full.
inline const wchar_t* fatUsed(const std::function<size_t(uint64_t,void*,size_t)>&read,Frozen&f){
 auto u16=[](const unsigned char*p){return uint32_t(p[0])|(uint32_t(p[1])<<8);};
 std::vector<unsigned char> buf(1u<<20);auto rd=[&](uint64_t off,uint64_t n){need(n<=buf.size()&&read(off,buf.data(),size_t(n))==n,"The volume could not be read.");};
 rd(0,512);unsigned char b[512];memcpy(b,buf.data(),512);need(b[510]==0x55&&b[511]==0xaa,"No boot sector signature.");
 std::vector<unsigned char> used;uint64_t cluster=0,heap=0,count=0;const wchar_t*name=L"FAT";
 if(memcmp(b+3,"EXFAT   ",8)==0){
  need(std::all_of(b+0x0b,b+0x40,[](unsigned char c){return c==0;}),"The exFAT reserved bytes are not zero.");
  const unsigned bps=b[0x6c],spc=b[0x6d],fats=b[0x6e],active=u16(b+0x6a)&1;need(bps>=9&&bps<=12&&spc<=25-bps&&fats>=1&&fats<=2&&active<fats,"The exFAT geometry is invalid.");
  const uint64_t length=u64(b+0x48),fatOff=u32(b+0x50),fatLen=u32(b+0x54),heapOff=u32(b+0x58),root=u32(b+0x60);count=u32(b+0x5c);
  need(length<=(f.length>>bps)&&fatOff>=24&&count>=1&&count<=0xfffffff5ull&&(fatLen<<bps)>=(count+2)*4&&heapOff>=fatOff+fatLen*fats&&heapOff+(count<<spc)<=length&&root>=2&&root<=count+1,"The exFAT boot sector is inconsistent.");
  const uint64_t cb=1ull<<(bps+spc),fatBase=(fatOff+active*fatLen)<<bps;const size_t cbs=size_t(cb);std::vector<unsigned char> data(cbs),sec(size_t(1)<<bps);uint64_t cached=~0ull;
  auto next=[&](uint64_t c){const uint64_t at=fatBase+c*4,s=at>>bps<<bps;if(s!=cached){need(read(s,sec.data(),sec.size())==sec.size(),"The FAT could not be read.");cached=s;}return uint64_t(u32(sec.data()+(at-s)));};
  // Follows a cluster chain of the active FAT, giving fn each cluster until it returns true; at most `most` clusters, all distinct.
  auto walk=[&](uint64_t c,uint64_t most,const std::function<bool(const unsigned char*)>&fn){std::vector<uint64_t> seen;bool done=false;
   while(!done&&seen.size()<most){need(c>=2&&c<=count+1,"An exFAT chain leaves the cluster heap.");seen.push_back(c);
    need(read((heapOff<<bps)+(c-2)*cb,data.data(),cbs)==cbs,"A cluster could not be read.");done=fn(data.data());if(!done)c=next(c);}
   need(done,"An exFAT chain ends too early.");std::sort(seen.begin(),seen.end());need(std::adjacent_find(seen.begin(),seen.end())==seen.end(),"An exFAT chain loops.");};
  uint64_t first=0,bytes=0;bool found=false; // the Allocation Bitmap entry (0x81) of the active FAT, in the root directory
  walk(root,std::max<uint64_t>(1,(1ull<<20)/cb),[&](const unsigned char*d){for(size_t o=0;o+32<=cbs;o+=32){if(d[o]==0)return true;if(d[o]==0x81&&unsigned(d[o+1]&1)==active){first=u32(d+o+0x14);bytes=u64(d+o+0x18);found=true;return true;}}return false;});
  const uint64_t need8=(count+7)/8;need(found&&bytes>=need8,"The exFAT allocation bitmap was not found or is too short.");
  walk(first,(need8+cb-1)/cb,[&](const unsigned char*d){used.insert(used.end(),d,d+cbs);return used.size()>=need8;});used.resize(size_t(need8));
  auto bit=[&](uint64_t c){return (used[size_t((c-2)/8)]>>((c-2)%8)&1)!=0;};need(bit(first)&&bit(root),"The exFAT bitmap does not mark itself and the root directory as used.");
  cluster=cb;heap=heapOff<<bps;name=L"exFAT";
 }else{
  const unsigned bps=u16(b+0x0b),spc=b[0x0d],rsvd=u16(b+0x0e),fats=b[0x10],rootEnt=u16(b+0x11);
  const uint64_t total=u16(b+0x13)?u16(b+0x13):u32(b+0x20),fatsz=u16(b+0x16)?u16(b+0x16):u32(b+0x24);
  need((bps==512||bps==1024||bps==2048||bps==4096)&&spc&&(spc&(spc-1))==0&&spc<=128&&rsvd>=1&&fats>=1&&fats<=2&&total&&fatsz,"The FAT boot sector is invalid.");
  const uint64_t first=rsvd+fats*fatsz+(uint64_t(rootEnt)*32+bps-1)/bps;need(total>first&&total*bps<=f.length,"The FAT file system does not fit its partition.");
  count=(total-first)/spc;const bool f32=!u16(b+0x16)&&!rootEnt,f12=count<4085;
  need(count>=1&&count<=0x0ffffff5ull&&f32==(count>=65525),"The FAT cluster count does not match its type.");
  const uint64_t want=f32?(count+2)*4:f12?((count+2)*3+1)/2:(count+2)*2;need(fatsz*bps>=want,"The FAT is too short for its clusters.");
  used.assign(size_t((count+7)/8),0);
  // A cluster is used when its entry is non-zero in ANY FAT copy (covers a stale mirror); bad-cluster marks are non-zero too.
  for(unsigned k=0;k<fats;++k)for(uint64_t pos=0;pos<want;){
   const uint64_t len=std::min<uint64_t>(buf.size(),(want-pos+bps-1)/bps*bps);rd((rsvd+k*fatsz)*bps+pos,len);if(!pos)need(buf[0]==b[0x15],"FAT[0] does not match the media byte.");
   const uint64_t w=f32?4:f12?0:2,from=w?pos/w:0,to=w?(pos+len)/w:count+2; // FAT12 (6 KB at most) is one piece
   for(uint64_t n=std::max<uint64_t>(from,2);n<std::min<uint64_t>(to,count+2);++n){const unsigned char*q=buf.data()+(w?n*w-pos:n+n/2);
    const uint32_t e=f32?u32(q)&0x0fffffffu:f12?(n&1?u16(q)>>4:u16(q)&0xfff):u16(q);if(e)used[size_t((n-2)/8)]|=static_cast<unsigned char>(1u<<((n-2)%8));}
   pos+=len;}
  if(f32){const uint64_t root=u32(b+0x2c);need(root>=2&&root<=count+1&&(used[size_t((root-2)/8)]>>((root-2)%8)&1),"The FAT32 root directory cluster is free or out of range.");}
  cluster=uint64_t(spc)*bps;heap=first*bps;name=f32?L"FAT32":L"FAT";
 }
 padUsed(used,count);f.cluster=cluster;f.heap=heap;f.used=std::move(used);return name;}
inline std::function<size_t(uint64_t,void*,size_t)> snapshotReads(std::function<size_t(uint64_t,void*,size_t)> raw,std::vector<Frozen> frozen){
 return [raw,frozen=std::move(frozen)](uint64_t off,void*p,size_t n){auto out=static_cast<unsigned char*>(p);size_t done=0;
  while(done<n){uint64_t at=off+done;size_t piece=n-done;const Frozen*hit=nullptr;
   for(auto&f:frozen){if(at>=f.start&&at<f.start+f.length){hit=&f;piece=size_t(std::min<uint64_t>(piece,f.start+f.length-at));break;}if(f.start>at)piece=size_t(std::min<uint64_t>(piece,f.start-at));}
   if(hit&&freeIn(*hit,at-hit->start,piece)){memset(out+done,0,piece);done+=piece;continue;} // wholly free: zeros without reading the device
   size_t got=hit?hit->read(at-hit->start,out+done,piece):raw(at,out+done,piece);if(got!=piece)return done+got;if(hit)zeroFree(*hit,at-hit->start,out+done,piece);done+=piece;}
  return done;};}
inline void overlay(unsigned char*p,uint64_t off,size_t n,const std::vector<Patch>&patches){for(auto&patch:patches){auto begin=std::max<uint64_t>(off,patch.offset),end=std::min<uint64_t>(off+n,patch.offset+patch.data.size());if(begin<end)memcpy(p+size_t(begin-off),patch.data.data()+size_t(begin-patch.offset),size_t(end-begin));}}
// Restore some partitions in place: only these byte ranges (sorted, not overlapping) are copied from the image and read
// back. The destination's partition table and its other partitions are never written.
inline uint64_t restoreRangeBytes(const std::vector<std::pair<uint64_t,uint64_t>>&ranges,const State&a,const State&b){
 const uint64_t limit=(std::min)(a.bytes,b.bytes);uint64_t work=0,end=0;
 for(auto&r:ranges){
  need(r.second&&r.first>=end&&r.first<=limit&&r.second<=limit-r.first&&r.first%b.logical==0&&r.second%b.logical==0,"A chosen partition overlaps another, or lies outside the image or the destination.");
  end=r.first+r.second;work+=r.second;
 }
 need(work>0,"No partition was chosen.");return work;
}
template<class Hash,class Progress> Outcome restoreRanges(Endpoint&s,Endpoint&d,const State&a,const State&b,std::atomic<bool>&cancel,Progress progress,const std::vector<std::pair<uint64_t,uint64_t>>&ranges){
 Outcome out;try{
  auto stop=[&]{if(cancel.load()){out.cancelled=true;throw std::runtime_error("Cancelled.");}};
  auto recheck=[&]{auto currentTarget=d.state();if(out.incomplete){currentTarget.layout=b.layout;currentTarget.layoutIdentity=b.layoutIdentity;}need(same(a,s.state())&&same(b,currentTarget),"Device identity, disk layout, or offline state changed. Review again.");eligible(a,b);stop();}; // after a write the destination is reopened without its layout, as in clone()
  recheck();const uint64_t work=restoreRangeBytes(ranges,a,b);
  constexpr size_t chunk=4*1024*1024;std::vector<unsigned char> buffer(chunk),target(chunk);Hash written,readBack;uint64_t done=0,since=0;
  // Same layout by definition, so every chunk is compared first and written only when it differs or cannot be read.
  for(auto&r:ranges)for(uint64_t off=r.first;off<r.first+r.second;){const auto n=static_cast<size_t>(std::min<uint64_t>(chunk,r.first+r.second-off));stop();if((since+=n)>=(256ull<<20)){recheck();since=0;}
   need(s.read(off,buffer.data(),n)==n,"Image read failed or was short.");written.add(buffer.data(),static_cast<unsigned long>(n));
   if(readable(d,off,target.data(),n)&&memcmp(target.data(),buffer.data(),n)==0)out.unchanged+=n;
   else{if(!out.incomplete){recheck();out.incomplete=true;}need(d.write(off,buffer.data(),n)==n,"Destination write failed or was short.");}off+=n;done+=n;out.bytes=done;progress(done,work,1);}
  need(d.flush(),"Destination flush failed.");recheck();done=0;
  for(auto&r:ranges)for(uint64_t off=r.first;off<r.first+r.second;){const auto n=static_cast<size_t>(std::min<uint64_t>(chunk,r.first+r.second-off));stop();
   need(d.read(off,buffer.data(),n)==n,"Destination read-back failed or was short.");readBack.add(buffer.data(),static_cast<unsigned long>(n));off+=n;done+=n;progress(done,work,2);}
  const auto digest=written.finish();need(readBack.finish()==digest,"Destination read-back differs from what was written.");recheck();
  std::wostringstream hash;hash<<std::hex<<std::setfill(L'0');for(auto c:digest)hash<<std::setw(2)<<unsigned(c);out.sha256=hash.str();
  out.success=true;out.incomplete=false;out.message=L"Restored "+std::to_wstring(ranges.size())+L" partition(s) in place: every byte written was read back and matches the image. The partition table and the other partitions were not changed. This is not a boot test."+skippedNote(out);
 }catch(const std::exception&e){std::string m=e.what();out.message.assign(m.begin(),m.end());if(out.incomplete)out.message+=L" The restored partitions are INCOMPLETE and must not be used. No rollback is available.";}
 return out;}
// zero: destination byte ranges to overwrite with zeros and read back. Only the parts beyond the copied
// data are written (the copy replaces the rest); the caller chooses quick erase or full zeroing.
// skipFree (restore, live clone): chunks the source marks as free file-system space are not written or read back, and the destination
// keeps whatever those free clusters held. With hashFree (image format 1-2) they still count as zeros in the SHA-256; otherwise they are
// not read or hashed, and every other chunk is hashed after its 8-byte chunk number (as in wimg_format.hpp, version 3).
template<class Hash,class Progress> Outcome clone(Endpoint&s,Endpoint&d,const State&a,const State&b,std::atomic<bool>&cancel,Progress progress,bool live=false,const std::vector<std::pair<uint64_t,uint64_t>>&zero={},bool skipFree=false){
 Outcome out;try{
  auto recheck=[&]{auto currentTarget=d.state();if(out.incomplete){currentTarget.layout=b.layout;currentTarget.layoutIdentity=b.layoutIdentity;}need(same(a,s.state())&&same(b,currentTarget),"Device identity, disk layout, or offline state changed. Review again.");eligible(a,b,live);if(cancel.load()){out.cancelled=true;throw std::runtime_error("Cancelled.");}};
  recheck();auto patches=plan(s,a,b);recheck();
  // A full recheck is ~1 ms of IOCTLs per disk (measured 0.89 ms on NVMe), so per-chunk
  // rechecks added ~22 min to a 238.5 GiB clone. Always recheck right before the first write (firstWrite),
  // then every 256 MiB or 2 s; cancel is still honoured every chunk.
  auto checked=std::chrono::steady_clock::now();uint64_t since=0;
  auto periodic=[&](size_t n){if(cancel.load()){out.cancelled=true;throw std::runtime_error("Cancelled.");}since+=n;if(since>=(256ull<<20)||std::chrono::steady_clock::now()-checked>=std::chrono::seconds(2)){recheck();since=0;checked=std::chrono::steady_clock::now();}};
  auto firstWrite=[&]{if(!out.incomplete){recheck();out.incomplete=true;}};
  constexpr size_t chunk=4*1024*1024;std::vector<unsigned char> buffer(chunk),target(chunk);Hash original,again,written,readBack;const uint64_t total=std::min<uint64_t>(a.bytes,b.bytes);std::vector<std::pair<uint64_t,uint64_t>> wipe;uint64_t tail=0;
  for(auto&r:zero){uint64_t from=std::max<uint64_t>(r.first,total),to=std::min<uint64_t>(r.second,b.bytes);if(from<to){wipe.push_back({from,to});tail+=to-from;}}
  std::sort(wipe.begin(),wipe.end());for(size_t i=1;i<wipe.size();++i)need(wipe[i-1].second<=wipe[i].first,"Erase ranges overlap.");
  const uint64_t work=total+tail;const std::vector<unsigned char> zeros(chunk,0);
  std::vector<uint64_t> skipped;uint64_t freeBytes=0;
  auto patched=[&](uint64_t off,size_t n){for(auto&p:patches)if(p.offset<off+n&&p.offset+p.data.size()>off)return true;return false;};
  auto isFree=[&](uint64_t off){return std::binary_search(skipped.begin(),skipped.end(),off);};
  auto unusedIn=[&](uint64_t off,size_t n){return bool(s.unused)&&s.unused(off,n);};const bool indexed=!s.hashFree&&bool(s.unused);
  auto feed=[&](Hash&h,uint64_t off,const unsigned char*p,size_t n){if(indexed){unsigned char b[8];put64(b,off/chunk);h.add(b,8);}h.add(p,static_cast<unsigned long>(n));};
  // Compare before write (as Macrium's Rapid Delta Restore): chunk 0 decides for the run. When its first MiB (partition tables, GPT
  // patches overlaid) already matches, the destination holds this layout, and each chunk is read first and written only when it
  // differs or cannot be read. Skipped chunks still go into `written` and are read back in pass 2, so the proof is unchanged.
  bool compare=false;
  for(uint64_t off=0;off<total;){auto n=static_cast<size_t>(std::min<uint64_t>(chunk,total-off));const bool freeHere=unusedIn(off,n);
   std::future<void> hashing; // 3c: `original` is hashed beside the write; joined before the buffer is read into again
   if(freeHere&&!s.hashFree)std::fill_n(buffer.begin(),n,static_cast<unsigned char>(0)); // a free chunk of a version-3 image or a snapshot: neither read nor hashed
   else{need(s.read(off,buffer.data(),n)==n,"Source read failed or was short; no sectors are skipped.");
    if(patched(off,n))feed(original,off,buffer.data(),n); // overlay() below changes the buffer
    else hashing=std::async(std::launch::async,[&,off,n]{feed(original,off,buffer.data(),n);});}
   if(skipFree&&freeHere&&!patched(off,n)){if(hashing.valid())hashing.get();skipped.push_back(off);freeBytes+=n;periodic(n);off+=n;out.bytes=off;progress(off,work,1);continue;}
   overlay(buffer.data(),off,n,patches);written.add(buffer.data(),static_cast<unsigned long>(n));periodic(n);
   bool held=false;if(off==0||compare){const bool got=readable(d,off,target.data(),n);if(off==0)compare=got&&memcmp(target.data(),buffer.data(),std::min<size_t>(n,1u<<20))==0;held=compare&&got&&memcmp(target.data(),buffer.data(),n)==0;}
   if(held)out.unchanged+=n;else{firstWrite();need(d.write(off,buffer.data(),n)==n,"Destination write failed or was short.");}
   if(hashing.valid())hashing.get();off+=n;out.bytes=off;progress(off,work,1);}
  uint64_t erased=0;for(auto&r:wipe)for(uint64_t off=r.first;off<r.second;){auto n=static_cast<size_t>(std::min<uint64_t>(chunk,r.second-off));periodic(n);firstWrite();need(d.write(off,zeros.data(),n)==n,"Erase write failed or was short.");off+=n;erased+=n;progress(total+erased,work,1);}
  for(auto&patch:patches){recheck();out.incomplete=true;need(d.write(patch.offset,patch.data.data(),patch.data.size())==patch.data.size(),"GPT metadata write failed.");}
  need(d.flush(),"Destination flush failed.");recheck();
  // An offline source or an image file cannot change during the job, so only the destination is read back and compared with
  // the hash of exactly what was written (relocated metadata included). A live source is read again as well.
  if(!live)for(uint64_t off=0;off<total;){auto n=static_cast<size_t>(std::min<uint64_t>(chunk,total-off));periodic(n);if(isFree(off)){off+=n;progress(off,work,2);continue;}need(d.read(off,target.data(),n)==n,"Destination read-back failed or was short.");readBack.add(target.data(),static_cast<unsigned long>(n));off+=n;progress(off,work,2);}
  if(!live)need(readBack.finish()==written.finish(),"Destination read-back differs from what was written.");
  if(live)for(uint64_t off=0;off<total;){auto n=static_cast<size_t>(std::min<uint64_t>(chunk,total-off));periodic(n);if(unusedIn(off,n)&&!s.hashFree)std::fill_n(buffer.begin(),n,static_cast<unsigned char>(0));else{need(s.read(off,buffer.data(),n)==n,"Source verification read failed.");feed(again,off,buffer.data(),n);}if(isFree(off)){off+=n;progress(off,work,2);continue;}overlay(buffer.data(),off,n,patches);need(d.read(off,target.data(),n)==n,"Destination read-back failed or was short.");need(memcmp(buffer.data(),target.data(),n)==0,"Destination full read-back differs from the reviewed source/metadata plan.");off+=n;progress(off,work,2);}
  erased=0;for(auto&r:wipe)for(uint64_t off=r.first;off<r.second;){auto n=static_cast<size_t>(std::min<uint64_t>(chunk,r.second-off));periodic(n);std::fill(buffer.begin(),buffer.begin()+n,static_cast<unsigned char>(0));overlay(buffer.data(),off,n,patches);need(d.read(off,target.data(),n)==n&&memcmp(buffer.data(),target.data(),n)==0,"The erased area did not read back as zeros.");off+=n;erased+=n;progress(total+erased,work,2);}
  for(auto&patch:patches){recheck();auto read=readExact(d,patch.offset,patch.data.size());need(read==patch.data,"Relocated GPT metadata read-back differs.");}
  auto digest=original.finish();if(live)need(digest==again.finish(),"Source changed during cloning (SHA-256 mismatch).");recheck();
  // Re-parse the destination to independently validate relocated GPT CRCs/bounds.
  auto destinationLayout=b;destinationLayout.layout=a.layout;plan(d,destinationLayout,destinationLayout);recheck();std::wostringstream hash;hash<<std::hex<<std::setfill(L'0');for(auto c:digest)hash<<std::setw(2)<<unsigned(c);out.sha256=hash.str();
  out.success=true;out.incomplete=false;out.trimmed=a.bytes>b.bytes;out.erased=tail;out.message=live?L"Live clone completed from a VSS snapshot with full read-back and source SHA-256 stability verification. Partition sizes are unchanged. The clone keeps the source disk and partition IDs: boot it in place of the source, and do not connect both disks to one Windows at the same time. This is not a boot test.":L"Offline clone completed: every byte written was read back from the destination and matches what was written (SHA-256). Partition sizes are unchanged. This is not a boot test.";
  out.freeSkipped=freeBytes;out.message+=skippedNote(out);
 }catch(const std::exception&e){std::string m=e.what();out.message.assign(m.begin(),m.end());if(out.incomplete)out.message+=L" Destination is INCOMPLETE and must not be used as a verified clone. No rollback is available.";}
 return out;
}
}

