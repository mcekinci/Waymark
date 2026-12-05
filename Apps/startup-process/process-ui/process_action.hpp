#pragma once
#include "controller.hpp"
#include "native_sample.hpp"

namespace processes_ui {
struct EndHandle {
    HANDLE value;
    explicit EndHandle(HANDLE handle):value(handle){}
    EndHandle(const EndHandle&)=delete;
    EndHandle(EndHandle&& other)noexcept:value(other.value){other.value=nullptr;}
    ~EndHandle(){if(value)CloseHandle(value);}
};

inline bool validEndTarget(const EndTarget& review){
    const auto target=review.identity;
    return target.pid&&target.creation&&target.pid!=GetCurrentProcessId()&&!review.path.empty()&&
        review.path.size()<=32767&&review.path.find(L'\0')==review.path.npos;
}
inline EndHandle openEndTarget(Identity target){
    return EndHandle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|PROCESS_TERMINATE|SYNCHRONIZE,FALSE,target.pid));
}
inline EndResult deniedEndOpen(Identity target,DWORD error){
    return {target,error==ERROR_ACCESS_DENIED?EndState::Denied:EndState::Failed,
        L"Could not open the reviewed process. Windows error "+std::to_wstring(error)+L".",false};
}
inline std::optional<EndResult> checkEndTarget(HANDLE process,const EndTarget& review){
    const auto target=review.identity;
    const auto refused=[&](EndState state,const wchar_t* detail){return EndResult{target,state,detail,false};};
    FILETIME creation{},exit{},kernel{},user{};
    if(!GetProcessTimes(process,&creation,&exit,&kernel,&user))
        return refused(EndState::Failed,L"Could not verify the process creation time.");
    if(GetProcessId(process)!=target.pid||fileTicks(creation)!=target.creation)
        return refused(EndState::Conflict,L"The process identity changed after review.");
    const auto initial=WaitForSingleObject(process,0);
    if(initial==WAIT_OBJECT_0)return refused(EndState::AlreadyExited,L"The reviewed process exited before the request.");
    if(initial!=WAIT_TIMEOUT)return refused(EndState::Failed,L"Could not verify whether the process is still running.");
    const auto path=process_provider::readImagePath(process);
    if(!path.value||CompareStringOrdinal(path.value->c_str(),-1,review.path.c_str(),-1,TRUE)!=CSTR_EQUAL)
        return refused(EndState::Conflict,L"The image path could not be matched to the review.");
    if(process_core::endPolicy(process_provider::actionSafety(process,target.pid,*path.value),false)!=
        process_core::ActionDecision::NeedsConfirmation)
        return refused(EndState::Refused,L"The reviewed process is protected, owned by Waymark, or could not be verified as safe to end.");
    return {};
}
inline EndResult requestEnd(HANDLE process,const EndTarget& review,const std::shared_ptr<Operation>& operation) {
    const auto target=review.identity;
    const auto refused=[&](EndState state,const wchar_t* detail){return EndResult{target,state,detail,false};};
    if(const auto checked=checkEndTarget(process,review))return *checked;
    if(operation->stopWaiting.load()||
        (operation->phase.load()!=startup_ui::Phase::Committing&&!operation->beginCommit()))
        return refused(EndState::Refused,L"End was cancelled before the request.");
    if(!TerminateProcess(process,ERROR_PROCESS_ABORTED)){
        const auto error=GetLastError();
        if(WaitForSingleObject(process,0)==WAIT_OBJECT_0)
            return refused(EndState::AlreadyExited,L"The reviewed process exited before Windows accepted the request.");
        return {target,error==ERROR_ACCESS_DENIED?EndState::Denied:EndState::Failed,
            L"Windows refused the End request. Error "+std::to_wstring(error)+L".",false};
    }
    const auto started=GetTickCount64();
    while(!operation->stopWaiting.load()&&GetTickCount64()-started<10000){
        const auto state=WaitForSingleObject(process,50);
        if(state==WAIT_OBJECT_0)return {target,EndState::ObservedExit,L"Windows accepted the End request.",true};
        if(state!=WAIT_TIMEOUT)return {target,EndState::AcceptedExitUnconfirmed,L"Windows accepted the request, but the exit wait failed.",true};
    }
    if(WaitForSingleObject(process,0)==WAIT_OBJECT_0)
        return {target,EndState::ObservedExit,L"Windows accepted the End request.",true};
    return {target,EndState::AcceptedExitUnconfirmed,operation->stopWaiting.load()?
        L"Stopped waiting after Windows accepted the request.":L"The exit wait reached its time limit.",true};
}

inline EndResult endNativeProcess(Identity target,const std::wstring& path,const std::shared_ptr<Operation>& operation){
    const EndTarget review{target,path};
    if(!operation||operation->cancelled()||!validEndTarget(review))
        return {target,EndState::Refused,L"End was cancelled or the process could not be safely reviewed.",false};
    const auto process=openEndTarget(target);
    if(!process.value)return deniedEndOpen(target,GetLastError());
    return requestEnd(process.value,review,operation);
}

inline EndResult endNativeTree(const EndPlan& plan,const std::shared_ptr<Operation>& operation){
    const Identity root=plan.empty()?Identity{}:plan.back().identity;
    const auto rejected=[&](const std::wstring& reason){
        return EndResult{root,EndState::Refused,L"Tree stopped before any requests.",false,reason};
    };
    if(!operation||plan.size()<2||plan.size()>maxEndTree)return rejected(L"Invalid reviewed process list.");
    std::set<DWORD> pids;
    std::vector<EndHandle> handles;
    handles.reserve(plan.size());
    for(const auto& target:plan){
        if(operation->cancelled())return rejected(L"The operation was cancelled.");
        if(!validEndTarget(target)||!pids.insert(target.identity.pid).second)
            return rejected(L"The reviewed list contains an invalid or duplicate target.");
        auto handle=openEndTarget(target.identity);
        if(!handle.value)
            return rejected(L"PID "+std::to_wstring(target.identity.pid)+L": "+deniedEndOpen(target.identity,GetLastError()).detail);
        const auto checked=checkEndTarget(handle.value,target);
        if(checked&&checked->state!=EndState::AlreadyExited)
            return rejected(L"PID "+std::to_wstring(target.identity.pid)+L": "+checked->detail);
        handles.push_back(std::move(handle));
    }

    EndResult result{root,EndState::TreeComplete,L"All reviewed tree exits verified.",false};
    for(std::size_t i=0;i<plan.size();++i){
        result.report+=L"PID "+std::to_wstring(plan[i].identity.pid)+L": ";
        if(result.state==EndState::TreePartial){
            result.report+=L"Not attempted.\r\n";
            continue;
        }
        if(operation->cancelled()||operation->stopWaiting.load()){
            result.state=EndState::TreePartial;
            result.report+=L"Stopped before the request.\r\n";
            continue;
        }
        const auto ended=requestEnd(handles[i].value,plan[i],operation);
        result.requestIssued=result.requestIssued||ended.requestIssued;
        if(ended.state==EndState::ObservedExit)result.report+=L"Exit observed. ";
        else if(ended.state!=EndState::AlreadyExited)result.state=EndState::TreePartial;
        result.report+=ended.detail+L"\r\n";
    }
    if(result.state==EndState::TreePartial)result.detail=L"Tree stopped early. See Details for each reviewed PID.";
    return result;
}
}
