// Checksum lists on a fixture folder in a temporary folder: create, then catch one changed byte, a missing and an extra file.
#include "../src/checksum_list.hpp"
#include <cassert>
#include <cstdio>
#include <filesystem>
namespace fs=std::filesystem;
static void write(const fs::path&p,const char*text){fs::create_directories(p.parent_path());FILE*f=nullptr;_wfopen_s(&f,p.c_str(),L"wb");fputs(text,f);fclose(f);}
static unsigned count(const checksum_list::Result&r,checksum_list::Kind k,const wchar_t*relative){unsigned n=0;for(auto&p:r.problems)n+=p.kind==k&&p.relative==relative;return n;}
int main(){using checksum_list::Kind;
 const auto base=fs::temp_directory_path()/(L"ChecksumList-"+std::to_wstring(GetCurrentProcessId()));const auto folder=base/L"Photos";
 write(folder/L"a.txt","abc");write(folder/L"Sub"/L"b.txt","hello");write(folder/L"Sub"/L"c.txt","keep");
 assert(checksum_list::listPath(folder.wstring())==(base/L"Photos.sha256").wstring()&&checksum_list::listPath(L"E:\\")==L"E:\\checksums.sha256");
 auto made=checksum_list::create(folder.wstring());assert(made.files==3&&made.problems.empty()&&!made.listFailed);
 FILE*f=nullptr;_wfopen_s(&f,(base/L"Photos.sha256").c_str(),L"rb");char line[200]{};fgets(line,200,f);fclose(f);
 assert(std::string(line)=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad *a.txt\n"); // the published SHA-256 of "abc"
 assert(checksum_list::verify(folder.wstring()).problems.empty());
 write(folder/L"Sub"/L"b.txt","hellO");fs::remove(folder/L"Sub"/L"c.txt");write(folder/L"new.txt","x");
 auto checked=checksum_list::verify(folder.wstring());
 assert(count(checked,Kind::Changed,L"Sub\\b.txt")==1&&count(checked,Kind::Missing,L"Sub\\c.txt")==1&&count(checked,Kind::Extra,L"new.txt")==1&&checked.problems.size()==3);
 volatile LONG stop=1;assert(checksum_list::create(folder.wstring(),&stop).canceled);
 assert(checksum_list::verify((base/L"none").wstring()).listFailed);
 const auto empty=base/L"Empty";
 fs::create_directory(empty);
 const auto manifest=base/L"Empty.sha256";
 write(manifest,"corrupted manifest\n");
 const bool rejectsCorrupt=checksum_list::verify(empty.wstring()).listFailed;
 const bool refusesReplace=checksum_list::create(empty.wstring()).listFailed && fs::file_size(manifest)>0;
 const std::string abc="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
 const std::string other(64,'0');
 write(manifest,(abc+" *missing\n").c_str());
 auto canceled=checksum_list::verify(empty.wstring(),&stop);
 const bool stopsCleanly=canceled.canceled&&canceled.problems.empty();
 write(manifest,(abc+" *dup\n"+other+" *dup\n").c_str());
 const auto duplicate=checksum_list::verify(empty.wstring());
 const bool rejectsConflict=duplicate.listFailed&&duplicate.listErrorLine==2;
 write(manifest,(abc+" *missing\nbad row\n").c_str());
 const auto malformedInMiddle=checksum_list::verify(empty.wstring());
 assert(malformedInMiddle.listFailed&&malformedInMiddle.listErrorLine==2&&malformedInMiddle.problems.empty());
 write(manifest,(abc+" *Name\n"+other+" *name\n").c_str());
 auto distinct=checksum_list::verify(empty.wstring());
 const bool keepsCaseDistinct=count(distinct,Kind::Missing,L"Name")==1&&count(distinct,Kind::Missing,L"name")==1;
 write(manifest,"");
 const auto blank=checksum_list::verify(empty.wstring());
 assert(!blank.listFailed&&blank.problems.empty());
 write(empty/L"Name","abc");
 write(manifest,(abc+"  NAME\r\n").c_str());
 assert(checksum_list::verify(empty.wstring()).problems.empty());
 write(manifest,(abc+" *Name\n"+other+" *NAME\n").c_str());
 const auto exact=checksum_list::verify(empty.wstring());
 assert(exact.files==1&&exact.problems.size()==1&&count(exact,Kind::Missing,L"NAME")==1);
 const auto replaced=checksum_list::create(empty.wstring(),nullptr,true);
 assert(!replaced.listFailed&&checksum_list::verify(empty.wstring()).problems.empty());
 std::printf("corrupt=%d replacement=%d stop=%d duplicate=%d case=%d\n",rejectsCorrupt,refusesReplace,stopsCleanly,rejectsConflict,keepsCaseDistinct);
 assert(rejectsCorrupt&&refusesReplace&&stopsCleanly&&rejectsConflict&&keepsCaseDistinct);
 fs::remove_all(base);std::puts("PASS checksum list: create, known hash, changed / missing / extra, cancel, missing list, sha256sum text");return 0;}
