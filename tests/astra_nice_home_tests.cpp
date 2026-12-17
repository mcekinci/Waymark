#include "../src/home_findings.hpp"
#include <cstdio>

static std::wstring displayed;
static int answer=IDCANCEL;
static HRESULT WINAPI capture(const TASKDIALOGCONFIG* c,int* result,int*,BOOL*){
 displayed=c->pszContent?c->pszContent:L"";
 if(c->nDefaultButton!=IDCANCEL)return E_FAIL;
 *result=answer==IDCANCEL?IDCANCEL:c->pButtons[0].nButtonID;
 return S_OK;
}
int main(){
 home_findings::Board board;
 job_findings::Finding finding;finding.tool=L"WDIAG";
 for(int i=0;i<12;++i)finding.summary+=L"Check the recorded temperature and clock speed before continuing. ";
 finding.summary+=L"The final sample exceeds the expected range.";
 board.top.push_back(finding);
 std::wstring opened;
 home_findings::Host host;host.open=[&](const std::wstring& tool){opened=tool;};
 ui::taskDialog=capture;
 home_findings::command(home_findings::RowId,BN_CLICKED,board,host);
 if(displayed!=finding.summary||!opened.empty()){
  std::puts("Activating a finding should show its full summary, with Close as the default.");
  return 1;
 }
 answer=1;home_findings::command(home_findings::RowId,BN_CLICKED,board,host);
 if(opened!=finding.tool){std::puts("Open tool should still be available from the saved finding.");return 1;}
 const auto& b=board;
 if(home_findings::height(b,680)-home_findings::height(b,900)!=70){
  std::puts("The narrow Findings card needs space for the second header line and a two-line summary.");
  return 1;
 }
 return 0;
}
