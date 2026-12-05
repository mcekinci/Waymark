#pragma once
#include "../recovery/recovery_store.hpp"

namespace image_metadata {
struct CommandImage {
 startup_core::State state=startup_core::State::Pending;
 DWORD error=0;
 std::wstring path,detail;
 std::vector<std::wstring> candidates;
 bool expanded=false;
};
namespace command_detail {
inline std::vector<std::wstring> candidates(const std::wstring& command){std::vector<std::wstring> result;std::size_t end=command.find_first_of(L" \t");while(result.size()<64){const auto count=end==command.npos?command.size():end;if(count>260)break;auto candidate=command.substr(0,count);if(candidate.find(L'"')==candidate.npos){const auto slash=candidate.find_last_of(L'\\'),dot=candidate.find_last_of(L'.');if(dot==candidate.npos||(slash!=candidate.npos&&dot<slash))candidate+=L".exe";if(startup_recovery::storage::path(candidate))result.push_back(std::move(candidate));}if(end==command.npos)break;end=command.find_first_of(L" \t",end+1);}return result;}
}
inline CommandImage literalCommandImage(const std::wstring& command){
 using startup_core::State;
 CommandImage out;out.state=State::Unsupported;out.error=ERROR_NOT_SUPPORTED;
 if(command.empty()||command.front()==L' '||command.front()==L'\t'){out.detail=L"Empty or leading-whitespace commands need logon-host resolution.";return out;}
 if(command.front()==L'"'){const auto end=command.find(L'"',1);if(end==command.npos||end==1||(end+1<command.size()&&command[end+1]!=L' '&&command[end+1]!=L'\t')){out.state=State::Failed;out.error=ERROR_INVALID_DATA;out.detail=L"The executable quotation is incomplete or ambiguous.";return out;}out.path=command.substr(1,end-1);}else{out.candidates=command_detail::candidates(command);out.path=command.substr(0,command.find_first_of(L" \t"));const auto slash=out.path.find_last_of(L"\\/"),dot=out.path.find_last_of(L'.');if(dot==out.path.npos||(slash!=out.path.npos&&dot<slash)){out.path.clear();out.detail=L"Unquoted or extensionless module candidates remain advisory; reveal details to inspect them.";return out;}}
 if(out.path.find(L'"')!=out.path.npos||!startup_recovery::storage::path(out.path)){out.path.clear();out.detail=L"A relative or malformed executable needs its original logon-host context.";return out;}out.state=State::Known;out.error=0;out.detail=L"Explicit executable path observed; no command, arguments or target code was executed.";return out;
}
}
