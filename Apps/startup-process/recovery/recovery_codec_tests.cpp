#include "fixtures.hpp"
#include <cstdio>
#include <cstdlib>
using namespace startup_recovery;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){std::printf("FAIL %d %s\n",__LINE__,#x);++failures;}}while(false)
void resign(Bytes& bytes){bytes.resize(bytes.size()-32);Hash digest{};CHECK(hash(bytes,digest).ok);bytes.insert(bytes.end(),digest.begin(),digest.end());}
int main(){using namespace startup_core;auto record=registryRecord();Ledger ledger{1,{record}},decoded;Bytes bytes;CHECK(encode(ledger,bytes).ok);CHECK(decode(bytes,decoded).ok&&decoded.records.size()==1&&sameSnapshot(decoded.records[0].plan.expected,record.plan.expected));Bytes again;CHECK(encode(decoded,again).ok&&bytes==again);
 Ledger sentinel{99,{}};for(std::size_t i=0;i<bytes.size();++i){Bytes truncated(bytes.begin(),bytes.begin()+i);auto output=sentinel;CHECK(!decode(truncated,output).ok&&output.generation==99);}auto changed=bytes;changed[bytes.size()/2]^=1;CHECK(!decode(changed,sentinel).ok&&sentinel.generation==99);changed=bytes;changed[8]=2;resign(changed);CHECK(!decode(changed,sentinel).ok);changed=bytes;changed.insert(changed.end()-32,0);resign(changed);CHECK(!decode(changed,sentinel).ok);changed=bytes;for(unsigned i=20;i<24;++i)changed[i]=255;resign(changed);CHECK(!decode(changed,sentinel).ok);changed=bytes;changed[bytes.size()-33]^=1;resign(changed);CHECK(!decode(changed,sentinel).ok);Bytes huge(maxBytes+1);CHECK(!decode(huge,sentinel).ok);
 auto duplicate=ledger;duplicate.records.push_back(record);Bytes unchanged{7};CHECK(!encode(duplicate,unchanged).ok&&unchanged==Bytes{7});auto invalid=ledger;invalid.records[0].id={};CHECK(!encode(invalid,unchanged).ok);invalid=ledger;std::get<RegistryId>(invalid.records[0].plan.expected.id).hive=static_cast<Hive>(255);CHECK(!encode(invalid,unchanged).ok);invalid=ledger;invalid.records[0].stage=Stage::ChangedUnverified;invalid.records[0].after=invalid.records[0].plan.expected;invalid.records[0].after->state=static_cast<State>(255);CHECK(!encode(invalid,unchanged).ok);invalid=ledger;invalid.records[0].plan.intended=FolderState{};CHECK(!encode(invalid,unchanged).ok);invalid=ledger;std::get<RegistryState>(invalid.records[0].plan.intended).bytes.resize(maxField+1);CHECK(!encode(invalid,unchanged).ok);
 CHECK(reconcile(record,record.plan.expected)==Stage::NotApplied);auto after=record.plan.expected;after.raw=record.plan.intended;after.revision[0]=2;CHECK(reconcile(record,after)==Stage::AppliedVerified);auto neither=after;std::get<RegistryState>(neither.raw).bytes.push_back(1);CHECK(reconcile(record,neither)==Stage::Conflict);neither=after;neither.state=State::Denied;CHECK(reconcile(record,neither)==Stage::Conflict);record.stage=Stage::AppliedVerified;record.after=after;CHECK(reconcile(record,after)==Stage::AppliedVerified);record.stage=Stage::UndoPrepared;CHECK(reconcile(record,record.plan.expected)==Stage::Undone);CHECK(reconcile(record,after)==Stage::AppliedVerified);record.stage=Stage::Undone;CHECK(reconcile(record,record.plan.expected)==Stage::Undone);CHECK(transition(Stage::Prepared,Stage::ChangedUnverified)&&!transition(Stage::Undone,Stage::Prepared));
 auto partial=registryRecord();partial.stage=Stage::AppliedPartial;partial.error=ERROR_WRITE_FAULT;partial.after=after;std::get<RegistryState>(partial.after->raw).bytes.push_back(7);Ledger partialLedger{2,{partial}};CHECK(encode(partialLedger,changed).ok&&decode(changed,decoded).ok);CHECK(reconcile(partial,*partial.after)==Stage::AppliedPartial);partial.stage=Stage::UndoPrepared;CHECK(encode(Ledger{3,{partial}},changed).ok);CHECK(reconcile(partial,partial.plan.expected)==Stage::Undone&&reconcile(partial,*partial.after)==Stage::AppliedPartial);auto denied=partial.plan.expected;denied.state=State::Denied;CHECK(reconcile(partial,denied)==Stage::UndoConflict);partial.stage=Stage::UndoUnverified;CHECK(reconcile(partial,partial.plan.expected)==Stage::Undone);CHECK(!transition(Stage::UndoPrepared,Stage::ChangedUnverified)&&transition(Stage::UndoPrepared,Stage::UndoUnverified));auto terminal=registryRecord();terminal.stage=Stage::NotApplied;CHECK(reconcile(terminal,after)==Stage::Conflict);terminal=partial;terminal.stage=Stage::Undone;CHECK(reconcile(terminal,*partial.after)==Stage::UndoConflict);
 // Every tagged payload remains owning/lossless, including raw NUL/nontext and high identity widths on x86.
 auto folder=registryRecord(2);folder.plan.expected={FolderId{u"fixture",u"C:\\fixture\\startup\\tool.lnk",false,0x100000001ull,0x200000001ull,0x300000001ull},FolderState{true,{0,255,0},{7,0,9},true},State::Known,{}};auto folderOff=std::get<FolderState>(folder.plan.expected.raw);folderOff.active=false;folder.plan.intended=folderOff;
 auto task=registryRecord(3);task.plan.expected={TaskId{u"fixture",u"\\fixture\\task"},TaskState{true,true,true,std::u16string(u"xml\0tail",8),u"principal",{u"logon",u"timer"}},State::Known,{}};auto taskOff=std::get<TaskState>(task.plan.expected.raw);taskOff.enabled=false;task.plan.intended=taskOff;
 auto service=registryRecord(4);service.plan.expected={ServiceId{u"fixture",u"ordinary"},ServiceState{Start::Automatic,true,u"image",u"account",{0,4,255}},State::Known,{}};auto serviceOff=std::get<ServiceState>(service.plan.expected.raw);serviceOff.start=Start::Disabled;serviceOff.delayed=false;service.plan.intended=serviceOff;Ledger all{7,{registryRecord(),folder,task,service}};CHECK(encode(all,bytes).ok&&decode(bytes,decoded).ok&&decoded.records.size()==4);for(std::size_t i=0;i<4;++i)CHECK(sameSnapshot(all.records[i].plan.expected,decoded.records[i].plan.expected)&&all.records[i].plan.intended==decoded.records[i].plan.intended);CHECK(encode(decoded,again).ok&&again==bytes);
 const auto originalFolder=folder;
 const auto& source=std::get<FolderId>(folder.plan.expected.id);
 folder.savedCopy=FileIdentity{0x400000001ull,{0x11,0xff}};
 CHECK(encode(Ledger{1,{folder}},bytes).ok&&decode(bytes,decoded).ok);
 CHECK(decoded.records.front().savedCopy==folder.savedCopy&&!decoded.records.front().restoredCopy);
 auto invalidCopy=folder;invalidCopy.savedCopy->volume=source.volume;
 CHECK(!encode(Ledger{1,{invalidCopy}},unchanged).ok);
 invalidCopy=registryRecord();invalidCopy.savedCopy=folder.savedCopy;
 CHECK(!encode(Ledger{1,{invalidCopy}},unchanged).ok);
 folder.stage=Stage::UndoPrepared;folder.after=folder.plan.expected;folder.after->raw=folder.plan.intended;
 folder.restoredCopy=FileIdentity{source.volume,{0x77,0x88}};
 CHECK(encode(Ledger{2,{originalFolder,registryRecord()}},again).ok);
 CHECK(decode(again,decoded).ok&&!decoded.records.front().savedCopy);
 CHECK(encode(Ledger{2,{folder,registryRecord()}},bytes).ok&&decode(bytes,decoded).ok);
 CHECK(decoded.records.front().savedCopy==folder.savedCopy&&decoded.records.front().restoredCopy==folder.restoredCopy);
 CHECK(encode(decoded,again).ok&&again==bytes);
 invalidCopy=folder;invalidCopy.restoredCopy->volume=folder.savedCopy->volume;
 CHECK(!encode(Ledger{1,{invalidCopy}},unchanged).ok);
 invalidCopy=folder;invalidCopy.savedCopy.reset();
 CHECK(!encode(Ledger{1,{invalidCopy}},unchanged).ok);
 invalidCopy=folder;invalidCopy.stage=Stage::Undone;invalidCopy.restoredCopy.reset();
 CHECK(!encode(Ledger{1,{invalidCopy}},unchanged).ok);
 auto invalidExtension=codec::payload(folder);
 invalidExtension[invalidExtension.size()-50]=2;
 bool refusedExtension=false;
 try{codec::record(invalidExtension);}catch(const codec::Invalid&){refusedExtension=true;}
 CHECK(refusedExtension);
 std::printf("%s recovery codec %u checks / %u failures\n",failures?"FAIL":"PASS",checks,failures);return failures?1:0;}
