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
 {auto preview=previewInventory();preview.entries[3].snapshot.state=State::Denied;Hooks h;h.inventory=[&](const std::shared_ptr<Operation>&){return preview;};h.apply=[](const startup_core::ReviewPlan&,std::uint64_t,const std::shared_ptr<Operation>&){return Result{};};
  unsigned adds=0;NewItem seen;
  h.add=[&](const NewItem& item,const std::shared_ptr<Operation>& op){++adds;seen=item;CHECK(op->beginCommit());return Result{Outcome::AppliedVerified,L"Added",preview};};
  Controller g(h);CHECK(!g.scanned());CHECK(g.refresh());drain(g);CHECK(g.scanned()&&g.totalCount()==14&&g.disabledCount()==2&&g.unreadableCount()==1);
  const auto groups=g.groups();CHECK(groups.size()==5&&groups[0].name==L"Apps for this user"&&groups[0].rows.size()==4&&groups[1].name==L"Apps for all users"&&groups[1].rows.size()==4&&groups[1].unreadable==1&&groups[1].unreadableState==L"Access denied"&&groups[2].name==L"Startup folders"&&groups[2].rows.size()==2&&groups[3].name==L"Services"&&groups[3].rows.size()==2&&groups[4].name==L"Scheduled tasks");
  const auto find=[&](const wchar_t* name){for(std::size_t r=0;r<g.visibleCount();++r)if(g.cell(r,0)==name)return r;CHECK(false);return std::size_t{0};};
  const auto denied=find(L"Discord");
  g.select(find(L"SecurityHealth"));const auto runKey=g.selectedKey();
  CHECK(g.windowsCount()==3&&g.hiddenWindowsCount()==3&&g.unreadableLocations()==L"Machine RunOnce / 64-bit");
  CHECK(g.cell(find(L"Unsigned Auto Service"),1).empty()&&g.cell(find(L"Unsigned Auto Service"),3)==L"Starts with Windows"&&g.tone(find(L"Unsigned Auto Service"))<0);
  CHECK(g.tone(find(L"Acme Update Service"))==1&&g.cell(find(L"Acme Update Check"),3)==L"Enabled");
   CHECK(g.cell(find(L"Acme Update Check"),2)==L"C:\\Program Files\\Acme\\check.exe --daily");
  g.setView(View::System);CHECK(g.totalCount()==0&&g.visibleCount()==0&&!g.canAdd());
  g.showWindowsItems(true);CHECK(g.totalCount()==3&&g.visibleCount()==3&&g.hiddenWindowsCount()==0);
  const auto trigger=find(L"Windows Trigger Service");
  CHECK(g.cell(trigger,3)==L"Started by Windows when needed"&&g.tone(trigger)<0);
  CHECK(g.cell(find(L"Windows Update Service"),3)==L"Starts shortly after sign-in"&&g.cell(find(L"Windows Logon Check"),3)==L"Off");
  g.select(trigger);const auto serviceKey=g.selectedKey();CHECK(!g.canApply()&&!g.action(startup_core::Action::Disable));
  g.select(find(L"Windows Logon Check"));CHECK(!g.canApply()&&!g.canEnable()&&!g.action(startup_core::Action::Enable));
  g.select(trigger);g.showWindowsItems(false);CHECK(!g.selectedRow()&&g.hiddenWindowsCount()==3);
  g.showWindowsItems(true);CHECK(g.selectedRow()&&g.selectedKey()==serviceKey);
  g.setView(View::Locations);CHECK(g.selectedRow()&&g.selectedKey()==runKey&&g.totalCount()==14);
  CHECK(g.cell(find(L"Driver Health Check"),3)==L"Disabled"&&g.cell(find(L"Driver Health Check"),2).find(L'\n')==std::wstring::npos);
  CHECK(g.cell(denied,3)==L"Access denied"&&g.tone(denied)<0&&groups[0].flagged==1);
  g.select(find(L"Spotify"));CHECK(!g.selectedIsDisabled());g.select(find(L"IntelGraphicsCommandCenter"));CHECK(g.selectedIsDisabled());
  g.setFilter(L"SPOTIFY");CHECK(g.visibleCount()==1&&g.groups().size()==1);g.setFilter(L"microsoft CORPORATION");CHECK(g.visibleCount()==2);g.setFilter(L"");CHECK(g.visibleCount()==14);
  CHECK(g.nameTaken(L"onedrive",false)&&!g.nameTaken(L"onedrive",true)&&g.nameTaken(L"securityhealth",true)&&!g.nameTaken(L"Brand new",false));
  CHECK(g.canAdd()&&g.addItem({L"Brand new",L"C:\\tool.exe",L"/quiet",false}));drain(g);CHECK(adds==1&&seen.name==L"Brand new"&&seen.arguments==L"/quiet"&&!seen.allUsers&&g.messageTone()==1&&g.message().find(L"Added")!=std::wstring::npos);
  g.setView(View::Addons);CHECK(g.groups().size()==2&&!g.canAdd());g.setView(View::Undo);CHECK(g.groups().size()==1&&g.groups()[0].name==L"Can be undone"&&g.cell(0,3)==L"Can be undone"&&g.tone(0)==1);}
 {
  auto fixture=previewInventory();auto service=std::find_if(fixture.entries.begin(),fixture.entries.end(),[](const Entry& entry){return entry.name==L"Acme Update Service";});
  CHECK(service!=fixture.entries.end());
  if(service!=fixture.entries.end()){
   service->restore=service->snapshot.raw;
   std::get<startup_core::ServiceState>(service->snapshot.raw).start=startup_core::Start::Disabled;
   CHECK(startupItem(*service)&&actionEligible(*service));
   service->restore.reset();CHECK(!startupItem(*service)&&!actionEligible(*service));
  }
 }
 std::printf("%s (%d failures)\n",failures?"FAIL":"PASS",failures);return failures?1:0;
}
