#pragma once
#include <windows.h>
#include "../process_core.hpp"
#include <functional>
#include <optional>
#include <string>
#include <vector>
namespace process_provider {
using process_core::Identity;
using process_core::Knowledge;
template<class T> struct Value {Knowledge state=Knowledge::Pending;std::optional<T> value;DWORD error=0;};
struct Times {std::uint64_t kernel100ns=0,user100ns=0,monotonic100ns=0;};
struct Memory {std::uint64_t workingSet=0,peakWorkingSet=0,privateCommitted=0,pageFaults=0,pagedPool=0,nonpagedPool=0,peakPagedPool=0,peakNonpagedPool=0;};
struct Io {std::uint64_t readOperations=0,writeOperations=0,otherOperations=0,readBytes=0,writeBytes=0,otherBytes=0;};
struct Entry {
 DWORD pid=0,parentPidUnverified=0,threadsObserved=0;std::wstring snapshotName;
 Value<Identity> identity;Value<Times> times;Value<Memory> memory;Value<Io> io;Value<std::uint64_t> handles;Value<DWORD> session;Value<std::wstring> image;
 process_core::Safety safety;
};
enum Fields:unsigned {Image=1,MemoryUsage=2,IoCounters=4,Handles=8,Session=16,All=31,ActionSafety=32};
enum class State {Known,Empty,Partial,Denied,Unsupported,Canceled,Failed};
struct Frame {State state=State::Failed;std::vector<Entry> rows;DWORD error=0;bool enumerationComplete=false,identitiesComplete=false;};
using Cancel=std::function<bool()>;
// Read-only, worker-only. Snapshot parent/name/thread count are observations, never action authority.
Frame capture(unsigned fields=All,const Cancel& cancel={});
Value<std::wstring> readImagePath(HANDLE handle);
process_core::Safety actionSafety(HANDLE handle,DWORD pid,const std::wstring& path);
}
