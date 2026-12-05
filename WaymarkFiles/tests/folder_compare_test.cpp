// Compare folders on fixture trees in a temporary folder.
#include "../src/folder_compare.hpp"
#include <cassert>
#include <cstdio>
#include <filesystem>
namespace fs=std::filesystem;
static void write(const fs::path&p,const char*text,int ageSeconds){fs::create_directories(p.parent_path());FILE*f=nullptr;_wfopen_s(&f,p.c_str(),L"wb");fputs(text,f);fclose(f);
 HANDLE h=CreateFileW(p.c_str(),FILE_WRITE_ATTRIBUTES,0,nullptr,OPEN_EXISTING,0,nullptr);FILETIME t{};ULARGE_INTEGER v{};v.QuadPart=133000000000000000ull-ULONGLONG(ageSeconds)*10000000ull;t.dwLowDateTime=v.LowPart;t.dwHighDateTime=v.HighPart;SetFileTime(h,nullptr,nullptr,&t);CloseHandle(h);}
static folder_compare::Kind kindOf(const folder_compare::Walk&w,const wchar_t*relative){for(auto&d:w.out)if(d.relative==relative)return d.kind;return folder_compare::Kind(-1);}
int main(){using folder_compare::Kind;
 const auto base=fs::temp_directory_path()/(L"FolderCompare-"+std::to_wstring(GetCurrentProcessId()));const auto l=base/L"L",r=base/L"R";
 write(l/L"same.txt","a",100);write(r/L"same.txt","a",100);
 write(l/L"Sub"/L"newer-left.txt","new",10);write(r/L"Sub"/L"newer-left.txt","old",100);
 write(l/L"newer-right.txt","old",100);write(r/L"NEWER-RIGHT.txt","new!",10);
 write(l/L"only-left.txt","x",50);write(r/L"Only Right"/L"inside.txt","x",50);
 write(l/L"fat.txt","same",100);write(r/L"fat.txt","same",102); // a FAT copy: up to 2 seconds apart
 write(l/L"size.txt","short",100);write(r/L"size.txt","longer",100);
 fs::create_directories(l/L"clash");write(r/L"clash","file",100);
 auto w=folder_compare::compare(l.wstring(),r.wstring());
 assert(kindOf(w,L"same.txt")==Kind(-1)&&kindOf(w,L"fat.txt")==Kind(-1));
 assert(kindOf(w,L"Sub\\newer-left.txt")==Kind::NewerLeft);
 assert(kindOf(w,L"newer-right.txt")==Kind::NewerRight); // names match without regard to case, like Windows
 assert(kindOf(w,L"only-left.txt")==Kind::OnlyLeft);
 assert(kindOf(w,L"Only Right")==Kind::OnlyRight&&kindOf(w,L"Only Right\\inside.txt")==Kind(-1)); // a missing folder is one row
 assert(kindOf(w,L"size.txt")==Kind::Differs&&kindOf(w,L"clash")==Kind::Differs);
 assert(w.out.size()==6&&!w.limited);
 auto few=folder_compare::compare(l.wstring(),r.wstring(),nullptr,2);assert(few.out.size()==2&&few.limited);
 volatile LONG stop=1;assert(folder_compare::compare(l.wstring(),r.wstring(),&stop).out.empty());
 assert(kindOf(folder_compare::compare(l.wstring(),(base/L"missing").wstring()),L"")==Kind::Unreadable);
 fs::remove_all(base);std::puts("PASS folder compare: missing, newer, size-only, FAT 2-second times, case-insensitive names, limit, cancel, unreadable");return 0;}
