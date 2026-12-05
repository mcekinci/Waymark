#include "../src/support_tools.cpp"
#include <iostream>
// Waymark Support handles portable maintenance and reports problems through a TaskDialog.
static TASKDIALOGCONFIG seen{};static int shown=0;static std::wstring seenInstruction,seenContent;
static HRESULT WINAPI probe(const TASKDIALOGCONFIG*c,int*pressed,int*,BOOL*){seen=*c;seenInstruction=c->pszMainInstruction;seenContent=c->pszContent?c->pszContent:L"";++shown;*pressed=IDOK;return S_OK;}
int main(){bool ok=true;ui::taskDialog=probe;
 SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",nullptr);SetEnvironmentVariableW(L"WAYMARK_RUNTIME_ROOT",nullptr);
 for(auto name:{L"sensors",L"crash",L"data",L"partitions"}){
  const wchar_t* args[]={L"WaymarkSupport.exe",L"--open",name};
  ok=dispatch(3,args)==2&&shown==0&&ok;
 }
 const int remove=removeFromPc();const bool removal=remove==3&&shown==1&&seenInstruction==L"Nothing to remove."&&seenContent.find(L"portable edition")!=std::wstring::npos;
 if(!removal)std::cout<<"FAIL Remove from this PC outside the portable edition explains itself\n";ok=ok&&removal;
 const int fix=repair();const bool repaired=fix==3&&shown==2&&seenInstruction==L"Nothing to repair.";
 if(!repaired)std::cout<<"FAIL Repair outside the portable edition explains itself\n";ok=ok&&repaired;
 tell(L"Could not open X.",L"",TD_WARNING_ICON);const bool plain=shown==3&&seen.pszContent==nullptr&&seen.pszMainIcon==TD_WARNING_ICON;
 if(!plain)std::cout<<"FAIL an empty content line is left out\n";ok=ok&&plain;
 ui::taskDialog=TaskDialogIndirect;
 std::cout<<(ok?"PASS":"FAIL")<<" Waymark Support rejects retired routes and reports portable maintenance problems as TaskDialogs\n";return ok?0:1;}
