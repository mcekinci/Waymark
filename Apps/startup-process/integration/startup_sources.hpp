#pragma once
#include "../registry/startup_registry.hpp"
#include "../folders/startup_folders.hpp"
#include "../tasks/startup_tasks.hpp"
#include "../services/startup_services.hpp"
#include "../ui/controller.hpp"
#include "../image-metadata/image_metadata.hpp"
#include "startup_history.hpp"
#include <stdexcept>
namespace startup_sources {
struct Readers {
 std::function<startup_registry::Result(startup_registry::Source,const startup_registry::Cancel&)> registry;
 std::function<startup_folders::Result(startup_folders::Scope,const startup_folders::Cancel&)> folders;
 std::function<startup_tasks::Result(const startup_tasks::Cancel&)> tasks;
 std::function<startup_services::Result(const startup_services::Cancel&)> services;
 std::function<History(const startup_registry::Cancel&)> history;
 std::function<History(const startup_registry::Cancel&)> machineHistory;
};
bool sharedView(startup_core::Hive);
startup_ui::Inventory read(const Readers&,const std::shared_ptr<startup_ui::Operation>&,bool keepRegistryAliases=false);
void fillPublishers(startup_ui::Inventory&,const startup_registry::Cancel&,
                    const std::function<image_metadata::Facts(const std::wstring&)>& lookup={});
}
