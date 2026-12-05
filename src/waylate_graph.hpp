#pragma once
#include "waylate_core.hpp"

namespace waylate::graph {
inline constexpr std::size_t none=static_cast<std::size_t>(-1);
enum Series : std::size_t {Wake,Dpc,Isr,Gateway,Internet,Wifi,SeriesCount};

inline Kind kind(Series series){
 return series==Dpc?Kind::Dpc:series==Isr?Kind::Isr:Kind::Wake;
}
inline Series series(Kind kind){
 return kind==Kind::Dpc?Dpc:kind==Kind::Isr?Isr:Wake;
}
inline double value(const Second& b,Series series){
 if(series<=Isr)return b.peak(kind(series)).micros;
 if(series==Gateway)return b.ping.micros;
 if(series==Internet)return b.internet.micros;
 return b.wifi;
}
struct Range {
 double low=-1.0,high=-1.0;
 bool fromPrevious=false;
 bool measured()const{return low>=0.0;}
 void add(double reading){
  low=measured()?std::min(low,reading):reading;
  high=std::max(high,reading);
 }
};
struct Episode {std::size_t first,end,count,peak;};
struct Point {Series series=Wake;std::size_t second=none;double severity=0.0;};
struct Bucket {
 std::size_t first=0,end=0,wake=none,episode=none,symptom=none;
 std::array<Range,SeriesCount> ranges;
 bool cpu=false,weak=false,down=false,roam=false;
 int gateway=0,internet=0;
};
struct Plot {
 std::vector<Bucket> buckets;
 std::vector<Episode> episodes;
 std::array<Point,3> top{};
 std::size_t seconds=0;
 std::size_t at(std::size_t second)const{
  if(second>=seconds||buckets.empty())return none;
  return second*buckets.size()/seconds;
 }
};
inline Plot prepare(const Stats& stats,std::size_t pixels){
 Plot plot;const auto& seconds=stats.seconds();plot.seconds=seconds.size();
 plot.buckets.resize(std::min(pixels,seconds.size()));
 if(plot.buckets.empty())return plot;
 const auto internetWatch=stats.medianInternet()+InternetSpike,wifiMedian=stats.medianWifi();
 const bool gatewayReplies=stats.pingReplies()!=0,internetReplies=stats.internetReplies()!=0;
 std::array<bool,SeriesCount> measured{};
 for(std::size_t i=0;i<seconds.size();++i){
  const auto& b=seconds[i];auto& bucket=plot.buckets[plot.at(i)];
  if(bucket.end==0)bucket.first=i;
  bucket.end=i+1;
  const auto wake=value(b,Wake);
  if(wake>=0.0&&(bucket.wake==none||wake>value(seconds[bucket.wake],Wake)))bucket.wake=i;
  if(wake>=limit(Kind::Wake)){
   if(plot.episodes.empty()||i>plot.episodes.back().end+1||
      (i==plot.episodes.back().end+1&&!seconds[i-1].peak(Kind::Wake).measured())){
    plot.episodes.push_back({i,i+1,1,i});
   }else{
    auto& episode=plot.episodes.back();episode.end=i+1;++episode.count;
    if(wake>value(seconds[episode.peak],Wake))episode.peak=i;
   }
  }
  for(std::size_t n=0;n<SeriesCount;++n){
   const auto series=static_cast<Series>(n);const double reading=value(b,series);
   if(i==bucket.first)bucket.ranges[n].fromPrevious=measured[n]&&reading>=0.0;
   measured[n]=reading>=0.0;
   if(!measured[n])continue;
   bucket.ranges[n].add(reading);
   const double severity=series<=Isr?reading/limit(kind(series)):series==Gateway?reading/PingGood:
      series==Internet?reading/internetWatch:(100.0-reading)/(100.0-WifiWeak);
   if(severity<1.0)continue;
   Point point{series,i,severity};
   for(auto& rank:plot.top)if(point.severity>rank.severity)std::swap(point,rank);
  }
  bucket.cpu|=b.cpuLimit>=0.0&&b.cpuLimit<100.0;
  bucket.weak|=Stats::weakWifi(b,wifiMedian);
  bucket.down|=b.wifiDown;bucket.roam|=b.roamed;
  bucket.gateway=std::max(bucket.gateway,b.pingLost&&gatewayReplies?3:b.ping.micros>=PingGood?2:0);
  bucket.internet=std::max(bucket.internet,b.internetLost&&internetReplies?3:b.internet.micros>=internetWatch?2:0);
 }
 // A compressed column may overlap several episodes. Keep the one with the strongest peak.
 for(std::size_t e=0;e<plot.episodes.size();++e){
  const auto& episode=plot.episodes[e];
  for(auto i=plot.at(episode.first);i<=plot.at(episode.end-1);++i){
   auto& mark=plot.buckets[i].episode;
   if(mark==none||value(seconds[episode.peak],Wake)>value(seconds[plot.episodes[mark].peak],Wake))mark=e;
  }
 }
 for(std::size_t i=0;i<stats.symptoms().size();++i){
  const auto bucket=plot.at(static_cast<std::size_t>(stats.symptoms()[i]));
  if(bucket!=none)plot.buckets[bucket].symptom=i;
 }
 return plot;
}

struct Box {int left=0,top=0,right=0,bottom=0;};
inline Box placeTooltip(Box plot,int leftAnchor,int rightAnchor,int cursorY,int width,int height,int gap){
 const int plotHeight=plot.bottom-plot.top;
 if(height<=0||height>plotHeight)return {};
 const int leftRoom=leftAnchor-gap-plot.left,rightRoom=plot.right-rightAnchor-gap;
 const bool right=rightRoom>=leftRoom;
 const auto quarter=static_cast<long long>(plot.right-plot.left)*plotHeight/4;
 width=std::min({width,std::max(leftRoom,rightRoom),static_cast<int>(quarter/height)});
 if(width<=0)return {};
 const int x=right?rightAnchor+gap:leftAnchor-gap-width;
 const int y=std::clamp(cursorY-height/2,plot.top,plot.bottom-height);
 return {x,y,x+width,y+height};
}
}

