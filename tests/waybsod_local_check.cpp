// Read-only check on this PC's own crash dumps (never copied anywhere): prints what WayBSOD reads from each.
// Not a fixture test: the dumps hold this PC's memory, so they stay out of the repository.
#include "../src/waybsod_core.hpp"
#include <iostream>
using namespace waybsod;
int main(){
 wchar_t windows[MAX_PATH]{};GetWindowsDirectoryW(windows,MAX_PATH);
 const auto places=dumpFiles(windows);std::wcout<<places.size()<<L" dump files in "<<windows<<L"\n";int bad=0;
 for(const auto& p:places){
  std::wstring error;const auto d=readDump(p.path,&error);const auto c=causedBy(d,windowsDriver);
  std::wcout<<p.path<<L"\n  "<<(d.valid?codeText(d.code):std::wstring(L"unreadable"))<<L" · "<<when(d.time)<<L" · "<<d.modules.size()<<L" drivers · caused by "<<(c.driver.empty()?L"-":c.driver)<<L" ("<<confidenceName(c.confidence)<<L")";
  if(!d.problem.empty())std::wcout<<L"\n  note: "<<d.problem;
  std::wcout<<L"\n  stack:";std::size_t n=0;for(const auto s:d.stack){if(n++==10)break;std::wcout<<L" "<<d.modules[s].name;}std::wcout<<L"\n";
  bad+=!d.valid;
 }
 return bad?1:0;
}
