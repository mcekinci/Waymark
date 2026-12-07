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
using namespace fixes;
static int failures=0,checks=0;
#define CHECK(c) do{++checks;if(!(c)){++failures;std::printf("FAIL line %d: %s\n",__LINE__,#c);}}while(0)
static std::wstring captured;
static void capture(std::initializer_list<std::wstring> f){captured+=bench_log::line(f)+L"\n";}
static bool has(const std::wstring&text,const wchar_t*part){return text.find(part)!=std::wstring::npos;}
static void fresh(){fake::reset();captured.clear();logLine=capture;accountName=[]{return std::wstring(L"Test User");};}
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
 CHECK(journal::undo(session[0])==0);CHECK(regDword(L"HKCU\\T",L"v")==0);CHECK(journal::undoable(session)==0);}

static void failureStopsAndUndoesOnlyRun(){fresh();
 fake::keys()[L"HKCU\\T"][L"a"]=fake::dword(7);fake::keys()[L"HKCU\\T"][L"b"]=fake::dword(5);fake::keys()[L"HKCU\\T"][L"c"]=fake::dword(3);
 Fix f{9004,L"Three",L"",{{StepKind::RegistrySet,L"HKCU\\T",L"a",1},{StepKind::RegistrySet,L"HKCU\\T",L"b",1},{StepKind::RegistrySet,L"HKCU\\T",L"c",1}}};
 fake::failAt()=2;std::vector<journal::Entry> session;const auto o=run(f,session);
 CHECK(!o.ok&&o.stepsRun==1&&o.error!=0&&has(o.failedStep,L"b"));CHECK(regDword(L"HKCU\\T",L"c")==3&&regDword(L"HKCU\\T",L"b")==5&&regDword(L"HKCU\\T",L"a")==1);CHECK(session.size()==1);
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
 CHECK(s.kind==StepKind::RegistrySet&&s.target==CLS+L"{A}"&&s.value==L"UpperFilters"&&s.regType==REG_MULTI_SZ&&s.extra==L"fvevol|volsnap");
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

static void restartNeededFlagged(){fresh();for(unsigned id:{9014u,9015u,9016u}){auto f=findP(id);CHECK(f&&f->restartNeeded);}
 for(auto&f:catalog())if(f.id!=9014&&f.id!=9015&&f.id!=9016)CHECK(!f.restartNeeded);}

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
 for(auto&f:catalog())for(auto&s:f.steps)if(s.kind==StepKind::Command){++n;CHECK(s.target.rfind(L"\"%SystemRoot%\\System32\\",0)==0);}
 CHECK(n==10);const auto*f=findP(9014);std::vector<journal::Entry> ses;CHECK(run(*f,ses).ok&&fake::commands().size()==3);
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
int main(){successiveFileUndo();fileUndoOnScratch();guardedFilePublication();undoRefusesChangedRegistryValue();desktopFollowsKnownFolder();associationsKeepUserChoice();commandFailureKeepsOutput();attributeContainmentUsesNormalizedBoundaries();attributeParentSwapIsRefused();undoBackupLivesInMemory();expandIsStrict();attributeWalkRefusesRedirectedRoot();startThatStaysStoppedFails();commandsUseFullPaths();userFoldersIgnoreEnvironment();nativePathNeedsLeftBoundary();pendingServiceIsPolled();reviewWarnsOfRunningDependents();reviewSaysMissingHostsCopyIsSkipped();windowsFolderIgnoresEnvironment();ffsRowsMatchChecklist();combinationsConcatenate();filterScanFindsInvalid();filterScanIgnoresCaseAndAutocheck();noInvalidFiltersCannotRun();hostsResetBacksUpThenWrites();renameTwiceUsesNextFreeName();hostsBackupNeverOverwritten();hostsResetWithNoHostsFile();spoolerCleanupStopsDeletesStarts();restartNeededFlagged();noLeaveOutItems();
 catalogMatchesChecklist();reviewNamesEveryChange();runJournalsBeforeChange();failureStopsAndUndoesOnlyRun();commandMarkedPermanent();benchLogLine();optionalStepsSkippedUnlessChosen();affectedCountAndAttributeUndo();hiddenSubfoldersAreUnhidden();undoRestoresEveryKind();protectedServiceIsSkippedNotFailed();fileWriteUndoUsesBackupCopy();nativePathMapsSystem32WhenWow64();quotedSystem32CommandMapped();deleteValidatesAllDirsFirst();deleteRefusesUnsafeTargets();reviewListsFilesThatWouldChange();
 presetsExact();unsupportedRefusedBeforeChange();revertsWithoutInput();keepCancels();keepPersists();
 stopThenStartUndo();stopTimeoutStopsTheFix();renameUndoAfterRebuild();failedStepStillRestartsServices();alreadyStoppedRecordsNothing();missingServiceSkippedWithNote();copyStepUndo();subkeysFromFake();
 if(failures){std::printf("FAIL: %d of %d checks\n",failures,checks);return 1;}
 std::printf("PASS: WayFix core checks (%d assertions)\n",checks);return 0;}
