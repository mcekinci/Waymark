#include "process_snapshot.hpp"
#include <cassert>
#include <cstring>
#include <iostream>
namespace fake {
DWORD captureError=0,markerError=0,walkError=0,freeError=0;unsigned walks=0,snapshots=0,markers=0,reads=0;bool badLength=false,empty=false,badPointer=false,timeout=false,endless=false,large=false;std::wstring largeName(32767,L'a');unsigned clockReads=0;wchar_t type[]={L'F',L'i',L'l',L'e'},name[]={L'a',0,L'b'};std::shared_ptr<processes_ui::Operation> cancelOnWalk;
DWORD WINAPI capture(HANDLE h,PSS_CAPTURE_FLAGS flags,DWORD context,HPSS* result){assert(h==reinterpret_cast<HANDLE>(1)&&!context);const auto expected=PSS_CAPTURE_HANDLES|PSS_CAPTURE_HANDLE_NAME_INFORMATION|PSS_CAPTURE_HANDLE_BASIC_INFORMATION|PSS_CAPTURE_HANDLE_TYPE_SPECIFIC_INFORMATION;assert(flags==expected);if(captureError)return captureError;*result=reinterpret_cast<HPSS>(2);return 0;}
DWORD WINAPI release(HANDLE process,HPSS h){assert(process==GetCurrentProcess()&&h==reinterpret_cast<HPSS>(2));++snapshots;return freeError;}
DWORD WINAPI marker(const PSS_ALLOCATOR*,HPSSWALK* out){if(markerError)return markerError;*out=reinterpret_cast<HPSSWALK>(3);return 0;}
DWORD WINAPI freeMarker(HPSSWALK){++markers;std::fill(std::begin(name),std::end(name),L'x');return 0;}
DWORD WINAPI walk(HPSS,PSS_WALK_INFORMATION_CLASS kind,HPSSWALK,void* buffer,DWORD bytes){assert(kind==PSS_WALK_HANDLES&&bytes==sizeof(PSS_HANDLE_ENTRY));if(walkError)return walkError;if(empty||(!endless&&!large&&walks>=2))return ERROR_NO_MORE_ITEMS;auto& row=*static_cast<PSS_HANDLE_ENTRY*>(buffer);row={};row.Handle=reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(10+walks));row.Flags=walks?PSS_HANDLE_NONE:PSS_HANDLE_HAVE_TYPE|PSS_HANDLE_HAVE_NAME|PSS_HANDLE_HAVE_BASIC_INFORMATION|PSS_HANDLE_HAVE_TYPE_SPECIFIC_INFORMATION;row.ObjectType=PSS_OBJECT_TYPE_EVENT;row.TypeName=type;row.TypeNameLength=sizeof(type);row.ObjectName=name;row.ObjectNameLength=badLength?3:sizeof(name);row.Attributes=5;row.TypeSpecificInformation.Event.ManualReset=TRUE;row.TypeSpecificInformation.Event.Signaled=FALSE;if(endless){row.Flags=PSS_HANDLE_NONE;}if(large){row.Flags=PSS_HANDLE_HAVE_NAME|PSS_HANDLE_HAVE_TYPE;row.TypeName=row.ObjectName=largeName.data();row.TypeNameLength=row.ObjectNameLength=static_cast<WORD>(largeName.size()*sizeof(wchar_t));}++walks;if(cancelOnWalk)cancelOnWalk->cancel();return 0;}
ULONGLONG WINAPI clock(){return timeout?static_cast<ULONGLONG>(++clockReads)*6000:0;}
BOOL WINAPI read(HANDLE process,LPCVOID source,LPVOID target,SIZE_T bytes,SIZE_T* got){assert(process==GetCurrentProcess());++reads;if(badPointer){SetLastError(ERROR_PARTIAL_COPY);return FALSE;}std::memcpy(target,source,bytes);*got=bytes;return TRUE;}
void reset(){captureError=markerError=walkError=freeError=0;walks=snapshots=markers=reads=0;badLength=empty=badPointer=timeout=endless=large=false;clockReads=0;name[0]=L'a';name[1]=0;name[2]=L'b';cancelOnWalk.reset();}
}
#define ReadProcessMemory fake::read
#define GetTickCount64 fake::clock
#include "process_snapshot.cpp"
int main(){using namespace processes_ui;SnapshotApi api{fake::capture,fake::release,fake::marker,fake::freeMarker,fake::walk};auto op=std::make_shared<Operation>();auto rows=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(rows.state==Knowledge::Known&&rows.rows.size()==2&&fake::snapshots==1&&fake::markers==1);assert(rows.rows[0].cells[1].text==L"File"&&rows.rows[0].cells[2].text==std::wstring(L"a\0b",3));assert(rows.rows[0].cells[2].sensitive&&rows.rows[1].cells[1].state==Knowledge::Unsupported&&rows.rows[1].cells[3].state==Knowledge::Unsupported);
 fake::reset();fake::captureError=ERROR_ACCESS_DENIED;rows=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(rows.state==Knowledge::Denied&&rows.error==5&&!fake::snapshots&&!fake::markers);
 fake::reset();fake::markerError=ERROR_NOT_ENOUGH_MEMORY;rows=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(rows.state==Knowledge::Failed&&fake::snapshots==1&&!fake::markers);
 fake::reset();fake::walkError=ERROR_PARTIAL_COPY;rows=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(rows.state==Knowledge::Failed&&rows.error==ERROR_PARTIAL_COPY&&fake::snapshots==1&&fake::markers==1);
 fake::reset();fake::badLength=true;rows=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(rows.rows.size()==2&&rows.rows[0].cells[2].state==Knowledge::Failed);
 fake::reset();fake::badPointer=true;rows=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(rows.rows.size()==2&&rows.rows[0].cells[1].state==Knowledge::Failed);
 fake::reset();fake::freeError=ERROR_ACCESS_DENIED;rows=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(rows.state!=Knowledge::Known&&rows.error==5&&fake::snapshots==1);
 fake::reset();fake::empty=true;rows=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(rows.state==Knowledge::Known&&rows.rows.empty()&&fake::markers==1&&fake::snapshots==1);
 fake::reset();rows=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,{});assert(rows.state==Knowledge::Unsupported&&!fake::snapshots);
 fake::reset();fake::timeout=true;rows=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(rows.error==ERROR_MORE_DATA&&!fake::walks&&fake::snapshots==1&&fake::markers==1);
 {fake::reset();fake::endless=true;auto bounded=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(bounded.error==ERROR_MORE_DATA&&bounded.rows.size()==100000&&fake::snapshots==1&&fake::markers==1);}
 {fake::reset();fake::large=true;auto bounded=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(bounded.error==ERROR_MORE_DATA&&bounded.rows.size()<1000&&fake::snapshots==1&&fake::markers==1);}
 fake::reset();fake::cancelOnWalk=op;rows=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(rows.state==Knowledge::Stale&&rows.error==ERROR_CANCELLED&&fake::markers==1&&fake::snapshots==1);fake::reset();rows=processHandles(reinterpret_cast<HANDLE>(1),{42,100},op,api);assert(rows.error==ERROR_CANCELLED&&!fake::walks&&!fake::snapshots);
 std::cout<<"PASS PSS Handles real-body checks: copied marker-owned names, byte lengths/flags, denied/missing/empty/cleanup/cancellation; snapshot APIs simulated\n";
}
