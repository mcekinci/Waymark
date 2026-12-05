#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include "startup_sources.hpp"
#include "../ui/window.hpp"
int main(){startup_sources::Readers readers;readers.registry=startup_registry::enumerate;readers.folders=startup_folders::enumerate;startup_ui::Hooks hooks;hooks.inventory=[readers](const std::shared_ptr<startup_ui::Operation>& op){return startup_sources::read(readers,op);};startup_ui::Window window;return hooks.inventory?0:1;}
