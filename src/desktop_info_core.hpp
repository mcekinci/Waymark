#pragma once
// Public Desktop types/pure constructors only: safe after windows.h, no Winsock/provider headers.
#include <windows.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>
namespace desktop_info {
enum class Field:std::uint32_t {ComputerName=1,Windows=2,CPU=4,Memory=8,Storage=16,Network=32,User=64,ModelSerial=128,ServicePack=256,BootMode=512,RunningProcesses=1024,IEProxyStatus=2048,Workgroup=4096,RamDrive=8192};
constexpr std::uint32_t allFields=0x1fff;
constexpr std::size_t maxString=4096,maxBuffer=1024*1024,maxNetworkText=65536;
enum class Context {Windows,PE,Unknown};
struct Platform {Context context=Context::Unknown;DWORD error=0;};
enum class Status {Available,NotApplicable,Unavailable,Partial};
enum class ErrorKind {Win32,NtStatus,Winsock};
struct Fact {Field field=Field::Windows;Status status=Status::Unavailable;std::wstring label,text;DWORD error=0;ErrorKind errorKind=ErrorKind::Win32;};
struct Snapshot {Platform platform;std::vector<Fact> facts;DWORD error=0;bool canceled=false;};
using Cancel=std::function<bool()>; // true cancels; never a UI callback
constexpr std::array<Field,13> fieldOrder{Field::Windows,Field::ServicePack,Field::BootMode,Field::RunningProcesses,Field::ComputerName,Field::Workgroup,Field::User,Field::Network,Field::IEProxyStatus,Field::CPU,Field::Memory,Field::Storage,Field::ModelSerial};
inline const wchar_t* label(Field f,Context context=Context::Windows){switch(f){case Field::Windows:return context==Context::PE?L"Built on":L"Windows Version";case Field::ComputerName:return L"Computer Name";case Field::CPU:return L"Processor";case Field::Memory:return L"System RAM";case Field::Storage:return L"System-volume storage";case Field::Network:return L"Network / IP addresses";case Field::User:return L"User Name";case Field::ModelSerial:return L"Model / serial (firmware)";case Field::ServicePack:return L"Service Pack";case Field::BootMode:return L"System Boot Mode";case Field::RunningProcesses:return L"Running Processes";case Field::IEProxyStatus:return L"IE Proxy Status";case Field::Workgroup:return L"Workgroup Name";case Field::RamDrive:return L"RAM Drive (X:)";}return L"Unknown";}
inline Fact fact(Field f,Status status,std::wstring text={},DWORD error=0,ErrorKind kind=ErrorKind::Win32){return {f,status,label(f),std::move(text),error,kind};}
inline Fact failed(Field f,DWORD error,ErrorKind kind=ErrorKind::Win32){return fact(f,Status::Unavailable,{},error?error:ERROR_GEN_FAILURE,kind);}
struct Identity {std::wstring manufacturer,model,serial;};
DWORD parseSmbios(const std::vector<BYTE>& bytes,Identity& out);
Platform detectPlatform();
// Synchronous worker-only collection. Mask0 does not query anything; true callback return cancels.
Snapshot collect(std::uint32_t selected,const Cancel& cancel = {});
}
