#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>
namespace process_core {
struct Identity { std::uint32_t pid=0; std::uint64_t creation=0;
 friend bool operator==(const Identity&a,const Identity&b){return a.pid==b.pid&&a.creation==b.creation;}
 friend bool operator<(const Identity&a,const Identity&b){return std::tie(a.pid,a.creation)<std::tie(b.pid,b.creation);} };
struct ThreadIdentity { Identity owner; std::uint32_t tid=0; std::uint64_t creation=0;
 friend bool operator==(const ThreadIdentity&a,const ThreadIdentity&b){return a.owner==b.owner&&a.tid==b.tid&&a.creation==b.creation;} };
enum class Knowledge { Known, Pending, Denied, Unsupported, Stale, Failed };
struct Safety { Knowledge assessment=Knowledge::Pending; bool self=false,owned=false,critical=false,protectedTarget=false; };
enum class ActionDecision { NeedsConfirmation, Refused };
// The preserved prompt preference is data, not an opt-out from confirmation.
inline ActionDecision endPolicy(const Safety&s,bool){return s.assessment==Knowledge::Known&&!s.self&&!s.owned&&!s.critical&&!s.protectedTarget?ActionDecision::NeedsConfirmation:ActionDecision::Refused;}
inline bool sameTarget(const Identity&a,const Identity&b){return a==b;}
inline bool sameTarget(const ThreadIdentity&a,const ThreadIdentity&b){return a==b;}
enum class SampleState { Valid, Initial, IdentityChanged, TopologyChanged, InvalidTopology, InvalidInterval, CounterRegression, Inconsistent };
struct CpuSample { Identity id; std::uint64_t monotonic100ns=0,kernel100ns=0,user100ns=0,topology=0; std::uint32_t logicalProcessors=0; bool wholeMachine=false; };
struct CpuResult { SampleState state=SampleState::Initial; std::optional<double> percent; };
inline std::optional<std::uint64_t> delta(std::uint64_t before,std::uint64_t after){if(after<before)return {};return after-before;}
inline CpuResult cpu(const CpuSample& before,const CpuSample& after){
 if(!sameTarget(before.id,after.id))return {SampleState::IdentityChanged,{}};
 if(!before.wholeMachine||!after.wholeMachine||!before.logicalProcessors||!after.logicalProcessors)return {SampleState::InvalidTopology,{}};
 if(before.topology!=after.topology||before.logicalProcessors!=after.logicalProcessors)return {SampleState::TopologyChanged,{}};
 if(after.monotonic100ns<=before.monotonic100ns)return {SampleState::InvalidInterval,{}};
 const auto kernel=delta(before.kernel100ns,after.kernel100ns),user=delta(before.user100ns,after.user100ns);
 if(!kernel||!user)return {SampleState::CounterRegression,{}};
 const auto elapsed=after.monotonic100ns-before.monotonic100ns;
 const auto kernelWhole=*kernel/elapsed,userWhole=*user/elapsed;
 const auto count=after.logicalProcessors;
 if(kernelWhole>count||userWhole>count)return {SampleState::Inconsistent,{}};
 // Each quotient is now <= UINT32_MAX, so their sum fits 33 bits. Remainders
 // are compared by subtraction: neither raw-counter sums nor N*elapsed nor
 // floating rounding may hide even a one-tick over-capacity sample.
 const auto whole=kernelWhole+userWhole;
 const auto kernelRemainder=*kernel%elapsed,userRemainder=*user%elapsed;
 if(whole>count||(whole==count&&(kernelRemainder||userRemainder))||
    (whole+1==count&&kernelRemainder>elapsed-userRemainder))return {SampleState::Inconsistent,{}};
 // Subtract before converting, and never add/multiply uint64 counters: both
 // can overflow even when the final ratio is well-defined.
 const long double capacity=static_cast<long double>(elapsed)*count;
 const long double used=static_cast<long double>(*kernel)+static_cast<long double>(*user);
 return {SampleState::Valid,static_cast<double>(100.0L*used/capacity)};
}
class Baseline { std::optional<CpuSample> previous_;public:
 CpuResult observe(const CpuSample& sample){const auto result=previous_?cpu(*previous_,sample):CpuResult{};previous_=sample;return result;}
 void reset(){previous_.reset();}
};
struct Work { std::uint64_t comparisons=0,visits=0; };
struct Exit { Identity id; std::uint64_t observedAt=0; };
struct Update { bool accepted=false; std::vector<Identity> created,exited; Work work; };
class History { std::vector<Identity> current_;std::deque<Exit> exited_;std::size_t limit_;std::uint64_t retention_,lastTime_=0;bool haveTime_=false;public:
 History(std::size_t limit=10000,std::uint64_t retention=900000):limit_(limit),retention_(retention){}
 Update update(const std::vector<Identity>& identities,std::uint64_t now,bool complete){
  Update result;
  if(haveTime_&&now<lastTime_)return result;
  struct Less {std::uint64_t* count;bool operator()(const Identity&a,const Identity&b)const{++*count;return a<b;}};
  std::map<Identity,bool,Less> next(Less{&result.work.comparisons}),previous(Less{&result.work.comparisons});
  for(const auto& id:identities){++result.work.visits;
   const auto at=next.lower_bound({id.pid,0});
   // One capture cannot strongly identify two live incarnations of one PID.
   // Reject the entire capture without changing history, even if partial.
   if(at!=next.end()&&at->first.pid==id.pid)return result;
   next.emplace_hint(at,id,true);
  }
  std::vector<Exit> exits;
  for(const auto& id:current_){++result.work.visits;previous.emplace(id,true);
   const auto observed=next.lower_bound({id.pid,0});
   const bool pidObserved=observed!=next.end()&&observed->first.pid==id.pid;
   if(pidObserved&&sameTarget(observed->first,id))continue;
   // A strong replacement identity proves this incarnation is gone even in
   // a partial capture. Mere absence from a partial capture proves nothing.
   if(complete||pidObserved){result.exited.push_back(id);exits.push_back({id,now});}
   else next.emplace_hint(observed,id,true);
  }
  for(const auto& id:identities){++result.work.visits;if(previous.find(id)==previous.end())result.created.push_back(id);}
  std::vector<Identity> current;current.reserve(next.size());for(const auto& pair:next){++result.work.visits;current.push_back(pair.first);}
  // Stage every allocating update before committing, so an allocation failure
  // cannot partially alter the visible model.
  auto past=exited_;for(const auto& item:exits)past.push_back(item);
  while(!past.empty()&&(past.size()>limit_||now-past.front().observedAt>=retention_))past.pop_front();
  current_.swap(current);exited_.swap(past);lastTime_=now;haveTime_=true;result.accepted=true;return result;
 }
 const std::vector<Identity>& current()const{return current_;} const std::deque<Exit>& exited()const{return exited_;}
};
struct Row { Identity id; std::u16string name,path,user,signer; Knowledge signerState=Knowledge::Pending; };
enum class Field { Name, Path, User, Signer };
enum class Mode { Include, Exclude, Highlight };
struct Rule { Field field=Field::Name; Mode mode=Mode::Include; std::u16string text; };
struct FilterResult { std::vector<std::size_t> rows,highlighted; Work work; };
// Literal ordinal UTF16 matching. The UI must label this case-sensitive mode;
// locale/case normalization is not silently guessed in this window-free core.
inline FilterResult filter(const std::vector<Row>& rows,const std::vector<Rule>& rules){
 FilterResult result;
 for(std::size_t index=0;index<rows.size();++index){
  ++result.work.visits;const auto& row=rows[index];bool include[4]{},matched[4]{};bool excluded=false,highlighted=false;
  for(const auto& rule:rules){++result.work.comparisons;const std::u16string* value=nullptr;std::size_t field=0;
   switch(rule.field){case Field::Name:value=&row.name;field=0;break;case Field::Path:value=&row.path;field=1;break;case Field::User:value=&row.user;field=2;break;case Field::Signer:if(row.signerState==Knowledge::Known)value=&row.signer;field=3;break;default:continue;}
   const bool hit=value&&value->find(rule.text)!=std::u16string::npos;
   if(rule.mode==Mode::Include){include[field]=true;matched[field]=matched[field]||hit;}
   else if(rule.mode==Mode::Exclude)excluded=excluded||hit;
   else if(rule.mode==Mode::Highlight)highlighted=highlighted||hit;
  }
  bool visible=!excluded;for(std::size_t field=0;field<4;++field)if(include[field]&&!matched[field])visible=false;
  if(visible){result.rows.push_back(index);if(highlighted)result.highlighted.push_back(index);}
 }
 return result;
}
}
