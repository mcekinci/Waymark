#define IMAGE_ENGINE_TEST
#include "../src/disk_image_clone.cpp"
#include "../src/disk_clone_engine.hpp"
#include "../src/disk_inventory_native.hpp"
#include "fixtures/fat32_v2.hpp"
#include <iostream>
using namespace diskclone;
static void check(bool b,const char*m){if(!b)throw std::runtime_error(m);}
struct Fixture {
 std::vector<unsigned char> source=std::vector<unsigned char>(2*1024*1024,17),target=std::vector<unsigned char>(source.size(),0);
 State a{"source",0,source.size(),512,512,true,false,false,"MBR"}, b{"target",1,target.size(),512,512,true,false,false,"MBR"};
 unsigned writes=0,states=0;bool corrupt=false,shortRead=false,shortWrite=false,hotplug=false,mutate=false,live=false,cancelWrite=false,targetLayoutChanged=false;std::atomic<bool> cancel{false};
 Fixture(){source[510]=0x55;source[511]=0xaa;std::fill(source.begin()+446,source.begin()+510,static_cast<unsigned char>(0));source[450]=7;source[454]=1;source[458]=16;}
 Endpoint endpoint(bool dest){return { [&,dest]{++states;auto s=dest?b:a;if(hotplug&&writes)s.identity="replacement";if(dest&&targetLayoutChanged&&writes){s.layout="GPT";s.layoutIdentity="new partitions";}return s;},[&,dest](uint64_t off,void*p,size_t n){auto&v=dest?target:source;if(off+n>v.size())return size_t(0);memcpy(p,v.data()+off,n);if(dest&&corrupt&&n)((unsigned char*)p)[0]^=1;return shortRead?n-1:n;},[&](uint64_t off,const void*p,size_t n){++writes;if(off+n>target.size())return size_t(0);memcpy(target.data()+off,p,n);if(mutate&&writes==1)source[1024]^=1;if(cancelWrite)cancel=true;return shortWrite?n-1:n;},[]{return true;}};}
 Outcome run(){auto s=endpoint(false),d=endpoint(true);return clone<image::Sha256>(s,d,a,b,cancel,[](uint64_t,uint64_t,unsigned){},live);}
};
static void checkObservedLayout(){
 physical::Disk disk;disk.state.identity="reviewed";disk.state.layout="GPT";
 physical::Part part;part.number=1;part.length=128ull<<20;disk.parts.push_back(part);
 auto layout=physical::observeDestinationLayout("reviewed",[]{return true;},[&]{return disk;});
 check(layout&&layout->parts[0].length==128ull<<20,"observed partition reports the resulting size");
 unsigned reads=0;
 check(!physical::observeDestinationLayout("reviewed",[]{return false;},[&]{++reads;return disk;})&&!reads,
  "a replaced disk is not inspected");
 check(!physical::observeDestinationLayout("reviewed",[]{return true;},[]()->physical::Disk{throw std::runtime_error("unreadable");}),
  "an unreadable layout has no observation");
 unsigned rechecks=0;
 check(!physical::observeDestinationLayout("reviewed",[&]{return ++rechecks==1;},[&]{return disk;})&&rechecks==2,
  "a disk changed during read-back cannot supply the observed layout");
 check(!physical::observeDestinationLayout("different",[]{return true;},[&]{return disk;}),
  "the returned layout must identify the reviewed destination");
}
static void gpt(Fixture&f,bool tail=false){
 std::fill(f.source.begin(),f.source.end(),static_cast<unsigned char>(0));f.a.layout=f.b.layout="GPT";
 auto m=f.source.data();m[510]=0x55;m[511]=0xaa;m[450]=0xee;put32(m+454,1);put32(m+458,uint32_t(f.source.size()/512-1));
 const uint64_t sector=f.a.logical,last=f.source.size()/sector-1,tableSectors=(16384+sector-1)/sector;put32(m+458,uint32_t(last));std::vector<unsigned char> table(size_t(tableSectors*sector),0);table[0]=0x28;table[16]=1;put64(table.data()+32,40);put64(table.data()+40,100);
 if(tail){auto p=table.data()+128;p[0]=0x28;p[16]=2;put64(p+32,last-100);put64(p+40,last-80);}
 const uint32_t tableCrc=crc32(table.data(),table.size());memcpy(m+2*sector,table.data(),table.size());memcpy(m+(last-tableSectors)*sector,table.data(),table.size());
 for(unsigned which=0;which<2;++which){auto h=m+(which?last:1)*sector;memcpy(h,"EFI PART",8);put32(h+8,0x10000);put32(h+12,92);put64(h+24,which?last:1);put64(h+32,which?1:last);put64(h+40,2+tableSectors);put64(h+48,last-tableSectors-1);h[56]=7;put64(h+72,which?last-tableSectors:2);put32(h+80,128);put32(h+84,128);put32(h+88,tableCrc);put32(h+16,crc32(h,92));}
}
// FAT / exFAT fixtures: every byte starts as 0xAA (old data in free clusters), used clusters hold 0xBB, metadata is what a formatter writes.
struct Vol {std::vector<unsigned char> v;std::vector<uint64_t> used;uint64_t heap=0,cluster=0,count=0,fat=0,fatBytes=0,root=0,bitmap=0;unsigned fats=0;};
static void put16(unsigned char*p,uint32_t x){p[0]=static_cast<unsigned char>(x);p[1]=static_cast<unsigned char>(x>>8);}
static void setFat(Vol&m,unsigned bits,unsigned k,uint64_t n,uint32_t value){auto p=m.v.data()+m.fat+k*m.fatBytes;
 if(bits==32)put32(p+4*n,value);else if(bits==16)put16(p+2*n,value);else{p+=n+n/2;uint32_t w=p[0]|(uint32_t(p[1])<<8);put16(p,n&1?(w&0x000f)|(value<<4):(w&0xf000)|value);}}
static void useCluster(Vol&m,unsigned bits,uint64_t c){std::fill_n(m.v.begin()+size_t(m.heap+(c-2)*m.cluster),size_t(m.cluster),static_cast<unsigned char>(0xbb));
 for(unsigned k=0;k<m.fats;++k)setFat(m,bits,k,c,bits==32?0x0fffffffu:bits==16?0xffffu:0xfffu);m.used.push_back(c);}
static Vol makeFat(unsigned bits,unsigned spc,uint64_t total,unsigned rsvd,unsigned rootEnt,const std::vector<uint64_t>&used){
 Vol m;m.fats=2;m.v.assign(size_t(total*512),0xaa);const uint64_t rootSectors=(uint64_t(rootEnt)*32+511)/512;uint64_t fatsz=1,count=0;
 for(;;++fatsz){count=(total-rsvd-2*fatsz-rootSectors)/spc;if(fatsz*512>=(bits==32?(count+2)*4:bits==16?(count+2)*2:((count+2)*3+1)/2))break;}
 m.count=count;m.cluster=spc*512ull;m.heap=(rsvd+2*fatsz+rootSectors)*512;m.fat=rsvd*512ull;m.fatBytes=fatsz*512;std::fill(m.v.begin(),m.v.begin()+size_t(m.heap),static_cast<unsigned char>(0));
 auto b=m.v.data();memcpy(b+3,"MSWIN4.1",8);put16(b+0x0b,512);b[0x0d]=static_cast<unsigned char>(spc);put16(b+0x0e,rsvd);b[0x10]=2;put16(b+0x11,rootEnt);if(total<65536)put16(b+0x13,uint32_t(total));else put32(b+0x20,uint32_t(total));b[0x15]=0xf8;
 if(bits==32){put32(b+0x24,uint32_t(fatsz));put32(b+0x2c,2);}else put16(b+0x16,uint32_t(fatsz));b[510]=0x55;b[511]=0xaa;
 for(unsigned k=0;k<2;++k){const uint32_t eoc=bits==32?0x0fffffffu:bits==16?0xffffu:0xfffu;setFat(m,bits,k,0,eoc-7);setFat(m,bits,k,1,eoc);}
 for(auto c:used)useCluster(m,bits,c);return m;}
// chain: the clusters of the allocation bitmap in order; root: the root directory cluster. With active=1 the first bitmap is a stale all-free one.
static Vol makeExfat(uint64_t total,unsigned shift,uint64_t heapOff,unsigned fats,unsigned active,const std::vector<uint64_t>&chain,uint64_t root,const std::vector<uint64_t>&used){
 Vol m;m.fats=fats;m.v.assign(size_t(total*512),0xaa);const uint64_t count=(total-heapOff)>>shift,fatLen=((count+2)*4+511)/512,nb=(count+7)/8;
 m.count=count;m.cluster=512ull<<shift;m.heap=heapOff*512;m.fat=24*512ull;m.fatBytes=fatLen*512;m.root=root;std::fill(m.v.begin(),m.v.begin()+size_t(m.heap),static_cast<unsigned char>(0));
 auto b=m.v.data();memcpy(b+3,"EXFAT   ",8);put64(b+0x48,total);put32(b+0x50,24);put32(b+0x54,uint32_t(fatLen));put32(b+0x58,uint32_t(heapOff));put32(b+0x5c,uint32_t(count));put32(b+0x60,uint32_t(root));put16(b+0x6a,active);b[0x6c]=9;b[0x6d]=static_cast<unsigned char>(shift);b[0x6e]=static_cast<unsigned char>(fats);b[510]=0x55;b[511]=0xaa;
 auto at=[&](uint64_t c){return m.v.data()+m.heap+(c-2)*m.cluster;};m.used=used;for(auto c:used)std::fill_n(at(c),size_t(m.cluster),static_cast<unsigned char>(0xbb));
 m.used.insert(m.used.end(),chain.begin(),chain.end());m.used.push_back(root);if(active)m.used.push_back(9);
 std::vector<unsigned char> bits(size_t(nb),0);for(auto c:m.used)bits[size_t((c-2)/8)]|=static_cast<unsigned char>(1u<<((c-2)%8));
 for(auto c:chain)std::fill_n(at(c),size_t(m.cluster),static_cast<unsigned char>(0));for(size_t i=0;i<bits.size();++i)at(chain[i/size_t(m.cluster)])[i%size_t(m.cluster)]=bits[i];m.bitmap=m.heap+(chain[0]-2)*m.cluster;
 for(unsigned k=0;k<fats;++k){setFat(m,32,k,0,0xfffffff8u);setFat(m,32,k,1,0xffffffffu);}
 for(size_t i=0;i<chain.size();++i)setFat(m,32,active,chain[i],i+1<chain.size()?uint32_t(chain[i+1]):0xffffffffu);setFat(m,32,active,root,0xffffffffu);
 std::fill_n(at(root),size_t(m.cluster),static_cast<unsigned char>(0));auto e=at(root);
 if(active){std::fill_n(at(9),size_t(m.cluster),static_cast<unsigned char>(0));setFat(m,32,active,9,0xffffffffu);e[0]=0x81;e[1]=0;put32(e+0x14,9);put64(e+0x18,nb);e+=32;}
 e[0]=0x81;e[1]=static_cast<unsigned char>(active);put32(e+0x14,uint32_t(chain[0]));put64(e+0x18,nb);return m;}
static std::function<size_t(uint64_t,void*,size_t)> memRead(const std::vector<unsigned char>&v){return [&v](uint64_t off,void*p,size_t n){if(off+n>v.size())return size_t(0);memcpy(p,v.data()+off,n);return n;};}
// Which 512-byte sectors of a volume of `length` bytes are in use: everything before the heap, the used clusters, the tail after the last cluster.
static std::vector<bool> usedMap(const Vol&m,uint64_t length){std::vector<bool> e(size_t(length/512),false);auto mark=[&](uint64_t a,uint64_t z){for(uint64_t o=a;o<z&&o<length;o+=512)e[size_t(o/512)]=true;};
 mark(0,m.heap);for(auto c:m.used)mark(m.heap+(c-2)*m.cluster,m.heap+(c-1)*m.cluster);mark(m.heap+m.count*m.cluster,length);return e;}
// The parser must name the file system, report the geometry, mark exactly usedMap() as in use, and snapshotReads must zero exactly the free sectors.
static void checkVolume(const Vol&m,uint64_t length,const wchar_t*name,const char*why){
 auto v=m.v;v.resize(size_t(length),0xaa);Frozen f;f.length=length;const std::wstring got=fatUsed(memRead(v),f);check(got==name&&f.cluster==m.cluster&&f.heap==m.heap,why);
 const std::vector<Frozen> fv{f};const auto want=usedMap(m,length);bool same=true;for(size_t s=0;s<want.size();++s)same=same&&(!allFree(fv,s*512,512))==want[s];check(same,why);
 f.read=memRead(v);std::vector<unsigned char> out(v.size());check(snapshotReads([](uint64_t,void*,size_t){return size_t(0);},{f})(0,out.data(),out.size())==out.size(),why);
 const std::vector<unsigned char> zero(512,0);for(size_t s=0;s<want.size();++s)same=same&&(want[s]?std::equal(out.begin()+s*512,out.begin()+s*512+512,v.begin()+s*512):std::equal(out.begin()+s*512,out.begin()+s*512+512,zero.begin()));check(same,why);}
static bool refuses(std::vector<unsigned char> v,uint64_t length,std::function<size_t(uint64_t,void*,size_t)> custom=nullptr){Frozen f;f.length=length;bool threw=false;try{fatUsed(custom?custom:memRead(v),f);}catch(const std::exception&){threw=true;}return threw&&f.cluster==0&&f.used.empty();}
int main(){bool extentSkip=false;try{checkObservedLayout();
 {STORAGE_DEVICE_NUMBER other{FILE_DEVICE_DISK,3,0},source{FILE_DEVICE_DISK,1,0},cd{FILE_DEVICE_CD_ROM,1,0};
  check(!live::sourceExtentQueryRequired(other,sizeof(other),1)&&!live::sourceExtentQueryRequired(cd,sizeof(cd),1),"a volume on another disk or a CD without extents does not block a live copy");
  check(live::sourceExtentQueryRequired(source,sizeof(source),1)&&live::sourceExtentQueryRequired(other,0,1),"a volume on the source disk, or one Windows cannot place, without extents refuses a live copy");}
 {constexpr DWORD bytes=offsetof(VOLUME_DISK_EXTENTS,Extents)+2*sizeof(DISK_EXTENT);alignas(VOLUME_DISK_EXTENTS) BYTE data[bytes]{};auto&e=*reinterpret_cast<VOLUME_DISK_EXTENTS*>(data);
  e.NumberOfDiskExtents=1;e.Extents[0].DiskNumber=MAXDWORD;e.Extents[0].ExtentLength.QuadPart=1<<20;check(live::validateExtents(e,bytes),"the WinPE RAM disk (no physical disk number) is skipped, not refused");
  e.Extents[0].DiskNumber=0;check(!live::validateExtents(e,bytes),"a volume on a real disk is checked as before");
  e.NumberOfDiskExtents=2;e.Extents[1].DiskNumber=MAXDWORD;e.Extents[1].ExtentLength.QuadPart=1<<20;bool threw=false;try{live::validateExtents(e,bytes);}catch(const std::exception&){threw=true;}check(threw,"a mix of real and missing disk numbers is still refused");}
 for(uint32_t sector:{512u,4096u}){
  Fixture f;f.a.logical=f.a.physical=f.b.logical=f.b.physical=sector;gpt(f,true);f.b.bytes/=2;
  auto s=f.endpoint(false);auto parts=physical::reviewRestoreLayout(s,f.a,f.b,true);
  check(parts.size()==2&&parts[0].start==40ull*sector,"in-place review validates the original GPT and its logical sector size");
  check(physical::inPlaceRanges(parts,{parts[0]},{0},f.a,f.b).size()==1,"unticked tail does not block matching early partition");
  bool refused=false;try{physical::inPlaceRanges(parts,parts,{1},f.a,f.b);}catch(const std::exception&){refused=true;}check(refused,"ticked tail cannot exceed destination");
  refused=false;try{physical::reviewRestoreLayout(s,f.a,f.b,false);}catch(const std::exception&){refused=true;}check(refused,"whole-disk review still rejects the tail");
  f.source[sector+16]^=1;
  refused=false;try{physical::reviewRestoreLayout(s,f.a,f.b,true);}catch(const std::exception&){refused=true;}check(refused,"in-place review rejects corrupt source GPT");
 }

 {Fixture f;auto r=f.run();check(r.success&&f.source==f.target,"whole disk copy must succeed with readback");}
 {Fixture f;f.b.identity=f.a.identity;check(!f.run().success&&!f.writes,"alias must be blocked before writes");}
 {Fixture f;f.b.offline=false;check(f.run().success&&f.source==f.target,"an online destination is accepted by the engine; physical::run locks and dismounts its volumes first");}
 {Fixture f;f.b.running=true;check(!f.run().success&&!f.writes,"running system disk must be blocked");}
 {Fixture f;f.b.readOnly=true;check(!f.run().success&&!f.writes,"readonly target must be blocked");}
 {Fixture f;f.b.logical=4096;check(!f.run().success&&!f.writes,"sector mismatch must be blocked");}
 {Fixture f;put32(f.source.data()+458,4095);f.b.bytes-=512;check(!f.run().success&&!f.writes,"a smaller target that cuts a partition must be blocked");}
 {Fixture f;f.target.resize(1024*1024);f.b.bytes=f.target.size();auto r=f.run();check(r.success&&r.trimmed&&r.bytes==f.target.size()&&std::equal(f.target.begin(),f.target.end(),f.source.begin()),"smaller MBR target with every partition inside must clone the shared range");}
 {Fixture f;gpt(f);f.target.resize(1024*1024);f.b.bytes=f.target.size();auto r=f.run();check(r.success&&r.trimmed,"smaller GPT target must relocate the backup header inward");auto q=f.target.data()+f.target.size()-512;check(memcmp(q,"EFI PART",8)==0&&u64(q+24)==f.b.bytes/512-1&&u64(f.target.data()+1024+40)==100,"inward GPT backup at the new last LBA, partitions unchanged");}
 {Fixture f;gpt(f);f.target.resize(48*512);f.b.bytes=f.target.size();check(!f.run().success&&!f.writes,"smaller GPT target that cuts a partition must be blocked");}
 {Fixture f;f.source[450]=0x42;check(!f.run().success&&!f.writes,"dynamic MBR must be blocked");}
 {Fixture f;f.shortRead=true;check(!f.run().success&&!f.writes,"short metadata read must be blocked");}
 {Fixture f;f.shortWrite=true;auto r=f.run();check(!r.success&&r.incomplete,"short write must leave explicit incomplete state");}
 {Fixture f;f.corrupt=true;auto r=f.run();check(!r.success&&r.incomplete,"readback corruption must fail");}
 {Fixture f;f.hotplug=true;auto r=f.run();check(!r.success&&r.incomplete,"device replacement must fail");}
 {Fixture f;f.mutate=true;f.live=true;auto r=f.run();check(!r.success&&r.incomplete,"a live source that changes during the clone fails");}
 {Fixture f;f.mutate=true;auto r=f.run();check(r.success,"an offline source is opened without write sharing, so only the destination is read back and compared with what was written");}
 {Fixture f;f.cancel=true;check(!f.run().success&&!f.writes,"cancel before write must preserve target");}
 {Fixture f;f.target.resize(f.target.size()+512);f.b.bytes=f.target.size();check(f.run().success,"larger MBR target preserves partitions");}
 {Fixture f;gpt(f);check(f.run().success&&f.source==f.target,"equal GPT should clone");}
 {Fixture f;gpt(f);f.target.resize(f.target.size()+512);f.b.bytes=f.target.size();auto r=f.run();check(r.success,"GPT one-sector growth overlapping old backup should relocate");auto q=f.target.data()+f.target.size()-512;check(u64(q+24)==f.b.bytes/512-1&&u64(f.target.data()+512+32)==f.b.bytes/512-1,"new GPT header locations incorrect");check(u64(f.target.data()+1024+32)==40&&u64(f.target.data()+1024+40)==100,"GPT user partitions must not resize");}
 {Fixture f;gpt(f);f.target.resize(f.target.size()+1024*1024);f.b.bytes=f.target.size();check(f.run().success,"larger GPT relocation failed");}
 {Fixture f;gpt(f);f.source[512+16]^=1;check(!f.run().success&&!f.writes,"primary GPT CRC corruption must block writes");}
 {Fixture f;gpt(f);f.source[f.source.size()-512+16]^=1;check(!f.run().success&&!f.writes,"backup GPT CRC corruption must block writes");}
 {Fixture f;gpt(f);f.source[1024+60]^=1;check(!f.run().success&&!f.writes,"GPT entry CRC corruption must block writes");}
 {Fixture f;gpt(f);put64(f.source.data()+512+72,~0ull);put32(f.source.data()+512+16,0);put32(f.source.data()+512+16,crc32(f.source.data()+512,92));check(!f.run().success&&!f.writes,"GPT table overflow must block writes");}
 {Fixture f;f.cancelWrite=true;auto r=f.run();check(!r.success&&r.incomplete&&r.cancelled,"mid-write cancel must report incomplete");}
 {Fixture f;gpt(f);f.corrupt=true;check(!f.run().success,"GPT readback corruption must fail");}
 {Fixture f;gpt(f);memcpy(f.source.data()+462,f.source.data()+446,16);memset(f.source.data()+446,0,16);check(!f.run().success&&!f.writes,"noncanonical protective MBR slot must be refused");}
 {Fixture f;gpt(f);put32(f.source.data()+458,0xffffffffu);auto r=f.run();check(r.success&&f.target==f.source,"a Windows-style protective MBR (size 0xFFFFFFFF on a small disk) clones");}
 {Fixture f;gpt(f);put32(f.source.data()+458,12345u);check(!f.run().success&&!f.writes,"a protective MBR of any other size is still refused");}
 {Fixture f;f.targetLayoutChanged=true;check(f.run().success,"target partition layout changes after overwrite are expected");}
 {Fixture f;f.a.logical=f.a.physical=f.b.logical=f.b.physical=4096;gpt(f);f.target.resize(f.target.size()+4096);f.b.bytes=f.target.size();check(f.run().success,"4096-byte sector GPT relocation failed");}
 {Fixture f;f.b.identity.clear();check(!f.run().success&&!f.writes,"missing stable identity must block writes");}
 {Fixture f,prior;prior.source.resize(3*1024*1024);prior.a.bytes=prior.source.size();gpt(prior);f.target=prior.source;f.b.bytes=f.target.size();f.b.layout="GPT";auto r=f.run();check(r.success,"MBR onto larger former GPT target must clone");check(std::equal(f.source.begin(),f.source.end(),f.target.begin()),"MBR source payload changed");check(std::all_of(f.target.end()-512,f.target.end(),[](unsigned char c){return c==0;}),"larger MBR target must invalidate former backup GPT at final LBA");}
 {bool checked=false;physical::openInventoryReadOnly(L"fixture-only",[&](LPCWSTR,DWORD access,DWORD share,LPSECURITY_ATTRIBUTES,DWORD disposition,DWORD,HANDLE){checked=true;check(access==0,"discovery must request metadata access only so nonadmin can identify disks");check(share==(FILE_SHARE_READ|FILE_SHARE_WRITE)&&disposition==OPEN_EXISTING,"inventory opens existing device without exclusive mutation");return INVALID_HANDLE_VALUE;});check(checked,"inventory access contract callback not exercised");}
 {Fixture f;f.a.physical=4096;check(f.run().success,"same logical sector size with 4096-to-512 physical sectors must clone");}
 {Fixture f;f.b.physical=4096;check(f.run().success,"same logical sector size with 512-to-4096 physical sectors must clone");}
 {Fixture f;f.b.physical=768;check(!f.run().success&&!f.writes,"non-power-of-two physical sector must be rejected");}
 {auto d=physical::discoverVisible(L"fixture-device",L"USB fixture",[]{SetLastError(ERROR_ACCESS_DENIED);throw std::runtime_error("alignment query denied");return physical::Disk{};});check(d.path==L"fixture-device"&&d.model==L"USB fixture"&&!d.issue.empty(),"metadata failure must retain visible device and diagnostic");check(physical::sourceUnavailable(d).find(L"alignment query denied")!=std::wstring::npos,"discovery diagnostic must explain actual failed query");}
 {physical::Disk d;d.state.running=false;d.state.offline=false;d.rawReadError=ERROR_ACCESS_DENIED;auto reason=physical::sourceUnavailable(d);check(reason.find(L"Online")!=std::wstring::npos&&reason.find(L"error 5")!=std::wstring::npos,"online nonadmin source must explain both eligibility failures");d.state.offline=true;d.rawReadable=true;check(physical::sourceUnavailable(d).empty(),"offline accessible source should be reviewable");}
 {Fixture f;f.source.resize(64*1024*1024,17);f.target.resize(f.source.size());f.a.bytes=f.b.bytes=f.source.size();auto r=f.run();check(r.success&&f.source==f.target,"64 MiB clone must succeed with readback");check(f.states<=40,"full identity/layout recheck must be periodic, not per chunk");}
 {Fixture f;f.source.resize(64*1024*1024,17);f.target.resize(f.source.size());f.a.bytes=f.b.bytes=f.source.size();f.hotplug=true;auto r=f.run();check(!r.success&&r.incomplete,"periodic recheck must still catch device replacement");}
 {State a{"src",0,1<<20,512,512,false,false,true,"MBR"},b{"dst",1,1<<20,512,512,true,false,false,"MBR"};eligible(a,b,true);bool refused=false;try{eligible(a,b);}catch(const std::exception&){refused=true;}check(refused,"an online running source needs live mode");b.offline=false;eligible(a,b,true);b.running=true;refused=false;try{eligible(a,b,true);}catch(const std::exception&){refused=true;}check(refused,"an online destination is accepted (its volumes are locked at Start); the running Windows disk never is");}
 {BYTE log[512]{};log[5]=12;check(drive_health::judgeNvme(log).level==0&&drive_health::judgeNvme(log).text==L"Health: Good (12% used)","a healthy NVMe drive shows its wear");
  log[5]=100;check(drive_health::judgeNvme(log).level==2,"an NVMe drive past its rated endurance is Replace");log[5]=5;log[0]=2;check(drive_health::judgeNvme(log).level==1,"a temperature warning alone is a warning");
  log[0]=4;check(drive_health::judgeNvme(log).level==2,"a critical NVMe warning means failing");log[0]=0;log[3]=5;log[4]=10;check(drive_health::judgeNvme(log).level==2,"spare blocks below threshold means failing");
  check(drive_health::judgeAta(1).level==0&&drive_health::judgeAta(0).level==2&&drive_health::judgeAta(-1).level==-1,"ATA SMART status: OK, failing, no answer");
  check(physical::capacityLabel(1000204886016ull)==L"1.0 TB"&&physical::capacityLabel(500107862016ull)==L"500.1 GB","decimal sizes as drive makers print them");
  check(physical::capacityLabel(999960000000ull)==L"1.0 TB"&&physical::capacityLabel(999940000000ull)==L"999.9 GB","a size that rounds to 1000.0 GB prints in TB");}
 {std::vector<physical::Part> parts(3);parts[0].start=1ull<<20;parts[1].start=2ull<<20;parts[2].start=(3ull<<20)+512;check(physical::alignmentNote(parts)==L" Alignment: partition 3 does not start on a 1 MB boundary; on an SSD that can slow it down.","a misaligned partition is named in the report");
  parts[2].start=4ull<<20;check(physical::alignmentNote(parts)==L" Alignment: all 3 partitions start on 1 MB boundaries.","aligned partitions are confirmed");}
 {std::vector<physical::Part> image(2),target(3);image[0].start=1ull<<20;image[0].length=10ull<<20;image[1].start=11ull<<20;image[1].length=5ull<<20;
  target[0]=image[0];target[1].start=11ull<<20;target[1].length=6ull<<20;target[2].start=20ull<<20;target[2].length=1ull<<20;
  auto ranges=physical::inPlaceRanges(image,target,{0});check(ranges.size()==1&&ranges[0].first==(1ull<<20)&&ranges[0].second==(10ull<<20),"a partition at the same place and size is restored in place");
  bool refused=false;try{physical::inPlaceRanges(image,target,{1});}catch(const std::exception&){refused=true;}check(refused,"a partition of another size on the destination is refused");
  refused=false;try{physical::inPlaceRanges(image,target,{});}catch(const std::exception&){refused=true;}check(refused,"nothing ticked is refused");}
 {std::vector<physical::Part> parts(2);parts[0].start=1ull<<20;parts[0].length=100ull<<20;parts[0].kind=L"EFI";parts[1].start=101ull<<20;parts[1].length=200ull<<20;parts[1].kind=L"Data";
  auto g=physical::growLast(parts,(1000ull<<20)+12345);check(g.index==1&&g.bytes==(1000ull-301ull)<<20,"the last data partition grows to the last whole MiB");
  check(physical::growLast(parts,(301ull<<20)+(8ull<<20)).index==SIZE_MAX,"less than 16 MiB to gain: not grown");
  parts[1].kind=L"Recovery";check(physical::growLast(parts,1000ull<<20).index==SIZE_MAX,"a recovery partition at the end is never grown");}
 {Fixture f;f.targetLayoutChanged=true; /* the reopened destination reports no layout once written */for(size_t i=0;i<f.source.size();++i)f.source[i]=static_cast<unsigned char>(i*7);std::fill(f.target.begin(),f.target.end(),static_cast<unsigned char>(0x5a));auto before=f.target;
  auto s=f.endpoint(false),d=f.endpoint(true);std::vector<std::pair<uint64_t,uint64_t>> ranges{{512*100,512*200},{512*1000,512*8}};
  auto r=restoreRanges<image::Sha256>(s,d,f.a,f.b,f.cancel,[](uint64_t,uint64_t,unsigned){},ranges);bool exact=r.success;
  for(size_t i=0;i<f.target.size()&&exact;++i){const bool inside=(i>=512*100&&i<512*300)||(i>=512*1000&&i<512*1008);exact=f.target[i]==(inside?f.source[i]:before[i]);}
  check(exact,"restore in place writes exactly the chosen ranges and nothing else, although the destination re-reads without its layout after a write");
  Fixture g;auto sourceEndpoint=g.endpoint(false),gd=g.endpoint(true);g.corrupt=true;auto bad=restoreRanges<image::Sha256>(sourceEndpoint,gd,g.a,g.b,g.cancel,[](uint64_t,uint64_t,unsigned){},ranges);check(!bad.success&&bad.message.find(L"INCOMPLETE")!=std::wstring::npos,"a read-back mismatch fails the in-place restore");
  Fixture o;auto os=o.endpoint(false),od=o.endpoint(true);std::vector<std::pair<uint64_t,uint64_t>> overlap{{0,1024},{512,1024}};auto ov=restoreRanges<image::Sha256>(os,od,o.a,o.b,o.cancel,[](uint64_t,uint64_t,unsigned){},overlap);check(!ov.success&&!o.writes,"overlapping ranges are refused before any write");}
 {// free-space chunks: skip() records one without reading or storing anything; it reads as zeros; a zero chunk that was given stays Zero; version 1 without a free map
  auto build=[](bool sparse){std::vector<uint8_t> file;wimg::Writer w([&](const void*p,size_t n){auto b=static_cast<const uint8_t*>(p);file.insert(file.end(),b,b+n);},3ull*wimg::ChunkBytes,512,L"test",L"",wimg::NoCompression,{},sparse);
   std::vector<uint8_t> data(wimg::ChunkBytes,0x41);w.add(data.data(),data.size());std::fill(data.begin(),data.end(),uint8_t(0));if(sparse)w.skip(data.size());else w.add(data.data(),data.size());w.add(data.data(),data.size());uint8_t sha[32]{};w.finish(sha,0);return file;};
  auto file=build(true);wimg::Reader r([&](uint64_t off,void*p,size_t n){if(off+n>file.size())return false;memcpy(p,file.data()+off,n);return true;},file.size());
  std::vector<uint8_t> back(wimg::ChunkBytes);check(r.header.version==3&&!r.unusedChunk(0)&&r.unusedChunk(1)&&!r.unusedChunk(2)&&r.index[1].stored==0&&r.index[1].crc==0&&r.index[2].method==wimg::Zero&&r.hashed(0)&&!r.hashed(1)&&r.hashed(2)&&r.read(wimg::ChunkBytes,back.data(),back.size())==back.size()&&std::all_of(back.begin(),back.end(),[](uint8_t b){return b==0;}),"a skipped free chunk is Unused with nothing stored, reads as zeros and is not hashed; a zero chunk that was given stays Zero");
  auto plain=build(false);wimg::Reader v1([&](uint64_t off,void*p,size_t n){if(off+n>plain.size())return false;memcpy(p,plain.data()+off,n);return true;},plain.size());check(v1.header.version==1&&!v1.unusedChunk(1)&&v1.hashed(1),"images without a free map stay version 1, readable by older builds");}
 {// restore skips free chunks: not written, not read back, still part of the image SHA-256
  auto setup=[](Fixture&f){const size_t size=3*4*1024*1024;f.source.assign(size,0x33);f.target.assign(size,0x5a);f.a.bytes=f.b.bytes=size;f.source[510]=0x55;f.source[511]=0xaa;std::fill(f.source.begin()+446,f.source.begin()+510,static_cast<unsigned char>(0));f.source[450]=7;f.source[454]=1;f.source[458]=16;
   std::fill(f.source.begin()+4*1024*1024,f.source.begin()+8*1024*1024,static_cast<unsigned char>(0));};
  Fixture f;setup(f);auto s=f.endpoint(false),d=f.endpoint(true);s.unused=[](uint64_t off,size_t n){return off==4ull*1024*1024&&n==4ull*1024*1024;};s.hashFree=true; // an image of format 1-2 counts its free chunks as zeros
  auto r=clone<image::Sha256>(s,d,f.a,f.b,f.cancel,[](uint64_t,uint64_t,unsigned){},false,{},true);
  Fixture g;setup(g);auto sourceEndpoint=g.endpoint(false),gd=g.endpoint(true);auto full=clone<image::Sha256>(sourceEndpoint,gd,g.a,g.b,g.cancel,[](uint64_t,uint64_t,unsigned){});
  const auto usedOnly=[&]{image::Sha256 h;unsigned char at[8];for(uint64_t i:{0ull,2ull}){put64(at,i);h.add(at,8);h.add(g.source.data()+i*4*1024*1024,4*1024*1024);}return image::hex(h.finish());}(); // version 3: chunks 0 and 2, each after its chunk number
  bool kept=true;for(size_t i=4*1024*1024;i<8*1024*1024&&kept;++i)kept=f.target[i]==0x5a;
  check(r.success&&full.success&&r.sha256==full.sha256&&kept&&std::equal(f.source.begin(),f.source.begin()+4*1024*1024,f.target.begin())&&std::equal(f.source.begin()+8*1024*1024,f.source.end(),f.target.begin()+8*1024*1024)&&r.message.find(L"not written")!=std::wstring::npos,
   "a free chunk is skipped on restore while every other byte is written, read back and hashed as the whole image");
  Fixture l;setup(l);l.live=true;auto ls=l.endpoint(false),ld=l.endpoint(true);ls.unused=s.unused;auto live=clone<image::Sha256>(ls,ld,l.a,l.b,l.cancel,[](uint64_t,uint64_t,unsigned){},true,{},true);
  bool liveKept=true;for(size_t i=4*1024*1024;i<8*1024*1024&&liveKept;++i)liveKept=l.target[i]==0x5a;check(live.success&&liveKept&&live.sha256==usedOnly,"a live clone skips free chunks in the copy and in its source-and-destination check, and neither reads nor hashes them");
  Fixture z;setup(z);auto zs=z.endpoint(false),zd=z.endpoint(true);zs.unused=s.unused;auto noSkip=clone<image::Sha256>(zs,zd,z.a,z.b,z.cancel,[](uint64_t,uint64_t,unsigned){},false,{},false);check(noSkip.success&&z.target==z.source,"without skipFree (write zeros) every byte is written");
  {Fixture n;setup(n);auto ns=n.endpoint(false),nd=n.endpoint(true);ns.unused=s.unused;int freeReads=0;{auto inner=ns.read;ns.read=[&freeReads,inner](uint64_t off,void*p,size_t len){if(off>=4ull*1024*1024&&off<8ull*1024*1024)++freeReads;return inner(off,p,len);};}
   auto used=clone<image::Sha256>(ns,nd,n.a,n.b,n.cancel,[](uint64_t,uint64_t,unsigned){},false,{},true);bool kept3=true;for(size_t i=4*1024*1024;i<8*1024*1024&&kept3;++i)kept3=n.target[i]==0x5a;
   check(used.success&&!freeReads&&used.sha256==usedOnly&&used.sha256!=full.sha256&&kept3,"a version-3 free chunk is neither read nor hashed: the SHA-256 covers the other chunks and their positions; the target keeps its bytes");
   Fixture m;setup(m);auto ms=m.endpoint(false),md=m.endpoint(true);ms.unused=s.unused;int zeroReads=0;{auto inner=ms.read;ms.read=[&zeroReads,inner](uint64_t off,void*p,size_t len){if(off>=4ull*1024*1024&&off<8ull*1024*1024)++zeroReads;return inner(off,p,len);};}
   auto zeroed=clone<image::Sha256>(ms,md,m.a,m.b,m.cancel,[](uint64_t,uint64_t,unsigned){},false,{},false);
   check(zeroed.success&&!zeroReads&&zeroed.sha256==usedOnly&&std::all_of(m.target.begin()+4*1024*1024,m.target.begin()+8*1024*1024,[](unsigned char c){return c==0;}),"with Write zeros a version-3 free chunk is written as zeros without being read");}}
 {std::vector<diskclone::Frozen> frozen(1);frozen[0].start=1ull<<20;frozen[0].length=64ull<<20;frozen[0].cluster=4096;frozen[0].used.assign(64*256/8,0);frozen[0].used[0]=1;
  check(!diskclone::allFree(frozen,1ull<<20,4096)&&diskclone::allFree(frozen,(1ull<<20)+4096,4ull<<20)&&!diskclone::allFree(frozen,0,4ull<<20)&&!diskclone::allFree(frozen,(64ull<<20),4ull<<20),"free-space test: a used cluster, outside the volume, or past its end is never free");}
 {// Protect the boot decision and neighboring clusters when omitting verified NTFS files.
  const uint64_t c=4096,perChunk=wimg::ChunkBytes/c,clusters=3*perChunk;
  Frozen volume;volume.cluster=c;volume.length=clusters*c;volume.used.assign(size_t(clusters/8),0xff);
  auto unchanged=volume.used;
  check(!excludeFileRuns(volume,clusters,{{8,4},{10,4}},true)&&volume.used==unchanged&&volume.zeroCluster==UINT64_MAX,"overlapping extents are refused before anything is masked");
  check(!excludeFileRuns(volume,clusters,{{8,4},{clusters,1}},true)&&volume.used==unchanged&&volume.zeroCluster==UINT64_MAX,"an extent beyond the NTFS bitmap is refused atomically");
  volume.used[2]&=0xfe;unchanged=volume.used;
  check(!excludeFileRuns(volume,clusters,{{8,4},{16,1}},true)&&volume.used==unchanged&&volume.zeroCluster==UINT64_MAX,"already-free clusters invalidate the whole file map");
  volume.used[2]|=1;
  check(excludeFileRuns(volume,clusters,{{perChunk,perChunk},{4,1}},true)==perChunk*c&&volume.zeroCluster==perChunk,"the first VCN's cluster is retained for the hibernation header, even if a later run has a lower LCN");
  check(excludeFileRuns(volume,clusters,{{2*perChunk,perChunk}},false)==wimg::ChunkBytes,"a confirmed paging-file chunk is excluded");
  check(!excludeFileRuns(volume,clusters,{{perChunk,1}},false)&&volume.zeroCluster==perChunk,"the retained hibernation header cannot be dropped by another file's map");
  Fixture staged;staged.source.assign(size_t(volume.length),0x53);staged.target.assign(staged.source.size(),0x5a);
  staged.a.bytes=staged.b.bytes=staged.source.size();staged.a.offline=false;
  auto* mbr=staged.source.data();mbr[510]=0x55;mbr[511]=0xaa;
  std::fill(mbr+446,mbr+510,0);mbr[450]=7;put32(mbr+454,8);put32(mbr+458,16);
  volume.read=memRead(staged.source);
  const std::vector<Frozen> volumes{volume};
  check(!allFree(volumes,wimg::ChunkBytes,wimg::ChunkBytes)&&allFree(volumes,2*wimg::ChunkBytes,wimg::ChunkBytes),"the hibernation chunk stays selected for restore while a paging-only chunk can be skipped");
  auto source=staged.endpoint(false),target=staged.endpoint(true);
  source.read=snapshotReads(source.read,volumes);
  source.unused=[&](uint64_t off,size_t bytes){return allFree(volumes,off,bytes);};
  const auto restored=clone<image::Sha256>(source,target,staged.a,staged.b,staged.cancel,[](uint64_t,uint64_t,unsigned){},true,{},true);
  check(restored.success&&staged.target[wimg::ChunkBytes-1]==0x53&&staged.target[wimg::ChunkBytes]==0&&staged.target[2*wimg::ChunkBytes-1]==0&&staged.target[2*wimg::ChunkBytes]==0x5a,"clone writes a zero hibernation header and preserves the skipped paging-only destination chunk");
  std::vector<unsigned char> encoded,buffer(wimg::ChunkBytes);
  wimg::Writer writer([&](const void* data,size_t n){const auto* bytes=static_cast<const unsigned char*>(data);encoded.insert(encoded.end(),bytes,bytes+n);},
    volume.length,512,L"NTFS omission fixture",L"",wimg::Medium,{},true);
  image::Sha256 hash;
  for(uint64_t off=0;off<volume.length;off+=buffer.size()){
   if(source.unused(off,buffer.size())){writer.skip(buffer.size());continue;}
   check(source.read(off,buffer.data(),buffer.size())==buffer.size(),"read synthetic snapshot chunk");
   image::addChunk(hash,true,off/buffer.size(),buffer.data(),DWORD(buffer.size()));
   writer.add(buffer.data(),buffer.size());
  }
  const auto digest=hash.finish();writer.finish(digest.data(),0);
  wimg::Reader reader([&](uint64_t off,void* data,size_t n){
   if(off>encoded.size()||n>encoded.size()-off)return false;
   memcpy(data,encoded.data()+size_t(off),n);return true;
  },encoded.size());
  check(reader.index[1].method==wimg::Zero&&reader.unusedChunk(2),"the image encodes the hibernation header as a restorable zero chunk, and the paging-only chunk as unused");
  std::fill(staged.target.begin(),staged.target.end(),0x5a);staged.a.offline=true;
  source.read=[&](uint64_t off,void* data,size_t n){return reader.read(off,data,n);};
  source.unused=[&](uint64_t off,size_t){return reader.unusedChunk(off/wimg::ChunkBytes);};
  const auto fromImage=clone<image::Sha256>(source,target,staged.a,staged.b,staged.cancel,[](uint64_t,uint64_t,unsigned){},false,{},true);
  check(fromImage.success&&fromImage.sha256==image::hex(digest)&&staged.target[wimg::ChunkBytes]==0&&staged.target[2*wimg::ChunkBytes]==0x5a,"restore writes the cold-boot header and retains the recorded image hash");
 }
 {// A normal NTFS scratch file exercises the actual handle and retrieval-pointer API without VSS.
  wchar_t temp[MAX_PATH]{},mount[MAX_PATH]{},path[MAX_PATH]{},fsName[MAX_PATH]{};
  DWORD sectors=0,sector=0,free=0,total=0;
  check(GetTempPathW(MAX_PATH,temp)&&GetVolumePathNameW(temp,mount,MAX_PATH)&&GetVolumeInformationW(mount,nullptr,0,nullptr,nullptr,nullptr,fsName,MAX_PATH),"scratch file-system identification");
  if(!_wcsicmp(fsName,L"NTFS")){
   check(GetDiskFreeSpaceW(mount,&sectors,&sector,&free,&total)&&GetTempFileNameW(temp,L"wme",0,path),"create the extent fixture");
   struct Cleanup {const wchar_t* path;~Cleanup(){DeleteFileW(path);}} cleanup{path};
   const uint64_t cluster=uint64_t(sectors)*sector;
   std::vector<BYTE> data(size_t(cluster)*16,0x37);
   {image::Handle file(CreateFileW(path,GENERIC_WRITE,0,nullptr,TRUNCATE_EXISTING,0,nullptr));DWORD wrote=0;
    check(file.valid()&&WriteFile(file.h,data.data(),DWORD(data.size()),&wrote,nullptr)&&wrote==data.size(),"write VSS extent fixture");}
   check(live::fileRuns(path,cluster).runs.empty(),"ordinary files are never eligible");
   check(SetFileAttributesW(path,FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_HIDDEN),"mark the extent fixture hidden and system");
   {
    image::Handle file(CreateFileW(path,FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr));
    check(file.valid(),"open the extent fixture");
    STARTING_VCN_INPUT_BUFFER from{};BYTE data[4096]{};DWORD got=0;
    if(!DeviceIoControl(file.h,FSCTL_GET_RETRIEVAL_POINTERS,&from,sizeof(from),data,sizeof(data),&got,nullptr)){
     const auto error=GetLastError();
     extentSkip=error==ERROR_ACCESS_DENIED||error==ERROR_INVALID_FUNCTION||error==ERROR_NOT_SUPPORTED;
    }
   }
   if(!extentSkip){
   const auto full=live::fileRuns(path,cluster);uint64_t mapped=0;for(const auto& r:full.runs)mapped+=r.count;
   check(!full.missing&&mapped==16,"a hidden system file's complete allocation has verified VCNs");
   const auto alias=std::wstring(path)+L".link";
   check(CreateHardLinkW(alias.c_str(),path,nullptr)!=FALSE,"create a second name for the scratch file");Cleanup removeAlias{alias.c_str()};
   check(live::fileRuns(path,cluster).runs.empty(),"files with another hard link are never eligible");
   check(live::fileRuns(std::wstring(path)+L".missing",cluster).missing,"a missing file can be distinguished from an unverified file");
   }
  }else extentSkip=true;
 }
 {using target_lock::Volume;std::vector<Volume> list{{L"\\\\?\\Volume{1}\\",L"D:"},{L"\\\\?\\Volume{2}\\",L"E:"}};std::vector<std::wstring> log;std::vector<HANDLE> held;int next=1;
  auto lockAll=[&](const Volume&v){log.push_back(L"lock "+v.letter);return HANDLE(INT_PTR(next++));};auto dismount=[&](HANDLE h){log.push_back(L"dismount "+std::to_wstring(INT_PTR(h)));return true;};auto release=[&](HANDLE h){log.push_back(L"release "+std::to_wstring(INT_PTR(h)));};
  check(target_lock::take(list,lockAll,dismount,release,held).empty()&&log==std::vector<std::wstring>{L"lock D:",L"lock E:",L"dismount 1",L"dismount 2"},"every destination volume is locked before any is dismounted");
  log.clear();held.clear();next=1;auto failSecond=[&](const Volume&v){log.push_back(L"lock "+v.letter);return v.letter==L"E:"?HANDLE(nullptr):HANDLE(INT_PTR(next++));};const auto why=target_lock::take(list,failSecond,dismount,release,held);
  check(why.find(L"E: on the destination disk could not be locked")==0&&held.empty()&&log==std::vector<std::wstring>{L"lock D:",L"lock E:",L"release 1"},"a volume that cannot be locked releases the others; nothing is dismounted or written");}
 {std::vector<unsigned char> raw(32768,'R'),snap(8192,'S');Frozen f;f.start=4096;f.length=snap.size();f.cluster=1024;f.used={0xfb};f.read=[&](uint64_t off,void*p,size_t n){memcpy(p,snap.data()+off,n);return n;};
  auto read=snapshotReads([&](uint64_t off,void*p,size_t n){memcpy(p,raw.data()+off,n);return n;},{f});std::vector<unsigned char> got(raw.size());check(read(0,got.data(),got.size())==got.size(),"snapshot reader must fill the whole request");
  check(got[4095]=='R'&&got[4096]=='S'&&got[6143]=='S'&&got[6144]==0&&got[7167]==0&&got[7168]=='S'&&got[12287]=='S'&&got[12288]=='R',"snapshot ranges, free-cluster zeros and raw gaps must be stitched in order");}
 {Fixture f;f.a.offline=false;f.a.running=true;auto snap=std::vector<unsigned char>(f.source.begin()+4096,f.source.begin()+4096+65536);unsigned char churn=0;Frozen z;z.start=4096;z.length=snap.size();z.cluster=4096;z.used=std::vector<unsigned char>(2,0xff);z.used[0]=0xfd;
  // Cluster 1 (bytes 8192-12287) is free: VSS returns changing data there, which must not reach the clone.
  z.read=[&](uint64_t off,void*p,size_t n){memcpy(p,snap.data()+off,n);if(off<=4096&&off+n>=8192)memset(static_cast<unsigned char*>(p)+4096-off,++churn,4096);return n;};
  auto s=f.endpoint(false),d=f.endpoint(true);s.read=snapshotReads(s.read,{z});auto w=d.write;d.write=[&f,w](uint64_t off,const void*p,size_t n){auto r=w(off,p,n);f.source[4096+100]^=0x5a;return r;};
  auto r=clone<image::Sha256>(s,d,f.a,f.b,f.cancel,[](uint64_t,uint64_t,unsigned){},true);
  check(r.success,"live clone must succeed while the raw volume and VSS free clusters keep changing");check(churn>=2&&std::all_of(f.target.begin()+8192,f.target.begin()+12288,[](unsigned char c){return c==0;})&&f.target[4096+100]==snap[100],"free clusters are zero and used clusters come from the frozen snapshot");}
 {Fixture f;f.a.offline=false;f.a.running=true;f.mutate=true;Frozen z;z.start=8192;z.length=4096;z.read=[&](uint64_t off,void*p,size_t n){memcpy(p,f.source.data()+8192+off,n);return n;};auto s=f.endpoint(false),d=f.endpoint(true);s.read=snapshotReads(s.read,{z});auto r=clone<image::Sha256>(s,d,f.a,f.b,f.cancel,[](uint64_t,uint64_t,unsigned){},true);check(!r.success&&r.incomplete,"a raw (unsnapshotted) region that changes during a live clone must fail the SHA-256 check");}
 {wchar_t dir[MAX_PATH]{};GetTempPathW(MAX_PATH,dir);auto path=std::wstring(dir)+L"waymark-restore-fixture-"+std::to_wstring(GetCurrentProcessId())+L".img";Fixture f;
  {image::Handle out(CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr));check(out.valid(),"create restore fixture image");DWORD wrote=0;check(WriteFile(out.h,f.source.data(),DWORD(f.source.size()),&wrote,nullptr)&&wrote==f.source.size(),"write restore fixture image");}
  {auto h=std::make_shared<image::Handle>(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));check(h->valid(),"open restore fixture image");auto s=physical::imageEndpoint(h,path,512);auto a=s.state();check(a.layout=="MBR"&&a.bytes==f.source.size()&&a.offline&&!a.running,"image endpoint state");auto d=f.endpoint(true);auto r=clone<image::Sha256>(s,d,a,f.b,f.cancel,[](uint64_t,uint64_t,unsigned){});check(r.success&&f.target==f.source,"restore from an image file must write and read back every byte");}
  check(image::writeSidecar(path,std::wstring(64,L'a'))&&image::readSidecar(path)==std::wstring(64,L'a')&&!image::writeSidecar(path,std::wstring(64,L'b')),"the .sha256 file round-trips and is never overwritten");
  DeleteFileW(image::sidecarPath(path).c_str());DeleteFileW(path.c_str());}
 {wchar_t dir[MAX_PATH]{};GetTempPathW(MAX_PATH,dir);auto base=std::wstring(dir)+L"waymark-badsector-"+std::to_wstring(GetCurrentProcessId());auto src=base+L"-src.img",dst=base+L"-dst.img";std::vector<unsigned char> data(3*1024*1024);for(size_t i=0;i<data.size();++i)data[i]=static_cast<unsigned char>(i*7+1);
  {image::Handle out(CreateFileW(src.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr));DWORD wrote=0;check(out.valid()&&WriteFile(out.h,data.data(),DWORD(data.size()),&wrote,nullptr)&&wrote==data.size(),"write bad-sector fixture");}
  const ULONGLONG badAt=1536*1024;image::Hooks hooks;auto plain=hooks.read;auto at=hooks.readAt;
  hooks.read=[&,plain](HANDLE h,void*b,DWORD n,DWORD*got){LARGE_INTEGER zero{},pos{};SetFilePointerEx(h,zero,&pos,FILE_CURRENT);if(ULONGLONG(pos.QuadPart)<=badAt&&badAt<ULONGLONG(pos.QuadPart)+n){*got=0;SetLastError(ERROR_CRC);return FALSE;}return plain(h,b,n,got);};
  hooks.readAt=[&,at](HANDLE h,ULONGLONG off,void*b,DWORD n){return off==badAt?false:at(h,off,b,n);};
  std::atomic<bool> stop{false};image::Progress progress;auto strict=image::copy(src,dst+L"-strict",stop,progress,hooks);check(!strict.success&&strict.message.find(L"Skip unreadable sectors")!=std::wstring::npos,"without the option a bad sector still fails the image");
  hooks.skipBad=true;auto r=image::copy(src,dst,stop,progress,hooks);check(r.success&&r.bad.size()==1&&r.bad[0].first==badAt&&r.bad[0].second==badAt+512&&r.message.find(L"NOT an exact copy")!=std::wstring::npos,"one unreadable sector is zeroed, reported and the image still verifies");
  std::vector<unsigned char> back(data.size());{image::Handle in(CreateFileW(dst.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));DWORD got=0;check(in.valid()&&ReadFile(in.h,back.data(),DWORD(back.size()),&got,nullptr)&&got==back.size(),"read rescued image");}
  check(std::all_of(back.begin()+badAt,back.begin()+badAt+512,[](unsigned char c){return c==0;})&&std::equal(back.begin(),back.begin()+badAt,data.begin())&&std::equal(back.begin()+badAt+512,back.end(),data.begin()+badAt+512),"only the unreadable sector differs");
  for(auto&f:{src,dst,image::sidecarPath(dst)})DeleteFileW(f.c_str());}
 {// .wimg: zero chunk skipped, text chunk compressed, noise chunk stored, short last chunk
  wchar_t dir[MAX_PATH]{};GetTempPathW(MAX_PATH,dir);auto base=std::wstring(dir)+L"waymark-wimg-"+std::to_wstring(GetCurrentProcessId());auto src=base+L"-disk.img",dst=base+L".wimg";
  std::vector<unsigned char> disk(3*wimg::ChunkBytes+3*512,0);for(size_t i=wimg::ChunkBytes;i<2*wimg::ChunkBytes;++i)disk[i]="Waymark disk image test "[i%24];uint32_t x=12345;for(size_t i=2*wimg::ChunkBytes;i<disk.size();++i){x=x*1103515245u+12345u;disk[i]=static_cast<unsigned char>(x>>16);}
  auto write=[](const std::wstring&p,const std::vector<unsigned char>&v){image::Handle out(CreateFileW(p.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr));DWORD wrote=0;check(out.valid()&&WriteFile(out.h,v.data(),DWORD(v.size()),&wrote,nullptr)&&wrote==v.size(),"write wimg fixture");};
  auto readAll=[](const std::wstring&p){image::Handle in(CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));std::vector<unsigned char> v(size_t(wimg::fileSize(in.h)));DWORD got=0;check(in.valid()&&(v.empty()||ReadFile(in.h,v.data(),DWORD(v.size()),&got,nullptr)),"read wimg fixture");return v;};
  write(src,disk);std::atomic<bool> stop{false};image::Progress progress;image::Hooks hooks;hooks.description=L"Fixture SD card";auto made=image::copy(src,dst,stop,progress,hooks);
  check(made.success&&made.message.find(L"chunk checksum")!=std::wstring::npos,"capture to .wimg must succeed and verify by decoding");auto file=readAll(dst);check(file.size()<disk.size()*2/3&&GetFileAttributesW(image::sidecarPath(dst).c_str())==INVALID_FILE_ATTRIBUTES,"zero chunk skipped and text compressed; no .sha256 beside a .wimg");
  auto checked=image::verifyImage(dst,L"",stop,progress);check(checked.success&&checked.sha256==made.sha256&&checked.message.find(L"Fixture SD card")!=std::wstring::npos,"Verify decodes a .wimg and shows where it came from");
  check(!image::verifyImage(dst,std::wstring(64,L'0'),stop,progress).success,"a wrong reference SHA-256 fails Verify");
  {// resumable capture: an interruption keeps the finished part; a resume reads it again, compares it and finishes the image
   wimg::testThreads()=4; // the failing write index below assumes batches of 4 chunks; reset at the end of this block
   auto rsrc=base+L"-resume.img",rdst=base+L"-resume.wimg",whole=base+L"-whole.wimg";std::vector<unsigned char> big(10*wimg::ChunkBytes+512);uint32_t y=777;for(size_t i=0;i<big.size();++i){y=y*1103515245u+12345u;big[i]=i%3?static_cast<unsigned char>(y>>16):"resume test "[i%12];}
   write(rsrc,big);auto plain=image::copy(rsrc,whole,stop,progress);
   static int writes;image::Hooks h;h.resumable=true;h.sourceId=L"fixture disk";h.journalEvery=2;h.retryDelay=1;
   auto failing=[](HANDLE f,const void*b,DWORD n,DWORD*got){if(++writes==8){SetLastError(ERROR_ACCESS_DENIED);return FALSE;}return WriteFile(f,b,n,got,nullptr);};
   writes=0;h.write=failing;auto first=image::copy(rsrc,rdst,stop,progress,h);
   const bool kept=!first.success&&GetFileAttributesW(image::resumePartial(rdst).c_str())!=INVALID_FILE_ATTRIBUTES&&GetFileAttributesW(image::journalPath(rdst).c_str())!=INVALID_FILE_ATTRIBUTES;
   image::Journal j;check(kept&&image::readJournal(image::journalPath(rdst),j)&&!j.chunks.empty()&&j.chunks.size()<10,"an interrupted capture keeps its finished chunks and their journal");
   image::Hooks again=h;again.write=[](HANDLE f,const void*b,DWORD n,DWORD*got){return WriteFile(f,b,n,got,nullptr);};again.resume=true;auto second=image::copy(rsrc,rdst,stop,progress,again);
   check(plain.success&&second.success&&second.sha256==plain.sha256&&second.message.find(L"resumed")!=std::wstring::npos&&image::verifyImage(rdst,L"",stop,progress).success
    &&GetFileAttributesW(image::resumePartial(rdst).c_str())==INVALID_FILE_ATTRIBUTES&&GetFileAttributesW(image::journalPath(rdst).c_str())==INVALID_FILE_ATTRIBUTES,"a resumed capture finishes the same image as an uninterrupted one and removes its journal");
   DeleteFileW(rdst.c_str());writes=0;h.write=failing;image::copy(rsrc,rdst,stop,progress,h);big[100]^=1;write(rsrc,big);
   auto changed=image::copy(rsrc,rdst,stop,progress,again);
   check(!changed.success&&changed.error==image::ResumeChanged&&GetFileAttributesW(image::resumePartial(rdst).c_str())==INVALID_FILE_ATTRIBUTES&&GetFileAttributesW(image::journalPath(rdst).c_str())==INVALID_FILE_ATTRIBUTES,"a source that changed is never resumed; the partial and journal are removed");
   const auto partial=image::resumePartial(rdst),journalFile=image::journalPath(rdst);auto gone=[](const std::wstring&p){return GetFileAttributesW(p.c_str())==INVALID_FILE_ATTRIBUTES;};
   auto other=again;other.sourceId=L"another disk";writes=0;h.write=failing;image::copy(rsrc,rdst,stop,progress,h);const auto partialBytes=readAll(partial),journalBytes=readAll(journalFile);auto mismatch=image::copy(rsrc,rdst,stop,progress,other);
   check(!mismatch.success&&gone(rdst)&&readAll(partial)==partialBytes&&readAll(journalFile)==journalBytes,"a journal of another source is never resumed or removed: the capture is refused and both files are kept unchanged");
   DeleteFileW(partial.c_str());DeleteFileW(journalFile.c_str());writes=0;h.write=failing;image::copy(rsrc,rdst,stop,progress,h);std::atomic<bool> stopNow{true};auto early=image::copy(rsrc,rdst,stopNow,progress,again);
   check(early.cancelled&&!gone(partial)&&!gone(journalFile),"a cancel before the resume opens anything keeps the interrupted capture");
   std::atomic<bool> stopLater{false};auto midway=again;midway.read=[&stopLater,plain=again.read](HANDLE f,void*b,DWORD n,DWORD*got){stopLater=true;return plain(f,b,n,got);};auto cancelled=image::copy(rsrc,rdst,stopLater,progress,midway);
   check(cancelled.cancelled&&gone(partial)&&gone(journalFile)&&gone(rdst),"a cancel during an owned resume removes its partial and journal");
   {// a capture with free chunks resumes too: they are checked against the free map instead of being read
    image::Hooks sp=again;sp.unused=[](uint64_t off,uint64_t){const auto c=off/wimg::ChunkBytes;return c==1||c==2||c==5;};sp.resume=false;auto sdst=base+L"-resume-sparse.wimg",swhole=base+L"-resume-sparse-whole.wimg";
    auto sw=image::copy(rsrc,swhole,stop,progress,sp);auto broken=sp;broken.write=failing;writes=0;auto part=image::copy(rsrc,sdst,stop,progress,broken);image::Journal sj;
    check(sw.success&&!part.success&&image::readJournal(image::journalPath(sdst),sj)&&sj.free&&sj.format==2&&sj.chunks.size()>=2&&sj.chunks.size()<11,"an interrupted capture with free chunks keeps a journal that lists them");
    auto resume=sp;resume.resume=true;auto done=image::copy(rsrc,sdst,stop,progress,resume);
    check(done.success&&done.sha256==sw.sha256&&done.message.find(L"resumed")!=std::wstring::npos&&image::verifyImage(sdst,L"",stop,progress).success,"a resumed capture with free chunks finishes the same image as an uninterrupted one");
    DeleteFileW(sdst.c_str());writes=0;image::copy(rsrc,sdst,stop,progress,broken);
    Frozen ntfs;ntfs.cluster=4096;ntfs.length=wimg::ChunkBytes;ntfs.used.assign(128,0xff);ntfs.read=memRead(big);
    excludeFileRuns(ntfs,ntfs.length/ntfs.cluster,{{1,1}},true);
    auto optimized=resume;auto position=std::make_shared<uint64_t>(0);
    auto frozenRead=snapshotReads(memRead(big),{ntfs});
    optimized.seek=[position](HANDLE,ULONGLONG offset){*position=offset;};
    optimized.read=[position,frozenRead](HANDLE,void* buffer,DWORD bytes,DWORD* got){*got=DWORD(frozenRead(*position,buffer,bytes));*position+=*got;return *got==bytes?TRUE:FALSE;};
    auto policyChanged=image::copy(rsrc,sdst,stop,progress,optimized);
    check(!policyChanged.success&&policyChanged.error==image::ResumeChanged&&gone(image::resumePartial(sdst))&&gone(image::journalPath(sdst)),"an older optimized capture is restarted when its saved hibernation header no longer matches");
    optimized.resume=false;auto restarted=image::copy(rsrc,sdst,stop,progress,optimized);
    check(restarted.success&&restarted.sha256!=sw.sha256&&image::verifyImage(sdst,restarted.sha256,stop,progress).success,"a fresh capture with a zeroed hibernation header verifies with its own SHA-256");
    DeleteFileW(sdst.c_str());writes=0;image::copy(rsrc,sdst,stop,progress,broken);auto journalText=readAll(image::journalPath(sdst));journalText[journalText.size()>16?15:0]='1';write(image::journalPath(sdst),journalText);
    image::Journal old;auto refused=image::copy(rsrc,sdst,stop,progress,resume);
    check(image::readJournal(image::journalPath(sdst),old)&&old.format==1&&!refused.success&&refused.message.find(L"resumed")==std::wstring::npos,"a journal written by the earlier image format is read but never resumed");
    for(auto f:{sdst,swhole,image::resumePartial(sdst),image::journalPath(sdst)})DeleteFileW(f.c_str());}
   for(auto f:{rsrc,rdst,whole,partial,journalFile})DeleteFileW(f.c_str());wimg::testThreads()=0;}
  {auto vhd=base+L".vhd";DeleteFileW(vhd.c_str());auto ex=image::exportVhd(dst,stop,progress);auto v=readAll(vhd);
   bool same=ex.success&&v.size()==disk.size()+512&&std::equal(disk.begin(),disk.end(),v.begin())&&!memcmp(v.data()+disk.size(),"conectix",8);
   uint32_t sum=0;for(size_t i=disk.size();i<v.size();++i)if(i<disk.size()+64||i>=disk.size()+68)sum+=v[i];const uint32_t stored=(uint32_t(v[disk.size()+64])<<24)|(uint32_t(v[disk.size()+65])<<16)|(uint32_t(v[disk.size()+66])<<8)|v[disk.size()+67];
   check(same&&stored==~sum&&ex.sha256==made.sha256,"export as VHD: the disk bytes, then a valid fixed-VHD footer; read back against the image SHA-256");
   check(!image::exportVhd(dst,stop,progress).success&&GetFileAttributesW((vhd+L".partial").c_str())==INVALID_FILE_ATTRIBUTES,"an existing VHD is never replaced, and no partial file is left");
   const BYTE id[16]{};auto f=image::vhdFooter(127ull<<20,0,id);check(f[56]==0x03&&f[57]==0xFB&&f[58]==15&&f[59]==17,"VHD geometry follows the specification (127 MiB: 1019 cylinders, 15 heads, 17 sectors)");
   DeleteFileW(vhd.c_str());}
  {// a capture with a free map (version 3): the free chunk is not read, and the SHA-256 covers the other chunks after their numbers
   auto sparse=base+L"-sparse.wimg",vhd=base+L"-sparse.vhd";DeleteFileW(vhd.c_str());image::Hooks sh;int reads=0;sh.unused=[](uint64_t off,uint64_t){return off==0;};auto plainRead=sh.read;sh.read=[&reads,plainRead](HANDLE f,void*b,DWORD n,DWORD*got){++reads;return plainRead(f,b,n,got);};
   auto sm=image::copy(src,sparse,stop,progress,sh);image::Sha256 want;for(uint64_t i=1;i<4;++i)image::addChunk(want,true,i,disk.data()+i*wimg::ChunkBytes,DWORD(std::min<size_t>(wimg::ChunkBytes,disk.size()-i*wimg::ChunkBytes)));
   auto h=std::make_shared<image::Handle>(CreateFileW(sparse.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));auto r=wimg::open(h->h);
   check(sm.success&&reads==3&&r&&r->header.version==3&&r->unusedChunk(0)&&!r->hashed(0)&&r->index[0].stored==0&&sm.sha256==image::hex(want.finish())&&sm.sha256!=made.sha256&&sm.message.find(L"chunk checksum")!=std::wstring::npos,"a capture with a free map skips the free chunk and hashes the others with their chunk numbers");
   auto vr=image::verifyImage(sparse,L"",stop,progress);auto ex=image::exportVhd(sparse,stop,progress);auto v=readAll(vhd);
   check(vr.success&&vr.sha256==sm.sha256&&vr.message.find(L"Data SHA-256")!=std::wstring::npos&&ex.success&&v.size()==disk.size()+512&&std::equal(disk.begin(),disk.end(),v.begin()),"Verify and VHD export of a version-3 image skip the free chunk and still match");
   h.reset();DeleteFileW(vhd.c_str());DeleteFileW(sparse.c_str());}
  {auto h=std::make_shared<image::Handle>(CreateFileW(dst.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));auto e=physical::imageEndpoint(h,dst,4096);auto s=e.state();check(s.bytes==disk.size()&&s.logical==512,"a .wimg restores with its own size and sector size");std::vector<unsigned char> back(disk.size());check(e.read(0,back.data(),back.size())==back.size()&&back==disk,"a .wimg decodes to the exact disk bytes");}
  auto broken=file;broken[wimg::HeaderBytes+100]^=0x40;write(dst,broken);auto bad=image::verifyImage(dst,L"",stop,progress);check(!bad.success&&bad.message.find(L"damaged")!=std::wstring::npos,"one flipped byte is reported as a damaged chunk");
  broken=file;broken.resize(broken.size()-10);write(dst,broken);check(!image::verifyImage(dst,L"",stop,progress).success,"a truncated .wimg is rejected");
  Fixture f;write(src,f.source);DeleteFileW(dst.c_str());check(image::copy(src,dst,stop,progress).success,"capture the MBR fixture to .wimg");
  {auto h=std::make_shared<image::Handle>(CreateFileW(dst.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));auto s=physical::imageEndpoint(h,dst,512);auto a=s.state();auto d=f.endpoint(true);check(clone<image::Sha256>(s,d,a,f.b,f.cancel,[](uint64_t,uint64_t,unsigned){}).success&&f.target==f.source,"restore from .wimg writes and reads back every byte");}
  for(auto&p:{src,dst})DeleteFileW(p.c_str());}
 {Fixture f;f.target.assign(f.source.size()+1024*1024,0x77);f.b.bytes=f.target.size();auto s=f.endpoint(false),d=f.endpoint(true);physical::Reviewed plan;plan.to.state.bytes=f.b.bytes;plan.erase=2;auto r=clone<image::Sha256>(s,d,f.a,f.b,f.cancel,[](uint64_t,uint64_t,unsigned){},false,physical::eraseRanges(plan));
  check(r.success&&r.erased==1024*1024&&std::equal(f.source.begin(),f.source.end(),f.target.begin())&&std::all_of(f.target.begin()+f.source.size(),f.target.end(),[](unsigned char c){return c==0;}),"erase zeroes and verifies everything beyond the copied data");}
 {Fixture f;f.target.assign(f.source.size()+1024*1024,0x77);f.b.bytes=f.target.size();auto r=f.run();check(r.success&&r.erased==0&&f.target[f.source.size()+4096]==0x77,"without erase the old data beyond the copy is kept");}
 {Fixture f;const uint64_t mib=1ull<<20;f.target.assign(f.source.size()+6*mib,0x77);f.b.bytes=f.target.size();physical::Reviewed plan;plan.to.state.bytes=f.b.bytes;plan.to.parts={{512,mib,L"Data"},{f.source.size()+mib,3*mib,L"NTFS"}};plan.erase=1;
  auto s=f.endpoint(false),d=f.endpoint(true);auto r=clone<image::Sha256>(s,d,f.a,f.b,f.cancel,[](uint64_t,uint64_t,unsigned){},false,physical::eraseRanges(plan));auto at=[&](uint64_t o){return f.target[size_t(o)];};
  check(r.success&&r.erased==2*mib&&at(f.source.size()+mib)==0&&at(f.source.size()+2*mib-1)==0&&at(f.source.size()+2*mib)==0x77&&at(f.target.size()-mib)==0&&at(f.target.size()-1)==0,"quick erase zeroes old partition signatures and the disk end only; data in between is not wiped");}
 {Fixture f;auto read=[&](uint64_t o,void*p,size_t n){memcpy(p,f.source.data()+o,n);return n;};auto parts=physical::layoutParts(read,512,f.source.size());check(parts.size()==1&&parts[0].start==512&&parts[0].length==16*512&&parts[0].kind==L"NTFS","preview reads MBR partitions from an image");
  Fixture g;gpt(g);auto readG=[&](uint64_t o,void*p,size_t n){memcpy(p,g.source.data()+o,n);return n;};auto gp=physical::layoutParts(readG,512,g.source.size());check(gp.size()==1&&gp[0].start==40*512&&gp[0].length==61*512,"preview reads GPT partitions from an image");}
 {wchar_t dir[MAX_PATH]{};GetTempPathW(MAX_PATH,dir);auto base=std::wstring(dir)+L"waymark-level-"+std::to_wstring(GetCurrentProcessId());auto src=base+L".img";std::vector<unsigned char> disk(2*wimg::ChunkBytes,0);for(size_t i=0;i<disk.size();++i)disk[i]="Waymark compression level "[i%26];
  {image::Handle out(CreateFileW(src.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr));DWORD wrote=0;check(out.valid()&&WriteFile(out.h,disk.data(),DWORD(disk.size()),&wrote,nullptr),"write level fixture");}
  uint64_t sizes[3]{};for(int level=0;level<3;++level){auto dst=base+L"-"+std::to_wstring(level)+L".wimg";std::atomic<bool> stop{false};image::Progress progress;image::Hooks hooks;hooks.compression=level;hooks.comment=L"Bus 4521 front IVN";auto r=image::copy(src,dst,stop,progress,hooks);check(r.success,"every compression level captures and verifies");
   auto v=image::verifyImage(dst,L"",stop,progress);check(v.success&&v.message.find(L"Bus 4521 front IVN")!=std::wstring::npos,"the comment is stored and shown by Verify");image::Handle h(CreateFileW(dst.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));sizes[level]=wimg::fileSize(h.h);h.close();DeleteFileW(dst.c_str());}
  check(sizes[0]>disk.size()&&sizes[1]<disk.size()/10&&sizes[2]<disk.size()/10,"None stores; Medium (XPRESS) and High (LZMS) both compress");DeleteFileW(src.c_str());}
 {auto m=makeFat(12,8,8192,1,512,{2,3,700});useCluster(m,12,m.count+1);checkVolume(m,m.v.size(),L"FAT","FAT12: clusters 2 and 3 (odd/even packing), 700 and the last are used; the rest is free and zeroed");}
 {auto m=makeFat(16,4,32768,1,512,{2,5,6});setFat(m,16,0,300,0xfff7);setFat(m,16,1,300,0xfff7);m.used.push_back(300);useCluster(m,16,m.count+1);checkVolume(m,m.v.size(),L"FAT","FAT16: used clusters and a bad cluster (kept) are used");}
 {auto m=makeFat(32,1,98304,32,0,{2,100,101,102});useCluster(m,32,m.count+1);for(unsigned k=0;k<2;++k)setFat(m,32,k,70000,0xf0000000u);checkVolume(m,m.v.size(),L"FAT32","FAT32: the reserved top nibble is masked, so an entry that is only 0xF0000000 is free");}
 {auto m=makeFat(32,1,98304,32,0,{2,100});setFat(m,32,1,500,0x0fffffffu);m.used.push_back(500);checkVolume(m,m.v.size(),L"FAT32","FAT32: a cluster that is non-zero in only one FAT copy is used");}
 {auto m=makeFat(32,1,98304,32,0,{2,100});checkVolume(m,m.v.size()+(1u<<20),L"FAT32","a partition larger than its file system: the tail after the last cluster is used");}
 {auto m=makeExfat(16384,3,129,1,0,{2},4,{3,50});checkVolume(m,m.v.size(),L"exFAT","exFAT: bitmap, root and data clusters are used; the heap starts at an odd sector");}
 {auto m=makeExfat(10000,0,129,1,0,{2,9,5},4,{7,300});checkVolume(m,m.v.size(),L"exFAT","exFAT: an allocation bitmap spread over three clusters is read in chain order");checkVolume(m,m.v.size()+(1u<<20),L"exFAT","exFAT partition larger than its file system");}
 {auto m=makeExfat(16384,3,129,2,1,{2},4,{3,50});checkVolume(m,m.v.size(),L"exFAT","exFAT with ActiveFat 1: the second bitmap is used, not the stale first one");}
 {// free ranges are not read: a piece wholly in free clusters is zeros without a device read; anything else is read once and zeroed by cluster
  unsigned reads=0;Frozen f;f.start=4096;f.length=64*1024;f.cluster=1024;f.heap=1000;f.used.assign(8,0);f.used[0]=1;f.used[7]=0x80;f.read=[&](uint64_t,void*p,size_t n){++reads;memset(p,'S',n);return n;};
  auto read=snapshotReads([](uint64_t,void*p,size_t n){memset(p,'R',n);return n;},{f});std::vector<unsigned char> got(5000,'X');
  check(read(4096+3048,got.data(),2048)==2048&&reads==0&&std::all_of(got.begin(),got.begin()+2048,[](unsigned char c){return c==0;}),"a piece wholly in free clusters is not read");
  check(read(4096+1000,got.data(),1024)==1024&&reads==1&&got[0]=='S'&&got[1023]=='S',"a used cluster is read");check(read(4096,got.data(),1000)==1000&&reads==2&&got[999]=='S',"the sectors before the heap are always read");
  check(read(4096+1000,got.data(),4000)==4000&&reads==3&&got[1023]=='S'&&got[1024]==0&&got[3999]==0,"a partly used piece is read once and its free clusters are zeroed");
  check(read(4096+65000,got.data(),536)==536&&reads==4&&got[511]==0&&got[512]=='S'&&got[535]=='S',"the partition tail past the last cluster is read");
  Frozen n;n.start=0;n.length=4096;n.cluster=512;n.used.assign(1,0xf0);std::vector<Frozen> nv{n};check(allFree(nv,0,2048)&&!allFree(nv,0,2049)&&!allFree(nv,2048,512),"NTFS-style map (no heap) is unchanged");}
 {std::vector<unsigned char> u(2,0);padUsed(u,13);check(u[0]==0&&u[1]==0xe0,"the unused bits of the last bitmap byte are marked used");padUsed(u,16);check(u[1]==0xe0,"a whole last byte is left alone");}
 {auto fat32=makeFat(32,1,98304,32,0,{2,100});auto fat16=makeFat(16,4,32768,1,512,{2,5});auto exfat=makeExfat(16384,3,129,1,0,{2},4,{3});auto chained=makeExfat(10000,0,129,1,0,{2,9,5},4,{7});const uint64_t fatsz=fat16.fatBytes/512;
  auto with=[](const Vol&m,std::function<void(std::vector<unsigned char>&)> change){auto v=m.v;change(v);return v;};
  check(refuses(with(fat32,[](auto&v){v[511]=0;}),fat32.v.size()),"no 55AA signature");
  check(refuses(with(fat16,[](auto&v){put16(v.data()+0x0b,0);}),fat16.v.size())&&refuses(with(fat16,[](auto&v){put16(v.data()+0x0b,300);}),fat16.v.size()),"bytes per sector 0 or 300");
  check(refuses(with(fat16,[](auto&v){v[0x0d]=3;}),fat16.v.size()),"sectors per cluster 3");
  check(refuses(fat32.v,fat32.v.size()-512),"a file system larger than its partition");
  check(refuses(with(fat16,[&](auto&v){put16(v.data()+0x16,uint32_t(fatsz-1));}),fat16.v.size()),"a FAT one sector too short");
  check(refuses(with(fat16,[](auto&v){put16(v.data()+0x16,0);}),fat16.v.size()),"no FAT size");
  check(refuses(with(fat16,[](auto&v){v[0x15]=0xf0;}),fat16.v.size()),"media byte differs from FAT[0]");
  {auto m=fat32;setFat(m,32,0,2,0);setFat(m,32,1,2,0);check(refuses(m.v,m.v.size()),"a free FAT32 root directory cluster");}
  check(refuses(fat32.v,fat32.v.size(),[&](uint64_t off,void*p,size_t n){return off>=fat32.fat?size_t(0):memRead(fat32.v)(off,p,n);}),"a short read inside the FAT");
  check(refuses(with(exfat,[](auto&v){v[0x20]=1;}),exfat.v.size()),"exFAT reserved bytes not zero");
  check(refuses(exfat.v,exfat.v.size()-512),"exFAT volume longer than its partition");
  check(refuses(with(exfat,[&](auto&v){v[size_t(exfat.heap+2*exfat.cluster)]=0;}),exfat.v.size()),"no allocation bitmap entry");
  check(refuses(with(exfat,[&](auto&v){put64(v.data()+exfat.heap+2*exfat.cluster+0x18,(exfat.count+7)/8-1);}),exfat.v.size()),"allocation bitmap one byte short");
  {auto m=chained;setFat(m,32,0,2,0xffffffffu);check(refuses(m.v,m.v.size()),"a bitmap chain that ends early");}
  {auto m=chained;setFat(m,32,0,2,2);check(refuses(m.v,m.v.size()),"a bitmap chain that loops");}
  check(refuses(with(exfat,[&](auto&v){v[size_t(exfat.bitmap)]&=0xfe;}),exfat.v.size()),"a bitmap that does not mark itself");}
 {// end to end: a FAT32 stick is captured as .wimg without its free clusters, verified, restored over old data and parsed again
  wchar_t dir[MAX_PATH]{};GetTempPathW(MAX_PATH,dir);auto base=std::wstring(dir)+L"waymark-fatcopy-"+std::to_wstring(GetCurrentProcessId());auto src=base+L"-disk.img",dst=base+L".wimg";const uint64_t mib=1ull<<20;
  std::vector<uint64_t> list{2};for(uint64_t c=40000;c<40100;++c)list.push_back(c);auto m=makeFat(32,1,98304,32,0,list);useCluster(m,32,m.count+1);for(unsigned k=0;k<2;++k)setFat(m,32,k,70000,0xf0000000u);
  std::vector<unsigned char> disk(size_t(52*mib),0);memcpy(disk.data()+mib,m.v.data(),m.v.size());disk[510]=0x55;disk[511]=0xaa;disk[450]=0x0c;put32(disk.data()+454,2048);put32(disk.data()+458,uint32_t(m.v.size()/512));
  {image::Handle out(CreateFileW(src.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr));DWORD wrote=0;check(out.valid()&&WriteFile(out.h,disk.data(),DWORD(disk.size()),&wrote,nullptr)&&wrote==disk.size(),"write FAT capture fixture");}
  uint64_t deviceBytes=0;auto raw=[&](uint64_t off,void*p,size_t n){if(off+n>disk.size())return size_t(0);memcpy(p,disk.data()+off,n);return n;};
  Frozen f;f.start=mib;f.length=m.v.size();f.read=[&](uint64_t off,void*p,size_t n){deviceBytes+=n;return raw(mib+off,p,n);};check(std::wstring(fatUsed(f.read,f))==L"FAT32","the stick parses as FAT32");deviceBytes=0;
  const std::vector<Frozen> fv{f};auto read=snapshotReads(raw,fv);image::Hooks hooks;hooks.compression=wimg::Medium;hooks.unused=[fv](uint64_t o,uint64_t n){return allFree(fv,o,n);};auto at=std::make_shared<uint64_t>(0);
  auto reads=std::make_shared<int>(0);hooks.read=[read,at,reads](HANDLE,void*b,DWORD n,DWORD*got){++*reads;auto r=read(*at,b,n);*at+=r;*got=DWORD(r);return r==n?TRUE:FALSE;};hooks.readAt=[read](HANDLE,ULONGLONG off,void*b,DWORD n){return read(off,b,n)==n;};hooks.seek=[at](HANDLE,ULONGLONG off){*at=off;};
  std::atomic<bool> stop{false};image::Progress progress;auto made=image::copy(src,dst,stop,progress,hooks);check(made.success,"capture of the FAT32 stick");
  const auto want=usedMap(m,m.v.size());const size_t sectors=disk.size()/512,perChunk=wimg::ChunkBytes/512;std::vector<bool> skip(sectors/perChunk,true);
  for(size_t s=0;s<sectors;++s){const bool inVolume=s>=2048&&s<2048+want.size();if(!inVolume||want[s-2048])skip[s/perChunk]=false;}
  auto h=std::make_shared<image::Handle>(CreateFileW(dst.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));auto r=wimg::open(h->h);check(r&&r->header.version==3,"the image has free chunks (version 3)");
  bool marked=true;for(size_t i=0;i<skip.size();++i)marked=marked&&r->unusedChunk(i)==skip[i];check(marked&&!skip[0]&&!skip[5]&&skip[1]&&wimg::fileSize(h->h)<mib&&deviceBytes<12*mib,"only chunks wholly in free clusters are marked free; the image is small and the free ranges were not read");
  check(*reads==int(std::count(skip.begin(),skip.end(),false)),"the capture asked the device for exactly the chunks that hold used clusters");
  auto checked=image::verifyImage(dst,L"",stop,progress);check(checked.success&&checked.sha256==made.sha256,"the image verifies against the capture SHA-256");
  auto expect=disk;for(size_t s=0;s<want.size();++s)if(!want[s])std::fill_n(expect.begin()+(2048+s)*512,512,static_cast<unsigned char>(0));
  Fixture t;t.target.assign(disk.size(),0x5a);t.b.bytes=t.target.size();auto h2=std::make_shared<image::Handle>(CreateFileW(dst.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));auto e=physical::imageEndpoint(h2,dst,512);auto a=e.state();std::vector<unsigned char> decoded(disk.size());check(e.read(0,decoded.data(),decoded.size())==decoded.size()&&decoded==expect,"the image decodes to the disk with its free clusters as zeros");
  auto d=t.endpoint(true);auto restored=clone<image::Sha256>(e,d,a,t.b,t.cancel,[](uint64_t,uint64_t,unsigned){},false,{},true);check(restored.success&&restored.sha256==made.sha256,"restore succeeds with the capture SHA-256");
  bool exact=true;for(size_t s=0;s<sectors&&exact;++s){const auto b=t.target.begin()+s*512;exact=skip[s/perChunk]?std::all_of(b,b+512,[](unsigned char c){return c==0x5a;}):std::equal(b,b+512,expect.begin()+s*512);}
  check(exact,"restore writes used data and zeros in partly used chunks, and leaves wholly free chunks alone");
  Frozen g;g.length=m.v.size();std::vector<unsigned char> volume(t.target.begin()+mib,t.target.begin()+mib+m.v.size());check(std::wstring(fatUsed(memRead(volume),g))==L"FAT32"&&g.used==f.used,"the restored volume parses to the same map");
  {auto vhd=image::fs::path(dst).replace_extension(L".vhd").wstring();DeleteFileW(vhd.c_str());auto ex=image::exportVhd(dst,stop,progress);image::Handle in(CreateFileW(vhd.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));std::vector<unsigned char> v(disk.size());DWORD got=0;
   check(ex.success&&in.valid()&&ReadFile(in.h,v.data(),DWORD(v.size()),&got,nullptr)&&got==v.size()&&v==expect&&ex.sha256==made.sha256,"a version-3 image exports to a VHD whose bytes equal the decoded disk");in.close();DeleteFileW(vhd.c_str());}
  h.reset();h2.reset();for(auto&p:{src,dst})DeleteFileW(p.c_str());}
 {// compatibility: a real version-2 image from build 2026.11.12.1 (free chunks stored as Unused with a CRC and hashed as zeros) still verifies, restores and exports
  wchar_t dir[MAX_PATH]{};GetTempPathW(MAX_PATH,dir);auto old=std::wstring(dir)+L"waymark-v2-"+std::to_wstring(GetCurrentProcessId())+L".wimg";const std::wstring sha=L"81b370ae575ae1299c68e346f641ad037d63b4c139a3a07fe3a22d37f2587abf";
  {image::Handle out(CreateFileW(old.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr));DWORD wrote=0;check(out.valid()&&WriteFile(out.h,fat32V2Image,DWORD(sizeof(fat32V2Image)),&wrote,nullptr)&&wrote==sizeof(fat32V2Image),"write the version-2 fixture");}
  std::atomic<bool> stop{false};image::Progress progress;auto checked=image::verifyImage(old,L"",stop,progress);
  check(checked.success&&checked.sha256==sha&&checked.message.find(L"Disk SHA-256")!=std::wstring::npos&&checked.message.find(L"Data SHA-256")==std::wstring::npos,"a version-2 image verifies against its recorded SHA-256 and is described as a Disk SHA-256");
  auto h=std::make_shared<image::Handle>(CreateFileW(old.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));auto e=physical::imageEndpoint(h,old,512);auto a=e.state();Fixture t;t.target.assign(size_t(a.bytes),0x5a);t.b.bytes=t.target.size();auto d=t.endpoint(true);
  auto restored=clone<image::Sha256>(e,d,a,t.b,t.cancel,[](uint64_t,uint64_t,unsigned){},false,{},true);check(e.hashFree&&restored.success&&restored.sha256==sha,"restoring a version-2 image reports the whole-disk SHA-256 recorded in it");
  h.reset();auto vhd=image::fs::path(old).replace_extension(L".vhd").wstring();DeleteFileW(vhd.c_str());auto ex=image::exportVhd(old,stop,progress);check(ex.success&&ex.sha256==sha,"a version-2 image exports to a VHD");DeleteFileW(vhd.c_str());DeleteFileW(old.c_str());}
 {// compare before write: a destination that already holds the bytes is read, not rewritten; any doubt means write. 3 chunks and a short last one.
  const size_t size=3*4*1024*1024+3*512,mib4=4u<<20;auto setup=[&](Fixture&f){f.source.resize(size);for(size_t i=1024;i<size;++i)f.source[i]=static_cast<unsigned char>(i*13+(i>>12));f.target=f.source;f.a.bytes=f.b.bytes=size;};
  auto none=[](uint64_t,uint64_t,unsigned){};const auto npos=std::wstring::npos;
  Fixture g;setup(g);std::fill(g.target.begin(),g.target.end(),static_cast<unsigned char>(0));auto fresh=g.run();
  check(fresh.success&&g.writes==4&&g.target==g.source&&!fresh.unchanged&&fresh.message.find(L"already matched")==npos&&fresh.message.find(L"defrag")==npos,"a blank destination: every chunk written, no compare reads, no skip or trim sentence");
  {Fixture f;setup(f);auto r=f.run();check(r.success&&!r.incomplete&&f.writes==0&&r.unchanged==size&&r.sha256==fresh.sha256&&f.target==f.source&&r.message.find(L"already matched")!=npos,"an identical destination: zero writes, same SHA-256 as a fresh restore, read back in full");}
  {Fixture f;setup(f);f.target[mib4+77]^=1;f.target[size-1]^=1;auto r=f.run();check(r.success&&f.writes==2&&r.unchanged==2*mib4&&r.sha256==fresh.sha256&&f.target==f.source,"only the differing chunks (one full, the short last one) are written");}
  {Fixture f;setup(f);f.target[2000]^=1;auto s=f.endpoint(false),d=f.endpoint(true);unsigned early=0;{auto inner=d.read;d.read=[&f,&early,inner](uint64_t o,void*p,size_t n){if(f.writes<4)++early;return inner(o,p,n);};}
   auto r=clone<image::Sha256>(s,d,f.a,f.b,f.cancel,none);check(r.success&&f.writes==4&&early==1&&f.target==f.source&&r.sha256==fresh.sha256,"the first MiB differs: comparing stays off, every chunk is written after one probe read");}
  {Fixture f;setup(f);auto s=f.endpoint(false),d=f.endpoint(true);bool failed=false,thrown=false;{auto inner=d.read;d.read=[&failed,&thrown,inner](uint64_t o,void*p,size_t n)->size_t{if(o==(4u<<20)&&!failed){failed=true;return 0;}if(o==(8u<<20)&&!thrown){thrown=true;throw std::runtime_error("bad sector");}return inner(o,p,n);};}
   auto r=clone<image::Sha256>(s,d,f.a,f.b,f.cancel,none);check(r.success&&failed&&thrown&&f.writes==2&&f.target==f.source,"a destination read that fails or throws during the compare means that chunk is written");}
  {Fixture f;setup(f);f.corrupt=true;auto r=f.run();check(!r.success&&r.incomplete&&f.writes==4,"a destination that reads back wrong is written in full and the read-back still fails");}
  {Fixture f;setup(f);auto s=f.endpoint(false),d=f.endpoint(true);auto r=clone<image::Sha256>(s,d,f.a,f.b,f.cancel,[&f](uint64_t done,uint64_t,unsigned){if(done>=(4u<<20))f.cancel=true;});
   check(!r.success&&r.cancelled&&!r.incomplete&&f.writes==0&&r.message.find(L"INCOMPLETE")==npos&&f.target==f.source,"cancel on an identical destination: nothing written, not marked incomplete");}
  {Fixture f;setup(f);f.target[mib4+5]^=1;f.hotplug=true;auto r=f.run();check(!r.success&&r.incomplete&&f.writes==1,"a device replaced after the first real write is still caught");}
  {Fixture f;setup(f);auto s=f.endpoint(false),d=f.endpoint(true);s.unused=[](uint64_t off,size_t n){return off==(4u<<20)&&n==(4u<<20);};s.hashFree=true;auto r=clone<image::Sha256>(s,d,f.a,f.b,f.cancel,none,false,{},true);
   check(r.success&&f.writes==0&&r.freeSkipped==mib4&&r.unchanged==size-mib4&&r.message.find(L"defrag X: /L")!=npos&&r.message.find(L"already matched")!=npos,"free-space skipping and compare together; the result tells the technician how to trim an SSD");}
  {Fixture f;setup(f);f.live=true;auto r=f.run();check(r.success&&f.writes==0,"a live clone onto an identical destination writes nothing and still compares source and destination");}
  {Fixture f;gpt(f);f.target.resize(f.source.size()+1024*1024);f.b.bytes=f.target.size();auto first=f.run();const auto after=f.target;f.writes=0;auto again=f.run();
   check(first.success&&again.success&&f.writes==4&&f.target==after&&again.sha256==first.sha256,"GPT onto a larger disk again: the data chunk is skipped, the four relocated metadata writes still happen");}
  {Fixture f;f.target=f.source;f.target.resize(f.source.size()+1024*1024,0x77);f.b.bytes=f.target.size();auto s=f.endpoint(false),d=f.endpoint(true);physical::Reviewed plan;plan.to.state.bytes=f.b.bytes;plan.erase=2;
   auto r=clone<image::Sha256>(s,d,f.a,f.b,f.cancel,none,false,physical::eraseRanges(plan));check(r.success&&r.erased==1024*1024&&f.writes==2&&std::all_of(f.target.begin()+f.source.size(),f.target.end(),[](unsigned char c){return c==0;}),"erase (one write) and the final-sector patch of a larger MBR disk (one write) still happen when the copied part is identical");}
  {Fixture f;setup(f);std::vector<std::pair<uint64_t,uint64_t>> ranges{{512*100,512*200},{8u<<20,mib4+1536}};auto s=f.endpoint(false),d=f.endpoint(true);
   auto r=restoreRanges<image::Sha256>(s,d,f.a,f.b,f.cancel,none,ranges);check(r.success&&f.writes==0&&r.unchanged==512*200+mib4+1536&&r.message.find(L"already matched")!=npos,"restore in place onto identical partitions writes nothing");
   f.target[(12u<<20)+10]^=1;auto r2=restoreRanges<image::Sha256>(s,d,f.a,f.b,f.cancel,none,ranges);check(r2.success&&f.writes==1&&f.target==f.source,"restore in place rewrites only the piece that differs");}
  {// file-backed destination: restore an image file twice; the second run writes nothing, ends byte-identical, same SHA-256
   wchar_t dir[MAX_PATH]{};GetTempPathW(MAX_PATH,dir);auto base=std::wstring(dir)+L"waymark-delta-"+std::to_wstring(GetCurrentProcessId());auto img=base+L".img",raw=base+L"-target.raw";Fixture f;setup(f);
   auto put=[](const std::wstring&p,const std::vector<unsigned char>&v){image::Handle out(CreateFileW(p.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr));DWORD wrote=0;check(out.valid()&&WriteFile(out.h,v.data(),DWORD(v.size()),&wrote,nullptr)&&wrote==v.size(),"write delta fixture");};
   put(img,f.source);put(raw,std::vector<unsigned char>(size,0x5a));
   auto once=[&](unsigned&writes){auto ih=std::make_shared<image::Handle>(CreateFileW(img.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));auto th=std::make_shared<image::Handle>(CreateFileW(raw.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr));check(ih->valid()&&th->valid(),"open delta fixture files");
    auto s=physical::imageEndpoint(ih,img,512);auto a=s.state();auto buffer=std::make_shared<physical::Aligned>();
    Endpoint d{[&f]{return f.b;},[th,buffer](uint64_t o,void*p,size_t n){return physical::transfer(th->h,*buffer,o,p,n,false);},[th,buffer,&writes](uint64_t o,const void*p,size_t n){++writes;return physical::transfer(th->h,*buffer,o,const_cast<void*>(p),n,true);},[th]{return FlushFileBuffers(th->h)!=FALSE;}};
    return clone<image::Sha256>(s,d,a,f.b,f.cancel,[](uint64_t,uint64_t,unsigned){});};
   unsigned w1=0,w2=0;auto first=once(w1);auto second=once(w2);std::vector<unsigned char> back(size);{image::Handle in(CreateFileW(raw.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));DWORD got=0;check(in.valid()&&ReadFile(in.h,back.data(),DWORD(size),&got,nullptr)&&got==size,"read delta target");}
   DeleteFileW(img.c_str());DeleteFileW(raw.c_str());check(first.success&&second.success&&w1==4&&w2==0&&second.sha256==first.sha256&&first.sha256==fresh.sha256&&back==f.source,"a second restore to a file-backed disk writes nothing and leaves it byte-identical to a fresh restore");}}
 std::cout<<"PASS physical clone memory fixtures and NTFS file omission; no physical disks opened\n";if(extentSkip){std::cout<<"SKIP retrieval pointers unavailable on scratch storage\n";return 77;}return 0;
 }catch(const std::exception&e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}

