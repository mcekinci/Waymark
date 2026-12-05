#pragma once
#include "controller.hpp"
namespace processes_ui {
PaneData nativeDetails(Identity,Pane,const std::shared_ptr<Operation>&);
SearchResult nativeSearch(const std::vector<process_provider::Entry>&,bool,SearchScope,const std::wstring&,
    const std::shared_ptr<Operation>&);
}
