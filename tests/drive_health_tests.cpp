#define UNICODE
#define _UNICODE
#include "../src/drive_health_ui.hpp"
#include "../src/tool_links.hpp"
#include <array>
#include <atomic>
#include <iostream>
using namespace drive_health;
namespace {
int checks=0;
void check(bool b,const char*why){++checks;if(!b){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
// NVMe health log fixture: byte offsets as in the NVMe base specification (log page 02h).
std::array<BYTE,512> health(BYTE critical,int kelvin,BYTE spare,BYTE limit,BYTE used,uint64_t hours,uint64_t media){std::array<BYTE,512> l{};l[0]=critical;l[1]=BYTE(kelvin);l[2]=BYTE(kelvin>>8);l[3]=spare;l[4]=limit;l[5]=used;
 for(int i=0;i<8;++i){l[128+i]=BYTE(hours>>(8*i));l[160+i]=BYTE(media>>(8*i));}return l;}
// ATA SMART data and threshold blocks: 30 entries of 12 bytes from offset 2.
struct Smart {BYTE a[512]{},t[512]{};int n=0;
 Smart& attr(BYTE id,BYTE flags,BYTE current,BYTE worst,uint32_t raw){BYTE*e=a+2+n*12;e[0]=id;e[1]=flags;e[3]=current;e[4]=worst;memcpy(e+5,&raw,4);t[2+n*12]=id;++n;return *this;}
 Smart& thr(BYTE id,BYTE limit){for(int i=0;i<30;++i)if(t[2+i*12]==id)t[3+i*12]=limit;return *this;}};
Smart clean(BYTE celsius=41){Smart s;s.attr(1,1,100,100,0).thr(1,6).attr(5,1,100,100,0).thr(5,10).attr(9,0,99,99,12345).attr(194,0,59,40,celsius).attr(197,0,100,100,0).attr(198,0,100,100,0);return s;}
// Device Statistics log 04h, 8 pages; page 07h qword 8 is the Percentage Used Endurance Indicator.
std::array<BYTE,4096> statistics(BYTE used,bool valid){std::array<BYTE,4096> l{};BYTE*p=l.data()+7*512;p[2]=7;p[8]=used;p[15]=valid?0xC0:0x80;return l;}
void nvmeTests(){
 auto l=health(0,314,100,10,3,12345,0);auto v=judgeNvme(l.data());
 check(v.level==0&&v.celsius==41&&v.used==3&&v.hours==12345&&v.spare==100&&v.spareThreshold==10&&v.critical==0&&v.mediaErrors==0,"healthy NVMe: every field read from its offset");
 check(v.text==L"Health: Good (3% used)"&&v.reason==L"The drive reports no problems.","healthy NVMe wording");
 check(judgeNvme(health(0,314,100,10,92,1,0).data()).level==1,"92% used is Watch");
 v=judgeNvme(health(0,314,100,10,100,1,0).data());check(v.level==2&&v.text==L"Health: Replace (100% used)","rated endurance used up is Replace");
 check(judgeNvme(health(2,350,100,10,3,1,0).data()).level==1,"temperature warning (bit 1) alone is Watch");
 v=judgeNvme(health(4,314,100,10,3,1,0).data());check(v.level==2&&v.reason.find(L"reliability")!=std::wstring::npos,"reliability degraded (bit 2) is Replace");
 for(BYTE bit:{BYTE(1),BYTE(8),BYTE(16),BYTE(32)})check(judgeNvme(health(bit,314,100,10,3,1,0).data()).level==2,"critical warning bits 0,3,4,5 are Replace");
 v=judgeNvme(health(0,314,5,10,3,1,0).data());check(v.level==2&&v.reason.find(L"5% of 10%")!=std::wstring::npos,"spare below threshold is Replace");
 l=health(0,314,100,10,3,1,0);l[144]=4;l[176]=7;v=judgeNvme(l.data());
 check(v.unsafeShutdowns==4&&v.errorEntries==7&&v.level==0,"NVMe log counters are read without changing the verdict");
 v=judgeNvme(health(0,314,100,10,3,1,3).data());check(v.level==1&&v.mediaErrors==3&&v.reason==L"3 media errors recorded.","media errors are Watch");
 l=health(0,0,100,10,3,1,0);l[175]=1;v=judgeNvme(l.data());check(v.celsius==-1&&v.mediaErrors==LLONG_MAX&&v.level==1,"no temperature reads Not reported; a 16-byte counter saturates");
 v=judgeNvme(health(6,314,100,10,95,1,0).data());check(v.level==2&&v.reason.find(L"temperature")==std::wstring::npos,"only the most severe findings make the reason");}
void ataTests(){
 auto s=clean();auto v=judgeAta(1,s.a,s.t);check(v.level==0&&v.celsius==41&&v.hours==12345&&v.reallocated==0&&v.pending==0&&v.uncorrectable==0&&v.used==-1,"clean ATA drive is Good with temperature and hours");
 check(v.text==L"Health: Good","no wear reported means no percentage in the short text");
 s=clean();memcpy(s.a+2+12+5,"\x08\0\0\0",4);v=judgeAta(1,s.a,s.t);check(v.level==1&&v.reallocated==8,"8 reallocated sectors is Watch");
 s=clean();s.a[2+4*12+5]=1;check(judgeAta(1,s.a,s.t).level==2,"a pending sector is Replace");
 s=clean();s.a[2+5*12+5]=2;v=judgeAta(1,s.a,s.t);check(v.level==2&&v.uncorrectable==2,"uncorrectable sectors are Replace");
 s=clean();s.a[2+3]=6;v=judgeAta(1,s.a,s.t);check(v.level==2&&v.reason.find(L"pre-failure")!=std::wstring::npos,"pre-failure attribute at threshold is Replace");
 s=clean();s.attr(195,0,10,10,0).thr(195,10);v=judgeAta(1,s.a,s.t);check(v.level==1&&v.reason.find(L"old-age")!=std::wstring::npos,"old-age attribute at threshold is Watch");
 s=clean();s.a[2+4]=6;v=judgeAta(1,s.a,s.t);check(v.level==1&&v.reason.find(L"in the past")!=std::wstring::npos,"worst at threshold is Watch");
 s=clean();s.attr(3,1,0xFE,0xFE,0).thr(3,0xFE);check(judgeAta(1,s.a,s.t).level==0,"FEh values and thresholds are not compared");
 s=clean();check(judgeAta(0,s.a,s.t).level==2,"SMART status threshold exceeded is Replace even with clean attributes");
 check(judgeAta(-1).level==-1&&judgeAta(-1).text.empty(),"no status and no attributes is not available");
 {BYTE zeros[512]{};check(judgeAta(-1,zeros,zeros).level==-1&&judgeAta(-1,zeros,zeros).text.empty(),"an all-zero attribute table (a driver that sent no SMART data) is not available, never Good");check(judgeAta(1,zeros,zeros).level==0&&judgeAta(0,zeros,zeros).level==2,"the SMART status still answers beside an empty table");}
 check(judgeAta(1).level==0&&judgeAta(0).level==2,"status alone still answers");
 s=clean();v=judgeAta(-1,s.a);check(v.level==-1&&v.celsius==41&&v.hours==12345,"attributes without a SMART status keep measurements with an unavailable verdict");
 const Drive partial{L"Disk 1",L"SSD",L"",L"SATA",L"",L"",v};
 check(driveBlock(partial).find(L"12,345")!=std::wstring::npos&&drive_health_ui::cardHeight(680,partial)>drive_health_ui::cardHeight(680,Drive{}),"the report and card retain available figures");
 s.a[2+12+5]=8;check(judgeAta(-1,s.a).level==1,"observed reallocation still yields Watch without a SMART status");
 s.a[2+4*12+5]=1;check(judgeAta(-1,s.a).level==2,"observed pending sectors still yield Replace without a SMART status");
 s=clean(58);check(judgeAta(1,s.a,s.t).level==0,"58 C is Good");s=clean(61);v=judgeAta(1,s.a,s.t);check(v.level==1&&v.reason==L"Running hot: 61 °C."&&ascii(v.reason)==L"Running hot: 61 C.","61 C is Watch; the card says °C, the report C");
 check(std::wstring(noAnswerFor(L"SD"))==noCardHealth&&std::wstring(noAnswerFor(L"MMC"))==noCardHealth&&std::wstring(noAnswerFor(L"USB"))==noAnswer,"SD and MMC cards get their own reason");
 s=clean();s.attr(190,0,60,50,45);v=judgeAta(1,s.a,s.t);check(v.celsius==41,"attribute 194 wins over 190");
 Smart only;only.attr(190,0,60,50,45);check(judgeAta(1,only.a,only.t).celsius==45,"attribute 190 when 194 is absent");
 s=clean();auto stats=statistics(95,true);v=judgeAta(1,s.a,s.t,stats.data());check(v.used==95&&v.level==1&&v.text==L"Health: Watch (95% used)","Device Statistics wear 95% is Watch");
 check(judgeAta(-1,nullptr,nullptr,stats.data()).level==1,"wear evidence can yield Watch with Device Statistics alone");
 stats=statistics(95,false);v=judgeAta(1,s.a,s.t,stats.data());check(v.used==-1&&v.level==0,"wear without the valid bit is ignored");
 const Drive d{L"Disk 1",L"SSD",L"",L"SATA",L"",L"",v};check(drive_health::stats(d)[2].value==L"Not reported","missing wear shows Not reported");
 check(drive_health::stats(d)[0].value==L"41 C"&&drive_health::stats(d,true)[0].value==L"41 \u00B0C"&&drive_health::stats(d)[1].value==L"12,345"&&drive_health::grouped(999)==L"999"&&drive_health::grouped(1000)==L"1,000"&&drive_health::grouped(1234567)==L"1,234,567","the card shows the degree sign, the report keeps C; hours are grouped");}
Verdict missing(){Verdict v;v.reason=noAnswer;return v;}
std::vector<Drive> fixture(){
 auto watch=clean();watch.a[2+12+5]=8;auto wear=statistics(12,true);auto failing=clean(38);failing.a[2+4*12+5]=16;
 return {{L"Disk 0",L"Samsung SSD 980 PRO 1TB",L"S5GXNX0T123456",L"NVMe",L"1.0 TB",L"C:\\",judgeNvme(health(0,314,100,10,3,12345,0).data())},
  {L"Disk 1",L"Crucial MX500 500GB",L"2023E6A1B2C3",L"SATA",L"500.1 GB",L"D:\\",judgeAta(1,watch.a,watch.t,wear.data())},
  {L"Disk 2",L"WDC WD10EZEX-08WN4A0",L"WD-WCC6Y1234567",L"SATA",L"1.0 TB",L"E:\\",judgeAta(1,failing.a,failing.t)},
  {L"Disk 3",L"SanDisk Ultra USB 3.0 \u00E9",L"4C530001",L"USB",L"64.0 GB",L"F:\\",missing()}};}
void reportTests(){
 auto drives=fixture();
 drives.front().mounts=LR"(C:)" LR"(\Users\Smith, Alice\volume)";
 const auto shared=reportText(drives,true,L"2026-11-13 10:00");
 check(shared.find(L"Computer:")==shared.npos&&shared.find(L"S5GXNX0T123456")==shared.npos&&
       shared.find(L"...3456")!=shared.npos&&shared.find(L"Smith, Alice")==shared.npos,"default reports omit host and mounts and show partial serials");
 check(drive_health_ui::reportFilename({2026,11,0,13,0,0,0,0})==L"Waymark-drive-health-20261113.txt","report filename uses the date");
 const auto text=reportText(fixture(),true,L"2026-11-13 10:00");size_t start=0;
 for(size_t i=0;i<text.size();++i){const wchar_t c=text[i];check(c<127&&c!=L'\t'&&(c>=32||c==L'\r'||c==L'\n'),"report is plain ASCII without tabs");if(c==L'\n'){check(i&&text[i-1]==L'\r',"report lines end in CRLF");check(i-1-start<=80,"report lines fit 80 columns");start=i+1;}}
 check(start==text.size(),"report ends with a line break");
 for(const wchar_t*line:{L"Waymark Drive Health\r\n",L"  Date:               2026-11-13 10:00\r\n",L"  Administrator:      yes\r\n",
   L"\r\nDisk 0  Samsung SSD 980 PRO 1TB\r\n  Verdict:            Good\r\n  Why:                The drive reports no problems.\r\n  Bus:                NVMe\r\n  Size:               1.0 TB\r\n  Serial:             ...3456\r\n  Temperature:        41 C\r\n  Power-on hours:     12,345\r\n  Wear:               3% used\r\n  Critical warning:   None\r\n  Media errors:       0\r\n  Spare / threshold:  100% / 10%\r\n",
   L"  Verdict:            Watch\r\n  Why:                8 sectors have been remapped (attribute 5).\r\n",L"  Reallocated:        8\r\n  Pending:            0\r\n  Uncorrectable:      0\r\n",
   L"  Verdict:            Replace\r\n  Why:                16 sectors are waiting to be remapped (attribute 197).\r\n",
   L"\r\nDisk 3  SanDisk Ultra USB 3.0 ?\r\n  Verdict:            Not available\r\n  Why:                The drive or its adapter did not return health data (USB\r\n                      adapters and RAID/RST often block it).\r\n  Bus:                USB\r\n  Size:               64.0 GB\r\n  Serial:             ...0001\r\n"})
  check(text.find(line)!=std::wstring::npos,"report has the exact lines for each drive");
 check(text.find(L"Disk 3")<text.size()&&text.substr(text.find(L"Disk 3")).find(L"Temperature")==std::wstring::npos,"a drive without health data lists no figures");
 {const auto empty=reportText({},false,L"x");check(empty.find(L"  Administrator:      no\r\n")!=std::wstring::npos&&empty.size()>19&&empty.compare(empty.size()-19,19,L"\r\nNo disks found.\r\n")==0,"empty report says so");}}
std::vector<job_findings::Finding> saved;
void pump(){MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}}
template<class F> bool until(F f){for(int i=0;i<3000;++i){pump();if(f())return true;Sleep(1);}return false;}
std::wstring text(HWND h){std::wstring s(size_t(GetWindowTextLengthW(h))+1,L'\0');s.resize(size_t(GetWindowTextW(h,s.data(),int(s.size()))));return s;}
HRESULT WINAPI cancelClear(const TASKDIALOGCONFIG*,int* result,int*,BOOL*){*result=IDCANCEL;return S_OK;}
HRESULT WINAPI approveClear(const TASKDIALOGCONFIG*,int* result,int*,BOOL*){*result=IDYES;return S_OK;}
void findingTests(){
 using namespace drive_health_ui;
 auto d=fixture()[0];d.health=judgeNvme(health(0,317,98,10,15,4368,9).data());
 auto old=d;old.health=judgeNvme(health(0,311,100,10,12,4120,2).data());
 using namespace drive_health_history;
 auto t=now();
 compare(d,reading(old,t-day,1),reading(d,t,2));
 saved.clear();saveFindings({d});
 auto f=saved.at(0);
 auto reportOut=job_findings::reportText({},saved,{},L"test",0);
 for(auto value:{f.summary,reportOut,reportText({d},true,L"test")}){
  check(value.find(L"7 new media errors")!=value.npos&&value.find(L"248 more power-on hours")!=value.npos,"action and operating change");
  check(value.find(d.serial)==value.npos&&value.find(d.mounts)==value.npos,"private exports");
 }
 check(f.severity==L"warning"&&f.type==L"disk-health","same severity and type");
 d.since=L"Since yesterday";d.trend=L"Temperature +8 C";saveFindings({d});
 check(!f.id.empty()&&saved.back().id==f.id,"date and temperature do not affect key");
 d.newErrors=8;d.changes=L"8 new media errors";saveFindings({d});check(saved.back().id!=f.id,"new errors affect key");
 d.health.reason=L"Running hot: 80 C.";saveFindings({d});auto hot=saved.back().id;
 d.health.reason=L"Running hot: 81 C.";saveFindings({d});check(saved.back().id==hot,"hot reading key stable");
}
void windowTests(){
 using namespace drive_health_ui;std::atomic<bool> hold{false},inside{false};std::vector<Drive> drives=fixture();
 collect=[&]{inside=true;while(hold)Sleep(1);inside=false;return drives;};
 for(bool admin:{true,false}){elevated=admin?+[]{return true;}:+[]{return false;};State s;saved.clear();HWND w=create(GetModuleHandleW(nullptr),s);check(w!=nullptr,"Drive Health window opens");
  check(!IsWindowEnabled(s.copy)&&!IsWindowEnabled(s.save),"nothing to copy or save before the first read");check(until([&]{return s.read;}),"the first read runs on open");
  {size_t judged=0;for(const auto& d:drives)judged+=d.health.level>=0;check(saved.size()==judged,"one finding per drive with a verdict");
   for(size_t i=0,k=0;i<drives.size();++i){if(drives[i].health.level<0)continue;const auto& f=saved[k++];
    check(f.tool==L"Drive Health"&&f.severity==job_findings::severityOf(drives[i].health.level)&&f.summary.find(drives[i].name)==0,"finding names the drive and its severity");
    check(drives[i].serial.empty()||f.summary.find(drives[i].serial)==std::wstring::npos,"no serial number in a finding");}}
  check(s.clear&&IsWindowEnabled(s.clear)&&text(s.subtitle).find(L"saved locally")!=std::wstring::npos,"clear and disclosure");
  check(text(s.cards.front()).find(admin?L"First health":L"Since ")!=std::wstring::npos,"accessible comparison");
  check(s.cards.size()==4,"one card per disk");for(size_t i=0;i<4;++i){const auto t=text(s.cards[i]);check((GetWindowLongW(s.cards[i],GWL_STYLE)&SS_TYPEMASK)==SS_OWNERDRAW&&t.find(std::wstring(L"Verdict:            ")+word(drives[i].health.level))!=std::wstring::npos,"each card names its verdict for Narrator");}
  check(admin?s.bannerLevel==3&&s.bannerText==L"Disk 2 should be replaced. Image it before any repair.":s.bannerLevel==2&&s.bannerText==L"Health needs administrator. Model, serial and size are shown.","banner names the most urgent finding");
  check(IsWindowEnabled(s.copy)&&IsWindowEnabled(s.save)&&IsWindowEnabled(s.refresh),"report buttons ready after the read");
  const auto& serial=drives.front().serial;
  check(SendMessageW(s.fullSerial,BM_GETCHECK,0,0)==BST_UNCHECKED&&report(s).find(serial)==std::wstring::npos,
        "Save and Copy payload defaults to a partial serial");
  SendMessageW(s.fullSerial,BM_SETCHECK,BST_CHECKED,0);
  check(report(s).find(serial)==std::wstring::npos,"the on-screen checkbox never changes the shared payload");
  SendMessageW(s.fullSerial,BM_SETCHECK,BST_UNCHECKED,0);
  HDC screen=GetDC(nullptr);HDC mem=CreateCompatibleDC(screen);HBITMAP bmp=CreateCompatibleBitmap(screen,1000,300);auto old=SelectObject(mem,bmp);
  for(size_t i=0;i<4;++i){DRAWITEMSTRUCT d{};d.CtlType=ODT_STATIC;d.CtlID=UINT(CardId+i);d.hwndItem=s.cards[i];d.hDC=mem;d.rcItem={0,0,ui::d(860),ui::d(172)};check(SendMessageW(w,WM_DRAWITEM,d.CtlID,LPARAM(&d))==TRUE,"every card draws");
   check(GetPixel(mem,ui::d(40),ui::d(120))==ui::white,"the card body is the card colour");}
  SelectObject(mem,old);DeleteObject(bmp);DeleteDC(mem);ReleaseDC(nullptr,screen);
  hold=true;SendMessageW(w,WM_COMMAND,MAKEWPARAM(RefreshId,BN_CLICKED),0);check(until([&]{return inside.load();}),"Refresh starts a read");check(!IsWindowEnabled(s.refresh)&&s.bannerText==L"Reading drives...","Refresh is disabled while the worker runs");
  SendMessageW(w,WM_COMMAND,MAKEWPARAM(RefreshId,BN_CLICKED),0);hold=false;check(until([&]{return IsWindowEnabled(s.refresh)!=FALSE;}),"Refresh returns when the read ends");check(!s.worker.joinable(),"worker joined after its result");
  if(admin){
   check(s.drives[0].changes.empty(),"refresh keeps first visit");
   SendMessageW(w,WM_TIMER,HotplugTimer,0);
   check(until([&]{return !s.worker.joinable();})&&s.drives[0].changes.empty(),"hotplug keeps first visit");
  }else{
   auto dialog=ui::taskDialog;
   ui::taskDialog=cancelClear;
   SendMessageW(w,WM_COMMAND,ClearId,0);
   check(!s.drives[0].changes.empty(),"cancel retains comparison");
   ui::taskDialog=approveClear;
   SendMessageW(w,WM_COMMAND,ClearId,0);
   check(s.drives[0].changes.empty()&&report(s).find(L"History cleared")!=std::wstring::npos,"confirmed clear resets export");
   ui::taskDialog=dialog;
  }
  RECT frame{0,0,ui::d(680),ui::d(440)};AdjustWindowRectEx(&frame,WS_OVERLAPPEDWINDOW|WS_VSCROLL,FALSE,0);SetWindowPos(w,nullptr,0,0,frame.right-frame.left,frame.bottom-frame.top,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
  RECT client{};GetClientRect(w,&client);for(size_t i=0;i<4;++i){RECT r{};GetWindowRect(s.cards[i],&r);MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&r),2);check(r.right>r.left&&r.left>=0&&r.right<=client.right&&r.bottom-r.top==ui::d(i==3?168:316),"680 x 440: cards fit across, figures in two rows, no figures without health data");}
  check(s.content>s.view,"680 x 440 scrolls");
  const auto top=[&](HWND control){RECT r{};GetWindowRect(control,&r);MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&r),2);return r.top;};
  const auto bannerTop=top(s.banner),optionTop=top(s.fullSerial);
  SendMessageW(w,WM_VSCROLL,SB_PAGEDOWN,0);
  check(s.scroll>0,"page down scrolls");
  check(std::abs(top(s.banner)-bannerTop+ui::d(s.scroll))<=1&&
        std::abs(top(s.fullSerial)-optionTop+ui::d(s.scroll))<=1,"banner and export option scroll with the page");
  check(key(w,VK_END)&&s.scroll==s.content-s.view&&key(w,VK_HOME)&&s.scroll==0&&key(w,VK_NEXT)&&s.scroll>0&&key(w,VK_PRIOR)&&s.scroll==0&&!key(w,VK_TAB),"PageUp, PageDown, Home and End scroll the page by keyboard");
  SendMessageW(w,WM_SETTINGCHANGE,0,0);check(IsWindow(w)&&ui::body&&s.cards.size()==4,"settings change survives");
  hold=true;SendMessageW(w,WM_COMMAND,MAKEWPARAM(RefreshId,BN_CLICKED),0);check(until([&]{return inside.load();}),"second read starts");SendMessageW(w,WM_CLOSE,0,0);check(IsWindow(w)&&!IsWindowVisible(w),"closing while reading hides and waits");
  hold=false;check(until([&]{return !IsWindow(w);}),"window closes when the read ends");check(!s.worker.joinable(),"no worker outlives the window");}
 auto one=[](int level,const wchar_t*why=L""){Drive d;d.name=L"Disk 0";d.health.level=level;d.health.reason=why;return d;};
 Drive first=one(2),second=one(2),third=one(2);second.name=L"Disk 1";third.name=L"Disk 2";
 elevated=+[]{return true;};for(auto c:{std::make_pair(std::vector<Drive>{first,second},L"Disk 0 and Disk 1 should be replaced. Image it before any repair."),std::make_pair(std::vector<Drive>{first,second,third},L"Disk 0, Disk 1 and Disk 2 should be replaced. Image it before any repair."),std::make_pair(std::vector<Drive>{one(0),one(0)},L"All 2 drives report Good."),std::make_pair(std::vector<Drive>{one(-1)},L"No drive returned health data."),std::make_pair(std::vector<Drive>{one(-1,needsAdmin),one(-1,needsAdmin)},L"Health needs administrator. Model, serial and size are shown."),std::make_pair(std::vector<Drive>{},L"No disks found. Connect the drive, then press Refresh.")}){
  drives=c.first;State s;HWND w=create(GetModuleHandleW(nullptr),s);check(until([&]{return s.read;}),"fixture read");check(s.bannerText==c.second,"banner for all Good, none answered and no disks");DestroyWindow(w);check(!s.worker.joinable(),"clean destroy");}
 collect=[]()->std::vector<Drive>{throw std::runtime_error("Cannot enumerate disk device interfaces.");};{State s;HWND w=create(GetModuleHandleW(nullptr),s);check(until([&]{return s.read;}),"failed read ends");check(s.bannerText==L"Could not read the disk list. Cannot enumerate disk device interfaces.","a failed disk list keeps its reason in the banner");DestroyWindow(w);}
 collect=[](){return fixture();};
 {State s;s.pe=true;HWND w=create(GetModuleHandleW(nullptr),s);
  check(until([&]{return s.read;})&&!s.clear&&!s.visit.started&&report(s).find(L"Waymark PE")!=std::wstring::npos,"PE has no storage or clear action");
  DestroyWindow(w);}
 collect=nullptr;}
}
// WayLog opens WayFix with its repair route plus the finding that led there; the route still reads with it.
static void routeWithFrom(){
 const std::wstring id(32,L'a');
 check(tool_links::withFrom(tool_links::encode(tool_links::Kind::Repair,9002),id)==L"--route-repair 9002 --from "+id,"a route carries its finding");
 check(tool_links::withFrom(L"",id).empty()&&tool_links::withFrom(L"--route-repair 9002",L"not-an-id")==L"--route-repair 9002","no route, or no id: nothing added");
 check(tool_links::route(tool_links::Kind::Repair,(L"x.exe --route-repair 9002 --from "+id).c_str())==9002&&tool_links::from((L"x.exe --route-repair 9002 --from "+id).c_str())==id,"route and finding read back");
 check(tool_links::route(tool_links::Kind::Repair,L"x.exe --route-repair 9002 --other x")==0&&tool_links::from(L"x.exe --route-repair 9002 --from ABC").empty()&&tool_links::from(L"x.exe --route-repair 9002").empty(),"anything else is refused");
}
int wmain(int argc,wchar_t**argv){
 wchar_t base[32768]{};
 auto len=GetTempPathW(_countof(base),base);
 check(len&&len<_countof(base),"scratch base");
 auto scratch=std::wstring(base)+L"DH9-ui-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
 check(CreateDirectoryW(scratch.c_str(),nullptr)&&SetEnvironmentVariableW(L"LOCALAPPDATA",scratch.c_str()),"isolated history only");
 HDC measure=CreateCompatibleDC(nullptr);
 check(measure&&drive_health_ui::powerHours(measure,L"12,345",514,1)==L"12,345"&&
       drive_health_ui::powerHours(measure,L"12,345",514,640)==L"12,345  (514 days)","show whole days only when they fit");
 DeleteDC(measure);
 routeWithFrom();
 job_findings::recorder=[](job_findings::Finding& f){saved.push_back(f);return job_findings::Saved::Stored;}; // never the technician's store
 const auto volume=tool_links::route(tool_links::Kind::Volume);
 if(volume||(argc==2&&!wcscmp(argv[1],L"--show"))){
  drive_health_ui::historyReader=[]{
   using namespace drive_history;
   constexpr Time t=134090954400000000;
   History h;h.partitionAvailable=h.systemAvailable=true;
   build(h,{
    parse(1006,t-43*minute,LR"(<Data Name="Model">Samsung T7</Data><Data Name="SerialNumber">PRIVATE1234</Data><Data Name="BusType">7</Data><Data Name="DiskNumber">2</Data><Data Name="Capacity">1000000000000</Data>)"),
    parse(1006,t-4*minute,LR"(<Data Name="Model">Samsung SSD 980 PRO</Data><Data Name="SerialNumber">S5GXNX0T123456</Data><Data Name="BusType">17</Data><Data Name="DiskNumber">0</Data><Data Name="Capacity">1000000000000</Data>)"),
    parse(157,t,LR"(<Data>\Device\Harddisk2\DR4</Data><Data>2</Data>)")});
   return h;
  };
  drive_health_ui::collect=[volume]{auto drives=fixture();if(!volume)drives.resize(1);return drives;};
  drive_health_ui::elevated=+[]{return true;};
  ui::awareness();
  return drive_health_ui::run(GetModuleHandleW(nullptr),SW_SHOW,static_cast<unsigned>(volume));
 } // capture fixture: nothing is read from real disks
 nvmeTests();ataTests();reportTests();findingTests();windowTests();std::cout<<"PASS Drive Health "<<checks<<" checks"<<(ui::highContrast?" (High Contrast)":"")<<"\n";return 0;}
