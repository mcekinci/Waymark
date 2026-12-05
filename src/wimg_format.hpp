#pragma once
// Waymark Image (.wimg): a whole disk as 4 MiB chunks, each all-zero (not stored), compressed with
// the Windows Compression API (XPRESS for Low, XPRESS-Huffman for Medium, LZMS for High) or stored as is. Layout:
//   Header (8192 bytes, includes the source partition table) | chunk data ... | Entry index (one per chunk) | Trailer
// Every chunk carries a CRC32 of its disk bytes; the trailer carries the SHA-256 of the whole disk (version 3: of the
// chunks that are not Unused, each as its 8-byte chunk number then its bytes), so Verify and Restore detect corruption
// and say which chunk is bad. All integers little-endian.
#include <windows.h>
#include <compressapi.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <thread>
#include <condition_variable>
#include <mutex>
#include <exception>
#pragma comment(lib,"cabinet.lib")
namespace wimg {
constexpr char Magic[8]={'W','M','I','M','G','\r','\n','\x1a'},TrailerMagic[8]={'W','M','I','M','G','E','N','D'};
constexpr uint32_t Version=4,HeaderBytes=8192,ChunkBytes=4*1024*1024,MaxParts=24;
// Unused (version 2): a chunk of free file-system space at capture (reads as zeros); a restore need not write it.
// Version 3: it was never read, stored (stored=0, crc=0) or hashed. Versions 1-2 hash it as zeros.
// Version 4: as 3, and chunks may be XPRESS (Low), which Waymark 0.9.3.1 and older cannot decode; only Low images use it.
enum Method:uint8_t{Zero=0,Stored=1,XpressHuff=2,Lzms=3,Unused=4,Xpress=5,LastMethod=Xpress};
enum Level:int{NoCompression=0,Medium=1,High=2,Low=3}; // Medium is the default
constexpr int Levels[]={NoCompression,Low,Medium,High}; // the order WayDisk lists them
inline uint8_t methodFor(int level){return level==Low?Xpress:level==High?Lzms:XpressHuff;}
// The header version a capture writes; version 3+ images hash each chunk with its number (see addChunk).
inline uint32_t versionFor(int level,bool sparse){return level==Low?Version:sparse?3:1;}
inline bool compressed(uint8_t m){return m==XpressHuff||m==Lzms||m==Xpress;}
inline int codecSlot(uint8_t m){return m==Lzms?1:m==Xpress?2:0;} // one decompressor per compressed method
// LZMS raw mode only takes 64 KiB blocks (ERROR_BUFFER_OVERFLOW on 4 MiB), so LZMS uses buffer mode.
inline DWORD codec(uint8_t m){return m==Lzms?COMPRESS_ALGORITHM_LZMS:(m==Xpress?COMPRESS_ALGORITHM_XPRESS:COMPRESS_ALGORITHM_XPRESS_HUFF)|COMPRESS_RAW;}
enum Flags:uint32_t{UnreadableZeroed=1};
#pragma pack(push,1)
// Source partition as captured, for the layout overview of an image (flags bit0 = active/boot).
struct PartRecord {uint64_t start,length,used;uint32_t number,flags;wchar_t kind[12],fs[12],label[34],letter[4];};
struct Header {char magic[8];uint32_t version,headerBytes,chunkBytes,sectorBytes;uint64_t diskBytes,created;wchar_t source[1024],comment[256];uint32_t partCount;PartRecord parts[MaxParts];uint32_t crc;};
struct Entry {uint64_t offset;uint32_t stored,crc;uint8_t method,reserved[7];};
struct Trailer {char magic[8];uint64_t indexOffset,chunks;uint32_t flags;uint8_t sha256[32];uint32_t indexCrc,crc;};
#pragma pack(pop)
static_assert(sizeof(Header)<=HeaderBytes&&sizeof(Entry)==24&&sizeof(Trailer)==68,"wimg layout");
inline uint32_t crc32(const void*data,size_t n,uint32_t c=0){ // slicing-by-8: same values as the byte-at-a-time table
 static const auto t=[]{std::vector<uint32_t> v(2048);for(uint32_t i=0;i<256;++i){uint32_t x=i;for(int k=0;k<8;++k)x=(x>>1)^(0xedb88320u&uint32_t(-int(x&1)));v[i]=x;}
  for(uint32_t i=0;i<256;++i)for(int s=1;s<8;++s)v[s*256+i]=(v[(s-1)*256+i]>>8)^v[v[(s-1)*256+i]&0xff];return v;}();
 auto p=static_cast<const uint8_t*>(data);c=~c;
 for(;n>=8;n-=8,p+=8){uint32_t a,b;memcpy(&a,p,4);memcpy(&b,p+4,4);a^=c;
  c=t[1792+(a&0xff)]^t[1536+((a>>8)&0xff)]^t[1280+((a>>16)&0xff)]^t[1024+(a>>24)]^t[768+(b&0xff)]^t[512+((b>>8)&0xff)]^t[256+((b>>16)&0xff)]^t[b>>24];}
 while(n--)c=t[(c^*p++)&0xff]^(c>>8);return ~c;}
inline uint64_t chunkCount(uint64_t diskBytes){return (diskBytes+ChunkBytes-1)/ChunkBytes;}
inline void need(bool ok,const char*why){if(!ok)throw std::runtime_error(why);}
inline size_t&testThreads(){static size_t n=0;return n;} // tests pin the worker count; 0 = up to 8 by processor count
inline size_t workers(){return testThreads()?testThreads():(std::max<size_t>)(1,(std::min<size_t>)(8,std::thread::hardware_concurrency()));}
// Writes sequentially through `put`; nothing is ever seeked back over. Up to eight full chunks are compressed at once,
// one compressor per worker, and written in their original order, so the image bytes match a single-threaded capture.
class Writer {
 struct Packed {Entry e{};std::vector<uint8_t> bytes;};
 std::function<void(const void*,size_t)> put;std::vector<Entry> index;std::vector<uint8_t> pending;std::vector<std::vector<uint8_t>> batch;std::vector<COMPRESSOR_HANDLE> compressors;size_t workers=1;Method method=XpressHuff;uint64_t at=HeaderBytes,disk=0,given=0;
 static bool isZero(const uint8_t*p,size_t n){uint64_t w;size_t i=0;for(;i+8<=n;i+=8){memcpy(&w,p+i,8);if(w)return false;}for(;i<n;++i)if(p[i])return false;return true;}
 Packed pack(std::vector<uint8_t>&chunk,COMPRESSOR_HANDLE c)const{Packed o;o.e.crc=crc32(chunk.data(),chunk.size());if(isZero(chunk.data(),chunk.size())){o.e.method=Zero;return o;}
  if(c){o.bytes.resize(chunk.size());SIZE_T size=0;if(Compress(c,chunk.data(),chunk.size(),o.bytes.data(),o.bytes.size(),&size)&&size<chunk.size()){o.bytes.resize(size);o.e.method=method;o.e.stored=uint32_t(size);return o;}}
  o.bytes.swap(chunk);o.e.method=Stored;o.e.stored=uint32_t(o.bytes.size());return o;}
 // Pipelined: a full batch is compressed in the background while the caller reads and hashes the next one; it is written
 // (in order) when the next batch is handed over, or at finish. Byte-identical to compressing one chunk at a time.
 std::vector<std::vector<uint8_t>> inflight;std::vector<Packed> packed;std::vector<std::exception_ptr> failed;std::vector<std::thread> threads;
 void collect(){for(auto&t:threads)t.join();threads.clear();for(auto&f:failed)if(f)std::rethrow_exception(f);failed.clear();
  for(auto&o:packed){o.e.offset=at;if(o.e.stored)put(o.bytes.data(),o.e.stored);at+=o.e.stored;index.push_back(o.e);}packed.clear();inflight.clear();}
 void drain(){if(batch.empty())return;collect();inflight=std::move(batch);batch.clear();packed.assign(inflight.size(),Packed{});failed.assign(inflight.size(),nullptr);
  for(size_t i=0;i<inflight.size();++i)threads.emplace_back([this,i]{try{packed[i]=pack(inflight[i],compressors.empty()?nullptr:compressors[i]);}catch(...){failed[i]=std::current_exception();}});}
 void flush(){if(pending.empty())return;batch.push_back(std::move(pending));pending=std::vector<uint8_t>();pending.reserve(ChunkBytes);if(batch.size()>=workers)drain();}
public:
 uint64_t stored()const{return at;}
 const std::vector<Entry>&entries()const{return index;} // chunks already handed to the output, in disk order
 // resumeFrom: continue a partial image whose header and these whole chunks are already written; no header is written.
 Writer(std::function<void(const void*,size_t)> out,uint64_t diskBytes,uint32_t sector,const std::wstring&source,const std::wstring&comment=L"",int level=Medium,const std::vector<PartRecord>&parts={},bool sparse=false,const std::vector<Entry>*resumeFrom=nullptr):put(std::move(out)),disk(diskBytes){
  workers=wimg::workers();
  method=Method(methodFor(level));
  if(level!=NoCompression){compressors.resize(workers,nullptr);for(auto&c:compressors)need(CreateCompressor(codec(method),nullptr,&c)!=FALSE,"The Windows compression engine is unavailable.");}pending.reserve(ChunkBytes);
  if(resumeFrom){index=*resumeFrom;at=index.empty()?HeaderBytes:index.back().offset+index.back().stored;given=uint64_t(index.size())*ChunkBytes;return;}
  std::vector<uint8_t> block(HeaderBytes,0);Header h{};memcpy(h.magic,Magic,8);h.version=versionFor(level,sparse);h.headerBytes=HeaderBytes;h.chunkBytes=ChunkBytes;h.sectorBytes=sector;h.diskBytes=diskBytes;FILETIME now{};GetSystemTimeAsFileTime(&now);h.created=(uint64_t(now.dwHighDateTime)<<32)|now.dwLowDateTime;
  wcsncpy_s(h.source,source.c_str(),_TRUNCATE);wcsncpy_s(h.comment,comment.c_str(),_TRUNCATE);h.partCount=uint32_t((std::min<size_t>)(parts.size(),MaxParts));for(uint32_t i=0;i<h.partCount;++i)h.parts[i]=parts[i];h.crc=crc32(&h,offsetof(Header,crc));memcpy(block.data(),&h,sizeof(h));put(block.data(),block.size());}
 ~Writer(){for(auto&t:threads)t.join();for(auto c:compressors)if(c)CloseCompressor(c);} // workers finish before their compressors close
 Writer(const Writer&)=delete;Writer&operator=(const Writer&)=delete;
 void add(const void*data,size_t n){auto p=static_cast<const uint8_t*>(data);given+=n;need(given<=disk,"More data than the disk size was written to the image.");while(n){size_t take=(std::min<size_t>)(n,ChunkBytes-pending.size());pending.insert(pending.end(),p,p+take);p+=take;n-=take;if(pending.size()==ChunkBytes)flush();}}
 // A free chunk (sparse capture) is recorded without being read: no buffer, thread or checksum; a run of them costs nothing.
 void skip(size_t n){need(pending.empty()&&given%ChunkBytes==0,"A free chunk must start on a chunk boundary.");drain();collect();given+=n;need(given<=disk,"More data than the disk size was written to the image.");index.push_back({at,0,0,Unused});}
 void finish(const uint8_t sha256[32],uint32_t flags){flush();drain();collect();need(given==disk&&index.size()==chunkCount(disk),"The image ended before the whole disk was written.");
  Trailer t{};memcpy(t.magic,TrailerMagic,8);t.indexOffset=at;t.chunks=index.size();t.flags=flags;memcpy(t.sha256,sha256,32);t.indexCrc=crc32(index.data(),index.size()*sizeof(Entry));t.crc=crc32(&t,offsetof(Trailer,crc));
  if(!index.empty())put(index.data(),index.size()*sizeof(Entry));put(&t,sizeof(t));at+=index.size()*sizeof(Entry)+sizeof(t);}
};
// Random-access reader. Every chunk is CRC-checked as it is decoded; a bad chunk throws.
// One chunk's disk bytes from its index entry, CRC-checked. The Reader and a resumed capture both decode through it.
inline void decodeChunk(const std::function<bool(uint64_t,void*,size_t)>&readAt,const Entry&e,uint64_t i,size_t size,DECOMPRESSOR_HANDLE d,std::vector<uint8_t>&packed,std::vector<uint8_t>&out){out.resize(size);
 if(e.method==Unused){std::fill(out.begin(),out.end(),uint8_t(0));return;} // no checksum: nothing was read or stored; the index CRC covers the entry
 if(e.method==Zero)std::fill(out.begin(),out.end(),uint8_t(0));
 else if(e.method==Stored){need(e.stored==size&&readAt(e.offset,out.data(),size),"Cannot read a Waymark image chunk.");}
 else{packed.resize(e.stored);SIZE_T got=0;need(d&&readAt(e.offset,packed.data(),e.stored)&&Decompress(d,packed.data(),e.stored,out.data(),size,&got)&&got==size,("Waymark image chunk "+std::to_string(i)+" cannot be decompressed; the image is damaged.").c_str());}
 need(crc32(out.data(),size)==e.crc,("Waymark image chunk "+std::to_string(i)+" (disk offset "+std::to_string(i*ChunkBytes)+") failed its checksum; the image is damaged.").c_str());}
// Read-ahead (ahead > 0): once chunks are requested in order, the next `ahead` used chunks are decoded on worker threads
// while the caller consumes the previous batch. The same workers decode later batches.
// Chunks are still delivered one by one in the order asked, and a chunk that failed rethrows only when it is asked for.
// readAt must allow concurrent calls, and must outlive the Reader (the destructor joins the batch in flight).
class Reader {
 struct Slot {uint64_t i=~0ull;std::vector<uint8_t> out;std::exception_ptr failed;};
 struct Worker {DECOMPRESSOR_HANDLE d[3]{};std::vector<uint8_t> packed;};
 std::function<bool(uint64_t,void*,size_t)> readAt;Worker own;std::vector<uint8_t> cache;uint64_t cached=~0ull,last=~0ull;
 std::vector<Slot> ready,flight;std::vector<Worker> pool;std::vector<std::thread> threads;
 std::mutex batchMutex;std::condition_variable batchReady,batchDone;uint64_t generation=0;size_t pending=0,scheduled=0;bool stopping=false;
 static DECOMPRESSOR_HANDLE decompressor(Worker&w,uint8_t method){if(!compressed(method))return nullptr;auto&d=w.d[codecSlot(method)];if(!d)need(CreateDecompressor(codec(method),nullptr,&d)!=FALSE,"The Windows compression engine is unavailable.");return d;}
 uint64_t nextUsed(uint64_t i)const{while(i<index.size()&&index[size_t(i)].method==Unused)++i;return i;}
 void join(){std::unique_lock<std::mutex> lock(batchMutex);batchDone.wait(lock,[&]{return pending==0;});}
 void work(size_t slot,uint64_t seen){
  std::unique_lock<std::mutex> lock(batchMutex);
  for(;;){
   batchReady.wait(lock,[&]{return stopping||seen!=generation;});if(stopping)return;seen=generation;
   if(slot>=scheduled)continue;
   auto&entry=flight[slot];auto&decoder=pool[slot];const auto i=entry.i;const auto&e=index[size_t(i)];
   lock.unlock();
   try{decodeChunk(readAt,e,i,chunkSize(i),decompressor(decoder,e.method),decoder.packed,entry.out);}catch(...){entry.failed=std::current_exception();}
   lock.lock();if(--pending==0)batchDone.notify_one();
  }
 }
 void launch(uint64_t i){
  join();std::lock_guard<std::mutex> lock(batchMutex);
  const auto width=(std::min<size_t>)(ahead,8);flight.resize(width);
  size_t count=0;
  for(;count<width&&(i=nextUsed(i))<index.size();++count,++i){flight[count].failed=nullptr;flight[count].i=i;}
  for(size_t k=count;k<width;++k)flight[k].i=~0ull;
  if(!count)return;
  if(pool.size()<count)pool.resize(count);
  while(threads.size()<count)threads.emplace_back([this,slot=threads.size(),seen=generation]{work(slot,seen);});
  pending=scheduled=count;++generation;batchReady.notify_all();
 }
 Slot*find(std::vector<Slot>&v,uint64_t i){for(auto&s:v)if(s.i==i)return &s;return nullptr;}
public:
#ifdef IMAGE_ENGINE_TEST
 size_t workerStarts()const{return threads.size();}
#endif
 size_t ahead=0; // chunks decoded ahead on worker threads; 0 = off. wimg::open sets it.
 Header header{};Trailer trailer{};std::vector<Entry> index;uint64_t fileBytes=0;
 Reader(std::function<bool(uint64_t,void*,size_t)> at,uint64_t size):readAt(std::move(at)),fileBytes(size){
  need(size>=HeaderBytes+sizeof(Trailer)&&readAt(0,&header,sizeof(header))&&!memcmp(header.magic,Magic,8),"Not a Waymark image.");
  need(header.version>=1&&header.version<=Version&&header.headerBytes==HeaderBytes&&header.chunkBytes==ChunkBytes&&header.crc==crc32(&header,offsetof(Header,crc)),"Unsupported or damaged Waymark image header.");
  need(header.sectorBytes>=512&&header.sectorBytes<=4096&&(header.sectorBytes&(header.sectorBytes-1))==0&&header.diskBytes%header.sectorBytes==0&&header.partCount<=MaxParts,"Waymark image header has an invalid sector size or partition table.");
  need(readAt(size-sizeof(Trailer),&trailer,sizeof(trailer))&&!memcmp(trailer.magic,TrailerMagic,8)&&trailer.crc==crc32(&trailer,offsetof(Trailer,crc)),"The Waymark image is incomplete or its end record is damaged.");
  need(trailer.chunks==chunkCount(header.diskBytes)&&trailer.indexOffset>=HeaderBytes&&trailer.indexOffset+trailer.chunks*sizeof(Entry)+sizeof(Trailer)==size,"The Waymark image index does not match its size.");
  index.resize(size_t(trailer.chunks));need(index.empty()||readAt(trailer.indexOffset,index.data(),index.size()*sizeof(Entry)),"Cannot read the Waymark image index.");need(crc32(index.data(),index.size()*sizeof(Entry))==trailer.indexCrc,"The Waymark image index is damaged.");
  uint64_t next=HeaderBytes;for(auto&e:index){need(e.offset==next&&e.method<=LastMethod&&((e.method!=Zero&&e.method!=Unused)||e.stored==0)&&e.stored<=ChunkBytes,"The Waymark image index is inconsistent.");next+=e.stored;}need(next==trailer.indexOffset,"The Waymark image index is inconsistent.");}
 ~Reader(){join();{std::lock_guard<std::mutex> lock(batchMutex);stopping=true;}batchReady.notify_all();for(auto&t:threads)t.join();for(auto&w:pool)for(auto d:w.d)if(d)CloseDecompressor(d);for(auto d:own.d)if(d)CloseDecompressor(d);} // workers finish before their decompressors close
 Reader(const Reader&)=delete;Reader&operator=(const Reader&)=delete;
 uint64_t diskBytes()const{return header.diskBytes;}
 bool unusedChunk(uint64_t i)const{return i<index.size()&&index[size_t(i)].method==Unused;}
 bool hashed(uint64_t i)const{return header.version<3||index[size_t(i)].method!=Unused;} // is the chunk in the trailer SHA-256?
 size_t chunkSize(uint64_t i)const{return size_t((std::min<uint64_t>)(ChunkBytes,header.diskBytes-i*ChunkBytes));}
 const std::vector<uint8_t>&chunk(uint64_t i){if(cached==i)return cache;need(i<index.size(),"Read beyond the end of the Waymark image.");auto&e=index[size_t(i)];size_t size=chunkSize(i);cached=~0ull;
  if(ahead&&e.method!=Unused){ // Unused chunks are never queued: they cost a fill, not a decode
   if(!find(ready,i)&&!find(flight,i)&&last!=~0ull&&i==nextUsed(last+1))launch(i); // the second request in order starts read-ahead
   if(!find(ready,i)&&find(flight,i)){join();ready.swap(flight);uint64_t after=0;for(auto&s:ready)if(s.i!=~0ull)after=s.i+1;launch(after);}
   if(auto s=find(ready,i)){if(s->failed)std::rethrow_exception(s->failed);cache.swap(s->out);s->i=~0ull;cached=last=i;return cache;}}
  cache.resize(size);decodeChunk(readAt,e,i,size,decompressor(own,e.method),own.packed,cache);cached=last=i;return cache;}
 size_t read(uint64_t off,void*out,size_t n){auto p=static_cast<uint8_t*>(out);size_t done=0;while(done<n&&off+done<header.diskBytes){uint64_t at=off+done;auto&c=chunk(at/ChunkBytes);size_t in=size_t(at%ChunkBytes),take=(std::min)(n-done,c.size()-in);memcpy(p+done,c.data()+in,take);done+=take;}return done;}
};
// Header and trailer only (no index or data), for listing images quickly. False if not a valid .wimg.
struct Summary {Header header{};Trailer trailer{};uint64_t fileBytes=0;};
inline bool summary(const std::function<bool(uint64_t,void*,size_t)>&readAt,uint64_t size,Summary&s){s.fileBytes=size;
 return size>=HeaderBytes+sizeof(Trailer)&&readAt(0,&s.header,sizeof(s.header))&&!memcmp(s.header.magic,Magic,8)&&s.header.version>=1&&s.header.version<=Version&&s.header.crc==crc32(&s.header,offsetof(Header,crc))&&s.header.partCount<=MaxParts
  &&readAt(size-sizeof(Trailer),&s.trailer,sizeof(s.trailer))&&!memcmp(s.trailer.magic,TrailerMagic,8)&&s.trailer.crc==crc32(&s.trailer,offsetof(Trailer,crc));}
inline bool isImage(const std::function<bool(uint64_t,void*,size_t)>&readAt){char m[8]{};return readAt(0,m,8)&&!memcmp(m,Magic,8);}
// Positional reads on a file handle (moves its file pointer).
// Reads at an explicit offset (no shared file pointer), so several readers can decode one image file at the same time.
inline std::function<bool(uint64_t,void*,size_t)> fileReader(HANDLE h){return [h](uint64_t off,void*p,size_t n){auto out=static_cast<uint8_t*>(p);while(n){DWORD got=0,ask=DWORD((std::min<size_t>)(n,1u<<30));OVERLAPPED at{};at.Offset=DWORD(off);at.OffsetHigh=DWORD(off>>32);if(!ReadFile(h,out,ask,&got,&at)||got!=ask)return false;out+=got;n-=got;off+=got;}return true;};}
inline uint64_t fileSize(HANDLE h){LARGE_INTEGER s{};return GetFileSizeEx(h,&s)?uint64_t(s.QuadPart):0;}
// Leaves the file pointer at 0 for callers that go on to read a raw image sequentially. Read-ahead is on; `at` (default:
// fileReader(h)) reads the same file, e.g. through an uncached handle.
inline std::shared_ptr<Reader> open(HANDLE h,std::function<bool(uint64_t,void*,size_t)> at={}){if(!at)at=fileReader(h);bool image=isImage(at);LARGE_INTEGER zero{};SetFilePointerEx(h,zero,nullptr,FILE_BEGIN);if(!image)return nullptr;auto r=std::make_shared<Reader>(at,fileSize(h));r->ahead=workers();return r;}
}
