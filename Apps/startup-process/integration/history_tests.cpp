#include "startup_history.hpp"
#include <cassert>
#include <iostream>
int main(){using namespace startup_sources;using namespace startup_recovery;using startup_core::State;
 History history;history.state=State::Known;history.policy.machine=u"fixture-machine";history.ledger.generation=42;
 startup_ui::Inventory inventory;inventory.sources.push_back({16,L"Recovery history",L"Not read",State::Pending,4,0});
 appendHistory(inventory,history);assert(inventory.sources[0].state==State::Empty&&inventory.recovery.empty());
 for(unsigned stage=0;stage<=unsigned(Stage::Undone);++stage){Record r;r.id[15]=static_cast<BYTE>(stage+1);r.created=100;r.updated=200;r.stage=static_cast<Stage>(stage);
  r.plan.expected={startup_core::RegistryId{history.policy.machine,u"Software\\Microsoft\\Windows\\CurrentVersion\\Run",u"!fixture",startup_core::Hive::User,startup_core::View::Native32},startup_core::RegistryState{true,REG_SZ,{65,0,0,0}},State::Known,{}};
  r.plan.intended=r.plan.expected.raw;std::get<startup_core::RegistryState>(r.plan.intended).present=false;r.plan.action=startup_core::Action::Disable;
  if(stage==unsigned(Stage::AppliedVerified)||stage==unsigned(Stage::AppliedPartial)||undoStage(r.stage)){r.after=r.plan.expected;r.after->raw=r.plan.intended;if(r.stage==Stage::AppliedPartial)std::get<startup_core::RegistryState>(r.after->raw).bytes.push_back(9);}
  assert(codec::valid(r));history.ledger.records.push_back(r);
 }
 appendHistory(inventory,history);assert(inventory.sources[0].state==State::Known&&inventory.recovery.size()==10);
 assert(inventory.recovery[0].state==startup_ui::RecoveryState::Incomplete);
 assert(inventory.recovery[1].state==startup_ui::RecoveryState::NotApplied);
 assert(inventory.recovery[2].state==startup_ui::RecoveryState::Available);
 assert(inventory.recovery[3].state==startup_ui::RecoveryState::Available);
 assert(inventory.recovery[5].state==startup_ui::RecoveryState::Conflicting);
 assert(inventory.recovery[8].state==startup_ui::RecoveryState::Conflicting);
 assert(inventory.recovery[9].state==startup_ui::RecoveryState::Restored);
 assert(inventory.recovery[2].token==history.ledger.records[2].id&&inventory.recovery[2].revision==42);
 assert(inventory.recovery[2].before.find(L"65")==std::wstring::npos&&inventory.recovery[2].before.find(L"41 00")!=std::wstring::npos);
 assert(startup_ui::hexBytes(startup_core::Bytes(5,0x41),2)==L"41 41 ... (3 more bytes)"&&startup_ui::hexBytes(startup_core::Bytes(2,0x41),2)==L"41 41"); // history previews stop after the cap
 auto prepared=startup_ui::prepare(inventory);auto keys=prepared->keys[2];std::reverse(history.ledger.records.begin(),history.ledger.records.end());appendHistory(inventory,history);prepared=startup_ui::prepare(inventory);std::reverse(keys.begin(),keys.end());assert(keys==prepared->keys[2]);
 auto machineHistory=history;machineHistory.policy.scope=Scope::Machine;for(auto& record:machineHistory.ledger.records){std::get<startup_core::RegistryId>(record.plan.expected.id).hive=startup_core::Hive::Machine;if(record.after)std::get<startup_core::RegistryId>(record.after->id).hive=startup_core::Hive::Machine;}appendHistory(inventory,machineHistory,17,L"Machine recovery history");prepared=startup_ui::prepare(inventory);assert(inventory.recovery.size()==20&&prepared->keys[2].size()==20);appendHistory(inventory,History{},17,L"Machine recovery history");assert(inventory.recovery.size()==10);
 history.state=State::Denied;history.error=ERROR_ACCESS_DENIED;appendHistory(inventory,history);assert(inventory.recovery.empty()&&inventory.sources[0].state==State::Denied&&inventory.sources[0].error==5);
 history.state=State::Known;history.error=0;history.ledger.records.back().plan.expected.id=startup_core::RegistryId{u"another-machine",u"Software\\Microsoft\\Windows\\CurrentVersion\\Run",u"foreign",startup_core::Hive::User,startup_core::View::Native32};appendHistory(inventory,history);assert(inventory.recovery.empty()&&inventory.sources[0].state==State::Failed);
 std::cout<<"PASS Startup durable-history state mapping, exact128-bit identities, reorder stability and foreign/denied refusal; synthetic ledger only\n";
}
