#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../startup_core.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <set>
#include <algorithm>
#include <type_traits>
#include <cstring>
#include <stdexcept>
#pragma comment(lib,"bcrypt.lib")
namespace startup_recovery {
using Bytes=startup_core::Bytes;using Hash=std::array<std::uint8_t,32>;using Id=std::array<std::uint8_t,16>;
constexpr std::size_t maxBytes=64*1024*1024,maxField=16*1024*1024,maxText=1024*1024,maxRecords=10000,maxTriggers=4096;
enum class Stage:std::uint8_t {Prepared,NotApplied,AppliedVerified,AppliedPartial,ChangedUnverified,Conflict,UndoPrepared,UndoUnverified,UndoConflict,Undone};
struct FileIdentity {ULONGLONG volume=0;std::array<BYTE,16> id{};friend bool operator==(const FileIdentity& a,const FileIdentity& b){return a.volume==b.volume&&a.id==b.id;}};
struct Record {
 Id id{};
 std::uint64_t created=0,updated=0;
 startup_core::ReviewPlan plan{};
 Stage stage=Stage::Prepared;
 std::optional<startup_core::Snapshot> after;
 DWORD error=0;
 std::optional<FileIdentity> savedCopy,restoredCopy;
};
struct Ledger {std::uint64_t generation=0;std::vector<Record> records;};
struct Result {bool ok;DWORD code;const char* error;};
inline Result hash(const Bytes& bytes,Hash& output){if(bytes.size()>maxBytes)return {false,ERROR_FILE_TOO_LARGE,"Hash input too large"};BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE h=nullptr;Hash next{};NTSTATUS status=BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0);if(status>=0)status=BCryptCreateHash(alg,&h,nullptr,0,nullptr,0,0);if(status>=0&&!bytes.empty())status=BCryptHashData(h,const_cast<PUCHAR>(bytes.data()),static_cast<ULONG>(bytes.size()),0);if(status>=0)status=BCryptFinishHash(h,next.data(),static_cast<ULONG>(next.size()),0);if(h)BCryptDestroyHash(h);if(alg)BCryptCloseAlgorithmProvider(alg,0);if(status<0)return {false,static_cast<DWORD>(status),"SHA256 failed"};output=next;return {true,0,nullptr};}
namespace codec {
struct Invalid{};
struct Writer {Bytes data;void need(std::size_t n){if(n>maxBytes-data.size())throw Invalid{};}void u8(std::uint8_t n){need(1);data.push_back(n);}void number(std::uint64_t n,unsigned size){need(size);for(unsigned i=0;i<size;++i)data.push_back(static_cast<std::uint8_t>(n>>(8*i)));}void blob(const Bytes& b){if(b.size()>maxField)throw Invalid{};number(b.size(),4);need(b.size());data.insert(data.end(),b.begin(),b.end());}void text(const std::u16string& s){if(s.size()>maxText)throw Invalid{};number(s.size(),4);for(auto c:s)number(c,2);}template<std::size_t N>void fixed(const std::array<std::uint8_t,N>& b){need(N);data.insert(data.end(),b.begin(),b.end());}};
struct Reader {const Bytes& data;std::size_t at=0;void need(std::size_t n){if(at>data.size()||n>data.size()-at)throw Invalid{};}std::uint64_t number(unsigned size){need(size);std::uint64_t n=0;for(unsigned i=0;i<size;++i)n|=std::uint64_t(data[at++])<<(8*i);return n;}std::uint8_t u8(){return static_cast<std::uint8_t>(number(1));}bool boolean(){const auto n=u8();if(n>1)throw Invalid{};return n!=0;}Bytes blob(){const auto n=number(4);if(n>maxField)throw Invalid{};need(static_cast<std::size_t>(n));Bytes b(data.begin()+at,data.begin()+at+static_cast<std::size_t>(n));at+=static_cast<std::size_t>(n);return b;}std::u16string text(){const auto n=number(4);if(n>maxText)throw Invalid{};need(static_cast<std::size_t>(n)*2);std::u16string s;s.reserve(static_cast<std::size_t>(n));for(std::size_t i=0;i<n;++i)s.push_back(static_cast<char16_t>(number(2)));return s;}template<std::size_t N>std::array<std::uint8_t,N> fixed(){need(N);std::array<std::uint8_t,N> b{};std::copy_n(data.begin()+at,N,b.begin());at+=N;return b;}};
inline void identity(Writer& w,const startup_core::Identity& value){w.u8(static_cast<std::uint8_t>(value.index()));std::visit([&](const auto& id){using T=std::decay_t<decltype(id)>;w.text(id.machine);if constexpr(std::is_same_v<T,startup_core::RegistryId>){w.u8(static_cast<std::uint8_t>(id.hive));w.u8(static_cast<std::uint8_t>(id.view));w.text(id.key);w.text(id.name);}else if constexpr(std::is_same_v<T,startup_core::FolderId>){w.text(id.path);w.u8(id.common);w.number(id.volume,8);w.number(id.fileLow,8);w.number(id.fileHigh,8);}else if constexpr(std::is_same_v<T,startup_core::TaskId>)w.text(id.path);else w.text(id.key);},value);}
inline startup_core::Identity identity(Reader& r){const auto type=r.u8();auto machine=r.text();if(type==0){auto hive=r.u8(),view=r.u8();if(hive>1||view>1)throw Invalid{};auto key=r.text(),name=r.text();return startup_core::RegistryId{std::move(machine),std::move(key),std::move(name),static_cast<startup_core::Hive>(hive),static_cast<startup_core::View>(view)};}if(type==1){auto path=r.text();const bool common=r.boolean();const auto volume=r.number(8),low=r.number(8),high=r.number(8);return startup_core::FolderId{std::move(machine),std::move(path),common,volume,low,high};}if(type==2)return startup_core::TaskId{std::move(machine),r.text()};if(type==3)return startup_core::ServiceId{std::move(machine),r.text()};throw Invalid{};}
inline void raw(Writer& w,const startup_core::RawState& value){w.u8(static_cast<std::uint8_t>(value.index()));std::visit([&](const auto& state){using T=std::decay_t<decltype(state)>;if constexpr(std::is_same_v<T,startup_core::RegistryState>){w.u8(state.present);w.number(state.type,4);w.blob(state.bytes);}else if constexpr(std::is_same_v<T,startup_core::FolderState>){w.u8(state.active);w.blob(state.content);w.blob(state.restoreMetadata);w.u8(state.restoreScopeProved);}else if constexpr(std::is_same_v<T,startup_core::TaskState>){w.u8(state.present);w.u8(state.enabled);w.u8(state.canRestoreWithoutSecret);w.text(state.xml);w.text(state.principal);if(state.triggers.size()>maxTriggers)throw Invalid{};w.number(state.triggers.size(),4);for(const auto& trigger:state.triggers)w.text(trigger);}else{w.u8(static_cast<std::uint8_t>(state.start));w.u8(state.delayed);w.text(state.image);w.text(state.account);w.blob(state.configuration);}},value);}
inline startup_core::RawState raw(Reader& r){const auto type=r.u8();if(type==0){const bool present=r.boolean();const auto kind=static_cast<std::uint32_t>(r.number(4));return startup_core::RegistryState{present,kind,r.blob()};}if(type==1){const bool active=r.boolean();auto content=r.blob(),metadata=r.blob();return startup_core::FolderState{active,std::move(content),std::move(metadata),r.boolean()};}if(type==2){const bool present=r.boolean(),enabled=r.boolean(),restore=r.boolean();auto xml=r.text(),principal=r.text();const auto count=r.number(4);if(count>maxTriggers)throw Invalid{};std::vector<std::u16string> triggers;for(std::size_t i=0;i<count;++i)triggers.push_back(r.text());return startup_core::TaskState{present,enabled,restore,std::move(xml),std::move(principal),std::move(triggers)};}if(type==3){const auto start=r.u8();if(start>4)throw Invalid{};const bool delayed=r.boolean();auto image=r.text(),account=r.text();return startup_core::ServiceState{static_cast<startup_core::Start>(start),delayed,std::move(image),std::move(account),r.blob()};}throw Invalid{};}
inline void snapshot(Writer& w,const startup_core::Snapshot& s){identity(w,s.id);raw(w,s.raw);w.u8(static_cast<std::uint8_t>(s.state));w.fixed(s.revision);}
inline startup_core::Snapshot snapshot(Reader& r){auto id=identity(r);auto value=raw(r);const auto state=r.u8();if(state>static_cast<unsigned>(startup_core::State::Failed)||id.index()!=value.index())throw Invalid{};return {std::move(id),std::move(value),static_cast<startup_core::State>(state),r.fixed<32>()};}
inline bool validCopies(const Record& record){
 if(!record.savedCopy)return !record.restoredCopy;
 const auto* source=std::get_if<startup_core::FolderId>(&record.plan.expected.id);
 const auto& saved=*record.savedCopy;
 if(!source||!source->volume||(!source->fileLow&&!source->fileHigh)||
     !saved.volume||saved.volume==source->volume||saved.id==Id{})return false;
 if(record.plan.action!=startup_core::Action::Disable&&record.plan.action!=startup_core::Action::DeleteEntry)
  return false;
 if(!record.restoredCopy)return record.stage!=Stage::Undone;
 const auto& restored=*record.restoredCopy;
 Id original{};
 std::memcpy(original.data(),&source->fileLow,8);
 std::memcpy(original.data()+8,&source->fileHigh,8);
 return restored.volume==source->volume&&restored.id!=Id{}&&restored.id!=original&&
     (record.stage==Stage::UndoPrepared||record.stage==Stage::UndoUnverified||
      record.stage==Stage::UndoConflict||record.stage==Stage::Undone);
}
inline bool valid(const Record& r){using namespace startup_core;if(const auto id=std::get_if<RegistryId>(&r.plan.expected.id))if(static_cast<unsigned>(id->hive)>1||static_cast<unsigned>(id->view)>1)return false;if(r.after&&static_cast<unsigned>(r.after->state)>static_cast<unsigned>(State::Failed))return false;if(r.id==Id{}||r.created>r.updated||r.stage>Stage::Undone||!r.plan.requiresDurableRecovery)return false;Safety structural{State::Known};structural.ordinaryService=structural.verifiedNonMicrosoft=true;if(plan(r.plan.expected,r.plan.action,r.plan.intended,structural).decision!=Decision::Reviewable)return false;if(r.after&&(!(r.after->id==r.plan.expected.id)||r.after->raw.index()!=r.plan.intended.index()))return false;
 const bool observed=r.stage==Stage::AppliedVerified||r.stage==Stage::AppliedPartial||r.stage==Stage::UndoPrepared||r.stage==Stage::UndoUnverified||r.stage==Stage::UndoConflict||r.stage==Stage::Undone;if(observed&&(!r.after||r.after->state!=State::Known||r.after->raw==r.plan.expected.raw))return false;if(r.stage==Stage::AppliedVerified&&(!(r.after->raw==r.plan.intended)||r.error))return false;if((r.stage==Stage::Prepared||r.stage==Stage::NotApplied)&&r.after)return false;return validCopies(r);}
inline Bytes immutable(const Record& r){Writer w;w.fixed(r.id);w.number(r.created,8);snapshot(w,r.plan.expected);raw(w,r.plan.intended);w.u8(static_cast<std::uint8_t>(r.plan.action));w.u8(r.plan.requiresDurableRecovery);return w.data;}
inline Bytes payload(const Record& r){
 Writer w;w.blob(immutable(r));w.number(r.updated,8);w.u8(static_cast<std::uint8_t>(r.stage));
 w.u8(r.after.has_value());if(r.after)snapshot(w,*r.after);w.number(r.error,4);
 // Leave legacy records byte-identical. Older readers refuse a record with a copy extension.
 if(r.savedCopy){
  w.u8(1);w.number(r.savedCopy->volume,8);w.fixed(r.savedCopy->id);
  w.u8(r.restoredCopy.has_value());
  if(r.restoredCopy){w.number(r.restoredCopy->volume,8);w.fixed(r.restoredCopy->id);}
 }
 return w.data;
}
inline Record record(const Bytes& data){
 Reader r{data};auto immutableBytes=r.blob();Reader input{immutableBytes};Record value;
 value.id=input.fixed<16>();value.created=input.number(8);value.plan.expected=snapshot(input);
 value.plan.intended=raw(input);const auto action=input.u8();if(action>3)throw Invalid{};
 value.plan.action=static_cast<startup_core::Action>(action);value.plan.requiresDurableRecovery=input.boolean();
 if(input.at!=immutableBytes.size())throw Invalid{};
 value.updated=r.number(8);value.stage=static_cast<Stage>(r.u8());
 if(r.boolean())value.after=snapshot(r);
 value.error=static_cast<DWORD>(r.number(4));
 if(r.at!=data.size()){
  if(r.u8()!=1)throw Invalid{};
  value.savedCopy=FileIdentity{r.number(8),r.fixed<16>()};
  if(r.boolean())value.restoredCopy=FileIdentity{r.number(8),r.fixed<16>()};
 }
 if(r.at!=data.size()||!valid(value))throw Invalid{};
 return value;
}
}
inline Result encode(const Ledger& ledger,Bytes& output){try{if(ledger.records.size()>maxRecords||(!ledger.records.empty()&&!ledger.generation))throw codec::Invalid{};codec::Writer w;const std::array<std::uint8_t,8> magic{'W','M','S','R','E','C',0,1};w.fixed(magic);w.number(1,2);w.number(0,2);w.number(ledger.generation,8);w.number(ledger.records.size(),4);std::set<Id> ids;for(const auto& record:ledger.records){if(!codec::valid(record)||!ids.insert(record.id).second)throw codec::Invalid{};auto payload=codec::payload(record);Hash digest{};auto result=hash(payload,digest);if(!result.ok)return result;w.blob(payload);w.fixed(digest);}Hash digest{};auto result=hash(w.data,digest);if(!result.ok)return result;w.fixed(digest);output=std::move(w.data);return {true,0,nullptr};}catch(const std::bad_alloc&){return {false,ERROR_NOT_ENOUGH_MEMORY,"Insufficient memory"};}catch(...){return {false,ERROR_INVALID_DATA,"Invalid or oversized recovery ledger"};}}
inline Result decode(const Bytes& bytes,Ledger& output){try{if(bytes.size()<56||bytes.size()>maxBytes)throw codec::Invalid{};Bytes body(bytes.begin(),bytes.end()-32);Hash digest{};auto result=hash(body,digest);if(!result.ok)return result;if(!std::equal(digest.begin(),digest.end(),bytes.end()-32))throw codec::Invalid{};codec::Reader r{body};const std::array<std::uint8_t,8> magic{'W','M','S','R','E','C',0,1};if(r.fixed<8>()!=magic||r.number(2)!=1||r.number(2)!=0)throw codec::Invalid{};Ledger next;next.generation=r.number(8);const auto count=r.number(4);if(count>maxRecords||(count&&!next.generation))throw codec::Invalid{};std::set<Id> ids;for(std::size_t i=0;i<count;++i){auto data=r.blob();const auto expected=r.fixed<32>();result=hash(data,digest);if(!result.ok)return result;if(digest!=expected)throw codec::Invalid{};auto record=codec::record(data);if(!ids.insert(record.id).second)throw codec::Invalid{};next.records.push_back(std::move(record));}if(r.at!=body.size())throw codec::Invalid{};output=std::move(next);return {true,0,nullptr};}catch(const std::bad_alloc&){return {false,ERROR_NOT_ENOUGH_MEMORY,"Insufficient memory"};}catch(...){return {false,ERROR_INVALID_DATA,"Corrupt, truncated or unsupported recovery ledger"};}}
// Compare exact provider snapshots. Never replay an action during reconciliation.
inline bool undoStage(Stage stage){return stage==Stage::UndoPrepared||stage==Stage::UndoUnverified||stage==Stage::UndoConflict||stage==Stage::Undone;}
inline Stage reconcile(const Record& record,const startup_core::Snapshot& observed){using namespace startup_core;const auto conflict=undoStage(record.stage)?Stage::UndoConflict:Stage::Conflict;if(observed.state!=State::Known||!(observed.id==record.plan.expected.id))return conflict;const bool before=sameSnapshot(observed,record.plan.expected);if(record.stage==Stage::NotApplied)return before?Stage::NotApplied:Stage::Conflict;if(record.stage==Stage::Undone)return before?Stage::Undone:Stage::UndoConflict;if(before)return undoStage(record.stage)?Stage::Undone:(record.stage==Stage::Prepared||record.stage==Stage::ChangedUnverified||record.stage==Stage::Conflict?Stage::NotApplied:Stage::Conflict);if(record.after?sameSnapshot(observed,*record.after):observed.raw==record.plan.intended)return observed.raw==record.plan.intended?Stage::AppliedVerified:Stage::AppliedPartial;return conflict;}
inline bool transition(Stage before,Stage after){if(before==after)return true;switch(before){case Stage::Prepared:case Stage::ChangedUnverified:case Stage::Conflict:return after==Stage::NotApplied||after==Stage::AppliedVerified||after==Stage::AppliedPartial||after==Stage::ChangedUnverified||after==Stage::Conflict;case Stage::AppliedVerified:case Stage::AppliedPartial:return after==Stage::UndoPrepared||after==Stage::Conflict;case Stage::UndoPrepared:case Stage::UndoUnverified:case Stage::UndoConflict:return after==Stage::Undone||after==Stage::AppliedVerified||after==Stage::AppliedPartial||after==Stage::UndoUnverified||after==Stage::UndoConflict;default:return false;}}
}
