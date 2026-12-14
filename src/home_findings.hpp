#pragma once
// Home's Findings card (0.9.9 step C): the current job's newest findings (problems first), the job switcher,
// Copy report / Save report and Clear history. Reports are saved only where the technician chooses.
#include "native_ui.hpp"
#include "job_findings.hpp"
#include "wayfix_undo.hpp"
#include "atomic_text_save.hpp"
#include <commdlg.h>
#include <array>
#include <atomic>
#include <functional>
#pragma comment(lib,"comdlg32.lib")

namespace home_findings {
struct Board {
 bool ready=false,session=false,unreadable=false,canPick=false;
 std::wstring job=job_findings::unassigned,name=L"No job";
 std::vector<job_findings::Finding> top;
 size_t total=0,unassigned=0; // unassigned: findings saved with no job, offered to a job's report by a tick
 std::vector<job_findings::Job> jobs;
 unsigned generation=0; // changes when it was read: a board read before a job change is stale
};
inline std::atomic<unsigned> changes{0}; // job changes and Clear history made on the UI thread
inline constexpr size_t rows=3,menuJobs=10;

// Read on Home's status worker, and again on the UI thread after a job change (a few small files).
inline void collect(Board& b){
 b.generation=changes;
 const auto store=job_findings::Store::open();
 b.session=store.sessionOnly();
 b.canPick=!waymark_local::settingsFile().empty();
 b.job=job_findings::currentJob();
 b.jobs=store.jobs();
 b.name=L"No job";
 if(b.job!=job_findings::unassigned){
  b.name=L"Current job";
  for(const auto& j:b.jobs)if(j.id==b.job)b.name=job_findings::jobName(j);
 }
 if(b.jobs.size()>menuJobs)b.jobs.resize(menuJobs);
 auto loaded=store.load(b.job);
 b.unreadable=loaded.unreadable||loaded.skipped||loaded.newer;
 b.total=loaded.findings.size();
 b.top=job_findings::top(std::move(loaded.findings),rows);
 b.unassigned=b.job==job_findings::unassigned?0:store.load(job_findings::unassigned).findings.size();
 b.ready=true;
}
inline bool tickShown(const Board& b){return b.ready&&b.job!=job_findings::unassigned&&b.unassigned>0;}
inline std::wstring state(const Board& b){
 if(!b.ready)return L"Loading findings...";
 if(b.unreadable)return L"Some saved findings could not be read.";
 if(!b.top.empty())return {};
 return b.job==job_findings::unassigned?L"No findings yet. Tools save their results here; start a job to keep them together.":
                                       L"No findings yet for this job. Tools save their results here.";
}
inline int tone(const job_findings::Finding& f){return f.severity==L"problem"?3:f.severity==L"warning"?2:1;}

enum : int {CardId=640,JobId,CopyId,SaveId,ClearId,TickId,LabelId,StartId,CancelId,RowId=650};
struct Controls {HWND card=nullptr,job=nullptr,copy=nullptr,save=nullptr,clear=nullptr,tick=nullptr,label=nullptr,start=nullptr,cancel=nullptr;std::array<HWND,rows> row{};bool naming=false;};
inline Controls c;

// Creation order is tab order: job, report buttons, Clear history, the rows, then the tick. The card's own background
// is created last, so it sits under its controls (as Home's Recent card does).
inline void create(HWND w){
 c.job=ui::glyphButton(w,L"Job: No job",JobId,0xE70D);
 c.label=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,0,0,1,1,w,(HMENU)(INT_PTR)LabelId,nullptr,nullptr);
 ui::field(c.label);SendMessageW(c.label,EM_SETLIMITTEXT,job_findings::labelChars,0);ui::cue(c.label,L"Job label, such as a ticket number (optional)");
 c.start=ui::button(w,L"Start job",StartId,true);c.cancel=ui::button(w,L"Cancel",CancelId);
 c.copy=ui::button(w,L"Copy report",CopyId);c.save=ui::button(w,L"Save report...",SaveId);c.clear=ui::button(w,L"Clear history",ClearId);
 for(size_t i=0;i<rows;++i)c.row[i]=CreateWindowW(L"BUTTON",L"",WS_CHILD|WS_TABSTOP|BS_OWNERDRAW|BS_NOTIFY,0,0,1,1,w,(HMENU)(INT_PTR)(RowId+int(i)),nullptr,nullptr);
 c.tick=CreateWindowW(L"BUTTON",L"",WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,1,1,w,(HMENU)(INT_PTR)TickId,nullptr,nullptr);ui::toggle(c.tick);
 c.card=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW,0,0,1,1,w,(HMENU)(INT_PTR)CardId,nullptr,nullptr);
}
inline void fonts(){for(HWND h:{c.job,c.label,c.start,c.cancel,c.copy,c.save,c.clear,c.tick})SendMessageW(h,WM_SETFONT,WPARAM(ui::body),TRUE);}
// Labels and visibility follow the board; Home calls this before laying out.
inline void sync(const Board& b){
 SetWindowTextW(c.job,(L"Job: "+b.name).c_str());
 SetWindowTextW(c.tick,(L"Include "+std::to_wstring(b.unassigned)+(b.unassigned==1?L" unassigned finding in reports":L" unassigned findings in reports")).c_str());
 for(size_t i=0;i<rows;++i){
  const bool shown=i<b.top.size();
  if(shown)SetWindowTextW(c.row[i],(b.top[i].tool+L": "+b.top[i].summary).c_str());
  ShowWindow(c.row[i],shown?SW_SHOWNA:SW_HIDE);
 }
 for(HWND h:{c.job,c.copy,c.save,c.clear})ShowWindow(h,c.naming?SW_HIDE:SW_SHOWNA);
 for(HWND h:{c.label,c.start,c.cancel})ShowWindow(h,c.naming?SW_SHOWNA:SW_HIDE);
 ShowWindow(c.tick,tickShown(b)?SW_SHOWNA:SW_HIDE);
 ShowWindow(c.card,SW_SHOWNA);InvalidateRect(c.card,nullptr,FALSE);
}
inline void hide(){for(HWND h:{c.card,c.job,c.label,c.start,c.cancel,c.copy,c.save,c.clear,c.tick})ShowWindow(h,SW_HIDE);for(HWND h:c.row)ShowWindow(h,SW_HIDE);}
// Card height in DIPs: a header line (two when narrow), the rows or one state line, and the tick line.
inline bool narrow(int width){return width<720;}
inline int rowHeight(bool twoLines){return twoLines?62:32;}
inline int height(const Board& b,int width){
 return 56+(narrow(width)?40:0)+int(std::max<size_t>(1,b.top.size()))*(b.top.empty()?32:rowHeight(narrow(width)))+(b.unreadable&&!b.top.empty()?22:0)+(tickShown(b)?34:0)+10;
}
// place(control,x,y,w,h) in page DIPs, inside the card box Home drew.
template<class Place> void layout(const layout::Box& box,const Board& b,Place place){
 const int inner=box.x+16,right=box.x+box.w-16;
 place(c.card,box.x+1,box.y+8,box.w-2,box.h-16);
 int actions=right;
 int top=box.y+8,line=box.y+8;
 for(HWND h:{c.clear,c.save,c.copy}){const int w=ui::fitButton(h);actions-=w;place(h,actions,top,w,32);actions-=8;}
 const bool twoLines=narrow(box.w+48);
 const int jobX=twoLines?inner-8:inner+96;
 if(twoLines)line+=40;
 const int jobRoom=(twoLines?right:actions-8)-jobX;
 place(c.job,jobX,line,std::max(80,std::min(ui::fitButton(c.job),jobRoom)),32);
 const int startW=ui::fitButton(c.start),cancelW=ui::fitButton(c.cancel);
 place(c.cancel,right-cancelW,top,cancelW,32);place(c.start,right-cancelW-8-startW,top,startW,32);
 place(c.label,inner+96,top+2,std::max(120,right-cancelW-startW-24-inner-96),28);
 int y=line+52+(b.unreadable&&!b.top.empty()?22:0);
 for(size_t i=0;i<rows;++i){place(c.row[i],inner-8,y,right-inner+16,rowHeight(twoLines)-2);if(i<b.top.size())y+=rowHeight(twoLines);}
 if(b.top.empty())y+=32;
 place(c.tick,inner,y+2,right-inner,28);
}
// The card's own paint: the title, and the state line when there is no finding to show.
inline void drawCard(DRAWITEMSTRUCT* item,const Board& b){
 const RECT r=item->rcItem;const HDC dc=item->hDC;
 HBRUSH back=CreateSolidBrush(ui::white);FillRect(dc,&r,back);DeleteObject(back);SetBkMode(dc,TRANSPARENT);
 auto old=SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);
 RECT head{r.left+ui::d(15),r.top,r.left+ui::d(110),r.top+ui::d(32)};
 DrawTextW(dc,L"Findings",-1,&head,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
 const int lineTop=r.top+(narrow(MulDiv(r.right-r.left,96,int(ui::dpi))+48)?ui::d(40):0);
 SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);
 const std::wstring note=b.session?L"Session only: kept until restart":b.ready&&b.total>b.top.size()?std::to_wstring(b.total)+L" findings in this job":L"";
 RECT sub{r.left+ui::d(15),lineTop+ui::d(32),r.right-ui::d(15),lineTop+ui::d(48)};
 if(!note.empty())DrawTextW(dc,note.c_str(),-1,&sub,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
 if(const auto text=state(b);!text.empty()){
  RECT body{r.left+ui::d(15),lineTop+ui::d(52),r.right-ui::d(15),lineTop+ui::d(b.top.empty()?82:72)};
  SelectObject(dc,ui::body);SetTextColor(dc,ui::muted);
  DrawTextW(dc,text.c_str(),-1,&body,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
 }
 SelectObject(dc,old);
}
// One finding: a tone bar, the tool, the summary and the time. Focus and press get the light row fill.
inline void drawRow(DRAWITEMSTRUCT* item,const job_findings::Finding& f){
 const RECT r=item->rcItem;const HDC dc=item->hDC;
 const bool lit=(item->itemState&(ODS_FOCUS|ODS_SELECTED))!=0;
 HBRUSH back=CreateSolidBrush(lit?RGB(240,244,248):ui::white);FillRect(dc,&r,back);DeleteObject(back);SetBkMode(dc,TRANSPARENT);
 COLORREF tint{},strong{};ui::tone(tone(f),tint,strong);
 RECT bar{r.left+ui::d(8),r.top+ui::d(6),r.left+ui::d(11),r.bottom-ui::d(6)};HBRUSH mark=CreateSolidBrush(strong);FillRect(dc,&bar,mark);DeleteObject(mark);
 auto old=SelectObject(dc,ui::strong);SetTextColor(dc,ui::ink);
 const bool twoLines=r.bottom-r.top>=ui::d(54);
 const int timeW=ui::d(120),titleBottom=twoLines?r.top+ui::d(23):r.bottom;
 RECT tool{r.left+ui::d(20),r.top,twoLines?r.right-timeW-ui::d(16):r.left+ui::d(130),titleBottom};DrawTextW(dc,f.tool.c_str(),-1,&tool,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
 RECT when{r.right-ui::d(8)-timeW,r.top,r.right-ui::d(8),titleBottom};SelectObject(dc,ui::captionFont);SetTextColor(dc,ui::muted);
 const auto time=job_findings::when(f.timeMs);DrawTextW(dc,time.c_str(),-1,&when,DT_RIGHT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
 RECT text=twoLines?RECT{tool.left,titleBottom,r.right-ui::d(12),r.bottom-ui::d(3)}:
  RECT{tool.right+ui::d(8),r.top,when.left-ui::d(12),r.bottom};SelectObject(dc,ui::body);SetTextColor(dc,ui::ink);
 DrawTextW(dc,f.summary.c_str(),-1,&text,DT_LEFT|DT_NOPREFIX|DT_END_ELLIPSIS|
  (twoLines?DT_WORDBREAK|DT_EDITCONTROL:DT_VCENTER|DT_SINGLELINE));
 if(item->itemState&ODS_FOCUS){RECT focus=r;InflateRect(&focus,-ui::d(2),-ui::d(2));DrawFocusRect(dc,&focus);}
 SelectObject(dc,old);
}
inline bool draw(DRAWITEMSTRUCT* item,const Board& b){
 if(item->hwndItem==c.card){ui::buffered(item,[&b](DRAWITEMSTRUCT* d){drawCard(d,b);});return true;}
 for(size_t i=0;i<rows;++i)if(item->hwndItem==c.row[i]){
  if(i<b.top.size())ui::buffered(item,[&b,i](DRAWITEMSTRUCT* d){drawRow(d,b.top[i]);});
  return true;
 }
 return false;
}

// The report from one snapshot of the selected job, plus the unassigned findings only when ticked.
inline std::wstring report(const Board& b,bool includeUnassigned,bool* incomplete=nullptr){
 const auto store=job_findings::Store::open();
 job_findings::Job job;
 if(b.job!=job_findings::unassigned){
  job.id=b.job;
  for(const auto& j:store.jobs())if(j.id==b.job)job=j;
 }
 auto own=store.load(b.job);
 const auto extra=includeUnassigned&&!job.id.empty()?store.load(job_findings::unassigned):job_findings::Loaded{};
 const auto skipped=own.skipped+extra.skipped,newer=own.newer+extra.newer;
 const unsigned unreadable=unsigned(own.unreadable)+unsigned(extra.unreadable);
 const bool partial=skipped||newer||unreadable;
 if(incomplete)*incomplete=partial;
 auto text=job_findings::reportText(job,std::move(own.findings),extra.findings,WAYMARK_VERSION_TEXT,job_findings::detail::nowMs());
 if(partial){
  text+=L"\r\nIncomplete report. Skipped records: "+std::to_wstring(skipped)+L" unreadable or damaged, "+
        std::to_wstring(newer)+L" newer schema.\r\n";
  if(unreadable)text+=L"Job folders that could not be fully read: "+std::to_wstring(unreadable)+L".\r\n";
 }
 return text;
}
inline bool copy(HWND w,const std::wstring& text){
 bool open=false;for(int i=0;i<20&&!(open=OpenClipboard(w)!=FALSE);++i)Sleep(25);
 if(!open)return false;
 bool ok=false;
 if(EmptyClipboard()){
  const SIZE_T bytes=(text.size()+1)*sizeof(wchar_t);
  if(HGLOBAL g=GlobalAlloc(GMEM_MOVEABLE,bytes)){
   if(void* to=GlobalLock(g)){memcpy(to,text.c_str(),bytes);GlobalUnlock(g);ok=SetClipboardData(CF_UNICODETEXT,g)!=nullptr;}
   if(!ok)GlobalFree(g);
  }
 }
 CloseClipboard();
 return ok;
}
// Hooks Home fills in: say (the notice line), confirm (a task dialog) and opened (a finding's tool).
struct Host {
 HWND window=nullptr;bool preview=false;
 std::function<void(const std::wstring&)> say;
 std::function<bool(const wchar_t* instruction,const wchar_t* content,const wchar_t* action)> confirm;
 std::function<void(const std::wstring& tool)> open;
 std::function<void()> changed; // the board was read again: Home syncs and lays out
};
inline void reload(Board& b,const Host& host){++changes;collect(b);host.changed();}
// Home's status worker read its board before a job change on the UI thread: keep the newer one.
inline void arrived(Board& incoming,const Board& shown){if(incoming.generation!=changes)incoming=shown;}
inline void pickJob(Board& b,const Host& host){
 RECT r{};GetWindowRect(c.job,&r);
 HMENU menu=CreatePopupMenu();
 AppendMenuW(menu,MF_STRING,1,L"New job...");
 if(!b.jobs.empty())AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
 for(size_t i=0;i<b.jobs.size();++i)
  AppendMenuW(menu,MF_STRING|(b.jobs[i].id==b.job?MF_CHECKED:0),UINT(100+i),job_findings::jobName(b.jobs[i]).c_str());
 AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
 AppendMenuW(menu,MF_STRING|(b.job==job_findings::unassigned?MF_CHECKED:0),2,L"No job");
 const UINT pick=UINT(TrackPopupMenu(menu,TPM_LEFTALIGN|TPM_TOPALIGN|TPM_RETURNCMD|TPM_RIGHTBUTTON,r.left,r.bottom+ui::d(4),0,host.window,nullptr));
 DestroyMenu(menu);
 if(!pick)return;
 if(host.preview){host.say(L"Preview: no job was changed.");return;}
 if(!b.canPick){host.say(L"Jobs need this PC's Local AppData folder, which Waymark cannot use here.");return;}
 if(pick==1){c.naming=true;SetWindowTextW(c.label,L"");host.changed();SetFocus(c.label);return;}
 const auto id=pick==2?std::wstring(job_findings::unassigned):pick>=100&&pick-100<b.jobs.size()?b.jobs[pick-100].id:std::wstring();
 if(id.empty())return;
 if(!job_findings::setCurrentJob(id)){host.say(L"The job could not be changed: settings.ini could not be written.");return;}
 reload(b,host);
}
inline void startJob(Board& b,const Host& host){
 wchar_t text[job_findings::labelChars+1]{};GetWindowTextW(c.label,text,int(std::size(text)));
 const auto job=job_findings::Store::open().newJob(text);
 if(job.id.empty()||!job_findings::setCurrentJob(job.id)){host.say(L"The job could not be started: Waymark could not write to its Local AppData folder.");return;}
 c.naming=false;
 reload(b,host);
 SetFocus(c.job);
}
inline bool prepareReport(const Board& b,const Host& host,const wchar_t* action,std::wstring& text){
 bool incomplete=false;
 text=report(b,IsWindowVisible(c.tick)&&SendMessageW(c.tick,BM_GETCHECK,0,0)==BST_CHECKED,&incomplete);
 return !incomplete||host.confirm(L"Export an incomplete job report?",
  L"Some findings could not be read. The report lists the skipped records.",action);
}
inline void saveReport(const Board& b,const Host& host){
 if(host.preview){host.say(L"Preview: no report was saved.");return;}
 std::wstring text;
 if(!prepareReport(b,host,L"Save incomplete report",text))return;
 wchar_t path[32768]{};wcscpy_s(path,job_findings::reportFileName(job_findings::detail::nowMs()).c_str());
 OPENFILENAMEW o{sizeof(o)};o.hwndOwner=host.window;o.lpstrFile=path;o.nMaxFile=32768;o.lpstrFilter=L"Text report (*.txt)\0*.txt\0\0";o.lpstrDefExt=L"txt";
 o.Flags=OFN_EXPLORER|OFN_PATHMUSTEXIST|OFN_OVERWRITEPROMPT|OFN_NOCHANGEDIR;
 if(!GetSaveFileNameW(&o))return;
 if(atomic_text_save::save(path,text))host.say(L"Job report saved.");
 else host.say(L"The job report could not be saved (Windows error "+std::to_wstring(GetLastError())+L"). Choose another folder or drive.");
}
inline void clearHistory(Board& b,const Host& host){
 if(host.preview){host.say(L"Preview: no history was cleared.");return;}
 if(!host.confirm(L"Clear all saved findings?",L"Every job and every finding Waymark saved on this PC is removed, and WayFix can no longer undo its earlier runs. Reports and job logs you saved are kept.",L"Clear history"))return;
 const bool undo=wayfix_undo::Store::open().clear(); // decision 1 (11 Dec): Clear history removes the saved WayFix runs too
 const bool cleared=job_findings::Store::open().clear()&&undo;
 job_findings::setCurrentJob(job_findings::unassigned);
 reload(b,host);
 host.say(cleared?L"Findings history cleared.":L"Some saved findings could not be removed. Close the tools and try again.");
}
inline void showFinding(const job_findings::Finding& finding,const Host& host){
 constexpr int openTool=100;
 // The background refresh can replace the board while the dialog is open.
 const auto tool=finding.tool,summary=finding.summary;
 const auto action=L"Open "+tool;
 const TASKDIALOG_BUTTON buttons[]={{openTool,action.c_str()},{IDCANCEL,L"Close"}};
 TASKDIALOGCONFIG dialog{};dialog.cbSize=sizeof(dialog);dialog.hwndParent=host.window;
 dialog.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;
 dialog.pszWindowTitle=L"Finding";dialog.pszMainInstruction=tool.c_str();dialog.pszContent=summary.c_str();
 dialog.pButtons=buttons;dialog.cButtons=UINT(std::size(buttons));dialog.nDefaultButton=IDCANCEL;
 int pressed=IDCANCEL;
 if(SUCCEEDED(ui::taskDialog(&dialog,&pressed,nullptr,nullptr))&&pressed==openTool)host.open(tool);
}
// True when the command was the card's.
inline bool command(WORD id,WORD code,Board& b,const Host& host){
 if(id<CardId||id>=RowId+int(rows))return false;
 if(code!=BN_CLICKED)return true;
 switch(id){
 case JobId:pickJob(b,host);break;
 case StartId:startJob(b,host);break;
 case CancelId:c.naming=false;host.changed();SetFocus(c.job);break;
 case CopyId:{
  if(host.preview){host.say(L"Preview: no report was copied.");break;}
  std::wstring text;
  if(prepareReport(b,host,L"Copy incomplete report",text))
   host.say(copy(host.window,text)?L"Job report copied.":L"The clipboard is busy. Try again.");
  break;}
 case SaveId:saveReport(b,host);break;
 case ClearId:clearHistory(b,host);break;
 default:if(id>=RowId&&size_t(id-RowId)<b.top.size())showFinding(b.top[size_t(id-RowId)],host);
 }
 return true;
}
}
