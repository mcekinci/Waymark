#pragma once
#include <string>
inline std::wstring WindowsDisplayName(const std::wstring& product,std::wstring edition,int build){
 if(product.find(L"Windows")==std::wstring::npos || product.find(L"Server")!=std::wstring::npos || edition.find(L"Server")!=std::wstring::npos || build<10240)return product;
 if(edition==L"Core")edition=L"Home";else if(edition==L"CoreSingleLanguage")edition=L"Home Single Language";else if(edition==L"Professional")edition=L"Pro";else if(edition==L"ProfessionalWorkstation")edition=L"Pro for Workstations";
 return std::wstring(build>=22000?L"Windows 11":L"Windows 10")+(edition.empty()?L"":L" "+edition);
}
