#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <set>
#pragma comment(lib,"version.lib")
namespace recovery_metadata {
struct Image {WORD machine=0;DWORD major=0,minor=0,build=0,revision=0;};
inline bool ReadImage(const std::wstring& path,Image& out){
 HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);if(h==INVALID_HANDLE_VALUE)return false;
 IMAGE_DOS_HEADER dos{};DWORD got=0;bool ok=ReadFile(h,&dos,sizeof(dos),&got,nullptr)&&got==sizeof(dos)&&dos.e_magic==IMAGE_DOS_SIGNATURE&&dos.e_lfanew>=sizeof(dos)&&dos.e_lfanew<16*1024*1024;
 DWORD signature=0;IMAGE_FILE_HEADER header{};if(ok){SetFilePointer(h,dos.e_lfanew,nullptr,FILE_BEGIN);ok=ReadFile(h,&signature,4,&got,nullptr)&&signature==IMAGE_NT_SIGNATURE&&ReadFile(h,&header,sizeof(header),&got,nullptr)&&got==sizeof(header);}
 DWORD dummy=0,size=ok?GetFileVersionInfoSizeW(path.c_str(),&dummy):0;std::vector<BYTE> data(size);VS_FIXEDFILEINFO* version=nullptr;UINT bytes=0;
 ok=ok&&size&&GetFileVersionInfoW(path.c_str(),0,size,data.data())&&VerQueryValueW(data.data(),L"\\",(void**)&version,&bytes)&&bytes>=sizeof(*version)&&version->dwSignature==0xfeef04bd;
 if(ok){out.machine=header.Machine;out.major=HIWORD(version->dwFileVersionMS);out.minor=LOWORD(version->dwFileVersionMS);out.build=HIWORD(version->dwFileVersionLS);out.revision=LOWORD(version->dwFileVersionLS);}CloseHandle(h);return ok;
}
inline std::wstring Describe(const Image& i){return (i.machine==IMAGE_FILE_MACHINE_AMD64?L"x64 ":i.machine==IMAGE_FILE_MACHINE_I386?L"x86 ":i.machine==IMAGE_FILE_MACHINE_ARM64?L"ARM64 ":L"Unknown architecture ")+std::to_wstring(i.major)+L"."+std::to_wstring(i.minor)+L"."+std::to_wstring(i.build)+L"."+std::to_wstring(i.revision);}
inline bool ToolSupports(const Image& target,const Image& tool,DWORD hostBuild,WORD hostMachine,bool pe,std::wstring& error){
 if(!target.machine||!tool.machine||!target.build||!tool.build||!hostBuild){error=L"Target, tool or host version is unknown.";return false;}
 if(target.machine!=hostMachine||tool.machine!=hostMachine){error=L"This build requires matching native target, servicing tool and host architectures. Cross-architecture servicing is not offered.";return false;}
 if(hostBuild<10240 || tool.major!=10 || target.major<6 || (target.major==6&&target.minor<1)){error=L"This servicing environment or target family is outside this build's supported matrix.";return false;}
 if(hostBuild>=22000 && target.build<9600){error=L"A Windows 11 servicing environment does not support this older target. Use an appropriate Windows 10 servicing environment.";return false;}
 if(tool.build<target.build){error=L"The servicing tool is older than the target image. Use an appropriate newer native servicing environment.";return false;}
 (void)pe;return true;
}
inline std::wstring RegText(HKEY root,const wchar_t* key,const wchar_t* name){wchar_t text[512]{};DWORD bytes=sizeof(text);return RegGetValueW(root,key,name,RRF_RT_REG_SZ,nullptr,text,&bytes)==ERROR_SUCCESS?text:L"";}
struct SourceFacts {std::wstring edition,type;DWORD revision=0;std::set<std::wstring> languages;bool known=false;};
struct DirectoryIdentity {std::wstring volume;DWORD serial=0;ULONGLONG index=0;};
inline bool SameDirectoryIdentity(const DirectoryIdentity& a,const DirectoryIdentity& b){return !a.volume.empty()&&!b.volume.empty()&&CompareStringOrdinal(a.volume.c_str(),-1,b.volume.c_str(),-1,TRUE)==CSTR_EQUAL&&a.serial==b.serial&&a.index==b.index;}
inline DirectoryIdentity ReadDirectoryIdentity(const std::wstring& path){
 DirectoryIdentity out;HANDLE h=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);if(h==INVALID_HANDLE_VALUE)return out;
 BY_HANDLE_FILE_INFORMATION info{};wchar_t final[32768]{};DWORD n=GetFinalPathNameByHandleW(h,final,32768,FILE_NAME_NORMALIZED|VOLUME_NAME_GUID);
 if(n&&n<32768&&GetFileInformationByHandle(h,&info)&&(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)){std::wstring name(final,n);auto end=name.find(L"}\\");if(end!=name.npos){out.volume=name.substr(0,end+1);out.serial=info.dwVolumeSerialNumber;out.index=(ULONGLONG(info.nFileIndexHigh)<<32)|info.nFileIndexLow;}}
 CloseHandle(h);return out;
}
inline bool RunningDirectory(const std::wstring& path){
 wchar_t running[32768]{};UINT n=GetWindowsDirectoryW(running,32768);return n&&n<32768&&SameDirectoryIdentity(ReadDirectoryIdentity(path),ReadDirectoryIdentity(running));
}
inline SourceFacts FactsFromKeys(HKEY software,const wchar_t* versionPath,HKEY system,const wchar_t* languagePath){
 SourceFacts out;out.edition=RegText(software,versionPath,L"EditionID");out.type=RegText(software,versionPath,L"InstallationType");DWORD size=sizeof(out.revision);bool revision=RegGetValueW(software,versionPath,L"UBR",RRF_RT_REG_DWORD,nullptr,&out.revision,&size)==ERROR_SUCCESS;
 HKEY languages=nullptr;if(RegOpenKeyExW(system,languagePath,0,KEY_READ,&languages)==ERROR_SUCCESS){for(DWORD i=0;;++i){wchar_t name[128];DWORD length=128;LONG status=RegEnumKeyExW(languages,i,name,&length,nullptr,nullptr,nullptr,nullptr);if(status==ERROR_NO_MORE_ITEMS)break;if(status!=ERROR_SUCCESS){out.languages.clear();break;}out.languages.insert(name);}RegCloseKey(languages);}
 out.known=revision&&!out.edition.empty()&&!out.type.empty()&&!out.languages.empty();return out;
}
inline SourceFacts ReadSourceFacts(const std::wstring& windows){
 // Running hives already have an authoritative mounted view. RegLoadAppKey on
 // their backing files can fail even when the live keys are readable.
 if(RunningDirectory(windows)){HKEY software=nullptr;if(RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SOFTWARE",0,KEY_READ|KEY_WOW64_64KEY,&software)!=ERROR_SUCCESS)return {};auto out=FactsFromKeys(software,L"Microsoft\\Windows NT\\CurrentVersion",HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\MUI\\UILanguages");RegCloseKey(software);return out;}
 SourceFacts out;HKEY software=nullptr,system=nullptr;
 if(RegLoadAppKeyW((windows+L"\\System32\\config\\SOFTWARE").c_str(),&software,KEY_READ,REG_PROCESS_APPKEY,0)!=ERROR_SUCCESS)return out;
 if(RegLoadAppKeyW((windows+L"\\System32\\config\\SYSTEM").c_str(),&system,KEY_READ,REG_PROCESS_APPKEY,0)!=ERROR_SUCCESS){RegCloseKey(software);return out;}
 DWORD current=0,size=sizeof(current);bool selected=RegGetValueW(system,L"Select",L"Current",RRF_RT_REG_DWORD,nullptr,&current,&size)==ERROR_SUCCESS;wchar_t path[100]{};swprintf_s(path,L"ControlSet%03lu\\Control\\MUI\\UILanguages",current);
 if(selected)out=FactsFromKeys(software,L"Microsoft\\Windows NT\\CurrentVersion",system,path);
 RegCloseKey(system);RegCloseKey(software);return out;
}
inline bool SourceSupports(const Image& target,const Image& source,const SourceFacts& t,const SourceFacts& s,std::wstring& error){
 if(!t.known||!s.known){error=L"Repair-source edition, cumulative-update level or installed languages could not be verified from the read-only hives.";return false;}
 if(target.machine!=source.machine||target.major!=source.major||target.minor!=source.minor||target.build!=source.build||source.revision<target.revision||s.revision<t.revision||t.edition!=s.edition||t.type!=s.type){error=L"Repair source must match architecture, OS build, edition and installation type, with an equal or newer cumulative-update level.";return false;}
 for(const auto& language:t.languages)if(!s.languages.count(language)){error=L"Repair source lacks a target language pack.";return false;}return true;
}
}
