#define APP_PREFERENCES_TEST
#include "../src/app_preferences.hpp"
#include <cassert>
#include <cstdio>
namespace app_preferences::backend {
inline bool present=false, locked=false, mismatch=false, writeThenFail=false;
inline Bytes bytes;
inline DWORD type=REG_BINARY, readError=0, writeError=0, flushError=0, lockError=0;
inline unsigned writes=0, reads=0, failReadAt=0;
DWORD read(bool& exists, Bytes& out) { ++reads;if(readError)return readError;if(failReadAt==reads)return ERROR_READ_FAULT; if(present&&type!=REG_BINARY)return ERROR_DATATYPE_MISMATCH; exists=present;out=bytes;return 0; }
DWORD write(const Bytes& in) { assert(locked);++writes;if(writeError&&!writeThenFail)return writeError;present=true;bytes=in;if(mismatch)bytes[5]^=1;return writeError; }
DWORD flush() { return flushError; }
DWORD lock(HANDLE& handle) { if(lockError)return lockError;assert(!locked);locked=true;handle=reinterpret_cast<HANDLE>(1);return 0; }
void unlock(HANDLE) { assert(locked);locked=false; }
void reset() { present=false;locked=false;mismatch=false;writeThenFail=false;bytes.clear();type=REG_BINARY;readError=writeError=flushError=lockError=0;writes=reads=failReadAt=0; }
}
int wmain() {SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);assert(app_preferences::encode(app_preferences::Config{})[4]==2);
 using namespace app_preferences;
 // Every valid original eight-bit selection/startup pair migrates only after explicit Save.
 for(std::uint32_t mask=0;mask<256;++mask)for(bool startup:{false,true}){
  if(startup&&!mask)continue;Config original;original.desktopFields=mask;original.desktopOnStartup=startup;original.promptBeforeEndingNoncritical=false;original.logAutosave=false;original.largeWorkspaceIcons=true;original.processPriority=ProcessPriority::High;original.selectedCleanerLocationIDs=0xa55;
  auto v1=encode(original);v1[4]=1;Config decoded;assert(!decode(v1,decoded)&&encode(decoded)==encode(original));backend::reset();backend::present=true;backend::bytes=v1;Snapshot loaded;assert(!load(loaded)&&loaded.rawBytes==v1&&loaded.config.desktopFields==mask&&loaded.config.desktopOnStartup==startup&&!backend::writes);
  Snapshot upgraded;auto migrated=save(loaded,loaded.config,upgraded);assert(!migrated.error&&upgraded.rawBytes[4]==2&&upgraded.config.desktopFields==mask&&upgraded.config.desktopOnStartup==startup&&!upgraded.config.promptBeforeEndingNoncritical&&!upgraded.config.logAutosave&&upgraded.config.selectedCleanerLocationIDs==0xa55);
 }
 for(unsigned bit=8;bit<13;++bit){Config c;c.desktopOnStartup=true;c.desktopFields=1u<<bit;auto bytes=encode(c);Config decoded;assert(!decode(bytes,decoded)&&decoded.desktopFields==(1u<<bit));bytes[4]=1;const auto before=encode(decoded);assert(decode(bytes,decoded)==ERROR_INVALID_DATA&&encode(decoded)==before);}
 for(unsigned version:{0u,3u,255u}){Config unchanged;auto bytes=encode(unchanged);bytes[4]=static_cast<BYTE>(version);const auto before=encode(unchanged);assert(decode(bytes,unchanged)==ERROR_INVALID_DATA&&encode(unchanged)==before);backend::reset();backend::present=true;backend::bytes=bytes;Snapshot sentinel;sentinel.rawBytes={7};assert(load(sentinel)==ERROR_INVALID_DATA&&sentinel.rawBytes==Bytes{7});auto rejected=save(sentinel,Config{},sentinel);assert(rejected.error==ERROR_INVALID_DATA&&!backend::writes&&backend::bytes==bytes);}
 backend::reset();backend::present=true;backend::bytes=encode(Config{});backend::bytes[4]=1;Snapshot old;assert(!load(old));backend::bytes[4]=2;Snapshot unchanged;auto stale=save(old,old.config,unchanged);assert(stale.error==ERROR_REVISION_MISMATCH&&!backend::writes);
 backend::reset();Snapshot initial;assert(load(initial)==0&&!initial.exists&&backend::writes==0);
 assert(initial.config.selectedCleanerLocationIDs==0xb7f&&initial.config.desktopFields==15&&!initial.config.desktopOnStartup&&initial.config.promptBeforeEndingNoncritical);
 Config proposed=initial.config;proposed.largeWorkspaceIcons=true;Snapshot saved;
 auto r=save(initial,proposed,saved);assert(!r.error&&r.state==WriteState::Committed&&saved.exists&&saved.rawBytes.size()==16);
 Snapshot read;assert(!load(read)&&read.rawBytes==saved.rawBytes&&read.config.largeWorkspaceIcons);
 const auto sentinel=read.rawBytes;
 r=save(initial,proposed,read);assert(r.error==ERROR_REVISION_MISMATCH&&r.state==WriteState::NotAttempted&&read.rawBytes==sentinel&&backend::writes==1);
 for(unsigned offset : {0u,4u,5u,6u,7u,9u,13u}) {
  backend::bytes=saved.rawBytes;backend::bytes[offset]=255;assert(load(read)!=0&&read.rawBytes==sentinel&&read.config.largeWorkspaceIcons);const auto before=backend::writes;r=save(saved,proposed,read);assert(r.error&&r.state==WriteState::NotAttempted&&backend::writes==before);
 }
 backend::bytes=saved.rawBytes;backend::bytes.pop_back();assert(load(read)!=0&&read.rawBytes==sentinel);
 backend::bytes=saved.rawBytes;backend::type=REG_SZ;assert(load(read)==ERROR_DATATYPE_MISMATCH&&read.rawBytes==sentinel);backend::type=REG_BINARY;
 proposed.desktopOnStartup=true;proposed.desktopFields=0;r=save(saved,proposed,read);assert(r.error==ERROR_INVALID_DATA&&backend::writes==1);
 proposed=saved.config;proposed.logAutosave=false;
 backend::writeError=ERROR_ACCESS_DENIED;r=save(saved,proposed,read);assert(r.error==ERROR_ACCESS_DENIED&&r.state==WriteState::Unchanged&&read.rawBytes==sentinel);
 backend::failReadAt=backend::reads+2;r=save(saved,proposed,read);assert(r.error==ERROR_ACCESS_DENIED&&r.state==WriteState::Unknown&&read.rawBytes==sentinel);backend::failReadAt=0;
 backend::writeError=0;backend::flushError=ERROR_WRITE_FAULT;r=save(saved,proposed,read);assert(r.error==ERROR_WRITE_FAULT&&r.state==WriteState::Committed&&read.rawBytes==sentinel);
 backend::flushError=0;assert(!load(saved));backend::mismatch=true;proposed=saved.config;proposed.largeWorkspaceIcons=false;
 r=save(saved,proposed,read);assert(r.error==ERROR_WRITE_FAULT&&r.state==WriteState::Unknown&&read.rawBytes==sentinel);
 backend::mismatch=false;assert(!load(saved));backend::lockError=ERROR_ACCESS_DENIED;r=save(saved,saved.config,read);assert(r.error==ERROR_ACCESS_DENIED&&r.state==WriteState::NotAttempted);
 backend::lockError=0;
 backend::bytes=saved.rawBytes;backend::writeError=ERROR_WRITE_FAULT;backend::writeThenFail=true;proposed=saved.config;proposed.logAutosave=!proposed.logAutosave;
 r=save(saved,proposed,read);assert(r.error==ERROR_WRITE_FAULT&&r.state==WriteState::Committed&&read.rawBytes==sentinel);
 backend::writeError=0;backend::writeThenFail=false;assert(!load(saved));proposed=saved.config;proposed.logAutosave=!proposed.logAutosave;
 backend::failReadAt=backend::reads+2;r=save(saved,proposed,read);assert(r.error==ERROR_READ_FAULT&&r.state==WriteState::Committed&&read.rawBytes==sentinel);backend::failReadAt=0;
 assert(!load(saved));backend::readError=ERROR_ACCESS_DENIED;const auto count=backend::writes;r=save(saved,proposed,read);assert(r.error==ERROR_ACCESS_DENIED&&r.state==WriteState::NotAttempted&&backend::writes==count);backend::readError=0;
 for(unsigned priority=0;priority<3;++priority){Config c;c.processPriority=static_cast<ProcessPriority>(priority);c.desktopOnStartup=true;c.desktopFields=allDesktopFields;c.selectedCleanerLocationIDs=0;Config decoded;assert(!decode(encode(c),decoded)&&encode(decoded)==encode(c));}
 for(unsigned bad : {3u,255u}){Config c;c.processPriority=static_cast<ProcessPriority>(bad);assert(!valid(c));}
 Config bad;bad.selectedCleanerLocationIDs=1u<<12;assert(!valid(bad));bad=Config{};bad.desktopFields=1u<<13;assert(!valid(bad));
 backend::bytes=saved.rawBytes;backend::bytes.push_back(0);assert(load(read)==ERROR_INVALID_DATA&&read.rawBytes==sentinel);
 assert(!backend::locked);puts("PASS owned preferences defaults, strict bytes, stale writes, denied/flush/verification failures; no real registry calls");
}





