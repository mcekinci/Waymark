#pragma once
#include "home_update_preferences.hpp"
#include "../resources/build_version.hpp"
#include <chrono>
#include <cstring>
#include <netlistmgr.h>
#include <winhttp.h>
#pragma comment(lib,"ole32.lib")

namespace home_updates {
inline bool windowsOnline() {
 if(FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)))return false;
 INetworkListManager* network=nullptr;
 NLM_CONNECTIVITY connection=NLM_CONNECTIVITY_DISCONNECTED;
 if(SUCCEEDED(CoCreateInstance(__uuidof(NetworkListManager),nullptr,CLSCTX_ALL,
                              IID_PPV_ARGS(&network)))){
  network->GetConnectivity(&connection);
  network->Release();
 }
 CoUninitialize();
 return (connection&(NLM_CONNECTIVITY_IPV4_INTERNET|NLM_CONNECTIVITY_IPV6_INTERNET))!=0;
}
struct WinHttpApi {
 HMODULE module=LoadLibraryExW(L"winhttp.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
 decltype(&::WinHttpCloseHandle) CloseHandle=nullptr;
 decltype(&::WinHttpOpen) Open=nullptr;
 decltype(&::WinHttpSetTimeouts) SetTimeouts=nullptr;
 decltype(&::WinHttpConnect) Connect=nullptr;
 decltype(&::WinHttpOpenRequest) OpenRequest=nullptr;
 decltype(&::WinHttpSetOption) SetOption=nullptr;
 decltype(&::WinHttpSendRequest) SendRequest=nullptr;
 decltype(&::WinHttpReceiveResponse) ReceiveResponse=nullptr;
 decltype(&::WinHttpQueryHeaders) QueryHeaders=nullptr;
 decltype(&::WinHttpReadData) ReadData=nullptr;
 template<class Function> Function resolve(const char* name) const {
  if(!module)return nullptr;
  const auto address=GetProcAddress(module,name);
  static_assert(sizeof(Function)==sizeof(address));
  Function result{};
  memcpy(&result,&address,sizeof(result));
  return result;
 }
 WinHttpApi(){
  CloseHandle=resolve<decltype(CloseHandle)>("WinHttpCloseHandle");
  Open=resolve<decltype(Open)>("WinHttpOpen");
  SetTimeouts=resolve<decltype(SetTimeouts)>("WinHttpSetTimeouts");
  Connect=resolve<decltype(Connect)>("WinHttpConnect");
  OpenRequest=resolve<decltype(OpenRequest)>("WinHttpOpenRequest");
  SetOption=resolve<decltype(SetOption)>("WinHttpSetOption");
  SendRequest=resolve<decltype(SendRequest)>("WinHttpSendRequest");
  ReceiveResponse=resolve<decltype(ReceiveResponse)>("WinHttpReceiveResponse");
  QueryHeaders=resolve<decltype(QueryHeaders)>("WinHttpQueryHeaders");
  ReadData=resolve<decltype(ReadData)>("WinHttpReadData");
 }
 ~WinHttpApi(){if(module)FreeLibrary(module);}
 explicit operator bool() const {
  return CloseHandle&&Open&&SetTimeouts&&Connect&&OpenRequest&&
         SetOption&&SendRequest&&ReceiveResponse&&QueryHeaders&&ReadData;
 }
};
struct InternetHandle {
 HINTERNET handle;
 const WinHttpApi& http;
 ~InternetHandle(){if(handle)http.CloseHandle(handle);}
};
inline Result requestRelease(const wchar_t* resource,bool list) {
 const WinHttpApi http;
 if(!http)return {};
 constexpr int timeout=5000;
 const auto started=GetTickCount64();
 const wchar_t userAgent[]=L"Waymark/" WAYMARK_VERSION_TEXT;
 InternetHandle session{http.Open(userAgent,WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0),http};
 if(!session.handle&&GetLastError()==ERROR_INVALID_PARAMETER)
  session.handle=http.Open(userAgent,WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                             WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0);
 if(!session.handle||!http.SetTimeouts(session.handle,timeout,timeout,timeout,timeout))return {};
 InternetHandle connection{http.Connect(session.handle,L"api.github.com",INTERNET_DEFAULT_HTTPS_PORT,0),http};
 if(!connection.handle)return {};
 InternetHandle request{http.OpenRequest(connection.handle,L"GET",resource,
     nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE),http};
 if(!request.handle)return {};
 DWORD disable=WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_REDIRECTS;
 DWORD logon=WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
 if(!http.SetOption(request.handle,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable))||
    !http.SetOption(request.handle,WINHTTP_OPTION_AUTOLOGON_POLICY,&logon,sizeof(logon))||
    !http.SendRequest(request.handle,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0)||
    !http.ReceiveResponse(request.handle,nullptr))return {};
 DWORD status=0, size=sizeof(status);
 if(!http.QueryHeaders(request.handle,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                         WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX))return {};
 if(status!=200)return {list?State::Error:responseState(status)};
 std::string bytes;
 char buffer[8192];
 for(;;){
  DWORD read=0;
  if(GetTickCount64()-started>=timeout||!http.ReadData(request.handle,buffer,sizeof(buffer),&read))return {};
  if(!read)break;
  if(read>maxResponse-bytes.size())return {};
  bytes.append(buffer,read);
 }
 return list?parseReleaseList(bytes,WAYMARK_VERSION_ASCII):parse(bytes,WAYMARK_VERSION_ASCII);
}
inline Result latestRelease(){
 auto latest=requestRelease(L"/repos/" WAYMARK_PUBLIC_REPOSITORY L"/releases/latest",false);
 if(latest.state!=State::NoReleases)return latest;
 return requestRelease(L"/repos/" WAYMARK_PUBLIC_REPOSITORY L"/releases?per_page=5",true);
}
inline std::int64_t nowMs() {
 return std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
}
inline constexpr std::int64_t reservationLifetime=60000;
inline std::int64_t reservation(const std::wstring& path) {
 wchar_t text[32]{};
 GetPrivateProfileStringW(L"HomeUpdates",L"Reservation",L"",text,_countof(text),path.c_str());
 wchar_t* end=nullptr;
 const auto time=_wcstoi64(text,&end,10);
 return end!=text&&!*end&&time>0?time:0;
}
inline std::int64_t reservationDelay(const std::wstring& path,std::int64_t now) {
 const auto started=reservation(path);
 if(!started)return 0;
 if(now<started)return started-now<=reservationLifetime?reservationLifetime:0;
 return now-started<reservationLifetime?reservationLifetime-(now-started):0;
}
template<class Clock,class Fetch>
std::optional<Result> checkWithReservation(const std::wstring& path,bool manual,Clock clock,Fetch fetch) {
 std::int64_t attempt=0;
 {
  portable_settings::Lock lock;
  Preferences preferences;
  if(!lock.error&&readPreferences(path,preferences)){
   const auto time=clock();
   if(!manual&&(!preferences.automatic||automaticDelay(preferences,time)||
                reservationDelay(path,time)))return {};
   const auto previous=reservation(path);
   attempt=time>previous?time:previous<INT64_MAX?previous+1:0;
   if(!attempt||!WritePrivateProfileStringW(L"HomeUpdates",L"Reservation",
                                          std::to_wstring(attempt).c_str(),path.c_str()))attempt=0;
  }
 }
 if(!attempt&&!manual)return Result{};
 Result checked=fetch();
 checked.checkedMs=clock();
 if(!attempt)return checked;
 portable_settings::Lock lock;
 Preferences preferences;
 if(!lock.error&&reservation(path)==attempt&&readPreferences(path,preferences)){
  preferences.checkedMs=checked.checkedMs;
  preferences.result=checked.state;
  preferences.legacyResult=false;
  if(onlineSuccess(checked.state)){
   preferences.successfulMs=checked.checkedMs;
   preferences.version=checked.version;
   preferences.url=checked.url;
   preferences.notes=checked.notes;
   preferences.published=checked.published;
  }
  if(savePreferences(path,preferences))
   WritePrivateProfileStringW(L"HomeUpdates",L"Reservation",nullptr,path.c_str());
 }
 return checked;
}
inline std::optional<Result> checkWindows(bool manual,bool pe) {
 if(pe)return {};
 return checkWithReservation(waymark_local::settingsFile(),manual,nowMs,[]{
  return windowsOnline()?latestRelease():Result{State::Offline};
 });
}
}
