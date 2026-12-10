#include "service_eligibility.hpp"
#include "../image-metadata/command_image.hpp"
#include <winsvc.h>
#include <cstring>
#include <string_view>

namespace startup_owner {
namespace {
using startup_core::State;
using startup_recovery::storage::path;

bool equal(std::wstring_view a,std::wstring_view b){
 if(a.empty()||b.empty())return a.empty()&&b.empty();
 return CompareStringOrdinal(a.data(),static_cast<int>(a.size()),b.data(),static_cast<int>(b.size()),TRUE)==CSTR_EQUAL;
}
bool prefix(std::wstring_view value,std::wstring_view start){
 return value.size()>=start.size()&&equal(value.substr(0,start.size()),start);
}
bool suffix(std::wstring_view value,std::wstring_view end){
 return value.size()>=end.size()&&equal(value.substr(value.size()-end.size()),end);
}
std::wstring_view dos(std::wstring_view value){
 if(prefix(value,L"\\\\?\\"))value.remove_prefix(4);
 return value;
}
bool containsMicrosoft(std::wstring_view value){
 constexpr std::wstring_view marker=L"Microsoft";
 for(std::size_t i=0;i+marker.size()<=value.size();++i)
  if(prefix(value.substr(i),marker))return true;
 return false;
}
std::wstring expandRoot(std::wstring value,const std::wstring& windows,bool expandable){
 constexpr std::wstring_view token=L"%SystemRoot%";
 const bool quoted=!value.empty()&&value.front()==L'"';
 const auto offset=quoted?1u:0u;
 if(expandable&&prefix(std::wstring_view(value).substr(offset),token)&&
    value.size()>offset+token.size()&&value[offset+token.size()]==L'\\')
  value.replace(offset,token.size(),windows);
 return value;
}
bool ordinaryRuntime(const startup_services::Entry& entry,const image_metadata::Lease& executable){
 if(entry.status.state!=State::Known)return false;
 const auto& state=entry.status.value;
 if(state.current==SERVICE_STOPPED)return state.pid==0;
 if((state.current!=SERVICE_RUNNING&&state.current!=SERVICE_PAUSED)||!state.pid||
    state.pid==GetCurrentProcessId()||(state.flags&SERVICE_RUNS_IN_SYSTEM_PROCESS))return false;
 startup_recovery::storage::Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,state.pid));
 if(!process.value||process.value==INVALID_HANDLE_VALUE){
  process.value=INVALID_HANDLE_VALUE;
  return false;
 }
 const auto kernel=GetModuleHandleW(L"kernel32.dll");
 using Critical=BOOL(WINAPI*)(HANDLE,PBOOL);
 const auto critical=kernel?GetProcAddress(kernel,"IsProcessCritical"):nullptr;
 if(!critical)return false;
 Critical check=nullptr;
 static_assert(sizeof(check)==sizeof(critical));
 std::memcpy(&check,&critical,sizeof(check));
 BOOL criticalProcess=TRUE;
 PROCESS_PROTECTION_LEVEL_INFORMATION protection{};
 if(!check(process.value,&criticalProcess)||criticalProcess||
    !GetProcessInformation(process.value,ProcessProtectionLevelInfo,&protection,sizeof(protection))||
    protection.ProtectionLevel!=PROTECTION_LEVEL_NONE)return false;
 wchar_t image[32768]{};
 DWORD count=static_cast<DWORD>(std::size(image));
 return QueryFullProcessImageNameW(process.value,0,image,&count)&&
  equal(dos(executable.path),std::wstring_view(image,count));
}
}

ServiceImages serviceImages(const startup_services::Entry& entry,const std::wstring& windows,bool forChange){
 if(!path(windows)||!entry.configComplete||entry.binaryPath.state!=State::Known||entry.serviceType.state!=State::Known)return {};
 const auto type=entry.serviceType.value;
 if(forChange&&(entry.snapshot.state!=State::Known||!entry.safety.ordinaryService||entry.safety.protectedTarget||
    entry.launchProtection.state!=State::Known||entry.launchProtection.value!=SERVICE_LAUNCH_PROTECTED_NONE||
    entry.errorControl.state!=State::Known||entry.errorControl.value>=SERVICE_ERROR_SEVERE||
    (type!=SERVICE_WIN32_OWN_PROCESS&&type!=SERVICE_WIN32_SHARE_PROCESS)))return {};
 const auto kind=type&SERVICE_WIN32;
 if(kind!=SERVICE_WIN32_OWN_PROCESS&&kind!=SERVICE_WIN32_SHARE_PROCESS)return {};
 const std::wstring command(entry.binaryPath.value.begin(),entry.binaryPath.value.end());
 if(command.size()>32767||command.find(L'\0')!=command.npos)return {};
 auto expanded=expandRoot(command,windows,true);
 const std::size_t offset=!expanded.empty()&&expanded.front()==L'"'?1:0;
 constexpr std::wstring_view alias=L"\\SystemRoot";
 if(!forChange&&prefix(std::wstring_view(expanded).substr(offset),L"\\SystemRoot\\"))
  expanded.replace(offset,alias.size(),windows);
 const auto parsed=image_metadata::literalCommandImage(expanded);
 if(parsed.state!=State::Known||parsed.path.find(L'%')!=parsed.path.npos||
    parsed.path.front()==L'\\'||!suffix(parsed.path,L".exe"))return {};
 const bool nativeHost=equal(parsed.path,windows+L"\\System32\\svchost.exe");
 if(kind==SERVICE_WIN32_OWN_PROCESS&&(forChange||!nativeHost))return {parsed.path,{}};
 if(!nativeHost||entry.serviceDll.state!=State::Known||
    entry.serviceDllText.state!=State::Known||(entry.serviceDll.value.type!=REG_SZ&&entry.serviceDll.value.type!=REG_EXPAND_SZ))
  return {};
 const auto dll=expandRoot(std::wstring(entry.serviceDllText.value.begin(),entry.serviceDllText.value.end()),
  windows,entry.serviceDll.value.type==REG_EXPAND_SZ);
 if(!path(dll)||dll.front()==L'\\'||dll.find(L'%')!=dll.npos||!suffix(dll,L".dll"))return {};
 return {parsed.path,dll};
}

bool microsoftPublisher(const image_metadata::Facts& facts){
 return facts.state==State::Known&&facts.signature.state==State::Known&&facts.signer.state==State::Known&&
    facts.issuer.state==State::Known&&facts.signerOrganization.state==State::Known&&
    equal(facts.signerOrganization.value,L"Microsoft Corporation")&&
    containsMicrosoft(facts.signer.value)&&containsMicrosoft(facts.issuer.value);
}

bool servicePublisher(const image_metadata::Facts& facts,bool windowsHost){
 if(facts.state!=State::Known||facts.machine.state!=State::Known||facts.signature.state!=State::Known||
    facts.signer.state!=State::Known||facts.issuer.state!=State::Known||facts.signerOrganization.state!=State::Known||
    facts.signerOrganization.value.empty()||facts.sha256.state!=State::Known)return false;
 if(windowsHost)return microsoftPublisher(facts);
 return !containsMicrosoft(facts.signerOrganization.value)&&!containsMicrosoft(facts.signer.value)&&
    !containsMicrosoft(facts.issuer.value)&&
    !(facts.company.state==State::Known&&containsMicrosoft(facts.company.value));
}

ServiceProof verifyService(const startup_services::Entry& entry,const startup_services::Cancel& cancel){
 ServiceProof result;
 result.safety=entry.safety;
 result.safety.assessment=State::Pending;
 result.safety.verifiedNonMicrosoft=false;
 const auto refused=[&](const wchar_t* reason){result.reason=reason;return result;};
 wchar_t root[32768]{};
 const auto size=GetSystemWindowsDirectoryW(root,static_cast<UINT>(std::size(root)));
 if(!size||size>=std::size(root))return refused(L"The Windows directory could not be verified.");
 const std::wstring windows(root,size);
 const auto paths=serviceImages(entry,windows);
 if(paths.executable.empty())return refused(L"The service image or startup configuration could not be verified.");
 auto opened=image_metadata::open(paths.executable);
 if(!opened.lease)return refused(L"The service executable could not be held for inspection.");
 const bool hosted=!paths.payload.empty();
 if(hosted&&!equal(dos(opened.lease->path),windows+L"\\System32\\svchost.exe"))
  return refused(L"The shared service host does not match the native Windows host.");
 auto executable=image_metadata::read(opened.lease,cancel);
 if(executable.isDll.state!=State::Known||executable.isDll.value||!servicePublisher(executable,hosted)){
  result.facts=std::move(executable);
  return refused(L"The executable publisher or image type could not be verified for this service.");
 }
 auto payload=hosted?image_metadata::open(paths.payload):opened;
 if(!payload.lease){result.facts=std::move(executable);return refused(L"The hosted service DLL could not be held for inspection.");}
 const auto actualPath=dos(payload.lease->path);
 if(equal(actualPath,windows)||prefix(actualPath,windows+L"\\")){
  result.facts=std::move(executable);
  return refused(L"Windows components are protected from startup changes.");
 }
 result.facts=hosted?image_metadata::read(payload.lease,cancel):std::move(executable);
 const auto& subject=*result.facts;
 if(subject.isDll.state!=State::Known||subject.isDll.value!=hosted||!servicePublisher(subject,false))
  return refused(L"A signed third-party service publisher or image type could not be verified.");
 wchar_t ownPath[32768]{};
 const auto ownSize=GetModuleFileNameW(nullptr,ownPath,static_cast<DWORD>(std::size(ownPath)));
 if(!ownSize||ownSize>=std::size(ownPath))return refused(L"Waymark could not verify its own executable identity.");
 const auto self=image_metadata::open(std::wstring(dos(std::wstring_view(ownPath,ownSize))));
 if(!self.lease)return refused(L"Waymark could not verify its own executable identity.");
 if(self.lease->identity.file==opened.lease->identity.file||self.lease->identity.file==payload.lease->identity.file){
  result.safety.self=true;
  return refused(L"Waymark cannot change its own service.");
 }
 if(!ordinaryRuntime(entry,*opened.lease))return refused(L"The service process could not be verified as unprotected.");
 if(cancel&&cancel())return refused(L"Service verification was cancelled.");
 result.executable=std::move(opened.lease);
 result.payload=std::move(payload.lease);
 result.publisher=subject.signerOrganization.value;
 result.safety.assessment=State::Known;
 result.safety.verifiedNonMicrosoft=true;
 return result;
}
}
