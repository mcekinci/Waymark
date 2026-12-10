#include "startup_sources.hpp"
#include <winsvc.h>
#include <cassert>
#include <iostream>
int main(){using namespace startup_sources;using startup_core::State;auto operation=std::make_shared<startup_ui::Operation>();
 auto data=read({},operation);assert(data.sources.size()==16&&data.entries.empty());for(const auto& source:data.sources)assert(source.state==(source.views==2?State::Unsupported:State::Pending));
 startup_ui::Inventory publishers;startup_ui::Entry program;program.snapshot.state=State::Known;program.command=L"C:\\Synthetic\\fixture.exe";publishers.entries={program,program};
 unsigned lookups=0;const auto lookup=[&](const std::wstring&){
  image_metadata::Facts facts;if(++lookups==1)return facts;
  facts.state=facts.signature.state=facts.signerOrganization.state=State::Known;
  facts.signerOrganization.value=L"New publisher";return facts;
 };
 fillPublishers(publishers,{},lookup);assert(lookups==1&&publishers.entries[0].company.empty()&&publishers.entries[1].company.empty());
 fillPublishers(publishers,{},lookup);assert(lookups==2&&publishers.entries[0].company==L"New publisher"&&publishers.entries[1].company==L"New publisher");
 unsigned registry=0,folders=0;Readers hooks;
 hooks.registry=[&](startup_registry::Source source,const startup_registry::Cancel& cancel){assert(!cancel());++registry;startup_registry::Result result;result.source=source;result.state=source.hive==startup_core::Hive::Machine?startup_core::State::Denied:startup_core::State::Known;result.error=source.hive==startup_core::Hive::Machine?5:0;if(result.error)return result;startup_registry::Entry row;row.snapshot.id=startup_core::RegistryId{u"",source.location==startup_registry::Location::Run?u"Software\\Microsoft\\Windows\\CurrentVersion\\Run":u"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce",u"!fixture",source.hive,source.view};row.snapshot.raw=startup_core::RegistryState{true,2,{1,2}};row.snapshot.state=startup_core::State::Known;row.rawComplete=true;row.textState=startup_registry::TextState::Valid;row.command=u"fixture.exe --synthetic";row.runOnceBang=source.location==startup_registry::Location::RunOnce;result.entries.push_back(row);return result;};
 hooks.folders=[&](startup_folders::Scope scope,const startup_folders::Cancel& cancel){assert(!cancel());++folders;startup_folders::Result result;result.scope=scope;result.state=startup_core::State::Known;result.sourcePath=scope==startup_folders::Scope::User?u"C:\\UserStartup":u"C:\\CommonStartup";startup_folders::Entry row;row.snapshot.id=startup_core::FolderId{u"",result.sourcePath+u"\\fixture.lnk",scope==startup_folders::Scope::Common,3,4,5};row.snapshot.raw=startup_core::FolderState{true,{9,8},{7,6},false};row.snapshot.state=startup_core::State::Known;row.rawComplete=row.identityComplete=true;row.metadata.size=2;result.entries.push_back(row);return result;};
 data=read(hooks,operation);assert(registry==8&&folders==2&&data.entries.size()==4);assert(data.sources[4].state==startup_core::State::Denied&&data.sources[10].state==startup_core::State::Pending);assert(data.entries[0].source==1&&data.entries[1].source==3&&data.entries[2].source==9&&data.entries[3].source==10);assert(data.entries[0].command==L"fixture.exe --synthetic"&&data.entries[0].name==L"!fixture"&&data.entries[2].name==L"fixture.lnk");assert(data.sources[15].state==startup_core::State::Pending&&data.sources[15].views==4&&data.sources[0].views==1);for(const auto& row:data.entries)assert(row.safety.assessment==startup_core::State::Pending&&!row.restore);assert(startup_ui::prepare(data)->data.entries.size()==4); // same HKCU value through both views is listed once, per location

 {const auto working=hooks.registry;hooks.registry=[working](startup_registry::Source source,const startup_registry::Cancel& cancel){if(source.hive==startup_core::Hive::User&&source.location==startup_registry::Location::RunOnce&&source.view==startup_core::View::Native32)throw 42;return working(source,cancel);};
  const auto partial=read(hooks,operation);std::size_t onceRows=0;for(const auto& row:partial.entries)if(row.source>=1&&row.source<=8&&std::get<startup_core::RegistryId>(row.snapshot.id).key.find(u"RunOnce")!=std::u16string::npos)++onceRows;
  assert(partial.sources[2].state==startup_core::State::Failed&&onceRows==1&&partial.entries[1].source==4); // a failed 32-bit read keeps the 64-bit rows; they are not compared with the previous key's rows
  hooks.registry=working;}
 hooks.registry=[](startup_registry::Source,const startup_registry::Cancel&)->startup_registry::Result{throw 42;};folders=0;data=read(hooks,operation);assert(folders==2&&data.entries.size()==2&&data.sources[0].state==startup_core::State::Failed&&data.sources[0].error&&data.sources[8].state==startup_core::State::Known);
 hooks.tasks=[](const startup_tasks::Cancel&){startup_tasks::Result r;r.state=startup_core::State::Known;startup_tasks::Entry e;e.snapshot.id=startup_core::TaskId{u"",u"\\Fixture\\Logon"};e.snapshot.raw=startup_core::TaskState{true,true,false,u"<Task/>",u"fixture",{u"logon"}};e.snapshot.state=startup_core::State::Known;e.rawComplete=e.hasLogonTrigger=true;e.principal.user=u"fixture";e.principal.logonType=3;startup_tasks::Action a;a.type=0;a.path=u"C:\\fixture.exe";a.arguments=u"--demo";e.actions.push_back(a);r.entries.push_back(e);return r;};
 hooks.services=[](const startup_services::Cancel&){startup_services::Result r;r.state=startup_core::State::Known;startup_services::Entry e;e.snapshot.id=startup_core::ServiceId{u"",u"FixtureService"};e.snapshot.raw=startup_core::ServiceState{};e.snapshot.state=startup_core::State::Known;e.displayName={startup_core::State::Known,u"Fixture service",0};e.binaryPath={startup_core::State::Known,u"C:\\service.exe",0};r.entries.push_back(e);return r;};
 data=read(hooks,operation);assert(data.entries.size()==4&&data.sources[10].state==startup_core::State::Known&&data.sources[11].state==startup_core::State::Known);assert(data.entries[2].source==11&&data.entries[2].name==L"Logon"&&data.entries[2].command.find(L"--demo")!=std::wstring::npos);assert(data.entries[3].source==12&&data.entries[3].name==L"Fixture service"&&data.entries[3].safety.assessment==startup_core::State::Pending);assert(startup_ui::prepare(data)->data.entries.size()==4);
 {
  auto signedSources=hooks;
  signedSources.services=[](const startup_services::Cancel&){
   startup_services::Result result;result.state=State::Known;
   startup_services::Entry service;service.configComplete=true;service.snapshot.state=State::Known;
   service.snapshot.id=startup_core::ServiceId{u"",u"Trigger"};
   service.snapshot.raw=startup_core::ServiceState{startup_core::Start::Manual};
   service.serviceType={State::Known,SERVICE_WIN32_SHARE_PROCESS,0};
   service.binaryPath={State::Known,u"%SystemRoot%\\System32\\svchost.exe -k fixture",0};
   service.serviceDll={State::Known,{REG_EXPAND_SZ,{}},0};
   service.serviceDllText={State::Known,u"%SystemRoot%\\System32\\fixture-ms.dll",0};
   result.entries.push_back(service);
   service.snapshot.id=startup_core::ServiceId{u"",u"Vendor"};
   service.snapshot.raw=startup_core::ServiceState{startup_core::Start::Automatic};
   service.serviceDllText.value=u"%SystemRoot%\\System32\\fixture-vendor.dll";
   result.entries.push_back(service);
   return result;
  };
  signedSources.tasks=[base=hooks.tasks](const startup_tasks::Cancel& cancel){
   auto result=base(cancel);auto task=result.entries.front();
   task.snapshot.id=startup_core::TaskId{u"",u"\\Fixture\\Microsoft logon task"};
   task.actions.front().path=u"%SystemRoot%\\System32\\fixture-ms.exe";
   result.entries.push_back(task);
   task.snapshot.id=startup_core::TaskId{u"",u"\\Microsoft\\Mixed publisher logon task"};
   task.actions.push_back(result.entries.front().actions.front());
   result.entries.push_back(task);
   return result;
  };
  auto inventory=read(signedSources,operation);
  fillPublishers(inventory,{},[](const std::wstring& path){
   using startup_ui::fold;
   assert(fold(path).find(L"svchost.exe")==std::wstring::npos);
   image_metadata::Facts facts;
   facts.state=facts.company.state=State::Known;
   facts.company.value=L"Microsoft Corporation";
   if(path.find(L"fixture-ms.")!=path.npos){
    facts.signature.state=facts.signer.state=facts.issuer.state=facts.signerOrganization.state=State::Known;
    facts.signer.value=L"Microsoft Windows";facts.issuer.value=L"Microsoft Windows Production PCA";
    facts.signerOrganization.value=L"Microsoft Corporation";
   }
   return facts;
  });
  assert(inventory.entries.size()==7);
  assert(!startup_ui::systemItem(inventory.entries[2])&&startup_ui::startupItem(inventory.entries[2]));
  assert(startup_ui::systemItem(inventory.entries[3])&&!startup_ui::actionEligible(inventory.entries[3]));
  assert(!startup_ui::systemItem(inventory.entries[4])&&startup_ui::startupItem(inventory.entries[4]));
  assert(startup_ui::systemItem(inventory.entries[5])&&inventory.entries[5].company==L"Microsoft Corporation");
  assert(!startup_ui::systemItem(inventory.entries[6])&&startup_ui::startupItem(inventory.entries[6])&&inventory.entries[6].company.empty());
 }
 hooks.history=[](const startup_registry::Cancel& cancel){assert(!cancel());History h;h.state=State::Known;return h;};data=read(hooks,operation);assert(data.sources.back().state==State::Empty&&data.entries.size()==4);
 hooks.history=[](const startup_registry::Cancel&)->History{throw 42;};data=read(hooks,operation);assert(data.sources.back().state==State::Failed&&data.sources.back().error&&data.entries.size()==4);
 hooks.machineHistory=[](const startup_registry::Cancel& cancel){assert(!cancel());History h;h.state=State::Denied;h.error=ERROR_ACCESS_DENIED;return h;};data=read(hooks,operation);assert(data.sources.size()==17&&data.sources.back().id==17&&data.sources.back().state==State::Denied&&data.sources[15].state==State::Failed);assert(startup_ui::prepare(data)->data.entries.size()==4);
 hooks.machineHistory={};operation->cancel();registry=folders=0;data=read(hooks,operation);assert(!registry&&!folders&&data.entries.empty()&&data.sources.back().state==State::Pending);
 std::cout<<"PASS native Startup inventory joins exact eight registry and two folder sources; pending/denied preserved, no unproved mutation authority\n";
}
