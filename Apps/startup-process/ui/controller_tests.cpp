#include "fixture_data.hpp"
#include <cstdio>
#include <condition_variable>
#include <mutex>
#include <thread>
using namespace startup_ui;
static int failures=0;
#define CHECK(x) do{if(!(x)){std::printf("FAIL %d: %s\n",__LINE__,#x);++failures;}}while(false)
static void drain(Controller& c){for(unsigned n=0;c.busy()&&n<5000;++n){c.poll();std::this_thread::sleep_for(std::chrono::milliseconds(1));}CHECK(!c.busy());}
int main(){
 Controller inert;CHECK(!inert.refresh()&&!inert.busy()&&inert.error(View::Locations)==Error::NotConnected);
 auto data=syntheticInventory();data.entries[0].review=0x100000002ull;unsigned reads=0,applies=0,restores=0,confirms=0,copies=0;std::wstring copied;Hooks hooks;
 hooks.inventory=[&](const std::shared_ptr<Operation>&){++reads;return data;};hooks.clipboard=[&](const std::wstring& value){++copies;copied=value;return true;};hooks.confirm=[&](const std::wstring&){++confirms;return true;};hooks.confirmClose=[](const std::wstring&){return true;};
 hooks.apply=[&](const startup_core::ReviewPlan& plan,std::uint64_t review,const std::shared_ptr<Operation>& operation){++applies;CHECK(review==0x100000002ull&&operation->beginCommit());CHECK(plan.requiresDurableRecovery&&std::get<startup_core::RegistryState>(plan.expected.raw).bytes.size()==6);data.entries[0].snapshot.raw=plan.intended;return Result{Outcome::AppliedVerified,L"Fake verified mutation",data};};
 hooks.restore=[&](const Recovery& record,const std::shared_ptr<Operation>& operation){++restores;CHECK(record.id==0x200000001ull&&record.revision==9&&operation->beginCommit());data.recovery[0].state=RecoveryState::Applied;return Result{Outcome::AppliedVerified,L"Fake verified Undo",data};};
 Controller c(hooks);CHECK(c.refresh());drain(c);CHECK(reads==1&&c.totalCount()==2&&c.visibleCount()==2&&c.partialCount()==1);c.select(0);const auto selected=c.selectedKey();CHECK(!selected.empty());CHECK(c.details().find(L"hidden")!=std::wstring::npos);c.reveal(true);CHECK(c.details().find(L" tail")!=std::wstring::npos&&c.details().find(L"after")!=std::wstring::npos);CHECK(c.copy()&&copies==1&&copied.find(L"after")!=std::wstring::npos&&copied.find(wchar_t(0))==std::wstring::npos);
 c.chooseSource(2);CHECK(c.visibleCount()==1);c.chooseSource(0);c.setFilter(L"not found");CHECK(c.visibleCount()==0);c.setFilter(L"");CHECK(c.selectedKey()==selected);c.showEmpty(false);CHECK(c.sources().size()==3);c.showEmpty(true);CHECK(c.sources().size()==4);
 c.select(0);CHECK(c.action(startup_core::Action::Disable));drain(c);CHECK(applies==1&&confirms==1&&c.message().find(L"verified")!=std::wstring::npos);
 c.setView(View::Addons);CHECK(c.visibleCount()==1);c.select(0);CHECK(c.details().find(L"Full addon detail")!=std::wstring::npos&&!c.canApply());
 c.setView(View::Undo);CHECK(c.visibleCount()==1);c.select(0);c.reveal(true);CHECK(c.canUndo()&&c.details().find(L"REG_EXPAND_SZ")!=std::wstring::npos);CHECK(c.undo());drain(c);CHECK(restores==1&&!c.canUndo());
 c.setView(View::Locations);CHECK(c.refresh());drain(c);CHECK(c.selectedKey()==selected);CHECK(c.requestClose()&&c.readyToDestroy());

 // Grouped list, state pills, publisher, case-insensitive filter and Add on a fuller list.
 {auto preview=previewInventory();preview.entries[3].snapshot.state=State::Denied;Hooks h;h.inventory=[&](const std::shared_ptr<Operation>&){return preview;};unsigned adds=0;NewItem seen;
  h.add=[&](const NewItem& item,const std::shared_ptr<Operation>& op){++adds;seen=item;CHECK(op->beginCommit());return Result{Outcome::AppliedVerified,L"Added",preview};};
  Controller g(h);CHECK(!g.scanned());CHECK(g.refresh());drain(g);CHECK(g.scanned()&&g.totalCount()==13&&g.disabledCount()==2&&g.unreadableCount()==1);
  const auto groups=g.groups();CHECK(groups.size()==5&&groups[0].name==L"Apps for this user"&&groups[0].rows.size()==4&&groups[1].name==L"Apps for all users"&&groups[1].rows.size()==3&&groups[1].unreadable==1&&groups[1].unreadableState==L"Access denied"&&groups[2].name==L"Startup folders"&&groups[2].rows.size()==2&&groups[3].name==L"Services"&&groups[3].rows.size()==2&&groups[4].name==L"Scheduled tasks");
  const auto find=[&](const wchar_t* name){for(std::size_t r=0;r<g.visibleCount();++r)if(g.cell(r,0)==name)return r;CHECK(false);return std::size_t{0};};
  const auto denied=find(L"Discord");
  // System tab: only Windows' own items (Microsoft or unattributed under the Windows folder, Microsoft services). OneDrive and Realtek (under C:\Windows) stay in Startup items.
  {Entry e;e.command=L"\"C:\\Program Files\\Microsoft OneDrive\\OneDrive.exe\"";e.company=L"Microsoft Corporation";CHECK(!systemItem(e));e.source=12;CHECK(systemItem(e));
   e.source=2;e.command=L"%windir%\\system32\\x.exe";CHECK(systemItem(e));e.company=L"Realtek";CHECK(!systemItem(e));e.company.clear();CHECK(systemItem(e));e.company=L"Contoso";e.source=12;e.command=L"C:\\Program Files\\Contoso\\a.exe";CHECK(!systemItem(e));}
  g.setView(View::System);CHECK(g.totalCount()==1&&g.visibleCount()==1&&g.groups().size()==1&&g.unreadableCount()==0&&!g.canAdd());const auto health=find(L"SecurityHealth");
  CHECK(g.cell(health,3)==L"Enabled"&&g.tone(health)==1&&g.cell(health,1)==L"Microsoft Corporation"&&g.cell(health,2).find(L"SecurityHealthSystray.exe")!=std::wstring::npos);
  g.select(health);CHECK(!g.selectedIsDisabled());g.setFilter(L"microsoft CORPORATION");CHECK(g.visibleCount()==1);g.setFilter(L"");g.setView(View::Locations);{const auto manual=find(L"Remote Support Service");CHECK(g.cell(manual,3)==L"Manual"&&g.tone(manual)==0);}
  CHECK(g.cell(find(L"Driver Health Check"),3)==L"Disabled"&&g.cell(find(L"Driver Health Check"),2).find(L'\n')==std::wstring::npos);
  CHECK(g.cell(denied,3)==L"Access denied"&&g.tone(denied)==2&&groups[0].flagged==1);
  g.select(find(L"Spotify"));CHECK(!g.selectedIsDisabled());g.select(find(L"IntelGraphicsCommandCenter"));CHECK(g.selectedIsDisabled());
  g.setFilter(L"SPOTIFY");CHECK(g.visibleCount()==1&&g.groups().size()==1);g.setFilter(L"microsoft CORPORATION");CHECK(g.visibleCount()==1);g.setFilter(L"");CHECK(g.visibleCount()==13);
  CHECK(g.nameTaken(L"onedrive",false)&&!g.nameTaken(L"onedrive",true)&&g.nameTaken(L"securityhealth",true)&&!g.nameTaken(L"Brand new",false));
  CHECK(g.canAdd()&&g.addItem({L"Brand new",L"C:\\tool.exe",L"/quiet",false}));drain(g);CHECK(adds==1&&seen.name==L"Brand new"&&seen.arguments==L"/quiet"&&!seen.allUsers&&g.messageTone()==1&&g.message().find(L"Added")!=std::wstring::npos);
  g.setView(View::Addons);CHECK(g.groups().size()==2&&!g.canAdd());g.setView(View::Undo);CHECK(g.groups().size()==1&&g.groups()[0].name==L"Can be undone"&&g.cell(0,3)==L"Can be undone"&&g.tone(0)==1);}
 std::printf("%s (%d failures)\n",failures?"FAIL":"PASS",failures);return failures?1:0;
}
