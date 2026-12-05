#pragma once
#include "startup_action_owner.hpp"
#include "profile_expansion.hpp"
#include "../image-metadata/command_image.hpp"
namespace startup_owner {
using image_metadata::CommandImage;
using image_metadata::literalCommandImage;
using ExpandProfile=std::function<Expansion(const startup_core::RegistryId&,const std::wstring&)>;
CommandImage commandImage(const startup_core::Snapshot&,const ExpandProfile& expand={});
Inspection nativeInspection(const startup_core::Snapshot&,InspectionKind,const startup_registry::Cancel&);
}
