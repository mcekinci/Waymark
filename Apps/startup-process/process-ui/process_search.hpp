#pragma once
#include "../process-provider/process_provider.hpp"
#include "../ui/controller.hpp"
#include <climits>

namespace processes_ui {
enum class SearchScope {Processes,Modules,Services,Handles,FileHandles};
inline constexpr std::size_t maxSearchTargets=512,maxSearchHits=256,maxSearchQuery=256,maxSearchText=128*1024;
inline const wchar_t* searchName(SearchScope scope){
    constexpr const wchar_t* names[]={L"Processes",L"Modules",L"Services",L"Handles",L"File handles"};
    const auto index=static_cast<unsigned>(scope);
    return index<5?names[index]:L"Search";
}
struct SearchHit {DWORD pid;std::wstring process,field,value;bool sensitive;};
struct SearchResult {
    SearchScope scope;
    std::size_t examined=0,denied=0,incomplete=0;
    bool limited=false,cancelled=false;
    std::vector<SearchHit> hits;
};
inline bool searchMatch(const std::wstring& text,const std::wstring& query){
    return !text.empty()&&!query.empty()&&text.size()<=INT_MAX&&query.size()<=INT_MAX&&
        FindStringOrdinal(FIND_FROMSTART,text.data(),static_cast<int>(text.size()),query.data(),
            static_cast<int>(query.size()),TRUE)>=0;
}
template<class Inspect>
SearchResult searchSnapshot(const std::vector<process_provider::Entry>& targets,bool incompleteSample,
    SearchScope scope,const std::wstring& query,const std::shared_ptr<startup_ui::Operation>& operation,Inspect inspect){
    using process_core::Knowledge;
    SearchResult result{scope};
    result.limited=incompleteSample;
    std::size_t textSize=0;
    const auto stop=[&]{
        if(operation->phase.load()==startup_ui::Phase::CancelRequested){result.cancelled=true;return true;}
        if(operation->cancelled()){result.limited=true;return true;}
        return false;
    };
    const auto add=[&](const process_provider::Entry& target,const std::wstring& field,
        const std::wstring& value,bool sensitive){
        const auto cost=target.snapshotName.size()+field.size()+value.size();
        if(result.hits.size()==maxSearchHits||cost>maxSearchText-textSize){result.limited=true;return false;}
        result.hits.push_back({target.pid,target.snapshotName,field,value,sensitive});
        textSize+=cost;
        return true;
    };
    for(const auto& target:targets){
        if(stop())break;
        ++result.examined;
        if(scope==SearchScope::Processes){
            const auto pid=std::to_wstring(target.pid);
            if(searchMatch(target.snapshotName,query)){if(!add(target,L"Name",target.snapshotName,false))break;}
            else if(searchMatch(pid,query)){if(!add(target,L"PID",pid,false))break;}
            else if(target.image.value&&target.image.state==Knowledge::Known&&searchMatch(*target.image.value,query)){
                if(!add(target,L"Image",*target.image.value,false))break;
            }
            if(target.image.state==Knowledge::Denied)++result.denied;
            else if(target.image.state!=Knowledge::Known)++result.incomplete;
            continue;
        }
        if(!target.identity.value||target.identity.state!=Knowledge::Known){
            if(target.identity.state==Knowledge::Denied)++result.denied;
            else ++result.incomplete;
            continue;
        }
        const auto details=inspect(*target.identity.value,scope,operation);
        if(stop())break;
        if(details.state==Knowledge::Denied){++result.denied;continue;}
        if(!(details.target==*target.identity.value)||details.state==Knowledge::Stale){++result.incomplete;continue;}
        bool incomplete=details.state!=Knowledge::Known||details.error;
        for(const auto& row:details.rows){
            if(stop())return result;
            if(scope==SearchScope::FileHandles){
                if(row.cells.size()<2||row.cells[1].state!=Knowledge::Known){incomplete=true;continue;}
                if(row.cells[1].text!=L"File")continue;
            }
            const auto cells=(std::min)(row.cells.size(),details.columns.size());
            for(std::size_t i=0;i<cells;++i){
                const auto& cell=row.cells[i];
                if(cell.state!=Knowledge::Known){incomplete=true;continue;}
                if(searchMatch(cell.text,query)){
                    if(!add(target,details.columns[i],cell.text,cell.sensitive))return result;
                    break;
                }
            }
        }
        if(incomplete)++result.incomplete;
    }
    return result;
}
}
