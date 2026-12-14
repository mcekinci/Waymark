// WayBSOD lists a Windows installation's blue screens (this PC's, or an offline one picked in WinPE), names the driver
// each crash points at with a confidence, explains the stop code and says what to try. It only reads: crash dumps, the
// System event log and the driver files on disk.
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include "waybsod_core.hpp"
#include "tool_links.hpp"
#include "native_ui.hpp"
#include "home_model.hpp"
#include <shellapi.h>
#pragma comment(lib,"shell32.lib")
#include "bench_log.hpp"
#include "atomic_text_save.hpp"
#include "job_findings.hpp"
#include <winevt.h>
#include <memory>
#include <thread>
#pragma comment(lib,"version.lib")
#pragma comment(lib,"wevtapi.lib")
namespace {
using namespace waybsod;
enum {idHeading=10,idSubtitle,idWindows,idRescan,idSummary,idBanner,idCrashTitle,idCrashes,idDriverTitle,idDrivers,idDetail,idSave,idCopy,idStatus,idClose,idSuggested};
enum CrashColumn {WhenColumn,CodeColumn,CauseColumn,ConfidenceColumn,SourceColumn,CrashColumns};
enum DriverColumn {NameColumn,PublisherColumn,VersionColumn,InstalledColumn,StackColumn,DriverColumns};
constexpr UINT ScanDone=WM_APP+1;
const wchar_t* const Subtitle=L"See why Windows blue-screened and what to try.";

// What the driver file on disk says about itself. found=false: not on this Windows (removed since, or another PC's dump).
struct DriverInfo {bool found=false;std::wstring company,version;std::uint64_t installed=0;};
struct Scan {
 std::wstring windows;std::vector<Crash> crashes;std::vector<std::wstring> found;std::size_t restarts=0,files=0,denied=0;bool eventsRead=false;DWORD eventError=0;
 std::map<std::wstring,DriverInfo> drivers;
};
std::uint64_t ticks(FILETIME t){return static_cast<std::uint64_t>(t.dwHighDateTime)<<32|t.dwLowDateTime;}
// Driver files in the driver store (GPU, Wi-Fi and most vendor drivers load from there), by lower-case file name.
std::map<std::wstring,std::wstring> driverStore(const std::wstring& windows){
 std::map<std::wstring,std::wstring> files;const auto repository=windows+L"\\System32\\DriverStore\\FileRepository";WIN32_FIND_DATAW d{};HANDLE h=FindFirstFileW((repository+L"\\*").c_str(),&d);if(h==INVALID_HANDLE_VALUE)return files;
 do{if(!(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||d.cFileName[0]==L'.')continue;const auto folder=repository+L"\\"+d.cFileName;WIN32_FIND_DATAW f{};HANDLE g=FindFirstFileW((folder+L"\\*.sys").c_str(),&f);
  if(g!=INVALID_HANDLE_VALUE){do{files.emplace(lower(f.cFileName),folder+L"\\"+f.cFileName);}while(FindNextFileW(g,&f));FindClose(g);}}while(FindNextFileW(h,&d));FindClose(h);return files;
}
DriverInfo readDriver(const std::wstring& windows,const std::wstring& name,const std::map<std::wstring,std::wstring>& store){
 DriverInfo info;std::wstring path;
 for(const auto& p:{windows+L"\\System32\\drivers\\"+name,windows+L"\\System32\\"+name})if(GetFileAttributesW(p.c_str())!=INVALID_FILE_ATTRIBUTES){path=p;break;}
 if(path.empty())if(const auto it=store.find(lower(name));it!=store.end())path=it->second;
 if(path.empty())return info;
 info.found=true;WIN32_FILE_ATTRIBUTE_DATA a{};if(GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&a))info.installed=ticks(a.ftCreationTime);
 DWORD ignored=0;const DWORD size=GetFileVersionInfoSizeW(path.c_str(),&ignored);if(!size)return info;
 std::vector<BYTE> block(size);if(!GetFileVersionInfoW(path.c_str(),0,size,block.data()))return info;
 VS_FIXEDFILEINFO* fixed=nullptr;UINT len=0;
 if(VerQueryValueW(block.data(),L"\\",reinterpret_cast<void**>(&fixed),&len)&&fixed&&len>=sizeof(VS_FIXEDFILEINFO)){wchar_t v[48];swprintf_s(v,L"%u.%u.%u.%u",HIWORD(fixed->dwFileVersionMS),LOWORD(fixed->dwFileVersionMS),HIWORD(fixed->dwFileVersionLS),LOWORD(fixed->dwFileVersionLS));info.version=v;}
 struct Lang {WORD language,codepage;}* langs=nullptr;
 if(VerQueryValueW(block.data(),L"\\VarFileInfo\\Translation",reinterpret_cast<void**>(&langs),&len)&&langs&&len>=sizeof(Lang)){
  wchar_t key[64];swprintf_s(key,L"\\StringFileInfo\\%04x%04x\\CompanyName",langs->language,langs->codepage);wchar_t* company=nullptr;UINT chars=0;
  if(VerQueryValueW(block.data(),key,reinterpret_cast<void**>(&company),&chars)&&company&&chars)info.company=company;
 }
 return info;
}
std::uint64_t number(const EVT_VARIANT& v){
 switch(v.Type){case EvtVarTypeUInt16:return v.UInt16Val;case EvtVarTypeUInt32:case EvtVarTypeHexInt32:return v.UInt32Val;case EvtVarTypeUInt64:case EvtVarTypeHexInt64:return v.UInt64Val;
  case EvtVarTypeInt32:return static_cast<std::uint64_t>(v.Int32Val);case EvtVarTypeInt64:return static_cast<std::uint64_t>(v.Int64Val);
  case EvtVarTypeString:return v.StringVal?wcstoull(v.StringVal,nullptr,0):0;default:return 0;}
}
std::wstring textOf(const EVT_VARIANT& v){return v.Type==EvtVarTypeString&&v.StringVal?v.StringVal:L"";}
// Blue screens the System log recorded (1001 after the restart; Kernel-Power 41 with the stop code), and restarts
// with no stop code. Offline: that Windows' own System.evtx. wevtapi.dll may be missing in a trimmed WinPE.
void readEvents(Scan& s,bool local,std::vector<Logged>& logged){
 if(!LoadLibraryExW(L"wevtapi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32)){s.eventError=GetLastError();return;}
 const wchar_t* query=L"*[System[(EventID=1001 and Provider[@Name='Microsoft-Windows-WER-SystemErrorReporting']) or (EventID=41 and Provider[@Name='Microsoft-Windows-Kernel-Power'])]]";
 const auto file=s.windows+L"\\System32\\winevt\\Logs\\System.evtx";
 EVT_HANDLE q=local?EvtQuery(nullptr,L"System",query,EvtQueryChannelPath|EvtQueryReverseDirection):EvtQuery(nullptr,file.c_str(),query,EvtQueryFilePath|EvtQueryReverseDirection);
 if(!q){s.eventError=GetLastError();return;}
 const wchar_t* paths[]={L"Event/System/EventID",L"Event/System/TimeCreated/@SystemTime",L"Event/EventData/Data[@Name='param1']",L"Event/EventData/Data[@Name='param2']",
  L"Event/EventData/Data[@Name='BugcheckCode']",L"Event/EventData/Data[@Name='BugcheckParameter1']",L"Event/EventData/Data[@Name='BugcheckParameter2']",L"Event/EventData/Data[@Name='BugcheckParameter3']",L"Event/EventData/Data[@Name='BugcheckParameter4']"};
 EVT_HANDLE context=EvtCreateRenderContext(static_cast<DWORD>(std::size(paths)),paths,EvtRenderContextValues);
 if(!context){s.eventError=GetLastError();EvtClose(q);return;}
 s.eventsRead=true;EVT_HANDLE events[32];DWORD got=0;std::size_t seen=0;std::vector<BYTE> buffer(4096);
 while(seen<2000&&EvtNext(q,32,events,2000,0,&got)){
  for(DWORD i=0;i<got;++i,++seen){
   DWORD used=0,count=0;
   if(!EvtRender(context,events[i],EvtRenderEventValues,static_cast<DWORD>(buffer.size()),buffer.data(),&used,&count)&&GetLastError()==ERROR_INSUFFICIENT_BUFFER){buffer.resize(used);EvtRender(context,events[i],EvtRenderEventValues,static_cast<DWORD>(buffer.size()),buffer.data(),&used,&count);}
   if(count>=9){const auto* v=reinterpret_cast<const EVT_VARIANT*>(buffer.data());const auto id=number(v[0]);const auto time=v[1].Type==EvtVarTypeFileTime?v[1].FileTimeVal:0;
    if(id==1001){const auto text=textOf(v[2]),dump=textOf(v[3]);
     if(auto l=parseBugcheck(text)){l->time=time;l->dump=dump;logged.push_back(*l);}}
    else if(id==41){const auto code=number(v[4]);if(!code)++s.restarts;else{Logged l;l.time=time;l.code=static_cast<std::uint32_t>(code);for(std::size_t p=0;p<4;++p)l.params[p]=number(v[5+p]);logged.push_back(l);}}
   }
   EvtClose(events[i]);
  }
 }
 EvtClose(context);EvtClose(q);
}
std::wstring ownWindows(){wchar_t b[MAX_PATH]{};const UINT n=GetWindowsDirectoryW(b,MAX_PATH);return n&&n<MAX_PATH?std::wstring(b):L"C:\\Windows";}
std::unique_ptr<Scan> scan(const std::wstring& windows){
 auto s=std::make_unique<Scan>();s->windows=windows;const bool local=lower(windows)==lower(ownWindows());const auto store=driverStore(windows);
 const auto info=[&](const std::wstring& name)->const DriverInfo&{const auto key=lower(name);auto it=s->drivers.find(key);if(it==s->drivers.end())it=s->drivers.emplace(key,readDriver(windows,name,store)).first;return it->second;};
 const auto microsoft=[&](const std::wstring& name){const auto& d=info(name);return d.found&&!d.company.empty()?d.company.find(L"Microsoft")!=std::wstring::npos:windowsDriver(name);};
 for(const auto& place:dumpFiles(windows)){
  std::wstring error;const auto d=readDump(place.path,&error);++s->files;
  if(!error.empty()){++s->denied;continue;}
  auto c=fromDump(d,place.path,place.live,microsoft);
  if(!d.valid||!c.time){WIN32_FILE_ATTRIBUTE_DATA a{};if(GetFileAttributesExW(place.path.c_str(),GetFileExInfoStandard,&a))c.time=ticks(a.ftLastWriteTime);}
  for(const auto& m:c.modules)info(m.name);
  s->crashes.push_back(std::move(c));
 }
 std::vector<Logged> logged;readEvents(*s,local,logged);merge(s->crashes,logged);
 s->found=patterns(s->crashes,[&](const std::wstring& name){return info(name).installed;});
 return s;
}
// Other Windows installations on this PC's drives (WinPE: the one that no longer starts).
std::vector<std::wstring> installs(){
 std::vector<std::wstring> out;const auto own=ownWindows();const bool pe=own.size()>1&&towupper(own[0])==L'X';
 if(!pe)out.push_back(own);
 const DWORD drives=GetLogicalDrives();
 for(wchar_t letter=L'A';letter<=L'Z';++letter){if(!(drives&(1u<<(letter-L'A'))))continue;const std::wstring w=std::wstring(1,letter)+L":\\Windows";
  if(lower(w)==lower(own))continue;if(GetFileAttributesW((w+L"\\System32\\config\\SYSTEM").c_str())!=INVALID_FILE_ATTRIBUTES)out.push_back(w);}
 if(out.empty())out.push_back(own);
 return out;
}

// --windows "D:\Windows": the offline Windows that Windows Recovery or the PE Hub is working on, read first.
std::wstring askedWindows(){int n=0;std::wstring out;if(auto** args=CommandLineToArgvW(GetCommandLineW(),&n)){if(n==3&&!_wcsicmp(args[1],L"--windows"))out=args[2];LocalFree(args);}
 while(!out.empty()&&(out.back()==L'\\'||out.back()==L'/'))out.pop_back();return out;}
struct App {
 HWND window=nullptr,heading=nullptr,subtitle=nullptr,windowsBox=nullptr,rescan=nullptr,summary=nullptr,banner=nullptr,crashTitle=nullptr,crashes=nullptr,driverTitle=nullptr,drivers=nullptr,detail=nullptr,suggested=nullptr,save=nullptr,copy=nullptr,status=nullptr,close=nullptr;
 HIMAGELIST rows=nullptr;std::vector<std::wstring> places;std::unique_ptr<Scan> scan;bool busy=false,preview=false;std::size_t current=0;
 std::vector<std::size_t> driverRows; // the selected crash's modules: stack ones first, in stack order, then by name
 std::wstring message;ULONGLONG messageUntil=0;std::uint64_t dumpRoute=0;
} app;
const Crash* selected(){if(!app.scan)return nullptr;const int row=ListView_GetNextItem(app.crashes,-1,LVNI_SELECTED);return row>=0&&static_cast<std::size_t>(row)<app.scan->crashes.size()?&app.scan->crashes[static_cast<std::size_t>(row)]:nullptr;}
const DriverInfo* infoOf(const std::wstring& name){if(!app.scan)return nullptr;const auto it=app.scan->drivers.find(lower(name));return it==app.scan->drivers.end()?nullptr:&it->second;}
std::size_t blueScreens(){std::size_t n=0;if(app.scan)for(const auto& c:app.scan->crashes)n+=c.source!=Source::Live;return n;}
int confidenceTone(Confidence c){return c==Confidence::High?3:c==Confidence::Medium?2:0;}
COLORREF strongTone(int level){COLORREF tint,strong;ui::tone(level,tint,strong);return strong;}
void words(HDC dc,const std::wstring& value,RECT r,HFONT font,COLORREF colour,UINT align){auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,colour);DrawTextW(dc,value.c_str(),-1,&r,align|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);SelectObject(dc,old);}
std::wstring shortCode(std::uint32_t code){const auto* k=lookup(code);return k?std::wstring(k->name):hex(code);}
std::wstring causeText(const Crash& c){return c.cause.driver.empty()?std::wstring(L"Not named"):c.cause.driver;}

void drawSummary(HDC dc,RECT area){
 HBRUSH ground=CreateSolidBrush(ui::ground);FillRect(dc,&area,ground);DeleteObject(ground);
 std::size_t live=0,logOnly=0;std::uint64_t last=0;std::map<std::wstring,std::size_t> named;
 if(app.scan)for(const auto& c:app.scan->crashes){if(c.source==Source::Live){++live;continue;}if(c.source==Source::LogOnly)++logOnly;last=std::max(last,c.time);if(c.cause.confidence>=Confidence::Medium)++named[c.cause.driver];}
 std::wstring top=L"—";std::size_t most=0;for(const auto& [n,k]:named)if(k>most){most=k;top=n;}
 const auto blue=blueScreens();
 struct Cell {wchar_t glyph;std::wstring value,label;int tone;};
 const Cell cells[]={{0xE7BA,app.busy?L"…":std::to_wstring(blue),blue==1?L"blue screen":L"blue screens",blue?3:1},
  {0xE787,last?when(last).substr(0,10):L"—",L"most recent blue screen",0},
  {0xE90F,top,most>1?L"named in "+std::to_wstring(most)+L" blue screens":L"driver named most",most>1?3:0},
  {0xE946,std::to_wstring(live)+L" / "+std::to_wstring(logOnly),L"live reports / log only",0}};
 const int count=4,gap=ui::d(8),width=std::max(1,(static_cast<int>(area.right-area.left)-gap*(count-1))/count);
 for(int i=0;i<count;++i){const auto& c=cells[i];RECT t{area.left+i*(width+gap),area.top,i==count-1?area.right:area.left+i*(width+gap)+width,area.bottom};ui::roundRect(dc,t,ui::d(8),ui::white,ui::hairline());
  COLORREF tint,strong;ui::tone(c.tone,tint,strong);RECT disc{t.left+ui::d(10),t.top+ui::d(10),t.left+ui::d(42),t.top+ui::d(42)};ui::roundRect(dc,disc,ui::d(16),c.tone?tint:ui::tintSoft(),CLR_NONE);ui::glyph(dc,disc,c.glyph,c.tone?strong:ui::muted,14);
  words(dc,c.value,RECT{disc.right+ui::d(9),t.top+ui::d(7),t.right-ui::d(8),t.top+ui::d(28)},ui::strong,c.tone==3?strong:ui::ink,DT_LEFT|DT_BOTTOM);
  words(dc,c.label,RECT{disc.right+ui::d(9),t.top+ui::d(28),t.right-ui::d(8),t.bottom-ui::d(6)},ui::captionFont,ui::muted,DT_LEFT|DT_TOP);}
}
void drawBanner(HDC dc,RECT area){
 const auto blue=blueScreens();const int level=app.busy||!app.scan?0:blue==0?1:blue==1?2:3;
 std::wstring headline=app.busy?L"Reading crash dumps and the event log…":app.scan?app.scan->found.front():L"";std::wstring rest;
 if(app.scan&&!app.busy){for(std::size_t i=1;i<app.scan->found.size();++i)rest+=(rest.empty()?L"":L" ")+app.scan->found[i];
  if(app.scan->restarts)rest+=(rest.empty()?L"":L" ")+std::to_wstring(app.scan->restarts)+(app.scan->restarts==1?L" restart":L" restarts")+L" without a clean shutdown and no stop code.";
  if(rest.empty())rest=blue?L"Select a crash to see what it means and what to try.":L"Nothing to fix here; if the PC still freezes or restarts, check WayLate and Drive Health.";}
 ui::banner(dc,area,level,headline,ui::ground,ui::d(30));
 words(dc,rest,RECT{area.left+ui::d(50),area.top+ui::d(28),area.right-ui::d(12),area.bottom-ui::d(6)},ui::captionFont,ui::muted,DT_LEFT|DT_VCENTER);
}
void layout();
void setLabel(HWND w,const std::wstring& value);
const home::Tool* suggestedRoute(const std::wstring& name){
 for(const auto& tool:home::tools)if(name==tool.name)return &tool;
 return nullptr;
}
std::wstring suggestedPath(const home::Tool& tool){
#if defined(_M_ARM64)
 const auto path=home::arm64ToolPath(static_cast<int>(&tool-home::tools.data()));
#elif defined(_WIN64)
 const auto path=tool.x64;
#else
 const auto path=tool.x86;
#endif
 if(!path||!*path)return {};
 wchar_t module[32768]{};
 const DWORD length=GetModuleFileNameW(nullptr,module,static_cast<DWORD>(std::size(module)));
 if(!length||length>=std::size(module))return {};
 std::wstring base(module,length);base.resize(base.find_last_of(L'\\')+1);
#ifdef _WIN64
 base+=L"..\\..\\Legacy\\X64\\";
#else
 base+=L"..\\..\\Legacy\\X86\\";
#endif
 wchar_t target[32768]{};
 const DWORD size=GetFullPathNameW((base+path).c_str(),static_cast<DWORD>(std::size(target)),target,nullptr);
 if(!size||size>=std::size(target))return {};
 const DWORD attrs=GetFileAttributesW(target);
 return attrs!=INVALID_FILE_ATTRIBUTES&&!(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))?target:L"";
}
std::wstring recommendation(const Crash& c){
 const auto* code=lookup(c.code);
 return toolFor(code?code->area:Area::Driver,c.cause.confidence>=Confidence::Medium?c.cause.driver:L"");
}
std::wstring tipName(const std::wstring& advice){const auto end=advice.find(L':');return end==std::wstring::npos?L"":advice.substr(0,end);}
std::wstring suggestionMarkup(const std::wstring& name){
 const auto* route=suggestedRoute(name);
 if(route&&(app.preview||!suggestedPath(*route).empty()))return L"<a id=\""+name+L"\">"+name+L"</a>";
 return name;
}
void refreshSuggestion(){
 std::wstring text;
 if(const auto* c=selected()){
  const auto name=tipName(recommendation(*c));
  const auto markup=suggestionMarkup(name);
  if(markup!=name)text=L"Open "+markup;
 }else if(app.scan&&!app.busy&&app.scan->crashes.empty()){
  const auto late=suggestionMarkup(L"WayLate"),drive=suggestionMarkup(L"Drive Health");
  if(late!=L"WayLate"||drive!=L"Drive Health")text=L"Check "+late+L" or "+drive;
 }
 const bool shown=(GetWindowLongPtrW(app.suggested,GWL_STYLE)&WS_VISIBLE)!=0;
 setLabel(app.suggested,text);
 if(shown!=!text.empty()){ShowWindow(app.suggested,text.empty()?SW_HIDE:SW_SHOWNA);layout();}
}
void drawDetail(HDC dc,RECT area){
 HBRUSH back=CreateSolidBrush(ui::white);FillRect(dc,&area,back);DeleteObject(back);
 const auto* c=selected();int top=area.top;const auto old=SelectObject(dc,ui::body);SetBkMode(dc,TRANSPARENT);
 const auto title=[&](const std::wstring& text,HFONT font,COLORREF colour){RECT row{area.left,top,area.right,top+ui::d(22)};words(dc,text,row,font,colour,DT_LEFT|DT_VCENTER);top=row.bottom+ui::d(2);};
 const auto para=[&](const std::wstring& text,int lines,COLORREF colour,int indent){
  if(text.empty()||top>=area.bottom)return;RECT row{area.left+indent,top,area.right,std::min(area.bottom,static_cast<LONG>(top+ui::d(16*lines)))};
  SelectObject(dc,ui::captionFont);SetTextColor(dc,colour);RECT want=row;DrawTextW(dc,text.c_str(),-1,&want,DT_LEFT|DT_WORDBREAK|DT_CALCRECT|DT_NOPREFIX);
  DrawTextW(dc,text.c_str(),-1,&row,DT_LEFT|DT_WORDBREAK|DT_EDITCONTROL|DT_END_ELLIPSIS|DT_NOPREFIX);top=std::min(want.bottom,row.bottom)+ui::d(5);};
 if(!c){title(L"Crash details",ui::section,ui::ink);para(app.busy?L"Reading…":app.scan&&app.scan->crashes.empty()?L"No crash dumps or blue-screen events on this Windows.":L"Select a crash in the list.",3,ui::muted,0);SelectObject(dc,old);return;}
 const auto* k=lookup(c->code);
 words(dc,hex(c->code,c->code>0xFF?0:2),RECT{area.left,top,area.right,top+ui::d(24)},ui::captionFont,ui::muted,DT_RIGHT|DT_VCENTER);
 {RECT row{area.left,top,area.right-ui::d(56),top+ui::d(24)};words(dc,k?k->name:L"Unknown stop code",row,ui::section,ui::ink,DT_LEFT|DT_VCENTER);top=row.bottom+ui::d(2);}
 para(when(c->time)+L" · "+sourceName(c->source),1,ui::muted,0);
 para(k?k->plain:L"No plain explanation for this code yet; search the code name on Microsoft Learn.",4,ui::ink,0);top+=ui::d(4);
 {RECT row{area.left,top,area.right,top+ui::d(24)};const auto chip=ui::chip(dc,row,std::wstring(confidenceName(c->cause.confidence))+(c->cause.confidence>Confidence::None?L" confidence":L""),confidenceTone(c->cause.confidence),false,true);
  words(dc,L"Likely driver  "+causeText(*c),RECT{row.left,row.top,(chip.right>chip.left?chip.left:row.right)-ui::d(6),row.bottom},ui::strong,ui::ink,DT_LEFT|DT_VCENTER);top=row.bottom+ui::d(3);}
 if(const auto* known=knowledge::driver(c->cause.driver))para(known->meaning,1,ui::muted,0);
 if(const auto* d=c->cause.driver.empty()?nullptr:infoOf(c->cause.driver);d&&d->found)para((d->company.empty()?std::wstring(L"Unknown publisher"):d->company)+(d->version.empty()?L"":L" · version "+d->version)+(d->installed?L" · installed "+when(d->installed).substr(0,10):L""),1,ui::muted,0);
 para(c->cause.why,3,ui::muted,0);top+=ui::d(4);
 title(L"What to try",ui::strong,ui::ink);
 if(k)for(const auto* s:k->steps)if(s)para(L"• "+std::wstring(s),3,ui::ink,0);
 const auto tool=recommendation(*c);if(!tool.empty())para(tool,2,ui::ink,0);
 top+=ui::d(4);
 if(top<area.bottom-ui::d(40)){title(L"Parameters",ui::strong,ui::ink);std::wstring p;for(std::size_t i=0;i<4;++i)p+=(i?L"   ":L"")+hex(c->params[i]);para(p,2,ui::muted,0);}
 if(!c->problem.empty())para(L"Note: "+c->problem,2,ui::muted,0);
 SelectObject(dc,old);
}
// Rows drawn whole: plain text, the confidence as a chip, the caused-by driver bold.
LRESULT drawCrashRow(NMLVCUSTOMDRAW* c){
 if(c->nmcd.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW;if(c->nmcd.dwDrawStage==CDDS_ITEMPREPAINT)return CDRF_NOTIFYSUBITEMDRAW;
 if(c->nmcd.dwDrawStage!=(CDDS_ITEMPREPAINT|CDDS_SUBITEM)||ui::highContrast||!app.scan)return CDRF_DODEFAULT;
 const auto row=static_cast<std::size_t>(c->nmcd.dwItemSpec);if(row>=app.scan->crashes.size())return CDRF_DODEFAULT;const auto& x=app.scan->crashes[row];const int col=c->iSubItem;
 RECT r{};if(!ListView_GetSubItemRect(app.crashes,static_cast<int>(row),col,LVIR_BOUNDS,&r))return CDRF_DODEFAULT;if(col==0)r.right=r.left+ListView_GetColumnWidth(app.crashes,0);
 HDC dc=c->nmcd.hdc;const bool sel=ListView_GetItemState(app.crashes,static_cast<int>(row),LVIS_SELECTED)!=0;HBRUSH back=CreateSolidBrush(sel?ui::tintAccent():ui::white);FillRect(dc,&r,back);DeleteObject(back);RECT t=r;t.left+=ui::d(8);t.right-=ui::d(6);
 const bool live=x.source==Source::Live;
 switch(col){
  case WhenColumn:words(dc,when(x.time),t,ui::body,live?ui::muted:ui::ink,DT_LEFT|DT_VCENTER);break;
  case CodeColumn:words(dc,shortCode(x.code),t,ui::body,live?ui::muted:ui::ink,DT_LEFT|DT_VCENTER);break;
  case CauseColumn:words(dc,causeText(x),t,x.cause.confidence>=Confidence::Medium?ui::strong:ui::body,x.cause.driver.empty()?ui::muted:ui::ink,DT_LEFT|DT_VCENTER);break;
  case ConfidenceColumn:ui::chip(dc,t,confidenceName(x.cause.confidence),confidenceTone(x.cause.confidence),true,true);break;
  default:words(dc,x.source==Source::Dump?L"Dump file":x.source==Source::Live?L"Live report":L"Event log only",t,ui::body,ui::muted,DT_LEFT|DT_VCENTER);break;
 }
 return CDRF_SKIPDEFAULT;
}
LRESULT drawDriverRow(NMLVCUSTOMDRAW* c){
 if(c->nmcd.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW;if(c->nmcd.dwDrawStage==CDDS_ITEMPREPAINT)return CDRF_NOTIFYSUBITEMDRAW;
 const auto* x=selected();if(c->nmcd.dwDrawStage!=(CDDS_ITEMPREPAINT|CDDS_SUBITEM)||ui::highContrast||!x)return CDRF_DODEFAULT;
 const auto row=static_cast<std::size_t>(c->nmcd.dwItemSpec);if(row>=app.driverRows.size())return CDRF_DODEFAULT;const auto& m=x->modules[app.driverRows[row]];const int col=c->iSubItem;
 RECT r{};if(!ListView_GetSubItemRect(app.drivers,static_cast<int>(row),col,LVIR_BOUNDS,&r))return CDRF_DODEFAULT;if(col==0)r.right=r.left+ListView_GetColumnWidth(app.drivers,0);
 HDC dc=c->nmcd.hdc;const bool sel=ListView_GetItemState(app.drivers,static_cast<int>(row),LVIS_SELECTED)!=0,cause=lower(m.name)==lower(x->cause.driver);
 HBRUSH back=CreateSolidBrush(sel?ui::tintAccent():cause?ui::tintSoft():ui::white);FillRect(dc,&r,back);DeleteObject(back);RECT t=r;t.left+=ui::d(8);t.right-=ui::d(6);
 const auto* info=infoOf(m.name);std::size_t at=0;bool onStack=false;for(std::size_t i=0;i<x->stack.size();++i)if(x->stack[i]==app.driverRows[row]){at=i;onStack=true;break;}
 switch(col){
  case NameColumn:words(dc,m.name,t,cause?ui::strong:ui::body,ui::ink,DT_LEFT|DT_VCENTER);break;
  case PublisherColumn:words(dc,!info||!info->found?std::wstring(L"Not on this Windows"):info->company.empty()?std::wstring(L"Unknown"):info->company,t,ui::body,info&&info->found?ui::ink:ui::muted,DT_LEFT|DT_VCENTER);break;
  case VersionColumn:words(dc,info&&info->found?info->version:L"",t,ui::body,ui::muted,DT_LEFT|DT_VCENTER);break;
  case InstalledColumn:words(dc,info&&info->installed?when(info->installed).substr(0,10):L"",t,ui::body,ui::muted,DT_LEFT|DT_VCENTER);break;
  default:words(dc,onStack?(at==0?std::wstring(L"Top of stack"):L"Position "+std::to_wstring(at+1)):L"",t,ui::body,onStack?ui::ink:ui::muted,DT_LEFT|DT_VCENTER);break;
 }
 return CDRF_SKIPDEFAULT;
}
void setLabel(HWND w,const std::wstring& value){wchar_t current[512]{};GetWindowTextW(w,current,512);if(value!=current)SetWindowTextW(w,value.c_str());}
void status(){
 std::wstring s;
 if(!app.message.empty()&&GetTickCount64()<app.messageUntil)s=app.message;
 else if(app.busy)s=L"Reading "+(app.places.empty()?ownWindows():app.places[static_cast<std::size_t>(std::max<LRESULT>(0,SendMessageW(app.windowsBox,CB_GETCURSEL,0,0)))])+L"…";
 else if(app.scan){s=std::to_wstring(app.scan->files)+(app.scan->files==1?L" dump file":L" dump files")+L" in "+app.scan->windows+(app.scan->eventsRead?std::wstring(L" · System event log read"):L" · event log not available (error "+std::to_wstring(app.scan->eventError)+L")");
  if(app.scan->denied)s+=L" · "+std::to_wstring(app.scan->denied)+L" could not be opened: run WayBSOD as administrator";}
 setLabel(app.status,s);
}
void showDrivers(){
 const auto* c=selected();app.driverRows.clear();
 if(c){for(const auto i:c->stack)if(std::find(app.driverRows.begin(),app.driverRows.end(),i)==app.driverRows.end())app.driverRows.push_back(i);
  std::vector<std::size_t> rest;for(std::size_t i=0;i<c->modules.size();++i)if(std::find(app.driverRows.begin(),app.driverRows.end(),i)==app.driverRows.end())rest.push_back(i);
  std::sort(rest.begin(),rest.end(),[&](std::size_t a,std::size_t b){return _wcsicmp(c->modules[a].name.c_str(),c->modules[b].name.c_str())<0;});app.driverRows.insert(app.driverRows.end(),rest.begin(),rest.end());}
 ListView_SetItemCountEx(app.drivers,static_cast<int>(app.driverRows.size()),0);InvalidateRect(app.drivers,nullptr,FALSE);
 setLabel(app.driverTitle,c?(c->modules.empty()?L"Drivers: none in this record":L"Drivers loaded at the crash ("+std::to_wstring(c->modules.size())+L")"):L"Drivers");
 setLabel(app.detail,c?shortCode(c->code)+L". Likely driver "+causeText(*c)+L". "+(lookup(c->code)?lookup(c->code)->plain:L""):L"");InvalidateRect(app.detail,nullptr,FALSE);refreshSuggestion();
}
void refresh(){
 const auto count=app.scan?static_cast<int>(app.scan->crashes.size()):0;ListView_SetItemCountEx(app.crashes,count,0);
 if(count){ListView_SetItemState(app.crashes,-1,0,LVIS_SELECTED|LVIS_FOCUSED);const int pick=static_cast<int>(std::min<std::size_t>(app.current,static_cast<std::size_t>(count-1)));ListView_SetItemState(app.crashes,pick,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);}
 setLabel(app.crashTitle,app.scan?L"Crashes, newest first ("+std::to_wstring(count)+L")":L"Crashes");
 setLabel(app.banner,app.scan&&!app.busy?app.scan->found.front():L"Reading");
 EnableWindow(app.save,app.scan&&!app.busy);std::size_t copyable=0;if(app.scan)for(const auto& c:app.scan->crashes)copyable+=c.source!=Source::LogOnly;
 EnableWindow(app.copy,app.scan&&!app.busy&&copyable&&!bench_log::lastFolder().empty());EnableWindow(app.rescan,!app.busy);
 showDrivers();for(HWND w:{app.summary,app.banner,app.crashes})InvalidateRect(w,nullptr,FALSE);status();
}
#ifdef WAYBSOD_PREVIEW
bool knowledgePreview=false;
#endif
void startScan(){
#ifdef WAYBSOD_PREVIEW
 if(knowledgePreview){
  app.scan=std::make_unique<Scan>();app.scan->found.push_back(L"Synthetic crash record");app.scan->eventsRead=true;
  Crash c;c.code=0x154;c.source=Source::LogOnly;c.cause={L"stornvme.sys",Confidence::Medium,L"Driver named in the preview record."};
  FILETIME now{};GetSystemTimeAsFileTime(&now);c.time=ticks(now);
  app.scan->crashes.push_back(std::move(c));refresh();return;
 }
#endif
 if(app.busy)return;app.busy=true;app.current=0;
 const auto pick=SendMessageW(app.windowsBox,CB_GETCURSEL,0,0);const auto windows=pick>=0&&static_cast<std::size_t>(pick)<app.places.size()?app.places[static_cast<std::size_t>(pick)]:ownWindows();
 refresh();const HWND target=app.window;
 std::thread([windows,target]{auto result=scan(windows);if(PostMessageW(target,ScanDone,0,reinterpret_cast<LPARAM>(result.get())))result.release();}).detach();
}
bool copyText(const std::wstring& text){if(!OpenClipboard(app.window))return false;EmptyClipboard();const auto bytes=(text.size()+1)*sizeof(wchar_t);HGLOBAL h=GlobalAlloc(GMEM_MOVEABLE,bytes);bool ok=false;if(h){if(void* p=GlobalLock(h)){memcpy(p,text.c_str(),bytes);GlobalUnlock(h);ok=SetClipboardData(CF_UNICODETEXT,h)!=nullptr;}if(!ok)GlobalFree(h);}CloseClipboard();return ok;}
std::wstring stampName(){std::wstring s=bench_log::now();for(auto& ch:s)if(ch==L':'||ch==L' ')ch=L'-';return s;}
void saveReport(){
 if(!app.scan||app.busy)return;
 const auto text=report(app.scan->crashes,app.scan->found,bench_log::now(),app.scan->restarts);
 const auto folder=bench_log::lastFolder();std::wstring outcome;
 if(!folder.empty()&&bench_log::plainFolder(folder)){const auto path=folder+(folder.back()==L'\\'?L"":L"\\")+L"WayBSOD-report-"+stampName()+L".txt";
  if(atomic_text_save::save(path,L"\xFEFF"+text,atomic_text_save::Mode::CreateOnly)){if(!app.preview)bench_log::append(folder,{bench_log::now(),L"WayBSOD",L"Report",path.substr(path.find_last_of(L"\\/")+1),L"",L"",L"saved"});outcome=L"Report saved to "+path;}}
 if(outcome.empty())outcome=copyText(text)?L"Report copied to the clipboard":L"Could not save or copy the report";
 app.message=outcome;app.messageUntil=GetTickCount64()+8000;status();
}
// Small dumps and live reports up to 64 MB go to a folder beside the report; a full MEMORY.DMP stays where it is.
void copyDumps(){
 const auto folder=bench_log::lastFolder();if(!app.scan||folder.empty()||!bench_log::plainFolder(folder))return;
 const auto target=folder+(folder.back()==L'\\'?L"":L"\\")+L"WayBSOD-dumps-"+stampName();if(!CreateDirectoryW(target.c_str(),nullptr)){app.message=L"Could not create "+target;app.messageUntil=GetTickCount64()+8000;status();return;}
 std::size_t copied=0,skipped=0;
 for(const auto& c:app.scan->crashes){if(c.source==Source::LogOnly||c.path.empty())continue;WIN32_FILE_ATTRIBUTE_DATA a{};
  if(!GetFileAttributesExW(c.path.c_str(),GetFileExInfoStandard,&a)||(static_cast<std::uint64_t>(a.nFileSizeHigh)<<32|a.nFileSizeLow)>(64ull<<20)){++skipped;continue;}
  const auto name=c.path.substr(c.path.find_last_of(L'\\')+1);if(CopyFileW(c.path.c_str(),(target+L"\\"+name).c_str(),TRUE))++copied;else ++skipped;}
 if(!app.preview)bench_log::append(folder,{bench_log::now(),L"WayBSOD",L"Copy dumps",target.substr(target.find_last_of(L"\\/")+1),L"",L"",std::to_wstring(copied)+L" copied"});
 app.message=std::to_wstring(copied)+L" dump files copied to "+target+(skipped?L" ("+std::to_wstring(skipped)+L" too large or unreadable, left in place)":L"");app.messageUntil=GetTickCount64()+10000;status();
}
void layout(){
 RECT c{};GetClientRect(app.window,&c);const int w=MulDiv(c.right,96,static_cast<int>(ui::dpi)),h=MulDiv(c.bottom,96,static_cast<int>(ui::dpi)),pad=16,gap=8;const bool wide=w>=980;
 const bool picker=app.places.size()>1;ShowWindow(app.windowsBox,picker?SW_SHOWNA:SW_HIDE);
 ui::place(ui::brandControl,16,11,28,28);ui::place(app.heading,52,10,104,30);ui::place(app.rescan,w-pad-120,10,120,30);if(picker)ui::place(app.windowsBox,w-pad-120-gap-200,10,200,240);
 const int subtitleRight=w-pad-120-(picker?gap+200:0)-12;SIZE need{};{HDC dc=GetDC(app.subtitle);auto old=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(app.subtitle,WM_GETFONT,0,0)));GetTextExtentPoint32W(dc,Subtitle,static_cast<int>(wcslen(Subtitle)),&need);SelectObject(dc,old);ReleaseDC(app.subtitle,dc);}
 ShowWindow(app.subtitle,ui::d(subtitleRight-164)>=need.cx?SW_SHOWNA:SW_HIDE);ui::place(app.subtitle,164,10,std::max(1,subtitleRight-164),30);
 ui::place(app.summary,pad,48,w-2*pad,52);ui::place(app.banner,pad,108,w-2*pad,56);
 const int bar=h-58,top=174,bottom=bar-10;ui::actionBar(app.window,bar);ui::place(app.save,pad,h-45,112,32);ui::place(app.copy,pad+120,h-45,112,32);ui::place(app.close,w-pad-90,h-45,90,32);
 ui::place(app.status,pad+244,h-45,std::max(1,w-pad-100-(pad+244)),32);
 const int rail=wide?std::min(400,w*34/100):0,cardW=wide?w-2*pad-rail-10:w-2*pad,cardH=wide?bottom-top:std::max(220,(bottom-top-10)*58/100);
 ui::clearCards(app.window);ui::card(app.window,pad,top,cardW,cardH);
 const int crashH=std::max(90,(cardH-64)*45/100);
 ui::place(app.crashTitle,pad+14,top+8,cardW-28,22);ui::place(app.crashes,pad+8,top+32,cardW-16,crashH);
 ui::place(app.driverTitle,pad+14,top+40+crashH,cardW-28,22);ui::place(app.drivers,pad+8,top+64+crashH,cardW-16,std::max(1,cardH-72-crashH));
 const int rx=wide?w-pad-rail:pad,ry=wide?top:top+cardH+10,rw=wide?rail:w-2*pad,rh=wide?bottom-top:bottom-(top+cardH+10);ui::card(app.window,rx,ry,rw,rh);const bool suggested=(GetWindowLongPtrW(app.suggested,GWL_STYLE)&WS_VISIBLE)!=0;
 ui::place(app.detail,rx+14,ry+12,rw-28,std::max(1,rh-(suggested?48:24)));
 ui::place(app.suggested,rx+14,ry+rh-30,rw-28,22);
 const auto fit=[](HWND list,std::initializer_list<int> fixed,int width){const int room=width-16-MulDiv(ui::scrollbarWidth(list),96,static_cast<int>(ui::dpi))-6;int used=0;for(int i:fixed)used+=i;int col=0;
  ListView_SetColumnWidth(list,col++,ui::d(std::max(140,room-used)));for(int i:fixed)ListView_SetColumnWidth(list,col++,ui::d(i));};
 fit(app.crashes,{200,cardW>=760?160:120,110,cardW>=760?120:0},cardW);fit(app.drivers,{cardW>=760?220:150,cardW>=760?120:0,96,110},cardW);
 ui::laidOut(app.window);
}
HWND makeList(HWND w,int id,const wchar_t* name,std::initializer_list<const wchar_t*> heads){
 HWND list=CreateWindowExW(0,WC_LISTVIEWW,name,WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_OWNERDATA|LVS_SINGLESEL|LVS_SHOWSELALWAYS|LVS_SHAREIMAGELISTS,0,0,1,1,w,(HMENU)(INT_PTR)id,nullptr,nullptr);
 SendMessageW(list,WM_SETFONT,(WPARAM)ui::body,FALSE);ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);int i=0;
 for(const auto* head:heads){LVCOLUMNW col{};col.mask=LVCF_TEXT|LVCF_WIDTH;col.pszText=const_cast<wchar_t*>(head);col.cx=100;ListView_InsertColumn(list,i++,&col);}
 ui::modern(list);ui::polishList(list);ListView_SetImageList(list,app.rows,LVSIL_SMALL);return list;
}
std::wstring crashCell(std::size_t row,int col){const auto& x=app.scan->crashes[row];
 switch(col){case WhenColumn:return when(x.time);case CodeColumn:return shortCode(x.code);case CauseColumn:return causeText(x);case ConfidenceColumn:return confidenceName(x.cause.confidence);default:return sourceName(x.source);}}
std::wstring driverCell(const Crash& x,std::size_t row,int col){const auto& m=x.modules[app.driverRows[row]];const auto* i=infoOf(m.name);
 switch(col){case NameColumn:return m.name;case PublisherColumn:return i&&i->found?i->company:L"Not on this Windows";case VersionColumn:return i?i->version:L"";case InstalledColumn:return i&&i->installed?when(i->installed).substr(0,10):L"";default:return L"";}}
LRESULT CALLBACK windowProc(HWND w,UINT m,WPARAM a,LPARAM b){if(LRESULT painted=0;ui::paintSurface(w,m,painted))return painted;
 switch(m){
 case WM_CREATE:{app.window=w;SetPropW(w,L"WaymarkCanvas",(HANDLE)1);ui::init(w);ui::surface(w);ui::symbolSize(ui::brandControl,28);
  app.heading=ui::canvasText(w,L"WayBSOD",idHeading,ui::section);app.subtitle=ui::canvasText(w,Subtitle,idSubtitle,nullptr,SS_CENTERIMAGE|SS_ENDELLIPSIS);ui::secondary(app.subtitle);
  app.windowsBox=CreateWindowExW(0,WC_COMBOBOXW,L"Windows to read",WS_CHILD|WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)idWindows,nullptr,nullptr);SendMessageW(app.windowsBox,WM_SETFONT,(WPARAM)ui::body,FALSE);
  app.places=installs();if(const auto asked=askedWindows();!asked.empty()){app.places.erase(std::remove_if(app.places.begin(),app.places.end(),[&](const std::wstring& p){return lower(p)==lower(asked);}),app.places.end());app.places.insert(app.places.begin(),asked);}
  for(const auto& p:app.places)SendMessageW(app.windowsBox,CB_ADDSTRING,0,(LPARAM)p.c_str());SendMessageW(app.windowsBox,CB_SETCURSEL,0,0);ui::dropdown(app.windowsBox);SendMessageW(app.windowsBox,CB_SETITEMHEIGHT,WPARAM(-1),ui::d(22));
  app.rescan=ui::button(w,L"Read again",idRescan,true);
  for(auto [slot,id]:{std::pair<HWND*,int>{&app.summary,idSummary},{&app.banner,idBanner},{&app.detail,idDetail}})*slot=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)id,nullptr,nullptr);
  app.crashTitle=ui::text(w,L"Crashes",idCrashTitle,ui::strong,SS_CENTERIMAGE);app.driverTitle=ui::text(w,L"Drivers",idDriverTitle,ui::strong,SS_CENTERIMAGE);
  app.rows=ImageList_Create(1,ui::d(26),ILC_COLOR32,1,0);
  app.crashes=makeList(w,idCrashes,L"Crashes",{L"When",L"Stop code",L"Likely driver",L"Confidence",L"Source"});
  app.drivers=makeList(w,idDrivers,L"Drivers",{L"Driver",L"Publisher",L"Version",L"Installed",L"On the stack"});
  app.save=ui::button(w,L"Save report",idSave);app.copy=ui::button(w,L"Copy dumps",idCopy);app.close=ui::button(w,L"Close",idClose);
  app.status=ui::text(w,L"",idStatus,ui::captionFont,SS_CENTERIMAGE|SS_ENDELLIPSIS);ui::secondary(app.status);
  app.suggested=CreateWindowExW(0,WC_LINK,L"",WS_CHILD|WS_TABSTOP|LWS_TRANSPARENT,0,0,1,1,w,(HMENU)(INT_PTR)idSuggested,nullptr,nullptr);
  SendMessageW(app.suggested,WM_SETFONT,reinterpret_cast<WPARAM>(ui::body),FALSE);
  SetTimer(w,1,1000,nullptr);layout();startScan();return 0;}
 case ScanDone:{std::unique_ptr<Scan> result(reinterpret_cast<Scan*>(b));app.scan=std::move(result);app.busy=false;
  if(app.dumpRoute){
   const auto& crashes=app.scan->crashes;
   const auto found=std::find_if(crashes.begin(),crashes.end(),[](const auto& crash){
    return tool_links::identity(crash.path)==app.dumpRoute;
   });
   if(found!=crashes.end())app.current=static_cast<std::size_t>(found-crashes.begin());
   app.dumpRoute=0;
  }
  refresh();
  if(!app.scan->crashes.empty())ListView_EnsureVisible(app.crashes,static_cast<int>(app.current),FALSE);
  if(!app.preview){
   bench_log::appendToLast({bench_log::now(),L"WayBSOD",L"Crash review",app.scan->found.front(),L"",L"",std::to_wstring(blueScreens())+L" blue screens"});
   // The findings board: the headline pattern. The same crashes reviewed again are saved once (newest crash in the key).
   const auto blue=blueScreens();
   const auto newest=app.scan->crashes.empty()?0:app.scan->crashes.front().time;
   job_findings::record(L"WayBSOD",L"crash-review",job_findings::severityOf(blue>=2?2:int(blue)),
                        std::to_wstring(blue)+(blue==1?L" blue screen":L" blue screens"),app.scan->found.front(),
                        app.scan->found.front()+L"|"+std::to_wstring(blue)+L"|"+std::to_wstring(newest));
  }
  return 0;}
 case WM_SIZE:layout();return 0;
 case WM_DPICHANGED:ui::changeDpi(w,a,b);ui::symbolSize(ui::brandControl,28);layout();return 0;
 case WM_SETTINGCHANGE:if(!ui::settingsChanged(a,b))return 0;[[fallthrough]];case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:ui::changeDpi(w,MAKELONG(ui::dpi,ui::dpi),0);layout();return 0;
 case WM_GETMINMAXINFO:{auto info=reinterpret_cast<MINMAXINFO*>(b);info->ptMinTrackSize={ui::d(720),ui::d(620)};return 0;}
 case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:return ui::color(reinterpret_cast<HDC>(a),reinterpret_cast<HWND>(b));
 case WM_DRAWITEM:{auto item=reinterpret_cast<DRAWITEMSTRUCT*>(b);const auto id=static_cast<int>(item->CtlID);
  if(id==idSummary){ui::buffered(item,[](DRAWITEMSTRUCT* q){drawSummary(q->hDC,q->rcItem);});return TRUE;}if(id==idBanner){ui::buffered(item,[](DRAWITEMSTRUCT* q){drawBanner(q->hDC,q->rcItem);});return TRUE;}
  if(id==idDetail){ui::buffered(item,[](DRAWITEMSTRUCT* q){drawDetail(q->hDC,q->rcItem);});return TRUE;}
  if(ui::drawButton(b))return TRUE;break;}
 case WM_NOTIFY:{auto header=reinterpret_cast<NMHDR*>(b);
  if(header->hwndFrom==app.suggested&&(header->code==NM_CLICK||header->code==NM_RETURN)){
   if(app.preview)return 0;
   const auto* tool=suggestedRoute(reinterpret_cast<NMLINK*>(b)->item.szID);
   if(tool){
    const auto path=suggestedPath(*tool);
    std::wstring args=tool->args?tool->args:L"";
    if(const auto* crash=selected()){
     if(wcscmp(tool->name,L"Drive Health")==0){
      const auto drive=tool_links::volume(std::wstring_view(crash->path).substr(0,2));
      if(drive)args=tool_links::encode(tool_links::Kind::Volume,drive);
     }else if(wcscmp(tool->name,L"WayNet")==0){
      args=tool_links::encode(tool_links::Kind::Network,tool_links::identity(crash->cause.driver));
     }
    }
    tool_links::open(w,path,args,tool->name);
   }
   return 0;
  }
  if(header->hwndFrom==app.crashes){
   if(header->code==NM_CUSTOMDRAW)return drawCrashRow(reinterpret_cast<NMLVCUSTOMDRAW*>(b));
   if(header->code==LVN_GETDISPINFOW){auto info=reinterpret_cast<NMLVDISPINFOW*>(b);const auto row=static_cast<std::size_t>(info->item.iItem);if(app.scan&&row<app.scan->crashes.size()&&(info->item.mask&LVIF_TEXT)&&info->item.pszText)wcsncpy_s(info->item.pszText,static_cast<std::size_t>(info->item.cchTextMax),crashCell(row,info->item.iSubItem).c_str(),_TRUNCATE);return 0;}
   if(header->code==LVN_ITEMCHANGED){const auto* changed=reinterpret_cast<NMLISTVIEW*>(b);if((changed->uNewState&LVIS_SELECTED)&&!(changed->uOldState&LVIS_SELECTED)){app.current=static_cast<std::size_t>(changed->iItem);showDrivers();}return 0;}
  }
  if(header->hwndFrom==app.drivers){
   if(header->code==NM_CUSTOMDRAW)return drawDriverRow(reinterpret_cast<NMLVCUSTOMDRAW*>(b));
   if(header->code==LVN_GETDISPINFOW){auto info=reinterpret_cast<NMLVDISPINFOW*>(b);const auto row=static_cast<std::size_t>(info->item.iItem);const auto* x=selected();if(x&&row<app.driverRows.size()&&(info->item.mask&LVIF_TEXT)&&info->item.pszText)wcsncpy_s(info->item.pszText,static_cast<std::size_t>(info->item.cchTextMax),driverCell(*x,row,info->item.iSubItem).c_str(),_TRUNCATE);return 0;}
  }
  break;}
 case WM_COMMAND:{
  const int id=LOWORD(a);
  if(id==idWindows&&HIWORD(a)==CBN_SELCHANGE){startScan();return 0;}
  if(HIWORD(a)!=BN_CLICKED)return 0;
  if(id==idRescan)startScan();else if(id==idSave)saveReport();else if(id==idCopy)copyDumps();else if(id==idClose)SendMessageW(w,WM_CLOSE,0,0);
  return 0;}
 case WM_TIMER:status();return 0;
 case WM_DESTROY:KillTimer(w,1);if(app.rows)ImageList_Destroy(app.rows);ui::clearCards(w);PostQuitMessage(0);return 0;
 }
 return DefWindowProcW(w,m,a,b);}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR command,int){
 app.dumpRoute=tool_links::route(tool_links::Kind::Dump);
 SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
 ui::awareness();INITCOMMONCONTROLSEX common{sizeof(common),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES|ICC_LINK_CLASS};InitCommonControlsEx(&common);
#ifdef WAYBSOD_PREVIEW
 app.preview=true;
 knowledgePreview=command&&!wcscmp(command,L"--fixture-knowledge");
#else
 (void)command;
#endif
 WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=windowProc;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));cls.lpszClassName=L"Waymark.WayBSOD";RegisterClassW(&cls);
 HWND w=CreateWindowExW(WS_EX_CONTROLPARENT,cls.lpszClassName,app.preview?L"Waymark - WayBSOD (preview, this user's rights)":L"Waymark - WayBSOD",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1180,800,nullptr,nullptr,instance,nullptr);
 if(!w)return 1;ui::initialSize(w,1180,800);ShowWindow(w,SW_SHOW);MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){if(!IsDialogMessageW(w,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}}return 0;
}
