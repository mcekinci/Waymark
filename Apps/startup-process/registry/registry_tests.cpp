// Actual production body; every OS call is replaced before inclusion.
#include "registry_fixture.hpp"
#include "startup_registry.cpp"
#include <cstdio>
using namespace startup_registry;
using namespace registry_fixture;
static const Source userRun{Hive::User,View::Native64,Location::Run};
static void seed(){reset();f.values={{L"fixture",REG_SZ,bytes(L"\"C:\\fixture app.exe\" -arg")}};}
static void clean(){assert(f.handles.empty());}
static startup_core::RegistryId id(){return {u"",u"Software\\Microsoft\\Windows\\CurrentVersion\\Run",u"fixture",Hive::User,View::Native64};}
static void fail(const char* api,unsigned at=1,LSTATUS e=ERROR_ACCESS_DENIED){f.fail=api;f.failAt=at;f.error=e;}
int main(){
 seed();f.values={{L"!*fixture",REG_EXPAND_SZ,bytes(L"\"%TEMP%\\app.exe\" -arg")}};
 const auto r=enumerate({Hive::User,View::Native64,Location::RunOnce});
 assert(r.state==State::Known&&r.error==0&&r.entries.size()==1);
 assert(r.entries[0].rawComplete&&r.entries[0].runOnceBang&&r.entries[0].runOnceStar&&r.entries[0].command==u"\"%TEMP%\\app.exe\" -arg");
 assert(std::get<startup_core::RegistryState>(r.entries[0].snapshot.raw).bytes==f.values[0].bytes);clean();
 // All exact sources use explicit query-only view flags. Identical rows never prove sharing.
 unsigned sourcesSeen=0;for(auto source:sources()){seed();const auto result=enumerate(source);assert(result.state==State::Known&&result.entries.size()==1&&result.sharing==ViewSharing::Unproved);const auto& identity=std::get<startup_core::RegistryId>(result.entries[0].snapshot.id);assert(identity.hive==source.hive&&identity.view==source.view&&identity.machine.empty());for(auto rights:f.access)assert(rights==REGSAM(KEY_QUERY_VALUE|(source.view==View::Native32?KEY_WOW64_32KEY:KEY_WOW64_64KEY)));for(auto root:f.roots)assert(root==(source.hive==Hive::User?HKEY_CURRENT_USER:HKEY_LOCAL_MACHINE));++sourcesSeen;clean();}assert(sourcesSeen==8);
 seed();f.native32=true;auto result=enumerate(userRun);assert(result.state==State::Unsupported&&result.error==ERROR_NOT_SUPPORTED&&f.calls["open"]==0&&result.sharing==ViewSharing::NotApplicable);clean();
 seed();f.native32=true;result=enumerate({Hive::User,View::Native32,Location::Run});assert(result.state==State::Known);clean();
 // Missing source differs from denied/failed, and the unnamed value is retained.
 reset();result=enumerate(userRun);assert(result.state==State::Empty&&!result.error&&result.entries.empty());clean();
 seed();f.missing=true;result=enumerate(userRun);assert(result.state==State::Empty&&!result.error&&f.calls["close"]==0);result=inspect(id());assert(result.state==State::Empty&&result.entries.size()==1&&result.entries[0].rawComplete&&!std::get<startup_core::RegistryState>(result.entries[0].snapshot.raw).present);clean();
 seed();f.values[0].name=L"";f.values[0].bytes=bytes(L"");result=enumerate(userRun);assert(result.state==State::Known&&result.entries[0].command.empty()&&std::get<startup_core::RegistryId>(result.entries[0].snapshot.id).name.empty());clean();
 seed();result=inspect(id());assert(result.state==State::Known&&result.entries.size()==1&&f.calls["enum"]==0);clean();
 seed();auto absent=id();absent.name=u"absent";result=inspect(absent);assert(result.state==State::Empty&&!std::get<startup_core::RegistryState>(result.entries[0].snapshot.raw).present);clean();
 // Lossless raw retention, separate textual validity, never expansion/execution.
 for(auto bad:std::vector<std::vector<BYTE>>{{},{1},{65,0},{65,0,0,0,66,0,0,0},{0,0xd8,0,0},{0,0xdc,0,0}}){seed();f.values[0].bytes=bad;result=enumerate(userRun);assert(result.state==State::Partial&&result.error==ERROR_INVALID_DATA&&result.entries[0].rawComplete&&result.entries[0].textState==TextState::Malformed&&std::get<startup_core::RegistryState>(result.entries[0].snapshot.raw).bytes==bad);clean();}
 seed();f.values[0].type=REG_BINARY;result=inspect(id());assert(result.state==State::Unsupported&&result.error==ERROR_DATATYPE_MISMATCH&&result.entries[0].rawComplete&&result.entries[0].textState==TextState::Unsupported);clean();
 seed();f.values[0].bytes=bytes(L"emoji \xd83d\xde00\tcontrol");result=inspect(id());assert(result.state==State::Known&&result.entries[0].command.find(u'\t')!=std::u16string::npos);clean();
 // Every provider API error is exact; cleanup failure is distinct from primary error.
 for(const auto api:{"open","info","enum","query"}){seed();fail(api);result=enumerate(userRun);assert(result.error==ERROR_ACCESS_DENIED&&result.state==(std::string(api)=="query"?State::Partial:State::Denied));if(std::string(api)=="query")assert(result.entries[0].snapshot.state==State::Denied);clean();}
 seed();fail("enum",2);result=enumerate(userRun);assert(result.state==State::Partial&&result.error==ERROR_ACCESS_DENIED&&result.entries.size()==1);clean();
 seed();fail("query",3,ERROR_KEY_DELETED);result=inspect(id());assert(result.state==State::Stale&&result.error==ERROR_KEY_DELETED&&result.entries[0].rawComplete);clean();
 for(unsigned at:{9u,10u}){seed();fail("close",at,ERROR_INVALID_HANDLE);result=enumerate(userRun);assert(result.state==State::Partial&&result.error==ERROR_INVALID_HANDLE&&result.cleanupError==ERROR_INVALID_HANDLE&&f.calls["close"]==10);clean();}
 seed();fail("info",2,ERROR_KEY_DELETED);result=enumerate(userRun);assert(result.state==State::Stale&&result.error==ERROR_KEY_DELETED);clean();
 seed();fail("open",6,ERROR_FILE_NOT_FOUND);result=enumerate(userRun);assert(result.state==State::Stale&&result.error==ERROR_FILE_NOT_FOUND);clean();
 seed();f.stampChange=true;result=enumerate(userRun);assert(result.state==State::Stale&&result.error==ERROR_RETRY&&result.entries[0].snapshot.state==State::Stale);clean();
 seed();f.replacement=true;result=enumerate(userRun);assert(result.state==State::Stale&&result.error==ERROR_RETRY);clean();
 // Size races get bounded retry; stable double reads must agree on exact bytes/type.
 seed();f.enumGrow=true;result=inspect(id());assert(result.state==State::Known&&f.calls["query"]==6);clean();
 seed();f.alwaysGrow=true;result=inspect(id());assert(result.state==State::Stale&&result.error==ERROR_RETRY&&f.calls["query"]==6&&!result.entries[0].rawComplete);clean();
 seed();f.queryMutation=4;result=inspect(id());assert(result.state==State::Stale&&result.error==ERROR_RETRY&&std::get<startup_core::RegistryState>(result.entries[0].snapshot.raw).bytes==f.values[0].bytes);clean();
 for(bool type:{true,false}){seed();f.typeChange=type;f.oversizeSuccess=!type;result=inspect(id());assert(result.state==State::Stale&&result.error==ERROR_RETRY);clean();}
 seed();f.badName=true;result=enumerate(userRun);assert(result.state==State::Failed&&result.error==ERROR_INVALID_DATA);clean();
 seed();f.values[0].bytes.resize(maxValueBytes+1);f.values.push_back({L"later",REG_SZ,bytes(L"second")});result=enumerate(userRun);assert(result.state==State::Partial&&result.error==ERROR_FILE_TOO_LARGE&&result.entries.size()==2&&result.entries[0].error==ERROR_FILE_TOO_LARGE&&!result.entries[0].rawComplete&&result.entries[1].command==u"second"&&f.calls["query"]==4);clean();
 seed();f.values[0].bytes.resize(maxValueBytes+1);result=inspect(id());assert(result.error==ERROR_FILE_TOO_LARGE&&!result.entries[0].rawComplete);clean();
 seed();f.values.clear();for(unsigned i=0;i<9;++i){Value v{std::to_wstring(i),REG_SZ,bytes(std::wstring(maxValueBytes/2-1,L'A'))};f.values.push_back(std::move(v));}result=enumerate(userRun);assert(result.error==ERROR_FILE_TOO_LARGE&&result.entries.size()==8&&result.state==State::Partial);clean();
 seed();f.values.clear();for(unsigned i=0;i<maxValues+1;++i)f.values.push_back({std::to_wstring(i),REG_SZ,bytes(L"")});result=enumerate(userRun);assert(result.error==ERROR_MORE_DATA&&result.state==State::Partial&&result.entries.size()==maxValues);clean();
 // Cancel and throwing callbacks do not leak handles or silently claim empty.
 seed();result=enumerate(userRun,[](){return true;});assert(result.cancelled&&result.state==State::Partial&&result.error==ERROR_CANCELLED&&!f.calls["open"]);clean();
 seed();unsigned polls=0;result=enumerate(userRun,[&](){return ++polls==3;});assert(result.cancelled&&result.error==ERROR_CANCELLED&&result.entries.size()==1);clean();
 seed();polls=0;result=enumerate(userRun,[&](){if(++polls==3)throw 7;return false;});assert(result.error==ERROR_UNHANDLED_EXCEPTION&&result.state==State::Failed);clean();
 // No arbitrary source, remote machine, NUL-truncated name or invalid enum reaches Win32.
 seed();auto invalid=id();invalid.machine=u"remote";result=inspect(invalid);assert(result.error==ERROR_INVALID_PARAMETER&&!f.calls["system"]);invalid=id();invalid.key=u"Software\\other";assert(inspect(invalid).error==ERROR_INVALID_PARAMETER);invalid=id();invalid.name={u'x',u'\0',u'y'};assert(inspect(invalid).error==ERROR_INVALID_PARAMETER);assert(enumerate({static_cast<Hive>(99),View::Native32,Location::Run}).error==ERROR_INVALID_PARAMETER);assert(!f.calls["open"]);clean();
 // Every ancestor and leaf must be probed before any source values are read.
 for(auto source:sources())for(unsigned depth=1;depth<=5;++depth){seed();f.linkDepth=depth;result=enumerate(source);assert(result.error==ERROR_REPARSE_TAG_INVALID&&result.entries.empty()&&!f.calls["enum"]&&!f.calls["query"]&&f.calls["open"]==depth&&f.calls["close"]==depth);clean();}
 for(unsigned depth=1;depth<=5;++depth){seed();fail("link",depth);result=enumerate(userRun);assert(result.state==State::Denied&&result.error==ERROR_ACCESS_DENIED&&result.entries.empty()&&!f.calls["enum"]&&f.calls["close"]==depth);clean();seed();f.missingDepth=depth;result=enumerate(userRun);assert(result.state==State::Empty&&!result.error&&f.calls["close"]==depth-1);clean();}
 for(unsigned at=1;at<=4;++at){seed();fail("close",at,ERROR_INVALID_HANDLE);result=enumerate(userRun);assert(result.state==State::Failed&&result.error==ERROR_INVALID_HANDLE&&result.cleanupError==ERROR_INVALID_HANDLE&&result.entries.empty()&&!f.calls["enum"]&&f.calls["close"]==5);clean();}
 seed();f.linkDepth=3;fail("close",1,ERROR_INVALID_HANDLE);result=enumerate(userRun);assert(result.error==ERROR_REPARSE_TAG_INVALID&&result.cleanupError==ERROR_INVALID_HANDLE);clean();
 seed();f.values={{L"SymbolicLinkValue",REG_SZ,bytes(L"ordinary startup command")}};result=enumerate(userRun);assert(result.state==State::Known&&result.entries.size()==1&&result.entries[0].command==u"ordinary startup command");clean();
 puts("PASS eight exact no-link query-only Registry Startup sources; ancestor/leaf links, denied probes, missing components, raw values, limits, races/cleanup and cancellation; zero host calls");
}
