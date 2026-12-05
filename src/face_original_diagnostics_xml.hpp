#pragma once
#include "face_original_diagnostics_runtime.hpp"
namespace face {
// NotApplicable: the hardware lacks the feature (e.g. AVX2); final, not missing coverage.
enum class TestState { Passed, Failed, Warning, NotTested, Running, Canceled, TimedOut, Unavailable, NotApplicable };
struct TestFinding {
 std::wstring component,name,deviceName,resultRaw,errorCode,hwLocator,osLocator,detail;
 unsigned deviceIndex=0,testIndex=0,runIndex=0;
 std::wstring elapsedRaw;
 TestState state=TestState::Unavailable;
};
struct Findings {
 std::wstring description,engine,overallRaw,error;
 bool profileMatched=false,complete=false;
 std::vector<TestFinding> tests;
};
const wchar_t* StateLabel(TestState state);
Findings ParseNativeResults(const std::vector<unsigned char>& xml,const Profile& profile,DWORD processExit);
std::wstring FormatReport(const Profile& profile,const RunOutput& run,const Findings& findings);
}
