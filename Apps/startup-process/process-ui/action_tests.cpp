#include "process_action.hpp"
#include <cassert>
#include <iostream>

int wmain(int count,wchar_t**) {
    using namespace processes_ui;
    if(count==2){Sleep(10000);return 0;}
    wchar_t module[MAX_PATH]{},temp[MAX_PATH]{},folder[MAX_PATH]{};
    assert(GetModuleFileNameW(nullptr,module,MAX_PATH)<MAX_PATH&&GetTempPathW(MAX_PATH,temp)<MAX_PATH);
    assert(GetTempFileNameW(temp,L"wmp",0,folder)&&DeleteFileW(folder)&&CreateDirectoryW(folder,nullptr));
    const auto childPath=std::wstring(folder)+L"\\owned-fixture.exe";
    assert(CopyFileW(module,childPath.c_str(),TRUE));
    const auto launch=[&]{
        auto command=L"\""+childPath+L"\" --child";
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION child{};
        assert(CreateProcessW(childPath.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
            nullptr,nullptr,&startup,&child));
        assert(CloseHandle(child.hThread));
        return child;
    };
    const auto child=launch();
    FILETIME creation{},exit{},kernel{},user{};
    assert(GetProcessTimes(child.hProcess,&creation,&exit,&kernel,&user));
    const Identity id{child.dwProcessId,fileTicks(creation)};
    const auto actual=process_provider::readImagePath(child.hProcess);
    assert(actual.value&&process_core::endPolicy(process_provider::actionSafety(child.hProcess,id.pid,*actual.value),false)==
        process_core::ActionDecision::NeedsConfirmation);
    const auto self=process_provider::readImagePath(GetCurrentProcess());
    assert(self.value&&process_provider::actionSafety(GetCurrentProcess(),GetCurrentProcessId(),*self.value).self);
    assert(process_provider::actionSafety(child.hProcess,id.pid,module).owned);
    const auto end=[&](Identity target,const std::wstring& path){
        return endNativeProcess(target,path,std::make_shared<Operation>());
    };
    const auto cancelled=std::make_shared<Operation>();
    assert(cancelled->cancel());
    assert(!endNativeProcess(id,*actual.value,cancelled).requestIssued);
    assert(end({id.pid,id.creation+1},*actual.value).state==EndState::Conflict);
    assert(end(id,L"C:\\other.exe").state==EndState::Conflict);
    assert(WaitForSingleObject(child.hProcess,0)==WAIT_TIMEOUT);
    const auto ended=end(id,*actual.value);
    assert(ended.requestIssued&&ended.state==EndState::ObservedExit);
    assert(WaitForSingleObject(child.hProcess,0)==WAIT_OBJECT_0);
    const auto prior=end(id,*actual.value);
    assert(!prior.requestIssued&&prior.state==EndState::AlreadyExited);
    assert(CloseHandle(child.hProcess));
    const auto root=launch(),leaf=launch();
    const auto target=[](const PROCESS_INFORMATION& info){
        FILETIME created{},exited{},kernelTime{},userTime{};
        assert(GetProcessTimes(info.hProcess,&created,&exited,&kernelTime,&userTime));
        const auto image=process_provider::readImagePath(info.hProcess);
        assert(image.value);
        return EndTarget{{info.dwProcessId,fileTicks(created)},*image.value};
    };
    EndPlan reviewed{target(leaf),target(root)};
    auto stale=reviewed;
    stale.back().identity.creation++;
    assert(!endNativeTree(stale,std::make_shared<Operation>()).requestIssued);
    assert(WaitForSingleObject(leaf.hProcess,0)==WAIT_TIMEOUT&&WaitForSingleObject(root.hProcess,0)==WAIT_TIMEOUT);
    const auto finished=endNativeTree(reviewed,std::make_shared<Operation>());
    assert(finished.state==EndState::TreeComplete&&finished.requestIssued);
    const auto leafLine=finished.report.find(L"PID "+std::to_wstring(leaf.dwProcessId)+L":");
    const auto rootLine=finished.report.find(L"PID "+std::to_wstring(root.dwProcessId)+L":");
    assert(leafLine<rootLine&&rootLine!=std::wstring::npos);
    assert(WaitForSingleObject(leaf.hProcess,0)==WAIT_OBJECT_0&&WaitForSingleObject(root.hProcess,0)==WAIT_OBJECT_0);
    assert(CloseHandle(leaf.hProcess)&&CloseHandle(root.hProcess));
    assert(DeleteFileW(childPath.c_str())&&RemoveDirectoryW(folder));
    std::cout<<"PASS End Process and tree: owned fixtures, cancellation, mismatches, all-target preflight and verified exits\n";
}
