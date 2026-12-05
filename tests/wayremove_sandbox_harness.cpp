// Windows Sandbox only: drives WayRemove's live code on a made-up program that guest-wayremove.ps1 installed.
// Uninstall -> leftover scan -> delete (all offered items ticked) -> check gone -> restore from history -> check back.
// Never run on a real PC: it uninstalls and deletes. It refuses to run unless the guest marker file exists.
#define NOMINMAX
#include "../src/wayremove_live.hpp"
#include <propkey.h>
#include <cstdio>
#include <fstream>
static FILE* out=nullptr;static int failures=0;
static void line(const std::wstring& s){fwprintf(out,L"%ls\n",s.c_str());fflush(out);}
static void check(bool ok,const wchar_t* what){line(std::wstring(ok?L"PASS: ":L"FAIL: ")+what);if(!ok)++failures;}
static bool exists(const std::wstring& p){return GetFileAttributesW(p.c_str())!=INVALID_FILE_ATTRIBUTES;}
static bool keyExists(HKEY root,const wchar_t* path,REGSAM view=0){HKEY k=nullptr;const bool ok=RegOpenKeyExW(root,path,0,KEY_READ|view,&k)==ERROR_SUCCESS;if(k)RegCloseKey(k);return ok;}
static bool runValue(){HKEY k=nullptr;if(RegOpenKeyExW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",0,KEY_READ,&k)!=ERROR_SUCCESS)return false;const bool ok=RegQueryValueExW(k,L"TestWidget",nullptr,nullptr,nullptr,nullptr)==ERROR_SUCCESS;RegCloseKey(k);return ok;}
static std::wstring env(const wchar_t* n){wchar_t b[MAX_PATH]{};GetEnvironmentVariableW(n,b,MAX_PATH);return b;}
struct State {bool folder,data,hklm,hkcu,appData,programData,run,shortcut,other;};
static State look(const std::wstring& pf){
 return {exists(pf+L"\\Waymark Test Co\\Test Widget"),exists(pf+L"\\Waymark Test Co\\Test Widget\\data.txt"),
  keyExists(HKEY_LOCAL_MACHINE,L"Software\\Waymark Test Co\\Test Widget",KEY_WOW64_64KEY),keyExists(HKEY_CURRENT_USER,L"Software\\Waymark Test Co\\Test Widget"),
  exists(env(L"APPDATA")+L"\\Waymark Test Co\\Test Widget\\settings.ini"),exists(env(L"ProgramData")+L"\\Waymark Test Co\\Test Widget\\cache.bin"),
  runValue(),exists(env(L"PUBLIC")+L"\\Desktop\\Test Widget.lnk"),exists(pf+L"\\Waymark Test Co\\Other Product\\other.txt")};
}
static void show(const wchar_t* when,const State& s){wchar_t b[400];swprintf_s(b,L"%ls: folder=%d data=%d hklm=%d hkcu=%d appdata=%d programdata=%d run=%d shortcut=%d other=%d",when,s.folder,s.data,s.hklm,s.hkcu,s.appData,s.programData,s.run,s.shortcut,s.other);line(b);}

static void dumpRecycleBin() {
    using namespace wayremove_journal::detail;
    ComPtr<IEnumShellItems> contents;
    HRESULT status = recycleContents(contents);
    line(L"Recycle Bin contents after restore failure:");
    if (status != S_OK || !contents) {
        line(L"  Could not enumerate the Recycle Bin (HRESULT " + std::to_wstring(status) + L").");
        return;
    }
    const PROPERTYKEY deletedFrom{FMTID_Displaced, PID_DISPLACED_FROM};
    ComPtr<IShellItem> item;
    unsigned count = 0;
    while ((status = contents->Next(1, item.ReleaseAndGetAddressOf(), nullptr)) == S_OK && item) {
        ++count;
        auto name = shellName(item.Get(), SIGDN_NORMALDISPLAY);
        const auto parsing = shellName(item.Get(), SIGDN_DESKTOPABSOLUTEPARSING);
        ComPtr<IShellItem2> properties;
        PWSTR parent = nullptr;
        PWSTR extension = nullptr;
        if (SUCCEEDED(item.As(&properties))) {
            properties->GetString(deletedFrom, &parent);
            properties->GetString(PKEY_FileExtension, &extension);
        }
        if (extension && !name.empty()) {
            const std::wstring suffix(extension);
            if (suffix.size() > name.size() || !equal(name.substr(name.size() - suffix.size()), suffix))
                name += suffix;
        }
        const auto original = parent && *parent ? (std::filesystem::path(parent) / name).wstring() : L"<unavailable>";
        line(L"  name=" + name + L" original=" + original + L" parsing=" + parsing);
        CoTaskMemFree(extension);
        CoTaskMemFree(parent);
    }
    if (FAILED(status)) line(L"  Enumeration failed (HRESULT " + std::to_wstring(status) + L").");
    else if (!count) line(L"  (empty)");
}

int wmain(int argc,wchar_t** argv){
 if(argc<2)return 2;out=_wfopen(argv[1],L"w, ccs=UTF-8");if(!out)return 3;
 if(!exists(L"C:\\WaymarkInput\\sandbox-guest.txt")||_wcsicmp(env(L"USERNAME").c_str(),L"WDAGUtilityAccount")){line(L"Refused: not the Waymark Sandbox guest.");fclose(out);return 4;}
 CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
 const auto pf=env(L"ProgramW6432").empty()?env(L"ProgramFiles"):env(L"ProgramW6432");
 show(L"Installed",look(pf));
 auto inventory=wayremove_live::programs();const wayremove::Program* target=nullptr;bool otherListed=false;
 for(const auto& p:inventory){if(p.name==L"Waymark Test Widget")target=&p;if(p.name==L"Waymark Other Product")otherListed=true;}
 check(target!=nullptr,L"the test program is in the inventory");check(otherListed,L"the other product of the same publisher is in the inventory");
 if(!target){fclose(out);return 1;}
 const auto program=*target;line(L"Publisher="+program.publisher+L" Version="+program.version+L" Location="+program.location+L" Quiet="+program.quietUninstall);
 const auto cmd=wayremove_live::command(program,true);line(L"Command: "+cmd.executable+L" "+cmd.arguments);
 check(wayremove_live::available(cmd),L"the uninstall command is available");
 bool completed=false;const auto ran=wayremove_live::runUninstaller(cmd,completed);line(L"Uninstaller: "+ran);check(completed,L"the uninstaller completed and WayRemove waited for it");
 show(L"After uninstaller",look(pf));
 const auto matches=wayremove_live::scan({program},wayremove_live::programs());
 bool publisherRoot=false,otherFolder=false,installChecked=false;
 for(const auto& m:matches){line(std::wstring(m.checked?L"  [x] ":L"  [ ] ")+m.item.path+L"  <- "+m.reason);const auto p=wayremove::lower(m.item.path);
  if(p==wayremove::lower(program.location))installChecked=m.checked;
  if(p==wayremove::lower(pf+L"\\Waymark Test Co"))publisherRoot=true;if(p.find(L"other product")!=std::wstring::npos)otherFolder=true;}
 check(!matches.empty(),L"leftovers were found");check(!publisherRoot,L"the shared publisher folder is not offered");check(!otherFolder,L"the other product's folder is not offered");
 check(installChecked,L"the registered install folder starts checked");
 auto ticked=matches;for(auto& m:ticked)if(!m.item.protectedItem)m.checked=true;
 const auto applied=wayremove_live::apply(ticked,{program});for(const auto& l:applied.lines)line(L"  apply: "+l);
 line(L"Applied: "+std::to_wstring(applied.succeeded)+L" succeeded, "+std::to_wstring(applied.failed)+L" failed, journal "+applied.location);
 const auto gone=look(pf);show(L"After cleanup",gone);
 check(!gone.folder&&!gone.hklm&&!gone.hkcu&&!gone.appData&&!gone.programData&&!gone.run&&!gone.shortcut,L"every leftover is gone");check(gone.other,L"the other product is untouched");
 const auto history=wayremove_journal::history();check(!history.empty(),L"the cleanup is in History");
 if(!history.empty()){const auto restored=wayremove_journal::restore(history.front());for(const auto& l:restored.lines)line(L"  restore: "+l);
  line(L"Restored: "+std::to_wstring(restored.succeeded)+L" succeeded, "+std::to_wstring(restored.failed)+L" failed");
  const auto back=look(pf);show(L"After restore",back);
  const bool allBack=back.data&&back.hklm&&back.hkcu&&back.appData&&back.programData&&back.run&&back.shortcut;
  check(restored.failed==0&&allBack,L"every removed leftover is back");
  if(restored.failed||!allBack)dumpRecycleBin();}
 line(failures?L"RESULT: FAIL ("+std::to_wstring(failures)+L")":std::wstring(L"RESULT: PASS"));fclose(out);CoUninitialize();return failures?1:0;
}
