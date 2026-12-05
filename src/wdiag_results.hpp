#pragma once
#include "face_original_diagnostics_xml.hpp"
#include <algorithm>
#include <cwchar>

namespace wdiag {
inline bool optionalTemperature(const face::Profile& profile,const face::TestFinding& finding){
 using face::ProfileId;
 if(profile.id!=ProfileId::BurnHour&&profile.id!=ProfileId::Burn4Hours&&profile.id!=ProfileId::Burn8Hours)return false;
 return _wcsicmp(finding.component.c_str(),L"Burn-in")==0&&_wcsicmp(finding.name.c_str(),L"Temperature")==0&&
  std::none_of(profile.expectedNativeNames.begin(),profile.expectedNativeNames.end(),[](const auto& name){return _wcsicmp(name.c_str(),L"Temperature")==0;});
}
}
