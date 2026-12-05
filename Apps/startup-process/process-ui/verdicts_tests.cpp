#include "process_verdicts.hpp"
#include <cassert>
#include <iostream>
using namespace processes_ui::verdicts;
static Series steady(unsigned seconds,float cpu,float memoryStart,float memoryEnd,float io){Series s;for(unsigned i=0;i<=seconds;++i){s.at.push_back(1000ull*i);s.cpu.push_back(cpu);s.memory.push_back(memoryStart+(memoryEnd-memoryStart)*static_cast<float>(i)/static_cast<float>(seconds));s.io.push_back(io);}return s;}
static bool has(const std::vector<Finding>& f,const wchar_t* tag){for(const auto& x:f)if(x.tag==tag)return true;return false;}
// A counter that changes linearly from `from` to `to` over the series (leak tests).
static void ramp(Series& s,std::deque<float> Series::*field,float from,float to){auto& q=s.*field;q.clear();const auto n=s.at.size();for(std::size_t i=0;i<n;++i)q.push_back(from+(to-from)*static_cast<float>(i)/static_cast<float>(n-1));}
static const Finding* find(const std::vector<Finding>& f,const wchar_t* tag){for(const auto& x:f)if(x.tag==tag)return &x;return nullptr;}
static Pc pcSeries(unsigned seconds,float memory,float commit,float pages,float busy,float ms){Pc p;for(unsigned i=0;i<=seconds;++i){p.at.push_back(1000ull*i);p.cadence.push_back(1000);p.memory.push_back(memory);p.commit.push_back(commit);p.pagesIn.push_back(pages);p.diskBusy.push_back(busy);p.diskMs.push_back(ms);}return p;}
static bool pcHas(const std::vector<PcFinding>& f,const wchar_t* tag){for(const auto& x:f)if(x.finding.tag==tag)return true;return false;}
int main(){
 Series kernel;kernel.handles={254189.f};Context kernelContext;kernelContext.pid=4;
 const auto kernelFindings=assess(kernel,{},L"",L"System",kernelContext);
 assert(kernelFindings.size()==1&&kernelFindings.front().reason==L"Windows kernel holds 254,189 handles. A driver is probably leaking handles. Restart Windows, and if it comes back, check recently installed drivers.");
 kernel.handles={50001.f};assert(assess(kernel,{},L"",L"System",kernelContext).empty());
 assert(pathLabel(L"C:\\Program Files\\BraveSoftware\\Brave-Browser\\Application\\brave.exe")==L"Program Files › BraveSoftware");
 assert(pathLabel(L"D:/Apps/app.exe")==L"Apps"&&pathLabel(L"C:\\app.exe")==L"C:\\"&&pathLabel(L"app.exe").empty());
 assert(pathLabel(L"\\\\server\\share\\dir\\app.exe")==L"server › share");
 assert(publisherLabel({Signed::Signed,L"Brave Software"})==L"✓ Brave Software");
 assert(publisherLabel({Signed::Unsigned,L""})==L"Unsigned"&&publisherLabel({Signed::Invalid,L"Microsoft"})==L"Signature invalid");
 assert(publisherLabel({Signed::Waymark,L""})==L"Verified runtime");
 StatusChip regular;assert(regular.label().empty());
 StatusChip chip;chip.add({2,L"Busy",L"details"});chip.add({3,L"Bad signature",L"details"});
 assert(chip.label()==L"Bad signature +1"&&chip.level==3);
 chip.add({3,L"Not responding",L""});assert(chip.label()==L"Not responding +2");
 StatusChip suspended;suspended.add({2,L"Suspended",L""});assert(suspended.label()==L"Suspended");
 assert(groupSummary(L"Apps",57,5261334938ull,2)==L"Apps · 57 · 4.9 GB · 2 need attention");
 assert(groupSummary(L"Windows",3,{},0)==L"Windows · 3 · — · 0 need attention");
 const Trust known{Signed::Signed,L"Microsoft Corporation"};const std::wstring app=L"C:\\Program Files\\App\\app.exe";
 assert(has(assess(steady(300,40.f,100.f,100.f,0.f),known,app,L"app.exe"),L"High CPU"));
 assert(!has(assess(steady(200,40.f,100.f,100.f,0.f),known,app,L"app.exe"),L"High CPU"));
 assert(assess(steady(300,70.f,100.f,100.f,0.f),known,app,L"app.exe").front().level==3);
 {auto s=steady(300,40.f,100.f,100.f,0.f);for(std::size_t i=0;i<s.cpu.size();i+=2)s.cpu[i]=-1.f;assert(!has(assess(s,known,app,L"app.exe"),L"High CPU"));}
 assert(has(assess(steady(600,1.f,100.f,260.f,0.f),known,app,L"app.exe"),L"Memory growing"));
 assert(!has(assess(steady(600,1.f,100.f,130.f,0.f),known,app,L"app.exe"),L"Memory growing"));
 assert(!has(assess(steady(600,1.f,900.f,1010.f,0.f),known,app,L"app.exe"),L"Memory growing"));
 assert(has(assess(steady(600,1.f,50.f,50.f,6.f*1048576.f),known,app,L"app.exe"),L"Busy I/O"));
 assert(!has(assess(steady(300,1.f,50.f,50.f,6.f*1048576.f),known,app,L"app.exe"),L"Busy I/O"));
 {Series sparse;sparse.at={0,300000};sparse.cpu={80.f,80.f};assert(!has(assess(sparse,known,app,L"app.exe"),L"High CPU"));}
 {auto s=steady(600,1.f,200.f,400.f,0.f);for(std::size_t i=1;i<s.memory.size();++i)s.memory[i]=400.f;
  const auto f=assess(s,known,app,L"app.exe");assert(has(f,L"Memory rose then levelled off")&&!has(f,L"Memory growing"));}
 for(const auto cadence:{500ull,1000ull,5000ull}){
  Series s;for(std::uint64_t at=0;at<=300000;at+=cadence){s.at.push_back(at);s.cpu.push_back(70.f);}
  Context context;context.cadence=cadence;
  const auto findings=assess(s,known,app,L"app.exe",context);
  assert(has(findings,L"High CPU")&&findings.front().reason.find(L"300 s observed of 300 s")!=std::wstring::npos);
  for(std::size_t i=1;i<s.at.size();++i)if(s.at[i]>=150000)s.at[i]+=120000;
  assert(!has(assess(s,known,app,L"app.exe",context),L"High CPU"));
 }
 {auto s=steady(300,40.f,50.f,50.f,0.f);s.cadence.assign(s.at.size(),1000);
  for(std::size_t i=150;i<s.at.size();++i){s.at[i]=149000+(i-149)*5000;s.cadence[i]=5000;}
  assert(has(assess(s,known,app,L"app.exe"),L"High CPU")); // earlier slow observations retain their own cadence
 }
 {const std::deque<std::uint64_t> at{29000,30000,60000,90000};const std::deque<float> values{95.f,40.f,50.f,30.f};
  assert(peak(at,values,90000,-1.0)==50.0&&peak(at,values,92000,-1.0)==50.0&&peak(at,values,150001,-1.0)==-1.0);}
 const auto quiet=steady(10,0.f,10.f,10.f,0.f);const Trust unsigned_{Signed::Unsigned,L""};
 assert(has(assess(quiet,unsigned_,L"C:\\Profiles\\Sam\\AppData\\Local\\Temp\\upd\\updater.exe",L"updater.exe"),L"Unsigned · Temp"));
 assert(has(assess(quiet,unsigned_,L"C:\\Profiles\\Sam\\Downloads\\setup.exe",L"setup.exe"),L"Unsigned · Downloads"));
 assert(assess(quiet,unsigned_,L"C:\\Program Files\\Tool\\tool.exe",L"tool.exe").empty());
 assert(assess(quiet,known,L"C:\\Profiles\\Sam\\AppData\\Local\\Temp\\x.exe",L"x.exe").empty());
 assert(has(assess(quiet,Trust{Signed::Invalid,L""},app,L"app.exe"),L"Bad signature"));
 assert(has(assess(quiet,unsigned_,L"C:\\Profiles\\Sam\\AppData\\Roaming\\svch0st.exe",L"svch0st.exe"),L"Look-alike"));
 assert(!has(assess(quiet,known,L"C:\\Program Files\\Vendor\\service.exe",L"service.exe"),L"Look-alike"));
 assert(has(assess(quiet,known,L"C:\\Profiles\\Sam\\AppData\\Roaming\\svchost.exe",L"svchost.exe"),L"Look-alike"));
 assert(!has(assess(quiet,known,L"C:\\Windows\\System32\\svchost.exe",L"svchost.exe"),L"Look-alike"));
 assert(!has(assess(quiet,known,L"C:\\Windows\\SysWOW64\\rundll32.exe",L"rundll32.exe"),L"Look-alike"));
 assert(!has(assess(quiet,known,L"C:\\Windows\\explorer.exe",L"explorer.exe"),L"Look-alike"));
 assert(!has(assess(quiet,known,L"C:\\Program Files\\Git\\usr\\bin\\sh.exe",L"sh.exe"),L"Look-alike"));
 assert(assess(quiet,unsigned_,L"",L"app.exe").empty());
 // A sustained share equivalent to one core is reported as measured utilization.
 Context eight{8};
 {const auto f=assess(steady(300,12.5f,50.f,50.f,0.f),known,app,L"app.exe",eight);assert(has(f,L"One core equivalent")&&!has(f,L"High CPU"));}
 {const auto f=assess(steady(300,25.f,50.f,50.f,0.f),known,app,L"app.exe",Context{4});assert(has(f,L"One core equivalent")&&!has(f,L"High CPU"));}
 assert(!has(assess(steady(300,12.5f,50.f,50.f,0.f),known,app,L"app.exe"),L"One core equivalent"));
 assert(!has(assess(steady(300,30.f,50.f,50.f,0.f),known,app,L"app.exe",Context{2}),L"One core equivalent"));
 {auto s=steady(300,12.5f,50.f,50.f,0.f);for(std::size_t i=0;i<s.cpu.size();i+=2)s.cpu[i]=5.f;assert(!has(assess(s,known,app,L"app.exe",eight),L"One core equivalent"));}
 // CPU bursts on a steady rhythm (a two-second burst counts once); uneven bursts or constant load are no rhythm.
 {auto s=steady(300,2.f,50.f,50.f,0.f);for(std::size_t i=0;i<s.cpu.size();++i)if(i%30==10||i%30==11)s.cpu[i]=60.f;const auto r=bursts(s);assert(r.count==10&&r.period==30000);
  const auto f=assess(s,known,app,L"app.exe");assert(has(f,L"CPU bursts"));for(const auto& x:f)if(x.tag==L"CPU bursts")assert(x.reason==L"Observed CPU bursts about every 30 s (10 in the last five minutes)");}
 {auto s=steady(300,2.f,50.f,50.f,0.f);for(std::size_t i:{10u,30u,100u,130u,250u})s.cpu[i]=60.f;assert(!bursts(s).count);assert(!bursts(steady(300,70.f,50.f,50.f,0.f)).count&&!bursts(steady(10,2.f,50.f,50.f,0.f)).count);}
 // A short, dense rhythm does not need the five-minute sustained-CPU window.
 {auto s=steady(58,2.f,50.f,50.f,0.f);for(std::size_t i=8;i<s.cpu.size();i+=10)s.cpu[i]=60.f;
  assert(has(assess(s,known,app,L"app.exe"),L"CPU bursts"));
  for(std::size_t i=26;i<34;++i)s.cpu[i]=-1.f;
  assert(!bursts(s).count&&!has(assess(s,known,app,L"app.exe"),L"CPU bursts"));}
 // Restart loops, many connections, and unsigned programs that listen on the network or keep the GPU busy.
 assert(has(assess(quiet,known,app,L"app.exe",Context{0,3}),L"Repeated starts")&&!has(assess(quiet,known,app,L"app.exe",Context{0,2}),L"Repeated starts"));
 assert(has(assess(quiet,known,app,L"app.exe",Context{0,0,200}),L"Many connections")&&!has(assess(quiet,known,app,L"app.exe",Context{0,0,40}),L"Many connections"));
 const std::wstring tool=L"C:\\Program Files\\Tool\\tool.exe";
 assert(has(assess(quiet,unsigned_,tool,L"tool.exe",Context{0,0,1,1}),L"Unsigned · listening")&&!has(assess(quiet,known,tool,L"tool.exe",Context{0,0,1,1}),L"Unsigned · listening"));
 {const auto f=assess(quiet,unsigned_,tool,L"tool.exe",Context{0,0,-1,0,80.0});assert(!f.empty()&&f.front().tag==L"Unsigned · GPU busy"&&f.front().level==3);}
 assert(assess(quiet,known,tool,L"tool.exe",Context{0,0,-1,0,95.0}).empty()&&assess(quiet,unsigned_,tool,L"tool.exe",Context{0,0,-1,0,30.0}).empty());
 // Leaks the working set hides: handles, GDI/USER objects and private bytes that keep growing over 10 minutes.
 {auto s=steady(600,1.f,100.f,100.f,0.f);ramp(s,&Series::handles,3000.f,6000.f);assert(has(assess(s,known,app,L"app.exe"),L"Handles growing"));
  ramp(s,&Series::handles,3000.f,3000.f);assert(!has(assess(s,known,app,L"app.exe"),L"Handles growing"));
  ramp(s,&Series::handles,60000.f,60000.f);const auto f=assess(s,known,app,L"app.exe");assert(find(f,L"Very many handles")&&find(f,L"Very many handles")->level==3);
  ramp(s,&Series::handles,-1.f,-1.f);assert(assess(s,known,app,L"app.exe").empty());}
 {auto s=steady(600,1.f,100.f,100.f,0.f);ramp(s,&Series::gdi,8200.f,8200.f);const auto f=assess(s,known,app,L"app.exe");assert(find(f,L"Near the GDI limit")&&f.front().level==3);
  ramp(s,&Series::gdi,600.f,1300.f);assert(has(assess(s,known,app,L"app.exe"),L"GDI objects growing"));
  ramp(s,&Series::gdi,60.f,60.f);ramp(s,&Series::user,600.f,1300.f);assert(has(assess(s,known,app,L"app.exe"),L"USER objects growing"));}
 {auto s=steady(600,1.f,100.f,100.f,0.f);ramp(s,&Series::privateMB,400.f,700.f);assert(has(assess(s,known,app,L"app.exe"),L"Private memory growing"));
  auto both=steady(600,1.f,100.f,300.f,0.f);ramp(both,&Series::privateMB,400.f,700.f);const auto f=assess(both,known,app,L"app.exe");assert(has(f,L"Memory growing")&&!has(f,L"Private memory growing"));
  auto shortRun=steady(300,1.f,100.f,100.f,0.f);ramp(shortRun,&Series::handles,3000.f,9000.f);ramp(shortRun,&Series::privateMB,400.f,900.f);assert(assess(shortRun,known,app,L"app.exe").empty());}
 // Not responding: spans of hung samples; one still open at the last sample is level 3, two or more in 10 minutes level 2.
 {Hangs h;for(std::uint64_t at=20000;at<=27000;at+=1000)h.add(at,true,2000);h.add(28000,false,2000);for(std::uint64_t at=80000;at<=83000;at+=1000)h.add(at,true,2000);h.add(84000,false,2000);
  assert(h.spans.size()==2&&!h.open);auto s=steady(90,1.f,100.f,100.f,0.f);Context c;c.hangs=h;const auto f=assess(s,known,app,L"app.exe",c);
  assert(find(f,L"Stopped responding")&&find(f,L"Stopped responding")->reason.find(L"longest at least 12 s")!=std::wstring::npos&&!has(f,L"Not responding"));
  Hangs one;one.add(85000,true,2000);one.add(90000,true,2000);assert(one.spans.size()==2);
  Hangs open;for(std::uint64_t at=86000;at<=90000;at+=1000)open.add(at,true,2000);c.hangs=open;const auto now=assess(s,known,app,L"app.exe",c);
  assert(find(now,L"Not responding")&&now.front().level==3&&now.front().reason==L"Its window has not responded for at least 9 s"&&!has(now,L"Stopped responding"));
  Hangs old;old.add(20000,true,2000);old.add(20000+11*Minute,false,2000);assert(old.spans.empty());}
 // The report's crash line: singular and plural, the module only with crashes, hang-only programs without "0 crashes".
 assert(crashSummary(1,L"updcore.dll",0)==L"1 crash (in updcore.dll)");
 assert(crashSummary(3,L"ntdll.dll",2)==L"3 crashes (most often in ntdll.dll), closed 2 times after it stopped responding");
 assert(crashSummary(2,L"",1)==L"2 crashes, closed once after it stopped responding");
 assert(crashSummary(0,L"",1)==L"closed once after it stopped responding");
 // Crash history: one crash is noise; two are borderline with the module named, five are serious; closes after hanging too.
 {auto s=steady(90,1.f,100.f,100.f,0.f);Context c;c.crashes=1;c.closedHung=1;assert(assess(s,known,app,L"app.exe",c).empty());
  c.crashes=2;c.crashModule=L"ntdll.dll";auto f=assess(s,known,app,L"app.exe",c);
  assert(find(f,L"Crashed recently")&&find(f,L"Crashed recently")->level==2&&find(f,L"Crashed recently")->reason==L"Windows recorded 2 crashes of this program in the last 7 days, most often in ntdll.dll");
  c.crashes=5;c.crashModule.clear();c.closedHung=3;f=assess(s,known,app,L"app.exe",c);
  assert(find(f,L"Crashed recently")->level==3&&find(f,L"Crashed recently")->reason==L"Windows recorded 5 crashes of this program in the last 7 days"&&
   find(f,L"Closed while hung")&&find(f,L"Closed while hung")->reason==L"Windows closed it 3 times in the last 7 days after it stopped responding");}
 // The whole PC over two minutes: memory short with pagefile reads, commit near its limit, a saturated or busy disk.
 assert(pcHas(assessPc(pcSeries(150,95.f,50.f,2000.f,10.f,2.f)),L"Short of memory")&&!pcHas(assessPc(pcSeries(150,95.f,50.f,100.f,10.f,2.f)),L"Short of memory"));
 assert(pcHas(assessPc(pcSeries(150,60.f,93.f,0.f,10.f,2.f)),L"Near the commit limit"));
 {const auto f=assessPc(pcSeries(150,60.f,50.f,0.f,95.f,80.f));assert(f.size()==1&&f.front().finding.tag==L"Disk is the bottleneck"&&f.front().kind==2&&f.front().finding.level==3);}
 assert(pcHas(assessPc(pcSeries(150,60.f,50.f,0.f,75.f,5.f)),L"Disk often busy")&&assessPc(pcSeries(150,60.f,50.f,0.f,30.f,5.f)).empty());
 assert(assessPc(pcSeries(150,-1.f,-1.f,-1.f,-1.f,-1.f)).empty()&&assessPc(pcSeries(60,95.f,95.f,5000.f,99.f,90.f)).empty());
 std::cout<<"PASS WayMon findings: sustained CPU and coverage, core equivalent, CPU bursts, repeated starts, connections, unread gaps, memory growth and plateau, heavy I/O, unsigned odd places, listening and GPU, bad signature, look-alike names, handle/GDI/USER/private leaks, not responding, crash history, PC memory and disk pressure\n";
}
