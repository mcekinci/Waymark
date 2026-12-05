#pragma once
#include "../startup_core.hpp"
#include <functional>
namespace startup_registry {
using startup_core::Hive;using startup_core::View;using startup_core::State;
enum class Location {Run,RunOnce};
enum class ViewSharing {Unproved,NotApplicable};
enum class TextState {Valid,Malformed,Unsupported,NotRead};
struct Source {Hive hive=Hive::User;View view=View::Native32;Location location=Location::Run;};
using Cancel=std::function<bool()>;
struct Entry {startup_core::Snapshot snapshot;bool rawComplete=false;TextState textState=TextState::NotRead;std::u16string command;bool runOnceBang=false,runOnceStar=false;std::uint32_t error=0;};
struct Result {Source source;State state=State::Pending;std::uint32_t error=0,cleanupError=0;bool cancelled=false;ViewSharing sharing=ViewSharing::Unproved;std::vector<Entry> entries;};
constexpr std::size_t maxValueBytes=1024*1024,maxTotalBytes=8*1024*1024,maxValues=4096,maxNameChars=16383;
std::array<Source,8> sources();
// Only the exact local Run/RunOnce sources are accepted. No expansion/execution/writes.
Result enumerate(Source source,const Cancel& cancel={});
Result inspect(const startup_core::RegistryId& identity,const Cancel& cancel={});
}
