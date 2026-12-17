#pragma once
// WayLog "What to try": ordered steps chosen from the evidence a finding holds (event IDs, error codes, the drive and
// whether it was removed, counts and timing, related findings), each with the reason. No online service or model:
// the rules are plain data below. Grow them at build time (drafted from Microsoft documentation, reviewed, then tested
// in tests/windows_events_tests.cpp).
#include "windows_events.hpp"

namespace finding_steps {
using win_events::Event;
using win_events::Finding;

struct Step {const wchar_t* what;const wchar_t* why;};

struct Facts {
 bool writeLoss=false,removed=false,usb=false,badBlocks=false,resets=false,surprise=false,corruption=false;
 bool blue=false,shutdown=false,update=false,diskSpace=false,componentStore=false,program=false,systemModule=false,related=false;
};

inline Facts facts(const Finding& f,const std::vector<Event>& all){
 using win_events::has;using win_events::is;
 Facts x;
 x.removed=f.driveName.rfind(L"Probably ",0)==0||f.driveDetail.find(L"Disconnected ")!=std::wstring::npos;
 x.usb=f.driveDetail.find(L", USB,")!=std::wstring::npos||f.driveDetail.find(L", SD,")!=std::wstring::npos;
 x.blue=f.label.find(L"blue-screen")!=std::wstring::npos;
 x.shutdown=f.label.find(L"unexpected-shutdown")!=std::wstring::npos;
 x.related=!f.related.empty();
 for(auto m:f.members){
  if(m>=all.size())continue;
  const auto& e=all[m];
  const bool disk=is(e.provider,L"disk")||has(e.provider,L"stornvme")||has(e.provider,L"storahci")||has(e.provider,L"storport");
  if(win_events::delayedWrite(e)||win_events::flushFailed(e))x.writeLoss=true;
  if(disk&&(e.id==7||e.id==51))x.badBlocks=true;
  if(disk&&(e.id==11||e.id==129||e.id==153))x.resets=true;
  if(disk&&e.id==157)x.surprise=true;
  if(has(e.provider,L"Ntfs")&&(e.id==55||e.id==98))x.corruption=true;
  if(win_events::failedUpdate(e)){
   x.update=true;
   const auto code=win_events::lower(e.updateCode.empty()?win_events::updateFailure(e.message).code:e.updateCode);
   if(code.find(L"80070070")!=std::wstring::npos)x.diskSpace=true;
   if(code.find(L"80073712")!=std::wstring::npos||code.find(L"800f081f")!=std::wstring::npos)x.componentStore=true;
  }
  if(is(e.provider,L"Application Error")&&e.id==1000){
   x.program=true;
   if(has(e.message,L"ntdll.dll")||has(e.message,L"kernelbase.dll")||has(e.message,L"ucrtbase.dll"))x.systemModule=true;
  }
 }
 return x;
}

inline std::vector<Step> steps(const Facts& x){
 std::vector<Step> s;
 if(x.writeLoss&&x.removed){
  s.push_back({L"Copy again any files that were being saved to this drive at that time; they may be incomplete.",
               L"Windows lost data it had not yet written when the drive went away."});
  s.push_back({L"Use Safely Remove Hardware before unplugging this drive.",
               L"Windows keeps writing in the background after a copy looks finished."});
  s.push_back({L"If it disconnected by itself, try another USB port and cable, then open Drive Health for this drive.",
               L"A loose connector or a weak port drops drives under load."});
  return s;
 }
 if(x.writeLoss){
  s.push_back({L"Back up the files on this drive now.",L"Repeated write failures can mean the drive or its connection is failing."});
  s.push_back({L"Open Drive Health and check this drive's wear, spare and media errors.",L"It shows whether the drive itself reports damage."});
  s.push_back(x.usb?Step{L"Try another USB port and cable, preferably one on the PC itself rather than a hub.",L"USB drives often fail to write when the port or cable is weak."}:
                    Step{L"Reseat the drive's cable or slot, then update its firmware and the storage driver.",L"Write failures on an internal drive often come from the connection or old firmware."});
  return s;
 }
 if(x.badBlocks){
  s.push_back({L"Back up now, copying the most important files first.",L"Bad blocks mean parts of the disk can no longer be read reliably."});
  s.push_back({L"Open Drive Health and check reallocated and pending sectors or media errors.",L"Growing counts mean the drive is wearing out."});
  s.push_back({L"Replace the drive if those counts are not zero or keep rising.",L"A drive with growing bad blocks rarely recovers."});
  return s;
 }
 if(x.resets){
  s.push_back({L"Check the drive's cable or slot and its power, and reseat it.",L"Resets and retries (disk events 11, 129, 153) often come from the connection, not the drive's media."});
  s.push_back({L"Update the storage controller driver and the drive's firmware.",L"Old controller drivers and firmware are a common cause of resets."});
  s.push_back({L"Open Drive Health for this drive.",L"It shows whether the drive also reports errors itself."});
  return s;
 }
 if(x.surprise){
  s.push_back({L"Check whether the drive was unplugged; if not, try another port or cable.",L"Disk event 157 means the drive disappeared without being stopped first."});
  s.push_back({L"Open Drive Health for this drive.",L"A drive that drops out by itself may be failing."});
  return s;
 }
 if(x.corruption){
  s.push_back({L"Back up readable files from this volume.",L"A repair can move damaged files to a recovery folder."});
  s.push_back({L"Run a disk check on this volume from Windows Recovery (chkdsk /f).",L"NTFS found damaged file-system records that it repairs offline."});
  s.push_back({L"If it comes back, check Drive Health.",L"Repeated corruption points to the drive or its connection."});
  return s;
 }
 if(x.blue){
  s.push_back({L"Open WayBSOD to see the stop code and the likely driver.",L"The dump names what was running when Windows stopped."});
  if(x.related)s.push_back({L"Look at the related findings first.",L"A failing drive or driver recorded around the same time often causes the crash."});
  s.push_back({L"Update the driver it names, or roll it back if the crashes started after an update.",L"Most blue screens come from drivers."});
  return s;
 }
 if(x.shutdown){
  s.push_back({L"Check the power: battery health, charger or power supply, and that the PC is not overheating.",L"Windows stopped without writing a crash report, which points to power or a hard hang."});
  s.push_back({L"Turn on small crash dumps with \"Crash Dump Setup\" in WayFix.",L"The next crash then leaves a report WayBSOD can read."});
  return s;
 }
 if(x.update){
  if(x.diskSpace)s.push_back({L"Free at least 20 GB on the system drive, then retry the update.",L"Error 0x80070070 means there was not enough free space."});
  if(x.componentStore)s.push_back({L"Run \"System File Repair\" in WayFix (DISM, then SFC), then retry.",L"Errors 0x80073712 and 0x800F081F mean Windows component files are missing or damaged."});
  s.push_back({L"Restart, then retry the update from Windows Update.",L"Many update failures clear after a restart finishes pending work."});
  s.push_back({L"If it fails again with the same code, run \"Windows Update Fix\" in WayFix.",L"It resets the update cache and services."});
  return s;
 }
 if(x.program){
  s.push_back({L"Update or reinstall the program.",L"It crashed more than once, so a fixed version or a clean install is the quickest test."});
  if(x.systemModule)s.push_back({L"If other programs crash too, run \"System File Repair\" in WayFix.",L"The crash was inside a Windows system file."});
  return s;
 }
 return s;
}

// The text for "What to try", or empty to keep the knowledge base's advice.
inline std::wstring advice(const Finding& f,const std::vector<Event>& all){
 const auto list=steps(facts(f,all));
 std::wstring out;int n=0;
 for(const auto& step:list){
  if(!out.empty())out+=L"\r\n";
  out+=std::to_wstring(++n)+L". "+step.what+L"\r\n    Why: "+step.why;
 }
 return out;
}
}
