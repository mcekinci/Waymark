// Imaging bench and golden-image check. Console, asInvoker, file-backed data only: it never writes to a disk device.
//   imaging-bench golden [--bytes]                       decode the golden .wimg fixtures (tests/fixtures/wimg_golden.hpp); exit 0 = all intact
//   imaging-bench mkdisk <out.raw> <MiB>                 deterministic synthetic raw disk (30% zero, 35% text-like, 35% random chunks), new file only
//   imaging-bench capture <raw file|disk number> <out.wimg> <none|medium|high> [--verify]
//        a disk number reads \\.\PhysicalDriveN READ-ONLY and must already be Offline (the engine refuses otherwise); no lock or VSS here
//   imaging-bench verify <image.wimg>
//   imaging-bench restore <image.wimg> <target.raw>      real diskclone::clone into a file-backed disk (created, or an existing .raw of the same size)
//   imaging-bench pack <none|medium|high> [MiB=128]      Writer only, from memory to a discarding sink: compression speed without disk I/O
//   imaging-bench codec <image.wimg> [MiB=256]           recompress used chunks with XPRESS_HUFF, MSZIP, LZMS: speed, ratio, decompress speed
//   imaging-bench crc                                    wimg::crc32 on 256 MiB
// Each measuring mode prints one CSV line: operation,case,source bytes,seconds,MB/s (1e6 bytes),image bytes,sha256,result
#define IMAGE_ENGINE_TEST
#include "../src/disk_image_clone.cpp"
#include "../src/disk_clone_engine.hpp"
#include "../src/disk_inventory_native.hpp"
#include "fixtures/wimg_golden.hpp"
#include <chrono>
#include <cstdio>
#include <iostream>
using namespace image;
using Clock=std::chrono::steady_clock;
static double since(Clock::time_point t){return std::chrono::duration<double>(Clock::now()-t).count();}
static std::string text(const std::wstring&s){std::string n;for(wchar_t c:s)n+=c==L','||c==L'\r'||c==L'\n'?';':char(c&0x7f);return n;}
static void line(const char*op,const std::string&name,uint64_t source,double secs,uint64_t imageBytes,const std::string&sha,const std::string&result){printf("%s,%s,%llu,%.3f,%.1f,%llu,%s,%s\n",op,name.c_str(),(unsigned long long)source,secs,secs>0?source/1e6/secs:0.0,(unsigned long long)imageBytes,sha.c_str(),result.c_str());fflush(stdout);}
static void check(bool ok,const std::string&why){if(!ok)throw std::runtime_error(why);}
static int levelOf(const std::wstring&s){if(s==L"none")return wimg::NoCompression;if(s==L"low")return wimg::Low;if(s==L"medium")return wimg::Medium;if(s==L"high")return wimg::High;throw std::runtime_error("level must be none, low, medium or high");}
// ---- synthetic data: chunk i of the bench disk
static void synth(uint64_t i,std::vector<uint8_t>&b){std::fill(b.begin(),b.end(),uint8_t(0));const unsigned k=unsigned(i%20);uint32_t s=uint32_t(i*2654435761u)|1;if(k<6)goto mbr;
 if(k<13){static const std::vector<std::string> words=[]{std::vector<std::string> w;uint32_t r=12345;for(int n=0;n<256;++n){std::string x;for(unsigned c=0,len=3+golden::xorshift(r)%7;c<len;++c)x+=char('a'+golden::xorshift(r)%26);w.push_back(x+" ");}return w;}();
  size_t j=0;while(j<b.size()){const auto&w=words[golden::xorshift(s)&255];for(char c:w)if(j<b.size())b[j++]=uint8_t(c);}}
 else for(auto&x:b)x=uint8_t(golden::xorshift(s)>>11);
 mbr:if(i==0){std::fill(b.begin()+446,b.begin()+510,uint8_t(0));b[450]=7;b[454]=1;b[458]=16;b[510]=0x55;b[511]=0xaa;}}
static void mkdisk(const std::wstring&out,uint64_t mib){check(mib>=4&&mib%4==0,"size must be a multiple of 4 MiB");Handle f(CreateFileW(out.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));check(f.valid(),"cannot create the output (it must not exist)");
 std::vector<uint8_t> b(wimg::ChunkBytes);for(uint64_t i=0;i<mib/4;++i){synth(i,b);DWORD w=0;check(WriteFile(f.h,b.data(),DWORD(b.size()),&w,nullptr)&&w==b.size(),"write failed");}std::cout<<"created "<<text(out)<<" "<<mib<<" MiB\n";}
// ---- modes
static void capture(const std::wstring&src,const std::wstring&dst,int level,bool verify,const wchar_t*name){Hooks h;h.compression=level;h.verify=verify;h.resumable=true;h.description=src; // resumable like the UI: the journal flush is part of the cost
 std::atomic<bool> cancel{false};Progress p;const bool disk=!src.empty()&&std::all_of(src.begin(),src.end(),[](wchar_t c){return iswdigit(c)!=0;});
 const auto t=Clock::now();auto r=copy(disk?L"\\\\.\\PhysicalDrive"+src:src,dst,cancel,p,h);const double s=since(t);
 line("capture",text(name)+(verify?"+verify":""),p.total,s,r.success?fs::file_size(dst):0,text(r.sha256),r.success?"PASS":"FAIL "+text(r.message));if(!r.success)throw std::runtime_error("capture failed");}
static void verify(const std::wstring&img){std::atomic<bool> cancel{false};Progress p;const auto t=Clock::now();auto r=verifyImage(img,L"",cancel,p);const double s=since(t);
 line("verify","image",r.bytes,s,fs::file_size(img),text(r.sha256),r.success?"PASS":"FAIL "+text(r.message));if(!r.success)throw std::runtime_error("verify failed");}
static diskclone::Endpoint fileDisk(HANDLE h,uint64_t bytes){diskclone::State st{"bench-target",1,bytes,512,512,true,false,false,"MBR"};auto rd=wimg::fileReader(h);
 return {[st]{return st;},[rd](uint64_t off,void*p,size_t n){return rd(off,p,n)?n:size_t(0);},[h](uint64_t off,const void*p,size_t n){OVERLAPPED o{};o.Offset=DWORD(off);o.OffsetHigh=DWORD(off>>32);DWORD w=0;const BOOL ok=WriteFile(h,p,DWORD(n),&w,&o);return ok?size_t(w):size_t(0);},[h]{return FlushFileBuffers(h)!=FALSE;},nullptr,false};}
static void restore(const std::wstring&img,const std::wstring&target){check(target.size()>4&&!_wcsicmp(target.c_str()+target.size()-4,L".raw")&&normalFilePath(fullPath(target)),"the target must be an ordinary file named *.raw (this tool never writes to a disk device)");
 auto in=std::make_shared<Handle>(CreateFileW(img.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr));check(in->valid(),"cannot open the image");
 auto s=physical::imageEndpoint(in,img,512);const auto a=s.state();const bool existed=GetFileAttributesW(target.c_str())!=INVALID_FILE_ATTRIBUTES;
 Handle t(CreateFileW(target.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));check(t.valid(),"cannot open the target");
 if(existed)check(wimg::fileSize(t.h)==a.bytes,"the existing target is not the size of the image's disk; use a new name");else{LARGE_INTEGER n{};n.QuadPart=LONGLONG(a.bytes);check(SetFilePointerEx(t.h,n,nullptr,FILE_BEGIN)&&SetEndOfFile(t.h),"cannot size the target");}
 auto d=fileDisk(t.h,a.bytes);diskclone::State b{"bench-target",1,a.bytes,512,512,true,false,false,"MBR"};std::atomic<bool> cancel{false};
 const auto t0=Clock::now();auto o=diskclone::clone<Sha256>(s,d,a,b,cancel,[](uint64_t,uint64_t,unsigned){});const double secs=since(t0);
 line("restore",existed?"again":"first",a.bytes,secs,fs::file_size(img),text(o.sha256),o.success?"PASS":"FAIL "+text(o.message));if(!o.success)throw std::runtime_error("restore failed");}
static void pack(int level,uint64_t mib){const uint64_t chunks=mib/4;const size_t cb=wimg::ChunkBytes;std::vector<std::vector<uint8_t>> data;data.assign(size_t(chunks),std::vector<uint8_t>(cb));for(uint64_t i=0;i<chunks;++i)synth(i,data[size_t(i)]);
 uint64_t sink=0;const auto t=Clock::now();wimg::Writer w([&](const void*,size_t n){sink+=n;},chunks*wimg::ChunkBytes,512,L"bench",L"",level);for(auto&c:data)w.add(c.data(),c.size());uint8_t sha[32]{};w.finish(sha,0);
 line("pack",level==0?"none":level==1?"medium":"high",chunks*wimg::ChunkBytes,since(t),sink,"-","PASS");}
static void codec(const std::wstring&img,uint64_t mib){Handle f(CreateFileW(img.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));auto r=wimg::open(f.h);check(bool(r),"not a Waymark image");
 std::vector<std::vector<uint8_t>> sample;uint64_t bytes=0;for(uint64_t i=0;i<r->index.size()&&bytes<mib*1048576;++i){const auto m=r->index[size_t(i)].method;if(m==wimg::Zero||m==wimg::Unused)continue;sample.push_back(r->chunk(i));bytes+=sample.back().size();}
 check(bytes>0,"the image has no data chunks");const struct{const char*name;DWORD algo;}algos[]={{"xpress",wimg::codec(wimg::Xpress)},{"xpress_huff",wimg::codec(wimg::XpressHuff)},{"mszip",COMPRESS_ALGORITHM_MSZIP},{"lzms",wimg::codec(wimg::Lzms)}};
 for(auto&a:algos){COMPRESSOR_HANDLE c=nullptr;DECOMPRESSOR_HANDLE d=nullptr;check(CreateCompressor(a.algo,nullptr,&c)&&CreateDecompressor(a.algo,nullptr,&d),"codec unavailable");
  std::vector<std::vector<uint8_t>> out(sample.size());uint64_t packed=0;const auto t=Clock::now();
  for(size_t i=0;i<sample.size();++i){out[i].resize(sample[i].size()+65536);SIZE_T n=0;check(Compress(c,sample[i].data(),sample[i].size(),out[i].data(),out[i].size(),&n)!=FALSE,"compress failed");out[i].resize(n);packed+=n;}
  const double cs=since(t);std::vector<uint8_t> back(wimg::ChunkBytes);const auto t2=Clock::now();
  for(size_t i=0;i<sample.size();++i){SIZE_T n=0;check(Decompress(d,out[i].data(),out[i].size(),back.data(),back.size(),&n)&&n==sample[i].size()&&!memcmp(back.data(),sample[i].data(),n),"round trip failed");}
  char res[96];snprintf(res,sizeof res,"PASS ratio=%.3f decompress_MBps=%.1f",double(packed)/double(bytes),bytes/1e6/since(t2));line("codec",a.name,bytes,cs,packed,"-",res);CloseCompressor(c);CloseDecompressor(d);}}
static void crc(){std::vector<uint8_t> b(256u<<20);uint32_t s=7;for(auto&x:b)x=uint8_t(golden::xorshift(s)>>9);const auto t=Clock::now();const uint32_t c=wimg::crc32(b.data(),b.size());char h[16];snprintf(h,sizeof h,"%08x",c);line("crc","wimg::crc32",b.size(),since(t),0,h,"PASS");}
// ---- golden images: old images must keep decoding to the recorded bytes and hashes
static void goldenCheck(bool bytes){using namespace golden;const auto disk=golden::disk();Sha256 plain;plain.add(disk.data(),DWORD(disk.size()));check(text(hex(plain.finish()))==DiskSha,"the regenerated golden disk no longer matches its pin");
 check(wimg::crc32("123456789",9)==0xcbf43926u&&wimg::crc32("6789",4,wimg::crc32("12345",5))==0xcbf43926u,"crc32 known answer or chaining");
 struct Case{std::string name;uint32_t version;std::vector<uint8_t> img;std::string methods,sha;};std::vector<Case> cases;for(auto&i:All)cases.push_back({i.name,i.version,unpack(i.hex),i.methods,i.trailerSha});
 {const auto&m=All[2];cases.push_back({"v2 (v3 Medium re-stamped)",2,v2FromV3(unpack(m.hex)),"XZUXUXS",DiskSha});}
 const auto dir=fs::temp_directory_path()/(L"waymark-ib0-"+std::to_wstring(GetCurrentProcessId()));fs::create_directories(dir);unsigned n=0;
 try{for(auto&c:cases){auto at=[&](const std::vector<uint8_t>&v){return [&v](uint64_t o,void*p,size_t k){if(o+k>v.size())return false;memcpy(p,v.data()+o,k);return true;};};
   wimg::Reader r(at(c.img),c.img.size());const std::string who=c.name+": ";check(r.header.version==c.version&&r.diskBytes()==DiskBytes&&r.index.size()==Chunks,who+"header");
   std::string got;for(auto&e:r.index)got+="ZSXLU"[e.method];check(got==c.methods,who+"chunk methods are "+got+", expected "+c.methods);check(text(hex([&]{std::array<BYTE,32> a{};memcpy(a.data(),r.trailer.sha256,32);return a;}()))==c.sha,who+"trailer SHA-256");
   Sha256 h;for(uint64_t i=0;i<Chunks;++i){const auto&b=r.chunk(i);check(b.size()==std::min<uint64_t>(ChunkBytes,DiskBytes-i*ChunkBytes)&&!memcmp(b.data(),disk.data()+i*ChunkBytes,b.size()),who+"chunk "+std::to_string(i)+" decodes to different bytes");if(r.hashed(i))addChunk(h,r.header.version>=3,i,b.data(),DWORD(b.size()));}
   check(text(hex(h.finish()))==c.sha,who+"recomputed SHA-256 differs from the recorded one");
   std::vector<uint8_t> w(300);for(uint64_t off:{uint64_t(ChunkBytes)-100,uint64_t(0),DiskBytes-300,uint64_t(5)*ChunkBytes+7}){check(r.read(off,w.data(),w.size())==w.size()&&!memcmp(w.data(),disk.data()+off,w.size()),who+"random read at "+std::to_string(off));}
   check(r.read(DiskBytes-10,w.data(),w.size())==10,who+"read past the end is clipped");
   {auto bad=c.img;bad[size_t(r.index[0].offset)+7]^=0x40;wimg::Reader x(at(bad),bad.size());bool threw=false;try{x.chunk(0);}catch(const std::exception&){threw=true;}check(threw,who+"a damaged chunk was not detected");}
   const auto file=dir/(L"golden"+std::to_wstring(n++)+L".wimg");{Handle f(CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));DWORD wr=0;check(f.valid()&&WriteFile(f.h,c.img.data(),DWORD(c.img.size()),&wr,nullptr)&&wr==c.img.size(),who+"temp write");}
   {std::atomic<bool> cancel{false};Progress p;auto v=verifyImage(file.wstring(),L"",cancel,p);check(v.success&&text(v.sha256)==c.sha,who+"verifyImage: "+text(v.message));}
   {auto in=std::make_shared<Handle>(CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr));auto s=physical::imageEndpoint(in,file.wstring(),512);const auto a=s.state();std::vector<uint8_t> target(disk.size(),0x5a);
    diskclone::State b{"target",1,target.size(),512,512,true,false,false,"MBR"};std::atomic<bool> cancel{false};
    diskclone::Endpoint d{[b]{return b;},[&](uint64_t o,void*p,size_t k){if(o+k>target.size())return size_t(0);memcpy(p,target.data()+o,k);return k;},[&](uint64_t o,const void*p,size_t k){if(o+k>target.size())return size_t(0);memcpy(target.data()+o,p,k);return k;},[]{return true;},nullptr,false};
    auto o=diskclone::clone<Sha256>(s,d,a,b,cancel,[](uint64_t,uint64_t,unsigned){});check(o.success&&target==disk,who+"restore: "+text(o.message));check(text(o.sha256)==c.sha,who+"restore SHA-256 "+text(o.sha256)+" differs from the trailer");}
   std::cout<<"PASS golden "<<c.name<<"\n";}
  if(bytes)for(size_t k:{size_t(0),size_t(2)}){ // the Medium writer must still produce these exact bytes (same PC, same Windows build) from the header on
   std::vector<uint8_t> out;wimg::testThreads()=1;const bool sparse=k==2;wimg::Writer w([&](const void*p,size_t m){auto b=static_cast<const uint8_t*>(p);out.insert(out.end(),b,b+m);},disk.size(),512,L"golden",L"",wimg::Medium,{},sparse);
   Sha256 h;for(uint64_t i=0;i<Chunks;++i){const size_t m=size_t(std::min<uint64_t>(ChunkBytes,DiskBytes-i*ChunkBytes));if(sparse&&(i==2||i==4)){w.skip(m);continue;}w.add(disk.data()+i*ChunkBytes,m);addChunk(h,sparse,i,disk.data()+i*ChunkBytes,DWORD(m));}
   auto d=h.finish();w.finish(d.data(),0);wimg::testThreads()=0;check(out.size()==cases[k].img.size()&&std::equal(out.begin()+wimg::HeaderBytes,out.end(),cases[k].img.begin()+wimg::HeaderBytes),"the Medium writer no longer produces the golden bytes for "+cases[k].name);std::cout<<"PASS bytes "<<cases[k].name<<"\n";}
 }catch(...){std::error_code e;fs::remove_all(dir,e);throw;}
 std::error_code e;fs::remove_all(dir,e);std::cout<<"RESULT PASS "<<cases.size()<<" golden images"<<(bytes?" and writer bytes":"")<<"\n";}
int wmain(int argc,wchar_t**argv){try{const std::wstring mode=argc>1?argv[1]:L"";auto arg=[&](int i)->std::wstring{check(i<argc,"missing argument; see the usage at the top of tests/imaging_bench.cpp");return argv[i];};
  auto flag=[&](const wchar_t*f){for(int i=2;i<argc;++i)if(!wcscmp(argv[i],f))return true;return false;};
  if(mode==L"golden")goldenCheck(flag(L"--bytes"));else if(mode==L"mkdisk")mkdisk(arg(2),_wtoi64(arg(3).c_str()));else if(mode==L"capture")capture(arg(2),arg(3),levelOf(arg(4)),flag(L"--verify"),argv[4]);
  else if(mode==L"verify")verify(arg(2));else if(mode==L"restore")restore(arg(2),arg(3));else if(mode==L"pack")pack(levelOf(arg(2)),argc>3?_wtoi64(argv[3]):128);
  else if(mode==L"codec")codec(arg(2),argc>3?_wtoi64(argv[3]):256);else if(mode==L"crc")crc();else{std::cerr<<"usage: see the top of tests/imaging_bench.cpp\n";return 2;}
  return 0;}catch(const std::exception&e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
