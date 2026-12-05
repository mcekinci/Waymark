#include "controller.hpp"
#include <cassert>
#include <iostream>

using namespace processes_ui;
int main(){
    process_provider::Entry target;
    target.pid=42;target.snapshotName=L"Example process";
    target.identity={Knowledge::Known,Identity{42,100},0};
    target.image={Knowledge::Known,L"C:\\Fixture\\Example.exe",0};
    auto denied=target;denied.pid=43;denied.identity={Knowledge::Denied,{},ERROR_ACCESS_DENIED};
    auto stale=target;stale.pid=44;stale.identity.value=Identity{44,102};
    const auto inspect=[](Identity id,SearchScope scope,const auto&){
        PaneData detail;detail.target=id;detail.state=Knowledge::Known;
        if(id.pid==44){detail.target.creation++;return detail;}
        detail.columns={L"ID",L"Type",L"Name"};
        detail.rows={{{{L"1",Knowledge::Known},{L"File",Knowledge::Known},{L"Secret File",Knowledge::Known,0,true}},{}},
                     {{{L"2",Knowledge::Known},{L"Event",Knowledge::Known},{L"Secret Event",Knowledge::Known,0,true}},{}}};
        assert(scope!=SearchScope::Processes);
        return detail;
    };
    const std::vector<process_provider::Entry> targets{target,denied,stale};
    auto operation=std::make_shared<Operation>();
    const auto files=searchSnapshot(targets,false,SearchScope::FileHandles,L"SECRET",operation,inspect);
    assert(files.examined==3&&files.denied==1&&files.incomplete==1&&files.hits.size()==1);
    assert(files.hits.front().sensitive&&files.hits.front().value==L"Secret File");
    const auto handles=searchSnapshot(targets,false,SearchScope::Handles,L"secret",operation,inspect);
    assert(handles.hits.size()==2);
    const auto processes=searchSnapshot({target},false,SearchScope::Processes,L"EXAMPLE.EXE",operation,inspect);
    assert(processes.hits.size()==1&&processes.hits.front().field==L"Image");
    const auto limited=searchSnapshot(std::vector<process_provider::Entry>(maxSearchHits+1,target),false,
        SearchScope::Processes,L"example",operation,inspect);
    assert(limited.limited&&limited.hits.size()==maxSearchHits);
    assert(operation->cancel());
    assert(searchSnapshot(targets,false,SearchScope::Modules,L"fixture",operation,inspect).cancelled);

    Hooks hooks;
    hooks.sample=[&](const auto&){
        Sample sample;sample.nowMs=1;sample.frame.state=process_provider::State::Known;
        sample.frame.rows={target};sample.frame.enumerationComplete=sample.frame.identitiesComplete=true;
        return sample;
    };
    hooks.search=[&](const auto& entries,bool incomplete,auto scope,const auto& query,const auto& op){
        return searchSnapshot(entries,incomplete,scope,query,op,inspect);
    };
    Controller controller(hooks);
    const auto drain=[&]{
        for(unsigned i=0;i<5000&&controller.busy();++i){controller.poll();Sleep(1);}
        assert(!controller.busy());
    };
    assert(controller.refresh());drain();
    assert(controller.find(SearchScope::Handles,L"secret"));drain();
    assert(controller.showingSearch()&&controller.details().find(L"Secret File")==std::wstring::npos);
    assert(controller.details(true).find(L"Secret File")!=std::wstring::npos);
    controller.reveal(true);
    assert(controller.details().find(L"Secret File")!=std::wstring::npos);
    controller.clearSearch();
    assert(!controller.showingSearch());
    std::cout<<"PASS Processes Find: scope, case, identity, bounds, cancellation and sensitive result masking\n";
}
