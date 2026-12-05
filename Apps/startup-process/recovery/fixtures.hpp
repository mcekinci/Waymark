#pragma once
#include "recovery_codec.hpp"
inline startup_recovery::Record registryRecord(unsigned n=1){using namespace startup_core;Snapshot s{RegistryId{u"fixture",u"Software\\Microsoft\\Windows\\CurrentVersion\\Run",u"!*entry",Hive::User,View::Native64},RegistryState{true,2,{65,0,0,0,255}},State::Known,{}};auto intended=std::get<RegistryState>(s.raw);intended.present=false;startup_recovery::Record r;r.id[0]=static_cast<std::uint8_t>(n);r.created=r.updated=10;r.plan={s,intended,Action::Disable,true};return r;}
