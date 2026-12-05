// WayPrivacy core against a stand-in registry: state, apply, the undo record, and undo putting back exactly what was there.
#define WAYPRIVACY_TEST
#include "../src/wayprivacy.cpp"

static std::wstring closePrompt;
static HRESULT WINAPI confirm(const TASKDIALOGCONFIG* dialog,int* button,int*,BOOL*){
 *button=dialog->pButtons[0].nButtonID;
 if(*button==IDOK){closePrompt=dialog->pszContent;*button=IDCANCEL;}
 return S_OK;
}
static std::wstring label(HWND window){wchar_t text[64]{};GetWindowTextW(window,text,64);return text;}
#include <cstdio>
#include <iterator>
#include <map>
int main(){int failures=0;auto check=[&](bool ok,const char* what){if(!ok){std::printf("FAIL %s\n",what);++failures;}};
 std::map<std::wstring,DWORD> reg;bool refuse=false;std::wstring refusedName,unreadableName;
 wayprivacy::read=[&](const std::wstring& k,const std::wstring& n,DWORD& v){auto it=reg.find(k+L"|"+n);if(n==unreadableName||it==reg.end())return false;v=it->second;return true;};
 wayprivacy::write=[&](const std::wstring& k,const std::wstring& n,const DWORD* v){if(refuse||n==refusedName)return false;if(v)reg[k+L"|"+n]=*v;else reg.erase(k+L"|"+n);return true;};
 std::map<std::wstring,std::wstring> texts; // values of another type (REG_SZ) that read() cannot see
 wayprivacy::lookup=[&](const std::wstring& k,const std::wstring& n)->LSTATUS{
  if(n==unreadableName)return ERROR_ACCESS_DENIED;
  return reg.count(k+L"|"+n)||texts.count(k+L"|"+n)?ERROR_SUCCESS:ERROR_FILE_NOT_FOUND;};
 wchar_t tmp[MAX_PATH]{};GetTempPathW(MAX_PATH,tmp);const std::wstring root=std::wstring(tmp)+L"wayprivacy-test-"+std::to_wstring(GetCurrentProcessId());
 SetEnvironmentVariableW(L"LOCALAPPDATA",root.c_str());
 const auto& all=wayprivacy::switches();check(all.size()==10,"the ten per-user OFGB switches");
 for(auto& s:all)for(auto& v:s.values)check(v.off==0&&v.on==1,"each value is 0 for off and 1 for on, as OFGB writes it");
 check(!wayprivacy::isOff(all[0]),"a missing value is Windows' default: ads on");
 const size_t settings=6; // three values
 reg[std::wstring(all[settings].values[0].key)+L"|"+all[settings].values[0].name]=0;check(!wayprivacy::isOff(all[settings]),"a switch is off only when all its values are off");
 reg[std::wstring(all[8].values[0].key)+L"|"+all[8].values[0].name]=7; // an odd value that was there before
 std::wstring why;check(wayprivacy::apply({{0,true},{settings,true},{8,true}},why)&&wayprivacy::isOff(all[0])&&wayprivacy::isOff(all[settings])&&wayprivacy::isOff(all[8]),"apply turns the chosen switches off");
 check(wayprivacy::canUndo(),"apply leaves an undo record");
 check(wayprivacy::undo(why)&&!wayprivacy::canUndo(),"undo uses the record and removes it");
 check(reg.count(std::wstring(all[0].values[0].key)+L"|"+all[0].values[0].name)==0,"undo deletes a value that was not there");
 check(reg[std::wstring(all[8].values[0].key)+L"|"+all[8].values[0].name]==7&&reg[std::wstring(all[settings].values[0].key)+L"|"+all[settings].values[0].name]==0,"undo puts back the exact old values");
 check(wayprivacy::apply({{0,true}},why)&&wayprivacy::apply({{0,false}},why),"a switch can be turned back on");
 DWORD v=9;check(wayprivacy::read(all[0].values[0].key,all[0].values[0].name,v)&&v==1,"turning on writes 1");
 refuse=true;check(!wayprivacy::apply({{0,false},{1,true}},why)&&!why.empty(),"a refused write is reported");refuse=false;
 check(wayprivacy::canUndo()&&wayprivacy::undo(why)&&wayprivacy::isOff(all[0]),
       "a fully refused Apply preserves the earlier Undo record");
 refuse=true;check(!wayprivacy::apply({{1,true}},why)&&!wayprivacy::canUndo(),"a refused first Apply leaves Undo unavailable");refuse=false;
 const auto& first=all[0].values[0];const auto firstKey=std::wstring(first.key)+L"|"+first.name;
 const auto& second=all[1].values[0];const auto secondKey=std::wstring(second.key)+L"|"+second.name;
 reg.erase(firstKey);
 check(wayprivacy::apply({{0,true}},why),"create a value before simulating a failed lookup");
 unreadableName=first.name;
 check(!wayprivacy::undo(why)&&wayprivacy::canUndo()&&reg.count(firstKey)&&why.find(first.name)!=std::wstring::npos,
       "Undo reports an unreadable value and keeps the record");
 unreadableName.clear();
 check(wayprivacy::undo(why)&&!reg.count(firstKey),"Undo can retry after reads are restored");
 const auto mockWrite=wayprivacy::write;
 bool stagedBeforeWrite=false;
 wayprivacy::write=[&](const std::wstring& k,const std::wstring& n,const DWORD* value){
  std::wifstream staged(wayprivacy::journal()+L".pending",std::ios::binary);std::wstring header,entry;
  stagedBeforeWrite=std::getline(staged,header)&&std::getline(staged,entry)&&entry.rfind(L"2 ",0)==0;
  return mockWrite(k,n,value);};
 check(wayprivacy::apply({{0,true}},why)&&stagedBeforeWrite,"Apply records an in-progress entry before writing Windows");
 wayprivacy::write=mockWrite;
 check(wayprivacy::undo(why)&&!reg.count(firstKey),"the recorded write can be undone");
 const auto stage=wayprivacy::journal()+L".pending";
 HANDLE blocked=INVALID_HANDLE_VALUE;bool locked=false;
 wayprivacy::write=[&](const std::wstring& k,const std::wstring& n,const DWORD* value){
  if(value){
   blocked=CreateFileW(stage.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                       nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
   if(blocked!=INVALID_HANDLE_VALUE){
    OVERLAPPED range{};range.Offset=DWORD(std::wstring(L"WayPrivacy 3\n").size());
    locked=LockFileEx(blocked,LOCKFILE_EXCLUSIVE_LOCK|LOCKFILE_FAIL_IMMEDIATELY,0,1,0,&range)!=FALSE;}
  }
  return mockWrite(k,n,value);};
 const bool appliedWithLockedRecord=wayprivacy::apply({{0,true}},why);
 if(blocked!=INVALID_HANDLE_VALUE)CloseHandle(blocked);
 wayprivacy::write=mockWrite;
 check(locked&&!appliedWithLockedRecord&&!reg.count(firstKey)&&why.find(L"rolled back")!=std::wstring::npos,
       "a journal update failure rolls back the registry write immediately");
 {std::wofstream out(wayprivacy::journal()+L".pending",std::ios::binary);
  out<<L"WayPrivacy 3\n2 0 0 0 "<<first.key<<L'\t'<<first.name<<L'\n';}
 reg[firstKey]=7;
 check(wayprivacy::canUndo()&&!wayprivacy::undo(why)&&why.find(L"Interrupted Apply")!=std::wstring::npos&&reg[firstKey]==7,
       "Undo keeps and reports an interrupted write when the value does not match either recorded state");
 reg[firstKey]=0;
 check(wayprivacy::undo(why)&&!reg.count(firstKey)&&!wayprivacy::canUndo(),"Undo recovers an interrupted write that matches Apply");
 check(wayprivacy::apply({{0,true},{1,true}},why),"write two values before testing Undo conflicts");
 reg[firstKey]=7;
 check(!wayprivacy::undo(why)&&why.find(first.name)!=std::wstring::npos&&reg[firstKey]==7&&!reg.count(secondKey),
       "Undo preserves a newer value, reports it, and restores the other entry");
 reg[firstKey]=0;reg[secondKey]=0;
 check(wayprivacy::undo(why)&&!reg.count(firstKey)&&reg.count(secondKey),"Undo retry only visits values it has not already restored");
 reg.erase(secondKey);
 {const auto key=std::wstring(all[9].values[0].key)+L"|"+all[9].values[0].name;texts[key]=L"set by policy";
  check(!wayprivacy::apply({{9,true}},why)&&why.find(L"unexpected type")!=std::wstring::npos&&reg.count(key)==0&&texts[key]==L"set by policy","a value of another type is left unchanged, not overwritten and later deleted by Undo");texts.clear();}
 // Native controls use the same in-memory registry as the core cases above.
 reg.clear();check(wayprivacy::apply({{0,true}},why),"seed last Apply");
 ui::taskDialog=confirm;
 INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);
 WNDCLASSW cls{};cls.hInstance=GetModuleHandleW(nullptr);cls.lpfnWndProc=proc;cls.lpszClassName=L"WayPrivacyUndoFixture";RegisterClassW(&cls);
 HWND w=CreateWindowW(cls.lpszClassName,L"",WS_OVERLAPPEDWINDOW|WS_VSCROLL,0,0,900,820,nullptr,nullptr,cls.hInstance,nullptr);
 if(!w)return 2;
 {std::wofstream out(wayprivacy::journal(),std::ios::binary|std::ios::trunc);
  out<<L"0\t0\t"<<first.key<<L'\t'<<first.name<<L'\n';}
 app.bannerText.clear();sync();
 check(!IsWindowEnabled(app.undo)&&app.bannerText.find(L"older")!=std::wstring::npos,
       "an older Undo record disables the button and explains why");
 check(!wayprivacy::undo(why)&&why.find(L"older")!=std::wstring::npos,"direct Undo explains the older record too");
 {std::wofstream out(wayprivacy::journal(),std::ios::binary|std::ios::trunc);
  out<<L"WayPrivacy 2\n1 0 0 0 "<<first.key<<L'\t'<<first.name<<L'\n';}
 sync();
 check(IsWindowEnabled(app.undo)&&app.bannerText.find(L"older")==std::wstring::npos,
       "a version 2 record enables Undo and clears the old-record explanation");
 SendMessageW(app.toggles[0],BM_CLICK,0,0); // Undo will make this staged On the current state.
 SendMessageW(app.toggles[1],BM_CLICK,0,0); // Unrelated staged Off still needs Apply.
 check(changes()==2,"two choices are staged before Undo");
 refuse=true;SendMessageW(app.undo,BM_CLICK,0,0);refuse=false;
 check(changes()==2&&app.bannerLevel==3&&wayprivacy::canUndo(),"a failed Undo reports the failure and keeps both choices staged");
 SendMessageW(app.undo,BM_CLICK,0,0);
 check(app.shown[0]&&wanted(0)&&label(app.status[0])==L"On","Undo satisfies the staged choice on the reverted switch");
 check(app.shown[1]&&!wanted(1)&&label(app.status[1])==L"On → Off after Apply","Undo preserves the unrelated choice and pending chip");
 check(changes()==1&&IsWindowEnabled(app.apply)&&label(app.apply)==L"Apply 1 change","Apply counts the remaining edit");
 SendMessageW(app.toggles[0],BM_CLICK,0,0);
 refusedName=second.name;
 SendMessageW(app.apply,BM_CLICK,0,0);
 check(!app.shown[0]&&!wanted(0)&&app.shown[1]&&!wanted(1)&&changes()==1&&app.bannerLevel==3,
       "partial Apply clears the successful change and keeps the refused change staged");
 refusedName.clear();
 reg[secondKey]=0;
 check(wayprivacy::undo(why)&&reg.count(secondKey)&&reg[secondKey]==0,"Undo skips an Apply write that failed");
 for(const auto& value:all[settings].values)reg[std::wstring(value.key)+L"|"+value.name]=0;
 refreshState();sync();
 SendMessageW(app.toggles[settings],BM_CLICK,0,0);
 refusedName=all[settings].values[1].name;
 SendMessageW(app.apply,BM_CLICK,0,0);
 check(app.shown[settings]&&wanted(settings)&&changes()==1&&label(app.status[settings])==L"Retry Apply",
       "a partially written group remains staged even when Windows already shows it as On");
 SendMessageW(w,WM_CLOSE,0,0);
 check(IsWindow(w)&&closePrompt==L"Closing discards pending edits. Changes already applied stay in Windows.",
       "closing after partial Apply explains that applied changes stay in Windows");
 refusedName.clear();SendMessageW(app.apply,BM_CLICK,0,0);
 check(changes()==0&&wayprivacy::matches(all[settings],false),"retry finishes the group and clears its pending choice");
 DestroyWindow(w);
 reg.clear();
 check(wayprivacy::apply({{0,true}},why),"seed the Undo record before lock contention");
 const auto path=wayprivacy::journal();
 const auto lockPath=path+L".lock";
 const auto record=[&]{
  std::ifstream in(path,std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),{});
 };
 const auto savedRecord=record();
 const auto savedReg=reg;
 HANDLE transaction=CreateFileW(lockPath.c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
 check(transaction!=INVALID_HANDLE_VALUE&&!savedRecord.empty(),"hold the journal lock with an Undo record present");
 if(transaction!=INVALID_HANDLE_VALUE){
  const auto mockRead=wayprivacy::read;
  unsigned reads=0;
  wayprivacy::read=[&](const std::wstring& k,const std::wstring& n,DWORD& value){++reads;return mockRead(k,n,value);};
  const std::wstring busy=L"Another WayPrivacy window is applying or undoing changes.";
  why.clear();
  const auto started=GetTickCount64();
  check(!wayprivacy::apply({{1,true}},why)&&why==busy,"Apply reports journal lock contention");
  check(GetTickCount64()-started>=100,"Apply waits briefly before reporting contention");
  why.clear();
  check(!wayprivacy::undo(why)&&why==busy,"Undo reports journal lock contention");
  check(reads==0&&reg==savedReg&&record()==savedRecord&&!std::filesystem::exists(path+L".pending"),
        "lock contention leaves the registry and journal untouched");
  wayprivacy::read=mockRead;
  CloseHandle(transaction);
 }
 check(wayprivacy::undo(why)&&!reg.count(firstKey)&&!wayprivacy::canUndo(),"Undo succeeds after the journal lock is released");
 std::error_code ignored;std::filesystem::remove_all(root,ignored);
 std::printf("%s WayPrivacy core and native Undo: %d failures\n",failures?"FAIL":"PASS",failures);return failures?1:0;}
