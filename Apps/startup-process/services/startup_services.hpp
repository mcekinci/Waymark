#pragma once
#include "../startup_core.hpp"
#include <functional>
namespace startup_services {
using startup_core::State;using Cancel=std::function<bool()>;
template<class T> struct Field {State state=State::Pending;T value{};std::uint32_t error=0;};
struct Status {std::uint32_t type=0,current=0,accepted=0,pid=0,checkpoint=0,waitHint=0,win32Exit=0,serviceExit=0,flags=0;};
struct RawValue {std::uint32_t type=0;startup_core::Bytes bytes;};
enum class Ownership { Unknown, VerifiedMicrosoft, VerifiedOther };
struct Entry {
 startup_core::Snapshot snapshot;startup_core::Safety safety;Ownership ownership=Ownership::Unknown;
 Field<std::u16string> displayName,binaryPath,account,loadOrderGroup,description,serviceDllText;
 Field<std::vector<std::u16string>> dependencies;
 Field<std::uint32_t> serviceType,startType,errorControl,tag,delayedAuto,launchProtection;
 Field<Status> status;Field<RawValue> serviceDll;
 bool configComplete=false;std::uint32_t error=0,cleanupError=0;
};
struct Result {State state=State::Pending;std::uint32_t error=0,cleanupError=0;bool cancelled=false;std::vector<Entry> entries;};
constexpr std::size_t maxServices=16384,maxPages=256,maxEnumBytes=256*1024,maxConfigBytes=8192,maxDllBytes=64*1024,maxTextChars=32767,maxDependencies=1024;
// Local query-only SCM reader. Ownership/safety stay Unknown until independent
// metadata evidence exists; this result never grants mutation authority.
Result enumerate(const Cancel& cancel={});
Result inspect(const startup_core::ServiceId&,const Cancel& cancel={});
enum class StartupOutcome {Refused, Cancelled, Conflict, Unchanged, Verified, Partial, Unverified};
struct StartupResult {
 StartupOutcome outcome=StartupOutcome::Refused;
 std::uint32_t error=0,cleanupError=0;
 bool attempted=false;
 std::optional<startup_core::Snapshot> observed;
};
using Authorize=std::function<startup_core::Safety(const Entry&)>;
inline startup_core::ServiceState nextStartup(startup_core::ServiceState current,
 const startup_core::ServiceState& target){
 if(current.delayed&&!target.delayed)current.delayed=false;
 else if(current.start!=target.start)current.start=target.start;
 else current.delayed=target.delayed;
 return current;
}
StartupResult configureStartup(const startup_core::ReviewPlan&,const Authorize&,
 const std::function<bool()>& prepare,const std::function<bool()>& commit,const Cancel& cancel={});
}
