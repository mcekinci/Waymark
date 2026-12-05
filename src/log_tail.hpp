#pragma once
#include <windows.h>
#include <string>
#include <vector>
namespace report_io {
inline std::wstring Tail(const std::wstring& path){
 HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
 if(h==INVALID_HANDLE_VALUE)return L"Waiting for tool output...";
 LARGE_INTEGER size{};BYTE head[1024]{};DWORD n=0;
 if(!GetFileSizeEx(h,&size)||!ReadFile(h,head,sizeof(head),&n,nullptr)){CloseHandle(h);return L"Tool output could not be read.";}
 bool le=n>=2&&head[0]==255&&head[1]==254,be=n>=2&&head[0]==254&&head[1]==255;
 unsigned bom=le||be?2:n>=3&&head[0]==239&&head[1]==187&&head[2]==191?3:0;
 // Unmarked ASCII UTF-16 is common in servicing output. An unmarked file
 // without this signature is interpreted as UTF-8; raw bytes are preserved.
 if(!bom){unsigned even=0,odd=0;for(DWORD i=0;i+1<n;i+=2){even+=head[i]==0;odd+=head[i+1]==0;}le=odd>n/8&&even==0;be=even>n/8&&odd==0;}
 LONGLONG start=size.QuadPart>65536?size.QuadPart-65536:bom;if(le||be)start-=((start-bom)&1);
 LARGE_INTEGER offset{};offset.QuadPart=start;SetFilePointerEx(h,offset,nullptr,FILE_BEGIN);
 std::vector<BYTE> data(65536);DWORD got=0;bool read=ReadFile(h,data.data(),(DWORD)data.size(),&got,nullptr)!=FALSE;CloseHandle(h);
 if(!read)return L"Tool output could not be read.";if(!got)return L"Waiting for tool output...";
 if(le||be){std::wstring out;out.reserve(got/2);for(DWORD i=0;i+1<got;i+=2)out+=wchar_t(le?data[i]|data[i+1]<<8:data[i]<<8|data[i+1]);
  if(start>bom&&!out.empty()&&out.front()>=0xdc00&&out.front()<=0xdfff)out.erase(0,1);
  if(!out.empty()&&out.back()>=0xd800&&out.back()<=0xdbff)out.pop_back();return out;
 }
 unsigned skip=0;if(start>bom)while(skip<got&&(data[skip]&0xc0)==0x80)++skip;
 for(unsigned trim=0;trim<4&&trim+skip<got;++trim){int bytes=got-skip-trim;int chars=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,(char*)data.data()+skip,bytes,nullptr,0);if(chars){std::wstring out(chars,L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,(char*)data.data()+skip,bytes,out.data(),chars);return out;}}
 return L"Output encoding is unavailable. Open the original output file to inspect its preserved bytes.";
}
struct Outcome {bool finished=false,persisted=false;DWORD code=0;std::wstring text;};
template<class Writer>void Finish(Outcome& result,DWORD code,const std::wstring& output,Writer writer){
 result.finished=true;result.code=code;
 result.text=L"Tool finished with exit code "+std::to_wstring(code)+L". Review the output and validate the target before declaring success.\r\nOutput: "+output+L"\r\nNo forced restart.\r\n";
 result.persisted=writer(result.text);
}
}
