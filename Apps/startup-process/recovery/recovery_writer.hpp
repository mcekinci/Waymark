#pragma once
#include "recovery_store.hpp"

namespace startup_recovery {
struct WriterLease {
 const Policy& policy;
 const std::wstring& directory;
 DWORD waitMilliseconds;
 storage::Security security;
 std::wstring canonical;
 std::vector<storage::Handle> pins;
 FileIdentity identity;
 storage::Handle writer;
 StoreSnapshot current;
 bool uncertain=false;

 WriterLease(const Policy& owner,const std::wstring& path,DWORD wait)
     :policy(owner),directory(path),waitMilliseconds(wait){}
 Result open(const StoreSnapshot& expected){
  auto checked=security.make(policy);
  if(!checked.ok)return checked;
  checked=storage::pin(directory,canonical,pins,identity);
  if(!checked.ok)return checked;
  checked=security.inspect(pins.back().value,policy);
  if(!checked.ok)return checked;
  if(_wcsicmp(canonical.c_str(),expected.directory.c_str())||!(identity==expected.root))
   return {false,ERROR_REVISION_MISMATCH,"Reviewed recovery parent changed"};
  checked=storage::lock(canonical,security,writer,waitMilliseconds);
  if(!checked.ok)return checked;
  FileIdentity observed;
  checked=storage::information(pins.back().value,observed,true);
  if(!checked.ok)return checked;
  if(!(observed==identity))return {false,ERROR_REVISION_MISMATCH,"Recovery parent changed while waiting"};
  checked=security.inspect(pins.back().value,policy);
  if(!checked.ok)return checked;
  current.directory=canonical;
  current.root=identity;
  checked=storage::read(canonical,policy,security,current);
  if(!checked.ok)return checked;
  if(current.exists!=expected.exists||(current.exists&&
     (current.hash!=expected.hash||current.ledger.generation!=expected.ledger.generation)))
   return {false,ERROR_REVISION_MISMATCH,"Recovery ledger changed after review"};
  return {true,0,nullptr};
 }

 WriteResult commit(Ledger next){
  if(uncertain)return {false,ERROR_INVALID_STATE,"Recovery lease uncertain; reload required",WriteState::Unknown};
  auto checked=storage::changes(current.ledger,next,policy);
  if(!checked.ok)return {false,checked.code,checked.error};
  Bytes bytes;
  checked=encode(next,bytes);
  if(!checked.ok)return {false,checked.code,checked.error};
  Hash intended{};
  checked=hash(bytes,intended);
  if(!checked.ok)return {false,checked.code,checked.error};
  checked=security.inspect(pins.back().value,policy);
  if(!checked.ok)return {false,checked.code,checked.error};
  const auto written=storage::write(canonical,bytes,security);
  if(!written.ok){
   uncertain=written.state!=WriteState::Unchanged;
   return written;
  }
  uncertain=true;
  StoreSnapshot loaded;
  loaded.directory=canonical;
  loaded.root=identity;
  checked=storage::read(canonical,policy,security,loaded);
  if(!checked.ok)return {false,checked.code,checked.error,WriteState::Unknown};
  if(!loaded.exists||loaded.hash!=intended)
   return {false,ERROR_CRC,"Recovery readback does not match",WriteState::Unknown};
  current=std::move(loaded);
  uncertain=false;
  return {true,0,nullptr,WriteState::Committed};
 }
};
}
