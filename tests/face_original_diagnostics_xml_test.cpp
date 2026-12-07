#include "../src/face_original_diagnostics_xml.hpp"
#include <cstdio>
#include <string>
using namespace face;
static int failures=0;
static void check(bool value,const char* label){if(!value){std::printf("FAIL %s\n",label);++failures;}}
static std::vector<unsigned char> sample(const std::string& result="Passed",bool duplicate=false){
 std::string run="<TestRun index='0'><Test index='0' name='Register Test'/><Device index='0'><Name>CPU</Name><DeviceType>CPU</DeviceType></Device><TestResult>"+result+"</TestResult><ElapsedTime>5</ElapsedTime><CustomerErrorCode>WCP06</CustomerErrorCode></TestRun>";
 std::string xml="<pcd:diagLog xmlns:pcd='urn:fixture'><DiagInfo><Tests><Description>CPU Register</Description><Result>"+result+"</Result><MultiPassTestRun index='0'><Test index='0' name='Register Test'/><Device index='0'><Name>CPU</Name><DeviceType>CPU</DeviceType></Device></MultiPassTestRun></Tests>"+run+(duplicate?run:"")+"</DiagInfo></pcd:diagLog>";
 return {xml.begin(),xml.end()};
}
int main(){
 Profile profile;profile.id=ProfileId::CpuQuick;profile.title=L"CPU register test";profile.expectedComponent=L"CPU";profile.expectedNativeNames={L"Register Test"};
 auto passed=ParseNativeResults(sample(),profile,0);
 check(passed.error.empty()&&passed.profileMatched&&passed.complete&&passed.tests.size()==1,"matching native diagnostic result");
 check(!passed.tests.empty()&&passed.tests[0].state==TestState::Passed,"native Passed preserved");
 auto failed=ParseNativeResults(sample("Failed"),profile,23);
 check(!failed.tests.empty()&&failed.tests[0].state==TestState::Failed,"hardware failure survives nonzero engine exit");
 for(auto raw:{"Max Time Exceeded","Completed","License Authentication Failed","Test Not Available In Demo","Skipped","Testing In Progress"}){
  auto result=ParseNativeResults(sample(raw),profile,0);
  check(!result.complete&&!result.tests.empty()&&result.tests[0].state!=TestState::Passed,"nonpass result never promoted");
 }
 auto na=ParseNativeResults(sample("Not Applicable"),profile,0);check(!na.tests.empty()&&na.tests[0].state==TestState::NotApplicable&&na.complete,"absent hardware feature is final, not missing coverage");
 auto wrong=profile;wrong.expectedNativeNames={L"Cache Test"};check(!ParseNativeResults(sample(),wrong,0).profileMatched,"profile name correlation required");
 check(!ParseNativeResults(sample(),profile,1).complete,"exit failure prevents complete pass");
 check(!ParseNativeResults(sample("Passed",true),profile,0).error.empty(),"duplicate native run rejected");
 std::string bad="<!DOCTYPE x [<!ENTITY e SYSTEM 'file:///secret'>]><x/>";
 check(!ParseNativeResults({bad.begin(),bad.end()},profile,0).error.empty(),"external XML declarations refused");
 check(!ParseNativeResults({},profile,0).error.empty(),"empty output is not a result");
 Profile stability;stability.key=L"burn-4h";stability.id=ProfileId::Burn4Hours;stability.expectedComponent=L"Burn-in";stability.expectedNativeNames={L"Verified Load"};
 for(auto temperature:{"Skipped","Warning"}){
  std::string xml="<WaymarkDiagnostics schema='1' engine='Waymark diagnostics'><Profile id='burn-4h'><Test component='Burn-in' name='Verified Load' result='Passed'/><Test component='Burn-in' name='Temperature' result='"+std::string(temperature)+"'/></Profile></WaymarkDiagnostics>";
  auto result=ParseNativeResults({xml.begin(),xml.end()},stability,0);
  check(result.profileMatched&&result.complete&&result.tests.size()==2,"Stability temperature stays visible without affecting coverage");
  auto thermal=stability;thermal.expectedNativeNames.push_back(L"Temperature");
  check(ParseNativeResults({xml.begin(),xml.end()},thermal,0).complete==(std::string(temperature)=="Warning"),"planned temperature still affects coverage");
 }
 RunOutput run;run.state=RunState::Completed;run.resultPath=LR"(D:\Profiles\Ada\raw.xml)";run.logDirectory=LR"(D:\Profiles\Ada\private-logs)";
 run.detail=LR"(Actual fixture result at C:)" LR"(\Users\Smith, Alice\result.xml)";
 auto report=FormatReport(profile,run,passed);check(report.find(L"Register Test")!=std::wstring::npos&&report.find(L"WCP06")!=std::wstring::npos&&report.find(L"Ada")==report.npos&&
  report.find(L"Smith, Alice")==report.npos&&report.find(L"%USERPROFILE%")!=report.npos,"report retains actual test and error evidence");
 std::printf("original diagnostic XML: %d failures\n",failures);return failures?1:0;
}
