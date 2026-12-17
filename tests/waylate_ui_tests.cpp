// Exercise the native controls against replayed timings. No probes, trace sessions, clipboard or bench folders.
#include "../src/waylate.cpp"
#include <iostream>
#include <utility>

namespace waylate {
struct KernelTraceFixture {
 static HardFaultSummary replay(const EVENT_RECORD& fault,DWORD tid){
  KernelTrace trace;
  trace.owners_[tid]={18,1,0,true,{{18,0},{},0}};
  trace.hardFault(fault);
  trace.owners_[tid].row.process.created=151;
  trace.hardFault(fault);
  return trace.hardFaults();
 }
};
}
namespace {
struct FixtureEngine:Engine {
 std::vector<PingReply> pings;
 HardFaultSummary hardFaults()override{return {{{{21,151},L"writer.exe",19},{{18,0},L"",4}},3};}
 Sources start(Feed&)override{return {true,true,true,L"10.0.0.1 (Ethernet)"};}
 std::vector<PingReply> takePings()override{return std::exchange(pings,{});}
 void stop()override{}
 bool wakeInterrupted()const override{return false;}
 TraceHealth traceHealth()override{return {true,false,7,2};}
 const DriverInfo* resolve(std::uint64_t routine)override{
  static const DriverInfo drivers[]={{L"ndis.sys",L"",L"Wi-Fi fixture"},{L"USBXHCI.SYS",L"",L"USB fixture"}};
  return routine<2?&drivers[routine]:nullptr;
 }
};
std::wstring label(HWND control){wchar_t text[512]{};GetWindowTextW(control,text,512);return text;}
}
int main(){
 int failures=0;
 const auto check=[&](bool pass,const char* message){if(!pass){std::cerr<<"FAIL "<<message<<"\n";++failures;}};
 // Replay both classic payload layouts with a decoy header thread ID.
 const std::array<BYTE,32> x86={1,2,3,4,0,0,0,0,0,0,0,0,0,0,0,0,1,2,3,4,5,6,7,8,0x47,0,0,0,0,0x10,0,0};
 const std::array<BYTE,40> x64={1,2,3,4,0,0,0,0,0,0,0,0,0,0,0,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,0x58,0,0,0,0,0x10,0,0};
 const auto decode=[&](const auto& bytes,USHORT flags,DWORD tid){
  EVENT_RECORD record{};
  record.EventHeader.ProviderId=PageFaultProvider;record.EventHeader.EventDescriptor.Opcode=32;
  record.EventHeader.ThreadId=999;record.EventHeader.TimeStamp.QuadPart=0x4030202;record.EventHeader.Flags=flags;
  record.UserData=const_cast<BYTE*>(bytes.data());record.UserDataLength=static_cast<USHORT>(bytes.size());
  const auto result=decodeHardFault(record);
  check(result&&result->tid==tid&&result->started==0x4030201,"hard-fault payload uses the faulting thread and trace pointer width");
  const auto counted=KernelTraceFixture::replay(record,tid);
  check(counted.unattributed==1&&counted.top.size()==1&&counted.top[0].process.created==151&&
        counted.top[0].count==1,"only a verified process identity receives a hard-fault row");
  --record.UserDataLength;check(!decodeHardFault(record),"truncated hard-fault payload is refused");
  ++record.UserDataLength;record.EventHeader.EventDescriptor.Opcode=14;
  check(!decodeHardFault(record),"soft page fault does not enter I/O totals");
 };
 decode(x86,EVENT_HEADER_FLAG_32_BIT_HEADER,0x47);
 decode(x64,EVENT_HEADER_FLAG_64_BIT_HEADER,0x58);
 const auto route=home::inspectProcess(L"21",L"151");
 check(route&&home::inspectArguments(*route)==L"--inspect-process 21 151"&&!home::inspectProcess(L"4294967296",L"1")&&
       !home::inspectProcess(L"2",L"18446744073709551616")&&!home::inspectProcess(L"1 -x",L"2"),"process route enforces a bounded exact identity");
#ifdef _WIN64
 const std::wstring arch=L"X64";
#else
 const std::wstring arch=L"X86";
#endif
 const auto late=L"C:\\Runtime\\Apps\\Support\\"+arch+L"\\WaymarkWayLate.exe",mon=L"C:\\Runtime\\Apps\\Legacy\\"+arch+L"\\Processes\\WaymarkProcesses.exe";
 check(home::connectedToolPath(late,home::WayLateTool,home::WayMonTool)==mon&&
       home::connectedToolPath(mon,home::WayMonTool,home::WayLateTool)==late,"both directions resolve the architecture-specific Home routes");
 ui::awareness();INITCOMMONCONTROLSEX common{sizeof(common),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES|ICC_LINK_CLASS};InitCommonControlsEx(&common);
 const auto instance=GetModuleHandleW(nullptr);
 WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=windowProc;cls.lpszClassName=L"Waymark.WayLate.Fixture";
 if(!RegisterClassW(&cls))return 2;
 app.preview=true;app.engine=std::make_unique<FixtureEngine>();
 const auto w=CreateWindowExW(WS_EX_CONTROLPARENT,cls.lpszClassName,L"WayLate fixture",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,0,0,1100,760,nullptr,nullptr,instance,nullptr);
 if(!w)return 2;
 KillTimer(w,1);
 const auto click=[&](int command){SendMessageW(w,WM_COMMAND,MAKEWPARAM(command,BN_CLICKED),0);};
 check(!IsWindowEnabled(app.mark)&&!IsWindowEnabled(app.save),"idle mark and export stay disabled");
 const auto visible=[](HWND control){return (GetWindowLongW(control,GWL_STYLE)&WS_VISIBLE)!=0;};
 check(!visible(app.faultHeading)&&!visible(app.faultLink),"idle state hides hard faults and link");
 click(idStart);check(IsWindowEnabled(app.mark)&&IsWindowEnabled(app.save),"mark and export are available during capture");
 check(focusedFault()&&focusedFault()->process.pid==21&&visible(app.faultLink)&&
       label(app.faultHeading).find(L"3 unattributed")!=std::wstring::npos,"hard-fault selection keeps the top row and exposes unattributed counts");
 SendMessageW(w,WM_COMMAND,MAKEWPARAM(idFaultLink,BN_CLICKED),reinterpret_cast<LPARAM>(app.faultLink));
 SendMessageW(app.faultProcesses,CB_SETCURSEL,1,0);SendMessageW(w,WM_COMMAND,MAKEWPARAM(idFaults+1,CBN_SELCHANGE),0);
 check(focusedFault()&&focusedFault()->process.pid==18&&!visible(app.faultLink),"an unknown process creation time remains plain text");
 app.preview=false;app.wayMon.clear();
 SendMessageW(app.faultProcesses,CB_SETCURSEL,0,0);SendMessageW(w,WM_COMMAND,MAKEWPARAM(idFaults+1,CBN_SELCHANGE),0);
 check(!visible(app.faultLink),"a missing WayMon leaves the process text available");
 app.preview=true;
 click(idStart);
 check(app.run.phase==RunPhase::Stopped&&!IsWindowEnabled(app.mark)&&label(app.banner).find(L"Stopped early")!=std::wstring::npos,"immediate stop shows a finished outcome");
 click(idStart);
 app.began=now()-static_cast<std::int64_t>(5.2*frequencyValue);
 const auto push=[&](Kind kind,double time,double micros,std::uint64_t driver){
  app.feed.push({kind,app.began+static_cast<std::int64_t>(time*frequencyValue),micros,driver});
 };
 static_cast<FixtureEngine*>(app.engine.get())->pings={{app.began+static_cast<std::int64_t>(0.5*frequencyValue),4000.0},{app.began+static_cast<std::int64_t>(3.3*frequencyValue),-1.0}};
 push(Kind::Wake,0.4,300,0);push(Kind::Wake,3.4,2800,0);push(Kind::Dpc,3.2,3200,0);push(Kind::Isr,3.1,1400,1);
 SendMessageW(w,WM_TIMER,1,0);
 check(label(app.status)==L"Wake: 2 · DPC: 1 · ISR: 1 · Gateway: 2 pings, 1 lost"&&label(app.loss).find(L"ETW 7 events, 2 buffers lost")!=std::wstring::npos,"native status exposes counts and dropped events");
 for(const UINT dpi:{96u,120u,144u}){
  ui::changeDpi(w,MAKELONG(dpi,dpi),0);
  SetWindowPos(w,nullptr,0,0,ui::d(1100),ui::d(760),SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);
  SendMessageW(w,WM_SIZE,0,0);
  RECT client{};GetClientRect(app.graph,&client);
  HDC screen=GetDC(w),dc=CreateCompatibleDC(screen);HBITMAP image=CreateCompatibleBitmap(screen,client.right,client.bottom);auto old=SelectObject(dc,image);
  drawGraph(dc,client);
  check(app.hits.size()==3&&app.hits[0].point.series==graph::Dpc&&app.hits[1].point.series==graph::Wake&&app.hits[2].point.series==graph::Isr,
        "three ranked peaks have selectable graph points at this DPI");
  for(const auto& hit:app.hits){
   const auto series=hit.point.series;
   const auto colour=series==graph::Wake?wakeColour(2800.0):chartStyles()[series].colour;
   bool drawn=false;
   for(int y=hit.box.top;y<hit.box.bottom&&!drawn;++y)for(int x=hit.box.left;x<hit.box.right;++x)if(GetPixel(dc,x,y)==colour){drawn=true;break;}
   check(drawn,"each peak has visible ink in its plotted region");
  }
  const auto peakHit=app.hits.front();
  pickSpike(peakHit.center);
  check(app.selected&&app.selected->kind==Kind::Dpc&&selectedDriver(),"clicking a ranked driver peak selects its evidence");
  pickSpike(peakHit.center);
  check(!app.pinned,"repeat clears pin");
  pickSpike(peakHit.center);click(idUnpin);
  check(!app.pinned&&selectedDriver()&&collecting(),"unpin retains driver and recording");
  const auto& band=app.chart.episodes.front();
  const auto bandX=app.plotHit.left+static_cast<LONG>((static_cast<double>(band.first)+0.25)*(app.plotHit.right-app.plotHit.left)/app.plotSpan);
  const POINT bandPoint{bandX,app.plotHit.top+ui::d(3)};
  check(inspectGraph(bandPoint).episode==0,"a band has a hit target away from the ranked dots");
  pickSpike(bandPoint);
  check(app.selected&&app.selected->kind==Kind::Wake&&app.selected->peak.micros==2800.0,"clicking a band selects its wake-up peak");
  check(app.pinned&&app.pinned->episode==0,"episode pinned");
  SendMessageW(w,WM_KEYDOWN,VK_ESCAPE,0);
  check(!app.pinned,"Escape clears episode");
  RECT chip{},table{};GetWindowRect(app.evidenceButtons.back(),&chip);GetWindowRect(app.list,&table);
  check(chip.bottom<=table.top,"spike buttons leave room for the driver list");
  SetWindowPos(w,nullptr,0,0,ui::d(700),ui::d(610),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
  SendMessageW(w,WM_SIZE,0,0);GetClientRect(app.graph,&client);
  app.run.wifiStarted=app.run.cpuStarted=app.run.internetStarted=true;
  drawGraphBase(dc,client);
  check(app.plotHit.bottom>app.plotHit.top,"minimum graph can still be pinned with every legend entry");
  SelectObject(dc,old);DeleteObject(image);DeleteDC(dc);ReleaseDC(w,screen);
 }
 for(std::size_t i=0;i<app.evidence.size();++i)if(app.evidence[i]&&app.evidence[i]->kind==Kind::Dpc)
  click(idEvidence+static_cast<int>(i));
 check(app.selected&&app.selected->kind==Kind::Dpc&&selectedDriver()&&selectedDriver()->file==L"ndis.sys"&&label(app.advice).find(L"3.2 ms")!=std::wstring::npos,"the native evidence button selects the correct driver and spike");
 click(idMark);
 check(app.stats.symptoms().size()==1&&app.selected&&app.selected->symptom&&label(app.advice).find(L"Symptom marked at")!=std::wstring::npos,"Mark symptom selects the run-relative timestamp");
 click(idStart);
 const auto capture=report(app.stats,app.run,L"fixture",L"fixture",true);
 check(app.run.phase==RunPhase::Stopped&&app.run.seconds>=5.2&&app.run.seconds<60.0&&capture.find(L"Symptom marks (elapsed)")!=std::wstring::npos,"stop freezes the report at actual elapsed time with the mark retained");
 check(capture.find(L"Gateway ping: 10.0.0.1 (Ethernet) · 2 sent, 1 lost")!=std::wstring::npos,"the gateway replies reach the report");
 check(IsWindowEnabled(app.mark)&&label(app.mark)==L"Jump to worst spike","jump offered after stopping");
 click(idMark);
 check(app.pinPoint.x<0&&app.pinned&&app.pinned->point.second==3&&app.pinned->point.series==graph::Dpc&&selectedDriver()&&app.selected&&app.selected->peak.micros==3200,"jump pins the longest spike and selects its driver");
 check(label(app.advice).find(L"compare Wi-Fi")!=std::wstring::npos,"pinned driver gives a next step");
 RECT tableRect{},faultRect{},foot{},clientArea{};
 GetWindowRect(app.list,&tableRect);GetWindowRect(app.faultHeading,&faultRect);
 RECT driverRow{},visibleList{};GetClientRect(app.list,&visibleList);
 check(ListView_GetItemRect(app.list,0,&driverRow,LVIR_BOUNDS)&&(visibleList.bottom-driverRow.top)%(driverRow.bottom-driverRow.top)==0,"no partial driver row");
 check(ListView_GetCountPerPage(app.list)>=2&&tableRect.bottom<faultRect.top,"two complete driver rows before fault heading");
 SendMessageW(w,WM_VSCROLL,SB_BOTTOM,0);
 GetWindowRect(app.loss,&foot);GetClientRect(w,&clientArea);MapWindowPoints(w,nullptr,reinterpret_cast<POINT*>(&clientArea),2);
 check(app.scroll>0&&foot.bottom<=clientArea.bottom&&!(GetWindowLongW(app.status,GWL_STYLE)&SS_CENTERIMAGE),"page scroll reaches wrapped status");
 SendMessageW(w,WM_VSCROLL,SB_TOP,0);
 app.pinned=Inspection{{},graph::none,0};showPin();click(idUnpin);
 check(!app.pinned&&app.stats.symptoms().size()==1,"stopped symptom unpins without losing mark");
 app.pinned=Inspection{{},graph::none,0};showPin();
 click(idStart);
 RECT noChipList{},noChipGraph{};GetWindowRect(app.list,&noChipList);GetWindowRect(app.graph,&noChipGraph);
 check(noChipList.top-noChipGraph.bottom<ui::d(10),"no blank evidence row after restart");
 check(!app.pinned&&app.stats.symptoms().empty()&&app.stats.seconds().empty()&&!app.selected,"next capture clears evidence and marks");
 click(idStart);DestroyWindow(w);ui::cleanup();
 if(!failures)std::cout<<"PASS WayLate native controls, peaks, coverage, evidence, hard-fault decoding, process links, and immediate stop\n";
 return failures?1:0;
}
