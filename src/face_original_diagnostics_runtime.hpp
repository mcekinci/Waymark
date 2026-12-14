#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <functional>
#include <optional>
#include <string>
#include <vector>
namespace face {
// Mirrors the original FACE PC-Doctor scripts CPU, RAM, HDD and System Quick/Thorough.
enum class ProfileId { CpuQuick, CpuThorough, RamQuick, RamThorough, HddQuick, HddThorough, SystemQuick, SystemThorough, BatteryCheck, BurnThermal, BurnHour, Burn4Hours, Burn8Hours };
struct Profile {
 ProfileId id=ProfileId::CpuQuick;
 std::wstring title,description,coverage;
 std::wstring engine=L"Waymark diagnostics";
 bool available=false;
 std::wstring unavailableReason;
 std::wstring expectedComponent;
 std::vector<std::wstring> expectedNativeNames;
 std::wstring key;  // XML profile id
};
// One Burn-in sample for the run graph; values of 0 or less were not read.
struct Point {float second=0,cpu=0,mhz=0,watts=0;bool held=false,loaded=false;};
enum class RunState { Completed, Canceled, TimedOut, Unavailable, Failed };
struct RunOutput {
 RunState state=RunState::Unavailable;
 DWORD processExit=ERROR_NOT_SUPPORTED;
 std::wstring detail,resultPath,logDirectory;
 std::vector<unsigned char> rawXml;
 std::vector<struct Point> timeline; // Burn-in only: one point per sample
};
using Progress=std::function<void(const std::wstring&)>;
// Reads current runtime/evidence availability; does not start diagnostics.
std::vector<Profile> GetProfiles();
// Executes the explicit selected profile using the runtime-owned bounded job.
RunOutput RunProfile(ProfileId profile,HANDLE cancel,const Progress& progress,std::optional<double> roomC={});
}
