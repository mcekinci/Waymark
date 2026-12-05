#include "../src/recovery_applicability.hpp"
#include <cassert>
#include <iostream>
#pragma comment(lib,"advapi32.lib")
int main(){
 recovery_metadata::DirectoryIdentity original{L"Volume-A",123,456},clone{L"Volume-B",123,456},aliasId{L"volume-a",123,456};
 assert(!recovery_metadata::SameDirectoryIdentity(original,clone)&&recovery_metadata::SameDirectoryIdentity(original,aliasId));
 wchar_t windows[32768]{};UINT n=GetWindowsDirectoryW(windows,32768);assert(n&&n<32768);
 auto live=recovery_metadata::ReadSourceFacts(windows);
 assert(live.known&&!live.edition.empty()&&!live.type.empty()&&!live.languages.empty());
 wchar_t edition[512]{};DWORD bytes=sizeof(edition);HKEY native=nullptr;
 assert(RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SOFTWARE",0,KEY_READ|KEY_WOW64_64KEY,&native)==ERROR_SUCCESS);
 assert(RegGetValueW(native,L"Microsoft\\Windows NT\\CurrentVersion",L"EditionID",RRF_RT_REG_SZ,nullptr,edition,&bytes)==ERROR_SUCCESS);RegCloseKey(native);
 assert(live.edition==edition);
 auto alias=recovery_metadata::ReadSourceFacts(std::wstring(windows)+L"\\System32\\..");
 assert(alias.known&&alias.edition==live.edition&&alias.type==live.type&&alias.revision==live.revision&&alias.languages==live.languages);
 assert(!recovery_metadata::ReadSourceFacts(std::wstring(windows)+L"\\Waymark-Missing-Source-Fixture").known);
 std::cout<<"PASS: running-source metadata and directory alias use read-only live keys; missing source remains unknown. No hive mounted and no servicing tool launched.\n";
}
