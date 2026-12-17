#include "log_tail.hpp"
#include "tool_links.hpp"
#include "offline_windows.hpp"
#include "recovery_report.hpp"
#include "bench_log.hpp"
#include "registry_viewer.hpp"
#include "account_recovery_ui.hpp"
#include "progress_card.hpp"
#include <atomic>
#include <dbt.h>
#include <memory>
#include <thread>
#include <optional>
static NativeFS fs;
// Three steps: 1 choose the Windows installation (cards), 2 read-only diagnosis, 3 repair with the existing engine.
static HWND targetEdit,sourceEdit,folderEdit,modeCombo,previewEdit,statusLabel,progress,heading,subtitle,sourceLabel,folderLabel,stepper,installList,checkList,listLabel,checkLabel,modeLabel;
static HANDLE child=nullptr;static std::wstring reportPath,outputPath;static bool nativeProcess=false;
static HANDLE servicingTarget=INVALID_HANDLE_VALUE,servicingSource=INVALID_HANDLE_VALUE;
static int step=0,tone=0;static void recoveryLayout(HWND w);
static recovery_report::SessionSave sessionReport;
struct Install{std::wstring windows;offline_windows::Facts facts;bool running=false,locked=false;};
static std::vector<Install> installs;static std::vector<offline_windows::Check> checks;
struct Diagnosis {Install install;int recommended=0;std::vector<offline_windows::Check> result;std::atomic<bool>done{false};bool failed=false;};
static std::shared_ptr<Diagnosis> diagnosis;static bool closeAfterDiagnosis=false;
static void diagnosisEnabled(HWND w,bool yes){for(int id:{20,30,205,206,207,209,214,220,221})EnableWindow(GetDlgItem(w,id),yes);}
static std::wstring text(HWND c){int n=GetWindowTextLengthW(c);std::wstring s(n+1,L'\0');GetWindowTextW(c,s.data(),n+1);s.resize(n);return s;}
// The activity bar under the status banner (no total is known): the shared indeterminate bar, swept by timer 4.
static int busySweep=0;static void busyBar(HWND w,bool on){busySweep=0;ShowWindow(progress,on?SW_SHOWNA:SW_HIDE);if(on)SetTimer(w,4,120,nullptr);else KillTimer(w,4);}
static void say(int level,const std::wstring&message){tone=sessionReport.pending&&level<2?2:level;const auto display=sessionReport.pending?message+L" Session report could not be saved. Use Export session report.":message;SetWindowTextW(statusLabel,display.c_str());InvalidateRect(statusLabel,nullptr,FALSE);}
// Questions and errors are TaskDialogs through the house seam (ui::taskDialog). Cancel is the default button and Esc.
static bool confirm(HWND w,const wchar_t*instruction,const std::wstring&content,const wchar_t*yes,bool warn=true){
 if(warn)return ui::ask(w,L"Windows Recovery",instruction,content.c_str(),L"",{IDOK,yes},L"Cancel")==IDOK;
 TASKDIALOG_BUTTON buttons[]={{IDOK,yes},{IDCANCEL,L"Cancel"}};TASKDIALOGCONFIG c{};c.cbSize=sizeof(c);c.hwndParent=w;c.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;c.pszWindowTitle=L"Windows Recovery";c.pszMainIcon=TD_INFORMATION_ICON;c.pszMainInstruction=instruction;c.pszContent=content.c_str();c.cButtons=2;c.pButtons=buttons;c.nDefaultButton=IDCANCEL;return ui::askConfig(c)==IDOK;}
static void notify(HWND w,const wchar_t*instruction,const wchar_t*content){ui::notify(w,L"Windows Recovery",instruction,content);}
// Hairlines and quiet fills: `percent` of the way from white to `toward` (the muted ink unless given); the system text colour in High Contrast.
static COLORREF soften(int percent,COLORREF toward=ui::muted){if(ui::highContrast)return GetSysColor(COLOR_WINDOWTEXT);const auto mix=[percent](int a,int b){return a+(b-a)*percent/100;};return RGB(mix(GetRValue(ui::white),GetRValue(toward)),mix(GetGValue(ui::white),GetGValue(toward)),mix(GetBValue(ui::white),GetBValue(toward)));}
static std::wstring systemDir(){wchar_t b[32768];UINT n=GetSystemDirectoryW(b,32768);return n&&n<32768?std::wstring(b,n):L"";}
static bool native(){auto a=DetectArchitecture(GetProcAddress,GetModuleHandleW);
#ifdef _WIN64
 return a==SuiteArchitecture::X64;
#else
 return a==SuiteArchitecture::X86;
#endif
}
static bool writeUTF8(const std::wstring& path,const std::wstring& text,bool append=false){
 const auto value=report_privacy::forDestination(path,text);
 HANDLE h=CreateFileW(path.c_str(),append?FILE_APPEND_DATA:GENERIC_WRITE,FILE_SHARE_READ,nullptr,append?OPEN_EXISTING:CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(h==INVALID_HANDLE_VALUE)return false;
 int n=WideCharToMultiByte(CP_UTF8,0,value.c_str(),(int)value.size(),nullptr,0,nullptr,nullptr);std::string bytes(n,'\0');WideCharToMultiByte(CP_UTF8,0,value.c_str(),(int)value.size(),bytes.data(),n,nullptr,nullptr);DWORD wrote=0;bool ok=WriteFile(h,bytes.data(),n,&wrote,nullptr)&&wrote==(DWORD)n;CloseHandle(h);return ok;
}
static HWND edit(HWND w,int id,bool multi=false){auto c=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|(multi?ES_MULTILINE|ES_READONLY|WS_VSCROLL:ES_AUTOHSCROLL),0,0,1,1,w,(HMENU)(INT_PTR)id,nullptr,nullptr);SendMessageW(c,WM_SETFONT,(WPARAM)ui::body,FALSE);if(multi){SendMessageW(c,EM_SETLIMITTEXT,0,0);ui::modern(c);ui::plain(c);}else ui::field(c);return c;} // multi: no 32K cap, showTail appends with EM_REPLACESEL, which obeys the limit
static HWND combo(HWND w,int id){auto c=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)id,nullptr,nullptr);SendMessageW(c,WM_SETFONT,(WPARAM)ui::body,FALSE);SetWindowTheme(c,L"CFD",nullptr);SendMessageW(c,CB_SETITEMHEIGHT,(WPARAM)-1,ui::d(22));ui::dropdown(c);return c;}
static int selection(){return (int)SendMessageW(modeCombo,CB_GETCURSEL,0,0);}
struct Choice {const wchar_t*label;int op; /* an Operation; or -1/-2 UEFI/BIOS boot files, -3 registry restore, -4/-5 UEFI/BIOS rebuild from scratch, -6 dead entries, -7/-8 Safe Mode on/off, -9 MBR boot code */};
static const Choice choices[]={{L"Verify protected system files (SFC)",int(Operation::VerifyFiles)},{L"Check component-store health (DISM)",int(Operation::CheckStore)},{L"Scan component-store health (DISM)",int(Operation::ScanStore)},
 {L"Repair protected system files (SFC)",int(Operation::RepairFiles)},{L"Repair component store from a source (DISM)",int(Operation::RepairStore)},{L"Undo pending updates (DISM revert pending actions)",int(Operation::RevertPending)},
 {L"Repair the file system (CHKDSK /F)",int(Operation::CheckDisk)},{L"Repair the file system and find bad sectors (CHKDSK /R, slow)",int(Operation::CheckSurface)},{L"Restore damaged registry files from a backup",-3},{L"Repair UEFI boot files (WinPE only)",-1},{L"Repair BIOS boot files (WinPE only)",-2},
 {L"Rebuild the UEFI boot configuration from scratch (WinPE only)",-4},{L"Rebuild the BIOS boot configuration from scratch (WinPE only)",-5},{L"Remove boot entries for Windows that no longer exist (WinPE only)",-6},
 {L"Start this Windows in Safe Mode (WinPE only)",-7},{L"Stop starting this Windows in Safe Mode (WinPE only)",-8},{L"Repair the MBR boot code (BIOS disks, WinPE only)",-9},
 {L"Check whether the disk can be converted to GPT (MBR2GPT, WinPE only)",-10},{L"Convert the disk from MBR to GPT (MBR2GPT, WinPE only)",-11}};
static int chosen(){const int i=selection();return i>=0&&i<int(std::size(choices))?choices[i].op:0;}
static bool bootChoice(){const int o=chosen();return o==-1||o==-2||(o<=-4&&o>=-9);}
static bool gptChoice(){const int o=chosen();return o==-10||o==-11;}
static bool bcdEditChoice(){const int o=chosen();return o<=-6&&o>=-8;}
static bool registryChoice(){return chosen()==-3;}
static bool uefiChoice(){const int o=chosen();return o==-1||o==-4||(bcdEditChoice()&&fs.File(StorePath(text(sourceEdit),true)));} // a BCD edit works on the store that is there
static bool sourceChoice(){return bootChoice()||registryChoice()||chosen()==int(Operation::RepairStore);}
static bool repairChoice(){return bootChoice()||registryChoice()||chosen()==-11||(!gptChoice()&&IsRepair(Operation(chosen())));}
static bool sfcChoice(){return chosen()==int(Operation::VerifyFiles)||chosen()==int(Operation::RepairFiles);}
static int choiceOf(int op){for(int i=0;i<int(std::size(choices));++i)if(choices[i].op==op)return i;return 0;}
static std::wstring logSuffix(){return sfcChoice()?L".sfc.log":chosen()==int(Operation::CheckDisk)||chosen()==int(Operation::CheckSurface)?L".chkdsk.log":L".dism.log";}
// Repair source for DISM: another Windows found in step 1 (not the one being repaired) fills an empty field, so nobody has to browse
// for it; the usual checks still run before anything starts. Choosing another operation clears only the value Waymark filled in.
static std::wstring autoSource;
static void sourceDefault(){const bool store=chosen()==int(Operation::RepairStore);const auto now=text(sourceEdit);
 if(!store){if(!autoSource.empty()&&now==autoSource){SetWindowTextW(sourceEdit,L"");autoSource.clear();}return;}if(!now.empty())return;
 const auto target=text(targetEdit);for(auto&i:installs)if(!i.locked&&_wcsicmp(i.windows.c_str(),target.c_str())){autoSource=i.windows;SetWindowTextW(sourceEdit,autoSource.c_str());return;}}
// The picker shows repairs by problem; modeCombo, never shown, stays the one selection that every operation reads.
enum : int {ProblemFirst=240,TaskPick=245,OpenFixes=246,ProblemCount=5};
static HWND problemButtons[ProblemCount],taskCombo;
static int problemShown=0;static bool showPeTasks=false,syncingPicker=false;
static const wchar_t*const problemNames[]={L"Won't start",L"Damaged files",L"Disk errors",L"Stuck update",L"Advanced"};
static int problemOf(int op){
 if(op==-1||op==-2||op==-4||op==-5||op==-6||op==-9)return 0;
 if(op==-7||op==-8||op==-10||op==-11)return 4;
 if(op==int(Operation::CheckDisk)||op==int(Operation::CheckSurface))return 2;
 return op==int(Operation::RevertPending)?3:1;}
static bool peOnly(int op){return op!=-3&&op<=-1&&op>=-11;}
static std::vector<int> tasksFor(int problem,bool pe,bool all,int keep){ // indexes into choices; keep is always listed
 std::vector<int> out;
 for(int i=0;i<int(std::size(choices));++i)if(problemOf(choices[i].op)==problem&&(i==keep||pe||all||!peOnly(choices[i].op)))out.push_back(i);
 return out;}
static void fillTasks(){
 if(!taskCombo)return;
 const int now=selection(),keep=now>=0&&problemOf(choices[now].op)==problemShown?now:-1;
 const auto tasks=tasksFor(problemShown,fs.WinPE(),showPeTasks,keep);size_t total=tasksFor(problemShown,true,true,-1).size();
 syncingPicker=true;SendMessageW(taskCombo,CB_RESETCONTENT,0,0);
 const auto add=[](const wchar_t*label,int value){const auto at=SendMessageW(taskCombo,CB_ADDSTRING,0,LPARAM(label));SendMessageW(taskCombo,CB_SETITEMDATA,WPARAM(at),LPARAM(value));return at;};
 LRESULT select=-1;for(int i:tasks){const auto at=add(choices[i].label,i);if(i==keep)select=at;}
 if(tasks.size()<total)add((L"Show "+std::to_wstring(total-tasks.size())+L" more that need Waymark PE").c_str(),-1);
 SendMessageW(taskCombo,CB_SETCURSEL,WPARAM(select),0);ui::choose(problemButtons,ProblemCount,problemShown);syncingPicker=false;}
static void syncPicker(){const int now=selection();if(!taskCombo||now<0)return;problemShown=problemOf(choices[now].op);fillTasks();}
static void modes(HWND w);
static void pickProblem(HWND w,int problem){
 problemShown=problem;auto tasks=tasksFor(problem,fs.WinPE(),showPeTasks,-1);
 if(tasks.empty())tasks=tasksFor(problem,true,true,-1); // PE-only problems still show what Waymark PE would run
 SendMessageW(modeCombo,CB_SETCURSEL,WPARAM(tasks.front()),0);modes(w);}
static void pickTask(HWND w){
 const auto at=SendMessageW(taskCombo,CB_GETCURSEL,0,0);if(syncingPicker||at<0)return;
 const int value=int(SendMessageW(taskCombo,CB_GETITEMDATA,WPARAM(at),0));
 if(value<0){showPeTasks=true;fillTasks();SendMessageW(taskCombo,CB_SHOWDROPDOWN,TRUE,0);return;}
 SendMessageW(modeCombo,CB_SETCURSEL,WPARAM(value),0);modes(w);}
static void openFixes(HWND w){
 wchar_t self[32768]{};const DWORD n=GetModuleFileNameW(nullptr,self,32768);std::wstring path(self,n);
 const auto cut=path.find_last_of(L"\\/");path=cut==std::wstring::npos?L"":path.substr(0,cut+1)+L"WaymarkWayFix.exe";
 if(!path.empty())tool_links::open(w,path,L"",L"WayFix");}
static void modes(HWND w){const int op=chosen();syncPicker();sourceDefault();const bool boot=bootChoice(),needs=sourceChoice(),repair=repairChoice(),disk=op==int(Operation::CheckDisk)||op==int(Operation::CheckSurface);
 SetWindowTextW(sourceLabel,boot?L"System partition (with a drive letter)":registryChoice()?L"Registry backup (empty: the copies this Windows keeps)":L"Repair files from (another Windows)");
 SendMessageW(sourceEdit,EM_SETCUEBANNER,TRUE,(LPARAM)(boot?L"System partition root, such as S:\\":registryChoice()?L"Empty uses the copies this Windows keeps":L"Another Windows folder, or choose one"));EnableWindow(sourceEdit,needs);EnableWindow(GetDlgItem(w,21),needs);
 SetWindowTextW(GetDlgItem(w,201),op==-10?L"Check disk for GPT":op==-11?L"Convert to GPT":!repair?L"Run diagnostic":op==-4||op==-5?L"Rebuild boot configuration":op==-6?L"Remove dead entries":op==-7?L"Turn on Safe Mode":op==-8?L"Turn off Safe Mode":op==-9?L"Repair boot code":boot?L"Repair boot files":registryChoice()?L"Restore registry files":op==int(Operation::RevertPending)?L"Undo pending updates":disk?L"Repair file system":L"Repair Windows files");if(repair)SetPropW(GetDlgItem(w,201),L"WaymarkDanger",(HANDLE)1);else RemovePropW(GetDlgItem(w,201),L"WaymarkDanger");InvalidateRect(GetDlgItem(w,201),nullptr,FALSE);
 EnableWindow(GetDlgItem(w,201),selection()>=0&&nativeProcess&&(!(boot||gptChoice())||fs.WinPE()));
 if(selection()<0)say(2,L"The disk layout could not be inspected. Choose the boot repair that matches this Windows.");else if(!nativeProcess)say(3,L"Use the Windows Recovery build that matches this computer (x64 or x86).");else if((boot||gptChoice())&&!fs.WinPE())say(2,L"Boot repair and MBR to GPT run only in WinPE, so the Windows that is running now is never changed.");else say(0,!repair?L"A diagnostic reads the offline installation and saves a report.":L"This repair writes to the selected offline Windows. You confirm the exact command first.");
 SetWindowTextW(previewEdit,op==-10?L"MBR2GPT /validate checks the disk that holds this Windows: at most three primary partitions, room for an EFI System Partition, and a supported Windows. Nothing is changed.":op==-11?L"MBR2GPT /convert first checks the disk, then converts its partition table to GPT in place and adds an EFI System Partition; files are not touched. Back up first. Afterwards switch the PC's firmware from Legacy/CSM to UEFI, or this Windows will not start.":op==-4||op==-5?L"The current boot configuration is backed up and moved aside, then BCDBoot builds a new one for this Windows. If BCDBoot fails, the old one is put back automatically. Use this when the boot configuration cannot be read.":op==-6?L"Boot entries that point to a lettered drive without Windows are deleted. The entry of this Windows and entries for drives without a letter are never touched. The store is backed up first.":op==-7||op==-8?L"Safe Mode starts Windows with basic drivers only, which often gets past a bad driver or update. Remember to turn it off again once the problem is fixed. The store is backed up first.":op==-9?L"For BIOS (MBR) disks only: bootsect rewrites the MBR code and the active partition's boot sector so they load the Windows boot manager. The first 4 KB of the disk and of the partition are backed up first. Partitions are not changed.":registryChoice()?L"Only registry files that the diagnosis found damaged are replaced, from the copies this Windows keeps or the backup folder you choose. Each damaged file and its logs are kept beside it, and Undo puts them back. Backup copies are often older, so recent settings or programs may be missing afterwards.":op==int(Operation::RevertPending)?L"DISM /RevertPendingActions undoes the update actions that Windows has not finished. It is the usual fix when Windows restarts in a loop after an update. Afterwards start that Windows normally and install updates again.":disk?L"CHKDSK locks the whole drive of this Windows, repairs its file system and, with /R, reads every sector. Close Explorer windows and programs that use that drive. The report folder must be on another drive.":boot?L"Boot repair uses BCDBoot with an explicit /s system partition. UEFI needs a FAT32 EFI System Partition on GPT; BIOS needs an active NTFS partition on MBR, on the same disk. The existing BCD store is backed up first. Nothing is formatted, no partition is activated and no boot sector is written.":L"Every command is shown in full and confirmed before it runs, and checked again right before it starts. Reports and tool output go to the report folder.");
 recoveryLayout(w); // the main button's caption changed with the choice
}
static void browse(HWND w,HWND field){BROWSEINFOW b{};b.hwndOwner=w;b.lpszTitle=field==targetEdit?L"Select the offline Windows folder":field==folderEdit?L"Choose a persistent report folder":bootChoice()?L"Select the mounted system partition root":L"Select a compatible source Windows folder";b.ulFlags=BIF_RETURNONLYFSDIRS|BIF_NEWDIALOGSTYLE;auto p=SHBrowseForFolderW(&b);if(p){wchar_t path[MAX_PATH];if(SHGetPathFromIDListW(p,path))SetWindowTextW(field,path);CoTaskMemFree(p);}}
// ---------- step 1: installation cards ----------
static Install describe(const std::wstring&windows,bool running){Install i{windows,{},running};if(!running){i.facts=offline_windows::read(windows);return i;}
 const wchar_t*cv=L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";i.facts.product=offline_windows::text(HKEY_LOCAL_MACHINE,cv,L"ProductName");i.facts.version=offline_windows::text(HKEY_LOCAL_MACHINE,cv,L"DisplayVersion");i.facts.build=offline_windows::text(HKEY_LOCAL_MACHINE,cv,L"CurrentBuild");
 if(_wtoi(i.facts.build.c_str())>=22000)if(auto at=i.facts.product.find(L"Windows 10");at!=std::wstring::npos)i.facts.product.replace(at,10,L"Windows 11");if(i.facts.product.empty())i.facts.product=L"Windows";i.facts.readable=true;return i;}
static HWND guideLabel; // under the list when no offline Windows was found: how to reach the one to repair
static bool needsGuide(){for(auto&i:installs)if(!i.running&&!i.locked)return false;return true;}
static void drawGuide(DRAWITEMSTRUCT* p){const RECT r=p->rcItem;HBRUSH back=CreateSolidBrush(ui::white);FillRect(p->hDC,&r,back);DeleteObject(back);SetBkMode(p->hDC,TRANSPARENT);
 int y=r.top+ui::d(8);auto old=SelectObject(p->hDC,ui::strong);SetTextColor(p->hDC,ui::ink);RECT head{r.left+ui::d(8),y,r.right-ui::d(8),y+ui::d(24)};DrawTextW(p->hDC,installs.empty()?L"To repair a Windows installation":L"To repair a different Windows installation",-1,&head,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);y+=ui::d(32);
 const std::pair<wchar_t,const wchar_t*> steps[]={{wchar_t(0xE88E),L"Connect its disk with a USB adapter or dock; it appears here by itself."},{wchar_t(0xE7E8),L"Or start this PC from Waymark PE to repair the Windows installed on it."},{wchar_t(0xE8B7),L"Or choose Another location and pick the Windows folder of a mounted image."}};
 SelectObject(p->hDC,ui::body);for(const auto& s:steps){if(y+ui::d(26)>r.bottom)break;COLORREF tint,strongColor;ui::tone(0,tint,strongColor);RECT g{r.left+ui::d(8),y,r.left+ui::d(38),y+ui::d(30)};ui::roundRect(p->hDC,g,ui::d(8),tint,CLR_NONE);ui::glyph(p->hDC,g,s.first,strongColor,16);
  SelectObject(p->hDC,ui::body);SetTextColor(p->hDC,ui::muted);RECT t{g.right+ui::d(12),y,r.right-ui::d(8),y+ui::d(30)};DrawTextW(p->hDC,s.second,-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);y+=ui::d(40);}
 SelectObject(p->hDC,old);}
static void fillInstalls(){SendMessageW(installList,LB_RESETCONTENT,0,0);for(auto&i:installs)SendMessageW(installList,LB_ADDSTRING,0,(LPARAM)(i.facts.product+L" "+i.windows).c_str());}
static bool targetChangeAllowed(HWND w,const std::wstring&candidate);
static std::wstring wanted; // --windows X:\Windows from the command line
// Every drive's Windows, with its facts. Reading the offline hives takes seconds per installation, so it runs on a worker.
static std::vector<Install> scanDrives(){std::vector<Install> found;DWORD drives=GetLogicalDrives();DWORD previousMode=0;SetThreadErrorMode(SEM_FAILCRITICALERRORS,&previousMode); /* empty card readers stay quiet */
 for(unsigned i=0;i<26;++i)if(drives&(1u<<i)){std::wstring p(1,(wchar_t)(L'A'+i));p+=L":\\Windows";{const auto root=p.substr(0,3);if(GetFileAttributesW(root.c_str())==INVALID_FILE_ATTRIBUTES&&offline_windows::lockedByBitLocker(GetLastError())){Install l{p.substr(0,2),{},false,true};l.facts.product=L"Locked drive";found.push_back(l);continue;}}if(!fs.Directory(p)||!fs.File(p+L"\\System32\\ntoskrnl.exe"))continue;Target target;std::wstring error;if(ValidateWindows(fs,p,target,error))found.push_back(describe(target.windows,false));else if(fs.RunningWindows(p)&&!fs.WinPE())found.push_back(describe(p,true));} // in WinPE the running Windows is the PE itself, not a repair target
 SetThreadErrorMode(previousMode,nullptr);return found;}
static std::vector<Install>(*findInstalls)()=scanDrives; // fixtures replace the drive scan
struct Discovery {std::vector<Install> found;std::atomic<bool>done{false};bool failed=false;};
static std::shared_ptr<Discovery> discovery;static bool closeAfterDiscovery=false;
static void discoveryEnabled(HWND w,bool yes){for(int id:{20,30,205,220})EnableWindow(GetDlgItem(w,id),yes);}
static void discover(HWND w){if(discovery||!targetChangeAllowed(w,L""))return;auto run=std::make_shared<Discovery>();
 if(!SetTimer(w,3,50,nullptr)){say(3,L"The search could not start. Press F5 to look again.");return;}
 try{std::thread([run]{try{run->found=findInstalls();}catch(...){run->failed=true;}run->done=true;}).detach();}
 catch(...){KillTimer(w,3);say(3,L"The search could not start. Press F5 to look again.");return;}
 discovery=run;discoveryEnabled(w,false);say(0,L"Looking for Windows installations... (read-only)");}
static void finishDiscovery(HWND w){if(!discovery||!discovery->done.load())return;auto run=discovery;discovery.reset();KillTimer(w,3);
 if(closeAfterDiscovery){closeAfterDiscovery=false;DestroyWindow(w);return;}discoveryEnabled(w,true);
 if(run->failed){say(3,L"The search for Windows installations did not finish. Press F5 to look again.");EnableWindow(GetDlgItem(w,205),!text(targetEdit).empty());return;}
 std::vector<Install> found=std::move(run->found);
 for(auto&manual:installs)if(!manual.running){bool seen=false;for(auto&f:found)seen|=!_wcsicmp(f.windows.c_str(),manual.windows.c_str());if(!seen)found.insert(found.begin(),manual);} // folders chosen with Browse stay listed
 installs=found;fillInstalls();recoveryLayout(w);int offline=0;for(auto&i:installs)offline+=!i.running&&!i.locked; /* the list height and the guidance panel follow what was found */
 if(!offline)SetWindowTextW(targetEdit,L""); // a target whose disk was removed is not offered
 if(!offline)say(0,installs.empty()?L"No Windows found yet. Connect its disk, or choose Another location for a mounted image.":L"For the Windows you are using now, choose Repair this Windows in WayFix.");
 else{const auto keep=text(targetEdit).empty()?wanted:text(targetEdit); /* a disk plugged in later keeps the technician's choice */size_t first=0;for(size_t i=0;i<installs.size();++i)if(!_wcsicmp(installs[i].windows.c_str(),keep.c_str())){first=i;break;}
  for(size_t i=first;i<installs.size();++i)if(!installs[i].running&&!installs[i].locked){SendMessageW(installList,LB_SETCURSEL,i,0);SetWindowTextW(targetEdit,installs[i].windows.c_str());break;}say(0,L"Choose the Windows to repair, then press Next.");}
 EnableWindow(GetDlgItem(w,205),!text(targetEdit).empty());}
static void chooseInstall(HWND w){auto n=SendMessageW(installList,LB_GETCURSEL,0,0);if(n<0||size_t(n)>=installs.size())return;const auto&i=installs[size_t(n)];if(!targetChangeAllowed(w,i.windows))return;
 if(i.locked){SetWindowTextW(targetEdit,L"");EnableWindow(GetDlgItem(w,205),FALSE);say(2,L"This drive is locked by BitLocker. Unlock it with its recovery key (manage-bde -unlock "+i.windows+L" -RecoveryPassword <key>), then press F5.");return;}
 if(i.running){SetWindowTextW(targetEdit,L"");EnableWindow(GetDlgItem(w,205),FALSE);say(0,L"This is the Windows you are using now. Repair it in WayFix, or from Waymark PE.");return;}
 SetWindowTextW(targetEdit,i.windows.c_str());EnableWindow(GetDlgItem(w,205),TRUE);say(0,L"Selected "+i.facts.product+L" on "+i.windows.substr(0,2)+L". Press Next to check it.");}
// The source field offers what Waymark already found, so nobody has to browse: another Windows for a DISM repair, the system
// partitions that have a drive letter for a boot repair, the backup copies this Windows keeps for a registry restore. Another
// location (a folder) stays last. The usual checks still run before anything starts.
// Boot partitions on one disk: GPT EFI System Partitions and active MBR partitions, lettered or not (in WinPE the EFI
// partition usually has no letter). root is empty for an unlettered one.
struct BootVolume {std::wstring volume,root;bool uefi=false;};
static std::vector<BootVolume> bootVolumes(DWORD disk){
 std::vector<BootVolume> out;wchar_t name[64]{};
 const GUID esp={0xc12a7328,0xf81f,0x11d2,{0xba,0x4b,0x00,0xa0,0xc9,0x3e,0xc9,0x3b}};
 HANDLE find=FindFirstVolumeW(name,_countof(name));if(find==INVALID_HANDLE_VALUE)return out;
 do{
  const std::wstring volume=name;
  offline_windows::FileHandle device{CreateFileW(volume.substr(0,volume.size()-1).c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr)};
  VOLUME_DISK_EXTENTS extents{};PARTITION_INFORMATION_EX part{};DWORD got=0;
  if(device.handle==INVALID_HANDLE_VALUE||!DeviceIoControl(device.handle,IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,nullptr,0,&extents,sizeof(extents),&got,nullptr)||
     extents.NumberOfDiskExtents!=1||extents.Extents[0].DiskNumber!=disk||
     !DeviceIoControl(device.handle,IOCTL_DISK_GET_PARTITION_INFO_EX,nullptr,0,&part,sizeof(part),&got,nullptr))continue;
  const bool uefi=part.PartitionStyle==PARTITION_STYLE_GPT&&IsEqualGUID(part.Gpt.PartitionType,esp);
  if(!uefi&&!(part.PartitionStyle==PARTITION_STYLE_MBR&&part.Mbr.BootIndicator))continue;
  wchar_t paths[512]{};DWORD length=0;std::wstring root;
  if(GetVolumePathNamesForVolumeNameW(name,paths,_countof(paths),&length))for(const wchar_t* at=paths;*at;at+=wcslen(at)+1)if(wcslen(at)==3){root=at;break;}
  out.push_back({volume,root,uefi});
 }while(FindNextVolumeW(find,name,_countof(name)));
 FindVolumeClose(find);return out;
}
// WinPE only: the first free letter from S: for an unlettered boot partition. It lasts for this PE session.
static std::wstring giveLetter(const std::wstring& volume){
 const DWORD used=GetLogicalDrives();
 for(const wchar_t d:std::wstring(L"STUVWRQPONMLKJIHG"))if(!(used&(1u<<(d-L'A')))){const std::wstring root{d,L':',L'\\'};if(SetVolumeMountPointW(root.c_str(),volume.c_str()))return root;}
 return {};
}
static void chooseSource(HWND w){std::vector<std::pair<std::wstring,std::wstring>> items;std::vector<std::wstring> unlettered;const auto target=text(targetEdit);
 if(bootChoice()){DWORD previousMode=0;SetThreadErrorMode(SEM_FAILCRITICALERRORS,&previousMode);for(wchar_t d=L'C';d<=L'Z';++d){const std::wstring root{d,L':',L'\\'};if(target.size()>=3&&!_wcsnicmp(root.c_str(),target.c_str(),3))continue;if(fs.File(root+L"EFI\\Microsoft\\Boot\\BCD")||fs.File(root+L"Boot\\BCD"))items.push_back({L"System partition "+root,root});}SetThreadErrorMode(previousMode,nullptr);
  DWORD disk=0;const int o=chosen();const bool either=bcdEditChoice(),uefi=o==-1||o==-4; // plus this Windows' disk: boot partitions without a store or a letter
  if(RecoveryDiskNumber(target,disk))for(const auto& v:bootVolumes(disk)){
   if(!either&&v.uefi!=uefi)continue;const std::wstring kind=v.uefi?L"EFI system partition":L"Active system partition";
   if(!v.root.empty()){if(_wcsnicmp(v.root.c_str(),target.c_str(),3)&&std::none_of(items.begin(),items.end(),[&](const auto& i){return i.second==v.root;}))items.push_back({kind+L" "+v.root,v.root});}
   else if(fs.WinPE()){items.push_back({kind+L" (no letter yet: Waymark gives it one)",L""});unlettered.resize(items.size());unlettered.back()=v.volume;}}}
 else if(registryChoice()){if(!target.empty()&&fs.File(target+L"\\System32\\config\\RegBack\\SYSTEM"))items.push_back({L"The backup copies this Windows keeps",L""});}
 else for(auto&i:installs)if(!i.locked&&_wcsicmp(i.windows.c_str(),target.c_str()))items.push_back({L"Windows in "+i.windows,i.windows});
 HMENU m=CreatePopupMenu();for(size_t k=0;k<items.size();++k)AppendMenuW(m,MF_STRING,UINT(k+1),items[k].first.c_str());
 if(items.empty())AppendMenuW(m,MF_STRING|MF_GRAYED,0,bootChoice()?L"No system partition was found":registryChoice()?L"This Windows keeps no backup copies":L"No other Windows was found");
 AppendMenuW(m,MF_SEPARATOR,0,nullptr);AppendMenuW(m,MF_STRING,1000,L"Another location...");
 RECT r{};GetWindowRect(GetDlgItem(w,21),&r);const UINT pick=UINT(TrackPopupMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON,r.left,r.bottom,0,w,nullptr));DestroyMenu(m);
 if(pick==1000){browse(w,sourceEdit);return;}if(!pick||pick>items.size())return;
 if(pick<=unlettered.size()&&!unlettered[pick-1].empty()){const auto root=giveLetter(unlettered[pick-1]);
  if(root.empty()){say(3,L"The system partition could not be given a drive letter.");return;}SetWindowTextW(sourceEdit,root.c_str());return;}
 SetWindowTextW(sourceEdit,items[pick-1].second.c_str());}
static void addBrowsed(HWND w){if(!targetChangeAllowed(w,L""))return;std::wstring before=text(targetEdit);browse(w,targetEdit);auto chosen=text(targetEdit);if(chosen.empty()||chosen==before)return;Target target;std::wstring error;
 if(!ValidateWindows(fs,chosen,target,error)){SetWindowTextW(targetEdit,before.c_str());say(3,error);return;}for(size_t i=0;i<installs.size();++i)if(!_wcsicmp(installs[i].windows.c_str(),target.windows.c_str())){SendMessageW(installList,LB_SETCURSEL,i,0);chooseInstall(w);return;}
 installs.insert(installs.begin(),describe(target.windows,false));fillInstalls();SendMessageW(installList,LB_SETCURSEL,0,0);chooseInstall(w);}
static const Install*current(){for(auto&i:installs)if(!_wcsicmp(i.windows.c_str(),text(targetEdit).c_str()))return &i;return nullptr;}
// ---------- drawing ----------
static void drawInstall(DRAWITEMSTRUCT*p){HDC dc=p->hDC;RECT r=p->rcItem;const bool selected=(p->itemState&ODS_SELECTED)!=0;HBRUSH back=CreateSolidBrush(ui::white);FillRect(dc,&r,back);DeleteObject(back);if(p->itemID>=installs.size())return;const auto&i=installs[p->itemID];
 RECT cardRect=r;InflateRect(&cardRect,-ui::d(2),-ui::d(4));ui::roundRect(dc,cardRect,ui::d(8),ui::highContrast?GetSysColor(selected?COLOR_HIGHLIGHT:COLOR_WINDOW):selected?soften(10,ui::accent):soften(4),ui::highContrast?GetSysColor(COLOR_WINDOWTEXT):selected?ui::accent:soften(20),selected?1.6f:1.f);
 ui::glyph(dc,RECT{cardRect.left+ui::d(12),cardRect.top,cardRect.left+ui::d(48),cardRect.bottom},0xE770,ui::highContrast?GetSysColor(selected?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT):i.running?ui::muted:ui::accent,24);
 const std::wstring state=i.locked?L"BitLocker locked":i.running?L"Running now":!i.facts.readable?L"Registry unreadable":i.facts.pending?L"Pending updates":L"Ready";const int level=i.locked?2:i.running?0:!i.facts.readable?2:i.facts.pending?2:1;
 RECT pill=ui::chip(dc,RECT{cardRect.left,cardRect.top,cardRect.right-ui::d(14),cardRect.bottom},state,level);SetBkMode(dc,TRANSPARENT);
 RECT l1{cardRect.left+ui::d(56),cardRect.top+ui::d(12),pill.left-ui::d(12),cardRect.top+ui::d(34)},l2{l1.left,l1.bottom+ui::d(2),pill.left-ui::d(12),l1.bottom+ui::d(22)};auto old=SelectObject(dc,ui::section);SetTextColor(dc,ui::highContrast?GetSysColor(selected?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT):i.running||i.locked?ui::muted:ui::ink);
 const auto title=i.facts.product+(i.facts.version.empty()?L"":L"  "+i.facts.version);DrawTextW(dc,title.c_str(),-1,&l1,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
 std::wstring detail=i.windows;if(!i.facts.build.empty())detail+=L"   ·   build "+i.facts.build;if(!i.facts.shutdown.empty())detail+=L"   ·   last shut down "+i.facts.shutdown;if(i.running)detail+=L"   ·   the Windows you are using now";if(i.locked)detail+=L"   ·   unlock it with the recovery key, then press F5";
 SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::highContrast?GetSysColor(selected?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT):ui::muted);DrawTextW(dc,detail.c_str(),-1,&l2,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(dc,old);
 if((p->itemState&ODS_FOCUS)&&!(p->itemState&ODS_NOFOCUSRECT)){RECT f=cardRect;InflateRect(&f,-ui::d(3),-ui::d(3));DrawFocusRect(dc,&f);}}
static void drawCheck(DRAWITEMSTRUCT*p){HDC dc=p->hDC;RECT r=p->rcItem;HBRUSH back=CreateSolidBrush(ui::white);FillRect(dc,&r,back);DeleteObject(back);if(p->itemID>=checks.size())return;const auto&c=checks[p->itemID];
 static const int tones[]={1,0,2,3};COLORREF tint,strongColor;ui::tone(tones[c.level],tint,strongColor);RECT dot{r.left+ui::d(10),r.top+ui::d(12),r.left+ui::d(38),r.top+ui::d(40)};ui::roundRect(dc,dot,ui::d(14),tint,CLR_NONE);ui::glyph(dc,dot,ui::toneGlyph(tones[c.level]),strongColor,14);
 SetBkMode(dc,TRANSPARENT);RECT name{r.left+ui::d(52),r.top+ui::d(8),r.right-ui::d(12),r.top+ui::d(28)},detail{name.left,name.bottom,name.right,r.bottom-ui::d(6)};auto old=SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);DrawTextW(dc,c.name.c_str(),-1,&name,DT_LEFT|DT_SINGLELINE|DT_NOPREFIX);
 SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);DrawTextW(dc,c.detail.c_str(),-1,&detail,DT_LEFT|DT_WORDBREAK|DT_END_ELLIPSIS|DT_NOPREFIX|DT_EDITCONTROL);SelectObject(dc,old);
 RECT line{r.left+ui::d(52),r.bottom-1,r.right-ui::d(12),r.bottom};HBRUSH l=CreateSolidBrush(soften(10));FillRect(dc,&line,l);DeleteObject(l);if((p->itemState&ODS_FOCUS)&&!(p->itemState&ODS_NOFOCUSRECT)){RECT f=r;InflateRect(&f,-ui::d(3),-ui::d(2));DrawFocusRect(dc,&f);}}
static void drawStepper(DRAWITEMSTRUCT*p){HDC dc=p->hDC;RECT r=p->rcItem;HBRUSH g=CreateSolidBrush(ui::ground);FillRect(dc,&r,g);DeleteObject(g);SetBkMode(dc,TRANSPARENT);const wchar_t*names[]={L"Windows",L"Diagnose",L"Repair"};auto old=SelectObject(dc,ui::body);int width=0;
 for(int pass=0;pass<2;++pass){int x=pass?r.right-width:r.left;for(int i=0;i<3;++i){const bool done=i<step,on=i==step;RECT dot{x,(r.top+r.bottom)/2-ui::d(12),x+ui::d(24),(r.top+r.bottom)/2+ui::d(12)};SelectObject(dc,on?ui::strong:ui::body);SIZE s{};GetTextExtentPoint32W(dc,names[i],int(wcslen(names[i])),&s);RECT t{dot.right+ui::d(8),r.top,dot.right+ui::d(8)+s.cx,r.bottom};x=t.right+(i<2?ui::d(52):0);if(!pass)continue;
  ui::roundRect(dc,dot,ui::d(12),on||done?ui::accent:ui::white,on||done?ui::accent:soften(45));if(done)ui::glyph(dc,dot,0xE73E,ui::white,12);else{wchar_t n[2]={wchar_t(L'1'+i),0};SetTextColor(dc,on?ui::white:ui::muted);DrawTextW(dc,n,1,&dot,DT_CENTER|DT_VCENTER|DT_SINGLELINE);SelectObject(dc,on?ui::strong:ui::body);}
  SetTextColor(dc,on||done?ui::ink:ui::muted);DrawTextW(dc,names[i],-1,&t,DT_LEFT|DT_VCENTER|DT_SINGLELINE);if(i<2){RECT line{t.right+ui::d(12),(r.top+r.bottom)/2,t.right+ui::d(40),(r.top+r.bottom)/2+ui::d(2)};HBRUSH l=CreateSolidBrush(done?ui::accent:soften(30));FillRect(dc,&line,l);DeleteObject(l);}}width=x-r.left;}SelectObject(dc,old);}
static void drawBusy(DRAWITEMSTRUCT*p){HBRUSH b=CreateSolidBrush(ui::highContrast?GetSysColor(COLOR_WINDOW):ui::ground);FillRect(p->hDC,&p->rcItem,b);DeleteObject(b);progress_card::sweepBar(p->hDC,p->rcItem,busySweep,ui::progressStyle(),ui::accent);}
static void drawStatus(DRAWITEMSTRUCT*p){ui::banner(p->hDC,p->rcItem,tone,text(statusLabel),ui::ground);}
// ---------- step 2: diagnosis ----------
// The repair that fits the worst finding, in the order a technician fixes things: boot, file system, files, updates.
static constexpr int SelectBootMode=-12;
static int suggestion(const std::vector<offline_windows::Check>&c,const std::wstring&windows,FileSystem& files=fs){
 if(c.size()<5)return int(Operation::VerifyFiles);
 if(c[0].level==offline_windows::Bad){
  unsigned long disk=0;bool mbr=false;std::wstring error;
  if(!files.DiskOf(windows,disk,mbr,error))return SelectBootMode;
  if(mbr)return -2;
  return -1;
 }
 if(c[4].level==offline_windows::Warn)return int(Operation::CheckDisk);if(c[2].level==offline_windows::Bad&&!registry_restore::plan(windows,windows+L"\\System32\\config\\RegBack").steps.empty())return -3; // damaged hives with usable backups
 if(c[1].level==offline_windows::Bad||c[2].level==offline_windows::Bad)return int(Operation::RepairFiles);if(c[3].level==offline_windows::Warn)return int(Operation::RevertPending);return int(Operation::VerifyFiles);}
// WayBSOD, beside this tool in Apps\Support\<arch>.
static std::wstring wayBsod(){wchar_t b[32768];const DWORD n=GetModuleFileNameW(nullptr,b,32768);if(!n||n>=32768)return L"";std::wstring p(b,n);p.resize(p.find_last_of(L'\\')+1);
 p+=L"WaymarkWayBSOD.exe";
 wchar_t full[32768];const DWORD m=GetFullPathNameW(p.c_str(),32768,full,nullptr);return m&&m<32768&&fs.File(full)?full:L"";}
static bool dumps=false;static void recoveryLayout(HWND w);
static void openDumps(HWND w){const auto*i=current();const auto exe=wayBsod();if(!i||exe.empty())return;tool_links::open(w,exe,recovery_report::wayBsod(i->windows),L"WayBSOD");}
static void diagnose(HWND w){if(diagnosis||child)return;const auto*i=current();if(!i)return;
 auto run=std::make_shared<Diagnosis>();run->install=*i;const auto system=systemDir();checks.clear();SendMessageW(checkList,LB_RESETCONTENT,0,0);
 if(!SetTimer(w,2,50,nullptr)){say(3,L"The checks could not start. Try Check again.");return;}
 try{std::thread([run,system]{try{run->result=offline_windows::diagnose(run->install.windows,run->install.facts,system);run->recommended=suggestion(run->result,run->install.windows);}catch(...){run->failed=true;}run->done=true;}).detach();}
 catch(...){KillTimer(w,2);say(3,L"The checks could not start. Try Check again.");return;}
 diagnosis=run;diagnosisEnabled(w,false);say(0,L"Checking "+i->facts.product+L" on "+i->windows.substr(0,2)+L"... (read-only)");busyBar(w,true);
}
static void finishDiagnosis(HWND w){if(!diagnosis||!diagnosis->done.load())return;auto run=diagnosis;diagnosis.reset();KillTimer(w,2);busyBar(w,false);
 if(closeAfterDiagnosis){closeAfterDiagnosis=false;DestroyWindow(w);return;}diagnosisEnabled(w,true);
 if(run->failed){say(3,L"The read-only checks did not finish. Check that the disk is connected, then try Check again.");return;}
 const auto&i=run->install;checks=std::move(run->result);int bad=0,warn=0;for(auto&c:checks){SendMessageW(checkList,LB_ADDSTRING,0,(LPARAM)(c.name+L": "+c.detail).c_str());bad+=c.level==offline_windows::Bad;warn+=c.level==offline_windows::Warn;}
 SetWindowTextW(checkLabel,(L"Checks for "+i.facts.product+L" on "+i.windows.substr(0,2)).c_str());
 auto count=[](int n,const wchar_t*one,const wchar_t*many){return std::to_wstring(n)+L" "+(n==1?one:many);};
 if(bad)say(3,count(bad,L"problem",L"problems")+(warn?L" and "+count(warn,L"warning",L"warnings"):L"")+L" found. Next suggests a repair.");else if(warn)say(2,count(warn,L"warning",L"warnings")+L" found. Nothing looks broken, but check the warnings.");else say(1,L"No problems found. This Windows looks healthy from the outside.");
 showPeTasks=run->recommended==SelectBootMode;
 if(showPeTasks){
  SendMessageW(modeCombo,CB_SETCURSEL,WPARAM(-1),0);problemShown=0;fillTasks();
 }else{
  SendMessageW(modeCombo,CB_SETCURSEL,choiceOf(run->recommended),0);syncPicker();
 }
 WIN32_FIND_DATAW d{};HANDLE f=FindFirstFileW((i.windows+L"\\Minidump\\*.dmp").c_str(),&d);dumps=f!=INVALID_HANDLE_VALUE&&!wayBsod().empty();if(f!=INVALID_HANDLE_VALUE)FindClose(f);recoveryLayout(w);
}
// ---------- step 3: repair (the existing engine) ----------
static bool buildCommand(Command& command,const std::wstring& prefix,std::wstring& error){if(gptChoice())return BuildMbr2Gpt(fs,text(targetEdit),systemDir(),chosen()==-11,command,error);if(chosen()==-9)return BuildBootCode(fs,text(targetEdit),text(sourceEdit),systemDir(),command,error);
 if(bootChoice())return BuildBoot(fs,text(targetEdit),text(sourceEdit),uefiChoice(),systemDir(),command,error);
 const auto details=recovery_report::detailPrefix(prefix);
 if(details.empty()){error=L"Windows could not locate the local diagnostic log folder.";return false;}
 const auto op=Operation(chosen());
 const bool diskCheck=op==Operation::CheckDisk||op==Operation::CheckSurface;
 if(!Build(fs,op,text(targetEdit),text(sourceEdit),systemDir(),(diskCheck?prefix:details)+logSuffix(),command,error))return false;
 if(diskCheck&&towlower(details.front())==towlower(command.arguments.front().front())){
  error=L"The local diagnostic log folder is on the volume that CHKDSK needs to lock.";
  return false;
 }
 return true;
}
static bool plan(Command& command,std::wstring& prefix,std::wstring& description){
 if(!nativeProcess){description=L"A native x64/x86 servicing executable is required.";return false;}
 auto folder=text(folderEdit);if(!SafeLocal(folder)||!fs.Directory(folder)||!fs.NoReparse(folder)){description=L"Choose an existing local report folder without junctions or symbolic links.";return false;}
 if(folder.back()!=L'\\')folder+=L'\\';prefix=folder+L"WaymarkRecovery-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
 std::wstring error;bool ok=buildCommand(command,prefix,error);
 description=ok?L"Offline Windows: "+text(targetEdit)+L"\r\n\r\n"+command.Line()+L"\r\n\r\n"+command.facts+L"\r\n\r\nReport prefix: "+prefix:error;return ok;
}
// A repair can run for hours: keep the PC awake (a sleeping laptop can drop the USB disk) and show it on the taskbar.
static void servicing(HWND w,bool running){SetThreadExecutionState(running?ES_CONTINUOUS|ES_SYSTEM_REQUIRED:ES_CONTINUOUS);if(running)progress_card::taskbarProgress(w,0,0,TBPF_INDETERMINATE);}
static void enabled(HWND w,bool yes){for(int id:{21,22,201,204,205,206,208,209,211,212,213,216,217,240,241,242,243,244,245})EnableWindow(GetDlgItem(w,id),yes);if(yes)modes(w);}
static report_io::Outcome outcome;
static std::wstring readTail(){return report_io::Tail(outputPath);}
// Refresh only when the log grew, and keep the newest line in view.
// A growing log is appended, so the technician's scroll position and selection survive; the view follows only while already at the end.
static void showTail(){auto tail=readTail();const auto shown=text(previewEdit);if(tail==shown)return;
 if(tail.size()>shown.size()&&!tail.compare(0,shown.size(),shown)){DWORD from=0,to=0;SendMessageW(previewEdit,EM_GETSEL,(WPARAM)&from,(LPARAM)&to);SCROLLINFO si{sizeof(si),SIF_ALL};GetScrollInfo(previewEdit,SB_VERT,&si);
  const bool follow=to>=shown.size()&&int(si.nPos+si.nPage)>=si.nMax; // caret and view both at the end: keep following the newest line
  const int first=int(SendMessageW(previewEdit,EM_GETFIRSTVISIBLELINE,0,0));SendMessageW(previewEdit,WM_SETREDRAW,FALSE,0);SendMessageW(previewEdit,EM_SETSEL,(WPARAM)shown.size(),(LPARAM)-1);SendMessageW(previewEdit,EM_REPLACESEL,FALSE,(LPARAM)(tail.c_str()+shown.size()));
  if(follow)SendMessageW(previewEdit,EM_SCROLLCARET,0,0);else{SendMessageW(previewEdit,EM_SETSEL,from,to);SendMessageW(previewEdit,EM_LINESCROLL,0,first-int(SendMessageW(previewEdit,EM_GETFIRSTVISIBLELINE,0,0)));}
  SendMessageW(previewEdit,WM_SETREDRAW,TRUE,0);InvalidateRect(previewEdit,nullptr,FALSE);return;}
 SetWindowTextW(previewEdit,tail.c_str());SendMessageW(previewEdit,EM_SETSEL,(WPARAM)-1,(LPARAM)-1);SendMessageW(previewEdit,EM_SCROLLCARET,0,0);}
static bool backupBCD(const std::wstring& source,const std::wstring& prefix,std::wstring& note,bool allowMissing=true){DWORD a=GetFileAttributesW(source.c_str());if(a==INVALID_FILE_ATTRIBUTES){DWORD e=GetLastError();if(allowMissing&&(e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND)){note=L"No existing BCD store was found at the selected location.\r\n";return true;}return false;}
 if(!fs.File(source)||_wcsicmp(FinalPath(source).c_str(),source.c_str()))return false;auto backup=prefix+L".bcd-before";if(!CopyFileW(source.c_str(),backup.c_str(),TRUE))return false;note=L"Existing BCD backup: "+backup+L"\r\n";return true;}
static std::vector<journal::Entry> session; // every change made here, for Undo all
static journal::Entry pending;static bool recording=false;
static std::wstring pendingBootVolume;static bool pendingBootUefi=false; // the repair a tool is running now
static void recoveryLayout(HWND w);
// Every command lands in the session report (rewritten whole, so it is complete at any moment) and every job as one line
// in the report folder's Waymark-activity-log.csv, the same log Disk Image writes.
static std::vector<std::wstring> runs;static std::wstring sessionPath,runningLine,runningLabel;
static bool targetChangeAllowed(HWND,const std::wstring&candidate){const auto selected=text(targetEdit);if(!selected.empty()&&_wcsicmp(selected.c_str(),candidate.c_str())&&(!session.empty()||!runs.empty()||!sessionPath.empty())){for(size_t i=0;i<installs.size();++i)if(!_wcsicmp(installs[i].windows.c_str(),selected.c_str()))SendMessageW(installList,LB_SETCURSEL,i,0);say(2,L"This session's reports and Undo history belong to "+selected+L". Open a new Windows Recovery window to work on another installation.");return false;}return true;}
static void saveSession(){
 auto folder=text(folderEdit);
 if(SafeLocal(folder)&&fs.Directory(folder)){
  if(folder.back()!=L'\\')folder+=L'\\';
  if(sessionPath.empty()){
   auto stamp=bench_log::now();
   for(auto& c:stamp)if(c==L':')c=L'.';
   sessionPath=L"WaymarkRecovery-session-"+stamp+L"-"+std::to_wstring(GetCurrentProcessId())+L".txt";
  }
 }else folder.clear();
 const auto* i=current();
 sessionReport.update(folder.empty()?L"":folder+sessionPath,L"Version: " WAYMARK_VERSION_TEXT L"\r\n"+
  recovery_report::text(text(targetEdit),i?i->facts:offline_windows::Facts{},checks,runs,session));
}
static void ran(const std::wstring&command,const std::wstring&result,bool linkReport=true){runs.push_back(bench_log::now()+L"  "+command+L"   ->  "+result+(!linkReport||reportPath.empty()?L"":L"   (report: "+reportPath+L")"));saveSession();}
static void appendActivity(const std::wstring& folder,const std::wstring& operation,const std::wstring& target,const std::wstring& result){
 if(!SafeLocal(folder)||!fs.Directory(folder))return;
 const auto activity=folder+L"\\Waymark-activity-log.csv";
 bench_log::append(folder,{bench_log::now(),operation,report_privacy::forDestination(activity,target),L"",L"",L"",report_privacy::forDestination(activity,result)});
}
static void bench(const std::wstring& operation,const std::wstring& result){appendActivity(text(folderEdit),operation,text(targetEdit),result);}
static void copySummary(HWND w){const auto s=recovery_report::summary(checks,session);const size_t bytes=(s.size()+1)*sizeof(wchar_t);bool copied=false;
 if(HGLOBAL g=GlobalAlloc(GMEM_MOVEABLE,bytes)){if(void*to=GlobalLock(g)){memcpy(to,s.c_str(),bytes);GlobalUnlock(g);if(OpenClipboard(w)){copied=EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,g);CloseClipboard();}}if(!copied)GlobalFree(g);}
 if(copied)say(1,L"Summary copied. Paste it into a ticket or an email.");else say(3,L"The summary could not be copied; another program may be using the clipboard. Try Copy summary again.");}
struct RepairJob {
 std::atomic<bool> done{false};
 int level=3;
 std::wstring description,message,report,target,folder,summaryName;
 std::vector<std::wstring> commands;
 std::vector<offline_windows::Check> checks;
 offline_windows::Facts facts;
 std::vector<journal::Entry> history;
 recovery_report::SessionSave summary;
 journal::Entry change;
 bool keepChange=false,logged=false;
 std::function<void(HWND)> review;
};
static std::shared_ptr<RepairJob> repairJob;
static void prepareRepairLog(RepairJob& job){
 job.commands=runs;job.checks=checks;job.history=session;job.summary=sessionReport;job.summaryName=sessionPath;
 if(const auto* install=current())job.facts=install->facts;
}
static void logRepair(RepairJob& job,const std::wstring& line,const std::wstring& result){
 job.commands.push_back(bench_log::now()+L"  "+line+L"   ->  "+result+(job.report.empty()?L"":L"   (report: "+job.report+L")"));
}
static void persistRepair(RepairJob& job,const std::wstring& operation,const std::wstring& result){
 if(job.keepChange)job.history.push_back(job.change);
 if(job.summaryName.empty()){
  auto stamp=bench_log::now();for(auto& c:stamp)if(c==L':')c=L'.';
  job.summaryName=L"WaymarkRecovery-session-"+stamp+L"-"+std::to_wstring(GetCurrentProcessId())+L".txt";
 }
 job.summary.update(job.folder+job.summaryName,L"Version: " WAYMARK_VERSION_TEXT L"\r\n"+
  recovery_report::text(job.target,job.facts,job.checks,job.commands,job.history));
 job.logged=true;
 appendActivity(job.folder,operation,job.target,result);
}
template<class Work> static bool startRepair(HWND w,const std::shared_ptr<RepairJob>& job,Work work){
 if(!SetTimer(w,5,50,nullptr)){if(!repairJob)say(3,L"The repair could not start. Press Start again.");return false;}
 try{
  std::thread([job,work=std::optional<Work>(std::move(work))]() mutable {
   try{(*work)(*job);}catch(...){job->level=3;job->message=L"The repair could not finish. Check file access and any saved copies before trying again.";}
   work.reset();
   job->done=true;
  }).detach();
 }catch(...){KillTimer(w,5);if(!repairJob)say(3,L"The repair could not start. Press Start again.");return false;}
 if(!repairJob){enabled(w,false);EnableWindow(sourceEdit,FALSE);EnableWindow(folderEdit,FALSE);servicing(w,true);busyBar(w,true);}
 repairJob=job;say(0,L"Working. Wait for this operation to finish.");return true;
}
static void finishRepair(HWND w){
 if(!repairJob||!repairJob->done.exchange(false))return;
 auto job=repairJob;KillTimer(w,5);
 if(job->review&&job->message.empty()){
  SetWindowTextW(previewEdit,job->description.c_str());
  auto review=std::move(job->review);review(w);
  if(repairJob!=job)return;
 }
 if(job->keepChange)session.push_back(std::move(job->change));
 if(!job->report.empty())reportPath=std::move(job->report);
 if(job->logged){runs=std::move(job->commands);sessionPath=std::move(job->summaryName);sessionReport=std::move(job->summary);}
 EnableWindow(folderEdit,TRUE);enabled(w,true);busyBar(w,false);servicing(w,false);progress_card::taskbarProgress(w,0,0,TBPF_NOPROGRESS);
 if(!job->description.empty())SetWindowTextW(previewEdit,job->description.c_str());
 if(!job->message.empty())say(job->level,job->message);
 repairJob.reset();recoveryLayout(w);
}
static bool repairFolder(std::wstring& folder){
 if(!SafeLocal(folder)||!fs.Directory(folder)||!fs.NoReparse(folder))return false;
 if(folder.back()!=L'\\')folder+=L'\\';
 return true;
}
static void restoreRegistry(HWND w){
 auto job=std::make_shared<RepairJob>();
 job->target=text(targetEdit);job->folder=text(folderEdit);const auto selectedSource=text(sourceEdit);
 startRepair(w,job,[selectedSource](RepairJob& preview){
  Target target;
  if(!ValidateWindows(fs,preview.target,target,preview.message))return;
  if(!repairFolder(preview.folder)){preview.message=L"Choose an existing local report folder first.";return;}
  const auto config=target.windows+L"\\System32\\config";
  const auto source=selectedSource.empty()?config+L"\\RegBack":selectedSource;
  if(!fs.NoReparse(config)){preview.message=L"The registry folder could not be verified.";return;}
  const auto identity=NativeDirectoryIdentity(config);
  if(identity.empty()){preview.message=L"The registry folder could not be identified.";return;}
  auto plan=registry_restore::plan(target.windows,source);
  if(plan.steps.empty()){preview.level=2;preview.description=preview.message=plan.note;return;}
  std::wstring list;
  for(const auto& item:plan.steps)list+=L"  "+item.name+L"   \u2190   "+item.from+L"   ("+
   offline_windows::sizeText((ULONGLONG(item.backup.nFileSizeHigh)<<32)|item.backup.nFileSizeLow)+L")\r\n";
  preview.description=L"Offline Windows: "+target.windows+L"\r\n\r\nRegistry files to restore:\r\n"+list+
   (plan.note.empty()?L"":L"\r\n"+plan.note+L"\r\n")+
   L"\r\nEach damaged file and its transaction logs are kept beside it as <name>.waymark-old-<time>, and Undo puts them back. Backup copies are often older than the damaged files, so recent settings or programs may be missing afterwards.";
  preview.review=[target,source,config,identity,plan=std::move(plan)](HWND window){
   auto& reviewed=*repairJob;
   if(!confirm(window,L"Restore these registry files?",reviewed.description,L"Restore registry files"))return;
   auto job=std::make_shared<RepairJob>();job->target=reviewed.target;job->folder=reviewed.folder;job->description=reviewed.description;
   prepareRepairLog(*job);
   if(!startRepair(window,job,[target,source,config,identity,plan](RepairJob& result){
    ReviewedDirectory targetGuard(target.windows),configGuard(config);
    if(targetGuard.identity!=target.identity||configGuard.identity!=identity||!fs.NoReparse(config)||!repairFolder(result.folder)){
     result.message=L"The registry or report folder changed after review. Nothing was restored; press Start again.";return;
    }
    auto fresh=registry_restore::plan(target.windows,source);
    if(!registry_restore::samePlan(fresh,plan)){
     result.message=L"The registry files changed after review. Nothing was restored; press Start again.";return;
    }
    SYSTEMTIME now{};GetLocalTime(&now);wchar_t stamp[32];
    swprintf_s(stamp,L"%04u%02u%02u-%02u%02u%02u",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond);
    const auto candidate=result.folder+L"WaymarkRecovery-"+stamp+L"-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L".registry.txt";
    auto& change=result.change;change.kind=journal::Registry;change.registry=std::move(fresh);change.what=L"Restored registry files:";
    const auto pinnedConfig=FinalPath(config);
    if(pinnedConfig.empty()||NativeDirectoryIdentity(config)!=identity){
     result.message=L"The registry folder changed after review. Nothing was restored; press Start again.";return;
    }
    for(auto& item:change.registry.steps){change.what+=L" "+item.name;item.to=pinnedConfig+L"\\"+item.name;}
    journal::pin(change);result.keepChange=true;
    std::wstring error;
    const bool ok=registry_restore::apply(change.registry,stamp,error);
    result.keepChange=ok||std::any_of(change.registry.steps.begin(),change.registry.steps.end(),
      [](const auto& item){return item.installed||!item.moved.empty();});
    const bool saved=writeUTF8(candidate,L"Waymark Windows Recovery / Version " WAYMARK_VERSION_TEXT L"\r\n"+result.description+
      L"\r\n\r\n"+(ok?L"Restored at "+std::wstring(stamp)+L".\r\n":L"Not restored: "+error+L"\r\n"));
    if(saved)result.report=candidate;
    logRepair(result,change.what,ok?L"done":L"not restored: "+error);
    persistRepair(result,L"Registry restore",ok?L"done":L"failed");
    const auto count=change.registry.steps.size();
    result.level=!ok?3:saved?1:2;
    result.message=(ok?L"Restored "+std::to_wstring(count)+(count==1?L" registry file":L" registry files")+
     L". Start Windows to check it. Undo all puts the damaged files back.":error)+(saved?L"":L" The command report could not be saved.");
   }))reviewed.message=L"The restore could not start. Press Start again.";
  };
 });
}
// Undo all: every change with a backup is reversed, newest first; changes that cannot be undone are listed as such.
static void undoAll(HWND w){std::wstring list;for(auto it=session.rbegin();it!=session.rend();++it)if(!it->undone)list+=std::wstring(it->kind==journal::Permanent?L"   cannot be undone:  ":L"   undo:  ")+it->what+L"\r\n";
 if(!confirm(w,L"Undo all changes made in this session?",L"Newest first. Saved copies are put back over the current files.\r\n\r\n"+list,L"Undo all changes"))return;
 size_t undone=0,failed=0;std::wstring log=L"\r\nUndo all:\r\n";for(auto it=session.rbegin();it!=session.rend();++it){if(it->undone||it->kind==journal::Permanent)continue;const auto f=journal::undo(*it);failed+=f;undone+=f==0;log+=std::wstring(f?L"   NOT fully undone (":L"   undone: ")+(f?std::to_wstring(f)+L" files failed): ":L"")+it->what+L"\r\n";
   if(f&&!it->note.empty())log+=L"   "+it->note+L"\r\n";
   /* newest first, and stop at a failure: undoing an older change over a newer one that is still in place would leave a mix of both */
   if(f){log+=L"   Older changes were left as they are until this one can be undone.\r\n";break;}}
 if(!reportPath.empty())writeUTF8(reportPath,log,true);ran(L"Undo all",failed?std::to_wstring(failed)+L" files could not be put back":std::to_wstring(undone)+L" undone");bench(L"Undo all",failed?L"incomplete":L"done");if(failed)say(3,std::to_wstring(failed)+L" saved files could not be put back. Review the report for the reason and the recorded backup paths.");else say(1,L"Undone: "+std::to_wstring(undone)+(undone==1?L" change":L" changes")+L". The files are as they were before.");recoveryLayout(w);}
// ---------- boot repairs: backups, the from-scratch rebuild and BCD edits ----------
static std::wstring freshStore,freshKept;
static std::unique_ptr<journal::BcdRebuildFiles> freshFiles;
static bool readFirst(HANDLE handle,std::vector<BYTE>& out){
 out.assign(4096,0);DWORD got=0;
 return SetFilePointerEx(handle,{},nullptr,FILE_BEGIN)&&ReadFile(handle,out.data(),4096,&got,nullptr)&&got==4096;
}
static bool writeBytes(const std::wstring& path,const std::vector<BYTE>& data){
 offline_windows::FileHandle file{CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
 DWORD wrote=0;
 return file.handle!=INVALID_HANDLE_VALUE&&WriteFile(file.handle,data.data(),DWORD(data.size()),&wrote,nullptr)&&
  wrote==data.size()&&FlushFileBuffers(file.handle);
}
// Before bootsect: the first 4 KB of the disk (MBR) and of the system partition (boot sector).
static bool backupBootSectors(const RecoveryBootCodeTarget& target,const BootCodeIdentity& reviewed,const std::wstring& prefix,std::wstring& note){
 std::vector<BYTE> disk,boot;
 if(!readFirst(target.disk,disk)||!readFirst(target.volume,boot)||!writeBytes(prefix+L".disk-first-4k",disk)||
    !writeBytes(prefix+L".bootsector-first-4k",boot))return false;
 note=L"Backed up the first 4 KB of PhysicalDrive"+std::to_wstring(reviewed.disk.number)+L" and "+reviewed.volume+
  L": "+prefix+L".disk-first-4k and .bootsector-first-4k\r\n";
 return true;
}
// BCDBoot inherits the exclusive journal handle. A restarted Recovery must wait for that child to exit.
static bool moveStoreAside(const std::wstring& store,const std::wstring& prefix,std::wstring& note){
 auto files=std::make_unique<journal::BcdRebuildFiles>();
 const auto current=files->state(store);
 if(current!=journal::BcdFile::Present)return current==journal::BcdFile::Missing;
 const auto kept=store+L".waymark-old-"+prefix.substr(prefix.find_last_of(L'-')+1);
 if(!journal::beginBcdRebuild(*files,store,kept))return false;
 freshStore=store;freshKept=kept;freshFiles=std::move(files);
 note+=L"The old boot configuration was moved to "+kept+L"; BCDBoot builds a new one.\r\n";
 return true;
}
static journal::BcdResult reviewBcdRebuild(HWND w,journal::BcdRebuildFiles& files,const std::wstring& store,const std::string& text);
static bool finishStoreRebuild(HWND w=nullptr){
 if(!freshFiles)return true;
 std::string record;
 if(!freshFiles->readRecord(record))return false;
 const auto result=w?reviewBcdRebuild(w,*freshFiles,freshStore,record):
  journal::recoverBcdRebuild(*freshFiles,freshStore,journal::parseBcdRecord(freshStore,record),journal::BcdDecision::Inspect);
 if(result!=journal::BcdResult::Cleared&&result!=journal::BcdResult::Restored)return false;
 freshFiles.reset();freshStore.clear();freshKept.clear();
 return true;
}
static std::wstring rebuildPendingMessage(){
 return L"Boot configuration review or cleanup is pending at "+journal::bcdMarker(freshStore)+
  L". The saved BCD is at "+freshKept+L". You can close Windows Recovery and reopen it to review the journal.";
}
static void showRebuildPending(){
 say(3,L"Boot review is pending. You can close and reopen Windows Recovery. See the report for saved paths.");
}
struct StoreRollback {bool started=false;~StoreRollback(){if(!started&&!finishStoreRebuild()){
 const auto message=rebuildPendingMessage();writeUTF8(reportPath,message+L"\r\n",true);showRebuildPending();
}}};
static bool rebuildPending(const std::wstring& store){
 if(GetFileAttributesW(journal::bcdMarker(store).c_str())!=INVALID_FILE_ATTRIBUTES)return true;
 return GetLastError()==ERROR_SHARING_VIOLATION;
}
static bool startupBootPartition(const std::wstring& volume,bool uefi){
 wchar_t format[16]{};
 if(!GetVolumeInformationW(volume.c_str(),nullptr,0,nullptr,nullptr,nullptr,format,_countof(format))||
    _wcsicmp(format,uefi?L"FAT32":L"NTFS"))return false;
 offline_windows::FileHandle device{CreateFileW(volume.substr(0,volume.size()-1).c_str(),GENERIC_READ,
  FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr)};
 PARTITION_INFORMATION_EX part{};DWORD got=0;
 const GUID esp={0xc12a7328,0xf81f,0x11d2,{0xba,0x4b,0x00,0xa0,0xc9,0x3e,0xc9,0x3b}};
 if(device.handle==INVALID_HANDLE_VALUE||!DeviceIoControl(device.handle,IOCTL_DISK_GET_PARTITION_INFO_EX,
    nullptr,0,&part,sizeof(part),&got,nullptr)||got<sizeof(part))return false;
 return uefi?(part.PartitionStyle==PARTITION_STYLE_GPT&&IsEqualGUID(part.Gpt.PartitionType,esp)):
             (part.PartitionStyle==PARTITION_STYLE_MBR&&part.Mbr.BootIndicator);
}
static journal::BcdResult reviewBcdRebuild(HWND w,journal::BcdRebuildFiles& files,const std::wstring& store,const std::string& text){
 using namespace journal;
 const auto marker=bcdMarker(store);
 const auto record=parseBcdRecord(store,text);
 auto result=recoverBcdRebuild(files,store,record,BcdDecision::Inspect);
 if(result==BcdResult::InvalidMarker){
  BY_HANDLE_FILE_INFORMATION original{},current{};
  if(offline_windows::fileVersion(store,original)&&files.isUsable(store)){
   if(!confirm(w,L"Clear this unreadable boot rebuild marker?",
      L"The current BCD has a readable boot configuration. Clearing the marker at "+marker+L" keeps the current BCD and any sibling backups.",
      L"Clear marker"))return BcdResult::NeedsDecision;
   if(offline_windows::fileVersion(store,current)&&offline_windows::sameVersion(original,current)&&clearInvalidBcd(files,store))
    return BcdResult::Cleared;
  }
  result=BcdResult::Failed;
 }else if(result==BcdResult::NeedsDecision){
  const auto partition=files.partitionIdentity(store);
  const auto currentState=files.state(store),savedState=files.state(record.backup);
  BY_HANDLE_FILE_INFORMATION current{},saved{};
  auto versionIs=[&](const std::wstring& path,BcdFile state,BY_HANDLE_FILE_INFORMATION& version){
   return files.state(path)==state&&(state==BcdFile::Missing||(state==BcdFile::Present&&offline_windows::fileVersion(path,version)));
  };
  if(partition.empty()||!versionIs(store,currentState,current)||!versionIs(record.backup,savedState,saved)||
     (currentState==BcdFile::Missing&&savedState==BcdFile::Missing))return BcdResult::Failed;
  BcdDecision decision;
  const std::wstring legacy=record.partition.empty()?L"This older journal has no recorded partition identity. Confirm that these files belong to the selected system partition.\r\n\r\n":L"";
  if(currentState==BcdFile::Present&&savedState==BcdFile::Present){
   const auto message=legacy+L"The current BCD is at "+store+L". The previous BCD is at "+record.backup+
    L". Restoring the previous BCD keeps the current one under a unique name beside it.";
   TASKDIALOG_BUTTON buttons[]={{IDYES,L"Restore saved BCD"},{IDNO,L"Keep current BCD"},{IDCANCEL,L"Decide later"}};
   TASKDIALOGCONFIG dialog{};dialog.cbSize=sizeof(dialog);dialog.hwndParent=w;
   dialog.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;
   dialog.pszWindowTitle=L"Windows Recovery";dialog.pszMainIcon=TD_WARNING_ICON;
   dialog.pszMainInstruction=L"Choose which boot configuration to keep";dialog.pszContent=message.c_str();
   dialog.cButtons=_countof(buttons);dialog.pButtons=buttons;dialog.nDefaultButton=IDCANCEL;
   const auto choice=ui::askConfig(dialog);
   if(choice!=IDYES&&choice!=IDNO)return BcdResult::NeedsDecision;
   decision=choice==IDYES?BcdDecision::Restore:BcdDecision::Keep;
  }else if(currentState==BcdFile::Missing){
   if(!confirm(w,L"Restore the saved boot configuration?",legacy+L"The current BCD is missing. Restore the BCD from "+record.backup+L"?",L"Restore saved BCD"))
    return BcdResult::NeedsDecision;
   decision=BcdDecision::Restore;
  }else{
   if(!confirm(w,L"Keep the current boot configuration?",legacy+L"The journal references a missing backup. Clear this marker and keep "+store+L"?",L"Keep current BCD"))
    return BcdResult::NeedsDecision;
   decision=BcdDecision::Keep;
  }
  BY_HANDLE_FILE_INFORMATION stillCurrent{},stillSaved{};
  if(files.partitionIdentity(store)!=partition||!versionIs(store,currentState,stillCurrent)||!versionIs(record.backup,savedState,stillSaved)||
     (currentState==BcdFile::Present&&!offline_windows::sameVersion(current,stillCurrent))||
     (savedState==BcdFile::Present&&!offline_windows::sameVersion(saved,stillSaved)))result=BcdResult::Failed;
  else result=recoverBcdRebuild(files,store,record,decision);
 }
 if(result==BcdResult::Restored)notify(w,L"The previous boot configuration was restored",store.c_str());
 if(result==BcdResult::WrongPartition)notify(w,L"The boot rebuild journal belongs to another partition",
  (L"The journal stays at "+marker+L". The partition identity must match before Recovery can restore it.").c_str());
 if(result==BcdResult::Failed)notify(w,L"The boot rebuild journal still needs attention",
  (L"Review the files beside "+marker+L". The journal was retained.").c_str());
 return result;
}
static void recoverInterruptedBcd(HWND w,const std::wstring& store){
 using namespace journal;
 const auto marker=bcdMarker(store);
 journal::BcdRebuildFiles files;std::string record;
 if(!files.open(marker,record)){
  notify(w,L"An interrupted boot rebuild needs attention",
   (L"The journal could not be opened: "+marker+L". If BCDBoot is still running, wait for it to exit and reopen Windows Recovery.").c_str());
  return;
 }
 reviewBcdRebuild(w,files,store,record);
}
static void recoverInterruptedBcds(HWND w){
#ifdef WAYMARK_READ_ONLY_UI
 (void)w;
#else
 if(!fs.WinPE())return;
 std::vector<std::wstring> pending;
 wchar_t volume[64]{};DWORD previousMode=0;
 const bool modeChanged=SetThreadErrorMode(SEM_FAILCRITICALERRORS,&previousMode)!=FALSE;
 HANDLE find=FindFirstVolumeW(volume,_countof(volume));
 if(find!=INVALID_HANDLE_VALUE){
  do{
   if(!journal::guidPath(volume))continue;
   for(bool uefi:{true,false}){
    const auto store=StorePath(volume,uefi);
    if(rebuildPending(store)&&startupBootPartition(volume,uefi))pending.push_back(store);
   }
  }while(FindNextVolumeW(find,volume,_countof(volume)));
  FindVolumeClose(find);
 }
 if(modeChanged)SetThreadErrorMode(previousMode,nullptr);
 for(const auto& store:pending)recoverInterruptedBcd(w,store);
#endif
}
// The live store is locked against writes while it is compared and backed up.
static bool sameBcdBytes(HANDLE reviewed,const std::wstring& snapshot){
 offline_windows::FileHandle copy{CreateFileW(snapshot.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr)};
 if(copy.handle==INVALID_HANDLE_VALUE)return false;
 BYTE before[16384],now[16384];
 for(;;){
  DWORD a=0,b=0;
  if(!ReadFile(reviewed,now,sizeof(now),&a,nullptr)||!ReadFile(copy.handle,before,sizeof(before),&b,nullptr)||
     a!=b||memcmp(now,before,a))return false;
  if(!a)return true;
 }
}
static bool installBcd(HANDLE original,const std::wstring& store,const std::wstring& volume,bool uefi,
 const offline_windows::HiveCopy& edited,DWORD attributes,std::wstring& error){
 const auto suffix=edited.directory.substr(edited.directory.find_last_of(L'\\')+1);
 const auto kept=store+L".waymark-old-"+std::to_wstring(GetTickCount64());
 auto destination=registry_restore::renameInfo(store),oldName=registry_restore::renameInfo(kept);
 auto rename=[](HANDLE file,std::vector<BYTE>& name){
  return SetFileInformationByHandle(file,FileRenameInfo,name.data(),DWORD(name.size()))!=FALSE;
 };
 offline_windows::FileHandle input{CreateFileW(edited.copy.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 BY_HANDLE_FILE_INFORMATION info{};
 if(!offline_windows::fileVersion(input.handle,info)||(!info.nFileSizeHigh&&info.nFileSizeLow<8192)){
  error=L"The edited boot configuration could not be opened. Nothing was changed.";return false;
 }
 DWORD volumeFlags=0,securitySize=0;
 std::vector<BYTE> security;
 if(!GetVolumeInformationByHandleW(original,nullptr,0,nullptr,nullptr,&volumeFlags,nullptr,0)){
  error=L"The boot configuration volume could not be checked. Nothing was changed.";return false;
 }
 if(volumeFlags&FILE_PERSISTENT_ACLS){
  GetKernelObjectSecurity(original,DACL_SECURITY_INFORMATION,nullptr,0,&securitySize);
  security.resize(securitySize);
  if(!securitySize||!GetKernelObjectSecurity(original,DACL_SECURITY_INFORMATION,security.data(),securitySize,&securitySize)){
   error=L"The boot configuration permissions could not be copied. Nothing was changed.";return false;
  }
 }
 SECURITY_ATTRIBUTES access{sizeof(access),security.data(),FALSE};
 const auto flags=attributes&(FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_NOT_CONTENT_INDEXED);
 offline_windows::FileHandle staged{CreateFileW((store+L".stage-"+suffix).c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,0,security.empty()?nullptr:&access,CREATE_NEW,flags,nullptr)};
 if(staged.handle==INVALID_HANDLE_VALUE){
  error=L"The edited boot configuration could not be staged. Nothing was changed.";return false;
 }
 FILE_DISPOSITION_INFO remove{TRUE};
 /* NTFS: one rename with POSIX semantics replaces the store while it is still held, so it is never missing, even if power is lost.
    FAT (the EFI partition) has no such rename and takes the two renames below. */
 if(!offline_windows::HiveCopy::copyContents(input.handle,staged.handle,true)&&FlushFileBuffers(staged.handle)){
  auto replace=destination;auto* info=reinterpret_cast<FILE_RENAME_INFO*>(replace.data());info->Flags=FILE_RENAME_FLAG_REPLACE_IF_EXISTS|FILE_RENAME_FLAG_POSIX_SEMANTICS;
  if(SetFileInformationByHandle(staged.handle,FileRenameInfoEx,replace.data(),DWORD(replace.size())))return true;
 }else{SetFileInformationByHandle(staged.handle,FileDispositionInfo,&remove,sizeof(remove));error=L"The edited boot configuration could not be installed. Nothing was changed.";return false;}
 if(!startupBootPartition(volume,uefi)){
  SetFileInformationByHandle(staged.handle,FileDispositionInfo,&remove,sizeof(remove));
  error=L"This partition needs a two-step boot configuration update, but Windows Recovery cannot find its recovery marker at startup. Nothing was changed.";
  return false;
 }
 offline_windows::FileHandle device{CreateFileW(volume.substr(0,volume.size()-1).c_str(),GENERIC_WRITE,
  FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr)};
 if(device.handle==INVALID_HANDLE_VALUE){
  SetFileInformationByHandle(staged.handle,FileDispositionInfo,&remove,sizeof(remove));
  error=L"The boot configuration volume could not be opened for flushing. Nothing was changed.";
  return false;
 }
 journal::BcdRebuildFiles files;
 const auto marker=journal::bcdMarker(store);
 const auto partition=journal::publishBcdMarker(files,store,kept);
 if(partition.empty()){
  SetFileInformationByHandle(staged.handle,FileDispositionInfo,&remove,sizeof(remove));
  error=L"The boot recovery marker could not be saved. Nothing was changed.";return false;
 }
 // Persist the marker's directory entry before the live name can disappear.
 if(!FlushFileBuffers(device.handle)){
  SetFileInformationByHandle(staged.handle,FileDispositionInfo,&remove,sizeof(remove));
  error=L"The boot recovery marker could not be flushed. The live boot configuration was not changed.";
  if(!files.remove(marker))error+=L" Reopen Windows Recovery to review the marker.";
  return false;
 }
 if(files.partitionIdentity(store)!=partition||!journal::atGuidPath(original,store)||!rename(original,oldName)){
  error=L"The original boot configuration could not be moved. Reopen Windows Recovery to review the marker.";return false;
 }
 // FAT renames must leave an intervening file in place.
 if(rename(staged.handle,destination)){
  if(!FlushFileBuffers(staged.handle)||!journal::atGuidPath(staged.handle,store)||
     !SetFilePointerEx(staged.handle,{},nullptr,FILE_BEGIN)||!sameBcdBytes(staged.handle,edited.copy)){
   error=L"The new boot configuration could not be verified. Reopen Windows Recovery to review the marker.";return false;
  }
  // Commit the installed directory entry before discarding either copy of the recovery evidence.
  if(!FlushFileBuffers(device.handle)||!SetFileInformationByHandle(original,FileDispositionInfo,&remove,sizeof(remove))||
     !files.remove(marker))
   error=L" Boot configuration cleanup is pending. Reopen Windows Recovery to review the marker.";
  return true;
 }
 if(rename(original,destination)){
  SetFileInformationByHandle(staged.handle,FileDispositionInfo,&remove,sizeof(remove));
  error=L"The edited boot configuration could not be installed. The original was put back.";
  if(!FlushFileBuffers(device.handle)||!files.remove(marker))
   error+=L" Cleanup is pending. Reopen Windows Recovery to review the marker.";
 }else{
  error=GetFileAttributesW(store.c_str())!=INVALID_FILE_ATTRIBUTES?
   L"The boot configuration changed during installation.":L"The boot configuration could not be installed or the original put back.";
  error+=L" Reopen Windows Recovery to review the marker. The saved path is "+kept+L".";
 }
 return false;
}
static void editBcd(HWND w){
 auto job=std::make_shared<RepairJob>();
 job->target=text(targetEdit);job->folder=text(folderEdit);
 const auto root=text(sourceEdit),system=systemDir();
 const int operation=chosen();
 const auto label=std::wstring(choices[selection()].label);
 const auto edit=operation==-6?BcdEdit::RemoveDead:operation==-7?BcdEdit::SafeModeOn:BcdEdit::SafeModeOff;
 startRepair(w,job,[root,system,label,edit](RepairJob& preview){
  if(!repairFolder(preview.folder)){preview.message=L"Choose an existing local report folder first.";return;}
  Target target;std::wstring rootIdentity,tool;
  if(!fs.WinPE()){preview.message=L"Boot configuration changes are available only in WinPE.";return;}
  if(!ValidateWindows(fs,preview.target,target,preview.message)||!ValidBootRoot(fs,root,rootIdentity,preview.message)||
     !NativeTool(fs,system,L"bcdedit.exe",tool,preview.message))return;
  const bool uefi=fs.File(StorePath(root,true));
  const auto volume=journal::volumeId(root),letterStore=StorePath(root,uefi),store=StorePath(volume,uefi);
  if(!volume.empty()&&rebuildPending(store)){
   preview.message=L"Reopen Windows Recovery to review the interrupted boot rebuild on the selected partition.";return;
  }
  auto snapshot=std::make_shared<offline_windows::HiveCopy>();snapshot->prepare({});
  BY_HANDLE_FILE_INFORMATION version{};
  {
   offline_windows::FileHandle original{CreateFileW(store.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
   if(volume.empty()||!fs.NoReparse(letterStore)||_wcsicmp(FinalPath(letterStore).c_str(),store.c_str())||
      !offline_windows::fileVersion(original.handle,version)||snapshot->error||offline_windows::HiveCopy::copyHive(store,snapshot->copy)){
    preview.message=L"The boot configuration could not be identified and copied for review.";return;
   }
  }
  std::wstring listing;DWORD code=1;
  {
   offline_windows::HiveCopy copy;copy.prepare({});
   if(copy.error||offline_windows::HiveCopy::copyHive(snapshot->copy,copy.copy)||
      !offline_windows::capture(tool,L"/store "+Quote(copy.copy)+L" /enum all /v",listing,30000,&code)||code){
    preview.message=L"The boot configuration could not be opened for review.";return;
   }
  }
  std::vector<Command> edits;
  if(!BuildBcdEdits(fs,edit,preview.target,root,uefi,system,listing,edits,preview.message,store))return;
  auto working=std::make_shared<offline_windows::HiveCopy>();working->prepare({});
  if(working->error){preview.message=L"The private boot configuration copy could not be prepared.";return;}
  preview.description=L"Offline Windows: "+preview.target+L"\r\nBoot configuration: "+letterStore+L"\r\n";
  for(auto command:edits){
   command.arguments[1]=working->copy;
   preview.description+=L"\r\n"+command.facts+L"\r\n"+command.Line()+L"\r\n";
  }
  preview.description+=L"\r\nThe boot configuration is backed up first. The commands use a private copy of the store.";
  preview.review=[root,system,label,edit,uefi,volume,letterStore,store,version,snapshot,listing,edits,working](HWND window){
   auto& reviewed=*repairJob;
   if(!confirm(window,L"Change the boot configuration?",reviewed.description,L"Change boot configuration"))return;
   auto job=std::make_shared<RepairJob>();job->target=reviewed.target;job->folder=reviewed.folder;job->description=reviewed.description;
   prepareRepairLog(*job);
   if(!startRepair(window,job,[root,system,label,edit,uefi,volume,letterStore,store,version,snapshot,listing,edits,working](RepairJob& result){
    ReviewedDirectory targetGuard(result.target),parentGuard(store.substr(0,store.find_last_of(L'\\')));
    std::vector<Command> checked;std::wstring error;
    const auto prefix=result.folder+L"WaymarkRecovery-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    const auto candidate=prefix+L".report.txt";
    const auto changed=L"The boot configuration or the selected drives changed after review. Nothing was changed; press Start again.";
    {
     offline_windows::FileHandle original{CreateFileW(store.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
     BY_HANDLE_FILE_INFORMATION current{};
     if(parentGuard.identity.empty()||targetGuard.identity!=edits.front().targetIdentity||journal::volumeId(root)!=volume||
        _wcsicmp(FinalPath(letterStore).c_str(),store.c_str())||
        !offline_windows::fileVersion(original.handle,current)||!offline_windows::sameVersion(version,current)||
        !sameBcdBytes(original.handle,snapshot->copy)||
        !BuildBcdEdits(fs,edit,result.target,root,uefi,system,listing,checked,error,store)||
        checked.size()!=edits.size()||!std::equal(checked.begin(),checked.end(),edits.begin(),[](const auto& a,const auto& b){
         return a.Line()==b.Line()&&a.facts==b.facts&&a.targetIdentity==b.targetIdentity&&a.sourceIdentity==b.sourceIdentity;
        })){
      result.message=changed;return;
     }
     if(offline_windows::HiveCopy::copyHive(snapshot->copy,working->copy)){
      result.message=L"The boot configuration could not be copied for editing. Nothing was changed.";return;
     }
     if(!repairFolder(result.folder)||!writeUTF8(candidate,L"Waymark Windows Recovery / Version " WAYMARK_VERSION_TEXT L"\r\n"+result.description+L"\r\n")){
      result.message=L"The report cannot be created. Nothing was started.";return;
     }
     result.report=candidate;
     const auto reportFolder=result.folder.size()==3?result.folder:result.folder.substr(0,result.folder.size()-1);
     auto backupFolder=FinalPath(reportFolder,false);
     if(!journal::guidPath(backupFolder)){
      result.message=L"The report volume could not be identified. Nothing was changed.";return;
     }
     if(backupFolder.back()!=L'\\')backupFolder+=L'\\';
     const auto backupPrefix=backupFolder+prefix.substr(prefix.find_last_of(L'\\')+1);
     auto& change=result.change;change.kind=journal::Files;change.what=label;
     const auto backup=backupPrefix+L".bcd-before";
     if(!journal::backupFile(store,backup,change)||change.files.empty()||
        !writeUTF8(candidate,L"Existing BCD backup: "+backup+L"\r\n",true)){
      result.message=L"The boot configuration backup could not be saved. Nothing was changed.";return;
     }
     change.volumes.push_back(volume);
    }
    size_t done=0;bool reportSaved=true;
    for(auto& command:checked){
     command.arguments[1]=working->copy; /* The reviewed commands all use /store as their first option. */
     std::wstring args,output;
     for(const auto& item:command.arguments)args+=(args.empty()?L"":L" ")+Quote(item);
     DWORD code=1;
     const bool started=offline_windows::capture(command.tool,args,output,30000,&code);
     reportSaved=writeUTF8(candidate,L"\r\n"+command.Line()+L"\r\n"+output+L"\r\nExit code: "+std::to_wstring(code)+L"\r\n",true)&&reportSaved;
     logRepair(result,command.Line(),started?L"exit code "+std::to_wstring(code):L"could not start");
     if(!started||code)break;
     ++done;
    }
    std::wstring installNote;
    const auto total=checked.size();
    if(!total||done!=total){
     result.level=3;
     result.message=L"bcdedit completed "+std::to_wstring(done)+L" of "+std::to_wstring(total)+
      L" commands on the private copy. No changes were made to the live store. The backup is in the report folder.";
     if(!reportSaved)result.message+=L" Some command output could not be saved.";
     writeUTF8(candidate,L"\r\n"+result.message+L"\r\n",true);
     persistRepair(result,label,L"zero live changes");
     return;
    }
    {
     offline_windows::FileHandle original{CreateFileW(store.c_str(),GENERIC_READ|DELETE,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)}; /* no write sharing: the reviewed bytes cannot change; delete sharing lets the edited copy replace it in one step */
     BY_HANDLE_FILE_INFORMATION current{};
     if(journal::volumeId(root)!=volume||_wcsicmp(FinalPath(letterStore).c_str(),store.c_str())||
        !offline_windows::fileVersion(original.handle,current)||!journal::atGuidPath(original.handle,store)||
        !offline_windows::sameVersion(version,current)||!sameBcdBytes(original.handle,snapshot->copy)){
      result.message=changed;
     }else if(installBcd(original.handle,store,volume,uefi,*working,current.dwFileAttributes,installNote)){
      result.keepChange=true;
     }else result.message=installNote;
     if(!result.keepChange){
      writeUTF8(candidate,L"\r\n"+result.message+L"\r\n",true);
      persistRepair(result,label,L"boot configuration was not installed");
      return;
     }
    }
    persistRepair(result,label,std::to_wstring(done)+L" live changes made");
    if(!installNote.empty())reportSaved=writeUTF8(candidate,L"\r\n"+installNote+L"\r\n",true)&&reportSaved;
    result.level=reportSaved&&installNote.empty()?1:2;
    result.message=L"Done: "+std::to_wstring(done)+(done==1?L" change":L" changes")+L" made to the boot configuration.";
    result.message+=installNote;
    if(!reportSaved)result.message+=L" Some command output could not be saved.";
   }))reviewed.message=L"The boot configuration repair could not start. Press Start again.";
  };
 });
}
static void execute(HWND w){
#ifdef WAYMARK_READ_ONLY_UI
 (void)w;return;
#endif
if(child||repairJob||selection()<0)return;if(!finishStoreRebuild(w)){showRebuildPending();return;}if(registryChoice()){restoreRegistry(w);return;}if(bcdEditChoice()){editBcd(w);return;}Command c;std::wstring prefix,description;if(!plan(c,prefix,description)){SetWindowTextW(previewEdit,description.c_str());say(3,L"This cannot start yet. The reason is shown below.");return;}
 bool hasSource=sourceChoice();ReviewedDirectory targetGuard(text(targetEdit)),sourceGuard(hasSource?text(sourceEdit):L"");
 auto targetIdentity=targetGuard.identity,bootIdentity=sourceGuard.identity;
 if(targetIdentity.empty()||targetIdentity!=c.targetIdentity||(hasSource&&(bootIdentity.empty()||bootIdentity!=c.sourceIdentity))){say(3,L"The selected folder changed or could not be pinned. Nothing was started.");return;}
 const bool bootCode=chosen()==-9;
 bool boot=bootChoice(),repair=repairChoice();SetWindowTextW(previewEdit,description.c_str());auto prompt=description+L"\r\n\r\n"+(bootCode?L"This rewrites BIOS boot code. The first 4 KB of the disk and system partition are backed up first. The machine must be boot-tested afterward.":boot?L"This writes boot files and the BCD store on the explicitly selected system partition. The existing BCD store will be backed up first. The machine must be boot-tested afterward.":repair?L"This writes to the selected offline Windows installation.":L"A diagnostic does not request repairs; diagnostic logs will be written.");
 if(sfcChoice())prompt+=L"\r\nSFC uses the selected Windows folder's parent as /offbootdir. Other boot-directory layouts require a separate servicing workflow.";
 if(!confirm(w,boot?L"Repair the boot files?":repair?L"Start this repair?":L"Run this diagnostic?",prompt,boot?L"Repair boot files":repair?L"Start repair":L"Run diagnostic",repair))return;
 Command checked;std::wstring error;bool valid=buildCommand(checked,prefix,error);
 if(!valid||checked.Line()!=c.Line()||checked.facts!=c.facts||(gptChoice()&&!c.disk.matches(checked.disk))||NativeDirectoryIdentity(text(targetEdit))!=targetIdentity||(hasSource&&NativeDirectoryIdentity(text(sourceEdit))!=bootIdentity)){say(3,L"The target changed after review. Press Start again.");return;}
 const auto root=text(sourceEdit);
 std::unique_ptr<RecoveryBootCodeTarget> bootTarget;
 auto recheckBoot=[&]{return RecheckBootCode(c.bootCode,[&](BootCodeIdentity& out){return bootTarget->read(root,out);},error);};
 if(bootCode){
  bootTarget=std::make_unique<RecoveryBootCodeTarget>(root);
  if(!recheckBoot()){say(3,error);return;}
 }
 const bool bootFiles=boot&&!bootCode;
 const auto bootVolume=bootFiles?journal::volumeId(text(sourceEdit)):L"";
 if(bootFiles){
  if(bootVolume.empty()){say(3,L"The system partition could not be identified. Boot repair was not started.");return;}
  const auto bootTree=Lower(bootVolume+(uefiChoice()?L"EFI\\Microsoft\\Boot":L"Boot"));
  const auto folder=FinalPath(text(folderEdit));
  if(folder==bootTree||folder.rfind(bootTree+L"\\",0)==0){
   say(3,L"Choose a report folder outside the boot files being repaired.");return;
  }
 }
 const auto privatePrefix=recovery_report::detailPrefix(prefix);
 if(privatePrefix.empty()||!recovery_report::prepareDetails(privatePrefix)){say(3,L"The local diagnostic log folder is unavailable. Nothing was started.");return;}
 const auto candidate=prefix+L".report.txt";
 if(!writeUTF8(candidate,L"Waymark Windows Recovery / Version " WAYMARK_VERSION_TEXT L"\r\n"+description+L"\r\n")){say(3,L"The report cannot be created. Nothing was started.");return;}
 reportPath=candidate;outputPath=privatePrefix+L".tool-output.txt";
 StoreRollback rollback;
 pending=journal::Entry{};pending.what=choices[selection()].label;pendingBootVolume.clear();
 if(boot){
  std::wstring note,store;const bool code=chosen()==-9;
  if(!code){
   pending.kind=journal::Files;
   const auto& root=bootVolume;
   pendingBootUefi=uefiChoice();
   pendingBootVolume=root;store=StorePath(root,pendingBootUefi);
   if(rebuildPending(store)){say(3,L"Reopen Windows Recovery to review the interrupted boot rebuild on the selected partition.");return;}
   bool saved=journal::backupTree(root+(pendingBootUefi?L"EFI\\Microsoft\\Boot":L"Boot"),prefix+L".boot-before",pending);
   for(auto relative:journal::bootRootFiles(pendingBootUefi)){
    auto copyName=std::wstring(relative);
    copyName=copyName.substr(copyName.find_last_of(L'\\')+1);
    saved=journal::backupFile(root+relative,prefix+L"."+copyName+L"-before",pending)&&saved;
   }
   if(!saved){writeUTF8(reportPath,L"The boot files could not be backed up. Boot repair not started.\r\n",true);say(3,L"The boot files could not be backed up, so the boot repair was not started.");return;}
  }else pending.note=L"saved sectors: "+prefix+L".disk-first-4k / .bootsector-first-4k";
  if(!(code?backupBootSectors(*bootTarget,c.bootCode,prefix,note):backupBCD(store,prefix,note))||((chosen()==-4||chosen()==-5)&&!moveStoreAside(store,prefix,note))){
   writeUTF8(reportPath,L"Backup failed. Boot repair not started.\r\n",true);say(3,L"The backup failed, so the boot repair was not started.");return;
  }
  if(!writeUTF8(reportPath,note,true)){say(3,L"The backup report failed, so boot repair was not started.");return;}
 }
 SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};HANDLE output=CreateFileW(outputPath.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&sa,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(output==INVALID_HANDLE_VALUE){say(3,L"The tool output log cannot be created. Nothing was started.");return;}
 HANDLE input=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr);if(input==INVALID_HANDLE_VALUE){CloseHandle(output);say(3,L"The tool input handle is unavailable. Nothing was started.");return;}
 STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;si.StartupInfo.hStdInput=input;si.StartupInfo.hStdOutput=si.StartupInfo.hStdError=output;
 SIZE_T size=0;InitializeProcThreadAttributeList(nullptr,1,0,&size);std::vector<BYTE> attrs(size);si.lpAttributeList=(PPROC_THREAD_ATTRIBUTE_LIST)attrs.data();BOOL initialized=InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size);BOOL setup=initialized;HANDLE handles[]={output,input,freshFiles?freshFiles->inheritedLock():INVALID_HANDLE_VALUE};
 if(setup)setup=UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,
  (freshFiles?3u:2u)*sizeof(HANDLE),nullptr,nullptr);
 if(!pendingBootVolume.empty()&&journal::volumeId(text(sourceEdit))!=pendingBootVolume){
  if(initialized)DeleteProcThreadAttributeList(si.lpAttributeList);CloseHandle(input);CloseHandle(output);
  say(3,L"The system partition changed after review. Boot repair was not started.");return;
 }
 auto line=c.Line();const auto workingDirectory=systemDir();
 if(setup&&gptChoice()&&!RecheckMbr2Gpt(fs,text(targetEdit),c,error)){
  DeleteProcThreadAttributeList(si.lpAttributeList);CloseHandle(input);CloseHandle(output);
  writeUTF8(reportPath,error+L"\r\n",true);say(3,error);return;
 }
 if(setup&&bootCode&&!recheckBoot()){
  DeleteProcThreadAttributeList(si.lpAttributeList);CloseHandle(input);CloseHandle(output);
  writeUTF8(reportPath,error+L"\r\n",true);say(3,error);return;
 }
 PROCESS_INFORMATION pi{};BOOL ok=setup&&CreateProcessW(c.tool.c_str(),line.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,workingDirectory.c_str(),&si.StartupInfo,&pi);DWORD failure=GetLastError();if(initialized)DeleteProcThreadAttributeList(si.lpAttributeList);CloseHandle(input);CloseHandle(output);
 runningLine=c.Line();runningLabel=choices[selection()].label;
 if(!ok){writeUTF8(reportPath,L"CreateProcess failed: "+std::to_wstring(failure)+L"\r\n",true);ran(runningLine,L"could not start ("+std::to_wstring(failure)+L")");say(3,L"The tool could not start. See the report.");recoveryLayout(w);return;}
 rollback.started=true;CloseHandle(pi.hThread);outcome={};child=pi.hProcess;recording=repair;servicingTarget=targetGuard.release();servicingSource=sourceGuard.release();enabled(w,false);servicing(w,true);say(0,L"Running. Tool output appears below; servicing is never interrupted.");busyBar(w,true);SetTimer(w,1,500,nullptr);
}
static void exportOutcome(HWND w){
 const bool summary=sessionReport.pending;
 const bool command=outcome.finished&&!outcome.persisted;
 if(!summary&&!command)return;
 wchar_t path[32768]{};
 wcscpy_s(path,summary?L"Waymark-recovery-session.txt":L"Waymark-recovery-result.txt");
 OPENFILENAMEW save{sizeof(save)};save.hwndOwner=w;save.lpstrFile=path;save.nMaxFile=32768;save.lpstrFilter=L"Text report\0*.txt\0\0";save.lpstrDefExt=L"txt";save.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_OVERWRITEPROMPT;
 if(!GetSaveFileNameW(&save))return;
 auto body=summary?sessionReport.latest:std::wstring{};
 if(command)body+=(summary?L"\r\n":L"")+std::wstring(L"Waymark Windows Recovery / Version " WAYMARK_VERSION_TEXT L"\r\n")+outcome.text;
 if(!recovery_report::save(path,body)){notify(w,L"The report could not be exported",L"Choose a writable folder. The report is still retained.");return;}
 if(command)outcome.persisted=true;
 if(summary){
  sessionReport.savedPath=path;
  sessionReport.pending=false;
 }
 say(1,L"Report exported. Check the target before calling the repair successful.");
 recoveryLayout(w);
}
// ---------- layout: heading and stepper, one card per step, the status banner and the step's buttons ----------
static void setStep(HWND w,int s);
static void recoveryLayout(HWND w){RECT r;GetClientRect(w,&r);int width=MulDiv(r.right,96,ui::dpi),height=MulDiv(r.bottom,96,ui::dpi),span=width-48,cx=44,inner=span-40;ui::clearCards(w);auto show=[](HWND c,bool v){ShowWindow(c,v?SW_SHOWNA:SW_HIDE);};
 ui::place(ui::brandControl,24,16,40,40);ui::place(heading,80,12,260,34);ui::place(subtitle,80,48,span-56,23);ui::place(stepper,width-24-380,20,380,32);
 const bool choose=step==0,checking=step==1,repairing=step==2;
 for(HWND c:{listLabel,installList,GetDlgItem(w,20)})show(c,choose);show(GetDlgItem(w,30),false);for(HWND c:{checkLabel,checkList,GetDlgItem(w,207),GetDlgItem(w,209)})show(c,checking);show(GetDlgItem(w,214),checking&&dumps);show(GetDlgItem(w,208),repairing&&journal::undoable(session)>0);SetWindowTextW(GetDlgItem(w,208),(L"Undo all ("+std::to_wstring(journal::undoable(session))+L")").c_str());
 show(modeCombo,false);for(auto c:problemButtons)show(c,repairing);for(HWND c:{modeLabel,taskCombo,sourceLabel,sourceEdit,GetDlgItem(w,21),folderLabel,folderEdit,GetDlgItem(w,22),previewEdit,GetDlgItem(w,201),GetDlgItem(w,202),GetDlgItem(w,203)})show(c,repairing);
 const bool unsaved=sessionReport.pending||(outcome.finished&&!outcome.persisted);
 SetWindowTextW(GetDlgItem(w,204),sessionReport.pending?L"Export session report":L"Export result");
 show(GetDlgItem(w,204),repairing&&unsaved);EnableWindow(GetDlgItem(w,204),unsaved&&!child&&!repairJob);
 show(GetDlgItem(w,217),repairing&&!unsaved&&!sessionReport.savedPath.empty());
 const auto availableReport=sessionReport.openPath(reportPath);
 SetWindowTextW(GetDlgItem(w,202),sessionReport.pending?(availableReport==sessionReport.savedPath?L"Open earlier report":L"Open command report"):L"Open report");
 EnableWindow(GetDlgItem(w,202),!child&&!repairJob&&!availableReport.empty());
 const bool deadEnd=choose&&!discovery&&needsGuide()&&text(targetEdit).empty()&&std::any_of(installs.begin(),installs.end(),[](const Install&i){return i.running;});
 show(GetDlgItem(w,205),!repairing&&!deadEnd);show(GetDlgItem(w,OpenFixes),deadEnd);show(GetDlgItem(w,206),!choose);show(targetEdit,false);
 const int bottom=height-24-38,end=bottom-24;int y=142; /* the status banner sits under the header; the cards fill the rest */
 if(choose){ui::card(w,24,y,span,end-y);ui::place(listLabel,cx,y+16,inner-320,24);ui::place(GetDlgItem(w,20),cx+inner-180,y+10,180,34);const bool guide=needsGuide()&&!discovery;show(guideLabel,guide);const int listH=guide?std::min(end-y-68,std::max(1,int(installs.size()))*78+8):end-y-68;ui::place(installList,cx-6,y+56,inner+12,listH);if(guide){ui::place(guideLabel,cx,y+56+listH+16,inner,std::max(0,end-y-56-listH-28));InvalidateRect(guideLabel,nullptr,FALSE);}}
 if(!choose)show(guideLabel,false);
 if(checking){ui::card(w,24,y,span,end-y);int right=inner; /* buttons run left to right: check again, registry, crash dumps */if(dumps){right-=196;ui::place(GetDlgItem(w,214),cx+right,y+10,196,34);right-=8;}right-=160;ui::place(GetDlgItem(w,209),cx+right,y+10,160,34);right-=8+124;ui::place(GetDlgItem(w,207),cx+right,y+10,124,34);ui::place(checkLabel,cx,y+16,right-16,24);ui::place(checkList,cx-6,y+52,inner+12,end-y-62);}
 if(repairing){ui::card(w,24,y,span,214);ui::place(modeLabel,cx,y+14,inner,22);{const int pw=(inner-4*8)/ProblemCount;for(int i=0;i<ProblemCount;++i)ui::place(problemButtons[i],cx+i*(pw+8),y+42,pw,34);}ui::place(taskCombo,cx,y+86,inner,220);y+=44;const int half=(inner-24)/2;ui::place(sourceLabel,cx,y+88,half,22);ui::place(sourceEdit,cx,y+116,half-108,32);ui::place(GetDlgItem(w,21),cx+half-100,y+116,100,32);
  ui::place(folderLabel,cx+half+24,y+88,half,22);ui::place(folderEdit,cx+half+24,y+116,half-108,32);ui::place(GetDlgItem(w,22),cx+inner-100,y+116,100,32);y+=182;ui::card(w,24,y,span,end-y);ui::place(previewEdit,40,y+12,span-32,std::max(24,end-y-24));}
 ui::place(statusLabel,24,84,span,46);ui::place(progress,24,bottom-14,span,8);
 /* one action row in workflow order: back, then the main action (primary), then what follows a run */
 ui::actionBar(w,bottom-12);{int x=24;for(int id:{206,205,int(OpenFixes),201,202,203,204,208,217}){HWND c=GetDlgItem(w,id);if(!(GetWindowLongW(c,GWL_STYLE)&WS_VISIBLE))continue;const int wide=std::max(id==205||id==201||id==OpenFixes?160:id==206?96:116,ui::fitButton(c));ui::place(c,x,bottom,wide,38);x+=wide+8;}}
 ui::laidOut(w);
}
static void setStep(HWND w,int s){if(diagnosis||discovery)return;step=s;{static const wchar_t*names[]={L"Windows",L"Diagnose",L"Repair"};SetWindowTextW(stepper,(L"Step "+std::to_wstring(s+1)+L" of 3: "+names[s]).c_str());}static const wchar_t*about[]={L"Choose the Windows to repair. Nothing is changed until you confirm a repair.",L"Read-only checks of the boot configuration, start-up files, registry, updates and disk.",L"Run a diagnostic or repair. Each command is shown in full and confirmed first."};
 SetWindowTextW(subtitle,about[s]);SetWindowTextW(GetDlgItem(w,205),s==0?L"Next: Diagnose":L"Next: Repair");InvalidateRect(stepper,nullptr,FALSE);recoveryLayout(w);if(s==1)diagnose(w);if(s==2)modes(w);if(s==0)chooseInstall(w);}
static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){if(LRESULT painted=0;ui::paintSurface(w,msg,painted))return painted;switch(msg){case WM_CREATE:{ui::init(w);ui::surface(w);nativeProcess=native();heading=ui::text(w,L"Windows Recovery",1,ui::title);subtitle=ui::text(w,L"",2);ui::secondary(subtitle);for(auto c:{heading,subtitle})SetPropW(c,L"WaymarkCanvas",(HANDLE)1);
 stepper=CreateWindowW(L"STATIC",L"Steps",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)40,nullptr,nullptr);statusLabel=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)6,nullptr,nullptr);
 listLabel=ui::text(w,L"Windows installations on this computer",3,ui::section,SS_ENDELLIPSIS);checkLabel=ui::text(w,L"Checks",7,ui::section,SS_ENDELLIPSIS);modeLabel=ui::text(w,L"What is wrong with this Windows?",8,ui::section); // a long name ends in ... instead of losing words
 guideLabel=CreateWindowW(L"STATIC",L"",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)231,nullptr,nullptr);
 installList=CreateWindowW(L"LISTBOX",L"Windows installations",WS_CHILD|WS_TABSTOP|WS_VSCROLL|LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,0,0,1,1,w,(HMENU)220,nullptr,nullptr);
 checkList=CreateWindowW(L"LISTBOX",L"Checks",WS_CHILD|WS_TABSTOP|WS_VSCROLL|LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,0,0,1,1,w,(HMENU)221,nullptr,nullptr);for(auto l:{installList,checkList})ui::modern(l);
 targetEdit=edit(w,210);sourceLabel=ui::text(w,L"Repair source",4,ui::section);sourceEdit=edit(w,211);SendMessageW(sourceEdit,EM_SETCUEBANNER,TRUE,(LPARAM)L"Another Windows folder, or choose one");
 folderLabel=ui::text(w,L"Report folder (persistent storage in WinPE)",5,ui::section);folderEdit=edit(w,212);previewEdit=edit(w,215,true);ui::autoScroll(previewEdit);modeCombo=combo(w,213);
 for(auto&choice:choices)SendMessageW(modeCombo,CB_ADDSTRING,0,(LPARAM)choice.label);SendMessageW(modeCombo,CB_SETCURSEL,0,0);ShowWindow(modeCombo,SW_HIDE);
 for(int i=0;i<ProblemCount;++i)problemButtons[i]=ui::button(w,problemNames[i],ProblemFirst+i);taskCombo=combo(w,TaskPick);ui::button(w,L"Repair this Windows in WayFix",OpenFixes,true);ShowWindow(GetDlgItem(w,OpenFixes),SW_HIDE);syncPicker();
 ui::button(w,L"Another location...",20);ui::button(w,L"Choose...",21);ui::button(w,L"Change...",22);ui::button(w,L"Find again",30);ui::button(w,L"Check again",207);ui::button(w,L"Registry Viewer",209);ui::button(w,L"Open crash dumps",214);ui::button(w,L"Undo all",208);ui::button(w,L"Copy summary",217);ui::button(w,L"Run diagnostic",201,true);ui::button(w,L"Export result",204);ui::button(w,L"Open report",202);ui::button(w,L"Open output",203);ui::button(w,L"Next: Diagnose",205,true);ui::button(w,L"‹  Back",206);
 for(int id:{202,203,204})EnableWindow(GetDlgItem(w,id),FALSE);EnableWindow(GetDlgItem(w,205),FALSE);progress=CreateWindowW(L"STATIC",L"Servicing activity",WS_CHILD|SS_OWNERDRAW,0,0,1,1,w,(HMENU)230,nullptr,nullptr);
 {auto reports=waymark_local::folder();
 if(!reports.empty()){
  reports+=L"\\Reports";
  if(!CreateDirectoryW(reports.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)reports.clear();
  else if(!fs.Directory(reports)||!fs.NoReparse(reports))reports.clear();
 }
 SetWindowTextW(folderEdit,reports.c_str());}
 // Tab follows reading order, top to bottom and left to right, step by step: tab stops take the z-order they are created in
 {HWND after=targetEdit;for(HWND c:{GetDlgItem(w,30),GetDlgItem(w,20),installList,GetDlgItem(w,207),GetDlgItem(w,209),GetDlgItem(w,214),checkList,problemButtons[0],problemButtons[1],problemButtons[2],problemButtons[3],problemButtons[4],taskCombo,sourceEdit,GetDlgItem(w,21),folderEdit,GetDlgItem(w,22),previewEdit,GetDlgItem(w,206),GetDlgItem(w,205),GetDlgItem(w,201),GetDlgItem(w,202),GetDlgItem(w,203),GetDlgItem(w,204),GetDlgItem(w,208),GetDlgItem(w,217)}){SetWindowPos(c,after,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOREDRAW);after=c;}}
 setStep(w,0);PostMessageW(w,WM_APP+5,0,0);return 0;}
 case WM_APP+5:recoverInterruptedBcds(w);discover(w);InvalidateRect(installList,nullptr,TRUE);return 0; // after the window shows: reading hives takes a moment
 case WM_MEASUREITEM:{auto m=reinterpret_cast<MEASUREITEMSTRUCT*>(lp);if(m->CtlID==220){m->itemHeight=ui::d(78);return TRUE;}if(m->CtlID==221){m->itemHeight=ui::d(66);return TRUE;}break;}
 case WM_SIZE:recoveryLayout(w);return 0;
 case WM_DRAWITEM:{auto p=reinterpret_cast<DRAWITEMSTRUCT*>(lp);if(p->CtlID==220){ui::buffered(p,drawInstall);return TRUE;}if(p->CtlID==221){ui::buffered(p,drawCheck);return TRUE;}if(p->CtlID==40){ui::buffered(p,drawStepper);return TRUE;}if(p->CtlID==6){ui::buffered(p,drawStatus);return TRUE;}if(p->CtlID==230){ui::buffered(p,drawBusy);return TRUE;}if(p->CtlID==231){ui::buffered(p,drawGuide);return TRUE;}if(ui::drawButton(lp))return TRUE;break;}
 case WM_CTLCOLORSTATIC:return ui::color((HDC)wp,(HWND)lp);
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(wp,lp))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:RemoveWindowSubclass(modeCombo,ui::comboProc,10);RemoveWindowSubclass(taskCombo,ui::comboProc,10);ui::changeDpi(w,MAKELONG(ui::dpi,ui::dpi),0);ui::dropdown(modeCombo);ui::dropdown(taskCombo);SetWindowTheme(modeCombo,ui::highContrast?L"":L"CFD",nullptr);for(auto c:{installList,checkList,previewEdit})SetWindowTheme(c,ui::highContrast?L"":L"Explorer",nullptr);recoveryLayout(w);if(viewer::win)PostMessageW(viewer::win,WM_THEMECHANGED,0,0);return 0;
 case WM_DPICHANGED:ui::changeDpi(w,wp,lp);SendMessageW(modeCombo,CB_SETITEMHEIGHT,(WPARAM)-1,ui::d(22));SendMessageW(taskCombo,CB_SETITEMHEIGHT,(WPARAM)-1,ui::d(22));SendMessageW(installList,LB_SETITEMHEIGHT,0,ui::d(78));SendMessageW(checkList,LB_SETITEMHEIGHT,0,ui::d(66));recoveryLayout(w);if(viewer::win)PostMessageW(viewer::win,WM_THEMECHANGED,0,0);return 0;
 case WM_GETMINMAXINFO:((MINMAXINFO*)lp)->ptMinTrackSize={ui::d(920),ui::d(640)};return 0;
 case WM_COMMAND:{if(diagnosis||discovery||repairJob)return 0;int id=LOWORD(wp),event=HIWORD(wp);if(id==213&&event==CBN_SELCHANGE&&!child){modes(w);return 0;}if(id==TaskPick&&event==CBN_SELCHANGE&&!child){pickTask(w);return 0;}if(id==220&&event==LBN_SELCHANGE&&!child){chooseInstall(w);return 0;}if(id==220&&event==LBN_DBLCLK&&!child&&!text(targetEdit).empty()){setStep(w,1);return 0;}if(event!=BN_CLICKED||child)return 0;
  if(id>=ProblemFirst&&id<ProblemFirst+ProblemCount){pickProblem(w,id-ProblemFirst);return 0;}if(id==OpenFixes){openFixes(w);return 0;}
  switch(id){case 20:addBrowsed(w);break;case 21:chooseSource(w);break;case 22:browse(w,folderEdit);break;case 30:discover(w);break;case 207:diagnose(w);InvalidateRect(checkList,nullptr,TRUE);break;case 208:undoAll(w);break;case 217:copySummary(w);break;case 214:openDumps(w);break;case 209:if(auto*i=current();i&&!viewer::open(w,i->windows,i->facts.product+L" on "+i->windows.substr(0,2)))say(2,L"The registry viewer is still reading the previous Windows. Press Registry viewer again when it has finished.");break;case 205:if(!text(targetEdit).empty())setStep(w,step+1);break;case 206:setStep(w,step-1);break;
   case 201:execute(w);break;case 204:exportOutcome(w);break;case 202:{const auto open=sessionReport.openPath(reportPath);if(!open.empty()&&reinterpret_cast<INT_PTR>(ShellExecuteW(w,L"open",open.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)say(2,L"Windows could not open "+open+L".");break;}case 203:if(!outputPath.empty())ShellExecuteW(w,L"open",outputPath.c_str(),nullptr,nullptr,SW_SHOWNORMAL);break;}return 0;}
 case WM_DEVICECHANGE:if(wp==DBT_DEVICEARRIVAL||wp==DBT_DEVICEREMOVECOMPLETE)SetTimer(w,41,1500,nullptr);return TRUE;
 case WM_TIMER:if(wp==41){KillTimer(w,41);if(step==0&&!discovery&&!diagnosis&&!child&&!repairJob&&session.empty()&&runs.empty()&&sessionPath.empty())discover(w);return 0;}if(wp==4){busySweep=(busySweep+60)%1000;InvalidateRect(progress,nullptr,FALSE);return 0;}if(wp==2){finishDiagnosis(w);return 0;}if(wp==3){finishDiscovery(w);return 0;}if(wp==5){finishRepair(w);return 0;}if(child){showTail();if(WaitForSingleObject(child,0)==WAIT_OBJECT_0){DWORD code=ERROR_GEN_FAILURE;if(!GetExitCodeProcess(child,&code))code=ERROR_GEN_FAILURE;CloseHandle(child);child=nullptr;if(servicingTarget!=INVALID_HANDLE_VALUE)CloseHandle(servicingTarget);if(servicingSource!=INVALID_HANDLE_VALUE)CloseHandle(servicingSource);servicingTarget=servicingSource=INVALID_HANDLE_VALUE;const auto movedStore=freshKept;KillTimer(w,1);busyBar(w,false);servicing(w,false);progress_card::taskbarProgress(w,0,0,code?TBPF_ERROR:TBPF_NOPROGRESS);progress_card::flashIfAway(w);if(freshFiles){
  if(!finishStoreRebuild(w))writeUTF8(reportPath,rebuildPendingMessage()+L"\r\n",true);
  else writeUTF8(reportPath,L"The boot rebuild journal was resolved. Saved boot configurations are retained for review.\r\n",true);
 }if(recording){
  if(!pendingBootVolume.empty()){
   journal::finishBootRepair(pending,pendingBootVolume,pendingBootUefi,movedStore);
   if(!pending.note.empty())writeUTF8(reportPath,pending.note+L"\r\n",true);
  }
  pendingBootVolume.clear();pending.what+=L" (exit code "+std::to_wstring(code)+L")";journal::pin(pending);session.push_back(pending);recording=false;}report_io::Finish(outcome,code,outputPath,[](const std::wstring& value){return writeUTF8(reportPath,value,true);});ran(runningLine,L"exit code "+std::to_wstring(code));bench(runningLabel,L"exit code "+std::to_wstring(code));enabled(w,true);
  say(code==0?1:2,outcome.persisted?L"The tool finished with exit code "+std::to_wstring(code)+L". The command report is saved. Read the output and check Windows before calling it repaired.":L"The tool finished with exit code "+std::to_wstring(code)+L", but the report could not be saved. Use Export result; the outcome is kept.");EnableWindow(GetDlgItem(w,204),TRUE);showTail();EnableWindow(GetDlgItem(w,202),TRUE);EnableWindow(GetDlgItem(w,203),TRUE);recoveryLayout(w);if(freshFiles)showRebuildPending();}}return 0;
 case WM_CLOSE:if(repairJob){say(2,L"A repair is still in progress. Wait for it to finish before closing.");return 0;}if(viewer::busy()){viewer::closeOwner=true;SendMessageW(viewer::win,WM_CLOSE,0,0);say(2,L"Closing when the read-only registry request finishes.");return 0;}if(discovery){closeAfterDiscovery=true;say(2,L"Closing when the search for Windows installations finishes. Nothing was changed.");return 0;}if(diagnosis){closeAfterDiagnosis=true;say(2,L"Closing when the current read-only checks finish. No repair was started.");return 0;}if(child){say(2,L"A servicing operation is still running. Wait for it to finish before closing.");return 0;}DestroyWindow(w);return 0;case WM_DESTROY:ui::cleanup();PostQuitMessage(0);return 0;}
 return DefWindowProcW(w,msg,wp,lp);}
static bool routeRecoveryMessage(HWND owner,MSG*message){
 if(message->message==WM_KEYDOWN&&message->wParam==VK_F5&&!(viewer::win&&GetAncestor(message->hwnd,GA_ROOT)==viewer::win)){ // F5: look for Windows again
  const int id=GetDlgItem(owner,30)?30:1;if(HWND button=GetDlgItem(owner,id);button&&IsWindowEnabled(button)&&(id!=30||step==0)/* later steps keep the chosen Windows */)SendMessageW(owner,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),LPARAM(button));return true;}
 return (viewer::win&&IsWindow(viewer::win)&&IsDialogMessageW(viewer::win,message))||IsDialogMessageW(owner,message);}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show){
 ui::awareness();bool registryOnly=false,accountsOnly=false;
 int count=0;if(auto args=CommandLineToArgvW(GetCommandLineW(),&count)){
  if(count==3&&!wcscmp(args[1],L"--windows"))wanted=args[2];
  registryOnly=count==2&&!wcscmp(args[1],L"--registry-viewer");
  accountsOnly=count==2&&!wcscmp(args[1],L"--account-recovery");LocalFree(args);
 }
 if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)))return 1;
 struct Apartment {~Apartment(){CoUninitialize();}} apartment;
 INITCOMMONCONTROLSEX common{sizeof(common),ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES|ICC_TREEVIEW_CLASSES};InitCommonControlsEx(&common);
 HWND window=nullptr;
 if(accountsOnly){
  window=account_ui::open(instance,show);
  if(!window)return 1;
 }else if(registryOnly){
  std::wstring path,found; // a found Windows opens with all its hives; a browsed file opens alone
  if(!registry_start::choose(path,found))return 0;
  if(!(found.empty()?viewer::openFile(path):viewer::open(nullptr,found,found)))return 1;
  window=viewer::win;
 }else{
  WNDCLASSW c{};c.lpfnWndProc=proc;c.hInstance=instance;c.hCursor=LoadCursorW(nullptr,IDC_ARROW);
  c.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);c.lpszClassName=L"WaymarkWindowsRecovery";
  if(!RegisterClassW(&c))return 1;
  window=CreateWindowExW(0,c.lpszClassName,L"Waymark - Windows Recovery",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
    CW_USEDEFAULT,CW_USEDEFAULT,980,780,nullptr,nullptr,instance,nullptr);
  if(!window)return 1;
  ui::initialSize(window,980,780);ShowWindow(window,show);
 }
 MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){
  if(!routeRecoveryMessage(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
 }
 return int(message.wParam);
}
