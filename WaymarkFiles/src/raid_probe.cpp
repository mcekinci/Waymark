// Read-only RAID probe for the Production Report: lists each physical drive's bus and SCSI port and what the
// Intel RST CSMI interface answers. Writes raid-probe.txt beside the exe. Run as administrator on the RAID PC.
#include "production_report.hpp"
#include <cstdio>
using namespace production;
int wmain(){
 wchar_t exe[MAX_PATH]{};GetModuleFileNameW(nullptr,exe,MAX_PATH);std::wstring out=exe;out=out.substr(0,out.find_last_of(L'\\')+1)+L"raid-probe.txt";
 FILE* f=nullptr;if(_wfopen_s(&f,out.c_str(),L"w, ccs=UTF-8")||!f)return 3;
 for(DWORD n=0;n<32;++n){HANDLE h=CreateFileW((L"\\\\.\\PhysicalDrive"+std::to_wstring(n)).c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);if(h==INVALID_HANDLE_VALUE)continue;
  STORAGE_PROPERTY_QUERY q{StorageDeviceProperty,PropertyStandardQuery};BYTE buf[1024]{};DWORD got=0;SCSI_ADDRESS a{sizeof(a)};
  const BOOL desc=DeviceIoControl(h,IOCTL_STORAGE_QUERY_PROPERTY,&q,sizeof(q),buf,sizeof(buf),&got,nullptr);const auto*d=reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(buf);
  const BOOL addr=DeviceIoControl(h,IOCTL_SCSI_GET_ADDRESS,nullptr,0,&a,sizeof(a),&got,nullptr);const DWORD addrError=addr?0:GetLastError();CloseHandle(h);
  fwprintf(f,L"PhysicalDrive%lu bus=%d address=%s port=%u path=%u target=%u lun=%u error=%lu\n",n,desc?int(d->BusType):-1,addr?L"ok":L"failed",a.PortNumber,a.PathId,a.TargetId,a.Lun,addrError);
  if(!addr)continue;
  HANDLE port=CreateFileW((L"\\\\.\\Scsi"+std::to_wstring(a.PortNumber)+L":").c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
  if(port==INVALID_HANDLE_VALUE){fwprintf(f,L"  open Scsi%u: failed error=%lu\n",a.PortNumber,GetLastError());continue;}
  const size_t head=sizeof(SRB_IO_CONTROL);
  for(ULONG code:{10ul,11ul}){std::vector<BYTE> b(head+36+32*136);auto*io=reinterpret_cast<SRB_IO_CONTROL*>(b.data());io->HeaderLength=head;memcpy(io->Signature,"CSMIARY",8);io->Timeout=60;io->ControlCode=code;io->Length=ULONG(b.size()-head);
   const BOOL ok=DeviceIoControl(port,IOCTL_SCSI_MINIPORT,b.data(),DWORD(b.size()),b.data(),DWORD(b.size()),&got,nullptr);
   fwprintf(f,L"  CSMI %s ioctl=%s error=%lu returnCode=%lu bytes=%lu\n",code==10?L"RAID_INFO":L"RAID_CONFIG(set 0)",ok?L"ok":L"failed",ok?0:GetLastError(),io->ReturnCode,got);
   if(ok&&code==10){ULONG sets=0,per=0;memcpy(&sets,b.data()+head,4);memcpy(&per,b.data()+head+4,4);fwprintf(f,L"    sets=%lu maxDrivesPerSet=%lu\n",sets,per);}
   if(ok&&code==11){const auto r=parseRaidConfig(b.data()+head,b.size()-head);fwprintf(f,L"    level=%s drives=%u\n",r.level.c_str(),unsigned(b[head+15]));for(auto& m:r.members)fwprintf(f,L"    %s%s\n",m.text.c_str(),m.spare?L" (spare)":L"");
    const BYTE* c=b.data()+head;fwprintf(f,L"    raw: bRaidType=%u\n",unsigned(c[12]));for(unsigned i=0;i<c[15]&&36+(i+1)*136<=b.size()-head;++i)fwprintf(f,L"    raw member %u: bDriveUsage=%u bDriveType=%u\n",i,unsigned(c[36+i*136+105]),unsigned(c[36+i*136+108]));}}
  CloseHandle(port);}
 fclose(f);return 0;}
