// WayFix core: fix catalog, review text, runner and undo, all against the in-memory fake (no real registry,
// service, file, process or clipboard is touched).
#ifndef WINDOWS_FIXES_INERT
#define WINDOWS_FIXES_INERT
#endif
#include <windows.h>
static BOOL WINAPI fixtureWrite(HANDLE,const void*,DWORD,LPDWORD,LPOVERLAPPED);
static BOOL WINAPI fixtureSetFileInfo(HANDLE,FILE_INFO_BY_HANDLE_CLASS,LPVOID,DWORD);
#define WriteFile fixtureWrite
#define SetFileInformationByHandle fixtureSetFileInfo
#include "../src/windows_fixes_core.hpp"
#undef SetFileInformationByHandle
#undef WriteFile
#include <cstdio>
#include <cstdlib>
using namespace fixes;
static int failures=0,checks=0;
#define CHECK(c) do{++checks;if(!(c)){++failures;std::printf("FAIL line %d: %s\n",__LINE__,#c);}}while(0)
static std::wstring captured;
static void capture(std::initializer_list<std::wstring> f){captured+=bench_log::line(f)+L"\n";}
static bool has(const std::wstring&text,const wchar_t*part){return text.find(part)!=std::wstring::npos;}
static std::vector<job_findings::Finding> saved;
static void fresh(){fake::reset();captured.clear();logLine=capture;saved.clear();job_findings::recorder=[](job_findings::Finding& f){saved.push_back(f);return job_findings::Saved::Stored;};accountName=[]{return std::wstring(L"Test User");};}
static const Fix*find(unsigned id){for(auto&f:catalog())if(f.id==id)return &f;return nullptr;}
static DWORD regDword(const wchar_t*key,const wchar_t*name){auto&v=fake::keys()[key][name];DWORD d=0;if(v.bytes.size()==4)memcpy(&d,v.bytes.data(),4);return d;}

static void catalogMatchesChecklist(){fresh();
 // Step counts from legacy-behaviour.md sections 3.1-3.4.
 const struct{unsigned id;size_t steps;}expect[]={{3289,12},{3287,9},{3391,28},{3393,14}}; /* 3289: the six UserChoice deletes were removed (Undo could not restore them) */
 for(auto&e:expect){auto f=find(e.id);CHECK(f&&!f->steps.empty());if(f)CHECK(f->steps.size()==e.steps);}
 for(unsigned id=2961;id<=2964;++id){auto f=find(id);CHECK(f&&f->steps.empty());}
 CHECK(find(3287)&&!undoable(*find(3287))&&undoable(*find(3287),0)&&undoable(*find(3287),1)&&!undoable(*find(3287),2)&&!undoable(*find(3287),3)); /* only a chosen option 2 makes 3287 permanent */CHECK(find(3289)&&undoable(*find(3289)));CHECK(find(3393)&&undoable(*find(3393)));}

static void reviewNamesEveryChange(){fresh();fake::services()[L"Spooler"]=2;
 Fix f{9000,L"Mixed",L"",{{StepKind::RegistrySet,L"HKLM\\SOFTWARE\\T",L"v",1},{StepKind::ServiceStartType,L"Spooler",L"",3},{StepKind::Command,L"ipconfig /flushdns",L"",0}}};
 const auto text=review({&f});
 CHECK(has(text,L"Mixed"));CHECK(has(text,L"Set HKLM\\SOFTWARE\\T\\v = 1"));CHECK(has(text,L"Service Spooler: start type Automatic -> Manual"));
 CHECK(has(text,L"Run: ipconfig /flushdns"));CHECK(has(text,L"Can be undone: no"));
 Fix g{9001,L"Reg",L"",{{StepKind::RegistrySet,L"HKCU\\T",L"v",1}}};CHECK(has(review({&g}),L"Can be undone: yes"));
 Fix h{9002,L"Opt",L"",{{StepKind::RegistrySet,L"HKCU\\T",L"v",1,L"",1}}};CHECK(!has(review({&h}),L"HKCU\\T")&&has(review({&h},1),L"HKCU\\T"));
 Fix k{9009,L"Del",L"",{{StepKind::Command,L"x",L"",0,L"",2}}};CHECK(has(review({&k},2),L"(cannot be undone)")&&!has(review({&k},1),L"Run: x"));}

static void runJournalsBeforeChange(){fresh();fake::keys()[L"HKCU\\T"][L"v"]=fake::dword(0);
 Fix f{9003,L"One",L"",{{StepKind::RegistrySet,L"HKCU\\T",L"v",1}}};std::vector<journal::Entry> session;
 const auto o=run(f,session);
 CHECK(o.ok&&o.stepsRun==1&&regDword(L"HKCU\\T",L"v")==1);CHECK(journal::undoable(session)==1);
 CHECK(saved.size()==1&&saved[0].tool==L"WayFix"&&saved[0].outcome==L"done"&&saved[0].severity==L"info"&&saved[0].summary==L"One: done.");
 CHECK(journal::undo(session[0])==0);CHECK(regDword(L"HKCU\\T",L"v")==0);CHECK(journal::undoable(session)==0);}

static void failureStopsAndUndoesOnlyRun(){fresh();
 fake::keys()[L"HKCU\\T"][L"a"]=fake::dword(7);fake::keys()[L"HKCU\\T"][L"b"]=fake::dword(5);fake::keys()[L"HKCU\\T"][L"c"]=fake::dword(3);
 Fix f{9004,L"Three",L"",{{StepKind::RegistrySet,L"HKCU\\T",L"a",1},{StepKind::RegistrySet,L"HKCU\\T",L"b",1},{StepKind::RegistrySet,L"HKCU\\T",L"c",1}}};
 fake::failAt()=2;std::vector<journal::Entry> session;const auto o=run(f,session);
 CHECK(!o.ok&&o.stepsRun==1&&o.error!=0&&has(o.failedStep,L"b"));
 CHECK(saved.size()==1&&saved[0].outcome==L"failed"&&saved[0].severity==L"problem"&&has(saved[0].summary,L"Three: failed at "));CHECK(regDword(L"HKCU\\T",L"c")==3&&regDword(L"HKCU\\T",L"b")==5&&regDword(L"HKCU\\T",L"a")==1);CHECK(session.size()==1);
 for(auto it=session.rbegin();it!=session.rend();++it)journal::undo(*it);
 CHECK(regDword(L"HKCU\\T",L"a")==7&&regDword(L"HKCU\\T",L"b")==5&&regDword(L"HKCU\\T",L"c")==3);}

static void undoRestoresEveryKind(){fresh();std::vector<journal::Entry> session;
 // (a) a value that did not exist is deleted again
 Fix a{9010,L"New",L"",{{StepKind::RegistrySet,L"HKCU\\N",L"v",4}}};run(a,session);CHECK(fake::keys()[L"HKCU\\N"].count(L"v")==1);CHECK(journal::undo(session.back())==0&&fake::keys()[L"HKCU\\N"].count(L"v")==0);
 // (b) RegistryDelete of a whole key brings its values back
 fake::keys()[L"HKCU\\K"][L"Hash"]=fake::dword(11);fake::keys()[L"HKCU\\K"][L"ProgId"]=fake::dword(22);
 Fix b{9011,L"Del",L"",{{StepKind::RegistryDelete,L"HKCU\\K",L""}}};run(b,session);CHECK(fake::keys().count(L"HKCU\\K")==0);
 CHECK(journal::undo(session.back())==0&&regDword(L"HKCU\\K",L"Hash")==11&&regDword(L"HKCU\\K",L"ProgId")==22);
 // (c) a service start type goes back
 fake::services()[L"Spooler"]=3;Fix c{9012,L"Svc",L"",{{StepKind::ServiceStartType,L"Spooler",L"",2}}};run(c,session);CHECK(fake::services()[L"Spooler"]==2);
 CHECK(journal::undo(session.back())==0&&fake::services()[L"Spooler"]==3);}

static void protectedServiceIsSkippedNotFailed(){fresh();
 fake::services()[L"BFE"]=3;fake::services()[L"Dhcp"]=3;fake::protectedServices().insert(L"BFE");
 Fix f{9013,L"Svcs",L"",{{StepKind::ServiceStartType,L"BFE",L"",2},{StepKind::ServiceStartType,L"Dhcp",L"",2}}};std::vector<journal::Entry> session;const auto o=run(f,session);
 CHECK(o.ok&&o.stepsRun==2&&fake::services()[L"BFE"]==3&&fake::services()[L"Dhcp"]==2&&o.notes.size()==1&&has(o.notes[0],L"skipped (protected): BFE")&&session.size()==1);}

static void fileWriteUndoUsesBackupCopy(){fresh();const std::wstring p=L"C:\\Fake\\hosts.txt";fake::files()[p]="old";
 Fix f{9014,L"Write",L"",{{StepKind::FileOp,p,L"write",0,L"new"}}};std::vector<journal::Entry> session;const auto o=run(f,session);
 CHECK(o.ok&&fake::files()[p]=="new"&&fake::files().size()==1); // the old bytes live in the journal entry, not in a second file
 CHECK(journal::undo(session[0])==0&&fake::files()[p]=="old");
 const std::wstring q=L"C:\\Fake\\fresh.txt";Fix g{9015,L"Write2",L"",{{StepKind::FileOp,q,L"write",0,L"x"}}};run(g,session);CHECK(fake::files().count(q)==1);
 CHECK(journal::undo(session.back())==0&&fake::files().count(q)==0);}

static void nativePathMapsSystem32WhenWow64(){fresh();const std::wstring w=L"C:\\Windows";
 CHECK(nativePath(L"C:\\Windows\\System32\\catroot2",true,w)==L"C:\\Windows\\Sysnative\\catroot2");CHECK(nativePath(L"c:\\windows\\system32",true,w)==L"C:\\Windows\\Sysnative");
 CHECK(nativePath(L"C:\\Windows\\System32\\catroot2",false,w)==L"C:\\Windows\\System32\\catroot2");CHECK(nativePath(L"C:\\Windows\\System32x\\a",true,w)==L"C:\\Windows\\System32x\\a");CHECK(nativePath(L"C:\\Profiles\\a",true,w)==L"C:\\Profiles\\a");}

static void quotedSystem32CommandMapped(){fresh();const std::wstring w=L"C:\\Windows";
 CHECK(nativePath(L"\"C:\\Windows\\System32\\x.exe\" /a",true,w)==L"\"C:\\Windows\\Sysnative\\x.exe\" /a"); // a quoted executable
 CHECK(nativePath(L"cmd /c del C:\\Windows\\System32\\drivers\\etc\\h",true,w)==L"cmd /c del C:\\Windows\\Sysnative\\drivers\\etc\\h"); // a token anywhere in the line
 CHECK(nativePath(L"x \"c:\\windows\\system32\" y C:\\Windows\\System32",true,w)==L"x \"C:\\Windows\\Sysnative\" y C:\\Windows\\Sysnative");
 CHECK(nativePath(L"\"C:\\Windows\\System32\\x.exe\" /a",false,w)==L"\"C:\\Windows\\System32\\x.exe\" /a"); // 64-bit: untouched
 CHECK(nativePath(L"run C:\\Windows\\System32x\\a ipconfig /flushdns",true,w)==L"run C:\\Windows\\System32x\\a ipconfig /flushdns");}

static void deleteValidatesAllDirsFirst(){fresh();const std::wstring keep=L"C:\\Fake\\cmd.com";fake::files()[keep]="x";std::vector<journal::Entry> session;
 Fix f{9040,L"Del2",L"",{{StepKind::FileOp,L"C:\\Fake|C:\\",L"delete",0,L"cmd.com"}}};const auto o=run(f,session); // the second folder is a drive root
 CHECK(!o.ok&&o.error==ERROR_INVALID_PARAMETER&&fake::files().count(keep)==1&&session.empty());
 Fix g{9041,L"Del3",L"",{{StepKind::FileOp,L"C:\\Fake",L"delete",0,L"cmd.com|a\\b"}}};const auto p=run(g,session); // a bad file name is refused before anything goes
 CHECK(!p.ok&&p.error==ERROR_INVALID_PARAMETER&&fake::files().count(keep)==1&&session.empty());}

static void deleteRefusesUnsafeTargets(){fresh();fake::files()[L"C:\\Fake\\keep.txt"]="k";std::vector<journal::Entry> session;
 CHECK(safeDir(L"C:\\Fake\\..foo")&&safeDir(L"C:\\Fake\\"));
 // paths that resolve to a drive root or a bare share are refused; a folder on a share is allowed
 CHECK(!safeDir(L"C:\\.")&&!safeDir(L"C:\\.\\")&&!safeDir(L"C:\\Fake\\.")&&!safeDir(L"\\\\server\\share")&&!safeDir(L"\\\\server\\share\\")&&safeDir(L"\\\\server\\share\\Temp"));
 for(auto bad:{L"",L"C:\\",L"relative\\dir",L"%NOPE%\\x",L"C:\\Fake\\..\\Windows",L"C:\\Fake\\..",L"C:\\Fake/../x",L"\\\\?\\C:\\Fake",L"\\\\.\\C:\\Fake"}){Fix f{9016,L"Clear",L"",{{StepKind::FileOp,bad,L"deleteContents"}}};const auto o=run(f,session);CHECK(!o.ok&&o.error==ERROR_INVALID_PARAMETER);}
 Fix d{9017,L"Del",L"",{{StepKind::FileOp,L"C:\\",L"delete",0,L"cmd.com"}}};CHECK(!run(d,session).ok);
 CHECK(fake::calls()==0&&fake::files().size()==1&&session.empty());}

static void commandMarkedPermanent(){fresh();
 Fix f{9005,L"Cmd",L"",{{StepKind::Command,L"ipconfig /flushdns",L"",0}}};std::vector<journal::Entry> session;
 CHECK(!undoable(f));const auto o=run(f,session);
 CHECK(o.ok&&session.size()==1&&session[0].kind==journal::Permanent&&journal::undoable(session)==0);CHECK(fake::commands().size()==1);}

static void benchLogLine(){fresh();
 Fix f{9006,L"Logged fix",L"",{{StepKind::RegistrySet,L"HKCU\\T",L"v",1}}};std::vector<journal::Entry> session;run(f,session);
 auto r=bench_log::rows(captured); // the shared 7 columns: Date, Operation, Image, Source serial, Disk size, SHA-256, Result
 CHECK(r.size()==1&&r[0].size()==7&&r[0][1]==L"WayFix"&&r[0][2]==L"Logged fix"&&r[0][3].empty()&&r[0][4].empty()&&r[0][5].empty()&&r[0][6]==L"done");
 captured.clear();fake::failAt()=fake::calls()+1;Fix g{9021,L"Bad",L"",{{StepKind::RegistrySet,L"HKCU\\T",L"v",2}}};run(g,session);r=bench_log::rows(captured);
 CHECK(r.size()==1&&r[0].size()==7&&r[0][6].rfind(L"failed: ",0)==0&&has(r[0][6].c_str(),L"HKCU\\T")&&r[0][5].empty());}

static void reviewListsFilesThatWouldChange(){fresh();const std::wstring d=L"C:\\Fake\\Docs";
 fake::attrs()[d+L"\\zz-seeded.txt"]=FILE_ATTRIBUTE_HIDDEN;fake::attrs()[d+L"\\plain.txt"]=FILE_ATTRIBUTE_NORMAL;
 Step s{StepKind::FileAttributes,d,L"clear Hidden and System",FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM};Fix f{9020,L"Attr",L"",{s}};
 auto t=review({&f});
 CHECK(t.rfind(L"Applies to Windows account: Test User",0)==0&&has(t,L"(1 item)")&&has(t,L"C:\\Fake\\Docs\\zz-seeded.txt")&&!has(t,L"plain.txt")&&!has(t,L"could not be read"));
 for(int i=0;i<205;++i)fake::attrs()[d+L"\\m"+std::to_wstring(i)+L".txt"]=FILE_ATTRIBUTE_HIDDEN;
 t=review({&f});CHECK(has(t,L"(206 items)")&&has(t,L"... and 6 more")&&!has(t,L"... and 7 more"));
 fake::attrError()=ERROR_ACCESS_DENIED;t=review({&f});CHECK(has(t,L"Some folders could not be read."));
 fake::reset();Step e{StepKind::FileAttributes,L"%SystemRoot%\\Nope",L"x",FILE_ATTRIBUTE_HIDDEN};Fix g{9022,L"Env",L"",{e}};t=review({&g});
 CHECK(!has(t,L"%SystemRoot%")&&has(t,expand(L"%SystemRoot%").c_str())&&has(t,L"(0 items)"));}

static void fixture3287Options();
static void optionalStepsSkippedUnlessChosen(){fresh();
 Fix f{9007,L"Opt",L"",{{StepKind::RegistrySet,L"HKCU\\T",L"v",1,L"",1}}};std::vector<journal::Entry> session;
 auto o=run(f,session);CHECK(o.ok&&o.stepsRun==0&&session.empty()&&fake::keys().count(L"HKCU\\T")==0);
 o=run(f,session,2);CHECK(o.stepsRun==0&&fake::keys().count(L"HKCU\\T")==0);
 o=run(f,session,1);CHECK(o.stepsRun==1&&regDword(L"HKCU\\T",L"v")==1);fixture3287Options();}

// 3287: option 1 only unhides, option 2 only deletes the rogue .com files, no option does nothing.
static void fixture3287Options(){const auto*f=find(3287);const std::wstring hidden=expand(L"%USERPROFILE%\\Desktop")+L"\\a.txt",rogue=windowsDir()+L"\\cmd.com";
 for(unsigned opt:{0u,1u,2u}){fresh();fake::attrs()[hidden]=FILE_ATTRIBUTE_HIDDEN;fake::files()[rogue]="x";std::vector<journal::Entry> session;auto o=run(*f,session,opt);
  CHECK(o.ok);CHECK(((fake::attrs()[hidden]&FILE_ATTRIBUTE_HIDDEN)==0)==(opt==1));CHECK((fake::files().count(rogue)==0)==(opt==2));CHECK(o.stepsRun==(opt==0?0u:opt==1?8u:1u));}}

static void affectedCountAndAttributeUndo(){fresh();const std::wstring d=L"C:\\Fake\\Docs";
 fake::attrs()[d+L"\\a.txt"]=FILE_ATTRIBUTE_HIDDEN;fake::attrs()[d+L"\\sub\\b.txt"]=FILE_ATTRIBUTE_READONLY|FILE_ATTRIBUTE_SYSTEM;
 fake::attrs()[d+L"\\desktop.ini"]=FILE_ATTRIBUTE_HIDDEN;fake::attrs()[d+L"\\Thumbs.db"]=FILE_ATTRIBUTE_HIDDEN;
 fake::attrs()[d+L"\\link"]=FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_REPARSE_POINT;fake::attrs()[d+L"\\plain.txt"]=FILE_ATTRIBUTE_NORMAL;
 Step s{StepKind::FileAttributes,d,L"clear Hidden and System",FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM};
 CHECK(affectedCount(s)==2);
 Fix f{9008,L"Attr",L"",{s}};std::vector<journal::Entry> session;const auto o=run(f,session);
 CHECK(o.ok&&fake::attrs()[d+L"\\a.txt"]==FILE_ATTRIBUTE_NORMAL&&fake::attrs()[d+L"\\sub\\b.txt"]==FILE_ATTRIBUTE_READONLY&&fake::attrs()[d+L"\\desktop.ini"]==FILE_ATTRIBUTE_HIDDEN);
 CHECK(journal::undo(session[0])==0&&fake::attrs()[d+L"\\a.txt"]==FILE_ATTRIBUTE_HIDDEN&&affectedCount(s)==2);}
// User decision 2026-11-04: hidden subfolders are unhidden too (Hidden only, System kept); reparse points are never touched.
static void hiddenSubfoldersAreUnhidden(){fresh();const std::wstring d=L"C:\\Fake\\Docs";constexpr DWORD D=FILE_ATTRIBUTE_DIRECTORY,H=FILE_ATTRIBUTE_HIDDEN,S=FILE_ATTRIBUTE_SYSTEM;
 auto&a=fake::attrs();a[d+L"\\hs"]=D|H|S;a[d+L"\\h"]=D|H;a[d+L"\\plain"]=D;a[d+L"\\hs\\x.txt"]=H;a[d+L"\\junc"]=D|H|FILE_ATTRIBUTE_REPARSE_POINT;
 const auto before=a;Step s{StepKind::FileAttributes,d,L"clear Hidden and System",H|S};
 CHECK(affectedCount(s)==3);
 Fix f{9030,L"Attr",L"",{s}};std::vector<journal::Entry> session;const auto o=run(f,session);
 CHECK(o.ok&&a[d+L"\\hs"]==(D|S)&&a[d+L"\\h"]==D&&a[d+L"\\plain"]==D&&a[d+L"\\hs\\x.txt"]==FILE_ATTRIBUTE_NORMAL&&a[d+L"\\junc"]==before.at(d+L"\\junc"));
 CHECK(session.size()==1&&journal::undo(session[0])==0&&a==before);}

static DEVMODEW mode(DWORD w,DWORD h,DWORD bits=32,DWORD hz=60){DEVMODEW d{};d.dmSize=sizeof(d);d.dmPelsWidth=w;d.dmPelsHeight=h;d.dmBitsPerPel=bits;d.dmDisplayFrequency=hz;d.dmFields=DM_PELSWIDTH|DM_PELSHEIGHT|DM_BITSPERPEL|DM_DISPLAYFREQUENCY;return d;}
static const std::wstring dev1=L"\\\\.\\DISPLAY1",dev2=L"\\\\.\\DISPLAY2";
static void twoDisplays(){fresh();fake::displayModes()[dev1]={mode(1920,1080),mode(1280,1024),mode(1024,768)};fake::displayModes()[dev2]={mode(1920,1080)};fake::displayCurrent()[dev1]=mode(1920,1080);fake::displayCurrent()[dev2]=mode(1920,1080);}

static void presetsExact(){fresh();using namespace fixes::display;
 const struct{unsigned id;DWORD w,h;}expect[]={{2961,640,480},{2962,800,600},{2963,1024,768},{2964,1280,1024}};
 for(auto&e:expect){const Mode m=preset(e.id);CHECK(m.width==e.w&&m.height==e.h);}}

static void unsupportedRefusedBeforeChange(){fresh();using namespace fixes::display;
 fake::displayModes()[dev1]={mode(1920,1080)};fake::displayCurrent()[dev1]=mode(1920,1080);
 CHECK(!supported({640,480},fake::displayModes()[dev1]));CHECK(supported({1920,1080},fake::displayModes()[dev1]));
 Revert r;CHECK(!request(dev1,{640,480},r,0));CHECK(fake::displayApplies()==0&&!r.active());}

static void revertsWithoutInput(){twoDisplays();using namespace fixes::display;
 Revert r;CHECK(request(dev1,preset(2964),r,0));
 CHECK(fake::displayCurrent()[dev1].dmPelsWidth==1280&&fake::displayCurrent()[dev1].dmPelsHeight==1024&&fake::displayCurrent()[dev1].dmBitsPerPel==32&&fake::displayCurrent()[dev1].dmDisplayFrequency==60);
 CHECK(fake::displayPersists()==0); // dynamic only: a crash or power loss returns to the old mode
 CHECK(r.active()&&r.device()==dev1&&r.previous().dmPelsWidth==1920);
 CHECK(!r.due(14999)&&r.due(15000));
 CHECK(restore(r.device(),r.previous()));
 CHECK(fake::displayCurrent()[dev1].dmPelsWidth==1920&&fake::displayCurrent()[dev1].dmPelsHeight==1080&&fake::displayCurrent()[dev2].dmPelsWidth==1920&&fake::displayPersists()==0);}

static void keepCancels(){twoDisplays();using namespace fixes::display;
 Revert r;CHECK(request(dev1,preset(2963),r,0));r.keep();
 CHECK(!r.due(20000)&&!r.active());}

static void keepPersists(){twoDisplays();using namespace fixes::display;
 Revert r;CHECK(request(dev1,preset(2963),r,0));CHECK(fake::displayPersists()==0);
 CHECK(commit(r));CHECK(fake::displayPersists()==1&&!r.active()&&fake::displayCurrent()[dev1].dmPelsWidth==1024);}

static void stopThenStartUndo(){fresh();fake::serviceStates()[L"Spooler"]=SERVICE_RUNNING;
 Fix f{9050,L"Stop",L"",{{StepKind::ServiceControl,L"Spooler",L"stop"}}};std::vector<journal::Entry> session;
 CHECK(has(review({&f}),L"Stop service Spooler")&&has(review({&f}),L"Can be undone: yes")&&undoable(f));
 const auto o=run(f,session);CHECK(o.ok&&o.stepsRun==1&&fake::serviceStates()[L"Spooler"]==SERVICE_STOPPED&&session.size()==1);
 CHECK(journal::undo(session[0])==0&&fake::serviceStates()[L"Spooler"]==SERVICE_RUNNING);
 Fix g{9051,L"Start",L"",{{StepKind::ServiceControl,L"Spooler",L"stop"},{StepKind::ServiceControl,L"Spooler",L"start"}}};session.clear();
 CHECK(has(review({&g}),L"Start service Spooler")&&run(g,session).ok&&session.size()==2&&fake::serviceStates()[L"Spooler"]==SERVICE_RUNNING);
 CHECK(journal::undo(session[1])==0&&fake::serviceStates()[L"Spooler"]==SERVICE_STOPPED);}

static void stopTimeoutStopsTheFix(){fresh();fake::serviceStates()[L"Spooler"]=SERVICE_RUNNING;fake::hangingServices().insert(L"Spooler");fake::files()[L"C:\\Fake\\Spool\\a.spl"]="x";
 Fix f{9052,L"Spool",L"",{{StepKind::ServiceControl,L"Spooler",L"stop"},{StepKind::FileOp,L"C:\\Fake\\Spool",L"deleteContents"}}};std::vector<journal::Entry> session;
 const auto o=run(f,session);CHECK(!o.ok&&o.error==ERROR_SERVICE_REQUEST_TIMEOUT&&o.stepsRun==0&&has(o.failedStep,L"Stop service Spooler"));
 CHECK(fake::files().count(L"C:\\Fake\\Spool\\a.spl")==1&&session.empty()&&fake::serviceStates()[L"Spooler"]==SERVICE_RUNNING);}

// Windows rebuilds a renamed SoftwareDistribution/catroot2 once its service starts again: Undo all must still finish.
static void renameUndoAfterRebuild(){fresh();fake::serviceStates()[L"wuauserv"]=SERVICE_RUNNING;fake::files()[L"C:\\Fake\\SD\\x"]="old";
 Fix f{9060,L"Update",L"",{{StepKind::ServiceControl,L"wuauserv",L"stop"},{StepKind::FileOp,L"C:\\Fake\\SD",L"rename",0,L"SD.old"},{StepKind::ServiceControl,L"wuauserv",L"start"}}};std::vector<journal::Entry> session;
 CHECK(run(f,session).ok&&session.size()==3&&fake::files().count(L"C:\\Fake\\SD.old\\x")==1);fake::files()[L"C:\\Fake\\SD\\new"]="rebuilt";
 size_t failed=0;for(size_t i=session.size();i-->0;)failed+=journal::undo(session[i]);
 CHECK(failed==0&&fake::files().count(L"C:\\Fake\\SD\\x")==1&&fake::files().count(L"C:\\Fake\\SD.rebuilt\\new")==1&&fake::files().count(L"C:\\Fake\\SD.old\\x")==0&&fake::serviceStates()[L"wuauserv"]==SERVICE_RUNNING);}

// A failed middle step still runs the service start that follows it, and says so.
static void failedStepStillRestartsServices(){fresh();fake::serviceStates()[L"Spooler"]=SERVICE_RUNNING;std::vector<journal::Entry> session;
 Fix f{9061,L"Spool",L"",{{StepKind::ServiceControl,L"Spooler",L"stop"},{StepKind::FileOp,L"C:\\Fake\\missing.txt",L"copy",0,L"C:\\Fake\\b.txt"},{StepKind::ServiceControl,L"Spooler",L"start"}}};
 const auto o=run(f,session);bool told=false;for(auto&n:o.notes)told=told||has(n,L"still ran: Start service Spooler");
 CHECK(!o.ok&&o.stepsRun==1&&has(o.failedStep,L"Copy")&&told&&fake::serviceStates()[L"Spooler"]==SERVICE_RUNNING);
 // A service the run never stopped (here BITS, already stopped on purpose) is not started because an earlier step failed.
 fresh();fake::serviceStates()[L"wuauserv"]=SERVICE_RUNNING;fake::hangingServices().insert(L"wuauserv");fake::serviceStates()[L"BITS"]=SERVICE_STOPPED;std::vector<journal::Entry> s2;
 Fix g{9062,L"Update",L"",{{StepKind::ServiceControl,L"wuauserv",L"stop"},{StepKind::ServiceControl,L"BITS",L"stop"},{StepKind::ServiceControl,L"BITS",L"start"}}};
 const auto o2=run(g,s2);bool started=false;for(auto&n:o2.notes)started=started||has(n,L"Start service BITS");
 CHECK(!o2.ok&&!started&&fake::serviceStates()[L"BITS"]==SERVICE_STOPPED);}

static void alreadyStoppedRecordsNothing(){fresh();fake::serviceStates()[L"Spooler"]=SERVICE_STOPPED;
 Fix f{9053,L"Stop",L"",{{StepKind::ServiceControl,L"Spooler",L"stop"}}};std::vector<journal::Entry> session;const auto o=run(f,session);
 CHECK(o.ok&&o.stepsRun==1&&session.empty()&&o.notes.empty()&&fake::serviceStates()[L"Spooler"]==SERVICE_STOPPED);}

static void missingServiceSkippedWithNote(){fresh();
 Fix f{9054,L"Gone",L"",{{StepKind::ServiceControl,L"NoSuchSvc",L"stop"}}};std::vector<journal::Entry> session;const auto o=run(f,session);
 CHECK(o.ok&&session.empty()&&o.notes.size()==1&&o.notes[0]==L"skipped (missing): NoSuchSvc");}

static void copyStepUndo(){fresh();const std::wstring a=L"C:\\Fake\\a.txt",b=L"C:\\Fake\\b.txt";fake::files()[a]="src";std::vector<journal::Entry> session;
 Fix f{9055,L"Copy",L"",{{StepKind::FileOp,a,L"copy",0,b}}};CHECK(has(review({&f}),(L"Copy "+a+L" to "+b).c_str())&&undoable(f));
 CHECK(run(f,session).ok&&fake::files()[b]=="src"&&journal::undo(session.back())==0&&fake::files().count(b)==0&&fake::files()[a]=="src"); // new destination: undo deletes it
 fake::files()[b]="old";session.clear();CHECK(run(f,session).ok&&fake::files()[b]=="src"&&journal::undo(session.back())==0&&fake::files()[b]=="old"); // existing destination: backed up, restored
 fake::files().erase(a);session.clear();const auto o=run(f,session);CHECK(!o.ok&&o.error==ERROR_FILE_NOT_FOUND&&session.empty()&&fake::files()[b]=="old");}

static void subkeysFromFake(){fresh();fake::keys()[L"HKLM\\K\\A"][L"v"]=fake::dword(1);fake::keys()[L"HKLM\\K\\B\\Deep"][L"v"]=fake::dword(1);fake::keys()[L"HKLM\\K\\B"];fake::keys()[L"HKLM\\KX"];
 std::vector<std::wstring> sub;CHECK(FIX_SYS_REG_SUBKEYS(L"HKLM\\K",sub)==0);std::sort(sub.begin(),sub.end());CHECK(sub.size()==2&&sub[0]==L"A"&&sub[1]==L"B");
 sub.clear();CHECK(FIX_SYS_REG_SUBKEYS(L"HKLM\\Nope",sub)==ERROR_FILE_NOT_FOUND&&sub.empty());}

// ---- FFS fixes (9001-9017) ----
static const std::wstring CLS=L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Class\\",SVC=L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\";
static std::wstring sysPath(const wchar_t*p){return nativePath(expand(p),isWow64());}
static void expectStep(const Fix*f,size_t i,StepKind k,const std::wstring&target,const wchar_t*value=L"",const wchar_t*extra=L""){CHECK(f&&i<f->steps.size());if(!f||i>=f->steps.size())return;auto&s=f->steps[i];CHECK(s.kind==k&&s.target==target&&s.value==value&&s.extra==extra);}
static const Fix*findP(unsigned id){static std::map<unsigned,Fix> keep;auto o=findFix(id);if(!o)return nullptr;return &(keep[id]=*o);} // test-side holder for the by-value result
static void ffsRowsMatchChecklist(){fresh();
 CHECK(findP(9003)&&std::wstring(findP(9003)->name)==L"Cryptographic Services/SSL/Windows Update Combination Fix");
 const auto*a=findP(9001);CHECK(a&&a->steps.size()==3&&std::wstring(a->group)==L"FFS"&&std::wstring(a->name)==L"Cryptographic Services/SSL Fix");
 expectStep(a,0,StepKind::ServiceControl,L"cryptsvc",L"stop");expectStep(a,1,StepKind::FileOp,L"%SystemRoot%\\System32\\catroot2",L"rename",L"catroot2.old");expectStep(a,2,StepKind::ServiceControl,L"cryptsvc",L"start");
 const auto*b=findP(9002);CHECK(b&&b->steps.size()==5&&std::wstring(b->name)==L"Windows Update Fix");
 expectStep(b,0,StepKind::ServiceControl,L"wuauserv",L"stop");expectStep(b,1,StepKind::ServiceControl,L"bits",L"stop");expectStep(b,2,StepKind::FileOp,L"%SystemRoot%\\SoftwareDistribution",L"rename",L"SoftwareDistribution.old");
 expectStep(b,3,StepKind::ServiceControl,L"bits",L"start");expectStep(b,4,StepKind::ServiceControl,L"wuauserv",L"start");
 const auto*h=findP(9008);CHECK(h&&h->steps.size()==2&&std::wstring(h->name)==L"Hosts File Reset");const std::wstring hosts=L"%SystemRoot%\\System32\\drivers\\etc\\hosts";
 expectStep(h,0,StepKind::FileOp,hosts,L"copy",L"%SystemRoot%\\System32\\drivers\\etc\\hosts.waymark-backup");CHECK(h&&h->steps[1].kind==StepKind::FileOp&&h->steps[1].target==hosts&&h->steps[1].value==L"write");
 const auto*p=findP(9012);CHECK(p&&p->steps.size()==3&&std::wstring(p->name)==L"Print Spooler Cleanup");
 expectStep(p,0,StepKind::ServiceControl,L"Spooler",L"stop");expectStep(p,1,StepKind::FileOp,L"%SystemRoot%\\System32\\spool\\PRINTERS",L"deleteContents");expectStep(p,2,StepKind::ServiceControl,L"Spooler",L"start");
 const auto*t=findP(9014);CHECK(t&&t->steps.size()==3&&std::wstring(t->name)==L"Reset TCP/IP only");expectStep(t,0,StepKind::Command,L"\"%SystemRoot%\\System32\\ipconfig.exe\" /release");expectStep(t,1,StepKind::Command,L"\"%SystemRoot%\\System32\\netsh.exe\" int ip reset");expectStep(t,2,StepKind::Command,L"\"%SystemRoot%\\System32\\ipconfig.exe\" /renew");
 const auto*w=findP(9015);CHECK(w&&w->steps.size()==1&&std::wstring(w->name)==L"Reset Winsock only");expectStep(w,0,StepKind::Command,L"\"%SystemRoot%\\System32\\netsh.exe\" winsock reset");
 CHECK(t&&w&&std::wstring(t->summary)==L"Restart Windows to finish."&&std::wstring(w->summary)==L"Restart Windows to finish.");
 const auto*m=findP(9017);CHECK(m&&m->steps.size()==4&&std::wstring(m->name)==L"Windows Installer (MSI) Fix");
 expectStep(m,0,StepKind::ServiceControl,L"msiserver",L"stop");expectStep(m,1,StepKind::Command,L"\"%SystemRoot%\\System32\\msiexec.exe\" /unreg");expectStep(m,2,StepKind::Command,L"\"%SystemRoot%\\System32\\msiexec.exe\" /regserver");expectStep(m,3,StepKind::ServiceStartType,L"msiserver");CHECK(m&&m->steps[3].data==SERVICE_DEMAND_START);
 CHECK(findP(3391)&&std::wstring(findP(3391)->group)==L"Repairs"&&std::wstring(findP(2961)->group)==L"Display"&&findP(9006)&&std::wstring(findP(9006)->group)==L"FFS"&&!findP(9004)&&!findP(9013));}

static void combinationsConcatenate(){fresh();
 auto same=[](const Fix*c,std::initializer_list<const Fix*> parts){size_t n=0;for(auto*x:parts)n+=x->steps.size();if(!c||c->steps.size()!=n)return false;size_t at=0;
  for(auto*x:parts)for(auto&s:x->steps){auto&d=c->steps[at++];if(d.kind!=s.kind||d.target!=s.target||d.value!=s.value||d.extra!=s.extra||d.data!=s.data)return false;}return true;};
 CHECK(same(findP(9003),{findP(9001),findP(9002)})&&std::wstring(findP(9003)->group)==L"FFS");
 CHECK(same(findP(9016),{findP(9015),findP(9008),findP(9014)})&&std::wstring(findP(9016)->name)==L"Reset network settings");}

static void seedClass(const wchar_t*guid,const wchar_t*value,std::initializer_list<const wchar_t*> names){std::vector<std::wstring> v;for(auto n:names)v.push_back(n);fake::keys()[CLS+guid][value]=multiSzVal(v);}
static void seedService(const wchar_t*name){fake::keys()[SVC+name][L"Start"]=fake::dword(3);}
static void filterScanFindsInvalid(){fresh();seedService(L"volsnap");seedService(L"fvevol");
 seedClass(L"{A}",L"UpperFilters",{L"fvevol",L"GoneDriver",L"volsnap"});seedClass(L"{B}",L"LowerFilters",{L"volsnap"});
 const auto steps=filterSteps();CHECK(steps.size()==1);if(steps.size()!=1)return;auto&s=steps[0];
 CHECK(s.kind==StepKind::RegistrySet&&s.target==CLS+L"{A}"&&s.value==L"UpperFilters"&&s.regType==REG_MULTI_SZ&&multiSzNames(stepVal(s))==std::vector<std::wstring>({L"fvevol",L"volsnap"}));
 const auto*f=findP(9006);CHECK(f&&f->steps.size()==1&&runnable(*f)&&has(review({f}),L"UpperFilters = fvevol, volsnap (now: fvevol, GoneDriver, volsnap)"));
 std::vector<journal::Entry> session;const auto o=run(*f,session);auto names=multiSzNames(fake::keys()[CLS+L"{A}"][L"UpperFilters"]);
 CHECK(o.ok&&names.size()==2&&names[0]==L"fvevol"&&names[1]==L"volsnap"&&journal::undo(session[0])==0);names=multiSzNames(fake::keys()[CLS+L"{A}"][L"UpperFilters"]);CHECK(names.size()==3&&names[1]==L"GoneDriver");
 // every entry invalid: an empty list is written, the value is kept
 fake::keys()[CLS+L"{C}"][L"LowerFilters"]=multiSzVal({L"Nope"});const auto*g=findP(9006);session.clear();
 CHECK(g&&g->steps.size()==2&&run(*g,session).ok&&fake::keys()[CLS+L"{C}"].count(L"LowerFilters")==1&&multiSzNames(fake::keys()[CLS+L"{C}"][L"LowerFilters"]).empty()&&fake::keys()[CLS+L"{C}"][L"LowerFilters"].type==REG_MULTI_SZ);}

static void filterScanIgnoresCaseAndAutocheck(){fresh();seedService(L"Ntfs");
 seedClass(L"{A}",L"UpperFilters",{L"NTFS",L"AutoCheck",L"autocheck"});seedClass(L"{B}",L"LowerFilters",{L"ntfs"});
 CHECK(filterSteps().empty());}

static void noInvalidFiltersCannotRun(){fresh();seedService(L"volsnap");seedClass(L"{A}",L"UpperFilters",{L"volsnap"});
 const auto*f=findP(9006);CHECK(f&&f->steps.empty()&&!runnable(*f)&&has(review({f}),L"All driver classes have valid upper and lower filters."));
 CHECK(!runnable(*findP(2961))&&runnable(*findP(9001)));}

static void hostsResetBacksUpThenWrites(){fresh();const auto hosts=sysPath(L"%SystemRoot%\\System32\\drivers\\etc\\hosts");fake::files()[hosts]="127.0.0.1 evil\r\n";
 const auto*f=findP(9008);std::vector<journal::Entry> session;const auto o=run(*f,session);
 const std::string text="# Copyright (c) 1993-2009 Microsoft Corp.\r\n#\r\n# This is a sample HOSTS file used by Microsoft TCP/IP for Windows.\r\n#\r\n# localhost name resolution is handled within DNS itself.\r\n#\t127.0.0.1       localhost\r\n#\t::1             localhost\r\n";
 CHECK(o.ok&&fake::files()[hosts]==text&&fake::files()[hosts+L".waymark-backup"]=="127.0.0.1 evil\r\n"&&undoable(*f)&&std::count(text.begin(),text.end(),'\n')==7);
 CHECK(std::all_of(text.begin(),text.end(),[](char c){return c>0;})); // pure ASCII
 for(auto it=session.rbegin();it!=session.rend();++it)CHECK(journal::undo(*it)==0);
 CHECK(fake::files()[hosts]=="127.0.0.1 evil\r\n"&&fake::files().count(hosts+L".waymark-backup")==0);}

static void renameTwiceUsesNextFreeName(){fresh();const auto sd=sysPath(L"%SystemRoot%\\SoftwareDistribution");fake::serviceStates()[L"wuauserv"]=SERVICE_RUNNING;fake::serviceStates()[L"bits"]=SERVICE_RUNNING;
 const auto*f=findP(9002);std::vector<journal::Entry> s1,s2;
 fake::files()[sd+L"\\a"]="1";CHECK(run(*f,s1).ok&&fake::files().count(sd+L".old\\a")==1);
 fake::files()[sd+L"\\b"]="2";CHECK(has(review({f}),(L"Rename "+expand(L"%SystemRoot%\\SoftwareDistribution")+L" to SoftwareDistribution.old-2").c_str()));
 const auto o=run(*f,s2);CHECK(o.ok&&fake::files().count(sd+L".old-2\\b")==1&&fake::files().count(sd+L".old\\a")==1&&fake::serviceStates()[L"wuauserv"]==SERVICE_RUNNING&&fake::serviceStates()[L"bits"]==SERVICE_RUNNING);
 for(auto it=s2.rbegin();it!=s2.rend();++it)CHECK(journal::undo(*it)==0);CHECK(fake::files().count(sd+L"\\b")==1&&fake::files().count(sd+L".old-2\\b")==0&&fake::files().count(sd+L".old\\a")==1);
 fake::files().erase(sd+L"\\b");for(auto it=s1.rbegin();it!=s1.rend();++it)CHECK(journal::undo(*it)==0);CHECK(fake::files().count(sd+L"\\a")==1&&fake::files().count(sd+L".old\\a")==0);}

static void hostsBackupNeverOverwritten(){fresh();const auto hosts=sysPath(L"%SystemRoot%\\System32\\drivers\\etc\\hosts");fake::files()[hosts]="one";const auto*f=findP(9008);std::vector<journal::Entry> s;
 CHECK(run(*f,s).ok&&fake::files()[hosts+L".waymark-backup"]=="one");fake::files()[hosts]="two";
 CHECK(has(review({f}),L"hosts.waymark-backup-2")&&run(*f,s).ok&&fake::files()[hosts+L".waymark-backup"]=="one"&&fake::files()[hosts+L".waymark-backup-2"]=="two");
 CHECK(journal::undo(s.back())==0&&fake::files()[hosts]=="two");
 CHECK(journal::undo(s[s.size()-2])==0&&!fake::files().count(hosts+L".waymark-backup-2"));
 CHECK(journal::undo(s[1])!=0&&fake::files()[hosts]=="two"&&!s[1].undone);}

static void successiveFileUndo(){
 fresh();const std::wstring path=L"C:\\Fake\\hosts.txt";fake::files()[path]="original";
 Fix first{9071,L"Write",L"",{{StepKind::FileOp,path,L"write",0,L"first"}}},second{9072,L"Write",L"",{{StepKind::FileOp,path,L"write",0,L"second"}}};
 std::vector<journal::Entry> earlier,later;
 CHECK(run(first,earlier).ok&&run(second,later).ok&&fake::files()[path]=="second");
 CHECK(journal::undo(later.back())==0&&fake::files()[path]=="first");
 CHECK(journal::undo(earlier.back())==0&&fake::files()[path]=="original");
}

static void hostsResetWithNoHostsFile(){fresh();const auto hosts=sysPath(L"%SystemRoot%\\System32\\drivers\\etc\\hosts");const auto*f=findP(9008);std::vector<journal::Entry> s;
 const auto o=run(*f,s);CHECK(o.ok&&o.notes.size()==1&&o.notes[0]==L"skipped (missing): hosts"&&fake::files().count(hosts)==1&&fake::files().count(hosts+L".waymark-backup")==0&&s.size()==1);
 CHECK(journal::undo(s[0])==0&&fake::files().count(hosts)==0);}

static void spoolerCleanupStopsDeletesStarts(){fresh();const auto dir=sysPath(L"%SystemRoot%\\System32\\spool\\PRINTERS");fake::serviceStates()[L"Spooler"]=SERVICE_RUNNING;fake::files()[dir+L"\\1.spl"]="x";fake::files()[dir+L"\\2.shd"]="y";fake::files()[L"C:\\Fake\\keep.txt"]="k";
 const auto*f=findP(9012);std::vector<journal::Entry> session;const auto o=run(*f,session);
 CHECK(o.ok&&o.stepsRun==3&&fake::files().size()==1&&fake::serviceStates()[L"Spooler"]==SERVICE_RUNNING&&!undoable(*f)&&has(review({f}),L"cannot be undone"));
 fresh();fake::serviceStates()[L"Spooler"]=SERVICE_RUNNING;fake::hangingServices().insert(L"Spooler");fake::files()[dir+L"\\1.spl"]="x";session.clear();
 CHECK(!run(*f,session).ok&&fake::files().count(dir+L"\\1.spl")==1);}

static void restartNeededFlagged(){fresh();const std::set<unsigned> restart{9014u,9015u,9016u,kSafeModeFix,kCheckDiskFix,9027u,9037u,kProfileFix,9040u,kCrashDumpFix};
 for(unsigned id:restart){auto f=findP(id);CHECK(f&&f->restartNeeded);}
 for(auto&f:catalog())if(!restart.count(f.id))CHECK(!f.restartNeeded);}

static void noLeaveOutItems(){fresh();seedService(L"x");seedClass(L"{A}",L"UpperFilters",{L"Gone"});
 const wchar_t*banned[]={L"regsvr32",L"everyoneincludesanonymous",L"remotecomputer\\namespace",L"senetworklogonright",L"{4d36e96a",L"{4d36e972",L".reg"};
 std::vector<const Fix*> all;for(auto&f:catalog())all.push_back(&f);all.push_back(findP(9006));
 for(auto f:all){if(f->id<9001)continue; // the older repairs (3289 handles .reg files) are not FFS rows
  for(auto&s:f->steps)for(auto*field:{&s.target,&s.value,&s.extra}){std::wstring low=*field;for(auto&c:low)c=wchar_t(towlower(c));for(auto b:banned)CHECK(low.find(b)==std::wstring::npos);}}}

// C2 fixes (Phase 2 deferred minors).
static void nativePathNeedsLeftBoundary(){fresh();const std::wstring w=L"C:\\Windows";
 CHECK(nativePath(L"D:\\xC:\\Windows\\System32\\a",true,w)==L"D:\\xC:\\Windows\\System32\\a"&&nativePath(L"xC:\\Windows\\System32",true,w)==L"xC:\\Windows\\System32");
 CHECK(nativePath(L"C:\\Windows\\System32\\a",true,w)==L"C:\\Windows\\Sysnative\\a"&&nativePath(L"a \"C:\\Windows\\System32\\b\" c:\\windows\\system32",true,w)==L"a \"C:\\Windows\\Sysnative\\b\" C:\\Windows\\Sysnative");}

// A service already STOP_PENDING / START_PENDING is waited on, not sent a request it would refuse with 1061; the wait is bounded by the timeout.
static void pendingServiceIsPolled(){fresh();
 for(bool start:{false,true}){const DWORD pend=start?SERVICE_START_PENDING:SERVICE_STOP_PENDING,want=start?SERVICE_RUNNING:SERVICE_STOPPED;
  ULONGLONG clock=0;int polls=0,sends=0;DWORD state=pend;
  auto q=[&](DWORD&c){c=state;if(++polls>=3)state=want;return DWORD(0);};auto send=[&]()->DWORD{++sends;return ERROR_SERVICE_CANNOT_ACCEPT_CTRL;};
  CHECK(sys::driveService(start,30000,q,send,[&]{return clock;},[&]{clock+=250;})==0&&sends==0&&polls==4);
  clock=0;sends=0;state=pend;DWORD r=sys::driveService(start,1000,[&](DWORD&c){c=state;return DWORD(0);},send,[&]{return clock;},[&]{clock+=250;});
  CHECK(r==ERROR_SERVICE_REQUEST_TIMEOUT&&sends==0&&clock==1000);} // never settles: times out
 { // a settled service still gets the request, and the wait then polls to the target
  ULONGLONG clock=0;int sends=0;DWORD state=SERVICE_RUNNING;
  CHECK(sys::driveService(false,30000,[&](DWORD&c){c=state;return DWORD(0);},[&]()->DWORD{++sends;state=SERVICE_STOPPED;return 0;},[&]{return clock;},[&]{clock+=250;})==0&&sends==1);
  state=SERVICE_STOPPED;sends=0;CHECK(sys::driveService(false,30000,[&](DWORD&c){c=state;return DWORD(0);},[&]()->DWORD{++sends;return 0;},[&]{return clock;},[&]{clock+=250;})==0&&sends==0); // already there
  state=SERVICE_START_PENDING;sends=0;int n=0; // opposite pending: wait it out, then send the stop
  CHECK(sys::driveService(false,30000,[&](DWORD&c){if(state==SERVICE_START_PENDING&&++n>2)state=SERVICE_RUNNING;c=state;return DWORD(0);},[&]()->DWORD{++sends;state=SERVICE_STOPPED;return 0;},[&]{return clock;},[&]{clock+=250;})==0&&sends==1);}}

static void reviewWarnsOfRunningDependents(){fresh();fake::serviceStates()[L"Spooler"]=SERVICE_RUNNING;fake::serviceStates()[L"Fax"]=SERVICE_RUNNING;fake::serviceStates()[L"Idle"]=SERVICE_STOPPED;
 fake::dependents()[L"Spooler"]={L"Fax",L"Idle"};Fix f{9060,L"Stop",L"",{{StepKind::ServiceControl,L"Spooler",L"stop"}}};
 auto t=review({&f});CHECK(has(t,L"Warning: running services depend on Spooler (Fax)")&&has(t,L"will fail")&&!has(t,L"Idle"));
 fake::serviceStates()[L"Fax"]=SERVICE_STOPPED;CHECK(!has(review({&f}),L"Warning")); // nothing running depends on it
 fake::serviceStates()[L"Fax"]=SERVICE_RUNNING;fake::serviceStates()[L"Spooler"]=SERVICE_STOPPED;CHECK(!has(review({&f}),L"Warning")); // already stopped
 Fix g{9061,L"Start",L"",{{StepKind::ServiceControl,L"Spooler",L"start"}}};fake::serviceStates()[L"Spooler"]=SERVICE_RUNNING;CHECK(!has(review({&g}),L"Warning"));}

static void reviewSaysMissingHostsCopyIsSkipped(){fresh();const auto hosts=sysPath(L"%SystemRoot%\\System32\\drivers\\etc\\hosts");const auto*f=findP(9008);
 auto t=review({f});CHECK(!has(t,L"hosts.waymark-backup")&&has(t,L"Skip the copy of")&&has(t,L"the file is missing")&&has(t,L"Write file"));
 fake::files()[hosts]="x";t=review({f});CHECK(has(t,L"Copy ")&&has(t,L"hosts.waymark-backup")&&!has(t,L"Skip the copy"));}

// %SystemRoot% / %windir% in the environment (writable under HKCU\Environment) never build a path; other variables still expand.
static void windowsFolderIgnoresEnvironment(){fresh();wchar_t sr[512]{},wd[512]{};const DWORD a=GetEnvironmentVariableW(L"SystemRoot",sr,512),b=GetEnvironmentVariableW(L"windir",wd,512);
 SetEnvironmentVariableW(L"SystemRoot",L"C:\\Evil");SetEnvironmentVariableW(L"windir",L"C:\\Evil2");SetEnvironmentVariableW(L"WFX_TEST_VAR",L"C:\\Other");
 CHECK(windowsDir()==L"C:\\Windows"&&expand(L"%SystemRoot%\\System32\\x")==L"C:\\Windows\\System32\\x"&&expand(L"%WINDIR%\\a|%windir%")==L"C:\\Windows\\a|C:\\Windows"&&expand(L"%WFX_TEST_VAR%\\y")==L"%WFX_TEST_VAR%\\y");
 const auto*f=findP(9012);auto t=review({f});CHECK(has(t,L"C:\\Windows\\System32\\spool\\PRINTERS")&&!has(t,L"Evil"));
 fake::serviceStates()[L"Spooler"]=SERVICE_RUNNING;const auto good=sysPath(L"%SystemRoot%\\System32\\spool\\PRINTERS")+L"\\1.spl";fake::files()[good]="x";fake::files()[L"C:\\Evil\\System32\\spool\\PRINTERS\\1.spl"]="y";std::vector<journal::Entry> s;
 const auto*rogue=findP(3287);fake::files()[L"C:\\Windows\\cmd.com"]="r";fake::files()[L"C:\\Evil\\cmd.com"]="r";
 CHECK(run(*f,s).ok&&fake::files().count(L"C:\\Evil\\System32\\spool\\PRINTERS\\1.spl")==1&&fake::files().count(good)==0);
 CHECK(run(*rogue,s,2).ok&&fake::files().count(L"C:\\Evil\\cmd.com")==1&&fake::files().count(L"C:\\Windows\\cmd.com")==0);
 if(a&&a<512)SetEnvironmentVariableW(L"SystemRoot",sr);else SetEnvironmentVariableW(L"SystemRoot",nullptr);if(b&&b<512)SetEnvironmentVariableW(L"windir",wd);else SetEnvironmentVariableW(L"windir",nullptr);SetEnvironmentVariableW(L"WFX_TEST_VAR",nullptr);}

// USERPROFILE / APPDATA / ProgramData in the environment (HKCU\Environment) never build a path either: 3287 acts on the trusted folders only.
static void userFoldersIgnoreEnvironment(){fresh();const wchar_t*names[]={L"USERPROFILE",L"APPDATA",L"ProgramData"};wchar_t old[3][512]{};DWORD had[3]{};
 for(int i=0;i<3;++i){had[i]=GetEnvironmentVariableW(names[i],old[i],512);SetEnvironmentVariableW(names[i],L"C:\\Evil");}
 CHECK(expand(L"%USERPROFILE%\\Desktop")==L"C:\\Profiles\\Test\\Desktop"&&expand(L"%userprofile%")==L"C:\\Profiles\\Test"&&expand(L"%APPDATA%\\x")==L"C:\\Profiles\\Test\\AppData\\Roaming\\x"&&expand(L"%ProgramData%\\x")==L"C:\\ProgramData\\x");
 const auto*f=find(3287);auto t=review({f},3);CHECK(!has(t,L"Evil")&&has(t,L"C:\\Profiles\\Test\\Desktop")&&has(t,L"C:\\Profiles\\Test\\AppData\\Roaming\\Microsoft\\Windows\\Start Menu")&&has(t,L"C:\\ProgramData\\Microsoft\\Windows\\Start Menu"));
 fake::attrs()[L"C:\\Evil\\Desktop\\a.txt"]=FILE_ATTRIBUTE_HIDDEN;fake::attrs()[L"C:\\Evil\\Microsoft\\Windows\\Start Menu\\b.txt"]=FILE_ATTRIBUTE_HIDDEN;
 fake::attrs()[L"C:\\Profiles\\Test\\Desktop\\a.txt"]=FILE_ATTRIBUTE_HIDDEN;fake::attrs()[L"C:\\ProgramData\\Microsoft\\Windows\\Start Menu\\c.txt"]=FILE_ATTRIBUTE_HIDDEN;std::vector<journal::Entry> s;
 CHECK(run(*f,s,1).ok&&fake::attrs()[L"C:\\Evil\\Desktop\\a.txt"]==FILE_ATTRIBUTE_HIDDEN&&fake::attrs()[L"C:\\Evil\\Microsoft\\Windows\\Start Menu\\b.txt"]==FILE_ATTRIBUTE_HIDDEN&&fake::attrs()[L"C:\\Profiles\\Test\\Desktop\\a.txt"]==FILE_ATTRIBUTE_NORMAL&&fake::attrs()[L"C:\\ProgramData\\Microsoft\\Windows\\Start Menu\\c.txt"]==FILE_ATTRIBUTE_NORMAL); // the real folders are still cleared
 for(int i=0;i<3;++i)SetEnvironmentVariableW(names[i],had[i]&&had[i]<512?old[i]:nullptr);}

// Interpose only at the Win32 calls so the fixture follows native staging, rename and cleanup.
static bool shortFileWrite=false;
static unsigned shortFileWrites=0;
static BOOL WINAPI fixtureWrite(HANDLE file,const void* bytes,DWORD count,LPDWORD written,LPOVERLAPPED io){
 if(shortFileWrite&&count){
  ++shortFileWrites;
  return WriteFile(file,bytes,count-1,written,io);
 }
 return WriteFile(file,bytes,count,written,io);
}
static std::wstring publishPath;
static std::function<bool()> beforeFilePublish;
static BOOL WINAPI fixtureSetFileInfo(HANDLE file,FILE_INFO_BY_HANDLE_CLASS kind,LPVOID data,DWORD size){
 if(beforeFilePublish&&(kind==FileRenameInfo||kind==FileRenameInfoEx)){
  const auto info=static_cast<const FILE_RENAME_INFO*>(data);
  if(publishPath==std::wstring(info->FileName,info->FileNameLength/sizeof(wchar_t))){
   const auto act=std::exchange(beforeFilePublish,{});
   if(!act()){SetLastError(ERROR_WRITE_FAULT);return FALSE;}
  }
 }
 return SetFileInformationByHandle(file,kind,data,size);
}
static std::vector<std::wstring> fileSiblings(const std::wstring& path,const wchar_t* suffix){
 std::vector<std::wstring> out;WIN32_FIND_DATAW data{};
 const auto found=FindFirstFileW((path+suffix+L"*").c_str(),&data);
 if(found==INVALID_HANDLE_VALUE)return out;
 const auto directory=path.substr(0,path.rfind(L'\\')+1);
 do{out.push_back(directory+data.cFileName);}while(FindNextFileW(found,&data));
 FindClose(found);return out;
}
// ---- final fix wave ----
// The old bytes of a replaced file stay in the journal entry (memory): nothing is written to a temp folder, Undo works from memory, and a file over the cap is refused.
static void fileUndoOnScratch(){
 wchar_t folder[MAX_PATH]{},path[MAX_PATH]{};
 if(!GetTempPathW(_countof(folder),folder)||!GetTempFileNameW(folder,L"wmf",0,path)){CHECK(false);return;}
 FileChange initial,edit;
 CHECK(sys::installFile(path,"old",initial,false)==0);
 CHECK(sys::installFile(path,"new",edit,false)==0);
 std::string bytes;
 CHECK(sys::fileRead(path,bytes,maxBackup)==0&&bytes=="new");
 CHECK(sys::undoFile(path,edit)==0);
 CHECK(sys::fileRead(path,bytes,maxBackup)==0&&bytes=="old");

 CHECK(sys::installFile(path,"new",edit,false)==0);
 {
  // Simulate an editor's last-moment save at the real publication call.
  const sys::FileParent parent(path);
  publishPath=parent.absolute+parent.leaf;
 }
 const auto rivalPath=std::wstring(path)+L".editor";
 beforeFilePublish=[&]{
  FileChange rival;
  const auto result=sys::installFile(rivalPath,"editor's save",rival,true);
  CHECK(result==0);
  offline_windows::FileHandle handle{CreateFileW(rivalPath.c_str(),DELETE,FILE_SHARE_READ|FILE_SHARE_DELETE,
   nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
  auto rename=registry_restore::renameInfo(publishPath);
  reinterpret_cast<FILE_RENAME_INFO*>(rename.data())->Flags=FILE_RENAME_FLAG_REPLACE_IF_EXISTS|FILE_RENAME_FLAG_POSIX_SEMANTICS;
  CHECK(handle.handle!=INVALID_HANDLE_VALUE&&SetFileInformationByHandle(handle.handle,FileRenameInfoEx,rename.data(),DWORD(rename.size())));
  return true;
 };
 CHECK(sys::undoFile(path,edit)!=0&&!beforeFilePublish);
 beforeFilePublish={};
 CHECK(sys::fileRead(path,bytes,maxBackup)==0&&bytes=="editor's save");
 CHECK(fileSiblings(path,L".waymark-stage-").empty());
 const auto saved=fileSiblings(path,L".waymark-saved-");
 CHECK(saved.size()==1&&sys::fileRead(saved.front(),bytes,maxBackup)==0&&bytes=="new");
 for(const auto& sibling:saved)DeleteFileW(sibling.c_str());
 DeleteFileW(rivalPath.c_str());
 DeleteFileW(path);
 FileChange created;
 CHECK(sys::installFile(path,"created",created,true)==0);
 CHECK(sys::undoFile(path,created)==0&&GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES);
 DeleteFileW(path);
}
static void guardedFilePublication(){
 fresh();
 const std::wstring path=L"C:\\Fake\\hosts.txt";fake::files()[path]="old";
 Fix fix{9071,L"Write",L"",{{StepKind::FileOp,path,L"write",0,L"new"}}};
 std::vector<journal::Entry> session;
 fake::failAt()=1;
 CHECK(!run(fix,session).ok&&session.empty()&&fake::files()[path]=="old");
 fake::failAt()=0;CHECK(run(fix,session).ok);
 fake::failAt()=fake::calls()+1;
 CHECK(journal::undo(session.back())!=0&&!session.back().undone&&fake::files()[path]=="new");
 fake::failAt()=0;CHECK(journal::undo(session.back())==0&&fake::files()[path]=="old");

 wchar_t folder[MAX_PATH]{},scratch[MAX_PATH]{};
 if(!GetTempPathW(_countof(folder),folder)||!GetTempFileNameW(folder,L"wmf",0,scratch)){CHECK(false);return;}
 FileChange initial,failed;
 CHECK(sys::installFile(scratch,"native old",initial,false)==0);
 shortFileWrites=0;
 shortFileWrite=true;
 const auto writeError=sys::installFile(scratch,"native new",failed,false);
 shortFileWrite=false;
 std::string bytes;
 CHECK(shortFileWrites==1&&writeError==ERROR_WRITE_FAULT);
 CHECK(sys::fileRead(scratch,bytes,maxBackup)==0&&bytes=="native old");
 CHECK(fileSiblings(scratch,L".waymark-stage-").empty()&&fileSiblings(scratch,L".waymark-saved-").empty());

 {
  const sys::FileParent parent(scratch);
  publishPath=parent.absolute+parent.leaf;
 }
 beforeFilePublish=[]{return false;};
 CHECK(sys::installFile(scratch,"native new",failed,false)==ERROR_WRITE_FAULT&&!beforeFilePublish);
 beforeFilePublish={};
 CHECK(sys::fileRead(scratch,bytes,maxBackup)==0&&bytes=="native old");
 CHECK(fileSiblings(scratch,L".waymark-stage-").empty()&&fileSiblings(scratch,L".waymark-saved-").empty());
 DeleteFileW(scratch);
}
static void undoBackupLivesInMemory(){fresh();const std::wstring p=L"C:\\Fake\\hosts.txt";fake::files()[p]="old";Fix f{9070,L"Write",L"",{{StepKind::FileOp,p,L"write",0,L"new"}}};std::vector<journal::Entry> session;
 CHECK(run(f,session).ok&&fake::files().size()==1&&fake::files()[p]=="new");fake::files()[p]="edited by someone";CHECK(journal::undo(session[0])!=0&&!session[0].undone&&fake::files()[p]=="edited by someone");
 fake::files()[p]="new";++fake::fileIdentities()[p];
 CHECK(journal::undo(session[0])!=0&&fake::files()[p]=="new");
 fake::files().erase(p);CHECK(journal::undo(session[0])!=0&&!fake::files().count(p));
 CHECK(run(f,session).ok);fake::files()[p]="edited after creation";
 CHECK(journal::undo(session.back())!=0&&fake::files()[p]=="edited after creation");
 fresh();fake::files()[p]=std::string(maxBackup+1,'x');session.clear();const auto o=run(f,session);
 CHECK(!o.ok&&o.error==ERROR_FILE_TOO_LARGE&&fake::files()[p].size()==maxBackup+1&&session.empty()&&fake::files().size()==1); // refused, file untouched, no disk copy
 fake::files()[p]=std::string(maxBackup,'x');CHECK(run(f,session).ok&&fake::files()[p]=="new");
 const std::wstring a=L"C:\\Fake\\a.txt",b=L"C:\\Fake\\b.txt";fresh();fake::files()[a]="src";fake::files()[b]=std::string(maxBackup+1,'y');Fix c{9071,L"Copy",L"",{{StepKind::FileOp,a,L"copy",0,b}}};session.clear();
 CHECK(!run(c,session).ok&&fake::files()[b].size()==maxBackup+1&&session.empty());}

// An untrusted anchor stays a non-path; a '%' inside a value is never expanded again; only the five known variables are replaced.
static void expandIsStrict(){fresh();SetEnvironmentVariableW(L"WAYMARK_NO_FOLDER",L"C:\\Evil");SetEnvironmentVariableW(L"WFX_X",L"C:\\Evil");
 fake::anchorsTrusted()=false;auto e=expand(L"%USERPROFILE%\\Desktop");CHECK(e.find(L"Evil")==std::wstring::npos&&!safeDir(e)&&e.rfind(L"\\\\?\\",0)==0&&e.find(L"Desktop")!=std::wstring::npos&&!safeDir(expand(L"%APPDATA%\\x"))&&!safeDir(expand(L"%ProgramData%\\x")));
 Step s{StepKind::FileAttributes,L"%USERPROFILE%\\Desktop",L"x",FILE_ATTRIBUTE_HIDDEN};fake::attrs()[L"C:\\Evil\\Desktop\\a"]=FILE_ATTRIBUTE_HIDDEN;DWORD err=0;CHECK(affected(s,&err).empty()&&err==ERROR_INVALID_PARAMETER&&affectedCount(s)==0);
 Fix g{9072,L"Attr",L"",{s}};auto t=review({&g});CHECK(has(t,L"Skipped: this is not a safe folder path"));std::vector<journal::Entry> ses;auto o=run(g,ses);CHECK(o.ok&&o.notes.size()==1&&has(o.notes[0],L"unsafe path")&&fake::attrs()[L"C:\\Evil\\Desktop\\a"]==FILE_ATTRIBUTE_HIDDEN&&ses.empty());
 fake::anchorsTrusted()=true;fake::profileText()=L"C:\\Profiles\\50%\\%APPDATA%\\x";CHECK(expand(L"%USERPROFILE%\\a")==L"C:\\Profiles\\50%\\%APPDATA%\\x\\a"&&expand(L"%WFX_X%")==L"%WFX_X%"&&expand(L"100%")==L"100%"&&expand(L"%SystemRoot%%windir%")==L"C:\\WindowsC:\\Windows");
 SetEnvironmentVariableW(L"WAYMARK_NO_FOLDER",nullptr);SetEnvironmentVariableW(L"WFX_X",nullptr);}

// The attribute walk refuses a root that is a link or redirected (the same rule as WayClean), in Review and again at run time.
static void attributeWalkRefusesRedirectedRoot(){fresh();const std::wstring d=L"C:\\Fake\\Docs";fake::attrs()[d+L"\\a.txt"]=FILE_ATTRIBUTE_HIDDEN;Step s{StepKind::FileAttributes,d,L"clear Hidden",FILE_ATTRIBUTE_HIDDEN};Fix f{9073,L"Attr",L"",{s}};
 CHECK(affectedCount(s)==1);fake::redirectedRoots().insert(nativePath(d,isWow64()));DWORD err=0;CHECK(affected(s,&err).empty()&&err==ERROR_REPARSE_POINT_ENCOUNTERED);
 CHECK(has(review({&f}),L"Skipped: this folder is a link or redirected")&&has(review({&f}),L"(0 items)"));
 std::vector<journal::Entry> ses;const auto o=run(f,ses);CHECK(o.ok&&o.notes.size()==1&&has(o.notes[0],L"folder is redirected")&&fake::attrs()[d+L"\\a.txt"]==FILE_ATTRIBUTE_HIDDEN&&ses.empty());
 fake::redirectedRoots().clear();CHECK(run(f,ses).ok&&fake::attrs()[d+L"\\a.txt"]==FILE_ATTRIBUTE_NORMAL);}

// A start request that leaves the service STOPPED fails at once instead of polling out the timeout.
static void startThatStaysStoppedFails(){fresh();ULONGLONG clock=0;DWORD state=SERVICE_STOPPED;int sends=0;
 CHECK(sys::driveService(true,30000,[&](DWORD&c){c=state;return DWORD(0);},[&]()->DWORD{++sends;return 0;},[&]{return clock;},[&]{clock+=250;})==ERROR_SERVICE_NEVER_STARTED&&sends==1&&clock==0);
 state=SERVICE_STOPPED;sends=0;CHECK(sys::driveService(true,30000,[&](DWORD&c){c=state;return DWORD(0);},[&]()->DWORD{++sends;state=SERVICE_START_PENDING;return 0;},[&]{return clock;},[&]{state=SERVICE_RUNNING;})==0);}

// Command steps name the executable by full path under the Windows folder (mapped to the real System32 on 32-bit builds), never a bare name.
static void commandsUseFullPaths(){fresh();size_t n=0;
 for(auto&f:catalog())for(auto&s:f.steps)if(s.kind==StepKind::Command||s.kind==StepKind::StoreRegister){++n;CHECK(s.target.rfind(L"\"%SystemRoot%\\System32\\",0)==0);}
 CHECK(n==20);const auto*f=findP(9014);std::vector<journal::Entry> ses;CHECK(run(*f,ses).ok&&fake::commands().size()==3);
 for(auto&c:fake::commands())CHECK(c.rfind(L"\"C:\\Windows\\",0)==0&&(c.find(L"\\System32\\")!=std::wstring::npos||c.find(L"\\Sysnative\\")!=std::wstring::npos)&&c.find(L"%")==std::wstring::npos);
 CHECK(has(review({f}),L"Run: \"C:\\Windows\\System32\\netsh.exe\" int ip reset"));}

static void attributeContainmentUsesNormalizedBoundaries(){
 CHECK(attributeInside(L"\\\\?\\c:\\FAKE\\Docs\\item",L"C:\\Fake\\Docs\\"));
 CHECK(attributeInside(L"\\\\?\\UNC\\server\\share\\Docs\\item",L"\\\\server\\share\\Docs"));
 CHECK(!attributeInside(L"C:\\Fake\\Docs",L"C:\\Fake\\Docs"));
 CHECK(!attributeInside(L"C:\\Fake\\Docs2\\item",L"C:\\Fake\\Docs"));
 fresh();CHECK(setAttributes(L"C:\\Fake\\missing",FILE_ATTRIBUTE_NORMAL,L"C:\\Fake")==ERROR_FILE_NOT_FOUND);
 fake::attrs()[L"C:\\Fake\\link"]=FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_HIDDEN;
 CHECK(setAttributes(L"C:\\Fake\\link",FILE_ATTRIBUTE_NORMAL,L"C:\\Fake")==ERROR_REPARSE_POINT_ENCOUNTERED);
}
static void attributeParentSwapIsRefused(){
 const std::wstring root=L"C:\\Fake\\Docs",parent=root+L"\\swap",item=parent+L"\\hosts";
 for(const auto&outside:{std::wstring(L"C:\\Windows\\System32\\drivers\\etc"),root+L"2"}){
  fresh();fake::attrs()[item]=FILE_ATTRIBUTE_HIDDEN;const auto redirected=outside+L"\\hosts";fake::attrs()[redirected]=FILE_ATTRIBUTE_HIDDEN;
  fake::attributeRedirects()[parent]=outside;Fix f{9090,L"Attributes",L"",{{StepKind::FileAttributes,root,L"clear Hidden",FILE_ATTRIBUTE_HIDDEN}}};std::vector<journal::Entry> session;
  const auto o=run(f,session);CHECK(!o.ok&&o.error==ERROR_REPARSE_POINT_ENCOUNTERED&&session.empty());CHECK(fake::attrs()[redirected]==FILE_ATTRIBUTE_HIDDEN);
 }
 fresh();fake::attrs()[item]=FILE_ATTRIBUTE_HIDDEN;Fix f{9091,L"Attributes",L"",{{StepKind::FileAttributes,root,L"clear Hidden",FILE_ATTRIBUTE_HIDDEN}}};std::vector<journal::Entry> session;
 CHECK(run(f,session).ok&&session.size()==1);const auto outside=L"C:\\Outside";fake::attrs()[std::wstring(outside)+L"\\hosts"]=FILE_ATTRIBUTE_NORMAL;fake::attributeRedirects()[parent]=outside;
 CHECK(journal::undo(session[0])==1);CHECK(fake::attrs()[std::wstring(outside)+L"\\hosts"]==FILE_ATTRIBUTE_NORMAL);
}

// The Desktop known folder is walked where Windows keeps it (here redirected into OneDrive), never the old profile Desktop; a Desktop outside the profile is not walked.
static void desktopFollowsKnownFolder(){fresh();fake::desktopText()=L"C:\\Profiles\\Test\\OneDrive\\Desktop";
 fake::attrs()[L"C:\\Profiles\\Test\\Desktop\\old.txt"]=FILE_ATTRIBUTE_HIDDEN;fake::attrs()[L"C:\\Profiles\\Test\\OneDrive\\Desktop\\new.txt"]=FILE_ATTRIBUTE_HIDDEN;
 const auto*f=find(3287);CHECK(f&&has(review({f},1),L"C:\\Profiles\\Test\\OneDrive\\Desktop\\new.txt")&&!has(review({f},1),L"old.txt"));std::vector<journal::Entry> s;
 CHECK(run(*f,s,1).ok&&fake::attrs()[L"C:\\Profiles\\Test\\OneDrive\\Desktop\\new.txt"]==FILE_ATTRIBUTE_NORMAL&&fake::attrs()[L"C:\\Profiles\\Test\\Desktop\\old.txt"]==FILE_ATTRIBUTE_HIDDEN);
 fresh();fake::desktopText()=L"D:\\Desk";fake::attrs()[L"D:\\Desk\\x.txt"]=FILE_ATTRIBUTE_HIDDEN;CHECK(!safeDir(expand(L"%DESKTOP%"))&&has(review({find(3287)},1),L"Skipped: this is not a safe folder path"));
 s.clear();CHECK(run(*find(3287),s,1).ok&&fake::attrs()[L"D:\\Desk\\x.txt"]==FILE_ATTRIBUTE_HIDDEN);}
// File Association Fix repairs the machine registration only: a per-user choice is reported, never deleted; Explorer hears about the change and its Undo.
static void associationsKeepUserChoice(){fresh();const std::wstring choice=L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.reg\\UserChoice";
 fake::keys()[choice][L"ProgId"]=szVal(L"Notepad++.reg");const auto*f=find(3289);
 for(auto&st:f->steps)if(st.kind==StepKind::RegistrySet)fake::keys()[st.target][st.value]=stepVal(st);
 auto c=checkFix(*f);CHECK(c.health==Health::Warning&&has(c.why,L".reg")&&has(c.why,L"Default apps"));
 fake::keys()[L"HKLM\\SOFTWARE\\Classes\\.exe"][L""]=szVal(L"txtfile");CHECK(checkFix(*f).health==Health::Problem); // a broken machine registration is still the problem it fixes
 std::vector<journal::Entry> s;auto o=run(*f,s);
 CHECK(o.ok&&fake::keys()[choice].count(L"ProgId")==1&&std::any_of(o.notes.begin(),o.notes.end(),[](const std::wstring&n){return has(n,L".reg");})&&fake::assocNotices()==1&&s.size()==1);
 CHECK(journal::undo(s[0])==0&&fake::keys()[L"HKLM\\SOFTWARE\\Classes\\.exe"][L""].bytes==szVal(L"txtfile").bytes&&fake::assocNotices()==2);}
// A command that fails says how: its exit code and the last line it printed; one that never started says so.
static void commandFailureKeepsOutput(){fresh();fake::failAt()=1;fake::runOutput()=L"first line\r\nThe requested operation requires elevation.\r\n";
 Fix f{9073,L"Cmd",L"",{{StepKind::Command,L"\"%SystemRoot%\\System32\\netsh.exe\" int ip reset"}}};std::vector<journal::Entry> s;auto o=run(f,s);
 CHECK(!o.ok&&o.error==ERROR_ACCESS_DENIED&&o.detail==L"exit code 5: The requested operation requires elevation."&&s.size()==1&&s[0].kind==journal::Permanent);
 fresh();s.clear();o=run(f,s);CHECK(o.ok&&o.detail.empty());}
static void undoRefusesChangedRegistryValue(){fresh();
 const wchar_t*key=L"HKCU\\Fixture",*name=L"Setting";
 fake::keys()[key][name]=dwordVal(4);
 Fix f{9099,L"Registry fixture",L"",{{StepKind::RegistrySet,key,name,7}}};
 std::vector<journal::Entry> session;
 CHECK(run(f,session).ok&&session.size()==1);
 fake::keys()[key][name]=dwordVal(9);
 CHECK(journal::undo(session[0])!=0&&!session[0].undone&&regDword(key,name)==9);
 fake::keys()[key][name]=szVal(L"7");
 CHECK(journal::undo(session[0])!=0&&fake::keys()[key][name].type==REG_SZ);
 fake::keys()[key].erase(name);
 CHECK(journal::undo(session[0])!=0&&!fake::keys()[key].count(name));
 fake::keys()[key][name]=dwordVal(7);
 CHECK(journal::undo(session[0])==0&&regDword(key,name)==4);
}

// ---- Saved Undo (0.9.9 phase A): records, the store, Undo after closing, the job log ----
using wayfix_undo::Run;using wayfix_undo::Change;using wayfix_undo::Kind;using wayfix_undo::State;
static std::wstring scratchFolder(){
 wchar_t temp[MAX_PATH]{};
 const DWORD length=GetTempPathW(_countof(temp),temp);
 const auto id=job_findings::detail::newId();
 // Leave room for the run folder and the atomic-save suffix under workspace-local TEMP.
 const std::wstring folder=std::wstring(temp)+L"wf-"+id;
 if(!length||length>=_countof(temp)||id.empty()||!CreateDirectoryW(folder.c_str(),nullptr)){
  std::fprintf(stderr,"FAIL: could not create WayFix Undo scratch directory\n");
  std::exit(EXIT_FAILURE);
 }
 return folder;
}
static void removeTree(const std::wstring&d){WIN32_FIND_DATAW f{};HANDLE h=FindFirstFileW((d+L"\\*").c_str(),&f);if(h!=INVALID_HANDLE_VALUE){do{const std::wstring n=f.cFileName;if(n==L"."||n==L"..")continue;
 const auto p=d+L"\\"+n;if(f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)removeTree(p);else DeleteFileW(p.c_str());}while(FindNextFileW(h,&f));FindClose(h);}RemoveDirectoryW(d.c_str());}
static std::shared_ptr<Run> newRunFor(std::uint64_t ms=job_findings::detail::nowMs()){auto r=std::make_shared<Run>();r->id=job_findings::detail::newId();r->createdMs=ms;return r;}
static void recordsRoundTrip(){
 auto r=newRunFor();r->pe=true;r->from=std::wstring(32,L'a');
 wayfix_undo::FixRun f;f.id=9008;f.name=L"Hosts File Reset";f.check=L"Worth a look.\tTabs % and\r\nnew lines";f.ran=f.ok=f.restart=true;f.result=L"done, 2 steps";f.notes={L"skipped (protected): BFE"};r->fixes.push_back(f);
 auto reg=std::make_shared<Change>();reg->fix=9008;reg->kind=Kind::Registry;reg->what=L"Set HKCU\\T\\v = 1";reg->target=L"HKCU\\T";reg->name=L"v%\t";reg->before={true,REG_DWORD,std::string("\0\1\2\3",4)};reg->after={true,REG_SZ,"x"};r->changes.push_back(reg);
 auto del=std::make_shared<Change>();del->kind=Kind::RegistryDeleted;del->state=State::Pending;del->target=L"HKCU\\D";del->values={{L"a",{true,REG_DWORD,"1234"}},{L"",{true,REG_SZ,""}}};r->changes.push_back(del);
 auto at=std::make_shared<Change>();at->kind=Kind::Attributes;at->other=L"C:\\Users";at->items={{L"C:" L"\\Users\\x",2},{L"C:" L"\\Users\\y",6}};at->state=State::Undone;at->note=L"left as it is";r->changes.push_back(at);
 auto fc=std::make_shared<Change>();fc->kind=Kind::File;fc->target=L"C:\\hosts";fc->file=std::make_shared<FileChange>();fc->file->existed=true;fc->file->version.nFileIndexLow=7;fc->file->version.dwVolumeSerialNumber=99;fc->file->beforeVersion.nFileIndexHigh=3;
 fc->file->metadata.LastWriteTime.QuadPart=123456789;fc->file->metadata.FileAttributes=0x20;r->changes.push_back(fc);
 Run back;CHECK(wayfix_undo::parse(wayfix_undo::serialise(*r),back));
 CHECK(back.id==r->id&&back.createdMs==r->createdMs&&back.pe&&back.from==r->from&&!back.damaged);
 CHECK(back.fixes.size()==1&&back.fixes[0].check==f.check&&back.fixes[0].restart&&back.fixes[0].notes==f.notes&&back.fixes[0].result==f.result);
 CHECK(back.changes.size()==4&&back.changes[0]->name==L"v%\t"&&back.changes[0]->before.bytes==reg->before.bytes&&back.changes[0]->after.type==REG_SZ&&back.changes[0]->fix==9008);
 CHECK(back.changes[1]->state==State::Pending&&back.changes[1]->values.size()==2&&back.changes[1]->values[0].second.bytes=="1234"&&back.changes[1]->values[1].second.present);
 CHECK(back.changes[2]->state==State::Undone&&back.changes[2]->items.size()==2&&back.changes[2]->items[1].second==6&&back.changes[2]->note==L"left as it is");
 CHECK(back.changes[3]->file&&back.changes[3]->file->version.nFileIndexLow==7&&back.changes[3]->file->version.dwVolumeSerialNumber==99&&back.changes[3]->file->beforeVersion.nFileIndexHigh==3&&back.changes[3]->file->metadata.LastWriteTime.QuadPart==123456789&&back.changes[3]->file->existed);
 // A line it does not understand: still listed, never undone. Not a WayFix run at all: refused.
 Run bad;CHECK(wayfix_undo::parse(wayfix_undo::serialise(*r)+"change\tbroken\n",bad)&&bad.damaged&&!wayfix_undo::undoable(bad));
 CHECK(!wayfix_undo::parse("something else\n",bad)&&!wayfix_undo::parse("",bad));
 Run noFile;CHECK(wayfix_undo::parse("WayFix undo 1\nrun\t"+job_findings::detail::utf8(r->id)+"\t1\t0\t\nchange\t1\tfile\tdone\tw\tC:\\x\t\t\t0\t0\t-\t-\t\n",noFile)&&noFile.damaged);}
// Apply with a Saver, close (the session is gone), read the run back and undo it: the value comes back.
static void undoAfterClosing(){fresh();fake::keys()[L"HKCU\\T"][L"v"]=fake::dword(0);fake::services()[L"Spooler"]=4;
 wayfix_undo::Store store;store.clear();auto r=newRunFor();r->from=std::wstring(32,L'b');Saver sv{r,store};
 Fix f{9100,L"Saved",L"",{{StepKind::RegistrySet,L"HKCU\\T",L"v",1},{StepKind::ServiceStartType,L"Spooler",L"",2},{StepKind::Command,L"cmd /c ver"}}};sv.link=9100;
 {std::vector<journal::Entry> session;CHECK(run(f,session,0,&sv).ok&&session.size()==3);}
 CHECK(r->changes.size()==3&&r->changes[0]->state==State::Done&&r->changes[2]->kind==Kind::Permanent&&r->fixes.size()==1&&r->fixes[0].ran&&r->fixes[0].ok&&!sv.failed);
 CHECK(saved.size()==1&&saved[0].related.size()==1&&saved[0].related[0]==r->from); // the repair finding links the WayLog finding
 {Fix other{9105,L"Other",L"",{{StepKind::Command,L"cmd /c ver"}}};std::vector<journal::Entry> s;run(other,s,0,&sv);CHECK(saved.size()==2&&saved[1].related.empty());} // another fix in the same window does not
 const auto runs=savedRuns(store);CHECK(runs.size()==1&&runs[0]==r&&wayfix_undo::open(*r)==2);
 auto entries=entriesFor(runs[0],store);size_t failed=0;for(size_t i=entries.size();i-->0;)failed+=journal::undo(entries[i]);
 CHECK(failed==0&&regDword(L"HKCU\\T",L"v")==0&&fake::services()[L"Spooler"]==4&&wayfix_undo::open(*r)==0&&r->changes[0]->state==State::Undone);
 entries=entriesFor(r,store);CHECK(entries.empty());failed=0;for(size_t i=entries.size();i-->0;)failed+=journal::undo(entries[i]);CHECK(failed==0&&regDword(L"HKCU\\T",L"v")==0); // undone twice: nothing happens
 const auto log=wayfix_undo::logText(*r);CHECK(has(log,L"Saved: done, 3 steps")&&has(log,L"(undone)")&&has(log,L"Run: cmd /c ver (cannot be undone)")&&has(log,L"Restart:     not needed"));
 store.clear();}
// A later Undo never writes over a value someone changed after WayFix: it is left, and the log says why.
static void undoRefusesLaterChange(){fresh();fake::keys()[L"HKCU\\T"][L"v"]=fake::dword(0);fake::services()[L"Spooler"]=4;
 wayfix_undo::Store store;store.clear();auto r=newRunFor();Saver sv{r,store};
 Fix f{9101,L"Later",L"",{{StepKind::RegistrySet,L"HKCU\\T",L"v",1},{StepKind::ServiceStartType,L"Spooler",L"",2}}};
 {std::vector<journal::Entry> session;CHECK(run(f,session,0,&sv).ok);}
 fake::keys()[L"HKCU\\T"][L"v"]=fake::dword(5);fake::services()[L"Spooler"]=3;
 auto entries=entriesFor(r,store);size_t failed=0;for(size_t i=entries.size();i-->0;)failed+=journal::undo(entries[i]);
 CHECK(failed==2&&regDword(L"HKCU\\T",L"v")==5&&fake::services()[L"Spooler"]==3&&wayfix_undo::open(*r)==2);
 CHECK(has(wayfix_undo::logText(*r),L"the value changed after WayFix set it")&&has(wayfix_undo::logText(*r),L"the start type changed after WayFix set it"));
 store.clear();}
// A value recreated after Apply must survive Undo, with the conflict saved in the log.
static void undoRefusesRecreatedValue(){fresh();wayfix_undo::Store store;store.clear();
 auto r=newRunFor();Saver sv{r,store};const std::wstring key=L"HKCU\\T";
 fake::keys()[key][L"ProxyServer"]=fake::dword(1);
 Fix f{9106,L"Delete proxy",L"",{{StepKind::RegistryDelete,key,L"ProxyServer"}}};
 std::vector<journal::Entry> entries;CHECK(run(f,entries,0,&sv).ok&&fake::keys()[key].empty());
 fake::keys()[key][L"ProxyServer"]=fake::dword(2);
 CHECK(journal::undo(entries[0])==1&&regDword(key.c_str(),L"ProxyServer")==2);
 CHECK(has(wayfix_undo::logText(*r),L"the value was recreated"));
 store.clear();}
// The record is written before the change. A change that failed leaves no record; one read back still pending is kept
// only if the change is there.
static void pendingRecords(){fresh();fake::keys()[L"HKCU\\T"][L"v"]=fake::dword(0);
 wayfix_undo::Store store;store.clear();auto r=newRunFor();Saver sv{r,store};
 Fix f{9102,L"Fails",L"",{{StepKind::RegistrySet,L"HKCU\\T",L"v",1}}};fake::failAt()=1;
 {std::vector<journal::Entry> session;CHECK(!run(f,session,0,&sv).ok&&session.empty());}
 CHECK(r->changes.empty()&&r->fixes.size()==1&&!r->fixes[0].ok&&has(r->fixes[0].result,L"stopped at"));
 auto made=std::make_shared<Change>();made->kind=Kind::Registry;made->state=State::Pending;made->target=L"HKCU\\T";made->name=L"v";made->before=stored(fake::dword(0));made->after=stored(fake::dword(7));
 auto lost=std::make_shared<Change>(*made);lost->after=stored(fake::dword(8));fake::keys()[L"HKCU\\T"][L"v"]=fake::dword(7);
 r->changes={made,lost};store.save(r);
 const auto runs=savedRuns(store);CHECK(runs.size()==1&&r->changes.size()==1&&r->changes[0]==made&&made->state==State::Done);
 // The other kinds: kept when the change is there, dropped when it is not.
 auto pending=[](Kind k){auto c=std::make_shared<Change>();c->kind=k;c->state=State::Pending;return c;};
 fake::keys()[L"HKCU\\D"][L"kept"]=fake::dword(1);
 auto delGone=pending(Kind::RegistryDeleted);delGone->target=L"HKCU\\D";delGone->values={{L"gone",stored(fake::dword(1))}};
 auto delKept=pending(Kind::RegistryDeleted);delKept->target=L"HKCU\\D";delKept->values={{L"kept",stored(fake::dword(1))}};
 fake::services()[L"Spooler"]=2;auto svcSet=pending(Kind::ServiceStart);svcSet->target=L"Spooler";svcSet->newNumber=2;auto svcNot=pending(Kind::ServiceStart);svcNot->target=L"Spooler";svcNot->newNumber=4;
 fake::files()[L"C:\\Fake\\old\\data.txt"]="x";
 auto moved=pending(Kind::Rename);moved->target=L"C:\\Fake\\a";moved->other=L"C:\\Fake\\old";
 CHECK(!settle(*moved)); // a path alone cannot identify the saved directory
 CHECK(fake::directoryVersion(moved->other,moved->directory)==0);
 auto notMoved=*moved;notMoved.other=L"C:\\Fake\\b";
 CHECK(settle(*delGone)&&!settle(*delKept)&&settle(*svcSet)&&!settle(*svcNot));
 CHECK(settle(*moved)&&!settle(notMoved));
 ++fake::fileIdentities()[moved->other];
 CHECK(!settle(*moved));
 store.clear();}
// Two runs wrote the same file; after a restart each is read back from disk as a new object. Undoing the newer one
// hands the restored file to the older record, so the older run can still put the original back.
static void fileUndoAcrossSavedRuns(){fresh();const std::wstring hosts=L"C:\\Fake\\hosts"; // not under System32, which a 32-bit build redirects
 wayfix_undo::adminOnly=false;fake::files()[hosts]="original";
 const auto folder=scratchFolder();const wayfix_undo::Store store(folder+L"\\WayFix\\Undo");
 Fix one{9103,L"First",L"",{{StepKind::FileOp,hosts,L"write",0,L"first"}}},two{9104,L"Second",L"",{{StepKind::FileOp,hosts,L"write",0,L"second"}}};
 const auto now=job_findings::detail::nowMs();
 {auto r=newRunFor(now-1000);Saver sv{r,store};std::vector<journal::Entry> s;CHECK(run(one,s,0,&sv).ok&&!sv.failed);}
 {auto r=newRunFor(now);Saver sv{r,store};std::vector<journal::Entry> s;CHECK(run(two,s,0,&sv).ok&&!sv.failed);}
 fileHistory().clear();CHECK(fake::files()[hosts]=="second");
 size_t unreadable=9;auto runs=savedRuns(store,&unreadable);
 const bool loaded=runs.size()==2&&unreadable==0&&runs[0]->createdMs==now&&!runs[0]->damaged&&
                   runs[1]->changes.size()==1&&runs[1]->changes[0]->file&&runs[1]->changes[0]->file->installed=="first";
 CHECK(loaded);
 if(loaded)for(const auto& savedRun:runs){
  auto e=entriesFor(savedRun,store);
  CHECK(e.size()==1);
  size_t failed=0;for(size_t i=e.size();i-->0;)failed+=journal::undo(e[i]);CHECK(failed==0);
 }
 CHECK(fake::files()[hosts]=="original");
 runs=savedRuns(store);CHECK(runs.size()==2&&wayfix_undo::open(*runs[0])==0&&wayfix_undo::open(*runs[1])==0); // the undone state was saved
 CHECK(store.clear()&&savedRuns(store).empty());removeTree(folder);wayfix_undo::adminOnly=true;}
// Kept 30 days and 64 MB: older runs go, the newest always stays. Folders that are not runs are counted, not read.
static void storeKeepsThirtyDays(){wayfix_undo::adminOnly=false;
 const auto folder=scratchFolder();const wayfix_undo::Store store(folder+L"\\WayFix\\Undo");
 auto old=newRunFor(1000);auto fresh1=newRunFor(2000);CHECK(store.save(old)&&store.save(fresh1));
 auto age=[&](const std::shared_ptr<Run>&r,std::uint64_t daysAgo){const auto now=job_findings::detail::nowMs()-daysAgo*86400000ull;const auto t=(now+11644473600000ull)*10000;FILETIME ft{DWORD(t),DWORD(t>>32)};
  HANDLE h=CreateFileW((store.root()+L"\\"+r->id+L"\\run.txt").c_str(),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);SetFileTime(h,nullptr,nullptr,&ft);CloseHandle(h);};
 age(old,41);age(fresh1,35); // the newest stays even past 30 days
 CreateDirectoryW((store.root()+L"\\"+std::wstring(32,L'c')).c_str(),nullptr);
 size_t unreadable=0;CHECK(store.runs(&unreadable).size()==2&&unreadable==1);
 store.prune();const auto left=store.runs();CHECK(left.size()==1&&left[0]->id==fresh1->id);
 // The elevated WayFix never reads or writes a folder that programs without admin rights can change.
 wayfix_undo::adminOnly=true;CHECK(!wayfix_undo::detail::onlyAdminsWrite(store.root()));
 size_t bad=0;CHECK(store.runs(&bad).empty()&&bad==1&&!store.save(newRunFor()));
 removeTree(folder);}


// ---- System File Repair (0.9.9 phase B): the text it reads, then DISM and SFC through the fake ----
static void repairText(){
 CHECK(sfr::lastPercent(L"[==========                 18.4%                          ]")==184&&sfr::lastPercent(L"Verification 45% complete.")==450);
 CHECK(sfr::lastPercent(L"[=====100.0%=====]\r\nThe restore operation completed successfully.")==1000&&sfr::lastPercent(L"no progress yet")==-1&&sfr::lastPercent(L"%")==-1&&sfr::lastPercent(L"5.%")==50);
 CHECK(sfr::lastPercent(L"\u00dcberpr\u00fcfung 45 % abgeschlossen.")==450&&sfr::lastPercent(L"V\u00e9rification 100\u00a0% termin\u00e9e.")==1000&&sfr::lastPercent(L"12,5\u202f%")==125&&sfr::lastPercent(L"a %")==-1);
 const std::wstring wim=L"Deployment Image Servicing and Management tool\r\nVersion: 10.0.26100.1\r\n\r\nDetails for image : D:\\sources\\install.wim\r\n\r\nIndex : 6\r\nName : Windows 11 Pro\r\nEdition : Professional\r\nVersion : 10.0.22631\r\n";
 CHECK(sfr::field(wim,L"Edition")==L"Professional"&&sfr::field(wim,L"Version")==L"10.0.22631"&&sfr::field(wim,L"Current Edition").empty()); // DISM's own Version: comes first; the image's is last
 CHECK(sfr::build(L"10.0.22631.2861")==L"10.0.22631"&&sfr::build(L"10.0.22631")==L"10.0.22631");
 CHECK(sfr::needsMedia(0x800F081F)&&sfr::needsMedia(0x800F0906)&&!sfr::needsMedia(0)&&!sfr::needsMedia(ERROR_ACCESS_DENIED));
 CHECK(sfr::sourceSpec(L"D:\\sources\\install.wim",6)==L"WIM:D:\\sources\\install.wim:6"&&sfr::sourceSpec(L"E:\\sources\\install.ESD",1)==L"ESD:E:\\sources\\install.ESD:1");
 const std::string wide("V\0e\0r\0i\0f\0y\0 \0004\0005\0%\0",20);CHECK(sfr::decode(wide)==L"Verify 45%"&&sfr::decode("12.5%")==L"12.5%");
 const sfr::Target online{},offline{true,L"D:\\",L"D:\\Windows"};
 CHECK(sfr::dismRepair(L"C:\\Windows\\System32",online,L"")==L"\"C:\\Windows\\System32\\Dism.exe\" /English /Online /Cleanup-Image /RestoreHealth /NoRestart");
 CHECK(sfr::dismRepair(L"X:\\Windows\\System32",offline,L"WIM:E:\\sources\\install.wim:2")==L"\"X:\\Windows\\System32\\Dism.exe\" /English /Image:D:\\ /Cleanup-Image /RestoreHealth /Source:WIM:E:\\sources\\install.wim:2 /LimitAccess /NoRestart");
 CHECK(sfr::sfcScan(L"C:\\Windows\\System32",online,L"x")==L"\"C:\\Windows\\System32\\sfc.exe\" /scannow");
 CHECK(sfr::sfcScan(L"X:\\Windows\\System32",offline,L"X:\\Windows\\Temp\\s.log")==L"\"X:\\Windows\\System32\\sfc.exe\" /scannow /offbootdir=D:\\ /offwindir=D:\\Windows /offlogfile=X:\\Windows\\Temp\\s.log");
 // CBS.log [SR] lines: a repaired driver, a manifest copied back, a file it could not repair, one found then repaired.
 const std::wstring cbs=
  L"2026-12-11 10:00:00, Info  CSI  00000a1c [SR] Beginning Verify and Repair transaction\r\n"
  L"2026-12-11 10:00:01, Info  CSI  00000a1d [SR] Cannot repair member file [l:12]\"settings.ini\" of Microsoft-Windows-Foo, version 10.0.22621.1, arch amd64\r\n"
  L"2026-12-11 10:00:02, Info  CSI  00000a1e [SR] Cannot repair member file [l:8]\"good.dll\" of Microsoft-Windows-Bar, version 10.0.22621.1\r\n"
  L"2026-12-11 10:00:03, Info  CSI  00000a1f [SR] Repairing corrupted file [ml:520{260},l:66{33}]\"\\??\\C:\\Windows\\System32\\drivers\"\\[l:22{11}]\"xxx.sys\" from store\r\n"
  L"2026-12-11 10:00:04, Info  CSI  00000a20 [SR] Repairing corrupted file [ml:520{260},l:66{33}]\"\\??\\C:\\Windows\\System32\"\\[l:16{8}]\"good.dll\" from store\r\n"
  L"2026-12-11 10:00:05, Info  CSI  00000a21 [SR] Verify complete\r\n";
 auto s=sfr::readCbs(cbs);
 CHECK(s.verified&&s.failed.size()==1&&s.failed[0]==L"settings.ini"&&s.repaired.size()==2&&s.repaired[0]==L"C:\\Windows\\System32\\drivers\\xxx.sys"&&s.repaired[1]==L"C:\\Windows\\System32\\good.dll");
 CHECK(sfr::summary(s)==L"Some files could not be repaired: settings.ini.");
 s.failed.clear();CHECK(sfr::summary(s)==L"2 files repaired. Restart Windows to finish.");
 s.repaired.clear();CHECK(sfr::summary(s)==L"No problems found."&&!sfr::readCbs(L"[SR] Repairing 1 components\r\n").verified);
 for(int i=0;i<7;++i)s.failed.push_back(L"C:\\x\\f"+std::to_wstring(i)+L".dll");CHECK(sfr::summary(s)==L"Some files could not be repaired: f0.dll, f1.dll, f2.dll, f3.dll, f4.dll and 2 more.");
 CHECK(sfr::cbsText("caf\xC3\xA9")==L"caf\u00e9"&&sfr::cbsText("caf\xE9").size()==4);}
static Fix repairFix(){for(auto&f:catalog())if(f.id==kSystemFileRepair)return f;return {};}
static void cleanRepair(){repair::target={};repair::useMedia=false;repair::progress=nullptr;repair::stop=nullptr;}
static std::wstring cbsLog(){return L"C:\\Windows\\Logs\\CBS\\CBS.log";}
static size_t ranWith(const wchar_t*part){size_t n=0;for(auto&c:fake::commands())if(has(c,part))++n;return n;}
// On this Windows: DISM, then SFC; only the CBS.log lines SFC writes now count, and progress follows both.
static void repairOnline(){fresh();cleanRepair();
 const Fix f=repairFix();CHECK(f.id==kSystemFileRepair&&!undoable(f)&&has(describe(f.steps[0]),L"DISM RestoreHealth, then SFC"));
 fake::files()[cbsLog()]="2026-12-10 09:00:00, Info  CSI  00000001 [SR] Cannot repair member file [l:7]\"old.dll\" of an earlier run\r\n";
 fake::outputs().push_back({L"/RestoreHealth",{{L"[==   10.0%   ]",L"[==========100.0%==========]\r\nThe restore operation completed successfully."},0,nullptr}});
 fake::outputs().push_back({L"/scannow",{{L"Verification 50% complete.",L"Verification 100% complete."},0,[]{
  auto&log=fake::files()[cbsLog()];if(log.find("xxx.sys")==std::string::npos)log+="2026-12-11 10:00:03, Info  CSI  00000a1f [SR] Repairing corrupted file [ml:520{260},l:66{33}]\"\\??\\C:\\Windows\\System32\\drivers\"\\[l:22{11}]\"xxx.sys\" from store\r\n2026-12-11 10:00:05, Info  CSI  00000a21 [SR] Verify complete\r\n";}}});
 static std::vector<std::pair<int,int>> seen;seen.clear();repair::progress=[](int p,int m){seen.push_back({p,m});};
 std::vector<journal::Entry> session;const auto o=run(f,session);
 CHECK(o.ok&&o.detail==L"1 file repaired. Restart Windows to finish."&&has(resultText(f,o),L"done, 1 step. 1 file repaired"));
 CHECK(o.notes.size()==2&&has(o.notes[0],L"DISM: the component store")&&o.notes[1]==L"repaired: C:\\Windows\\System32\\drivers\\xxx.sys"); // old.dll was from an earlier run
 CHECK(fake::commands().size()==2&&has(fake::commands()[0],L"/Online /Cleanup-Image /RestoreHealth /NoRestart")&&has(fake::commands()[1],L"sfc.exe\" /scannow")&&!has(fake::commands()[0],L"/Source"));
 CHECK(seen.size()==6&&seen[0]==std::make_pair(0,0)&&seen[1]==std::make_pair(0,100)&&seen[2]==std::make_pair(0,1000)&&seen[3]==std::make_pair(1,0)&&seen[5]==std::make_pair(1,1000));
 CHECK(session.size()==1&&session[0].kind==journal::Permanent&&journal::undoable(session)==0);
 cleanRepair();}
// DISM cannot download: SFC does not run, and the error says Windows media can help. With media: the matching image is used.
static void repairNeedsMedia(){fresh();cleanRepair();const Fix f=repairFix();
 fake::outputs().push_back({L"/RestoreHealth",{{L"Error: 0x800f081f\r\n\r\nThe source files could not be found."},0x800F081F,nullptr}});
 std::vector<journal::Entry> session;auto o=run(f,session);
 CHECK(!o.ok&&o.error==0x800F081F&&has(o.detail,L"could not download repair files (0x800F081F)")&&ranWith(L"/scannow")==0);
 // With media: nothing found
 fresh();repair::useMedia=true;fake::outputs().push_back({L"/Get-CurrentEdition",{{L"Image Version: 10.0.22631.2861\r\n\r\nCurrent Edition : Professional\r\n"},0,nullptr}});
 o=run(f,session);CHECK(!o.ok&&o.error==ERROR_NOT_FOUND&&has(o.detail,L"No Windows media was found")&&ranWith(L"/RestoreHealth")==0);
 // Media of another version: refused, never handed to DISM
 fake::files()[L"E:\\sources\\install.wim"]="wim";
 fake::outputs().push_back({L"/Index:1",{{L"Version: 10.0.26100.1\r\nEdition : Professional\r\nVersion : 10.0.26100\r\n"},0,nullptr}});
 fake::outputs().push_back({L"/Index:2",{{L""},87,nullptr}});
 o=run(f,session);CHECK(!o.ok&&has(o.detail,L"is not Professional 10.0.22631")&&ranWith(L"/RestoreHealth")==0&&ranWith(L"/Get-WimInfo")==2);
 // The second image matches: DISM uses it, then SFC runs
 fresh();repair::useMedia=true;fake::files()[L"E:\\sources\\install.wim"]="wim";
 fake::outputs().push_back({L"/Get-CurrentEdition",{{L"Image Version: 10.0.22631.2861\r\nCurrent Edition : Professional\r\n"},0,nullptr}});
 fake::outputs().push_back({L"/Index:1",{{L"Edition : Core\r\nVersion : 10.0.22631\r\n"},0,nullptr}});
 fake::outputs().push_back({L"/Index:2",{{L"Version: 10.0.26100.1\r\nEdition : Professional\r\nVersion : 10.0.22631\r\n"},0,nullptr}});
 fake::outputs().push_back({L"/scannow",{{L"Verification 100% complete."},0,[]{fake::files()[cbsLog()]+="x [SR] Verify complete\r\n";}}});
 o=run(f,session);CHECK(o.ok&&o.detail==L"No problems found."&&ranWith(L"/Source:WIM:E:\\sources\\install.wim:2 /LimitAccess")==1&&has(o.notes[0],L"from E:\\sources\\install.wim, image 2."));
 cleanRepair();}
// Waymark PE: DISM and SFC work on the picked Windows, SFC writes a fresh log of its own.
static void repairOffline(){fresh();cleanRepair();const Fix f=repairFix();
 repair::target={true,L"D:\\",L"D:\\Windows"};fake::files()[L"E:\\sources\\install.wim"]="wim";
 const std::wstring log=L"C:\\Windows\\Temp\\WayFix-sfc.log";fake::files()[log]="[SR] Cannot repair member file [l:5]\"stale\" of an older run\r\n[SR] Verify complete\r\n";
 fake::outputs().push_back({L"/Get-CurrentEdition",{{L"Image Version: 10.0.19045.3803\r\nCurrent Edition : Enterprise\r\n"},0,nullptr}});
 fake::outputs().push_back({L"/Index:1",{{L"Edition : Enterprise\r\nVersion : 10.0.19045\r\n"},0,nullptr}});
 fake::outputs().push_back({L"/scannow",{{L"Verification 100% complete."},0,[]{fake::files()[L"C:\\Windows\\Temp\\WayFix-sfc.log"]="[SR] Verify complete\r\n";}}});
 std::vector<journal::Entry> session;const auto o=run(f,session);
 CHECK(o.ok&&o.detail==L"No problems found."&&has(o.notes[0],L"repaired from E:\\sources\\install.wim, image 1."));
 CHECK(ranWith(L"/Image:D:\\ /Get-CurrentEdition")==1&&ranWith(L"/Image:D:\\ /Cleanup-Image /RestoreHealth /Source:WIM:E:\\sources\\install.wim:1")==1&&ranWith(L"/offbootdir=D:\\ /offwindir=D:\\Windows /offlogfile=C:\\Windows\\Temp\\WayFix-sfc.log")==1);
 cleanRepair();}
// Stop before SFC; a log SFC never finished; files it could not repair are named.
static void repairStopsAndFailures(){fresh();cleanRepair();const Fix f=repairFix();
 repair::stop=[]{return true;};std::vector<journal::Entry> session;auto o=run(f,session);
 CHECK(!o.ok&&o.error==ERROR_CANCELLED&&has(o.detail,L"stopped before SFC started")&&ranWith(L"/scannow")==0&&ranWith(L"/RestoreHealth")==1);
 fresh();cleanRepair();fake::outputs().push_back({L"/scannow",{{L"Windows Resource Protection could not perform the requested operation.\r\n"},0,nullptr}});
 o=run(f,session);CHECK(!o.ok&&o.error==ERROR_GEN_FAILURE&&o.detail==L"SFC did not finish its check: Windows Resource Protection could not perform the requested operation.");
 // SFC wrote "Verify complete" for its first batches, then stopped at 40%: not finished.
 fresh();cleanRepair();fake::outputs().push_back({L"/scannow",{{L"Verification 40% complete."},0,[]{fake::files()[cbsLog()]="a [SR] Verify complete\r\n";}}});
 o=run(f,session);CHECK(!o.ok&&has(o.detail,L"SFC did not finish its check"));
 for(DWORD exitCode:{0ul,5ul}){
  fresh();cleanRepair();fake::outputs().push_back({L"/scannow",{{L"Verification 100% complete."},exitCode,[]{fake::files()[cbsLog()]="a [SR] Cannot repair member file [l:7]\"bad.dll\" of X\r\nb [SR] Verify complete\r\n";}}});
  o=run(f,session);CHECK(!o.ok&&o.error==(exitCode?exitCode:ERROR_GEN_FAILURE)&&o.detail==L"Some files could not be repaired: bad.dll."&&o.notes.back()==L"could not repair: bad.dll");
  CHECK(saved.size()==1&&saved[0].severity==L"problem"&&saved[0].outcome==L"incomplete"&&has(saved[0].summary,L"bad.dll"));
 }
 fresh();cleanRepair();fake::outputs().push_back({L"/scannow",{{L"Verification 100% complete."},6,[]{fake::files()[cbsLog()]="a [SR] Verify complete\r\n";}}});
 o=run(f,session);CHECK(!o.ok&&o.error==6&&!has(o.detail,L"No problems found"));
 fresh();cleanRepair();fake::outputs().push_back({L"/RestoreHealth",{{L"Error: 1726"},1726,nullptr}});
 o=run(f,session);CHECK(!o.ok&&o.detail==L"DISM stopped with 0x000006BE. SFC did not run."&&ranWith(L"/scannow")==0);
 cleanRepair();}


// ---- Phase C1 (0.9.9): startup and leftovers. Each fix: its check, its change, its Undo ----
static Val sz(const wchar_t*text){return stepVal({StepKind::RegistrySet,L"",L"",0,text});}
static size_t undoAll(std::vector<journal::Entry>&session){size_t failed=0;for(size_t i=session.size();i-->0;)failed+=journal::undo(session[i]);return failed;}
// Waymark PE: registry fixes act on the installed Windows' loaded hives; other keys are refused; only offline-capable fixes are offered.
static void offlineWindows(){fresh();const std::wstring power=L"\\Control\\Session Manager\\Power";
 const auto live=L"HKLM\\SYSTEM\\CurrentControlSet"+power;
 fake::keys()[live][L"HiberbootEnabled"]=fake::dword(1);
 const auto config=L"D:\\Windows\\System32\\config\\";
 fake::keys()[std::wstring(config)+L"SYSTEM\\Select"][L"Current"]=fake::dword(2);
 fake::keys()[std::wstring(config)+L"SYSTEM\\ControlSet002"];
 CHECK(offline::open(L"D:\\Windows")==0&&offline::state().on&&fake::hives().size()==2);
 const auto& mounts=offline::state();const auto sys2=L"HKLM\\"+mounts.systemMount+L"\\ControlSet002";
 fake::keys()[sys2+power][L"HiberbootEnabled"]=fake::dword(1);
 CHECK(fake::hives()[0]==mounts.systemMount+L"="+config+L"SYSTEM"&&fake::hives()[1]==mounts.softwareMount+L"="+config+L"SOFTWARE");
 CHECK(offline::map(L"HKLM\\SYSTEM\\CurrentControlSet"+power)==sys2+power&&offline::map(L"hklm\\software\\Policies")==L"HKLM\\"+mounts.softwareMount+L"\\Policies"&&offline::map(L"HKCU\\Software\\X").empty()&&offline::map(L"HKLM\\SYSTEMX\\Y").empty());
 Val v;CHECK(FIX_SYS_REG_SET(L"HKCU\\Software\\X",L"v",fake::dword(1))==ERROR_INVALID_PARAMETER&&!fake::keys().count(L"HKCU\\Software\\X")&&FIX_SYS_REG_GET(L"HKCU\\Software\\X",L"v",v)==ERROR_INVALID_PARAMETER);
 const auto*f=findP(9021);CHECK(checkFix(*f).health==Health::Warning);std::vector<journal::Entry> s;
 CHECK(run(*f,s).ok&&regDword((sys2+power).c_str(),L"HiberbootEnabled")==0&&regDword((L"HKLM\\SYSTEM\\CurrentControlSet"+power).c_str(),L"HiberbootEnabled")==1); // Waymark PE's own value stays
 CHECK(undoAll(s)==0&&regDword((sys2+power).c_str(),L"HiberbootEnabled")==1);
 CHECK(offered(*f,true)&&offered(*findP(9025),true)&&offered(*findP(9040),true)&&offered(*findP(kHijackFix),true)&&offered(*findP(kFilterFix),true)&&offered(*findP(kSystemFileRepair),true));
 CHECK(!offered(*findP(9024),true)&&!offered(*findP(9019),true)&&!offered(*findP(9014),true)&&!offered(*findP(kCheckDiskFix),true)&&!offered(*findP(9043),true)&&!offered(*findP(9045),true));
 CHECK(offline::close()==0&&!offline::state().on&&fake::hives().empty()&&!offered(*f,true)&&offered(*f,false)&&offline::map(L"HKCU\\X")==L"HKCU\\X");
 fake::calls()=0;fake::failAt()=1;CHECK(offline::open(L"E:\\Windows")!=0&&!offline::state().on);fake::failAt()=0;}
// A run belongs to its underlying hive files, including when the installation is remounted.
static void savedRunMatchesInstallation(){fresh();wayfix_undo::Store store;store.clear();
 const std::wstring a=L"D:\\Windows",b=L"E:\\Windows",key=L"HKLM\\SOFTWARE\\Fixture";
 CHECK(offline::open(a)==0);
 auto disk=newRunFor();disk->pe=true;disk->hiveIdentity=offline::currentIdentity();
 fake::keys()[offline::map(key)][L"v"]=fake::dword(1);
 Fix f{9107,L"Offline test",L"",{{StepKind::RegistryDelete,key,L"v"}}};
 {Saver sv{disk,store};std::vector<journal::Entry> ignored;CHECK(run(f,ignored,0,&sv).ok&&!sv.failed);}
 disk->changes[0]->state=State::Pending; // a crash after the deletion, before saving it as done
 auto r=std::make_shared<Run>();CHECK(wayfix_undo::parse(wayfix_undo::serialise(*disk),*r)&&r->hiveIdentity==disk->hiveIdentity);
 store.clear();store.save(r);
 auto legacy=std::make_shared<Run>();CHECK(wayfix_undo::parse("WayFix undo 1\nrun\t"+job_findings::detail::utf8(job_findings::detail::newId())+"\t"+std::to_string(r->createdMs)+"\t1\t\n",*legacy));
 auto oldChange=std::make_shared<Change>(*r->changes[0]);oldChange->state=State::Done;legacy->changes.push_back(oldChange);store.save(legacy);
 CHECK(offline::open(b)==0&&offline::currentIdentity()!=r->hiveIdentity);
 CHECK(savedRuns(store).size()==2&&r->changes[0]->state==State::Pending&&entriesFor(r,store).empty()&&entriesFor(legacy,store).empty());
 CHECK(!wayfix_undo::logText(*legacy).empty()&&fake::keys()[offline::map(key)].empty());
 CHECK(offline::open(a)==0&&savedRuns(store).size()==2&&r->changes[0]->state==State::Done&&entriesFor(legacy,store).empty());
 auto entries=entriesFor(r,store);CHECK(entries.size()==1);
 CHECK(offline::open(b)==0);
 CHECK(entries.size()==1&&journal::undo(entries[0])==1&&fake::keys()[offline::map(key)].empty());
 CHECK(offline::open(a)==0&&entries.size()==1&&journal::undo(entries[0])==0&&regDword(offline::map(key).c_str(),L"v")==1);
 CHECK(offline::close()==0);store.clear();}
static void hiveMountsAreOwned(){fresh();
 const std::wstring foreign=L"WaymarkOffline_from_another_process_Software=E:\\Windows\\System32\\config\\SOFTWARE";
 fake::hives().push_back(foreign);
 CHECK(offline::open(L"D:\\Windows")==0&&fake::hives().size()==3);
 const auto before=offline::state().softwareMount;
 fake::failAt()=fake::calls()+1;
 CHECK(offline::close()==ERROR_BUSY&&!offline::state().on&&offline::state().softwareMount==before&&fake::hives().size()==2);
 CHECK(offline::close()==0&&fake::hives()==std::vector<std::wstring>{foreign});
 fake::failAt()=fake::calls()+2;
 CHECK(offline::open(L"D:\\Windows")==ERROR_ACCESS_DENIED&&!offline::state().on&&fake::hives()==std::vector<std::wstring>{foreign});
 CHECK(offline::open(L"D:\\Windows")==0&&offline::state().softwareMount!=before&&fake::hives().size()==3);
 CHECK(offline::close()==0&&fake::hives()==std::vector<std::wstring>{foreign});}
static void undoAgeLimit(){fresh();wayfix_undo::Store store;store.clear();
 const auto now=job_findings::detail::nowMs();constexpr std::uint64_t day=86400000;
 auto r=newRunFor(now-29*day);auto c=std::make_shared<Change>();c->kind=Kind::RegistryDeleted;
 c->target=L"HKCU\\T";c->values={{L"v",stored(fake::dword(7))}};r->changes.push_back(c);store.save(r);
 CHECK(wayfix_undo::undoable(*r,now)&&wayfix_undo::undoable(*r,r->createdMs+30*day)&&!wayfix_undo::undoable(*r,r->createdMs+30*day+1)&&!wayfix_undo::undoable(*r,r->createdMs+31*day));
 auto entries=entriesFor(r,store);CHECK(entries.size()==1);
 r->createdMs=now-31*day;CHECK(store.runs().size()==1&&entriesFor(r,store).empty());
 CHECK(entries.size()==1&&journal::undo(entries[0])==1&&fake::keys()[c->target].empty());
 store.clear();}
static void c4Flags(){fresh();for(unsigned id:{kGhostFix,9043u,9044u,9045u}){auto f=findP(id);CHECK(f&&f->hideInPe&&!f->restartNeeded&&f->policy==(id==9045));}
 CHECK(scanned(kGhostFix)&&!undoable(*findP(kGhostFix))&&undoable(*findP(9043))&&undoable(*findP(9045))&&perAccount(*findP(9045))&&!perAccount(*findP(9044)));}
static void ghostScan(){fresh();const auto*f=findP(kGhostFix);
 CHECK(checkFix(*f).health==Health::Unknown&&checkFix(*f).why.empty()&&scan(f->id).empty());
 fake::ghostList()={{L"USB\\VID_1&PID_2\\A1",L"Old stick",L"USB"},{L"HID\\X\\1",L"Old mouse",L"HIDClass"}};
 CHECK(has(checkFix(*f).why,L"remembers 2 devices")&&scan(f->id).empty()); // nothing ticked: nothing removed
 ghostPicks()={L"usb\\vid_1&pid_2\\a1",L"PCI\\GONE"};const auto steps=scan(f->id);
 CHECK(steps.size()==1&&has(steps[0].target,L"pnputil.exe\" /remove-device \"USB\\VID_1&PID_2\\A1\"")); // case ignored; a device no longer listed is skipped
 Fix plan=*f;CHECK(has(review({&plan}),L"No disconnected device was ticked"));ghostPicks().clear();}
static void bluetoothAndAudio(){fresh();fake::services()[L"bthserv"]=SERVICE_DISABLED;fake::services()[L"BTAGService"]=SERVICE_DEMAND_START;fake::serviceStates()[L"bthserv"]=SERVICE_STOPPED;
 const auto*bt=findP(9043);CHECK(checkFix(*bt).health==Health::Problem&&has(checkFix(*bt).why,L"bthserv is disabled"));
 std::vector<journal::Entry> s;CHECK(run(*bt,s).ok&&fake::services()[L"bthserv"]==SERVICE_DEMAND_START&&fake::serviceStates()[L"bthserv"]==SERVICE_RUNNING);
 CHECK(undoAll(s)==0&&fake::services()[L"bthserv"]==SERVICE_DISABLED);
 fake::services()[L"Audiosrv"]=SERVICE_AUTO_START;fake::services()[L"AudioEndpointBuilder"]=SERVICE_AUTO_START;fake::serviceStates()[L"Audiosrv"]=SERVICE_RUNNING;fake::serviceStates()[L"AudioEndpointBuilder"]=SERVICE_RUNNING;
 s.clear();CHECK(run(*findP(9044),s).ok&&fake::serviceStates()[L"Audiosrv"]==SERVICE_RUNNING&&fake::serviceStates()[L"AudioEndpointBuilder"]==SERVICE_RUNNING);}
static void cameraMicPrivacy(){fresh();const auto*f=findP(9045);const std::wstring cs=L"\\Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\",pol=L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\AppPrivacy";
 fake::keys()[L"HKLM"+cs+L"webcam"][L"Value"]=sz(L"Allow");CHECK(checkFix(*f).health==Health::Healthy);
 fake::keys()[L"HKCU"+cs+L"microphone"][L"Value"]=sz(L"Deny");fake::keys()[pol][L"LetAppsAccessCamera"]=fake::dword(2);
 CHECK(checkFix(*f).health==Health::Problem&&has(checkFix(*f).why,L"\"Deny\""));
 std::vector<journal::Entry> s;CHECK(run(*f,s).ok&&valText(fake::keys()[L"HKCU"+cs+L"microphone"][L"Value"])==L"Allow"&&fake::keys()[pol].empty()&&checkFix(*f).health==Health::Healthy);
 CHECK(undoAll(s)==0&&valText(fake::keys()[L"HKCU"+cs+L"microphone"][L"Value"])==L"Deny"&&regDword(pol.c_str(),L"LetAppsAccessCamera")==2);}
static void c3Flags(){fresh();const std::set<unsigned> restart{9037u,kProfileFix,9040u};
 for(unsigned id:{9033u,9034u,9035u,9036u,9037u,kProfileFix,9039u,9040u,kGroupPolicyFix}){auto f=findP(id);CHECK(f&&f->hideInPe&&!f->policy&&f->restartNeeded==(restart.count(id)==1));}
 CHECK(scanned(kProfileFix)&&perAccount(*findP(9034))&&perAccount(*findP(9037))&&!perAccount(*findP(9036))&&undoable(*findP(9040))&&undoable(*findP(kGroupPolicyFix))&&!undoable(*findP(9037))&&!undoable(*findP(kProfileFix))&&!undoable(*findP(kSafeModeFix))&&undoable(*findP(kHijackFix)));}
static void wmiRepair(){fresh();const auto*f=findP(9033);
 CHECK(checkFix(*f).health==Health::Healthy&&has(fake::commands().back(),L"winmgmt.exe\" /verifyrepository"));
 fake::outputs().push_back({L"/verifyrepository",{{L"WMI repository is INCONSISTENT"},1,nullptr}});CHECK(checkFix(*f).health==Health::Problem);
 fake::commands().clear();std::vector<journal::Entry> s;CHECK(run(*f,s).ok&&fake::commands().size()==1&&has(fake::commands()[0],L"/salvagerepository")&&!undoable(*f));}
static void storeFixes(){fresh();std::vector<journal::Entry> s;
 CHECK(run(*findP(9034),s).ok&&fake::commands().size()==1&&has(fake::commands()[0],L"wsreset.exe\""));
 const auto* registration=findP(9035);
 fake::outputs().push_back({L"Add-AppxPackage",{{L"WayFix Store: 2 attempted, 2 registered, 0 failed."},0,nullptr}});
 const auto success=run(*registration,s);
 CHECK(success.ok&&!success.incomplete&&has(success.detail,L"2 registered, 0 failed")&&fake::commands().size()==2&&
       has(fake::commands()[1],L"Get-AppxPackage")&&has(fake::commands()[1],L"Add-AppxPackage -DisableDevelopmentMode -Register"));
 fake::outputs().back().second.chunks={L"WayFix Store: 2 attempted, 1 registered, 1 failed. Package.Example"};
 const auto partial=run(*registration,s);
 CHECK(!partial.ok&&partial.incomplete&&has(partial.detail,L"Package.Example"));
 fake::outputs().clear();
 const auto missing=run(*registration,s);
 CHECK(!missing.ok&&!missing.incomplete&&has(missing.detail,L"did not return a complete result"));
 fake::screenUser()=L"Pat";CHECK(checkFix(*findP(9034)).health==Health::Warning&&has(checkFix(*findP(9037)).why,L"not to Pat"));fake::screenUser().clear();}
static void searchIndexRebuild(){fresh();const auto*f=findP(9036);const auto dir=sysPath(L"%ProgramData%\\Microsoft\\Search\\Data\\Applications\\Windows");
 fake::serviceStates()[L"WSearch"]=SERVICE_RUNNING;fake::files()[dir+L"\\Windows.edb"]="index";fake::files()[L"C:\\Fake\\keep.txt"]="k";std::vector<journal::Entry> s;
 CHECK(run(*f,s).ok&&fake::files().size()==1&&fake::serviceStates()[L"WSearch"]==SERVICE_RUNNING&&!undoable(*f));}
static void iconCacheAtRestart(){fresh();const auto*f=findP(9037);const auto local=sysPath(L"%USERPROFILE%\\AppData\\Local");const auto ex=local+L"\\Microsoft\\Windows\\Explorer";
 fake::files()[ex+L"\\iconcache_32.db"]="i";fake::files()[ex+L"\\thumbcache_256.db"]="t";fake::files()[ex+L"\\ExplorerStartupLog.etl"]="k";fake::files()[local+L"\\IconCache.db"]="o";fake::files()[ex+L"\\sub\\iconcache_1.db"]="deep";
 std::vector<journal::Entry> s;CHECK(run(*f,s).ok&&fake::restartDeletes().size()==3&&fake::files().size()==5&&has(review({f}),L"when Windows restarts"));
 CHECK(std::count(fake::restartDeletes().begin(),fake::restartDeletes().end(),local+L"\\IconCache.db")==1&&std::count(fake::restartDeletes().begin(),fake::restartDeletes().end(),ex+L"\\sub\\iconcache_1.db")==0);}
static void temporaryProfile(){fresh();const auto*f=findP(kProfileFix);const std::wstring pl=L"HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList",sid=L"S-1-5-21-1-2-3-1001";
 fake::keys()[pl+L"\\S-1-5-18"][L"ProfileImagePath"]=sz(L"%systemroot%\\system32\\config\\systemprofile");
 CHECK(checkFix(*f).health==Health::Healthy&&scan(f->id).empty());
 fake::keys()[pl+L"\\"+sid+L".bak"][L"ProfileImagePath"]=sz(L"C:" L"\\Users\\Pat");fake::keys()[pl+L"\\"+sid][L"ProfileImagePath"]=sz(L"C:" L"\\Users\\TEMP");
 CHECK(checkFix(*f).health==Health::Warning&&scan(f->id).empty());
 fake::temporarySid()=sid;
 fake::profileText()=L"C:\\" L"Users\\TEMP";
 fake::files()[L"C:\\" L"Users\\TEMP\\test"]="temporary";
 fake::files()[L"C:\\" L"Users\\Pat\\test"]="original";
 CHECK(checkFix(*f).health==Health::Warning&&has(checkFix(*f).why,L"using a temporary profile"));
 // Old records can contain the account name in the check, a backup path or a command error.
 auto legacy=newRunFor();legacy->fixes.push_back({f->id,f->name,L"Windows signs Pat in with a temporary profile",L"command error for Pat",true,false,false,{L"saved first: C:" L"\\Users\\Pat\\ProfileList.reg"}});
 const auto exported=wayfix_undo::logText(*legacy); // shared by clipboard and file export
 CHECK(!has(exported,L"Pat")&&has(exported,L"an account")&&has(exported,L"ProfileList.reg"));
 const auto steps=scan(f->id);
 CHECK(steps.size()==6&&steps[0].kind==StepKind::SaveCopy&&steps[1].kind==StepKind::ProfileGuard&&
       has(steps[2].target,(L"copy \""+pl+L"\\"+sid+L".bak\" \""+pl+L"\\"+sid+L"\" /s /f").c_str())&&
       has(steps[4].target,L"/v RefCount /t REG_DWORD /d 0 /f")&&
       has(steps[5].target,(L"reg.exe\" delete \""+pl+L"\\"+sid+L".bak\" /f").c_str()));
 if(steps.size()!=6)return;
 fake::outputs().push_back({L" copy ",{{L"ERROR: Access is denied."},1,nullptr}});
 Fix plan=*f;plan.steps=steps;std::vector<journal::Entry> s;fake::commands().clear();CHECK(!run(plan,s).ok&&fake::commands().empty()); // no Undo folder, so ProfileList is not saved and nothing runs
 fake::domain()=true;CHECK(!offered(*findP(kGroupPolicyFix))&&offered(*findP(9040)));fake::domain()=false;CHECK(offered(*findP(kGroupPolicyFix))&&offered(*f)&&!offered(*findP(2961)));
 wayfix_undo::adminOnly=false;const auto folder=scratchFolder();const wayfix_undo::Store store(folder+L"\\WayFix\\Undo");
 {auto r=newRunFor();Saver sv{r,store};std::vector<journal::Entry> s2;const auto o=run(plan,s2,0,&sv);
  CHECK(!o.ok&&fake::commands().size()==2&&has(fake::commands()[0],L"reg.exe\" export")&&has(fake::commands()[0],L"ProfileList.reg\" /y")&&o.notes.size()==1&&has(o.notes[0],L"reg import"));} // the copy failed: the .bak key is never removed
 fake::outputs().clear();fake::commands().clear();
 {auto r=newRunFor();Saver sv{r,store};std::vector<journal::Entry> s2;CHECK(run(plan,s2,0,&sv).ok&&fake::commands().size()==5&&has(fake::commands()[4],L".bak\" /f"));}
 CHECK(store.clear());removeTree(folder);wayfix_undo::adminOnly=true;}
static void timeSync(){fresh();const auto*f=findP(9039);fake::serviceStates()[L"w32time"]=SERVICE_RUNNING;std::vector<journal::Entry> s;
 CHECK(run(*f,s).ok&&fake::commands().size()==3&&has(fake::commands()[0],L"w32tm.exe\" /unregister")&&has(fake::commands()[2],L"/resync /nowait")&&fake::serviceStates()[L"w32time"]==SERVICE_RUNNING&&!undoable(*f));}
static void pageFileReset(){fresh();const auto*f=findP(9040);const std::wstring mm=L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
 auto multi=[](const wchar_t*x){return stepVal({StepKind::RegistrySet,L"",L"",0,x,0,REG_MULTI_SZ});};
 fake::keys()[mm][L"PagingFiles"]=multi(L"?:\\pagefile.sys");CHECK(checkFix(*f).health==Health::Healthy);
 fake::keys()[mm][L"PagingFiles"]=multi(L"");CHECK(checkFix(*f).health==Health::Warning&&has(checkFix(*f).why,L"no paging file"));
 fake::keys()[mm][L"PagingFiles"]=multi(L"D:\\pagefile.sys 2048 4096");CHECK(checkFix(*f).health==Health::Warning&&has(checkFix(*f).why,L"D: 2,048-4,096 MB"));
 std::vector<journal::Entry> s;CHECK(run(*f,s).ok&&checkFix(*f).health==Health::Healthy&&undoAll(s)==0&&has(checkFix(*f).why,L"D: 2,048-4,096 MB"));}
static void groupPolicyReset(){fresh();const auto*f=findP(kGroupPolicyFix);const auto gp=sysPath(L"%SystemRoot%\\System32\\GroupPolicy");
 CHECK(checkFix(*f).health==Health::Healthy);fake::files()[gp+L"\\Machine\\Registry.pol"]="p";CHECK(checkFix(*f).health==Health::Warning);
 std::vector<journal::Entry> s;
 CHECK(run(*f,s).ok&&!fake::files().count(gp+L"\\Machine\\Registry.pol")&&fake::files().count(gp+L".old\\Machine\\Registry.pol")&&has(fake::commands().back(),L"gpupdate.exe\" /force")&&checkFix(*f).health==Health::Healthy);
 CHECK(undoAll(s)==0&&fake::files().count(gp+L"\\Machine\\Registry.pol"));}
static void c2Flags(){fresh();
 for(unsigned id:{9028u,9029u,9030u,9031u,9032u}){auto f=findP(id);CHECK(f&&f->hideInPe&&!f->restartNeeded&&f->policy==(id<=9030));}
 CHECK(undoable(*findP(9028))&&undoable(*findP(9029))&&!undoable(*findP(9030))&&!undoable(*findP(9031))&&!undoable(*findP(9032)));
 CHECK(has(review({findP(9032)}),L"Delete-DeliveryOptimizationCache -Force deletes the cached update files")&&has(review({findP(9030)}),L"(the saved file can be imported)"));}
static void proxyReset(){fresh();const auto*f=findP(9028);const std::wstring is=L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",wh=L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\Connections";
 CHECK(checkFix(*f).health==Health::Healthy);
 Val blob;blob.type=REG_BINARY;blob.bytes=std::string("\x18\0\0\0\x05\0\0\0\x03\0\0\0\x0c\0\0\0proxy.corp:3\0\0\0\0",32);
 fake::keys()[is][L"ProxyEnable"]=fake::dword(1);fake::keys()[is][L"ProxyServer"]=sz(L"10.0.0.9:8080");fake::keys()[wh][L"WinHttpSettings"]=blob;fake::keys()[is][L"ProxyOverride"]=sz(L"<local>");
 const auto c=checkFix(*f);CHECK(c.health==Health::Warning&&has(c.why,L"this account uses the proxy server 10.0.0.9:8080")&&has(c.why,L"Windows services use the proxy server proxy.corp:3"));
 std::vector<journal::Entry> session;CHECK(run(*f,session).ok&&regDword(is.c_str(),L"ProxyEnable")==0&&!fake::keys()[is].count(L"ProxyServer")&&!fake::keys()[wh].count(L"WinHttpSettings")&&checkFix(*f).health==Health::Healthy);
 CHECK(undoAll(session)==0&&regDword(is.c_str(),L"ProxyEnable")==1&&valText(fake::keys()[is][L"ProxyServer"])==L"10.0.0.9:8080"&&fake::keys()[wh][L"WinHttpSettings"].bytes==blob.bytes);}
static void dnsAndNcsi(){fresh();const auto*f=findP(9029);const std::wstring ncsi=L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\NlaSvc\\Parameters\\Internet",pol=L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\NetworkConnectivityStatusIndicator";
 fake::keys()[ncsi][L"EnableActiveProbing"]=fake::dword(1);fake::keys()[ncsi][L"ActiveWebProbeHost"]=sz(L"WWW.msftconnecttest.com");CHECK(checkFix(*f).health==Health::Healthy);
 fake::keys()[ncsi][L"ActiveWebProbeHost"]=sz(L"example.invalid");fake::keys()[pol][L"NoActiveProbe"]=fake::dword(1);
 CHECK(checkFix(*f).health==Health::Problem&&has(checkFix(*f).why,L"example.invalid"));
 fake::commands().clear();std::vector<journal::Entry> session;
 CHECK(run(*f,session).ok&&fake::commands().size()==1&&has(fake::commands()[0],L"ipconfig.exe\" /flushdns")&&valText(fake::keys()[ncsi][L"ActiveWebProbeHost"])==L"www.msftconnecttest.com"&&fake::keys()[pol].empty()&&checkFix(*f).health==Health::Healthy);
 CHECK(!has(review({f}),L"Can be undone: no")); // the flush leaves nothing to put back
 CHECK(undoAll(session)==0&&valText(fake::keys()[ncsi][L"ActiveWebProbeHost"])==L"example.invalid"&&regDword(pol.c_str(),L"NoActiveProbe")==1);}
static void firewallReset(){fresh();const auto*f=findP(9030);const std::wstring fp=L"HKLM\\SYSTEM\\CurrentControlSet\\Services\\SharedAccess\\Parameters\\FirewallPolicy\\";
 CHECK(checkFix(*f).health==Health::Unknown);
 fake::keys()[fp+L"StandardProfile"][L"EnableFirewall"]=fake::dword(1);CHECK(checkFix(*f).health==Health::Unknown); // on: the rules are not judged
 fake::keys()[fp+L"PublicProfile"][L"EnableFirewall"]=fake::dword(0);CHECK(checkFix(*f).health==Health::Warning&&has(checkFix(*f).why,L"off for public networks"));
 {std::vector<journal::Entry> s;fake::commands().clear();const auto o=run(*f,s);CHECK(!o.ok&&fake::commands().empty()&&has(o.detail,L"nothing was changed"));} // nowhere to save the rules
 wayfix_undo::adminOnly=false;const auto folder=scratchFolder();const wayfix_undo::Store store(folder+L"\\WayFix\\Undo");
 {fake::outputs().push_back({L"advfirewall export",{{L"Access is denied."},5,nullptr}});auto r=newRunFor();Saver sv{r,store};std::vector<journal::Entry> s;const auto o=run(*f,s,0,&sv);
  CHECK(!o.ok&&fake::commands().size()==1&&has(o.detail,L"exit code 5")&&has(o.detail,L"nothing was changed"));fake::outputs().clear();} // the export failed: no reset
 {fake::commands().clear();auto r=newRunFor();Saver sv{r,store};std::vector<journal::Entry> s;const auto o=run(*f,s,0,&sv);const auto file=store.root()+L"\\"+r->id+L"\\firewall-before-reset.wfw";
  CHECK(o.ok&&fake::commands().size()==2&&has(fake::commands()[0],(L"advfirewall export \""+file+L"\"").c_str())&&has(fake::commands()[1],L"advfirewall reset")&&o.notes.size()==1&&has(o.notes[0],(L"netsh advfirewall import \""+file+L"\"").c_str())&&GetFileAttributesW((store.root()+L"\\"+r->id).c_str())!=INVALID_FILE_ATTRIBUTES);}
 CHECK(store.clear());removeTree(folder);wayfix_undo::adminOnly=true;}
static void bitsAndDeliveryOptimization(){fresh();const auto*f=findP(9031);const auto dir=sysPath(L"%ProgramData%\\Microsoft\\Network\\Downloader");
 fake::serviceStates()[L"bits"]=SERVICE_RUNNING;fake::files()[dir+L"\\qmgr.db"]="queue";fake::files()[L"C:\\Fake\\keep.txt"]="k";std::vector<journal::Entry> session;
 CHECK(checkFix(*f).health==Health::Unknown&&run(*f,session).ok&&fake::files().size()==1&&fake::serviceStates()[L"bits"]==SERVICE_RUNNING);
 fake::commands().clear();CHECK(run(*findP(9032),session).ok&&fake::commands().size()==1&&has(fake::commands()[0],L"powershell.exe\" -NoProfile -NonInteractive -Command Delete-DeliveryOptimizationCache -Force"));}
static void c1Flags(){fresh();
 for(unsigned id:{9021u,9022u,9023u,9024u,9025u,9026u,9027u}){auto f=findP(id);CHECK(f&&f->hideInPe&&(f->policy==(id==9024||id==9025)));}
 CHECK(scanned(kSafeModeFix)&&scanned(kCheckDiskFix)&&scanned(kHijackFix)&&scanned(kFilterFix)&&!scanned(9021));}
static void fastStartupOff(){fresh();const auto*f=findP(9021);const std::wstring key=L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power";
 CHECK(checkFix(*f).health==Health::Unknown); // the value is not there: not judged
 fake::keys()[key][L"HiberbootEnabled"]=fake::dword(1);CHECK(checkFix(*f).health==Health::Warning&&has(checkFix(*f).why,L"Fast Startup is on"));
 std::vector<journal::Entry> session;CHECK(run(*f,session).ok&&regDword(key.c_str(),L"HiberbootEnabled")==0&&checkFix(*f).health==Health::Healthy);
 CHECK(undoAll(session)==0&&regDword(key.c_str(),L"HiberbootEnabled")==1);}
static void stuckInSafeMode(){fresh();const auto*f=findP(kSafeModeFix);
 fake::outputs().push_back({L"/enum {current}",{{L"Windows Boot Loader\r\n-------------------\r\nidentifier              {current}\r\nsafeboot                Minimal\r\nsafebootalternateshell  Yes\r\n"},0,nullptr}});
 CHECK(checkFix(*f).health==Health::Problem&&has(checkFix(*f).why,L"Safe Mode every time"));
 Fix plan=*f;plan.steps=scan(f->id);CHECK(plan.steps.size()==2&&has(plan.steps[0].target,L"bcdedit.exe\" /deletevalue {current} safeboot")&&has(plan.steps[1].target,L"/deletevalue {current} safebootalternateshell"));
 fake::commands().clear();std::vector<journal::Entry> session;CHECK(run(plan,session).ok&&fake::commands().size()==2&&!undoable(plan));
 fresh();fake::outputs().push_back({L"/enum {current}",{{L"identifier              {current}\r\ndescription             Windows 11\r\n"},0,nullptr}});CHECK(checkFix(*f).health==Health::Healthy&&scan(f->id).empty());
 fresh();fake::outputs().push_back({L"/enum {current}",{{L"The boot configuration data store could not be opened."},1,nullptr}});CHECK(checkFix(*f).health==Health::Unknown&&scan(f->id).empty());}
static void checkDiskNextStart(){fresh();const auto*f=findP(kCheckDiskFix);const std::wstring key=L"HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager";
 fake::keys()[key][L"BootExecute"]=stepVal({StepKind::RegistrySet,L"",L"",0,L"autocheck autochk *|avscan /boot",0,REG_MULTI_SZ});
 CHECK(checkFix(*f).health==Health::Unknown&&has(f->summary,L"drive C:"));
 const auto before=fake::keys()[key][L"BootExecute"];
 const std::vector<std::wstring> expected={L"autocheck autochk /p \\??\\C:",L"autocheck autochk *",L"avscan /boot"};
 Fix plan=*f;plan.steps=scan(f->id);
 CHECK(plan.steps.size()==1&&plan.steps[0].expectedMultiBytes==before.bytes&&multiSzNames(stepVal(plan.steps[0]))==expected);
 std::vector<journal::Entry> session;
 CHECK(run(plan,session).ok&&multiSzNames(fake::keys()[key][L"BootExecute"])==expected&&scan(f->id).empty());
 CHECK(undoAll(session)==0&&fake::keys()[key][L"BootExecute"].bytes==before.bytes);}
static void unblockTools(){fresh();const auto*f=findP(9024);const std::wstring hkcu=L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",cmd=L"HKLM\\Software\\Policies\\Microsoft\\Windows\\System";
 CHECK(checkFix(*f).health==Health::Healthy);
 fake::keys()[hkcu][L"DisableTaskMgr"]=fake::dword(0);CHECK(checkFix(*f).health==Health::Healthy); // 0: allowed
 fake::keys()[hkcu][L"DisableRegistryTools"]=fake::dword(1);fake::keys()[cmd][L"DisableCMD"]=fake::dword(2);
 CHECK(checkFix(*f).health==Health::Problem&&has(checkFix(*f).why,L"DisableRegistryTools is set"));
 fake::domain()=true;CHECK(checkFix(*f).health==Health::Warning&&has(checkFix(*f).why,L"in a domain"));fake::domain()=false;
 std::vector<journal::Entry> session;CHECK(run(*f,session).ok&&fake::keys()[hkcu].empty()&&fake::keys()[cmd].empty()&&checkFix(*f).health==Health::Healthy);
 fake::screenUser()=L"Pat";{const auto c=checkFix(*f);CHECK(c.health==Health::Warning&&has(c.why,L"apply to Technician, the account WayFix runs as, not to Pat"));} // elevated for another account: no false OK
 fake::screenUser()=L"technician";CHECK(checkFix(*f).health==Health::Healthy&&checkFix(*findP(9025)).health==Health::Healthy);fake::screenUser().clear(); // same account; 9025 has no HKCU step
 CHECK(undoAll(session)==0&&regDword(hkcu.c_str(),L"DisableRegistryTools")==1&&regDword(cmd.c_str(),L"DisableCMD")==2&&fake::keys()[hkcu].count(L"DisableTaskMgr"));}
static void defenderLeftovers(){fresh();const auto*f=findP(9025);const std::wstring def=L"HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows Defender";
 fake::keys()[def][L"DisableAntiSpyware"]=fake::dword(1);fake::keys()[def+L"\\Real-Time Protection"][L"DisableRealtimeMonitoring"]=fake::dword(1);fake::keys()[def][L"PUAProtection"]=fake::dword(1);
 CHECK(checkFix(*f).health==Health::Problem);
 std::vector<journal::Entry> session;CHECK(run(*f,session).ok&&!fake::keys()[def].count(L"DisableAntiSpyware")&&fake::keys()[def+L"\\Real-Time Protection"].empty()&&regDword(def.c_str(),L"PUAProtection")==1); // other Defender policies stay
 CHECK(undoAll(session)==0&&regDword(def.c_str(),L"DisableAntiSpyware")==1&&regDword((def+L"\\Real-Time Protection").c_str(),L"DisableRealtimeMonitoring")==1);}
static void imageHijack(){fresh();const auto*f=findP(kHijackFix);const std::wstring ifeo=L"HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options";
 CHECK(checkFix(*f).health==Health::Healthy&&scan(f->id).empty());
 fake::keys()[ifeo+L"\\taskmgr.exe"][L"Debugger"]=sz(L"C:\\evil\\x.exe");fake::keys()[ifeo+L"\\notepad.exe"][L"GlobalFlag"]=fake::dword(2);
 fake::keys()[L"HKLM\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\msmpeng.exe"][L"Debugger"]=sz(L"svchost.exe");
 const auto c=checkFix(*f);CHECK(c.health==Health::Warning&&has(c.why,L"taskmgr.exe opens C:\\evil\\x.exe")&&has(c.why,L"msmpeng.exe opens svchost.exe"));
 Fix plan=*f;plan.steps=scan(f->id);CHECK(plan.steps.size()==2);
 std::vector<journal::Entry> session;CHECK(run(plan,session).ok&&fake::keys()[ifeo+L"\\taskmgr.exe"].empty()&&regDword((ifeo+L"\\notepad.exe").c_str(),L"GlobalFlag")==2&&scan(f->id).empty());
 CHECK(undoAll(session)==0&&valText(fake::keys()[ifeo+L"\\taskmgr.exe"][L"Debugger"])==L"C:\\evil\\x.exe");}
static void winlogonRestore(){fresh();const auto*f=findP(9027);const std::wstring wl=L"\\Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
 fake::keys()[L"HKLM"+wl][L"Shell"]=sz(L"explorer.exe");fake::keys()[L"HKLM"+wl][L"Userinit"]=sz(L"C:\\WINDOWS\\system32\\userinit.exe,");
 CHECK(checkFix(*f).health==Health::Healthy); // the same path in other letters is the default
 fake::keys()[L"HKCU"+wl][L"Shell"]=sz(L"C:" L"\\Users\\x\\AppData\\run.exe");CHECK(checkFix(*f).health==Health::Problem&&has(checkFix(*f).why,L"run.exe"));
 fake::keys()[L"HKLM"+wl][L"Userinit"]=sz(L"C:\\Windows\\system32\\userinit.exe,C:\\bad.exe");CHECK(has(checkFix(*f).why,L"bad.exe"));
 std::vector<journal::Entry> session;CHECK(run(*f,session).ok&&valText(fake::keys()[L"HKLM"+wl][L"Userinit"])==L"C:\\Windows\\system32\\userinit.exe,"&&!fake::keys()[L"HKCU"+wl].count(L"Shell"));
 CHECK(undoAll(session)==0&&has(valText(fake::keys()[L"HKLM"+wl][L"Userinit"]),L"bad.exe")&&valText(fake::keys()[L"HKCU"+wl][L"Shell"])==L"C:" L"\\Users\\x\\AppData\\run.exe");}

static void crashSetup(){
 fresh();auto f=*findP(kCrashDumpFix);std::vector<journal::Entry> session;
 auto& cc=fake::keys()[crashKey];auto& mode=cc[L"CrashDumpEnabled"];
 mode=dwordVal(0);cc[L"AutoReboot"]=dwordVal(1);
 auto& paging=fake::keys()[pagingKey][L"PagingFiles"];
 paging=multiSzVal({L"D:\\pagefile.sys 512 1024",L"C:\\pagefile.sys 0 0"});
 const auto original=paging.bytes;
 fakeCapacity={4096,70};
 CHECK(checkFix(f).health==Health::Problem&&undoable(f));
 f.steps=scan(f.id,&f.scanNotice);
 CHECK(f.steps.size()==2&&matchesReview(f)&&has(f.scanNotice,L"4096 MB")&&has(f.scanNotice,L"D: 512-1,024 MB, C: system managed"));
 CHECK(run(f,session).ok&&mode.bytes==dwordVal(3).bytes&&cc.at(L"MinidumpDir").type==REG_EXPAND_SZ);
 CHECK(cc.at(L"MinidumpDir").bytes==szVal(crash_dump::standard).bytes&&checkFix(f).health==Health::Healthy);
 CHECK(paging.bytes==original&&cc.at(L"AutoReboot").bytes==dwordVal(1).bytes);
 CHECK(undoAll(session)==0&&!cc.count(L"MinidumpDir")&&mode.bytes==dwordVal(0).bytes);
 session.clear();
 cc[L"MinidumpDir"]=szVal(L"");f.steps=scan(f.id);
 CHECK(run(f,session).ok&&undoAll(session)==0&&cc.at(L"MinidumpDir").type==REG_SZ&&cc.at(L"MinidumpDir").bytes==szVal(L"").bytes);
 session.clear();
 cc[L"MinidumpDir"]=szVal(L"D:\\Custom");f.steps=scan(f.id,&f.scanNotice);
 CHECK(f.steps.size()==1&&has(f.scanNotice,L"D:\\Custom"));
 paging=multiSzVal({});CHECK(!matchesReview(f)&&!run(f,session).ok&&session.empty());
 paging.bytes=original;
 for(auto name:{L"DumpFile",L"DedicatedDumpFile",L"FilterPages"}){
  cc[name]=szVal(L"D:\\new");CHECK(!matchesReview(f)&&!run(f,session).ok&&session.empty());cc.erase(name);
 }
 mode=dwordVal(7);CHECK(!matchesReview(f)&&!run(f,session).ok&&session.empty());
 fakeCapacity={};
}
int main(){crashSetup();offlineWindows();savedRunMatchesInstallation();hiveMountsAreOwned();undoAgeLimit();c4Flags();ghostScan();bluetoothAndAudio();cameraMicPrivacy();c3Flags();wmiRepair();storeFixes();searchIndexRebuild();iconCacheAtRestart();temporaryProfile();timeSync();pageFileReset();groupPolicyReset();c2Flags();proxyReset();dnsAndNcsi();firewallReset();bitsAndDeliveryOptimization();c1Flags();fastStartupOff();stuckInSafeMode();checkDiskNextStart();unblockTools();defenderLeftovers();imageHijack();winlogonRestore();repairText();repairOnline();repairNeedsMedia();repairOffline();repairStopsAndFailures();recordsRoundTrip();undoAfterClosing();undoRefusesLaterChange();undoRefusesRecreatedValue();pendingRecords();fileUndoAcrossSavedRuns();storeKeepsThirtyDays();successiveFileUndo();fileUndoOnScratch();guardedFilePublication();undoRefusesChangedRegistryValue();desktopFollowsKnownFolder();associationsKeepUserChoice();commandFailureKeepsOutput();attributeContainmentUsesNormalizedBoundaries();attributeParentSwapIsRefused();undoBackupLivesInMemory();expandIsStrict();attributeWalkRefusesRedirectedRoot();startThatStaysStoppedFails();commandsUseFullPaths();userFoldersIgnoreEnvironment();nativePathNeedsLeftBoundary();pendingServiceIsPolled();reviewWarnsOfRunningDependents();reviewSaysMissingHostsCopyIsSkipped();windowsFolderIgnoresEnvironment();ffsRowsMatchChecklist();combinationsConcatenate();filterScanFindsInvalid();filterScanIgnoresCaseAndAutocheck();noInvalidFiltersCannotRun();hostsResetBacksUpThenWrites();renameTwiceUsesNextFreeName();hostsBackupNeverOverwritten();hostsResetWithNoHostsFile();spoolerCleanupStopsDeletesStarts();restartNeededFlagged();noLeaveOutItems();
 catalogMatchesChecklist();reviewNamesEveryChange();runJournalsBeforeChange();failureStopsAndUndoesOnlyRun();commandMarkedPermanent();benchLogLine();optionalStepsSkippedUnlessChosen();affectedCountAndAttributeUndo();hiddenSubfoldersAreUnhidden();undoRestoresEveryKind();protectedServiceIsSkippedNotFailed();fileWriteUndoUsesBackupCopy();nativePathMapsSystem32WhenWow64();quotedSystem32CommandMapped();deleteValidatesAllDirsFirst();deleteRefusesUnsafeTargets();reviewListsFilesThatWouldChange();
 presetsExact();unsupportedRefusedBeforeChange();revertsWithoutInput();keepCancels();keepPersists();
 stopThenStartUndo();stopTimeoutStopsTheFix();renameUndoAfterRebuild();failedStepStillRestartsServices();alreadyStoppedRecordsNothing();missingServiceSkippedWithNote();copyStepUndo();subkeysFromFake();
 if(failures){std::printf("FAIL: %d of %d checks\n",failures,checks);return 1;}
 std::printf("PASS: WayFix core checks (%d assertions)\n",checks);return 0;}
