#include "../../src/update_crypto.hpp"
#include <cstdio>
using namespace updater;

static bool writeNew(LPCWSTR path,const Bytes& bytes){
 HANDLE file=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
 if(file==INVALID_HANDLE_VALUE)return false;
 DWORD n=0;
 bool ok=WriteFile(file,bytes.data(),DWORD(bytes.size()),&n,nullptr)&&n==bytes.size()&&FlushFileBuffers(file);
 CloseHandle(file);
 if(!ok)DeleteFileW(path);
 return ok;
}
static bool readFile(LPCWSTR path,Bytes& bytes,DWORD limit){
 HANDLE f=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
 if(f==INVALID_HANDLE_VALUE)return false;
 LARGE_INTEGER size{};DWORD n=0;
 bool ok=GetFileSizeEx(f,&size)&&size.QuadPart>0&&size.QuadPart<=limit;
 if(ok){
  bytes.resize(size.LowPart);
  ok=ReadFile(f,bytes.data(),size.LowPart,&n,nullptr)&&n==size.LowPart;
 }
 CloseHandle(f);
 return ok;
}
struct Secret {
 Bytes data;
 ~Secret(){SecureZeroMemory(data.data(),data.size());}
};
static bool makeKey(LPCWSTR priv,LPCWSTR header){
 Key key;
 if(!key.alg.handle||BCryptGenerateKeyPair(key.alg.handle,&key.handle,256,0)||BCryptFinalizeKeyPair(key.handle,0))return false;
 Secret secret{Bytes(104,0)};
 Bytes pub(72,0);
 ULONG n=0;
 if(BCryptExportKey(key.handle,nullptr,BCRYPT_ECCPUBLIC_BLOB,input(pub),72,&n,0)||n!=72||
    BCryptExportKey(key.handle,nullptr,BCRYPT_ECCPRIVATE_BLOB,input(secret.data),104,&n,0)||n!=104)return false;
 Bytes text="#pragma once\ninline constexpr unsigned char waymarkUpdateKey[]={";
 for(unsigned char c:pub)text+=std::to_string(c)+",";
 text+="};\n";
 auto fingerprint=hex(sha(pub));
 if(fingerprint.empty()||!writeNew(priv,secret.data))return false;
 if(!writeNew(header,text)){DeleteFileW(priv);return false;}
 puts(fingerprint.substr(0,16).c_str());
 return true;
}
static bool signFile(LPCWSTR path,LPCWSTR file,LPCWSTR out){
 Secret secret;Key key;Bytes bytes;
 if(!readFile(path,secret.data,104)||secret.data.size()!=104||!key.load(secret.data,BCRYPT_ECCPRIVATE_BLOB)||
    !readFile(file,bytes,65536))return false;
 auto digest=sha(bytes);
 Bytes sig(64,0);
 ULONG n=0;
 return digest.size()==32&&!BCryptSignHash(key.handle,nullptr,input(digest),32,input(sig),64,&n,0)&&n==64&&writeNew(out,sig);
}
int wmain(int argc,wchar_t** argv){
 if(argc==4&&!wcscmp(argv[1],L"make-key"))return makeKey(argv[2],argv[3])?0:1;
 if(argc==5&&!wcscmp(argv[1],L"sign"))return signFile(argv[2],argv[3],argv[4])?0:1;
 fputs("update_sign make-key <private-out> <public-header-out> | sign <private-key> <file> <sig-out>\n",stderr);
 return 2;
}
