#pragma once
#include "waymark.hpp"
#include "inspection_filter.hpp"
#include <atomic>
#include <memory>
#include <vector>
#include <string>
#include <thread>
enum class ListingState { Complete, RowLimit, AllocationFailure, EnumerationError };
struct DirectoryListing {
 std::atomic<bool> cancelled{false},done{false};std::wstring path,canonical,filter;unsigned inspection=0,total=0,limit=50000,scanLimit=0;bool quiet=false,record=true,queryCapacity=true;
 // Back/forward position is committed only when this request succeeds.
 int historyDirection=0;
 std::vector<WIN32_FIND_DATAW> rows;ListingState state=ListingState::Complete;DWORD error=0,storageMask=0;
 bool capacityKnown=false;ULARGE_INTEGER available{},capacity{};
};
inline bool ListingMatches(const wchar_t* name,const std::wstring& filter){
 if(filter.empty())return true;unsigned n=(unsigned)filter.size(),length=Length(name);for(unsigned i=0;i+n<=length;++i)if(CompareStringOrdinal(name+i,n,filter.c_str(),n,TRUE)==CSTR_EQUAL)return true;return false;
}
inline void CollectDirectory(DirectoryListing& result){
 HANDLE find=INVALID_HANDLE_VALUE;
 try{
  auto canonical=std::unique_ptr<wchar_t,void(*)(void*)>(CanonicalDirectory(result.path.c_str()),Release);if(!canonical){result.error=GetLastError();result.done=true;return;}result.canonical=canonical.get();
  auto pattern=Join(result.canonical.c_str(),L"*");WIN32_FIND_DATAW data{};find=pattern?FindFirstFileW(pattern,&data):INVALID_HANDLE_VALUE;Release(pattern);
  if(find==INVALID_HANDLE_VALUE){DWORD error=GetLastError();if(error!=ERROR_FILE_NOT_FOUND)result.error=error;}
  else{
   do{if(result.cancelled.load())break;if(Equal(data.cFileName,L".")||Equal(data.cFileName,L".."))continue;++result.total;
    if(result.scanLimit&&result.total>result.scanLimit){result.state=ListingState::RowLimit;break;}
    if(!ListingMatches(data.cFileName,result.filter))continue;ULONGLONG size=(ULONGLONG(data.nFileSizeHigh)<<32)|data.nFileSizeLow;
    if(!InspectionMatches(result.inspection,(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0,(data.dwFileAttributes&(FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM))!=0,size))continue;
    if(result.rows.size()>=result.limit){result.state=ListingState::RowLimit;break;}result.rows.push_back(data);
   }while(FindNextFileW(find,&data));
   DWORD error=GetLastError();FindClose(find);find=INVALID_HANDLE_VALUE;if(result.state==ListingState::Complete&&!result.cancelled &&error!=ERROR_NO_MORE_FILES)result.state=ListingState::EnumerationError;
  }
  if(!result.cancelled&&result.queryCapacity)result.capacityKnown=GetDiskFreeSpaceExW(result.path.c_str(),&result.available,&result.capacity,nullptr)&&result.capacity.QuadPart;
 }catch(...){if(find!=INVALID_HANDLE_VALUE)FindClose(find);result.state=ListingState::AllocationFailure;}
 result.done.store(true);
}
