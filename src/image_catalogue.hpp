#pragma once
// Image summaries cached by path, size and last write time, so switching to Restore or Verify reads
// only new or changed .wimg files instead of every image in the archive again.
// The cache is kept on disk between runs (load before a scan, save after it), so even the first scan after starting
// reads only new or changed images.
#include "wimg_format.hpp"
#include <cwctype>
#include <functional>
#include <map>
#include <string>
#include <vector>
namespace catalogue {
struct Entry {uint64_t size=0,written=0;wimg::Summary info;};
struct PathLess {
 bool operator()(const std::wstring& a,const std::wstring& b) const {return _wcsicmp(a.c_str(),b.c_str())<0;}
};
inline std::map<std::wstring,Entry,PathLess>&cache(){static std::map<std::wstring,Entry,PathLess> entries;return entries;}
inline std::wstring&testFile(){static std::wstring f;return f;} // tests keep their catalogue out of the user's profile
// File layout: "WMCAT1\0\0", image format version, sizeof(Summary), count, then per entry: path length, path (UTF-16),
// size, write time and the Summary bytes. Anything that does not match is ignored and the images are read again.
constexpr char fileMagic[8]={'W','M','C','A','T','1',0,0};
inline bool load(const std::wstring&file){HANDLE h=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);if(h==INVALID_HANDLE_VALUE)return false;LARGE_INTEGER n{};std::vector<uint8_t> data;
 if(GetFileSizeEx(h,&n)&&n.QuadPart>0&&n.QuadPart<(64ll<<20)){data.resize(size_t(n.QuadPart));DWORD got=0;if(!ReadFile(h,data.data(),DWORD(data.size()),&got,nullptr)||got!=data.size())data.clear();}CloseHandle(h);
 size_t at=0;auto take=[&](void*out,size_t bytes){if(at+bytes>data.size())return false;memcpy(out,data.data()+at,bytes);at+=bytes;return true;};char magic[8]{};uint32_t version=0,summaryBytes=0,count=0;
 if(!take(magic,8)||memcmp(magic,fileMagic,8)||!take(&version,4)||version!=wimg::Version||!take(&summaryBytes,4)||summaryBytes!=sizeof(wimg::Summary)||!take(&count,4)||count>100000)return false;
 std::map<std::wstring,Entry,PathLess> loaded;
 for(uint32_t i=0;i<count;++i){
  Entry e;uint32_t chars=0;if(!take(&chars,4)||chars==0||chars>32767)return false;
  std::wstring path(chars,L'\0');
  if(!take(path.data(),chars*sizeof(wchar_t))||!take(&e.size,8)||!take(&e.written,8)||!take(&e.info,sizeof(e.info)))return false;
  loaded.try_emplace(std::move(path),e);
 }
 cache().merge(loaded);return true;}
// Only images that still exist are kept. Written beside and then moved over the old file, so a crash never leaves half of one.
inline bool save(const std::wstring&file){std::vector<uint8_t> data(fileMagic,fileMagic+8);auto put=[&](const void*p,size_t n){auto b=static_cast<const uint8_t*>(p);data.insert(data.end(),b,b+n);};
 const uint32_t version=wimg::Version,summaryBytes=sizeof(wimg::Summary);
 uint32_t count=0;put(&version,4);put(&summaryBytes,4);const size_t countAt=data.size();put(&count,4);
 for(const auto& [path,e]:cache()){
  if(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES)continue;
  const uint32_t chars=uint32_t(path.size());put(&chars,4);put(path.data(),chars*sizeof(wchar_t));
  put(&e.size,8);put(&e.written,8);put(&e.info,sizeof(e.info));++count;
 }
 memcpy(data.data()+countAt,&count,sizeof(count));
 const auto tmp=file+L".tmp";HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(h==INVALID_HANDLE_VALUE)return false;DWORD wrote=0;const bool ok=WriteFile(h,data.data(),DWORD(data.size()),&wrote,nullptr)&&wrote==data.size();CloseHandle(h);
 if(ok&&MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;DeleteFileW(tmp.c_str());return false;}
inline bool readFile(const std::wstring&path,wimg::Summary&out){HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);if(h==INVALID_HANDLE_VALUE)return false;const bool ok=wimg::summary(wimg::fileReader(h),wimg::fileSize(h),out);CloseHandle(h);return ok;}
inline std::function<bool(const std::wstring&,wimg::Summary&)> reader=readFile; // tests count reads through this
inline bool summary(const std::wstring&path,uint64_t size,uint64_t written,wimg::Summary&out){
 auto& entries=cache();auto found=entries.find(path);
 if(found!=entries.end()&&found->second.size==size&&found->second.written==written){out=found->second.info;return true;}
 if(!reader(path,out))return false;
 if(found!=entries.end())found->second={size,written,out};
 else entries.emplace(path,Entry{size,written,out});
 return true;}
// Case-insensitive search over what the image list shows: file name, comment, source and capture date.
inline bool matches(const std::wstring&haystack,const std::wstring&needle){if(needle.empty())return true;auto lower=[](std::wstring s){for(auto&c:s)c=wchar_t(towlower(c));return s;};return lower(haystack).find(lower(needle))!=std::wstring::npos;}
}
