#pragma once
#include <windows.h>
#include <string>
#include <atomic>
#include <climits>
#include <string_view>

namespace atomic_text_save {
enum class Mode { Replace, CreateOnly };
// Own the sibling with CREATE_NEW; failure preserves the previous file.
inline bool save_bytes(const std::wstring& path,std::string_view data,Mode mode=Mode::Replace){
 if(data.size()>MAXDWORD){SetLastError(ERROR_FILE_TOO_LARGE);return false;}
 static std::atomic<unsigned> serial{0};
 std::wstring temporary;HANDLE file=INVALID_HANDLE_VALUE;
 for(unsigned attempt=0;attempt<100;++attempt){
  temporary=path+L".waymark-report-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(++serial);
  file=CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(file!=INVALID_HANDLE_VALUE)break;
  if(GetLastError()!=ERROR_FILE_EXISTS&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
 }
 if(file==INVALID_HANDLE_VALUE)return false;
 DWORD written=0,error=ERROR_SUCCESS;
 if(!WriteFile(file,data.data(),DWORD(data.size()),&written,nullptr))error=GetLastError();
 else if(written!=data.size())error=ERROR_WRITE_FAULT;
 if(!error&&!FlushFileBuffers(file))error=GetLastError();
 if(!CloseHandle(file)&&!error)error=GetLastError();
 if(!error){
  const DWORD flags=MOVEFILE_WRITE_THROUGH|(mode==Mode::Replace?MOVEFILE_REPLACE_EXISTING:0);
  if(MoveFileExW(temporary.c_str(),path.c_str(),flags))return true;
  error=GetLastError();
 }
 DeleteFileW(temporary.c_str());SetLastError(error?error:ERROR_WRITE_FAULT);return false;
}
inline bool save(const std::wstring& path,const std::wstring& text,Mode mode=Mode::Replace){
 if(text.size()>INT_MAX)return false;
 const int n=WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),nullptr,0,nullptr,nullptr);
 if(!text.empty()&&!n)return false;
 std::string data(size_t(n),'\0');
 if(n&&WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),data.data(),n,nullptr,nullptr)!=n)return false;
 return save_bytes(path,data,mode);
}

}
