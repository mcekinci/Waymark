#include "startup_native_inspection.hpp"
#include "registry_source_safety.hpp"
#include "service_eligibility.hpp"
namespace startup_owner {
CommandImage commandImage(const startup_core::Snapshot& snapshot,const ExpandProfile& expand){using namespace startup_core;CommandImage out;out.state=State::Unsupported;out.error=ERROR_NOT_SUPPORTED;const auto raw=std::get_if<RegistryState>(&snapshot.raw);const auto id=std::get_if<RegistryId>(&snapshot.id);if(!id||!raw||snapshot.state!=State::Known){out.detail=L"Image inspection requires a complete registry entry observation.";return out;}if((raw->type!=REG_SZ&&raw->type!=REG_EXPAND_SZ)||raw->bytes.size()<4||raw->bytes.size()%2||raw->bytes.size()>startup_registry::maxValueBytes){out.state=State::Failed;out.error=ERROR_INVALID_DATA;out.detail=L"The complete raw value is not a supported UTF-16 command.";return out;}std::wstring command;command.reserve(raw->bytes.size()/2);for(std::size_t i=0;i<raw->bytes.size();i+=2)command+=static_cast<wchar_t>(static_cast<WORD>(raw->bytes[i])|(static_cast<WORD>(raw->bytes[i+1])<<8));if(command.back()!=0||std::find(command.begin(),command.end()-1,L'\0')!=command.end()-1){out.state=State::Failed;out.error=ERROR_INVALID_DATA;out.detail=L"The raw command has an embedded or missing terminator.";return out;}command.pop_back();if(raw->type==REG_EXPAND_SZ&&command.find(L'%')!=command.npos){if(!expand){out.detail=L"Logon-host environment expansion has not been established for this command.";return out;}const auto expanded=expand(*id,command);if(expanded.state!=State::Known){out.state=expanded.state;out.error=expanded.error;out.detail=L"The native default user-profile environment could not be checked.";return out;}if(expanded.value.empty()||expanded.value.size()>32767||expanded.value.find(L'\0')!=expanded.value.npos){out.state=State::Failed;out.error=ERROR_INVALID_DATA;out.detail=L"The expanded command is invalid or exceeds the inspection bound.";return out;}command=expanded.value;out.expanded=true;}
 auto parsed=literalCommandImage(command);
 parsed.expanded=out.expanded;
 if(parsed.state==State::Known&&parsed.expanded)
  parsed.detail=L"Explicit image path observed using the current user's default profile environment in native system context. Other users may resolve differently.";
 return parsed;
}
Inspection nativeInspection(const startup_core::Snapshot& snapshot,InspectionKind kind,const startup_registry::Cancel& cancel){
 Inspection out;
 if(const auto* id=std::get_if<startup_core::ServiceId>(&snapshot.id)){
  if(kind!=InspectionKind::Image)return out;
  auto local=*id;local.machine.clear();
  const auto read=startup_services::inspect(local,cancel);
  auto expected=snapshot;expected.id=local;
  if(read.error||read.cleanupError||read.entries.size()!=1||!startup_core::sameSnapshot(read.entries.front().snapshot,expected)){
   out.detail=L"The service configuration changed or could not be read. Refresh before reviewing it.";
   return out;
  }
  auto proof=verifyService(read.entries.front(),cancel);
  out.safety=proof.safety;
  out.image=std::move(proof.payload);
  out.serviceHost=std::move(proof.executable);
  out.facts=std::move(proof.facts);
  out.detail=proof.reason.empty()?L"Service publisher verified. Startup changes leave the running service alone.":std::move(proof.reason);
  return out;
 }
 out.safety=registryEntrySafety(snapshot);if(kind==InspectionKind::Inventory)return out;if(cancel&&cancel()){out.detail=L"Image inspection was cancelled.";return out;}const auto command=commandImage(snapshot,[&](const startup_core::RegistryId& source,const std::wstring& value){return nativeProfileExpansion(source,value,cancel);});out.detail=command.detail;if(!command.candidates.empty()){out.sensitive=L"Advisory unquoted module candidates (not execution authority):";for(const auto& value:command.candidates)out.sensitive+=L"\r\n"+value;}if(command.state!=startup_core::State::Known)return out;auto opened=image_metadata::open(command.path);if(!opened.lease){out.detail+=L"\r\nThe image could not be opened: "+std::wstring(startup_ui::stateText(opened.state))+L" ("+std::to_wstring(opened.error)+L").";return out;}out.image=std::move(opened.lease);out.facts=image_metadata::read(out.image,cancel);out.detail+=L"\r\nImage metadata is an observation. Registry entry-only authority is checked separately; image metadata is advisory.";return out;
}
}
