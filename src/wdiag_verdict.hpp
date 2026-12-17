#pragma once
// The one-line verdict above the WDIAG results: Pass, Warning or Fail per area, and the previous run's on this PC.
#include "face_original_diagnostics_xml.hpp"
#include <array>
#include <cstdio>
#include <string>
namespace wdiag_verdict {
enum Level {Unset=-1,Pass,Incomplete,Warn,Fail};
constexpr int Areas=5;
inline const wchar_t* areaName(int a){static const wchar_t* const names[Areas]={L"CPU",L"Cooling",L"Memory",L"Disks",L"Hardware errors"};return names[a];}
inline const wchar_t* levelName(int l){return l==Pass?L"passed":l==Incomplete?L"incomplete":l==Warn?L"warning":L"failed";}
// Battery and anything unknown has no area.
inline int areaOf(const std::wstring& component,const std::wstring& name){
 if(name==L"Temperature"||name==L"Windows Performance Limit")return 1;
 if(name==L"Hardware Error Events")return 4;
 if(component==L"Memory")return 2;
 if(component==L"Storage")return 3;
 return component==L"CPU"||component==L"Burn-in"?0:-1;}
struct Verdict {
 std::array<int,Areas> level{};unsigned long long when=0;
 Verdict(){level.fill(Unset);}
 bool any()const{for(int l:level)if(l!=Unset)return true;return false;}
 // Not applicable is final and says nothing about health; stopped, timed-out or unavailable tests are incomplete.
 void add(const face::TestFinding& t){
  const int a=areaOf(t.component,t.name);if(a<0||t.state==face::TestState::NotApplicable)return;
  const int l=t.state==face::TestState::Passed?Pass:t.state==face::TestState::Warning?Warn:t.state==face::TestState::Failed?Fail:Incomplete;
  if(l>level[size_t(a)])level[size_t(a)]=l;}
 std::wstring line()const{std::wstring s;for(int a=0;a<Areas;++a)if(level[size_t(a)]!=Unset){if(!s.empty())s+=L" · ";s+=std::wstring(areaName(a))+L" "+levelName(level[size_t(a)]);}return s;}
};
inline std::string encode(const Verdict& v){char text[128];const int n=sprintf_s(text,"verdict 1 %llu %d %d %d %d %d end\r\n",v.when,v.level[0],v.level[1],v.level[2],v.level[3],v.level[4]);return std::string(text,size_t(n>0?n:0));}
inline bool decode(const std::string& text,Verdict& v){
 Verdict read;char tail[8]{};
 if(sscanf_s(text.c_str(),"verdict 1 %llu %d %d %d %d %d %7s",&read.when,&read.level[0],&read.level[1],&read.level[2],&read.level[3],&read.level[4],tail,unsigned(sizeof(tail)))!=7||std::string(tail)!="end")return false;
 for(int l:read.level)if(l<Unset||l>Fail)return false;
 v=read;return read.any();}
}
