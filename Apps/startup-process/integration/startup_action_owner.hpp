#pragma once
#include "startup_sources.hpp"
#include "startup_store_owner.hpp"
#include <mutex>
#include "../image-metadata/image_metadata.hpp"
namespace startup_owner {
enum class InspectionKind {Inventory,Image};
struct Inspection {startup_core::Safety safety;std::shared_ptr<image_metadata::Lease> image,serviceHost;std::optional<image_metadata::Facts> facts;std::wstring detail,sensitive;std::optional<startup_core::Snapshot> reviewSource;std::optional<startup_recovery::Id> reviewRecord;Inspection()=default;Inspection(startup_core::Safety value):safety(value){}};
using Inspect=std::function<Inspection(const startup_core::Snapshot&,InspectionKind,const startup_registry::Cancel&)>;
using Resolve=std::function<startup_recovery::Result(Scope,startup_registry_actions::Context&)>;
struct Actions {decltype(&startup_registry_actions::apply) apply=startup_registry_actions::apply;decltype(&startup_registry_actions::undo) undo=startup_registry_actions::undo;decltype(&startup_registry_actions::reconcile) reconcile=startup_registry_actions::reconcile;decltype(&startup_registry_actions::add) add=startup_registry_actions::add;};
class Coordinator {
 struct ScopeReview {startup_registry_actions::Context context;std::shared_ptr<const startup_recovery::StoreSnapshot> store;std::optional<startup_recovery::FileIdentity> missing;bool checked=false;};
 struct Frame {std::uint64_t id=0;std::array<ScopeReview,2> scopes;std::map<std::string,startup_ui::Entry> entries;std::map<std::string,startup_recovery::Id> disabled;std::set<std::string> authority;startup_ui::Inventory inventory;std::map<std::string,Inspection> images;std::map<std::pair<std::uint64_t,startup_recovery::Id>,Inspection> recoveryImages;};
 startup_sources::Readers readers_;Inspect inspect_;Resolve resolve_;Actions actions_;std::mutex mutex_;std::uint64_t generation_=0;std::shared_ptr<const Frame> frame_;
 startup_recovery::Result store(const ScopeReview&,startup_recovery::StoreSnapshot&);
 startup_ui::Result change(const std::shared_ptr<const Frame>&,const startup_core::ReviewPlan*,const startup_ui::Recovery*,const std::shared_ptr<startup_ui::Operation>&);
 startup_ui::Result changeFolder(const Frame&,const startup_core::ReviewPlan*,const startup_ui::Recovery*,bool recheck,const std::shared_ptr<startup_ui::Operation>&);
 startup_ui::Result changeTask(const Frame&,const startup_core::ReviewPlan*,const startup_ui::Recovery*,bool recheck,const std::shared_ptr<startup_ui::Operation>&);
 startup_ui::Result changeService(const Frame&,const startup_core::ReviewPlan*,const startup_ui::Recovery*,bool recheck,const std::shared_ptr<startup_ui::Operation>&);
public:
 Coordinator(startup_sources::Readers readers,Inspect inspect={},Resolve resolver=startup_owner::resolve,Actions actions={}):readers_(std::move(readers)),inspect_(std::move(inspect)),resolve_(std::move(resolver)),actions_(actions){}
 startup_ui::Inventory read(const std::shared_ptr<startup_ui::Operation>&);
 startup_ui::Inventory inspect(const startup_ui::Selection&,const std::shared_ptr<startup_ui::Operation>&);
 startup_ui::Result apply(const startup_core::ReviewPlan&,std::uint64_t review,const std::shared_ptr<startup_ui::Operation>&);
 startup_ui::Result reconcile(const startup_ui::Recovery&,const std::shared_ptr<startup_ui::Operation>&);
 startup_ui::Result undo(const startup_ui::Recovery&,const std::shared_ptr<startup_ui::Operation>&);
 // Adds one Run value for this user or all users, with the same recovery record as every other change.
 startup_ui::Result add(const startup_ui::NewItem&,const std::shared_ptr<startup_ui::Operation>&);
};
}
