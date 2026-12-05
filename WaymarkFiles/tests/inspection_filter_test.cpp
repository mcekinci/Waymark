#include "../src/inspection_filter.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>
int main(){
 const unsigned long long limit=100ull*1024*1024;
 for(unsigned p=0;p<5;++p)for(bool dir:{false,true})for(bool hidden:{false,true})for(auto bytes:{0ull,limit-1,limit,limit+1}){
   bool result=InspectionMatches(p,dir,hidden,bytes);
   if(p==0)assert(result);
   if(p==1)assert(result==dir);
   if(p==2)assert(result!=dir);
   if(p==3)assert(result==hidden);
   if(p==4)assert(result==(!dir && bytes>=limit));
 }
 assert(InspectionMatches(999,false,false,0));
 puts("PASS: 80 inspection cases, inclusive size boundary, folders and hidden/system flags");
}
