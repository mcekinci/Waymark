#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#include "../recovery/recovery_store.hpp"
#include "../registry/startup_registry.hpp"
namespace startup_registry_actions {
using Id=startup_recovery::Id;using Snapshot=startup_core::Snapshot;using Cancel=startup_registry::Cancel;using CommitGate=std::function<bool()>;
enum class Outcome {NotAttempted,NoChange,AppliedVerified,ChangedUnverified,Conflict};
struct Context {std::wstring directory;startup_recovery::Policy policy;DWORD waitMilliseconds=5000;};
struct Request {startup_core::ReviewPlan plan{};startup_core::Safety safety;Id record{};std::uint64_t time=0;bool confirmed=false;};
struct Result {Outcome outcome=Outcome::NotAttempted;DWORD code=0;const char* message=nullptr;Id record{};bool writeAttempted=false,flushVerified=false,cancelled=false;DWORD writeError=0,flushError=0,readError=0,ledgerError=0,cleanupError=0;startup_recovery::WriteState recoveryState=startup_recovery::WriteState::Unchanged;std::optional<Snapshot> observed;};
struct Row {Snapshot snapshot;bool ownedDisabled=false,conflict=false;Id recoveryRecord{};};
std::vector<Row> join(const startup_registry::Result& source,const startup_recovery::Ledger& ledger,const startup_recovery::Policy& trusted);
// All actions are explicit, confirmed and local Run/RunOnce only. No default owner installation.
Result apply(const Context&,const startup_recovery::StoreSnapshot& reviewedLedger,const Request&,const Cancel& cancel={},const CommitGate& commit={});
Result undo(const Context&,const startup_recovery::StoreSnapshot& reviewedLedger,const Id&,std::uint64_t time,bool confirmed,const startup_core::Safety& safety={},const Cancel& cancel={},const CommitGate& commit={});
inline Result enable(const Context& c,const startup_recovery::StoreSnapshot& s,const Id& id,std::uint64_t time,bool confirmed,const startup_core::Safety& safety={},const Cancel& cancel={},const CommitGate& commit={}){return undo(c,s,id,time,confirmed,safety,cancel,commit);}
Result reconcile(const Context&,const startup_recovery::StoreSnapshot& reviewedLedger,const Id&,std::uint64_t time,bool confirmed,const Cancel& cancel={},const CommitGate& commit={});
// Add a new startup item: one REG_SZ Run value ("program" arguments) written through the same recovery record as every other action, so Undo removes it.
// Refuses an empty or invalid name, a program that does not exist, and a name that is already in use. programExists defaults to a file check.
struct AddRequest {startup_core::RegistryId id;std::wstring program,arguments;Id record{};std::uint64_t time=0;bool confirmed=false;};
Result add(const Context&,const startup_recovery::StoreSnapshot& reviewedLedger,const AddRequest&,const Cancel& cancel={},const CommitGate& commit={},const std::function<bool(const std::wstring&)>& programExists={});
}
