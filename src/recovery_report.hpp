#pragma once
// The session report: one text file per Windows Recovery session with the target, every check, every command with its
// exit code, the backups and what Undo all did. Rewritten after each step, so it is complete whenever the PC loses power.
#include "offline_windows.hpp"
#include "recovery_journal.hpp"
#include "bench_log.hpp"
#include "atomic_text_save.hpp"
#include "report_privacy.hpp"
namespace recovery_report {
// The three lines a customer reads: what was found, what was done, what to do next.
inline std::wstring summary(const std::vector<offline_windows::Check>&checks,const std::vector<journal::Entry>&session){int bad=0,warn=0;std::wstring names;for(auto&c:checks){if(c.level==offline_windows::Bad){++bad;names+=(names.empty()?L"":L", ")+c.name;}warn+=c.level==offline_windows::Warn;}
 size_t live=0,undone=0;for(auto&e:session)++(e.undone?undone:live);auto n=[](size_t v,const wchar_t*one,const wchar_t*many){return std::to_wstring(v)+L" "+(v==1?one:many);};
 std::wstring s;
 s+=L"Found: "+(checks.empty()?std::wstring(L"no checks run"):n(bad,L"problem",L"problems")+L", "+n(warn,L"warning",L"warnings")+(names.empty()?L"":L" ("+names+L")"))+L"\r\n";
 s+=L"Done: "+(session.empty()?std::wstring(L"nothing changed"):n(live,L"change",L"changes")+L", "+std::to_wstring(undone)+L" undone")+L"\r\n";
 return s+(live?L"Next: start this Windows normally and confirm it boots\r\n":L"Next: no repair was made\r\n");}
inline bool save(const std::wstring& path,const std::wstring& value) {
 const auto text=report_privacy::forDestination(path,value);
 // The atomic writer appends a sibling name, which can take a valid path over MAX_PATH.
 if(path.size()<MAX_PATH-80||path.compare(0,4,L"\\\\?\\")==0)return atomic_text_save::save(path,text);
 std::wstring full(32768,L'\0');
 const DWORD length=GetFullPathNameW(path.c_str(),DWORD(full.size()),full.data(),nullptr);
 if(!length||length>=full.size())return false;
 full.resize(length);
 if(full.compare(0,2,L"\\\\")==0)return atomic_text_save::save(L"\\\\?\\UNC\\"+full.substr(2),text);
 return atomic_text_save::save(L"\\\\?\\"+full,text);
}

inline std::wstring detailPrefix(const std::wstring& reportPrefix,const std::wstring& root=report_privacy::localRoot()){
 if(root.empty())return {};
 if(report_privacy::isLocal(reportPrefix+L".tool-output.txt",root))return reportPrefix;
 const auto leaf=reportPrefix.find_last_of(L"\\/");
 return root+L"\\Logs\\Recovery\\"+reportPrefix.substr(leaf==std::wstring::npos?0:leaf+1);
}

inline bool prepareDetails(const std::wstring& prefix,const std::wstring& root=report_privacy::localRoot()){
 if(root.empty())return false;
 if(report_privacy::isLocal(prefix+L".tool-output.txt",root))return true;
 for(const auto& folder:{root,root+L"\\Logs",root+L"\\Logs\\Recovery"}){
  if(!CreateDirectoryW(folder.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
  if(!bench_log::plainFolder(folder))return false;
 }
 return report_privacy::isLocal(prefix+L".tool-output.txt",root);
}

struct SessionSave {
 std::wstring latest,savedPath;
 bool pending=false;

 void update(const std::wstring& path,std::wstring text) {
  latest=std::move(text);
  pending=path.empty()||!save(path,latest);
  if(!pending)savedPath=path;
 }

 std::wstring openPath(const std::wstring& commandReport) const {
  if(!savedPath.empty()){
   if(!pending||commandReport.empty())return savedPath;
   const DWORD attributes=GetFileAttributesW(commandReport.c_str());
   if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_DIRECTORY))return savedPath;
  }
  return commandReport;
 }
};

inline std::wstring text(const std::wstring&windows,const offline_windows::Facts&facts,const std::vector<offline_windows::Check>&checks,const std::vector<std::wstring>&runs,const std::vector<journal::Entry>&session){
 static const wchar_t*levels[]={L"OK     ",L"note   ",L"WARN   ",L"PROBLEM"};
 std::wstring r=L"Waymark Windows Recovery session report\r\n\r\n"+summary(checks,session)+L"\r\nWindows: "+windows+L"\r\nProduct: "+facts.product+(facts.version.empty()?L"":L" "+facts.version)+(facts.build.empty()?L"":L", build "+facts.build)+L"\r\n";
 if(!facts.shutdown.empty())r+=L"Last shut down: "+facts.shutdown+L"\r\n";
 r+=L"\r\nChecks (read-only):\r\n";if(checks.empty())r+=L"   none run\r\n";for(auto&c:checks)r+=std::wstring(L"   ")+levels[c.level&3]+L"  "+c.name+L": "+c.detail+L"\r\n";
 r+=L"\r\nCommands:\r\n";if(runs.empty())r+=L"   none run\r\n";for(auto&line:runs)r+=L"   "+line+L"\r\n";
 r+=L"\r\nChanges:\r\n";if(session.empty())r+=L"   none\r\n";
 for(auto&e:session){r+=std::wstring(L"   ")+(e.undone?L"[undone] ":e.kind==journal::Permanent?L"[cannot be undone] ":L"[can be undone] ")+e.what+L"\r\n";if(!e.note.empty())r+=L"      "+e.note+L"\r\n";
  for(auto&p:e.files)r+=L"      backup: "+p.first+L"  (of "+p.second+L")\r\n";for(auto&file:e.created)r+=L"      created: "+file.path+L"\r\n";for(auto&s:e.registry.steps)r+=L"      registry: "+s.name+L" from "+s.from+L"\r\n";}
 return r;}
// WayBSOD opens that Windows' crash dumps and System event log.
inline std::wstring wayBsod(const std::wstring&windows){return L"--windows \""+windows+L"\"";}
}
