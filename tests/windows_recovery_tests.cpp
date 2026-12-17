#include "../src/windows_recovery_core.hpp"
#include "../src/recovery_applicability.hpp"
#include "../src/recovery_journal.hpp"
#include <set>
#include <map>
#include <cstdio>
using namespace Recovery;
struct MockFS:FileSystem {
 bool compatibility=true,aliasSource=false;
 bool Identity(const std::wstring& p,std::wstring& out)override{out=aliasSource?L"same-volume-directory":Lower(p);return true;}
 bool Compatible(const std::wstring&,const std::wstring&,const std::wstring&,std::wstring& facts,std::wstring& error)override{facts=L"Mock validated architecture/version";if(!compatibility)error=L"Incompatible mock image/tool";return compatibility;}
 bool pe=false,partitionOK=true;
 bool WinPE()override{return pe;}
 bool BootPartition(const std::wstring&,const std::wstring&,bool,std::wstring& e)override{if(!partitionOK)e=L"Partition mismatch";return partitionOK;}
 std::string diskSerial="fixture-serial";
 unsigned long long diskBytes=4096;
 unsigned long diskNumber=2,diskSignature=0;
 bool ReadDiskIdentity(const std::wstring&,DiskIdentity& id,std::wstring&)override{
  id={diskNumber,diskBytes,diskSerial,diskSignature};return !diskSerial.empty()||diskSignature;
 }
 BootCodeIdentity bootCode{L"fixture-volume",{2,4096,"fixture-serial"},11,1,512,2048,7,29};
 bool ReadBootCodeIdentity(const std::wstring&,BootCodeIdentity& out)override{out=bootCode;return true;}
 bool mbrDisk=true;bool DiskOf(const std::wstring&,unsigned long& d,bool& m,std::wstring&)override{d=2;m=mbrDisk;return true;}
 std::set<std::wstring> directories={L"d:\\windows",L"e:\\repair\\windows",L"c:\\windows",L"y:\\"};
 std::set<std::wstring> missing,reparse,remote;std::wstring running=L"c:\\windows";
 bool Canonical(const std::wstring& p,std::wstring& out)override{out=p;for(auto& c:out)if(c==L'/')c=L'\\';if(out.find(L"..")!=out.npos)return false;return true;}
 bool MissingDirectory(const std::wstring&p)override{return !Directory(p);}
 bool Directory(const std::wstring& p)override{return directories.count(Lower(p))!=0;}
 bool File(const std::wstring& p)override{return !missing.count(Lower(p));}
 bool Local(const std::wstring& p)override{return !remote.count(Lower(p));}
 bool NoReparse(const std::wstring& p)override{return !reparse.count(Lower(p));}
 bool RunningWindows(const std::wstring& p)override{return Lower(p)==running;}
};
int main(){unsigned count=0,failed=0;auto check=[&](bool ok,const char* label){++count;if(!ok)++failed;printf("%s %s\n",ok?"PASS":"FAIL",label);};
 auto build=[](MockFS& fs,Operation op,const std::wstring& target,const std::wstring& source,Command& cmd){std::wstring err;return Build(fs,op,target,source,L"C:\\Windows\\System32",L"C:\\Logs\\a.sfc.log",cmd,err);};
 struct StoreFiles {
  std::map<std::wstring,std::string> data;
  std::string partition="fixture-partition";
  bool locked=false, failPublish=false, failRename=false,failRemove=false,cleanBcd=true;
  std::string partitionIdentity(const std::wstring&)const{return partition;}
  journal::BcdFile state(const std::wstring& file)const{
   return data.count(file)?journal::BcdFile::Present:journal::BcdFile::Missing;
  }
  bool isUsable(const std::wstring& file)const{return cleanBcd&&data.count(file);}
  bool create(const std::wstring& file,const std::string& text){
   return !failPublish&&(locked=data.emplace(file,text).second);
  }
  bool move(const std::wstring& from,const std::wstring& to){
   if(failRename||!data.count(from)||data.count(to))return false;
   data[to]=data.at(from);data.erase(from);return true;
  }
  bool restore(const std::wstring& from,const std::wstring& to,bool keepCurrent){
   if(keepCurrent&&!move(to,to+L".retained-fixture"))return false;
   return move(from,to);
  }
  bool remove(const std::wstring& file){
   if(failRemove)return false;
   data.erase(file);locked=false;return true;
  }
 };
 {
  using journal::BcdDecision;
  using journal::BcdResult;
  const std::wstring store=L"S:\\Boot\\BCD",kept=store+L".waymark-old-42",marker=journal::bcdMarker(store);
  StoreFiles files{{{store,"original"}}};
  auto begin=[&]{return journal::beginBcdRebuild(files,store,kept);};
  auto recover=[&](BcdDecision choice){
   auto record=journal::parseBcdRecord(store,files.data.at(marker));
   return journal::recoverBcdRebuild(files,store,record,choice);
  };
  files.failPublish=true;
  check(!begin()&&files.data.count(store)&&!files.data.count(marker)&&!files.data.count(kept),
   "a failed marker publication leaves the live BCD as it was");
  files.failPublish=false;
  check(journal::publishBcdMarker(files,store,kept)=="fixture-partition"&&
   files.data.count(store)&&!files.data.count(kept),"marker publication precedes the first rename");
  check(recover(BcdDecision::Inspect)==BcdResult::Cleared&&files.data.at(store)=="original","restart after marker alone keeps the live store");
  check(begin()&&files.locked&&!files.data.count(store)&&files.data.count(kept),"rebuild persists its journal before moving the original BCD");
  files.locked=false;
  files.partition="different-partition";
  check(recover(BcdDecision::Inspect)==BcdResult::WrongPartition&&!files.data.count(store)&&files.data.count(marker),
   "a copied journal is refused on a different partition");
  files.partition="fixture-partition";
  check(recover(BcdDecision::Inspect)==BcdResult::Restored&&files.data.at(store)=="original"&&!files.data.count(marker),"restart after rename and before BCDBoot restores original");
  check(begin(),"start rebuild for interruption after BCDBoot");
  files.data[store]="rebuilt";files.locked=false;
  check(recover(BcdDecision::Inspect)==BcdResult::NeedsDecision&&files.data.at(store)=="rebuilt"&&files.data.count(marker),"both stores stay in place until technician decides");
  check(recover(BcdDecision::Restore)==BcdResult::Restored&&files.data.at(store)=="original"&&
   files.data.at(store+L".retained-fixture")=="rebuilt"&&!files.data.count(marker),"approved restore retains the current store beside the original");
  check(begin(),"start rebuild to keep completed output");
  files.data[store]="rebuilt";
  check(recover(BcdDecision::Keep)==BcdResult::Cleared&&files.data.at(store)=="rebuilt"&&files.data.at(kept)=="original"&&!files.data.count(marker),"confirmed keep retains backup and clears journal");
  files.data.erase(kept);
  files.failRename=true;
  check(!begin()&&files.data.at(store)=="rebuilt"&&!files.data.count(marker),"normal rename failure clears its unused journal");
  files.failRename=false;
  files.data[marker]="BCD\nBCD.waymark-old-42\n";
  check(recover(BcdDecision::Inspect)==BcdResult::NeedsDecision&&files.data.count(marker),
   "legacy marker requires confirmation even with only one store");
  check(recover(BcdDecision::Keep)==BcdResult::Cleared&&files.data.at(store)=="rebuilt","confirmed legacy cleanup leaves the current BCD");
  check(begin(),"start rebuild for cleanup retry");
  files.failRemove=true;
  check(recover(BcdDecision::Inspect)==BcdResult::Failed&&files.data.at(store)=="rebuilt"&&files.data.count(marker),"failed journal cleanup retains evidence for retry");
  files.failRemove=false;
  check(recover(BcdDecision::Inspect)==BcdResult::Cleared&&!files.data.count(marker),"restart after rollback and before cleanup is idempotent");
  files.data[marker]="incomplete fixture";
  check(recover(BcdDecision::Inspect)==BcdResult::InvalidMarker&&files.data.count(marker),"incomplete marker is never used to restore");
  files.cleanBcd=false;
  check(!journal::clearInvalidBcd(files,store)&&files.data.count(marker),"invalid marker cannot be cleared without a usable current BCD");
  files.cleanBcd=true;
  check(journal::clearInvalidBcd(files,store)&&files.data.at(store)=="rebuilt","confirmed clear retains the checked current store");
 }
 Command c;MockFS fs;Target t;std::wstring err;
 {using namespace recovery_metadata;Image target{IMAGE_FILE_MACHINE_AMD64,10,0,22621,100},tool{IMAGE_FILE_MACHINE_AMD64,10,0,26100,200};
 check(ToolSupports(target,tool,26100,IMAGE_FILE_MACHINE_AMD64,true,err),"matching modern native servicing facts accepted");
 {wchar_t system[MAX_PATH]{};GetSystemDirectoryW(system,MAX_PATH);Image kernel;
  check(ReadImage(std::wstring(system)+L"\\kernel32.dll",kernel)&&kernel.major==10&&kernel.build>=10240,"real Windows file versions are read (no 6.2 compatibility version in a program without a Windows 10 manifest)");}
 tool.build=19041;check(!ToolSupports(target,tool,19045,IMAGE_FILE_MACHINE_AMD64,false,err),"Windows 10 DISM cannot service a Windows 11 target");tool.build=26100;
 target.machine=IMAGE_FILE_MACHINE_I386;check(!ToolSupports(target,tool,26100,IMAGE_FILE_MACHINE_AMD64,true,err),"x64 PE rejects an x86 target in the offered workflow");target.machine=IMAGE_FILE_MACHINE_AMD64;
 target.build=7601;check(!ToolSupports(target,tool,26100,IMAGE_FILE_MACHINE_AMD64,false,err),"Windows 11 environment rejects Windows 7 target");target.build=22621;
 SourceFacts a{L"Professional",L"Client",100,{L"en-US",L"fr-CA"},true},b=a;Image source=target;
 check(SourceSupports(target,source,a,b,err),"matching source edition languages and patch level accepted");b.languages.erase(L"fr-CA");check(!SourceSupports(target,source,a,b,err),"missing source language rejected");b=a;b.revision=99;check(!SourceSupports(target,source,a,b,err),"older source cumulative update rejected");b=a;b.known=false;check(!SourceSupports(target,source,a,b,err),"unreadable source facts block repair");}
 fs.aliasSource=true;check(!build(fs,Operation::RepairStore,L"D:\\Windows",L"E:\\Repair\\Windows",c),"aliased repair source rejected by resolved directory identity");fs.aliasSource=false;
 fs.compatibility=false;check(!build(fs,Operation::RepairFiles,L"D:\\Windows",L"",c),"unsupported or unknown servicing environment rejected");fs.compatibility=true;
 check(!build(fs,(Operation)99,L"D:\\Windows",L"E:\\Repair\\Windows",c),"unknown action rejected");
 check(ValidateWindows(fs,L"D:\\Windows",t,err)&&t.root==L"D:\\", "valid offline root and Windows folder");
 check(ValidateWindows(fs,L"E:\\Repair\\Windows\\",t,err)&&t.root==L"E:\\Repair\\", "mounted image root retained");
 check(!ValidateWindows(fs,L"C:\\Windows",t,err),"running Windows rejected");
 fs.running=L"d:\\windows";check(!ValidateWindows(fs,L"D:\\Windows",t,err),"running target identity rejected independent of C drive");fs.running=L"c:\\windows";
 for(auto p:{L"Windows",L"D:Windows",L"\\\\server\\share\\Windows",L"\\\\?\\D:\\Windows",L"D:\\Windows\r\n",L"D:\\Windows & bad",L"D:\\Windows|bad",L"D:\\Windows\"bad",L"D:\\Windows:stream",L"D:\\Win*",L"D:\\%TEMP%\\Windows"})check(!ValidateWindows(fs,p,t,err),"unsafe/nonlocal path rejected");
 check(!ValidateWindows(fs,L"D:\\NotWindows",t,err),"Windows folder itself required");
 fs.missing.insert(L"d:\\windows\\system32\\ntoskrnl.exe");check(!ValidateWindows(fs,L"D:\\Windows",t,err),"missing kernel rejected");fs.missing.clear();
 fs.missing.insert(L"d:\\windows\\system32\\config\\system");check(!ValidateWindows(fs,L"D:\\Windows",t,err),"missing SYSTEM hive rejected");fs.missing.clear();
 fs.reparse.insert(L"d:\\windows");check(!ValidateWindows(fs,L"D:\\Windows",t,err),"target junction rejected");fs.reparse.clear();
 fs.reparse.insert(L"d:\\windows\\system32\\config\\system");check(!ValidateWindows(fs,L"D:\\Windows",t,err),"hive reparse path rejected");fs.reparse.clear();
 fs.remote.insert(L"d:\\windows");check(!ValidateWindows(fs,L"D:\\Windows",t,err),"mapped network drive rejected");fs.remote.clear();
 // External contract: Microsoft SFC syntax (not DISM syntax):
 // https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/sfc
 // Example: /offbootdir=D:\ /offwindir=d:\windows; syntax also specifies /offlogfile=<path>.
 const std::vector<std::wstring> microsoftSfcArguments={L"/verifyonly",L"/offbootdir=D:\\",L"/offwindir=D:\\Windows",L"/offlogfile=C:\\Logs\\a.sfc.log"};
 check(build(fs,Operation::VerifyFiles,L"D:\\Windows",L"",c)&&c.tool==L"C:\\Windows\\System32\\sfc.exe"&&c.arguments==microsoftSfcArguments,"SFC arguments match Microsoft equals-separator contract including offline log");
 check(build(fs,Operation::RepairFiles,L"D:\\Windows",L"",c)&&c.arguments[0]==L"/scannow","SFC repair uses explicit separate mode");
 check(build(fs,Operation::CheckStore,L"D:\\Windows",L"",c)&&c.arguments[2]==L"/CheckHealth","DISM quick health diagnostics");
 check(build(fs,Operation::ScanStore,L"D:\\Windows",L"",c)&&c.arguments[2]==L"/ScanHealth","DISM scan diagnostics");
 check(!build(fs,Operation::RepairStore,L"D:\\Windows",L"",c),"DISM repair requires explicit source");
 check(!build(fs,Operation::RepairStore,L"D:\\Windows",L"d:\\windows",c),"damaged target cannot be repair source");
 check(build(fs,Operation::RepairStore,L"D:\\Windows",L"E:\\Repair\\Windows",c)&&c.arguments[3]==L"/Source:E:\\Repair\\Windows"&&c.arguments[4]==L"/LimitAccess","DISM explicit compatible-source argument and offline limit");
 check(c.arguments[5]==L"/NoRestart"&&c.arguments[6]==L"/LogPath:C:\\Logs\\a.sfc.log","DISM disables reboot and sets own tool log");
 check(build(fs,Operation::RepairStore,L"D:\\Windows",L"C:\\Windows",c),"running Windows may be selected as separate repair source");
 fs.missing.insert(L"c:\\windows\\system32\\dism.exe");check(!build(fs,Operation::ScanStore,L"D:\\Windows",L"",c),"missing servicing feature rejected");fs.missing.clear();
 fs.reparse.insert(L"c:\\windows\\system32\\sfc.exe");check(!build(fs,Operation::RepairFiles,L"D:\\Windows",L"",c),"tool reparse rejected");fs.reparse.clear();
 check(Quote(L"D:\\")==L"\"D:\\\\\"","trailing backslash escaped inside argument quotes");
 check(Quote(L"path with spaces")==L"\"path with spaces\"","spaces retained as one quoted argument");
 check(IsRepair(Operation::RepairFiles)&&IsRepair(Operation::RepairStore)&&!IsRepair(Operation::VerifyFiles)&&!IsRepair(Operation::ScanStore),"only explicit repair operations classified writes");
 // Microsoft DISM: Dism /Image:C:\ /Cleanup-Image /RevertPendingActions (offline image only)
 check(build(fs,Operation::RevertPending,L"D:\\Windows",L"",c)&&c.tool==L"C:\\Windows\\System32\\dism.exe"&&c.arguments==std::vector<std::wstring>({L"/Image:D:\\",L"/Cleanup-Image",L"/RevertPendingActions",L"/NoRestart",L"/LogPath:C:\\Logs\\a.sfc.log"}),"pending updates are reverted on the offline image only");
 check(build(fs,Operation::CheckDisk,L"D:\\Windows",L"",c)&&c.tool==L"C:\\Windows\\System32\\chkdsk.exe"&&c.arguments==std::vector<std::wstring>({L"D:",L"/F"}),"CHKDSK /F targets the drive of the offline Windows");
 check(build(fs,Operation::CheckSurface,L"D:\\Windows",L"",c)&&c.arguments[1]==L"/R","CHKDSK /R is a separate, slower choice");
 {std::wstring e;check(!Build(fs,Operation::CheckDisk,L"D:\\Windows",L"",L"C:\\Windows\\System32",L"D:\\Logs\\a.log",c,e)&&e.find(L"another drive")!=std::wstring::npos,"CHKDSK refuses a report folder on the drive it must lock");}
 check(!build(fs,Operation::CheckDisk,L"E:\\Repair\\Windows",L"",c),"CHKDSK refuses a Windows inside a folder (a mounted image)");
 check(!build(fs,Operation::CheckDisk,L"C:\\Windows",L"",c),"CHKDSK never targets the running Windows");
 fs.missing.insert(L"c:\\windows\\system32\\chkdsk.exe");check(!build(fs,Operation::CheckDisk,L"D:\\Windows",L"",c),"missing CHKDSK rejected");fs.missing.clear();
 check(IsRepair(Operation::RevertPending)&&IsRepair(Operation::CheckDisk)&&IsRepair(Operation::CheckSurface),"reverting updates and CHKDSK count as writes and get the repair confirmation");
 check(c.Line().find(L"cmd.exe")==std::wstring::npos&&c.Line().find(L"powershell")==std::wstring::npos,"native tool command has no shell interpreter");


 fs.directories.insert(LR"(s:\)");
 check(!BuildBoot(fs,LR"(D:\Windows)",LR"(S:\)",true,LR"(C:\Windows\System32)",c,err),"boot repair blocked outside WinPE");
 fs.pe=true;
 check(BuildBoot(fs,LR"(D:\Windows)",LR"(S:\)",true,LR"(C:\Windows\System32)",c,err)&&c.arguments==std::vector<std::wstring>({LR"(D:\Windows)",L"/s",L"S:",L"/f",L"UEFI",L"/d",L"/v"}),"UEFI explicit system partition and preserved boot order");
 check(BuildBoot(fs,LR"(D:\Windows)",LR"(S:\)",false,LR"(C:\Windows\System32)",c,err)&&c.arguments[4]==L"BIOS","BIOS explicit separate boot mode");
 check(!BuildBoot(fs,LR"(C:\Windows)",LR"(S:\)",true,LR"(C:\Windows\System32)",c,err),"running Windows boot target rejected");
 for(auto root:{L"S:",LR"(S:\Boot)",LR"(\\server\share)",LR"(S:\..\)",LR"(X:\)"})check(!BuildBoot(fs,LR"(D:\Windows)",root,true,LR"(C:\Windows\System32)",c,err),"boot target must be explicit local root");
 fs.partitionOK=false;check(!BuildBoot(fs,LR"(D:\Windows)",LR"(S:\)",true,LR"(C:\Windows\System32)",c,err),"partition or disk mismatch blocks repair");fs.partitionOK=true;
 fs.missing.insert(LR"(d:\windows\system32\config\bcd-template)");check(!BuildBoot(fs,LR"(D:\Windows)",LR"(S:\)",true,LR"(C:\Windows\System32)",c,err),"boot template required");fs.missing.clear();
 fs.missing.insert(LR"(c:\windows\system32\bcdboot.exe)");check(!BuildBoot(fs,LR"(D:\Windows)",LR"(S:\)",true,LR"(C:\Windows\System32)",c,err),"BCDBoot must exist");fs.missing.clear();
 {fs.pe=false;check(!BuildMbr2Gpt(fs,LR"(D:\Windows)",LR"(C:\Windows\System32)",true,c,err),"MBR to GPT blocked outside WinPE");fs.pe=true;
  check(BuildMbr2Gpt(fs,LR"(D:\Windows)",LR"(C:\Windows\System32)",false,c,err)&&c.tool==LR"(C:\Windows\System32\mbr2gpt.exe)"&&c.arguments==std::vector<std::wstring>({L"/validate",L"/disk:2"}),"MBR2GPT check targets the disk of this Windows");
  check(BuildMbr2Gpt(fs,LR"(D:\Windows)",LR"(C:\Windows\System32)",true,c,err)&&c.arguments[0]==L"/convert","MBR2GPT convert");
  check(RecheckMbr2Gpt(fs,LR"(D:\Windows)",c,err),"matching disk identity passes the prelaunch check");
  fs.diskSerial="replacement";
  check(!RecheckMbr2Gpt(fs,LR"(D:\Windows)",c,err),"a changed disk serial is refused immediately before launch");
  fs.diskSerial="fixture-serial";fs.diskBytes*=2;
  check(!RecheckMbr2Gpt(fs,LR"(D:\Windows)",c,err),"a changed byte length is refused");
  fs.diskBytes/=2;++fs.diskNumber;
  check(!RecheckMbr2Gpt(fs,LR"(D:\Windows)",c,err),"a changed disk number is refused");--fs.diskNumber;
  check(c.facts.find(L"no serial")==std::wstring::npos,"a disk with a serial gets no no-serial note");
  fs.diskSerial.clear();fs.diskSignature=0x1234abcd;
  check(BuildMbr2Gpt(fs,LR"(D:\Windows)",LR"(C:\Windows\System32)",true,c,err)&&c.facts.find(L"no serial number")!=std::wstring::npos,"a disk with no serial is accepted by its MBR signature and the review says so");
  check(RecheckMbr2Gpt(fs,LR"(D:\Windows)",c,err),"the same signature passes the prelaunch check");
  fs.diskSignature=0x1234abce;check(!RecheckMbr2Gpt(fs,LR"(D:\Windows)",c,err),"a changed MBR signature is refused when there is no serial");
  fs.diskSignature=0x1234abcd;fs.diskBytes*=2;check(!RecheckMbr2Gpt(fs,LR"(D:\Windows)",c,err),"a changed size is refused when there is no serial");fs.diskBytes/=2;
  fs.diskSerial="appeared";check(!RecheckMbr2Gpt(fs,LR"(D:\Windows)",c,err),"a serial appearing after a no-serial review is refused");
  fs.diskSerial.clear();fs.diskSignature=0;check(!BuildMbr2Gpt(fs,LR"(D:\Windows)",LR"(C:\Windows\System32)",true,c,err),"no serial and no signature is still refused");
  fs.diskSerial="fixture-serial";
  fs.missing.insert(LR"(c:\windows\system32\mbr2gpt.exe)");
  check(!BuildMbr2Gpt(fs,LR"(D:\Windows)",LR"(C:\Windows\System32)",true,c,err),"missing PE MBR2GPT blocks conversion even when the offline copy exists");fs.missing.clear();
  fs.mbrDisk=false;check(!BuildMbr2Gpt(fs,LR"(D:\Windows)",LR"(C:\Windows\System32)",true,c,err),"a GPT disk is not converted");fs.mbrDisk=true;
  check(!BuildMbr2Gpt(fs,LR"(C:\Windows)",LR"(C:\Windows\System32)",true,c,err),"the running Windows is never converted");fs.pe=false;}
 {fs.pe=false;check(!BuildBootCode(fs,LR"(D:\Windows)",LR"(S:\)",LR"(C:\Windows\System32)",c,err),"boot code repair blocked outside WinPE");fs.pe=true;
  check(BuildBootCode(fs,LR"(D:\Windows)",LR"(S:\)",LR"(C:\Windows\System32)",c,err)&&c.tool==LR"(C:\Windows\System32\bootsect.exe)"&&c.arguments==std::vector<std::wstring>({L"/nt60",L"S:",L"/mbr"}),"MBR boot code is rewritten for the active partition only (bootsect /nt60 S: /mbr)");
  const auto saved=fs.bootCode;
  unsigned reads=0,starts=0;
  auto attempt=[&](const BootCodeIdentity& current){
   if(!RecheckBootCode(c.bootCode,[&](BootCodeIdentity& out){++reads;out=current;return true;},err))return;
   ++starts;
  };
  auto changed=saved;changed.volume=L"other-volume";attempt(changed);
  changed=saved;changed.disk.serial="reused number";attempt(changed);
  changed=saved;changed.offset+=512;attempt(changed);
  check(reads==3&&!starts&&err.find(L"was not started")!=err.npos,"changed mapping, physical disk, and extent block Bootsect");
  attempt(saved);check(starts==1,"reviewed Bootsect identity permits launch");
  {auto keep=fs.bootCode;fs.bootCode.disk.serial.clear();fs.bootCode.disk.signature=11;
   check(BuildBootCode(fs,LR"(D:\Windows)",LR"(S:\)",LR"(C:\Windows\System32)",c,err)&&c.facts.find(L"no serial number")!=std::wstring::npos,"Bootsect accepts a disk with no serial by its MBR signature and says so");
   auto other=fs.bootCode;other.disk.signature=12;starts=0;attempt(other);check(!starts,"a changed signature blocks Bootsect on a disk with no serial");
   attempt(fs.bootCode);check(starts==1,"the same no-serial disk permits Bootsect");
   fs.bootCode.disk.signature=0;check(!BuildBootCode(fs,LR"(D:\Windows)",LR"(S:\)",LR"(C:\Windows\System32)",c,err),"no serial and no signature still blocks Bootsect");
   fs.bootCode=keep;check(BuildBootCode(fs,LR"(D:\Windows)",LR"(S:\)",LR"(C:\Windows\System32)",c,err),"restored reviewed command");}
  fs.partitionOK=false;check(!BuildBootCode(fs,LR"(D:\Windows)",LR"(S:\)",LR"(C:\Windows\System32)",c,err),"boot code needs the active MBR partition of the same disk");fs.partitionOK=true;
  fs.missing.insert(LR"(c:\windows\system32\bootsect.exe)");check(!BuildBootCode(fs,LR"(D:\Windows)",LR"(S:\)",LR"(C:\Windows\System32)",c,err),"bootsect must exist");fs.missing.clear();
  const std::wstring store=L"Windows Boot Manager\r\n--------------------\r\nidentifier              {9dea862c-5cdd-4e70-acc1-f32b344d4795}\r\ndevice                  partition=S:\r\ndefault                 {aaaa}\r\n\r\n"
   L"Windows Boot Loader\r\n-------------------\r\nidentifier              {AAAA}\r\ndevice                  partition=D:\r\ndescription             Windows 11\r\nosdevice                partition=D:\r\nsystemroot              \\Windows\r\n\r\n"
   L"Windows Boot Loader\r\n-------------------\r\nidentifier              {bbbb}\r\ndescription             Old Windows\r\nosdevice                partition=Y:\r\nsystemroot              \\Windows\r\n\r\n"
   L"Windows Boot Loader\r\n-------------------\r\nidentifier              {cccc}\r\ndescription             Unlettered\r\nosdevice                partition=\\Device\\HarddiskVolume7\r\n";
  auto loaders=Loaders(store);check(loaders.size()==3&&loaders[0].id==L"{aaaa}"&&loaders[1].osdevice==L"partition=y:","boot entries are read from bcdedit /v output");
  std::vector<Command> edits;const std::wstring bcd=LR"(S:\EFI\Microsoft\Boot\BCD)";
  check(BuildBcdEdits(fs,BcdEdit::RemoveDead,LR"(D:\Windows)",LR"(S:\)",true,LR"(C:\Windows\System32)",store,edits,err)&&edits.size()==1&&edits[0].arguments==std::vector<std::wstring>({L"/store",bcd,L"/delete",L"{bbbb}"}),"only the entry for a lettered drive without Windows is removed; this Windows and unlettered entries stay");
  for(bool uefi:{false,true}){
   const auto pinned=StorePath(LR"(\\?\Volume{12345678-1234-1234-1234-123456789012}\)",uefi);
   check(BuildBcdEdits(fs,BcdEdit::RemoveDead,LR"(D:\Windows)",LR"(S:\)",uefi,LR"(C:\Windows\System32)",store,edits,err,pinned)&&
    edits.size()==1&&edits[0].arguments==std::vector<std::wstring>({L"/store",pinned,L"/delete",L"{bbbb}"}),
    uefi?"UEFI BCD edits use the reviewed volume path":"BIOS BCD edits use the reviewed volume path");
  }
  check(BuildBcdEdits(fs,BcdEdit::SafeModeOn,LR"(D:\Windows)",LR"(S:\)",true,LR"(C:\Windows\System32)",store,edits,err)&&edits[0].arguments==std::vector<std::wstring>({L"/store",bcd,L"/set",L"{aaaa}",L"safeboot",L"minimal"}),"Safe Mode is set on this Windows' own entry");
  check(BuildBcdEdits(fs,BcdEdit::SafeModeOff,LR"(D:\Windows)",LR"(S:\)",false,LR"(C:\Windows\System32)",store,edits,err)&&edits[0].arguments==std::vector<std::wstring>({L"/store",LR"(S:\Boot\BCD)",L"/deletevalue",L"{aaaa}",L"safeboot"}),"Safe Mode is removed again (BIOS store path)");
  fs.directories.insert(LR"(y:\windows)");check(!BuildBcdEdits(fs,BcdEdit::RemoveDead,LR"(D:\Windows)",LR"(S:\)",true,LR"(C:\Windows\System32)",store,edits,err),"nothing to remove when every lettered Windows exists");fs.directories.erase(LR"(y:\windows)");
  check(!BuildBcdEdits(fs,BcdEdit::SafeModeOn,LR"(D:\Windows)",LR"(S:\)",true,LR"(C:\Windows\System32)",L"garbage",edits,err),"Safe Mode needs an entry that starts this Windows");
  fs.pe=false;check(!BuildBcdEdits(fs,BcdEdit::SafeModeOn,LR"(D:\Windows)",LR"(S:\)",true,LR"(C:\Windows\System32)",store,edits,err),"boot configuration changes blocked outside WinPE");fs.pe=true;
  fs.missing.insert(Lower(bcd));check(!BuildBcdEdits(fs,BcdEdit::RemoveDead,LR"(D:\Windows)",LR"(S:\)",true,LR"(C:\Windows\System32)",store,edits,err),"a missing store is reported");fs.missing.clear();}
 // Undo puts a saved file back only on the volume it came from: a disk re-lettered since then is left alone.
 {wchar_t tmp[MAX_PATH]{};GetTempPathW(MAX_PATH,tmp);const std::wstring dir=std::wstring(tmp)+L"waymark-journal-test-"+std::to_wstring(GetCurrentProcessId());CreateDirectoryW(dir.c_str(),nullptr);
  const auto original=dir+L"\\BCD",saved=dir+L"\\BCD.saved";auto put=[](const std::wstring&p,const char*text){HANDLE h=CreateFileW(p.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,0,nullptr);DWORD n=0;WriteFile(h,text,DWORD(strlen(text)),&n,nullptr);CloseHandle(h);};
  auto read=[](const std::wstring&p){char b[16]{};HANDLE h=CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);DWORD n=0;ReadFile(h,b,15,&n,nullptr);CloseHandle(h);return std::string(b,n);};
  put(original,"changed");
  journal::Entry e;e.kind=journal::Files;
  check(journal::backupFile(original,saved,e),"boot backup records a hash before changes");
  put(original,"newer");journal::pin(e);
  check(e.volumes.size()==1&&!e.volumes[0].empty()&&journal::sameVolumes(e),"the volume of each changed file is recorded");
  journal::Entry moved=e;moved.volumes[0]=L"\\\\?\\Volume{00000000-0000-0000-0000-000000000000}\\";
  check(journal::undo(moved)>0&&!moved.undone&&read(original)=="newer","Undo refuses a file whose drive letter now belongs to another volume");
  put(saved,"tainted");
  check(journal::undo(e)>0&&!e.undone&&read(original)=="newer","Undo refuses a backup whose bytes changed");
  put(saved,"changed");
  check(journal::undo(e)==0&&e.undone&&read(original)=="changed","Undo restores the verified saved bytes");
  DeleteFileW(original.c_str());DeleteFileW(saved.c_str());RemoveDirectoryW(dir.c_str());}
 // Exercise same-volume publication and recovery using ordinary files in a disposable folder.
 {
  wchar_t temp[MAX_PATH]{},volumeRoot[MAX_PATH]{},volumeName[64]{};
  GetTempPathW(MAX_PATH,temp);
  const std::wstring folder=std::wstring(temp)+L"Waymark-Recovery-Marker-"+std::to_wstring(GetCurrentProcessId())+
   L"-"+std::to_wstring(GetTickCount64());
  if(CreateDirectoryW(folder.c_str(),nullptr)&&GetVolumePathNameW(folder.c_str(),volumeRoot,_countof(volumeRoot))&&
     GetVolumeNameForVolumeMountPointW(volumeRoot,volumeName,_countof(volumeName))){
   const auto pinned=std::wstring(volumeName)+folder.substr(wcslen(volumeRoot));
   const auto store=pinned+L"\\BCD",saved=store+L".waymark-old-7",marker=journal::bcdMarker(store);
   auto put=[](const std::wstring& path,const char* value){
    offline_windows::FileHandle file{CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
    DWORD bytes=0;
    return file.handle!=INVALID_HANDLE_VALUE&&WriteFile(file.handle,value,DWORD(strlen(value)),&bytes,nullptr)&&bytes==strlen(value);
   };
   auto get=[](const std::wstring& path){
    offline_windows::FileHandle file{CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr)};
    DWORD bytes=0;char value[32]{};
    return ReadFile(file.handle,value,sizeof(value),&bytes,nullptr)?std::string(value,bytes):std::string{};
   };
   journal::BcdRebuildFiles files;std::string output;
   const auto record=journal::bcdRecord(saved,store,"fixture-partition");
   check(files.create(marker,record)&&files.readRecord(output)&&output==record,
    "native journal publishes the entire flushed record through one locked file");
   check(put(store,"current")&&put(saved,"saved"),"write disposable BCD stand-ins");
   const bool restored=files.restore(saved,store,true);
   WIN32_FIND_DATAW data{};
   const auto find=FindFirstFileW((store+L".waymark-current-*").c_str(),&data);
   const bool retained=find!=INVALID_HANDLE_VALUE;
   const auto extra=retained?pinned+L"\\"+data.cFileName:std::wstring{};
   if(retained)FindClose(find);
   check(restored&&retained&&get(store)=="saved"&&get(extra)=="current","native restore retains the full current BCD under a unique sibling name");
   check(files.remove(marker),"native marker cleanup removes the published file");
   DeleteFileW(extra.c_str());DeleteFileW(store.c_str());DeleteFileW(saved.c_str());
  }else check(false,"could not create the disposable journal fixture");
  RemoveDirectoryW(folder.c_str());
 }
 printf("%u scenarios, %u failures. Mock filesystem only; no Windows tools launched.\n",count,failed);return failed?1:0;
}
