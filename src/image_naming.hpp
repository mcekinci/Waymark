#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <string>
#include <stdexcept>
#include <functional>
#include <cwctype>
#pragma comment(lib,"bcrypt.lib")
namespace image_naming {
// C:\Images on Windows. WinPE has no C: of its own and X: is a RAM disk, so there the default is an existing \Images
// folder on a writable fixed or removable drive, else that drive's \Images, else C:\Images.
inline std::wstring defaultFolder(){HKEY key{};const bool pe=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"SYSTEM\\CurrentControlSet\\Control\\MiniNT",0,KEY_READ,&key)==ERROR_SUCCESS;if(key)RegCloseKey(key);
 if(!pe)return L"C:\\Images";std::wstring first;DWORD previous=0;SetThreadErrorMode(SEM_FAILCRITICALERRORS,&previous); // an empty card reader must not raise a "no disk" box
 for(wchar_t letter=L'C';letter<=L'Z';++letter){if(letter==L'X')continue;const std::wstring root{letter,L':',L'\\'};const UINT type=GetDriveTypeW(root.c_str());DWORD flags=0;
  if((type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE)||!GetVolumeInformationW(root.c_str(),nullptr,0,nullptr,nullptr,&flags,nullptr,0)||(flags&FILE_READ_ONLY_VOLUME))continue;
  const auto images=root+L"Images";const DWORD a=GetFileAttributesW(images.c_str());if(a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_DIRECTORY)){SetThreadErrorMode(previous,nullptr);return images;}if(first.empty())first=images;}
 SetThreadErrorMode(previous,nullptr);return first.empty()?L"C:\\Images":first;}
constexpr const wchar_t* defaultPattern=L"{ID}-{NAME}-{DATE}"; // image number, the custom name, the capture date
inline void validPart(const std::wstring& value){
 if(value.empty()||value.back()==L'.'||value.back()==L' ')throw std::runtime_error("Image names cannot be empty or end with a dot or space.");
 for(wchar_t c:value)if(c<32||std::wstring(L"<>:\"/\\|?*").find(c)!=std::wstring::npos)throw std::runtime_error("Image names cannot contain control characters or <>:\"/\\|?*.");
}
inline void validateBasename(const std::wstring& value){
 validPart(value);if(value.size()>200)throw std::runtime_error("Image filename must fit within 200 characters including its extension.");
 auto stem=value.substr(0,value.find(L'.'));while(!stem.empty()&&stem.back()==L' ')stem.pop_back();for(auto&c:stem)c=static_cast<wchar_t>(towupper(c));
 bool deviceDigit=stem.size()==4&&((stem[3]>=L'1'&&stem[3]<=L'9')||stem[3]==L'\u00b9'||stem[3]==L'\u00b2'||stem[3]==L'\u00b3');
 bool numbered=deviceDigit&&(stem.substr(0,3)==L"COM"||stem.substr(0,3)==L"LPT");
 if(numbered||stem==L"CON"||stem==L"PRN"||stem==L"AUX"||stem==L"NUL"||stem==L"CONIN$"||stem==L"CONOUT$")throw std::runtime_error("Choose a filename other than a reserved Windows device name.");
}
// `file` when it is free, else name-2.wimg ... name-99.wimg (the extension stays); `taken` asks the caller's folder.
inline std::wstring unique(const std::wstring& file,const std::function<bool(const std::wstring&)>& taken){
 if(!taken(file))return file;const auto dot=file.rfind(L'.');const auto stem=file.substr(0,dot),extension=dot==std::wstring::npos?std::wstring():file.substr(dot);
 for(int n=2;n<100;++n){auto candidate=stem+L"-"+std::to_wstring(n)+extension;if(!taken(candidate))return candidate;}
 throw std::runtime_error("Ninety-nine images already use this name today. Choose another name.");
}
inline std::wstring randomId(){
 ULONG value=0;if(BCryptGenRandom(nullptr,reinterpret_cast<PUCHAR>(&value),sizeof(value),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)throw std::runtime_error("Cannot generate an image ID.");
 return std::to_wstring(10000000u+value%90000000u);
}
inline std::wstring filename(const std::wstring& id,const std::wstring& name,const std::wstring& pattern,const SYSTEMTIME& time,unsigned sequence=1){
 if(id.size()!=8||id.find_first_not_of(L"0123456789")!=std::wstring::npos)throw std::runtime_error("Image ID must contain eight digits.");
 if(pattern.empty()||pattern.size()>240)throw std::runtime_error("Enter a filename pattern of at most 240 characters.");
 // The name is optional: without one, {NAME} and one separator next to it are left out.
 std::wstring layout=pattern;if(name.empty()){for(size_t at;(at=layout.find(L"{NAME}"))!=std::wstring::npos;){size_t from=at,to=at+6;if(to<layout.size()&&std::wstring(L"-_ .").find(layout[to])!=std::wstring::npos)++to;else if(from>0&&std::wstring(L"-_ .").find(layout[from-1])!=std::wstring::npos)--from;layout.erase(from,to-from);}if(layout.empty())layout=L"{ID}";}else validPart(name);
 wchar_t date[32]{},clock[32]{},seq[16]{};swprintf_s(seq,L"%03u",sequence);swprintf_s(date,L"%04u-%02u-%02u",time.wYear,time.wMonth,time.wDay);swprintf_s(clock,L"%02u%02u%02u",time.wHour,time.wMinute,time.wSecond);
 std::wstring output;
 for(size_t i=0;i<layout.size();){
  if(layout[i]==L'}')throw std::runtime_error("Unmatched brace in image filename layout.");
  if(layout[i]!=L'{'){output+=layout[i++];continue;}
  auto end=layout.find(L'}',i+1);if(end==std::wstring::npos)throw std::runtime_error("Unmatched brace in image filename layout.");
  auto token=layout.substr(i,end-i+1);if(token==L"{ID}")output+=id;else if(token==L"{NAME}")output+=name;else if(token==L"{DATE}")output+=date;else if(token==L"{TIME}")output+=clock;else if(token==L"{SEQ}")output+=seq;else throw std::runtime_error("Supported filename tokens: {ID}, {NAME}, {DATE}, {TIME}, {SEQ}.");i=end+1;
 }
 // Reserve component space for the image writer's PID/tick staging suffix.
 validPart(output);validateBasename(output+L".wimg");
 return output+L".wimg";
}
}
