#include "startup_native_inspection.hpp"
#include "service_eligibility.hpp"
#include <winsvc.h>
#include <cassert>
#include <iostream>
startup_core::Snapshot snapshot(const std::wstring& command,DWORD type=REG_SZ){startup_core::RegistryState raw;raw.type=type;for(auto value:command){raw.bytes.push_back(static_cast<BYTE>(value));raw.bytes.push_back(static_cast<BYTE>(value>>8));}raw.bytes.push_back(0);raw.bytes.push_back(0);return {startup_core::RegistryId{u"fixture",u"Software\\Microsoft\\Windows\\CurrentVersion\\Run",u"Fixture",startup_core::Hive::User,startup_core::View::Native64},raw,startup_core::State::Known,{}};}
startup_services::Entry fixtureService(std::u16string command){
 using startup_core::State;
 startup_services::Entry entry;
 entry.snapshot={startup_core::ServiceId{u"",u"OwnedFixture"},startup_core::ServiceState{},State::Known,{}};
 entry.configComplete=true;
 entry.safety.ordinaryService=true;
 entry.launchProtection={State::Known,SERVICE_LAUNCH_PROTECTED_NONE,0};
 entry.errorControl={State::Known,SERVICE_ERROR_NORMAL,0};
 entry.binaryPath={State::Known,std::move(command),0};
 entry.serviceType={State::Known,SERVICE_WIN32_OWN_PROCESS,0};
 entry.status={State::Known,{SERVICE_WIN32_OWN_PROCESS,SERVICE_STOPPED},0};
 return entry;
}
void serviceProofTests(const wchar_t* vendorPath,const wchar_t* microsoftPath){
 using namespace startup_owner;
 using startup_core::State;
 auto entry=fixtureService(u"\"C:\\Program Files\\Vendor\\svc.exe\" --arg");
 assert(serviceImages(entry,L"C:\\Windows").executable==L"C:\\Program Files\\Vendor\\svc.exe");
 entry.binaryPath.value=u"C:\\Program Files\\Vendor\\svc.exe";
 assert(serviceImages(entry,L"C:\\Windows").executable.empty());
 entry.binaryPath.value=u"\\\\host\\share\\svc.exe";
 assert(serviceImages(entry,L"C:\\Windows").executable.empty());
 entry.binaryPath.value=u"%ProgramFiles%\\Vendor\\svc.exe";
 assert(serviceImages(entry,L"C:\\Windows").executable.empty());
 entry.serviceType.value=SERVICE_WIN32_SHARE_PROCESS;
 entry.binaryPath.value=u"%SystemRoot%\\System32\\svchost.exe -k fixture";
 assert(serviceImages(entry,L"C:\\Windows").executable.empty());
 entry.serviceDll={State::Known,{REG_EXPAND_SZ,{}},0};
 entry.serviceDllText={State::Known,u"D:\\Vendor\\plugin.dll",0};
 auto images=serviceImages(entry,L"C:\\Windows");
 assert(images.executable==L"C:\\Windows\\System32\\svchost.exe"&&images.payload==L"D:\\Vendor\\plugin.dll");
 entry.launchProtection.value=SERVICE_LAUNCH_PROTECTED_WINDOWS;
 assert(serviceImages(entry,L"C:\\Windows").executable.empty());
 image_metadata::Facts facts;
 facts.state=State::Known;
 facts.machine={State::Known,IMAGE_FILE_MACHINE_AMD64,0};
 facts.signature=facts.sha256=facts.signer=facts.issuer={State::Known,L"Fixture",0};
 assert(!servicePublisher(facts,false));
 facts.signerOrganization={State::Known,L"Example Vendor",0};
 assert(servicePublisher(facts,false)&&!servicePublisher(facts,true));
 facts.issuer.value=L"Microsoft test issuer";
 assert(!servicePublisher(facts,false));
 {
  auto absolute=[](const wchar_t* input){
   wchar_t full[32768]{};
   const auto used=GetFullPathNameW(input,static_cast<DWORD>(std::size(full)),full,nullptr);
   assert(used&&used<std::size(full));
   const std::wstring quoted=L"\""+std::wstring(full,used)+L"\"";
   return std::u16string(quoted.begin(),quoted.end());
  };
  wchar_t ownPath[32768]{};
  const auto ownLength=GetModuleFileNameW(nullptr,ownPath,static_cast<DWORD>(std::size(ownPath)));
  assert(ownLength&&ownLength<std::size(ownPath));
  const auto unsignedImage=verifyService(fixtureService(absolute(ownPath)));
  if(!unsignedImage.facts)std::wcerr<<unsignedImage.reason<<L" ("<<ownPath<<L")\n";
  assert(!unsignedImage.safety.verifiedNonMicrosoft&&!unsignedImage.executable&&unsignedImage.facts&&
         !unsignedImage.facts->path.empty()&&unsignedImage.facts->sha256.state==State::Known);
  if(vendorPath){
  auto vendor=verifyService(fixtureService(absolute(vendorPath)));
  if(!vendor.safety.verifiedNonMicrosoft)std::wcerr<<vendor.reason<<L"\n";
  assert(vendor.safety.assessment==State::Known&&vendor.safety.verifiedNonMicrosoft&&vendor.executable&&vendor.payload);
  assert(!vendor.publisher.empty());
  const auto microsoft=verifyService(fixtureService(absolute(microsoftPath)));
  assert(!microsoft.safety.verifiedNonMicrosoft&&!microsoft.executable);
  const auto own=[&](){
   wchar_t full[32768]{};
   const auto used=GetModuleFileNameW(nullptr,full,static_cast<DWORD>(std::size(full)));
   assert(used&&used<std::size(full));
   return verifyService(fixtureService(absolute(full)));
  }();
  assert(!own.safety.verifiedNonMicrosoft);
  }
 }
 std::cout<<"PASS service eligibility: explicit paths, hosted DLL binding, publisher and protection, retained file evidence\n";
}
int wmain(int argc,wchar_t** argv){using namespace startup_owner;using startup_core::State;const auto quoted=snapshot(L"\"C:\\Program Files\\Example\\app.exe\" --argument \"private value\"");auto parsed=commandImage(quoted);assert(parsed.state==State::Known&&parsed.path==L"C:\\Program Files\\Example\\app.exe");assert(commandImage(snapshot(L"C:\\Example\\app.exe --argument")).state==State::Known);assert(commandImage(snapshot(L"\"C:\\Example\\app.exe\"",REG_EXPAND_SZ)).state==State::Known);for(const auto value:{L"",L" app.exe",L"\"\"",L"\"C:\\app.exe",L"\"C:\\app.exe\"suffix",L"C:\\Program Files\\app.exe",L"app.exe --argument",L"C:\\folder\\..\\app.exe",L"C:\\app.exe:stream"})assert(commandImage(snapshot(value)).state!=State::Known);assert(commandImage(snapshot(L"\"%APPDATA%\\app.exe\"",REG_EXPAND_SZ)).state==State::Unsupported);auto invalid=quoted;std::get<startup_core::RegistryState>(invalid.raw).bytes.pop_back();assert(commandImage(invalid).error==ERROR_INVALID_DATA);invalid=quoted;std::get<startup_core::RegistryState>(invalid.raw).bytes[2]=0;std::get<startup_core::RegistryState>(invalid.raw).bytes[3]=0;assert(commandImage(invalid).error==ERROR_INVALID_DATA);invalid=snapshot(L"C:\\app.exe",REG_BINARY);assert(commandImage(invalid).error==ERROR_INVALID_DATA);const auto ambiguous=commandImage(snapshot(L"C:\\Program Files\\Example\\app.exe --private argument"));assert(ambiguous.state==State::Unsupported&&ambiguous.candidates.size()>=2&&ambiguous.candidates[0]==L"C:\\Program.exe");unsigned expansions=0;auto expand=[&](const startup_core::RegistryId&,const std::wstring&){++expansions;return Expansion{State::Known,0,L"\"C:\\Synthetic\\Program Files\\fixture.exe\" --argument"};};auto expandable=snapshot(L"\"%WM_SYNTHETIC%\\fixture.exe\"",REG_EXPAND_SZ);const auto beforeExpansion=expandable;auto expanded=commandImage(expandable,expand);assert(expanded.state==State::Known&&expanded.expanded&&expanded.path==L"C:\\Synthetic\\Program Files\\fixture.exe"&&startup_core::sameSnapshot(expandable,beforeExpansion)&&expansions==1);assert(commandImage(snapshot(L"\"C:\\literal%name%\\fixture.exe\""),expand).state==State::Known&&expansions==1);auto unsafe=quoted;std::get<startup_core::RegistryId>(unsafe.id).key=u"SYSTEM\\CurrentControlSet\\Services";assert(nativeInspection(unsafe,InspectionKind::Inventory,{}).safety.assessment==State::Pending);unsafe=quoted;unsafe.state=State::Partial;assert(nativeInspection(unsafe,InspectionKind::Inventory,{}).safety.assessment==State::Pending);unsafe=quoted;std::get<startup_core::RegistryState>(unsafe.raw).type=REG_BINARY;assert(nativeInspection(unsafe,InspectionKind::Inventory,{}).safety.assessment==State::Pending);auto deferred=nativeInspection(quoted,InspectionKind::Inventory,{});assert(!deferred.image&&!deferred.facts&&deferred.safety.assessment==State::Known);deferred=nativeInspection(quoted,InspectionKind::Image,[]{return true;});assert(!deferred.image&&!deferred.facts);auto remote=nativeInspection(snapshot(L"\"\\\\untrusted-host\\share\\app.exe\""),InspectionKind::Image,{});assert(!remote.image&&!remote.facts&&remote.safety.assessment==State::Known);
 serviceProofTests(argc==3?argv[2]:nullptr,argc>=2?argv[1]:nullptr);
 if(argc>=2){wchar_t full[32768]{};const auto count=GetFullPathNameW(argv[1],32768,full,nullptr);assert(count&&count<32768);const auto source=snapshot(L"\""+std::wstring(full)+L"\" --never-execute-this");const auto before=source;auto inspection=nativeInspection(source,InspectionKind::Image,{});assert(inspection.image&&inspection.facts&&inspection.facts->state==State::Known&&inspection.facts->machine.state==State::Known&&inspection.facts->sha256.state==State::Known&&inspection.facts->company.state==State::Known&&inspection.safety.assessment==State::Known&&startup_core::sameSnapshot(source,before));}else assert(argc==1);std::cout<<"PASS native selected-image inspection: raw UTF16/type/quoting/path boundaries, deferred inventory/no target execution, unresolved logon context explicit, UNC refused and owned metadata result distinct from safety\n";
}
