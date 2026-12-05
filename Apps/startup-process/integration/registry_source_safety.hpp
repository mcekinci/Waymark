#pragma once
#include "startup_store_owner.hpp"
namespace startup_owner {
inline startup_core::Safety registryEntrySafety(const startup_core::Snapshot& snapshot){using namespace startup_core;Safety out;const auto id=std::get_if<RegistryId>(&snapshot.id);const auto raw=std::get_if<RegistryState>(&snapshot.raw);if(!id||!raw||snapshot.state!=State::Known||static_cast<unsigned>(id->hive)>1||static_cast<unsigned>(id->view)>1||id->name.size()>startup_registry::maxNameChars||id->name.find(u'\0')!=id->name.npos||raw->bytes.size()>startup_registry::maxValueBytes||(raw->type!=REG_SZ&&raw->type!=REG_EXPAND_SZ))return out;if(id->key!=u"Software\\Microsoft\\Windows\\CurrentVersion\\Run"&&id->key!=u"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce")return out;
 // This source is a registry entry, not an image/process; the backend binds its key and recovery scope.
 out.assessment=State::Known;return out;}
}
