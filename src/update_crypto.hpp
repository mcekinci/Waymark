#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <string>
#include <string_view>
#include "../resources/update_public_key.hpp"
#pragma comment(lib,"bcrypt.lib")

namespace updater {
using Bytes=std::string;
inline PUCHAR input(std::string_view s){return reinterpret_cast<PUCHAR>(const_cast<char*>(s.data()));}
struct Algorithm {
 BCRYPT_ALG_HANDLE handle=nullptr;
 explicit Algorithm(LPCWSTR name){BCryptOpenAlgorithmProvider(&handle,name,nullptr,0);}
 ~Algorithm(){if(handle)BCryptCloseAlgorithmProvider(handle,0);}
};
struct Key {
 Algorithm alg{BCRYPT_ECDSA_P256_ALGORITHM};
 BCRYPT_KEY_HANDLE handle=nullptr;
 ~Key(){if(handle)BCryptDestroyKey(handle);}
 bool load(std::string_view blob,LPCWSTR type){
  return alg.handle&&BCryptImportKeyPair(alg.handle,nullptr,type,&handle,input(blob),ULONG(blob.size()),0)==0;
 }
};
inline Bytes sha(std::string_view bytes){
 Algorithm alg( BCRYPT_SHA256_ALGORITHM );
 BCRYPT_HASH_HANDLE hash=nullptr;
 if(!alg.handle||BCryptCreateHash(alg.handle,&hash,nullptr,0,nullptr,0,0))return {};
 Bytes result(32,0);
 if(BCryptHashData(hash,input(bytes),ULONG(bytes.size()),0)||BCryptFinishHash(hash,input(result),32,0))result.clear();
 BCryptDestroyHash(hash);
 return result;
}
inline Bytes hex(std::string_view bytes){
 Bytes out;
 for(unsigned char c:bytes){
  constexpr char digits[]="0123456789abcdef";
  out+=digits[c>>4];out+=digits[c&15];
 }
 return out;
}
inline std::string_view publicKey(){
 return {reinterpret_cast<const char*>(waymarkUpdateKey),sizeof(waymarkUpdateKey)};
}
inline bool verified(std::string_view manifest,std::string_view sig,std::string_view pub=publicKey()){
 Key key;
 if(pub.size()!=72||sig.size()!=64||manifest.empty()||!key.load(pub,BCRYPT_ECCPUBLIC_BLOB))return false;
 const auto digest=sha(manifest);
 return digest.size()==32&&!BCryptVerifySignature(key.handle,nullptr,input(digest),32,input(sig),64,0);
}
inline bool matches(std::string_view rows,std::string_view name,std::string_view bytes){
 bool found=false;
 while(!rows.empty()){
  auto end=rows.find('\n');
  auto line=rows.substr(0,end);
  if(!line.empty()&&line.back()=='\r')line.remove_suffix(1);
  if(line.size()<67||line.substr(64,2)!="  "||line.substr(0,64).find_first_not_of("0123456789abcdef")!=line.npos)return false;
  if(line.substr(66)==name){
   if(found||hex(sha(bytes))!=line.substr(0,64))return false;
   found=true;
  }
  if(end==rows.npos)break;
  rows.remove_prefix(end+1);
 }
 return found;
}
}
