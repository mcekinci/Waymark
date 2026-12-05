// Runs the production account reader against a supplied offline SAM copy and, when an
// eligible disabled account exists, verifies a reviewed export reopens with only that bit cleared.
// Usage: reference_sam_probe.exe <SAM> <export-target>
#include <windows.h>
#include <sddl.h>
#include <objbase.h>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/offline_windows.hpp"
#include "../src/account_recovery.hpp"
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"ole32.lib")

int wmain(int argc,wchar_t** argv){
 if(argc<3){fwprintf(stderr,L"usage: probe <SAM> <export-target>\n");return 2;}
 std::vector<account_recovery::Account> rows;
 {
  offline_windows::HiveCopy copy(argv[1]);
  if(copy.error){fwprintf(stderr,L"FAIL open %lu\n",copy.error);return 1;}
  const auto error=account_recovery::list(copy.key,rows);
  if(error){fwprintf(stderr,L"FAIL list %lu\n",error);return 1;}
  if(!copy.close()){fwprintf(stderr,L"FAIL cleanup\n");return 1;}
 }
 if(rows.empty()){fwprintf(stderr,L"FAIL no accounts\n");return 1;}
 const account_recovery::Account* target=nullptr;
 for(const auto& a:rows){
  wprintf(L"%-24ls rid=%-5lu flags=0x%04X err=%lu internet=%d locked=%d eligible=%d\n",a.name.c_str(),a.rid,a.flags,a.readError,
   a.internet,(a.flags&account_recovery::autoLocked)!=0,account_recovery::canEnable(a));
  if(!target&&account_recovery::canEnable(a))target=&a;
 }
 if(!target){wprintf(L"NOTE no eligible disabled account; export not exercised\n");return 0;}
 const auto exported=account_recovery::exportEnabled(argv[1],argv[2],*target);
 if(exported){fwprintf(stderr,L"FAIL export %lu\n",exported);return 1;}
 std::vector<account_recovery::Account> after;
 {
  offline_windows::HiveCopy copy(argv[2]);
  if(copy.error||account_recovery::list(copy.key,after)){fwprintf(stderr,L"FAIL reopen\n");return 1;}
 }
 if(after.size()!=rows.size()){fwprintf(stderr,L"FAIL row count\n");return 1;}
 for(size_t i=0;i<rows.size();++i){
  auto expected=rows[i].record.bytes;
  if(rows[i].rid==target->rid)expected[account_recovery::flagsOffset]&=BYTE(~account_recovery::disabled);
  if(after[i].name!=rows[i].name||after[i].rid!=rows[i].rid||after[i].record.bytes!=expected){fwprintf(stderr,L"FAIL bytes %ls\n",rows[i].name.c_str());return 1;}
 }
 wprintf(L"PASS export enabled %ls; other records and fields unchanged\n",target->name.c_str());
 return 0;
}
