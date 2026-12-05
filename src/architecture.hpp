#pragma once
#include <cwchar>

enum class SuiteArchitecture { Unknown, X86, X64, Arm64 };
inline SuiteArchitecture ArchitectureFromMachine(unsigned short machine){
 return machine==0x014c?SuiteArchitecture::X86:machine==0x8664?SuiteArchitecture::X64:machine==0xaa64?SuiteArchitecture::Arm64:SuiteArchitecture::Unknown;
}

// Call IsWow64Process2 dynamically so the launcher also loads on older x86/x64
// Windows. Its native-machine output, not process bitness, selects the payload.
inline SuiteArchitecture DetectArchitecture(decltype(&::GetProcAddress) resolve,decltype(&::GetModuleHandleW) module){
 HMODULE kernel=module(L"kernel32.dll");if(!kernel)return SuiteArchitecture::Unknown;
 using Probe=BOOL(WINAPI*)(HANDLE,USHORT*,USHORT*);
 auto probe=reinterpret_cast<Probe>(resolve(kernel,"IsWow64Process2"));
 if(probe){USHORT process=0,native=0;if(!probe(reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-1)),&process,&native))return SuiteArchitecture::Unknown;return ArchitectureFromMachine(native);}
 auto system=reinterpret_cast<decltype(&::GetNativeSystemInfo)>(resolve(kernel,"GetNativeSystemInfo"));
 if(!system)return SuiteArchitecture::Unknown;
 SYSTEM_INFO info={};system(&info);
 return info.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_INTEL?SuiteArchitecture::X86:
  info.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_AMD64?SuiteArchitecture::X64:
  info.wProcessorArchitecture==PROCESSOR_ARCHITECTURE_ARM64?SuiteArchitecture::Arm64:SuiteArchitecture::Unknown;
}

inline const wchar_t* ArchitectureRoute(SuiteArchitecture architecture,unsigned route){
 if(architecture==SuiteArchitecture::X64){
  if(route==0)return L"Apps\\Legacy\\X64\\WaymarkHome.exe";
  if(route==5||route==6)return L"Apps\\Files\\X64\\WaymarkFileManager.exe";
  if(route==9)return L"Apps\\Legacy\\X64\\Processes\\WaymarkProcesses.exe";
 }else if(architecture==SuiteArchitecture::X86){
  if(route==0)return L"Apps\\Legacy\\X86\\WaymarkHome.exe";
  if(route==5||route==6)return L"Apps\\Files\\X86\\WaymarkFileManager.exe";
  if(route==9)return L"Apps\\Legacy\\X86\\Processes\\WaymarkProcesses.exe";
 }
 return nullptr;
}
inline const wchar_t* DashboardRoute(SuiteArchitecture architecture){
 return architecture==SuiteArchitecture::X64?L"Apps\\Legacy\\X64\\WaymarkHome.exe":
  architecture==SuiteArchitecture::X86?L"Apps\\Legacy\\X86\\WaymarkHome.exe":nullptr;
}
template<class Files> inline const wchar_t* PayloadRoute(SuiteArchitecture architecture,unsigned route,const Files& files){
 if(route==0)if(const auto dashboard=DashboardRoute(architecture))for(const auto& file:files)if(!std::wcscmp(file.name,dashboard))return file.name;
 const auto target=ArchitectureRoute(architecture,route);
 if(route!=9||!target)return target;
 for(const auto& file:files)if(!std::wcscmp(file.name,target))return file.name;
 return nullptr;
}
