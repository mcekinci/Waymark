#pragma once
// The live test view: a tile per processor or memory block, or a map per disk, over the rate of the last 45 seconds.
// During Burn-in it also shows the temperatures that were read: per processor on its tile, and the package as a line.
// Include after native_ui.hpp. Paint only, from what the workers reported (wdiag_live.hpp).
#include "wdiag_live.hpp"
#include <string>
#include <vector>
namespace wdiag_view {
namespace wl=wdiag_live;
constexpr int Height=196,Samples=90,TileSamples=24;
inline std::wstring grouped(uint64_t value){
 std::wstring text=std::to_wstring(value);
 for(int at=int(text.size())-3;at>0;at-=3)text.insert(size_t(at),L",");
 return text;}
// One brush per fill color for the lifetime of a paint pass.
struct FillBrushes {
 struct Entry {COLORREF color;HBRUSH brush;};
 std::vector<Entry> entries;
 FillBrushes(){entries.reserve(8);}
 FillBrushes(const FillBrushes&)=delete;
 FillBrushes& operator=(const FillBrushes&)=delete;
 ~FillBrushes(){for(auto& entry:entries)DeleteObject(entry.brush);}
 HBRUSH get(COLORREF color){
  for(const auto& entry:entries)if(entry.color==color)return entry.brush;
  entries.push_back({color,nullptr});
  return entries.back().brush=CreateSolidBrush(color);
 }
};
struct View {
 wl::Pulse pulse;
 ULONGLONG began=0,at=0;
 wl::Kind kind=wl::Kind::None;
 uint64_t before=0,last[wl::MaxLanes]{};
 double rate=0,trend[Samples]{},heat[Samples]{}; // heat: processor C, 0 when not read
 float history[wl::MaxLanes][TileSamples]{};
 int samples=0;

 void reset(){*this=View{};}
 // Called twice a second by the window's timer.
 void sample(const wl::State& s,ULONGLONG now){
  const auto current=s.kind.load();if(current==wl::Kind::None)return;
  if(current!=kind){reset();kind=current;}
  pulse.sample(s,now);
  const bool next=began!=s.began.load(); // the rate line carries on from one test to the next
  if(next){began=s.began.load();at=began;before=0;for(auto& value:last)value=0;}
  if(now<at+100)return; // too short a step to give a rate
  const double seconds=double(now-at)/1000.0;
  const uint64_t total=current==wl::Kind::Cpu?s.checks.load():s.bytes.load();
  rate=total>=before?double(total-before)/seconds:0;before=total;at=now;samples=(std::min)(samples+1,Samples);
  for(int i=0;i+1<Samples;++i){trend[i]=trend[i+1];heat[i]=heat[i+1];}
  trend[Samples-1]=rate;heat[Samples-1]=(std::max)(0,s.cpu.load());
  for(size_t lane=0,n=s.lanes.load();lane<n&&lane<wl::MaxLanes;++lane){
   const uint64_t ticks=s.ticks[lane].load();
   for(int i=0;i+1<TileSamples;++i)history[lane][i]=history[lane][i+1];
   history[lane][TileSamples-1]=ticks>=last[lane]?float(double(ticks-last[lane])/seconds):0.f;
   last[lane]=ticks;}}
 size_t count(const wl::State& s,wl::Lane state)const{
  size_t found=0;for(size_t i=0,n=s.lanes.load();i<n&&i<wl::MaxLanes;++i)found+=s.lane[i].load()==state;
  return found;}
 size_t stalled(const wl::State& s,ULONGLONG now)const{
  size_t found=0;for(size_t i=0,n=s.lanes.load();i<n&&i<wl::MaxLanes;++i)found+=pulse.stalled(s,i,now);
  return found;}
 std::wstring headline(const wl::State& s,ULONGLONG now,int& tone)const{
  tone=0;const size_t lanes=s.lanes.load();
  const auto what=s.kind.load();if(what==wl::Kind::None)return L"Preparing the next test";
  const wchar_t* unit=what==wl::Kind::Cpu?L"processor":what==wl::Kind::Memory?L"memory block":L"disk";
  const auto many=[&](size_t n){return std::to_wstring(n)+L" "+unit+(n==1?L"":L"s");};
  if(const size_t n=count(s,wl::Faulted)){tone=3;return L"Wrong result on "+many(n);}
  if(const size_t n=stalled(s,now)){tone=2;return L"No response from "+many(n)+L" for 5 seconds";}
  if(const size_t n=count(s,wl::NotLoaded)){tone=2;return many(n)+L" could not be loaded";}
  if(auto phase=s.phase.load())return phase;
  if(what==wl::Kind::Storage&&!s.bytes.load())return L"Waiting for "+many(lanes)+L": health data or the drive's own self-test";
  return (what==wl::Kind::Storage?L"Reading ":L"Testing ")+many(lanes);}
 // "CPU 56 °C  ·  GPU 48 °C  ·  drive 41 °C", for the readings there are.
 static std::wstring temperatures(const wl::State& s){std::wstring t;
  const struct {const wchar_t* name;int value;} all[]={{L"CPU ",s.cpu.load()},{L"GPU ",s.gpu.load()},{L"drive ",s.drive.load()}};
  for(auto& r:all)if(r.value>0)t+=(t.empty()?L"":L"  ·  ")+std::wstring(r.name)+std::to_wstring(r.value)+L" °C";
  return t;}
 static std::wstring memoryWork(const wl::State& s){
  const auto bytes=s.bytes.load();
  return s.kind.load()==wl::Kind::Cpu&&bytes?L"  \u00b7  memory "+grouped(bytes/1000000000)+L" GB":std::wstring();
 }
 std::wstring measured(const wl::State& s,bool includeMemory=true)const{
  const auto what=s.kind.load();if(what==wl::Kind::None)return L"";
  if(what==wl::Kind::Cpu){
   std::wstring line;
   const unsigned mhz=s.mhz.load();
   if(mhz){wchar_t clock[32];swprintf_s(clock,L"%.2f GHz  \u00b7  ",mhz/1000.0);line=clock;}
   const auto t=temperatures(s);
   if(!t.empty())line+=t+L"  \u00b7  ";
   line+=grouped(s.checks.load())+(t.empty()?L" results verified":L" verified");
   if(!mhz&&samples&&what==kind)line+=L"  \u00b7  "+grouped(uint64_t(rate))+L" a second";
   if(includeMemory)line+=memoryWork(s);
   return line;
  }
  if(!s.bytes.load())return L"";
  return grouped(s.bytes.load()/1000000)+L" MB"+(samples&&what==kind?L"  ·  "+grouped(uint64_t(rate/1e6))+L" MB/s":std::wstring());}
 std::wstring summary(const wl::State& s,ULONGLONG now)const{int tone=0;return headline(s,now,tone)+L". "+measured(s);}

 void paint(HDC dc,RECT area,const wl::State& s,ULONGLONG now)const{
  const COLORREF back=ui::tokenColor(ui::white,COLOR_WINDOW),strong=ui::tokenColor(ui::accent,COLOR_HIGHLIGHT),pale=ui::tokenColor(RGB(163,196,224),COLOR_HIGHLIGHT);
  FillBrushes brushes;
  const auto fill=[&](RECT r,COLORREF c){if(r.right>r.left&&r.bottom>r.top)FillRect(dc,&r,brushes.get(c));};
  const auto write=[&](const std::wstring& t,RECT r,HFONT font,COLORREF c,UINT align){
   auto old=SelectObject(dc,font);SetTextColor(dc,c);
   DrawTextW(dc,t.c_str(),-1,&r,align|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);SelectObject(dc,old);};
  COLORREF goodTint,good,warnTint,warn,badTint,bad,unused,headColor;
  const auto style=ui::progressStyle();
  progress_card::tone(style,progress_card::Good,goodTint,good);
  progress_card::tone(style,progress_card::Warn,warnTint,warn);
  progress_card::tone(style,progress_card::Bad,badTint,bad);
  fill(area,back);SetBkMode(dc,TRANSPARENT);

  int tone=0;const auto head=headline(s,now,tone);progress_card::tone(style,tone,unused,headColor);
  const RECT top{area.left,area.top,area.right,area.top+ui::d(22)};RECT left=top,right=top;
  left.right=right.left=(area.left+area.right)/2;
  write(head,left,ui::strong,tone?headColor:ui::ink,DT_LEFT);
  const auto memory=memoryWork(s);
  if(!memory.empty()){
   auto old=SelectObject(dc,ui::captionFont);SIZE size{};
   GetTextExtentPoint32W(dc,memory.c_str(),int(memory.size()),&size);SelectObject(dc,old);
   RECT field=right;field.left=(std::max)(right.left,right.right-size.cx);right.right=field.left;
   write(memory,field,ui::captionFont,ui::muted,DT_RIGHT);
  }
  write(measured(s,false),right,ui::captionFont,ui::muted,DT_RIGHT);

  const auto what=s.kind.load();const int count=int((std::min)(s.lanes.load(),wl::MaxLanes));
  const bool warm=s.cpu.load()>0||s.gpu.load()>0||s.drive.load()>0;
  RECT body{area.left,top.bottom+ui::d(8),area.right,area.bottom-ui::d(warm?88:52)};
  if(warm){ // CPU / GPU / drive now, coloured by how hot: green under 70 C, amber to 85 C, red above
   int x=area.left;const int y=area.bottom-ui::d(84);
   const struct {const wchar_t* name;int value;} all[]={{L"Processor",s.cpu.load()},{L"Graphics",s.gpu.load()},{L"Hottest drive",s.drive.load()}};
   for(auto& t:all){if(t.value<=0)continue;COLORREF tint,ink;progress_card::tone(style,t.value>=85?progress_card::Bad:t.value>=70?progress_card::Warn:progress_card::Good,tint,ink);
    const std::wstring label=std::wstring(t.name)+L"  "+std::to_wstring(t.value)+L" \u00b0C";auto old=SelectObject(dc,ui::strong);SIZE z{};GetTextExtentPoint32W(dc,label.c_str(),int(label.size()),&z);SelectObject(dc,old);
    RECT pill{x,y,x+z.cx+ui::d(24),y+ui::d(28)};ui::roundRect(dc,pill,ui::d(14),tint,ui::highContrast?ui::ink:CLR_NONE);write(label,pill,ui::strong,ink,DT_CENTER);x=pill.right+ui::d(8);}}
  if(count&&what==wl::Kind::Storage){
   const int disks=(std::min)(count,4),cells=int(wl::MapCells)/count,label=ui::d(48);
   const int height=(body.bottom-body.top)/disks;
   for(int disk=0;disk<disks&&cells;++disk){
    const RECT row{body.left,body.top+disk*height,body.right,(std::min)(body.top+(disk+1)*height-ui::d(6),body.top+disk*height+ui::d(36))};
    RECT name=row;name.right=row.left+label;write(L"Disk "+std::to_wstring(disk+1),name,ui::captionFont,ui::muted,DT_LEFT);
    for(int i=0;i<cells;++i){
     const int width=row.right-row.left-label;RECT cell{row.left+label+MulDiv(width,i,cells),row.top,row.left+label+MulDiv(width,i+1,cells),row.bottom};
     if(cells<=64)cell.right-=ui::d(2);
     const int state=s.map[disk*cells+i].load();
     fill(cell,state==wl::Bad?bad:state==wl::Read?strong:ui::tintFill());}}
  }else if(count&&what!=wl::Kind::None){
   const int columns=(std::min)(count,(std::max)(8,(count+3)/4)),rows=(count+columns-1)/columns,gap=ui::d(count>64?2:5);
   const int width=body.right-body.left+gap,height=(body.bottom-body.top+gap)/rows;
   float most=0;for(int lane=0;lane<count;++lane)for(float value:history[lane])most=(std::max)(most,value);
   for(int lane=0;lane<count;++lane){
    const int x=lane%columns,y=lane/columns;
    RECT tile{body.left+MulDiv(width,x,columns),body.top+y*height,body.left+MulDiv(width,x+1,columns)-gap,body.top+(y+1)*height-gap};
    const int state=s.lane[lane].load();const bool stuck=pulse.stalled(s,size_t(lane),now);
    const COLORREF tint=state==wl::Faulted?badTint:state==wl::NotLoaded?ui::tintFill():stuck?warnTint:ui::tintAccent();
    const COLORREF edge=state==wl::Faulted?bad:stuck?warn:ui::highContrast?ui::ink:CLR_NONE;
    ui::roundRect(dc,tile,ui::d(4),tint,edge);
    RECT chart=tile;InflateRect(&chart,-ui::d(3),-ui::d(3));
    const bool labelled=tile.right-tile.left>=ui::d(24)&&tile.bottom-tile.top>=ui::d(26);
    if(labelled)chart.top+=ui::d(14);
    if(what==wl::Kind::Memory){
     const int position=state==wl::Finished?2000:int(s.position[lane].load()),wide=chart.right-chart.left;
     RECT written=chart,checked=chart;
     written.right=chart.left+MulDiv(wide,(std::min)(position,1000),1000);
     checked.right=chart.left+MulDiv(wide,(std::max)(position-1000,0),1000);
     fill(written,pale);fill(checked,state==wl::Faulted?bad:strong);
    }else if(state!=wl::NotLoaded&&what==kind&&most>0){
     for(int i=0;i<TileSamples;++i){
      RECT bar=chart;bar.left=chart.left+MulDiv(chart.right-chart.left,i,TileSamples);bar.right=chart.left+MulDiv(chart.right-chart.left,i+1,TileSamples);
      bar.top=chart.bottom-LONG(history[lane][i]/most*float(chart.bottom-chart.top));
      fill(bar,state==wl::Faulted?bad:stuck?warn:i+1==TileSamples?strong:pale);}}
    if(labelled){
     RECT number{tile.left+ui::d(4),tile.top+ui::d(1),tile.right-ui::d(3),tile.top+ui::d(17)};
     const int c=what==wl::Kind::Cpu?s.heat[lane].load():0;
     write(state==wl::NotLoaded?L"Off":std::to_wstring(lane)+(c>0&&tile.right-tile.left>=ui::d(56)?L"  ·  "+std::to_wstring(c)+L"°":L""),number,ui::captionFont,ui::muted,DT_LEFT);}}}

  const RECT line{area.left,area.bottom-ui::d(38),area.right,area.bottom-ui::d(2)};
  RECT base=line;base.top=base.bottom-1;fill(base,ui::hairline());
  const COLORREF heatColor=ui::highContrast?ui::ink:bad;
  const auto pointX=[&](int i){return line.left+2+MulDiv(line.right-line.left-5,i,Samples-1);};
  double most=0;for(double value:trend)most=(std::max)(most,value);
  const bool work=samples&&what==kind&&most>0;
  if(work){
   POINT points[Samples];
   const int first=Samples-samples;
   for(int i=first;i<Samples;++i)points[i]={pointX(i),line.bottom-1-LONG(trend[i]/(most*1.15)*double(line.bottom-line.top))};
   if(samples==1){
    const auto point=points[first];const int radius=(std::max)(1,ui::d(2));
    fill(RECT{point.x-radius,point.y-radius,point.x+radius+1,point.y+radius+1},strong);
   }else{
    HPEN pen=CreatePen(ui::highContrast?PS_DOT:PS_SOLID,ui::highContrast?1:(std::max)(1,ui::d(2)),strong);auto old=SelectObject(dc,pen);
    Polyline(dc,points+first,samples);SelectObject(dc,old);DeleteObject(pen);
   }
  }
  bool temperature=false;
  if(samples&&what==kind){
   const auto pointY=[&](double value){return line.bottom-LONG((std::clamp)(value-20,0.0,90.0)/90.0*double(line.bottom-line.top));};
   HPEN pen=CreatePen(PS_SOLID,(std::max)(1,ui::d(2)),heatColor);auto old=SelectObject(dc,pen);
   for(int i=0;i<Samples;++i){
    if(heat[i]<=0)continue;
    temperature=true;
    if(i>0&&heat[i-1]>0){
     MoveToEx(dc,pointX(i-1),pointY(heat[i-1]),nullptr);
     LineTo(dc,pointX(i),pointY(heat[i]));
    }
    const int x=pointX(i),y=pointY(heat[i]);
    if(i+1==Samples||heat[i+1]<=0)fill(RECT{x-2,y-2,x+3,y+3},heatColor);
   }
   SelectObject(dc,old);DeleteObject(pen);
  }
  const auto legend=[&](int left,int right,COLORREF color,const wchar_t* text,bool dotted){
   const int y=line.top-ui::d(8),mark=ui::d(3);
   for(int i=0;i<3;++i){
    const int x=left+i*2*mark;
    fill(RECT{x,y,x+(dotted?mark:2*mark),y+ui::d(2)},color);
   }
   write(text,RECT{left+ui::d(24),line.top-ui::d(17),right,line.top},ui::captionFont,ui::ink,DT_LEFT);
  };
  const int middle=line.left+(line.right-line.left)/2;
  legend(line.left,middle,strong,what==wl::Kind::Cpu?(work?L"Verified checks/s · relative":L"Verified checks/s · waiting"):(work?L"Throughput · relative":L"Throughput · waiting"),ui::highContrast);
  legend(middle,line.right,heatColor,temperature?L"CPU temperature · 20–110 °C":L"CPU temperature · no reading",false);
 }
};
}
