// Multi-rename patterns and the checks made before anything is renamed.
#include "../src/rename_pattern.hpp"
#include <cassert>
#include <cstdio>
static bool valid(const wchar_t*n){if(!*n)return false;for(auto p=n;*p;++p)if(wcschr(L"<>:\"/\\|?*",*p))return false;return true;}
int main(){using rename_pattern::make;
 assert(make(L"[N].[E]",L"photo.jpg",1)==L"photo.jpg");
 assert(make(L"Holiday [C3].[E]",L"IMG_0001.JPG",7)==L"Holiday 007.JPG");
 assert(make(L"[N]-[C]",L"notes",12)==L"notes-12");
 assert(make(L"[N].[E]",L"README",1)==L"README"); // no extension: no trailing dot
 assert(make(L"[N].[E]",L".gitignore",1)==L".gitignore"); // a leading dot is not an extension
 assert(make(L"[N].[E]",L"Report DRAFT.docx",1,L"draft",L"final")==L"Report final.docx"); // find is case-insensitive
 assert(make(L"[N].[E]",L"a-a-a.txt",1,L"a",L"aa")==L"aa-aa-aa.txt"); // the replacement is not searched again
 assert(make(L"[X] [N]",L"a.txt",1)==L"[X] a"); // unknown tokens stay as text
 const std::vector<std::wstring> sel{L"a.txt",L"b.txt"},others{L"c.txt"};
 auto swap=rename_pattern::plan(sel,others,L"[N].[E]",L"",L"",1,valid);assert(!rename_pattern::ready(swap)); // nothing changes
 auto numbered=rename_pattern::plan(sel,others,L"file[C].[E]",L"",L"",1,valid);assert(rename_pattern::ready(numbered)&&numbered[1].to==L"file2.txt");
 auto same=rename_pattern::plan(sel,others,L"x.[E]",L"",L"",1,valid);assert(same[0].problem&&same[1].problem&&!rename_pattern::ready(same));
 auto clash=rename_pattern::plan(sel,others,L"[C].[E]",L"1",L"c",1,valid);assert(clash[0].problem&&!clash[1].problem); // "c.txt" exists, "2.txt" is free
 auto bad=rename_pattern::plan(sel,others,L"a:b[C]",L"",L"",1,valid);assert(bad[0].problem&&!rename_pattern::ready(bad));
 auto exchange=rename_pattern::plan({L"a.txt",L"b.txt"},{},L"[N].[E]",L"a",L"b",1,valid);assert(exchange[0].to==L"b.txt"&&exchange[0].problem); // both would be b.txt
 std::puts("PASS rename pattern: tokens, counter padding, find/replace, no-extension names, duplicates, clashes, invalid names");return 0;}
