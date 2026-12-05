#pragma once
#include "environment_wire.hpp"
namespace environment_pipe {
struct Handle {HANDLE value=nullptr;Handle()=default;explicit Handle(HANDLE h):value(h){}Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;~Handle(){reset();}void reset(HANDLE next=nullptr){if(value&&value!=INVALID_HANDLE_VALUE&&value!=next)CloseHandle(value);value=next;}bool valid()const{return value&&value!=INVALID_HANDLE_VALUE;}};
inline bool write(HANDLE pipe,const void* source,std::size_t bytes){const auto* at=static_cast<const BYTE*>(source);while(bytes){DWORD done=0;const auto count=static_cast<DWORD>(std::min<std::size_t>(bytes,65536));if(!WriteFile(pipe,at,count,&done,nullptr)||!done||done>count)return false;at+=done;bytes-=done;}return true;}
inline bool send(HANDLE pipe,const environment_wire::Bytes& bytes){if(bytes.empty()||bytes.size()>environment_wire::maximumBytes)return false;std::array<BYTE,4> size{};for(unsigned i=0;i<4;++i)size[i]=static_cast<BYTE>(bytes.size()>>(i*8));return write(pipe,size.data(),size.size())&&write(pipe,bytes.data(),bytes.size());}
inline bool number(const wchar_t* text,std::uint64_t& output){if(!text||!*text)return false;std::uint64_t next=0;for(auto p=text;*p;++p){if(*p<L'0'||*p>L'9'||next>((std::numeric_limits<std::uint64_t>::max)()-(*p-L'0'))/10)return false;next=next*10+(*p-L'0');}output=next;return true;}
}
