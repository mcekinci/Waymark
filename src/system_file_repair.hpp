#pragma once
// System File Repair (0.9.9, WayFix Phase B): DISM RestoreHealth, then SFC, read back as a plain summary. Only text
// work lives here: the commands, the progress in their output, matching a Windows media image, and CBS.log [SR] lines.
// WayFix runs the commands (windows_fixes_core.hpp).
#include <windows.h>
#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>

namespace sfr {
// The Windows to repair: the running one, or (in Waymark PE) an installed one, root "C:\" and windows "C:\Windows".
struct Target{bool offline=false;std::wstring root,windows;};

inline std::wstring quote(const std::wstring& s){return L"\""+s+L"\"";}
inline std::wstring image(const Target& t){return t.offline?L"/Image:"+t.root:std::wstring(L"/Online");}
// /English keeps DISM's labels the same whatever the Windows language, so they can be read back.
inline std::wstring dism(const std::wstring& system32){return quote(system32+L"\\Dism.exe")+L" /English ";}
inline std::wstring dismRepair(const std::wstring& system32,const Target& t,const std::wstring& source){
 return dism(system32)+image(t)+L" /Cleanup-Image /RestoreHealth"+(source.empty()?L"":L" /Source:"+source+L" /LimitAccess")+L" /NoRestart";}
inline std::wstring dismEdition(const std::wstring& system32,const Target& t){return dism(system32)+image(t)+L" /Get-CurrentEdition";}
inline std::wstring dismImage(const std::wstring& system32,const std::wstring& file,int index){return dism(system32)+L"/Get-WimInfo /WimFile:"+quote(file)+L" /Index:"+std::to_wstring(index);}
// SFC's documented separator is '='. Offline it writes its own log; online it writes CBS.log.
inline std::wstring sfcScan(const std::wstring& system32,const Target& t,const std::wstring& offlineLog){
 return quote(system32+L"\\sfc.exe")+L" /scannow"+(t.offline?L" /offbootdir="+t.root+L" /offwindir="+t.windows+L" /offlogfile="+offlineLog:L"");}
// DISM image source on Windows media: "WIM:D:\sources\install.wim:6" (or ESD:).
inline std::wstring sourceSpec(const std::wstring& file,int index){
 const bool esd=file.size()>4&&_wcsicmp(file.c_str()+file.size()-4,L".esd")==0;return (esd?L"ESD:":L"WIM:")+file+L":"+std::to_wstring(index);}

// DISM could not get repair files: from Windows Update (081F source not found, 0906 download failed), because policy
// blocks it (0907), or because WSUS has none (0954). Windows media of the same version is the way out.
inline bool needsMedia(DWORD code){return code==0x800F081F||code==0x800F0906||code==0x800F0907||code==0x800F0954;}

// SFC writes UTF-16 when its output goes to a pipe, DISM the console code page.
inline std::wstring decode(const std::string& bytes){
 size_t zeros=0;for(size_t i=1;i<bytes.size();i+=2)if(!bytes[i])++zeros;
 if(bytes.size()>=2&&zeros*4>=bytes.size()){std::wstring w(bytes.size()/2,L'\0');memcpy(w.data(),bytes.data(),w.size()*2);return w;}
 const int n=MultiByteToWideChar(CP_OEMCP,0,bytes.data(),int(bytes.size()),nullptr,0);std::wstring out(size_t(n>0?n:0),L'\0');
 if(n>0)MultiByteToWideChar(CP_OEMCP,0,bytes.data(),int(bytes.size()),out.data(),n);return out;}
// The last "18.4%", "45%" or "45 %" in a piece of output, as permille; -1 when there is none. SFC has no /English:
// German and French Windows put a (non-breaking) space before the %, and some write a decimal comma.
inline int lastPercent(const std::wstring& text){
 for(size_t p=text.size();p-->0;){
  if(text[p]!=L'%')continue;
  size_t e=p;while(e>0&&(text[e-1]==L' '||text[e-1]==L'\u00A0'||text[e-1]==L'\u202F'))--e;
  size_t b=e;while(b>0&&(iswdigit(text[b-1])||text[b-1]==L'.'||text[b-1]==L','))--b;
  if(b==e||!iswdigit(text[b]))continue;
  std::wstring number=text.substr(b,e-b);std::replace(number.begin(),number.end(),L',',L'.');
  const double v=_wtof(number.c_str());
  if(v>=0&&v<=100)return int(v*10+0.5);
 }
 return -1;}
inline std::wstring trim(std::wstring s){while(!s.empty()&&iswspace(s.back()))s.pop_back();size_t a=0;while(a<s.size()&&iswspace(s[a]))++a;return s.substr(a);}
// The value of the last "Label : value" line. The last, because DISM first prints its own "Version:".
inline std::wstring field(const std::wstring& text,const wchar_t* label){
 std::wstring found;size_t at=0;const size_t n=wcslen(label);
 while(at<text.size()){
  size_t end=text.find(L'\n',at);if(end==std::wstring::npos)end=text.size();
  const auto line=trim(text.substr(at,end-at));
  if(line.size()>n&&line.compare(0,n,label)==0){const auto rest=trim(line.substr(n));if(!rest.empty()&&rest[0]==L':')found=trim(rest.substr(1));}
  at=end+1;
 }
 return found;}
// "10.0.22631.2861" and "10.0.22631" are the same build: the media must match it.
inline std::wstring build(const std::wstring& version){size_t dots=0,i=0;for(;i<version.size();++i)if(version[i]==L'.'&&++dots==3)break;return version.substr(0,i);}

// What SFC did, read from the CBS.log lines it wrote in this run.
struct Scan{std::vector<std::wstring> repaired,failed;bool verified=false;};
// The file a [SR] line names: its quoted parts joined ("\??\C:\Windows\System32"\[l:22]"x.sys"), without "\??\".
inline std::wstring named(const std::wstring& line){
 size_t q=line.find(L'"');if(q==std::wstring::npos)return {};
 std::wstring out;bool in=false;
 for(size_t i=q;i<line.size();++i){
  const wchar_t c=line[i];
  if(c==L'"'){in=!in;if(!in&&(i+1>=line.size()||line[i+1]!=L'\\'))break;continue;}
  if(in)out+=c;else if(c==L'\\')out+=c;else if(c==L'['){const size_t e=line.find(L']',i);if(e==std::wstring::npos)break;i=e;}
 }
 if(out.rfind(L"\\??\\",0)==0)out.erase(0,4);
 return out;}
inline Scan readCbs(const std::wstring& log){
 Scan s;auto add=[](std::vector<std::wstring>& v,const std::wstring& n){
  if(n.empty())return;for(auto& x:v)if(_wcsicmp(x.c_str(),n.c_str())==0)return;v.push_back(n);};
 size_t at=0;
 while(at<log.size()){
  size_t end=log.find(L'\n',at);if(end==std::wstring::npos)end=log.size();
  const auto line=log.substr(at,end-at);at=end+1;
  const size_t sr=line.find(L"[SR] ");if(sr==std::wstring::npos)continue;
  const auto rest=line.substr(sr+5);
  if(rest.rfind(L"Verify complete",0)==0)s.verified=true;
  else if(rest.rfind(L"Cannot repair member file",0)==0||rest.rfind(L"Could not reproject corrupted file",0)==0)add(s.failed,named(rest));
  else if(rest.rfind(L"Repairing corrupted file",0)==0||rest.rfind(L"Repaired file",0)==0)add(s.repaired,named(rest));
 }
 // Verification can name a file that the repair pass then fixed: it counts as repaired. "Cannot repair member file"
 // gives only the file name, the repair line the whole path, so names are compared.
 const auto leaf=[](const std::wstring& p){return p.substr(p.find_last_of(L'\\')+1);};
 s.failed.erase(std::remove_if(s.failed.begin(),s.failed.end(),[&](const std::wstring& f){
  return std::any_of(s.repaired.begin(),s.repaired.end(),[&](const std::wstring& r){return _wcsicmp(leaf(r).c_str(),leaf(f).c_str())==0;});}),s.failed.end());
 return s;}
// CBS.log is plain 8-bit text; UTF-8 when it is valid, else the ANSI code page.
inline std::wstring cbsText(const std::string& bytes){
 for(UINT cp:{UINT(CP_UTF8),UINT(CP_ACP)}){
  const int n=MultiByteToWideChar(cp,cp==CP_UTF8?MB_ERR_INVALID_CHARS:0,bytes.data(),int(bytes.size()),nullptr,0);
  if(n<=0&&!bytes.empty())continue;
  std::wstring out(size_t(n),L'\0');if(n)MultiByteToWideChar(cp,0,bytes.data(),int(bytes.size()),out.data(),n);return out;
 }
 return {};}
inline std::wstring summary(const Scan& s){
 if(!s.failed.empty()){
  std::wstring t=L"Some files could not be repaired: ";
  for(size_t i=0;i<s.failed.size()&&i<5;++i)t+=(i?L", ":L"")+s.failed[i].substr(s.failed[i].find_last_of(L'\\')+1);
  if(s.failed.size()>5)t+=L" and "+std::to_wstring(s.failed.size()-5)+L" more";
  return t+L".";
 }
 if(!s.repaired.empty())return std::to_wstring(s.repaired.size())+(s.repaired.size()==1?L" file repaired":L" files repaired")+L". Restart Windows to finish.";
 return L"No problems found.";}
}
