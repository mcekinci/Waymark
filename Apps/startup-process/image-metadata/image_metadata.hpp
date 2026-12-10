#pragma once
#include "../recovery/recovery_store.hpp"
#include <memory>
#include <mutex>
namespace image_metadata {
using startup_core::State;using Cancel=std::function<bool()>;
template<class T>struct Field {State state=State::Pending;T value{};DWORD error=0;};
struct Identity {startup_recovery::FileIdentity file;std::uint64_t size=0,created=0,written=0;friend bool operator==(const Identity& a,const Identity& b){return a.file==b.file&&a.size==b.size&&a.created==b.created&&a.written==b.written;}};
struct Lease {startup_recovery::storage::Handle file;std::vector<startup_recovery::storage::Handle> parents;Identity identity;std::wstring path;std::mutex mutex;};
struct Opened {State state=State::Pending;DWORD error=0;std::shared_ptr<Lease> lease;};
struct Facts {State state=State::Pending;DWORD error=0;Identity identity;std::wstring path;Field<USHORT> machine;Field<bool> isDll;Field<std::wstring> sha256,company,version,signature,signer,issuer,signerOrganization;};
Opened open(const std::wstring& absolutePath);
Facts readPublisher(const std::wstring& absolutePath,const Cancel& cancel={});
Facts read(const std::shared_ptr<Lease>&,const Cancel& cancel={});
}
