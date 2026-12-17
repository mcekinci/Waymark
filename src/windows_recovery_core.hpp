#pragma once
#include <string>
#include <vector>
#include <cwctype>
namespace Recovery {
enum class Operation { VerifyFiles, CheckStore, ScanStore, RepairFiles, RepairStore, RevertPending, CheckDisk, CheckSurface };
inline bool IsRepair(Operation o){return o==Operation::RepairFiles||o==Operation::RepairStore||o==Operation::RevertPending||o==Operation::CheckDisk||o==Operation::CheckSurface;}
inline std::wstring Lower(std::wstring s){for(auto& c:s)c=(wchar_t)towlower(c);return s;}
inline std::wstring Upper(std::wstring s){for(auto& c:s)c=(wchar_t)towupper(c);return s;}
inline bool SafeLocal(const std::wstring& p){
 if(p.size()<3||!iswalpha(p[0])||p[1]!=L':'||(p[2]!=L'\\'&&p[2]!=L'/'))return false;
 for(size_t i=0;i<p.size();++i)if(p[i]<32||p[i]==L'"'||p[i]==L'*'||p[i]==L'?'||p[i]==L'|'||p[i]==L'<'||p[i]==L'>'||p[i]==L'&'||p[i]==L'^'||p[i]==L'%'||p[i]==L'!'||(p[i]==L':'&&i!=1))return false;
 return true;
}
struct DiskIdentity {
 unsigned long number=0;
 unsigned long long bytes=0;
 std::string serial;
 unsigned long signature=0; // MBR disk signature, read only when the disk reports no serial number
 // A disk with no serial (Hyper-V, many USB and SD adapters) is pinned by its MBR signature instead; both reads must agree.
 bool matches(const DiskIdentity& other)const{
  return bytes&&other.bytes==bytes&&other.number==number&&
   (serial.empty()?other.serial.empty()&&signature&&other.signature==signature:other.serial==serial);
 }
 std::wstring note()const{return serial.empty()?L"\r\nThis disk reports no serial number, so it is matched by its disk number, size and MBR signature ("+std::to_wstring(signature)+L").":L"";}
};
struct BootCodeIdentity {
 std::wstring volume;
 DiskIdentity disk;
 unsigned long signature=0,partition=0;
 unsigned long long offset=0,length=0;
 unsigned type=0,volumeSerial=0;
 bool matches(const BootCodeIdentity& other)const{
  return !volume.empty()&&volume==other.volume&&disk.matches(other.disk)&&signature==other.signature&&
   partition==other.partition&&offset==other.offset&&length==other.length&&type==other.type&&volumeSerial==other.volumeSerial;
 }
};
struct FileSystem {
 virtual ~FileSystem()=default;
 virtual bool Canonical(const std::wstring&,std::wstring&)=0;
 virtual bool Directory(const std::wstring&)=0;
 virtual bool MissingDirectory(const std::wstring&){return false;}
 virtual bool File(const std::wstring&)=0;
 virtual bool Local(const std::wstring&)=0;
 virtual bool NoReparse(const std::wstring&)=0;
 virtual bool RunningWindows(const std::wstring&)=0;
 virtual bool Identity(const std::wstring&,std::wstring&){return false;}
 virtual bool Compatible(const std::wstring&,const std::wstring&,const std::wstring&,std::wstring&,std::wstring& error){error=L"Servicing compatibility is unknown.";return false;}
 virtual bool WinPE(){return false;}
 virtual bool BootPartition(const std::wstring&,const std::wstring&,bool,std::wstring& error){error=L"Boot partition inspection is unavailable.";return false;}
 virtual bool ReadBootCodeIdentity(const std::wstring&,BootCodeIdentity&){return false;}
 virtual bool DiskOf(const std::wstring&,unsigned long&,bool&,std::wstring& error){error=L"Disk inspection is unavailable.";return false;} // disk number and whether it is MBR
 virtual bool ReadDiskIdentity(const std::wstring&,DiskIdentity&,std::wstring& error){error=L"Physical disk identity is unavailable.";return false;}
};
struct Target { std::wstring windows,root,identity; };
inline bool ValidateWindows(FileSystem& fs,const std::wstring& raw,Target& t,std::wstring& error,bool source=false){
 if(!SafeLocal(raw)){error=L"Use an absolute local drive path without device prefixes, wildcards or command characters.";return false;}
 std::wstring p;if(!fs.Canonical(raw,p)||!SafeLocal(p)){error=L"The folder path cannot be resolved.";return false;}
 while(p.size()>3&&p.back()==L'\\')p.pop_back();
 auto at=p.find_last_of(L"\\");
 if(at==p.npos||Lower(p.substr(at+1))!=L"windows"){error=L"Select the Windows folder itself, for example D:\\Windows.";return false;}
 if(!fs.Local(p)||!fs.NoReparse(p)||!fs.Directory(p)){error=L"The Windows folder must be an existing local folder without junctions or symbolic links.";return false;}
 for(auto suffix:{L"\\System32\\config\\SYSTEM",L"\\System32\\ntoskrnl.exe"}){
  auto f=p+suffix;if(!fs.File(f)||!fs.NoReparse(f)){error=L"This folder is not a usable Windows: its registry or Windows kernel is missing or unreadable, or it is a link.";return false;}
 }
 if(!source&&fs.RunningWindows(p)){error=L"This is the currently running Windows installation. Offline Recovery requires another offline installation or WinPE.";return false;}
 std::wstring identity;if(!fs.Identity(p,identity)||identity.empty()){error=L"The selected Windows folder identity is unavailable.";return false;}
 t={p,p.substr(0,at+1),identity};return true;
}
inline std::wstring Quote(const std::wstring& value){
 std::wstring r=L"\"";size_t back=0;
 for(auto c:value){if(c==L'\\'){++back;continue;}if(c==L'"'){r.append(back*2+1,L'\\');r+=c;}else{r.append(back,L'\\');r+=c;}back=0;}
 r.append(back*2,L'\\');r+=L'"';return r;
}
struct Command { std::wstring tool;std::vector<std::wstring> arguments;std::wstring facts,targetIdentity,sourceIdentity;DiskIdentity disk;BootCodeIdentity bootCode;std::wstring Line()const{std::wstring s=Quote(tool);for(auto& a:arguments)s+=L" "+Quote(a);return s;} };
inline bool Build(FileSystem& fs,Operation op,const std::wstring& rawTarget,const std::wstring& rawSource,const std::wstring& system32,const std::wstring& operationLog,Command& out,std::wstring& error){
 if(op!=Operation::VerifyFiles&&op!=Operation::CheckStore&&op!=Operation::ScanStore&&op!=Operation::RepairFiles&&op!=Operation::RepairStore&&op!=Operation::RevertPending&&op!=Operation::CheckDisk&&op!=Operation::CheckSurface){error=L"Unknown operation.";return false;}
 Target t;if(!ValidateWindows(fs,rawTarget,t,error))return false;
 out.targetIdentity=t.identity;out.sourceIdentity.clear();
 std::wstring sys;if(!SafeLocal(system32)||!fs.Canonical(system32,sys)||!fs.Local(sys)||!fs.NoReparse(sys)){error=L"A trusted native Windows system directory is unavailable.";return false;}
 if(op==Operation::CheckDisk||op==Operation::CheckSurface){
  // CHKDSK /F needs the whole volume to itself: only a Windows at a drive root, and the report must be written elsewhere.
  if(t.root.size()!=3){error=L"CHKDSK checks a whole drive, and this Windows is inside a folder on "+t.root.substr(0,2)+L". Choose a Windows at the root of its drive.";return false;}
  if(!SafeLocal(operationLog)||towlower(operationLog[0])==towlower(t.root[0])){error=L"Choose a report folder on another drive: CHKDSK needs drive "+t.root.substr(0,2)+L" to itself.";return false;}
  out.tool=sys+(sys.back()==L'\\'?L"":L"\\")+L"chkdsk.exe";if(!fs.File(out.tool)||!fs.NoReparse(out.tool)){error=L"CHKDSK is unavailable in this environment.";return false;}
  out.arguments={t.root.substr(0,2),op==Operation::CheckSurface?L"/R":L"/F"};out.facts=L"CHKDSK repairs the file system on "+t.root.substr(0,2)+(op==Operation::CheckSurface?L" and reads every sector to find bad ones (this can take hours)":L"")+L". Close every program and window that uses that drive first.";return true;}
 bool sfc=op==Operation::VerifyFiles||op==Operation::RepairFiles;
 out.tool=sys+(sys.back()==L'\\'?L"":L"\\")+(sfc?L"sfc.exe":L"dism.exe");
 if(!fs.File(out.tool)||!fs.NoReparse(out.tool)){error=L"The required native Windows tool is unavailable in this environment.";return false;}
 out.arguments.clear();
 if(sfc){
  if(!SafeLocal(operationLog)){error=L"The SFC log path is invalid.";return false;}
  // SFC's documented parameter separator is '='. DISM below uses ':'.
  out.arguments={op==Operation::VerifyFiles?L"/verifyonly":L"/scannow",L"/offbootdir="+t.root,L"/offwindir="+t.windows,L"/offlogfile="+operationLog};
 }else{
  out.arguments={L"/Image:"+t.root,L"/Cleanup-Image",op==Operation::CheckStore?L"/CheckHealth":op==Operation::ScanStore?L"/ScanHealth":op==Operation::RevertPending?L"/RevertPendingActions":L"/RestoreHealth"};
  if(op==Operation::RepairStore){
   if(rawSource.empty()){error=L"Select a compatible repair-source Windows folder for component-store repair.";return false;}
   Target source;if(!ValidateWindows(fs,rawSource,source,error,true))return false;
   if(Lower(source.identity)==Lower(t.identity)){error=L"The repair source resolves to the damaged target. Choose a different installation.";return false;}
   out.sourceIdentity=source.identity;
   out.arguments.push_back(L"/Source:"+source.windows);out.arguments.push_back(L"/LimitAccess");
  }
  if(!SafeLocal(operationLog)){error=L"The DISM log path is invalid.";return false;}
  out.arguments.push_back(L"/NoRestart");out.arguments.push_back(L"/LogPath:"+operationLog);
 }
 return fs.Compatible(t.windows,op==Operation::RepairStore?rawSource:L"",out.tool,out.facts,error);
}
// The explicitly chosen system partition: a lettered local drive root without reparse points.
inline bool ValidBootRoot(FileSystem& fs,const std::wstring& bootRoot,std::wstring& identity,std::wstring& error){
 if(bootRoot.size()!=3||!SafeLocal(bootRoot)||bootRoot[2]!=L'\\'){error=L"Select the mounted system partition root, for example S:\\. No partition letters are assigned automatically.";return false;}
 if(!fs.Local(bootRoot)||!fs.Directory(bootRoot)||!fs.NoReparse(bootRoot)){error=L"The system partition must be an existing local drive root without reparse points.";return false;}
 if(!fs.Identity(bootRoot,identity)||identity.empty()){error=L"The system-partition directory identity is unavailable.";return false;}return true;}
inline bool NativeTool(FileSystem& fs,const std::wstring& system32,const wchar_t* name,std::wstring& tool,std::wstring& error){std::wstring native;if(!SafeLocal(system32)||!fs.Canonical(system32,native)||!fs.Local(native)||!fs.NoReparse(native)){error=L"A trusted native system directory is required.";return false;}
 tool=native+(native.back()==L'\\'?L"":L"\\")+name;if(!fs.File(tool)||!fs.NoReparse(tool)){error=std::wstring(name)+L" is unavailable in this WinPE image.";return false;}return true;}
inline std::wstring StorePath(const std::wstring& bootRoot,bool uefi){return bootRoot+(uefi?L"EFI\\Microsoft\\Boot\\BCD":L"Boot\\BCD");}
inline bool BuildBoot(FileSystem& fs,const std::wstring& rawTarget,const std::wstring& bootRoot,bool uefi,const std::wstring& system32,Command& out,std::wstring& error){
 if(!fs.WinPE()){error=L"Boot repair is available only in WinPE. No live Windows boot configuration will be changed.";return false;}
 Target t;if(!ValidateWindows(fs,rawTarget,t,error))return false;
 out.targetIdentity=t.identity;out.sourceIdentity.clear();
 if(!ValidBootRoot(fs,bootRoot,out.sourceIdentity,error)||!fs.BootPartition(bootRoot,t.windows,uefi,error))return false;
 if(!fs.File(t.windows+L"\\System32\\Config\\BCD-Template")||!fs.NoReparse(t.windows+L"\\System32\\Config\\BCD-Template")){error=L"The selected Windows installation has no accessible BCD template.";return false;}
 if(!NativeTool(fs,system32,L"bcdboot.exe",out.tool,error))return false;
 // Explicit /s confines file writes and avoids creating UEFI NVRAM entries.
 // /d preserves the existing boot-menu order; no format, bootsect or diskpart.
 out.arguments={t.windows,L"/s",bootRoot.substr(0,2),L"/f",uefi?L"UEFI":L"BIOS",L"/d",L"/v"};return fs.Compatible(t.windows,L"",out.tool,out.facts,error);
}
// MBR boot code for a BIOS disk: bootsect /nt60 rewrites the MBR code of the disk holding the active partition and that
// partition's boot sector (callers back up both sectors first). The disk layout and partitions are not changed.
inline bool BuildBootCode(FileSystem& fs,const std::wstring& rawTarget,const std::wstring& bootRoot,const std::wstring& system32,Command& out,std::wstring& error){
 if(!fs.WinPE()){error=L"Boot code repair is available only in WinPE. The running Windows disk is never changed.";return false;}
 Target t;if(!ValidateWindows(fs,rawTarget,t,error))return false;out.targetIdentity=t.identity;
 if(!ValidBootRoot(fs,bootRoot,out.sourceIdentity,error)||!fs.BootPartition(bootRoot,t.windows,false,error)||!NativeTool(fs,system32,L"bootsect.exe",out.tool,error))return false;
 if(!fs.ReadBootCodeIdentity(bootRoot,out.bootCode)||!out.bootCode.matches(out.bootCode)){
  error=L"The system volume and physical disk could not be identified. Bootsect was not started.";return false;
 }
 out.arguments={L"/nt60",bootRoot.substr(0,2),L"/mbr"};out.facts=L"Boot code: the MBR code of the disk holding "+bootRoot.substr(0,2)+L" and that partition's boot sector are rewritten for the Windows boot manager. Partitions are not changed.";
 out.facts+=L"\r\nReviewed volume: "+out.bootCode.volume+L", disk "+std::to_wstring(out.bootCode.disk.number)+
  L", MBR signature "+std::to_wstring(out.bootCode.signature)+L", partition "+std::to_wstring(out.bootCode.partition)+
  L", offset "+std::to_wstring(out.bootCode.offset)+L", length "+std::to_wstring(out.bootCode.length)+L"."+out.bootCode.disk.note();
 return true;}
template<class Read> inline bool RecheckBootCode(const BootCodeIdentity& reviewed,Read read,std::wstring& error){
 BootCodeIdentity observed;
 if(read(observed)&&reviewed.matches(observed))return true;
 error=L"The reviewed system volume or physical disk changed. Bootsect was not started. Review the partition again.";
 return false;
}
// MBR to GPT: Microsoft's MBR2GPT on the disk that holds this Windows, from WinPE. /validate only checks; /convert
// changes the partition table in place (data stays) after its own validation. The PC must then start in UEFI mode.
inline bool BuildMbr2Gpt(FileSystem& fs,const std::wstring& rawTarget,const std::wstring& system32,bool convert,Command& out,std::wstring& error){
 if(!fs.WinPE()){error=L"MBR to GPT runs only in WinPE. The running Windows disk is never changed.";return false;}
 Target t;if(!ValidateWindows(fs,rawTarget,t,error))return false;out.targetIdentity=t.identity;out.sourceIdentity.clear();
 unsigned long disk=0;bool mbr=false;if(!fs.DiskOf(t.windows,disk,mbr,error))return false;
 if(!mbr){error=L"The disk holding this Windows is already GPT. Nothing to convert.";return false;}
 if(!NativeTool(fs,system32,L"mbr2gpt.exe",out.tool,error))return false;
 if(!fs.ReadDiskIdentity(t.windows,out.disk,error))return false;
 if(out.disk.number!=disk||!out.disk.matches(out.disk)){error=L"The physical disk identity could not be verified.";return false;}
 out.arguments={convert?L"/convert":L"/validate",L"/disk:"+std::to_wstring(disk)};
 out.facts=convert?L"MBR to GPT: disk "+std::to_wstring(disk)+L" is checked by MBR2GPT, then its partition table is converted in place and an EFI System Partition is made. Files are not touched. Afterwards switch the PC's firmware to UEFI, or this Windows will not start.":L"MBR to GPT check: MBR2GPT only checks whether disk "+std::to_wstring(disk)+L" can be converted. Nothing is changed.";
 out.facts+=out.disk.note();
 return true;}
inline bool RecheckMbr2Gpt(FileSystem& fs,const std::wstring& windows,const Command& reviewed,std::wstring& error){
 DiskIdentity current;
 if(fs.ReadDiskIdentity(windows,current,error)&&reviewed.disk.matches(current))return true;
 error=L"The reviewed physical disk changed or could not be identified. MBR2GPT was not started.";
 return false;
}
// Boot entries from `bcdedit /enum all /v`: identifier and osdevice of every entry that starts an operating system.
struct Loader {std::wstring id,osdevice,description,systemroot;};
inline std::vector<Loader> Loaders(const std::wstring& output){std::vector<Loader> list;Loader current;auto flush=[&]{if(!current.id.empty()&&!current.osdevice.empty())list.push_back(current);current={};};
 for(size_t at=0;at<=output.size();){auto end=output.find(L'\n',at);if(end==std::wstring::npos)end=output.size();auto line=output.substr(at,end-at);at=end+1;if(!line.empty()&&line.back()==L'\r')line.pop_back();
  if(line.rfind(L"---",0)==0){flush();continue;}auto space=line.find(L' ');if(line.empty()||iswspace(line[0])||space==std::wstring::npos)continue;auto key=Lower(line.substr(0,space));auto value=line.substr(line.find_first_not_of(L' ',space));
  if(key==L"identifier")current.id=Lower(value);else if(key==L"osdevice")current.osdevice=Lower(value);else if(key==L"description")current.description=value;else if(key==L"systemroot")current.systemroot=Lower(value);}
 flush();return list;}
inline std::wstring LoaderWindows(const Loader&l){if(l.osdevice.size()!=12||l.osdevice.rfind(L"partition=",0)!=0||!iswalpha(l.osdevice[10])||l.osdevice[11]!=L':'||l.systemroot.empty()||l.systemroot[0]!=L'\\')return L"";
 auto path=l.osdevice.substr(10)+l.systemroot;if(!SafeLocal(path)||path.find(L"..")!=path.npos||path.find(L"/")!=path.npos)return L"";return Lower(path);}
enum class BcdEdit { RemoveDead, SafeModeOn, SafeModeOff };
// bcdedit /store commands for one store. Only entries that start a Windows on a lettered drive are judged; the entry
// of the Windows being repaired is never deleted.
inline bool BuildBcdEdits(FileSystem& fs,BcdEdit edit,const std::wstring& rawTarget,const std::wstring& bootRoot,bool uefi,const std::wstring& system32,const std::wstring& enumOutput,std::vector<Command>& out,std::wstring& error,const std::wstring& pinnedStore={}){
 out.clear();if(!fs.WinPE()){error=L"Boot configuration changes are available only in WinPE. The running Windows is never changed.";return false;}
 Target t;if(!ValidateWindows(fs,rawTarget,t,error))return false;std::wstring identity,tool;if(!ValidBootRoot(fs,bootRoot,identity,error)||!NativeTool(fs,system32,L"bcdedit.exe",tool,error))return false;
 const auto store=StorePath(bootRoot,uefi);if(!fs.File(store)||!fs.NoReparse(store)){error=L"There is no boot configuration at "+store+L".";return false;}
 const auto mine=Lower(t.windows);const auto loaders=Loaders(enumOutput);
 auto command=[&](std::vector<std::wstring> args,const std::wstring& about){Command c;c.tool=tool;c.arguments={L"/store",pinnedStore.empty()?store:pinnedStore};for(auto&a:args)c.arguments.push_back(a);c.facts=about;c.targetIdentity=t.identity;c.sourceIdentity=identity;out.push_back(c);};
 if(edit==BcdEdit::RemoveDead){for(auto& l:loaders){const auto path=LoaderWindows(l);if(path.empty()||path==mine||!fs.Directory(path.substr(0,3))||!fs.MissingDirectory(path))continue;command({L"/delete",l.id},L"Removes \u201C"+l.description+L"\u201D, which points to missing Windows folder "+path+L".");}
  if(out.empty()){error=L"No supported boot entry points to a Windows folder confirmed missing on an accessible drive.";return false;}return true;}
 const Loader* entry=nullptr;for(auto& l:loaders)if(LoaderWindows(l)==mine){if(entry){error=L"More than one boot entry starts this Windows. Select the entry with BCDEdit manually.";return false;}entry=&l;}
 if(!entry){error=L"No boot entry starts the Windows on "+t.root.substr(0,2)+L". Repair the boot files first.";return false;}
 if(edit==BcdEdit::SafeModeOn)command({L"/set",entry->id,L"safeboot",L"minimal"},L"\u201C"+entry->description+L"\u201D starts in Safe Mode until this is undone.");
 else command({L"/deletevalue",entry->id,L"safeboot"},L"\u201C"+entry->description+L"\u201D starts normally again.");return true;}
} // namespace Recovery
