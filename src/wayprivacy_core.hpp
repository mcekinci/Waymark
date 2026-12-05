#pragma once
// WayPrivacy: the per-user switches of OFGB (github.com/xM4ddy/OFGB, the Unlicense) that turn off ads and suggestions in
// Windows 10 and 11. Everything is under HKEY_CURRENT_USER, so no administrator rights are needed. Before a change is
// written, the old value (or that there was none) is kept in %LOCALAPPDATA%\Waymark\WayPrivacy\undo.txt, so Undo puts back
// exactly what was there. Registry access goes through `read` and `write`, which tests replace.
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>
#pragma comment(lib,"advapi32.lib")
namespace wayprivacy {
constexpr const wchar_t* Base=L"Software\\Microsoft\\Windows\\CurrentVersion\\";
struct Value {const wchar_t* key;const wchar_t* name;DWORD off,on;};
struct Switch {const wchar_t* group;const wchar_t* label;const wchar_t* detail;std::vector<Value> values;};
inline const std::vector<Switch>& switches(){static const std::vector<Switch> all={
 {L"Start and search",L"Start menu recommendations",L"Suggested apps and websites in Start.",{{L"Explorer\\Advanced",L"Start_IrisRecommendations",0,1}}},
 {L"Start and search",L"Notification suggestions",L"Suggestions to turn notifications off or on.",{{L"Notifications\\Settings\\Windows.ActionCenter.SmartOptOut",L"Enabled",0,1}}},
 {L"Lock screen and setup",L"Lock screen tips and ads",L"Fun facts and tips over the lock screen picture.",{{L"ContentDeliveryManager",L"RotatingLockScreenOverlayEnabled",0,1},{L"ContentDeliveryManager",L"SubscribedContent-338387Enabled",0,1}}},
 {L"Lock screen and setup",L"\"Finish setting up\" reminders",L"The screen that asks to finish setting up the PC after updates.",{{L"UserProfileEngagement",L"ScoobeSystemSettingEnabled",0,1}}},
 {L"Lock screen and setup",L"Welcome experience",L"What's new screens after updates and sign-in.",{{L"ContentDeliveryManager",L"SubscribedContent-310093Enabled",0,1}}},
 {L"File Explorer and Settings",L"File Explorer ads",L"OneDrive and Microsoft 365 notices in File Explorer.",{{L"Explorer\\Advanced",L"ShowSyncProviderNotifications",0,1}}},
 {L"File Explorer and Settings",L"Suggested content in Settings",L"Suggestions shown inside the Settings app.",{{L"ContentDeliveryManager",L"SubscribedContent-338393Enabled",0,1},{L"ContentDeliveryManager",L"SubscribedContent-353694Enabled",0,1},{L"ContentDeliveryManager",L"SubscribedContent-353696Enabled",0,1}}},
 {L"File Explorer and Settings",L"General tips and suggestions",L"Tips while you use Windows.",{{L"ContentDeliveryManager",L"SubscribedContent-338389Enabled",0,1}}},
 {L"Advertising",L"Personalized ads",L"Apps may use the advertising ID to show personalized ads.",{{L"AdvertisingInfo",L"Enabled",0,1}}},
 {L"Advertising",L"Tailored experiences",L"Tips and offers based on diagnostic data.",{{L"Privacy",L"TailoredExperiencesWithDiagnosticDataEnabled",0,1}}}};
 return all;}
// Replaceable for tests. read only accepts DWORDs. A null value passed to write deletes it.
inline std::function<bool(const std::wstring&,const std::wstring&,DWORD&)> read=[](const std::wstring& key,const std::wstring& name,DWORD& v){DWORD size=sizeof(v);
 return RegGetValueW(HKEY_CURRENT_USER,(std::wstring(Base)+key).c_str(),name.c_str(),RRF_RT_REG_DWORD,nullptr,&v,&size)==ERROR_SUCCESS;};
inline std::function<bool(const std::wstring&,const std::wstring&,const DWORD*)> write=[](const std::wstring& key,const std::wstring& name,const DWORD* v){const auto path=std::wstring(Base)+key;
 if(!v){const LSTATUS s=RegDeleteKeyValueW(HKEY_CURRENT_USER,path.c_str(),name.c_str());return s==ERROR_SUCCESS||s==ERROR_FILE_NOT_FOUND;}
 return RegSetKeyValueW(HKEY_CURRENT_USER,path.c_str(),name.c_str(),REG_DWORD,v,sizeof(*v))==ERROR_SUCCESS;};
// Look up any value type so callers can distinguish a missing value from a read failure.
inline std::function<LSTATUS(const std::wstring&,const std::wstring&)> lookup=[](const std::wstring& key,const std::wstring& name){
 return RegGetValueW(HKEY_CURRENT_USER,(std::wstring(Base)+key).c_str(),name.c_str(),RRF_RT_ANY,nullptr,nullptr,nullptr);};
// Off when every value it writes holds its "off" number; a missing value is Windows' default, which shows the ads.
inline bool matches(const Switch& s,bool off){for(auto& v:s.values){DWORD now=0;if(!read(v.key,v.name,now)||now!=(off?v.off:v.on))return false;}return true;}
inline bool isOff(const Switch& s){return matches(s,true);}
inline std::wstring journal(){wchar_t local[32768]{};const DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768);
 return n&&n<32768?std::wstring(local)+L"\\Waymark\\WayPrivacy\\undo.txt":L"";}
// Share the journal's lock across processes. Closing the handle releases it even if a window exits.
class JournalLock {
 HANDLE handle=INVALID_HANDLE_VALUE;
public:
 JournalLock()=default;
 JournalLock(const JournalLock&)=delete;
 JournalLock& operator=(const JournalLock&)=delete;
 ~JournalLock(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
 bool acquire(const std::wstring& path,std::wstring& why){
  std::error_code error;
  std::filesystem::create_directories(std::filesystem::path(path).parent_path(),error);
  const auto lockPath=path+L".lock";
  if(!error){
   constexpr unsigned retries=16;
   for(unsigned attempt=0;;++attempt){
    handle=CreateFileW(lockPath.c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(handle!=INVALID_HANDLE_VALUE)return true;
    if(GetLastError()!=ERROR_SHARING_VIOLATION)break;
    if(attempt==retries){why=L"Another WayPrivacy window is applying or undoing changes.";return false;}
    Sleep(25);
   }
  }
  why=L"The Undo record could not be locked, so nothing was changed.";return false;
 }
};
struct Saved {std::wstring key,name;bool had=false;DWORD value=0,next=0;};
constexpr wchar_t JournalVersion[]=L"WayPrivacy 3";
constexpr wchar_t LegacyUndo[]=L"The older Undo record lacks the applied values needed for safe Undo.";
enum class UndoRecord { Unavailable, Legacy, Ready };
inline bool legacyRecord(const std::wstring& line){
 return line.rfind(L"0\t",0)==0||line.rfind(L"1\t",0)==0;}
// A staging file with an applied or in-progress write takes precedence over the previous Apply.
inline bool hasPendingWrites(const std::wstring& stage){
 std::wifstream in(stage,std::ios::binary);std::wstring line;
 if(!std::getline(in,line)||line!=JournalVersion)return false;
 while(std::getline(in,line))if(line.size()>1&&line[1]==L' '&&(line[0]==L'1'||line[0]==L'2'))return true;
 return false;}
inline UndoRecord undoRecord(){
 const auto path=journal();
 if(path.empty())return UndoRecord::Unavailable;
 if(hasPendingWrites(path+L".pending"))return UndoRecord::Ready;
 std::wifstream in(path,std::ios::binary);std::wstring line;
 if(std::getline(in,line)){
  if(line==JournalVersion||line==L"WayPrivacy 2")return UndoRecord::Ready;
  if(legacyRecord(line))return UndoRecord::Legacy;
 }
 return UndoRecord::Unavailable;}
// Record each original value and flush its in-progress marker before making a registry write.
inline bool apply(const std::vector<std::pair<size_t,bool>>& wanted,std::wstring& why){
 const auto path=journal();if(path.empty()){why=L"The undo record could not be saved, so nothing was changed.";return false;}
 JournalLock lock;if(!lock.acquire(path,why))return false;
 std::vector<Saved> before;bool ok=true;
 for(auto& [index,off]:wanted){if(index>=switches().size())continue;
  for(auto& v:switches()[index].values){Saved s{v.key,v.name};s.had=read(v.key,v.name,s.value);
   if(!s.had){
    const LSTATUS status=lookup(v.key,v.name);
    if(status!=ERROR_FILE_NOT_FOUND){ok=false;why=std::wstring(v.name)+(status==ERROR_SUCCESS
      ?L" has an unexpected type and was left unchanged.":L" could not be read and was left unchanged.");continue;}}
   s.next=off?v.off:v.on;
   if(!s.had||s.value!=s.next)before.push_back(std::move(s));}}
 if(before.empty())return ok;
 const auto stage=path+L".pending";
 if(hasPendingWrites(stage)){why=L"An interrupted Apply still has an Undo record. Undo it before applying more changes.";return false;}
 std::wofstream out(stage,std::ios::binary|std::ios::trunc);
 out<<JournalVersion<<L'\n';
 std::vector<std::streampos> marks;marks.reserve(before.size());
 for(const auto& s:before){marks.push_back(out.tellp());out<<L"0 "<<s.had<<L' '<<s.value<<L' '<<s.next<<L' '<<s.key<<L'\t'<<s.name<<L'\n';}
 out.flush();
 if(!out){why=L"The undo record could not be saved, so nothing was changed.";return false;}
 bool any=false;
 auto mark=[&](size_t i,wchar_t state){out.seekp(marks[i]);out<<state;out.flush();return bool(out);};
 for(size_t i=0;i<before.size();++i){const auto& s=before[i];
  if(!mark(i,L'2')){
   out.close();
   if(!any)DeleteFileW(stage.c_str());
   why=L"The Undo record could not be updated before writing "+s.name+L".";return false;}
  const bool written=write(s.key,s.name,&s.next);
  if(!mark(i,written?L'1':L'0')){
   const bool reverted=!written||write(s.key,s.name,s.had?&s.value:nullptr);
   out.close();
   if(!any&&reverted)DeleteFileW(stage.c_str());
   why=L"The Undo record could not be updated for "+s.name+L".";
   if(written)why+=reverted?L" The registry change was rolled back.":L" The registry change could not be rolled back.";
   return false;}
  if(written)any=true;
  else{ok=false;why=L"Windows did not accept "+s.name+L".";}}
 out.close();
 if(!any)DeleteFileW(stage.c_str());
 else if(!out||!MoveFileExW(stage.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
  why=L"The new Undo record could not replace the previous one. Undo can retry saving it.";return false;}
 return ok;}
// Puts back every value of the last Apply, deleting the ones that were not there; the record goes once all are back.
inline bool undo(std::wstring& why){
 const auto path=journal();
 if(path.empty()){why=L"There is nothing to undo.";return false;}
 JournalLock lock;if(!lock.acquire(path,why))return false;
 const auto stage=path+L".pending";
 if(hasPendingWrites(stage)&&!MoveFileExW(stage.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
  why=L"The interrupted Undo record could not replace the previous one.";return false;}
 std::wfstream in(path,std::ios::in|std::ios::out|std::ios::binary);if(!in){why=L"There is nothing to undo.";return false;}
 std::wstring line;std::getline(in,line);
 const bool currentVersion=line==JournalVersion;
 if(!currentVersion&&line!=L"WayPrivacy 2"){why=legacyRecord(line)?LegacyUndo:L"This Undo record could not be read.";return false;}
 bool ok=true;std::wstring conflicts,interrupted;
 for(;;){
  const auto mark=in.tellg();
  if(!std::getline(in,line))break;
  std::wistringstream f(line);int applied=0;Saved s;
  if(!(f>>applied>>s.had>>s.value>>s.next)||f.get()!=L' '||!std::getline(f,s.key,L'\t')||!std::getline(f,s.name)){
   ok=false;why=L"The Undo record could not be read.";break;}
  if(applied==0)continue;
  if(applied!=1&&!(currentVersion&&applied==2)){ok=false;why=L"The Undo record could not be read.";break;}
  DWORD current=0;const bool had=read(s.key,s.name,current);
  const LSTATUS status=had?ERROR_SUCCESS:lookup(s.key,s.name);
  if(status!=ERROR_SUCCESS&&status!=ERROR_FILE_NOT_FOUND){ok=false;why=L"Windows could not read "+s.name+L".";continue;}
  const bool restored=s.had?(had&&current==s.value):status==ERROR_FILE_NOT_FOUND;
  if(!restored&&(!had||current!=s.next)){
   auto& unresolved=applied==2?interrupted:conflicts;
   if(!unresolved.empty())unresolved+=L", ";unresolved+=s.name;continue;}
  if(!restored&&!write(s.key,s.name,s.had?&s.value:nullptr)){ok=false;why=L"Windows did not accept "+s.name+L".";continue;}
  const auto next=in.tellg();
  in.seekp(mark);in<<L'0';in.flush();in.seekg(next);
  if(!in){ok=false;why=L"The Undo record could not be updated.";break;}
 }
 if(in.bad()&&ok){ok=false;why=L"The Undo record could not be read.";}
 if(!conflicts.empty()){if(!ok)why+=L" ";why+=L"Changed since Apply: "+conflicts+L".";ok=false;}
 if(!interrupted.empty()){if(!ok)why+=L" ";why+=L"Interrupted Apply could not be verified for "+interrupted+L".";ok=false;}
 in.close();if(ok)DeleteFileW(path.c_str());return ok;}
inline bool canUndo(){return undoRecord()==UndoRecord::Ready;}
}
