#include "../src/image_naming.hpp"
#include <iostream>
#include <set>
int main(){try{
 SYSTEMTIME time{};time.wYear=2026;time.wMonth=10;time.wDay=26;time.wHour=14;time.wMinute=5;time.wSecond=9;
 auto need=[](bool ok){if(!ok)throw std::runtime_error("Naming fixture failed");};
 need(image_naming::defaultFolder()==L"C:\\Images");
 image_naming::validateBasename(L"Client.raw");
 for(auto bad:{L"bad|name.img",L"CON.img",L"COM\u00b3.raw"}){bool rejected=false;try{image_naming::validateBasename(bad);}catch(const std::exception&){rejected=true;}need(rejected);}
 need(image_naming::filename(L"12345678",L"Client-PC",L"{ID}-{NAME}-{DATE}-{TIME}",time)==L"12345678-Client-PC-2026-10-26-140509.wimg");
 need(image_naming::filename(L"12345678",L"Client",L"{DATE}-{NAME}-{ID}",time)==L"2026-10-26-Client-12345678.wimg");
 need(image_naming::filename(L"12345678",L"",L"IVN-4521-{SEQ}",time,2)==L"IVN-4521-002.wimg"&&image_naming::filename(L"12345678",L"",L"{SEQ}",time)==L"001.wimg"); // batch numbering of cards
 need(image_naming::filename(L"12345678",L"M\u00fchendis",L"{ID}-{NAME}",time)==L"12345678-M\u00fchendis.wimg");
 need(image_naming::filename(L"12345678",L"",L"{ID}-{NAME}-{DATE}-{TIME}",time)==L"12345678-2026-10-26-140509.wimg");need(image_naming::filename(L"12345678",L"",L"{NAME}",time)==L"12345678.wimg");
 for(auto bad:{L"../client",L"bad:name",L"Client.",L"Client ",L"bad\nname"}){bool rejected=false;try{image_naming::filename(L"12345678",bad,L"{ID}-{NAME}",time);}catch(const std::exception&){rejected=true;}need(rejected);}
 for(auto bad:{L"{MISSING}",L"{ID",L"{ID}}",L"../{ID}",L"",L"CON",L"LPT1",L"COM\u00b9",L"LPT\u00b2.txt",L"CON .txt",L"{NAME}."}){bool rejected=false;try{image_naming::filename(L"12345678",L"Client",bad,time);}catch(const std::exception&){rejected=true;}need(rejected);}
 bool stagingRejected=false;try{image_naming::filename(L"12345678",L"Client",std::wstring(230,L'x'),time);}catch(const std::exception&){stagingRejected=true;}need(stagingRejected);
 bool longRejected=false;try{image_naming::filename(L"12345678",std::wstring(241,L'x'),L"{ID}-{NAME}",time);}catch(const std::exception&){longRejected=true;}need(longRejected);
 need(image_naming::filename(L"12345678",L"test",image_naming::defaultPattern,time)==L"12345678-test-2026-10-26.wimg"&&image_naming::filename(L"12345678",L"",image_naming::defaultPattern,time)==L"12345678-2026-10-26.wimg"); // image number, custom name, date
 {std::set<std::wstring> taken;auto isTaken=[&](const std::wstring&f){return taken.count(f)!=0;};
  need(image_naming::unique(L"a.wimg",isTaken)==L"a.wimg");taken.insert(L"a.wimg");need(image_naming::unique(L"a.wimg",isTaken)==L"a-2.wimg");taken.insert(L"a-2.wimg");need(image_naming::unique(L"a.wimg",isTaken)==L"a-3.wimg");
  for(int n=3;n<99;++n)taken.insert(L"a-"+std::to_wstring(n)+L".wimg");need(image_naming::unique(L"a.wimg",isTaken)==L"a-99.wimg");taken.insert(L"a-99.wimg");
  bool exhausted=false;try{image_naming::unique(L"a.wimg",isTaken);}catch(const std::exception&){exhausted=true;}need(exhausted);}
 for(auto bad:{L"123",L"ABCDEFGH",L"123456789"}){bool rejected=false;try{image_naming::filename(bad,L"Client",L"{ID}-{NAME}",time);}catch(const std::exception&){rejected=true;}need(rejected);}
 for(int i=0;i<32;++i){auto id=image_naming::randomId();need(id.size()==8&&id[0]!=L'0'&&id.find_first_not_of(L"0123456789")==std::wstring::npos);}
 std::cout<<"PASS naming: default folder, ID-name default, -2..-99 uniqueness, ID/name/date/time templates, Unicode, unsafe tokens/paths/names, ID shape; no filesystem writes\n";return 0;
 }catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
