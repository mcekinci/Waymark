#define main coreSuite
#include "windows_fixes_tests.cpp"
#undef main

int main(){
 fresh();
 wayfix_undo::Store store;store.clear();
 const std::wstring windows=L"D:\\Windows",key=L"HKLM\\SYSTEM\\CurrentControlSet\\Fixture";
 const auto select=windows+L"\\System32\\config\\SYSTEM\\Select";
 fake::keys()[select][L"Current"]=fake::dword(1);
 const auto hive=select.substr(0,select.rfind(L'\\'));
 fake::keys()[hive+L"\\ControlSet001"];
 fake::keys()[hive+L"\\ControlSet002"];
 CHECK(offline::open(windows)==0);
 const auto target=offline::map(crashKey);
 fake::keys()[target][L"CrashDumpEnabled"]=dwordVal(0);
 auto dump=*findP(kCrashDumpFix);dump.steps=scan(dump.id,&dump.scanNotice);
 CHECK(offered(dump,true)&&dump.steps.size()==2&&has(dump.scanNotice,L"D:\\Windows\\Minidump")&&has(dump.scanNotice,L"until Waymark PE restarts"));
 auto dumpRun=newRunFor();dumpRun->pe=true;dumpRun->hiveIdentity=offline::currentIdentity();
 const auto mountedSelect=L"HKLM\\"+offline::state().systemMount+L"\\Select";
 fake::keys()[mountedSelect][L"Current"]=dwordVal(2);CHECK(!matchesReview(dump)&&scan(dump.id).empty());
 fake::keys()[mountedSelect][L"Current"]=dwordVal(1);
 {Saver sv{dumpRun,store};std::vector<journal::Entry> changes;CHECK(run(dump,changes,0,&sv).ok);}
 CHECK(dumpRun->changes.size()==2&&has(dumpRun->changes.front()->target,L"ControlSet001"));
 CHECK(fake::keys()[target][L"MinidumpDir"].bytes==szVal(crash_dump::standard).bytes);
 dumpRun->hiveIdentity+=L"wrong";CHECK(entriesFor(dumpRun,store).empty());dumpRun->hiveIdentity=offline::currentIdentity();
 store.clear();
 auto runRecord=newRunFor();runRecord->pe=true;runRecord->hiveIdentity=offline::currentIdentity();
 fake::keys()[offline::map(key)][L"v"]=fake::dword(1);
 Fix fix{9107,L"Offline test",L"",{{StepKind::RegistrySet,key,L"v",0}}};
 {Saver sv{runRecord,store};std::vector<journal::Entry> ignored;CHECK(run(fix,ignored,0,&sv).ok&&!sv.failed);}
 CHECK(runRecord->changes.size()==1);
 if(runRecord->changes.empty())return 1;
 runRecord->changes[0]->state=State::Pending;
 auto restored=std::make_shared<Run>();
 CHECK(wayfix_undo::parse(wayfix_undo::serialise(*runRecord),*restored));
 store.clear();
 runRecord=restored;
 CHECK(store.save(runRecord));
 // Remount the same hive. The fake does not transfer values to a new alias.
 fake::keys()[select][L"Current"]=fake::dword(2);
 CHECK(offline::open(windows)==0&&runRecord->hiveIdentity==offline::currentIdentity());
 const auto root=L"HKLM\\"+offline::state().systemMount;
 const auto first=root+L"\\ControlSet001\\Fixture",second=root+L"\\ControlSet002\\Fixture";
 fake::keys()[first][L"v"]=fake::dword(0);
 fake::keys()[second][L"v"]=fake::dword(7);
 CHECK(!matchesReview(dump));
 auto& restoredCC=fake::keys()[root+L"\\ControlSet001\\Control\\CrashControl"];
 restoredCC=fake::keys()[target];
 auto dumpUndo=entriesFor(dumpRun,store);
 CHECK(dumpUndo.size()==2&&!undoAll(dumpUndo)&&!restoredCC.count(L"MinidumpDir")&&restoredCC[L"CrashDumpEnabled"].bytes==dwordVal(0).bytes);
 store.clear();CHECK(store.save(runRecord));
 auto legacy=newRunFor();legacy->pe=true;legacy->hiveIdentity=runRecord->hiveIdentity;
 auto old=std::make_shared<Change>(*runRecord->changes[0]);old->target=key;
 legacy->changes.push_back(old);CHECK(store.save(legacy));
 const auto saved=savedRuns(store);
 const auto entries=entriesFor(runRecord,store);
 CHECK(saved.size()==2&&runRecord->changes[0]->state==State::Done&&old->state==State::Pending);
 CHECK(entriesFor(legacy,store).empty()&&!wayfix_undo::logText(*legacy).empty());
 old->state=State::Done;
 CHECK(!offline::matches(*legacy)&&entriesFor(legacy,store).empty());
 // Match the repaired value in the new current set too. Undo must still restore only the recorded set.
 fake::keys()[second][L"v"]=fake::dword(0);
 auto undo=entries;
 CHECK(undo.size()==1&&journal::undo(undo[0])==0);
 CHECK(regDword(first.c_str(),L"v")==1&&regDword(second.c_str(),L"v")==0);
 // A valid Current value can still point at a control set that has disappeared.
 fake::keys()[select][L"Current"]=fake::dword(3);
 CHECK(offline::open(windows)==0);
 CHECK(!offered(dump,true)&&scan(dump.id).empty());
 const auto missing=L"HKLM\\"+offline::state().systemMount+L"\\ControlSet003\\Fixture";
 std::vector<journal::Entry> refused;
 CHECK(!run(fix,refused).ok&&refused.empty()&&!fake::keys().count(missing));
 auto missingRun=newRunFor();missingRun->pe=true;missingRun->hiveIdentity=offline::currentIdentity();
 auto missingChange=std::make_shared<Change>(*old);
 missingChange->target=L"HKLM\\SYSTEM\\ControlSet003\\Fixture";
 missingChange->kind=ChangeKind::RegistryDeleted;
 missingChange->values={{L"v",stored(fake::dword(1))}};
 missingRun->changes.push_back(missingChange);
 CHECK(offline::map(missingChange->target).empty()&&entriesFor(missingRun,store).empty());
 CHECK(historyUndoCount(*missingRun)==0);
 missingRun->changes.push_back(runRecord->changes[0]);
 runRecord->changes[0]->state=State::Done;
 CHECK(historyUndoCount(*missingRun)==1&&entriesFor(missingRun,store).size()==1);
 auto staleUndo=entryFor(missingChange,missingRun,store);
 CHECK(journal::undo(staleUndo)==1&&!fake::keys().count(missing));
 CHECK(offline::close()==0);store.clear();
 if(failures)std::fprintf(stderr,"FAIL: offline control-set switch (%d checks)\n",failures);
 return failures?1:0;
}
