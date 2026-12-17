#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../src/window_identifier.hpp"
#include "../src/network_drives.hpp"
#include "../src/product_keys.hpp"
#include "../src/pe_keyboard.hpp"
#include <cassert>
#include <cstdio>

static DWORD observedFlags=0;
static unsigned calls=0;
static int keyboardChoice=IDCANCEL,appliedLayout=-1;
static HRESULT WINAPI keyboardDialog(const TASKDIALOGCONFIG* dialog,int* button,int* radio,BOOL*){
 if(radio){
  assert(dialog->cRadioButtons==3&&dialog->nDefaultRadioButton==111&&dialog->nDefaultButton==IDCANCEL);
  *button=keyboardChoice;*radio=112;
 }else *button=IDOK;
 return S_OK;
}
static DWORD applyKeyboardFixture(int selected){appliedLayout=selected;return ERROR_SUCCESS;}
static LSTATUS WINAPI offlineKeyFixture(HKEY key,LPCWSTR path,LPCWSTR name,DWORD flags,LPDWORD,PVOID data,LPDWORD bytes){
 assert(key==reinterpret_cast<HKEY>(1)&&!wcscmp(path,product_keys::offlineVersion)&&!wcscmp(name,L"DigitalProductId"));
 assert(flags==RRF_RT_REG_BINARY&&*bytes>=67);
 memset(data,0,67);static_cast<BYTE*>(data)[52]=1;*bytes=67;
 return ERROR_SUCCESS;
}
static DWORD WINAPI addFixture(HWND,LPNETRESOURCEW resource,LPCWSTR password,LPCWSTR user,DWORD flags){
 ++calls;observedFlags=flags;
 assert(!password&&!user&&resource->dwType==RESOURCETYPE_DISK);
 assert(!wcscmp(resource->lpLocalName,L"Z:")&&!wcscmp(resource->lpRemoteName,L"\\\\fixture\\share"));
 return ERROR_SESSION_CREDENTIAL_CONFLICT;
}
int main(){
 HWND target=CreateWindowW(L"STATIC",L"Fixture\r\nTitle Ω",WS_POPUP,0,0,320,200,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
 assert(target&&!IsWindowVisible(target));
 assert(window_identifier::snapshot(target,target,{}).empty());
 const auto details=window_identifier::snapshot(target,nullptr,{-7,31});
 wchar_t windowClass[256]{};
 assert(GetClassNameW(target,windowClass,_countof(windowClass)));
 assert(details.find(L"Fixture  Title Ω")!=details.npos&&details.find(std::wstring(L"Class  ")+windowClass)!=details.npos);
 assert(details.find(L"Cursor  -7, 31")!=details.npos&&details.find(L"Process ID  "+std::to_wstring(GetCurrentProcessId()))!=details.npos);
 assert(details.find(L"Image path  Unavailable")==details.npos);
 DestroyWindow(target);
 assert(window_identifier::snapshot(target,nullptr,{}).empty());
 assert(network_drives::validShare(L"\\\\fixture\\share\\folder"));
 for(auto bad:{L"C:\\folder",L"\\\\fixture",L"\\\\fixture\\",L"\\\\?\\UNC\\host\\share",L"\\\\fixture\\share\\..\\folder"})
  assert(!network_drives::validShare(bad));
 assert(network_drives::connect(nullptr,L"C",L"\\\\fixture\\share",false,false,addFixture)==ERROR_INVALID_PARAMETER&&calls==0);
 assert(network_drives::connect(nullptr,L"Z:",L"\\\\fixture\\share",false,false,addFixture)==ERROR_SESSION_CREDENTIAL_CONFLICT&&calls==1);
 assert(observedFlags==(CONNECT_INTERACTIVE|CONNECT_TEMPORARY));
 assert(network_drives::connect(nullptr,L"Z:",L"\\\\fixture\\share",true,true,addFixture)==ERROR_SESSION_CREDENTIAL_CONFLICT&&calls==2);
 assert(observedFlags==(CONNECT_INTERACTIVE|CONNECT_UPDATE_PROFILE|CONNECT_PROMPT));
 const network_drives::Mapping saved{L"Z:",L"\\\\fixture\\share",true};
 unsigned cancellations=0;
 auto cancel=[&](LPCWSTR letter,DWORD flags,BOOL force){
  ++cancellations;assert(!wcscmp(letter,L"Z:")&&flags==CONNECT_UPDATE_PROFILE&&!force);return DWORD(NO_ERROR);
 };
 assert(network_drives::disconnect(saved,[&]{return std::vector<network_drives::Mapping>{saved};},cancel)==NO_ERROR);
 assert(network_drives::disconnect(saved,[]{return std::vector<network_drives::Mapping>{{L"Z:",L"\\\\fixture\\other",true}};},cancel)==ERROR_REVISION_MISMATCH);
 assert(network_drives::disconnect(saved,[]{return std::vector<network_drives::Mapping>{{L"Z:",L"\\\\fixture\\share",false}};},cancel)==ERROR_REVISION_MISMATCH&&cancellations==1);
 {HWND host=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,300,80,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
  HWND box=CreateWindowW(L"BUTTON",L"Reconnect at sign-in",WS_CHILD|BS_AUTOCHECKBOX,0,0,240,26,host,nullptr,GetModuleHandleW(nullptr),nullptr);ui::toggle(box);
  HDC dc=GetDC(box);NMCUSTOMDRAW draw{};draw.hdr.hwndFrom=box;draw.hdr.code=NM_CUSTOMDRAW;draw.dwDrawStage=CDDS_PREPAINT;draw.hdc=dc;
  assert(network_drives::proc(host,WM_NOTIFY,0,reinterpret_cast<LPARAM>(&draw))==CDRF_SKIPDEFAULT&&"Map Network Drive draws its switches");
  ReleaseDC(box,dc);DestroyWindow(host);}
 product_keys::Keys keys;
 BYTE msdm[85]{};
 memcpy(msdm,"MSDM",4);msdm[4]=sizeof(msdm);msdm[44]=1;msdm[52]=29;
 constexpr char sample[]="BCDFG-HJKMP-QRTVW-XY234-6789B";
 memcpy(msdm+56,sample,29);
 BYTE checksum=0;for(BYTE byte:msdm)checksum=BYTE(checksum+byte);
 msdm[9]=BYTE(0-checksum);
 assert(product_keys::parseFirmware(msdm,sizeof(msdm),keys.firmware));
 assert(!wcscmp(keys.firmware.data(),L"BCDFG-HJKMP-QRTVW-XY234-6789B"));
 msdm[52]=30;
 assert(!product_keys::parseFirmware(msdm,sizeof(msdm),keys.firmware)&&!keys.firmware.front());
 BYTE digitalId[67]{};
 assert(!product_keys::decodeInstalled(digitalId,sizeof(digitalId),keys.installed));
 digitalId[52]=1;
 assert(product_keys::decodeInstalled(digitalId,sizeof(digitalId),keys.installed));
 assert(!wcscmp(keys.installed.data(),L"BBBBB-BBBBB-BBBBB-BBBBB-BBBBC"));
 digitalId[66]=8;
 assert(product_keys::decodeInstalled(digitalId,sizeof(digitalId),keys.installed));
 assert(!wcscmp(keys.installed.data(),L"NBBBB-BBBBB-BBBBB-BBBBB-BBBBC"));
 assert(product_keys::readInstalled(reinterpret_cast<HKEY>(1),product_keys::offlineVersion,0,keys.installed,offlineKeyFixture)==ERROR_SUCCESS);
 assert(!wcscmp(keys.installed.data(),L"BBBBB-BBBBB-BBBBB-BBBBB-BBBBC"));
 {
  product_keys::State state;
  const auto instance=GetModuleHandleW(nullptr);
  HWND host=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,320,200,nullptr,nullptr,instance,nullptr);
  assert(host);
  state.copies[1]=ui::button(host,L"Copy installed key",103);
  assert(state.copies[1]);
  wchar_t label[32]{};
  state.offlineSource=true;product_keys::display(state);
  assert(GetWindowTextW(state.copies[1],label,_countof(label))&&!wcscmp(label,L"Copy offline key"));
  state.offlineSource=false;product_keys::display(state);
  assert(GetWindowTextW(state.copies[1],label,_countof(label))&&!wcscmp(label,L"Copy installed key"));
  DestroyWindow(host);
 }
 wchar_t temp[MAX_PATH]{},input[MAX_PATH]{};
 assert(GetTempPathW(_countof(temp),temp)&&GetTempFileNameW(temp,L"wmh",0,input));
 HANDLE file=CreateFileW(input,GENERIC_WRITE,0,nullptr,TRUNCATE_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
 DWORD wrote=0;constexpr char malformed[]="Waymark synthetic invalid hive";
 assert(file!=INVALID_HANDLE_VALUE&&WriteFile(file,malformed,sizeof(malformed),&wrote,nullptr)&&wrote==sizeof(malformed));
 CloseHandle(file);
 const std::wstring log=std::wstring(input)+L".LOG1";constexpr char logBytes[]="Waymark synthetic hive log";
 file=CreateFileW(log.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
 assert(file!=INVALID_HANDLE_VALUE&&WriteFile(file,logBytes,sizeof(logBytes),&wrote,nullptr)&&wrote==sizeof(logBytes));CloseHandle(file);
 { // a read-only copy takes the hive's logs along (Windows replays them on load); a copy for editing does not
  offline_windows::HiveCopy reading(input),editing(input,KEY_READ|KEY_WRITE);
  char copied[sizeof(logBytes)]{};file=CreateFileW((reading.copy+L".LOG1").c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
  assert(file!=INVALID_HANDLE_VALUE&&ReadFile(file,copied,sizeof(copied),&wrote,nullptr)&&wrote==sizeof(copied)&&!memcmp(copied,logBytes,sizeof(copied)));CloseHandle(file);
  assert(editing.copy.empty()||GetFileAttributesW((editing.copy+L".LOG1").c_str())==INVALID_FILE_ATTRIBUTES);
 }
 assert(DeleteFileW(log.c_str()));
 {
  offline_windows::HiveCopy fixture(input);
  assert(!fixture.key&&fixture.error!=ERROR_SUCCESS&&!fixture.directory.empty());
  const auto folder=fixture.directory;
  assert(fixture.close()&&GetFileAttributesW(folder.c_str())==INVALID_FILE_ATTRIBUTES);
 }
 file=CreateFileW(input,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
 char bytes[sizeof(malformed)]{};
 assert(file!=INVALID_HANDLE_VALUE&&ReadFile(file,bytes,sizeof(bytes),&wrote,nullptr)&&wrote==sizeof(bytes)&&!memcmp(bytes,malformed,sizeof(bytes)));
 CloseHandle(file);assert(DeleteFileW(input));
 assert(pe_keyboard::preset(L"0C0C:00001009")==1&&pe_keyboard::preset(L"invalid")==-1);
 assert(pe_keyboard::command(L"X:\\Windows\\System32\\wpeutil.exe",2)==L"\"X:\\Windows\\System32\\wpeutil.exe\" SetKeyboardLayout 080A:0000080A");
 const auto nativeDialog=ui::taskDialog;ui::taskDialog=keyboardDialog;
 pe_keyboard::show(nullptr,1,false,applyKeyboardFixture);assert(appliedLayout==-1);
 pe_keyboard::show(nullptr,1,true,applyKeyboardFixture);assert(appliedLayout==-1);
 keyboardChoice=IDOK;pe_keyboard::show(nullptr,1,true,applyKeyboardFixture);assert(appliedLayout==2);
 ui::taskDialog=nativeDialog;
 std::puts("PASS window snapshot, network mapping contracts and synthetic product-key decoding; no host mappings or keys accessed");
}
