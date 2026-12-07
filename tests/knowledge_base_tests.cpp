#include "../src/knowledge_base.hpp"
#include <cassert>

int main(){
 assert(knowledge::valid());
 const auto* stop=knowledge::stopCode(0x154);
 assert(stop&&std::wstring_view(stop->name)==L"UNEXPECTED_STORE_EXCEPTION");
 assert(std::wstring_view(stop->plain)==L"The kernel memory store encountered an unexpected exception.");
 assert(knowledge::driver(L"STORNVME.SYS"));
 assert(knowledge::wayFixError(5)&&!knowledge::wayFixError(0));
 const auto* event=knowledge::event(L"Microsoft-Windows-DistributedCOM",10016,false,false);
 assert(event&&std::wstring_view(event->help.meaning)==L"A COM activation request lacked the specified permissions.");
 assert(!knowledge::event(L"Another provider",10016,false,false));
 assert(knowledge::event(L"Microsoft-Windows-GroupPolicy",1058,false,false));
 assert(knowledge::driver(L"storport.sys")->route==tool_links::Kind::Volume);
 assert(knowledge::driverFamily(L"Netwtw10.sys").name==knowledge::driverFamily(L"ndis.sys").name);
 assert(knowledge::ataSelfTest(8)&&!knowledge::ataSelfTest(9));
 assert(knowledge::nvmeSelfTest(15)&&!knowledge::nvmeSelfTest(10));
 assert(std::wstring_view(knowledge::healthField(knowledge::nvmeHealth,144).label)==L"Unsafe shutdowns");
}
