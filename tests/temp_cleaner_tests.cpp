// WayClean core: locations, read-only scan, contained delete, Recycle Bin, summary and bench-log row, all against the
// in-memory fake (no real file, folder, link or Recycle Bin is touched).
#ifndef TEMP_CLEANER_INERT
#define TEMP_CLEANER_INERT
#endif
#include "../src/temp_cleaner_core.hpp"
#include "../src/app_preferences.hpp"
#include <cstdio>
using namespace tempclean;
static int failures=0,checks=0;
#define CHECK(c) do{++checks;if(!(c)){++failures;std::printf("FAIL line %d: %s\n",__LINE__,#c);}}while(0)
static std::wstring captured;static size_t lastCols=0;
static void capture(std::initializer_list<std::wstring> f){lastCols=f.size();captured+=bench_log::line(f)+L"\n";}
static bool has(const std::wstring&text,const wchar_t*part){return text.find(part)!=std::wstring::npos;}
static void fresh(){fake::reset();captured.clear();lastCols=0;logLine=capture;}
static void setAnchors(){const std::wstring u=L"C:\\Profiles\\T";fake::anchors()={u,u+L"\\AppData\\Local",L"C:\\Windows",L"C:\\ProgramData"};for(auto&d:{u,u+L"\\AppData",u+L"\\AppData\\Local",std::wstring(L"C:\\Windows"),std::wstring(L"C:\\ProgramData")})fake::addDir(d);} // the trusted folders the hook reports
static const Location*byId(const std::vector<Location>&v,unsigned id){for(auto&l:v)if(l.id==id)return &l;return nullptr;}
static const wchar_t*ROOT=L"C:\\FakeTemp";
static Location tempLoc(){return Location{20,L"Test temp",ROOT};}
static bool exists(const wchar_t*p){return fake::nodes().count(p)!=0;}

static void locationsMatchPlan(){fresh();
 setAnchors();fake::env()[L"TEMP"]=L"C:\\Profiles\\T\\AppData\\Local\\Temp";fake::drives()={L"C:\\",L"D:\\"};
 const std::wstring ff=L"C:\\Profiles\\T\\AppData\\Local\\Mozilla\\Firefox\\Profiles\\";fake::addDir(ff.substr(0,ff.size()-1));fake::addDir(ff+L"a.default");fake::addDir(ff+L"b.release");fake::addFile(ff+L"profiles.ini",5);
 const auto v=locations();CHECK(v.size()==12);for(unsigned id=1;id<=12;++id){const auto l=byId(v,id);CHECK(l&&l->name&&*l->name);if(l)CHECK(l->defaultOn==(id!=11&&id!=8));}
 CHECK(byId(v,11)&&!byId(v,11)->defaultOn);
 // saved ticks use bit id-1, the convention of Preferences' default (every location but 8 and 11 on)
 {std::uint32_t defaults=0;for(auto&l:v)if(l.defaultOn)defaults|=locationBit(l.id);
  CHECK(locationBit(1)==1u&&locationBit(12)==(1u<<11)&&!locationBit(0)&&!locationBit(13)&&defaults==app_preferences::Config{}.selectedCleanerLocationIDs);}
 CHECK(byId(v,1)->path==L"C:\\Profiles\\T\\AppData\\Local\\Temp");CHECK(byId(v,2)->path==L"C:\\Windows\\Temp");
 CHECK(has(byId(v,3)->path,L"Google\\Chrome\\User Data\\Default\\Cache")&&has(byId(v,3)->path,L"\\Code Cache")&&has(byId(v,3)->path,L"\\GPUCache"));
 CHECK(has(byId(v,4)->path,L"Microsoft\\Edge\\User Data\\Default\\GPUCache"));
 // every Chrome profile folder ("Default", "Profile N") is scanned; other folders under User Data are not
 {const std::wstring ud=L"C:\\Profiles\\T\\AppData\\Local\\Google\\Chrome\\User Data";fake::addDir(ud);for(auto p:{L"\\Default",L"\\Profile 1",L"\\System Profile"})fake::addDir(ud+p);
  const auto w=locations();CHECK(has(byId(w,3)->path,L"User Data\\Default\\Cache")&&has(byId(w,3)->path,L"User Data\\Profile 1\\Code Cache")&&!has(byId(w,3)->path,L"System Profile"));}
 CHECK(has(byId(v,5)->path,L"a.default\\cache2")&&has(byId(v,5)->path,L"b.release\\cache2")&&!has(byId(v,5)->path,L"profiles.ini"));
 CHECK(has(byId(v,6)->path,L"SoftwareDistribution\\Download"));CHECK(has(byId(v,7)->path,L"Explorer\\thumbcache_*.db"));
 CHECK(byId(v,8)->recycleBin&&byId(v,8)->path==L"C:\\|D:\\");for(auto&l:v)if(l.id!=8)CHECK(!l.recycleBin);
 CHECK(has(byId(v,9)->path,L"WER\\ReportQueue")&&has(byId(v,9)->path,L"WER\\ReportArchive"));
 CHECK(has(byId(v,10)->path,L"Office\\16.0\\WebServiceCache"));CHECK(has(byId(v,11)->path,L"Office\\16.0\\OfficeFileCache"));CHECK(has(byId(v,12)->path,L"LocalLow\\Sun\\Java\\Deployment\\cache"));
 for(auto&l:v){std::wstring p=l.path;for(auto&c:p)c=wchar_t(towlower(c));CHECK(!has(p,L"prefetch")&&!has(p,L"cookies")&&!has(p,L"history")&&!has(p,L"recent"));}
 // a missing variable never turns into a path relative to the current drive
 fake::anchors().localAppData.clear();const auto w=locations();CHECK(w.size()==12&&byId(w,3)->path.empty()&&byId(w,10)->path.empty());}

static void buildTree(){fake::addDir(ROOT);fake::addFile(std::wstring(ROOT)+L"\\a.tmp",100);fake::addDir(std::wstring(ROOT)+L"\\sub");fake::addFile(std::wstring(ROOT)+L"\\sub\\b.tmp",200);fake::addDir(std::wstring(ROOT)+L"\\sub\\deep");fake::addFile(std::wstring(ROOT)+L"\\sub\\deep\\c.tmp",300);}

static void scanIsReadOnly(){fresh();buildTree();
 const auto s=scan(tempLoc());CHECK(s.files.size()==3&&s.count==3&&s.bytes==600&&s.error==0);CHECK(fake::changes()==0&&fake::nodes().size()==6);
 // a location that does not exist is a quiet 0
 const auto none=scan(Location{9,L"Gone",L"C:\\NoSuchFolder"});CHECK(none.count==0&&none.bytes==0&&none.error==0);
 // a pattern location lists matching files in that folder only
 fake::addDir(L"C:\\Ex");fake::addFile(L"C:\\Ex\\thumbcache_32.db",10);fake::addFile(L"C:\\Ex\\thumbcache_96.db",20);fake::addFile(L"C:\\Ex\\iconcache.db",40);fake::addDir(L"C:\\Ex\\thumbcache_x.db.d");
 const auto t=scan(Location{7,L"Thumbs",L"C:\\Ex\\thumbcache_*.db"});CHECK(t.count==2&&t.bytes==30);CHECK(fake::changes()==0);}

static void reparsePointsNeverFollowed(){fresh();buildTree();
 fake::addLink(std::wstring(ROOT)+L"\\link");fake::addFile(std::wstring(ROOT)+L"\\link\\secret.dat",9999);fake::addFile(std::wstring(ROOT)+L"\\filelink.dat",7,FILE_ATTRIBUTE_REPARSE_POINT);
 const auto s=scan(tempLoc());CHECK(s.count==3&&s.bytes==600);for(auto&f:s.files)CHECK(!has(f.path,L"link"));
 bool listedLink=false;for(auto&d:fake::listed())listedLink=listedLink||has(d,L"link");CHECK(!listedLink);
 // a link that appears after the scan: the tampered list names a file behind it, and the final path leaves the location
 Scan tampered=s;tampered.files.push_back({std::wstring(ROOT)+L"\\link\\secret.dat",9999});fake::finals()[std::wstring(ROOT)+L"\\link\\secret.dat"]=L"C:\\Elsewhere\\secret.dat";
 const auto r=clean(tempLoc(),tampered);CHECK(r.deleted==3&&r.refused==1&&exists(L"C:\\FakeTemp\\link\\secret.dat"));}

static void pathThatLeftItsLocationIsRefused(){fresh();buildTree();const auto s=scan(tempLoc());
 fake::finals()[std::wstring(ROOT)+L"\\a.tmp"]=L"C:\\Other\\a.tmp";              // moved out between scan and clean
 fake::finals()[std::wstring(ROOT)+L"\\sub\\b.tmp"]=L"C:\\FakeTempX\\b.tmp";      // a sibling folder with the same prefix
 fake::finals()[std::wstring(ROOT)+L"\\sub\\deep\\c.tmp"]=L"\\\\?\\C:\\faketemp\\sub\\deep\\c.tmp"; // same place, other case and prefix
 const auto r=clean(tempLoc(),s);CHECK(r.refused==2&&r.deleted==1&&r.inUse==0&&r.freed==300);CHECK(exists(L"C:\\FakeTemp\\a.tmp")&&exists(L"C:\\FakeTemp\\sub\\b.tmp")&&!exists(L"C:\\FakeTemp\\sub\\deep\\c.tmp"));}

static void inUseFilesAreSkippedNotFatal(){fresh();buildTree();fake::nodes()[std::wstring(ROOT)+L"\\sub\\b.tmp"].inUse=true;
 const auto s=scan(tempLoc());const auto r=clean(tempLoc(),s);CHECK(r.deleted==2&&r.inUse==1&&r.refused==0&&r.freed==400);
 CHECK(exists(L"C:\\FakeTemp\\sub\\b.tmp")&&!exists(L"C:\\FakeTemp\\a.tmp")&&!exists(L"C:\\FakeTemp\\sub\\deep\\c.tmp"));
 CHECK(exists(L"C:\\FakeTemp\\sub")&&!exists(L"C:\\FakeTemp\\sub\\deep")); // the folder still holding a skipped file stays; the emptied one goes
 // a file that vanished before the clean is not an error
 fresh();buildTree();const auto s2=scan(tempLoc());fake::nodes().erase(std::wstring(ROOT)+L"\\a.tmp");const auto r2=clean(tempLoc(),s2);CHECK(r2.deleted==2&&r2.refused==0&&r2.inUse==0);}

static void rootNeverDeleted(){fresh();buildTree();const auto s=scan(tempLoc());const auto r=clean(tempLoc(),s);
 CHECK(r.deleted==3&&exists(L"C:\\FakeTemp")&&!exists(L"C:\\FakeTemp\\sub")); // everything inside is gone, the root stays
 // a tampered list that names the root itself, or an unrelated folder, is refused
 fresh();buildTree();Scan bad{1,{{ROOT,0},{L"C:\\Windows\\notepad.exe",0},{std::wstring(ROOT)+L"\\sub",0}},0,3,0};
 const auto r2=clean(tempLoc(),bad);CHECK(r2.deleted==0&&r2.refused==3&&exists(L"C:\\FakeTemp")&&exists(L"C:\\FakeTemp\\sub"));
 // a location whose root cannot be resolved deletes nothing
 fresh();fake::addFile(L"C:\\Gone\\x.tmp",5);fake::nodes().erase(L"C:\\Gone");Scan orphan{1,{{L"C:\\Gone\\x.tmp",5}},5,1,0};const auto r3=clean(Location{1,L"Gone",L"C:\\Gone"},orphan);CHECK(r3.deleted==0&&r3.refused==1&&exists(L"C:\\Gone\\x.tmp"));}

static void emptyRecycleBinIsQuiet(){fresh();fake::drives()={L"C:\\",L"D:\\"};
 const Location bin{8,L"Recycle Bin",L"C:\\|D:\\|Z:\\",true};
 fake::bins()[L"C:\\"]={0,0}; // empty bin on C:, D: has no bin, Z: is absent
 const auto s=scan(bin);CHECK(s.count==0&&s.bytes==0&&s.error==0&&s.files.empty());const auto r=clean(bin,s);CHECK(r.deleted==0&&r.inUse==0&&r.refused==0&&r.freed==0&&fake::emptyCalls()==0&&fake::changes()==0);
 fake::bins()[L"D:\\"]={5000,3};const auto s2=scan(bin);CHECK(s2.count==3&&s2.bytes==5000&&s2.files.size()==1&&fake::changes()==0);
 const auto r2=clean(bin,s2);CHECK(r2.deleted==3&&r2.freed==5000&&r2.refused==0&&fake::emptyCalls()==1);
 CHECK(fake::lastEmptyFlags()==(SHERB_NOCONFIRMATION|SHERB_NOPROGRESSUI|SHERB_NOSOUND)); // never a dialog, progress window or sound
 // a drive that is not one of the location's drives is refused
 Scan alien{8,{{L"E:\\",10,1}},10,1,0};const auto r3=clean(bin,alien);CHECK(r3.refused==1&&fake::emptyCalls()==1);}

static void summaryCountsAndBenchLogColumns(){fresh();
 const std::vector<Result> rs{{1,2,1,0,1000000},{2,3,0,1,1000000}};const auto t=summary(rs);
 CHECK(has(t,L"Deleted 5 items")&&has(t,L"2.0 MB")&&has(t,L"1 in use")&&has(t,L"1 refused"));
 const std::vector<Location> locs{{1,L"User Temp",L"C:\\T"},{2,L"Windows Temp",L"C:\\W"},{3,L"Chrome cache",L"C:\\C"}};
 logRun(locs,rs);CHECK(lastCols==7&&has(captured,L"WayClean")&&has(captured,L"\"User Temp, Windows Temp\"")&&has(captured,L"freed 2.0 MB"));
 captured.clear();logRun(locs,{{1,0,2,1,0}});CHECK(lastCols==7&&has(captured,L"failed:")&&!has(captured,L"freed"));
 captured.clear();logRun(locs,{{3,0,0,0,0}});CHECK(has(captured,L"freed 0.0 MB")); // nothing to delete is a success
 const auto row=bench_log::rows(captured);CHECK(row.size()==1&&row[0].size()==7&&row[0][1]==L"WayClean");}

// ---- fix round 1 ----
static const std::wstring A=std::wstring(ROOT)+L"\\a.tmp",B=std::wstring(ROOT)+L"\\sub\\b.tmp",C=std::wstring(ROOT)+L"\\sub\\deep\\c.tmp";
static bool allThere(){return exists(L"C:\\FakeTemp\\a.tmp")&&exists(L"C:\\FakeTemp\\sub\\b.tmp")&&exists(L"C:\\FakeTemp\\sub\\deep\\c.tmp");}

static void linkedLocationScansAsZero(){fresh();buildTree();fake::nodes()[ROOT].attrs|=FILE_ATTRIBUTE_REPARSE_POINT;
 const auto s=scan(tempLoc());CHECK(s.count==0&&s.files.empty()&&s.bytes==0&&s.error!=0&&s.notes.size()==1&&has(s.notes[0],L"skipped: folder is a link"));CHECK(fake::listed().empty()&&fake::changes()==0);
 Scan named{1,{{A,100}},100,1,0};const auto r=clean(tempLoc(),named);CHECK(r.deleted==0&&r.refused==1&&allThere());}

static void rootSwappedAfterScanDeletesNothing(){fresh();buildTree();const auto s=scan(tempLoc());CHECK(s.roots.size()==1&&s.roots[0]==ROOT);
 // the user renames Temp and puts a junction to System32 in its place: the root now resolves there, and so does every file
 fake::finals()[ROOT]=L"C:\\Windows\\System32";fake::finals()[A]=L"C:\\Windows\\System32\\a.tmp";fake::finals()[B]=L"C:\\Windows\\System32\\sub\\b.tmp";fake::finals()[C]=L"C:\\Windows\\System32\\sub\\deep\\c.tmp";
 const auto r=clean(tempLoc(),s);CHECK(r.deleted==0&&r.refused==3&&allThere()&&fake::changes()==0);
 // the folder turned into a link after the scan
 fresh();buildTree();const auto s2=scan(tempLoc());fake::nodes()[ROOT].attrs|=FILE_ATTRIBUTE_REPARSE_POINT;const auto r2=clean(tempLoc(),s2);CHECK(r2.deleted==0&&r2.refused==3&&allThere());}

static void shallowRootIsRefused(){fresh();buildTree();auto s=scan(tempLoc());
 s.roots[0]=L"D:\\";fake::finals()[ROOT]=L"D:\\";fake::finals()[A]=L"D:\\a.tmp";fake::finals()[B]=L"D:\\sub\\b.tmp";fake::finals()[C]=L"D:\\sub\\deep\\c.tmp";
 const auto r=clean(tempLoc(),s);CHECK(r.deleted==0&&r.refused==3&&allThere());
 fresh();buildTree();auto u=scan(tempLoc());u.roots[0]=L"\\\\srv\\share";fake::finals()[ROOT]=L"\\\\?\\UNC\\srv\\share";fake::finals()[A]=L"\\\\?\\UNC\\srv\\share\\a.tmp";
 const auto r2=clean(tempLoc(),u);CHECK(r2.deleted==0&&exists(L"C:\\FakeTemp\\a.tmp"));}

static void realRootFormIsNormalised(){fresh(); // a legit %LOCALAPPDATA%\Temp reached through the 8.3 profile name still cleans
 const std::wstring lad=L"C:\\Profiles\\FIXTUR~1\\AppData\\Local",base=lad+L"\\Temp",real=L"C:\\Profiles\\Fixture Technician\\AppData\\Local\\Temp";fake::anchors()={L"C:\\Profiles\\FIXTUR~1",lad,L"C:\\Windows",L"C:\\ProgramData"};fake::addDir(L"C:\\Windows");fake::addDir(L"C:\\ProgramData");fake::longs()[lad]=L"C:\\Profiles\\Fixture Technician\\AppData\\Local";fake::longs()[L"C:\\Profiles\\FIXTUR~1"]=L"C:\\Profiles\\Fixture Technician";
 fake::addDir(L"C:\\Profiles\\FIXTUR~1");fake::addDir(lad);fake::addDir(base);fake::finals()[L"C:\\Profiles\\FIXTUR~1"]=L"\\\\?\\C:\\Profiles\\Fixture Technician";fake::finals()[lad]=L"\\\\?\\C:\\Profiles\\Fixture Technician\\AppData\\Local";
 fake::finals()[base]=L"\\\\?\\"+real;fake::longs()[base]=real;fake::addFile(base+L"\\a.tmp",10);fake::addFile(base+L"\\b",20);
 fake::finals()[base+L"\\a.tmp"]=L"\\\\?\\"+real+L"\\a.tmp";fake::finals()[base+L"\\b"]=L"\\\\?\\C:\\Profiles\\Fixture Technician\\AppData\\Local\\TempX\\b";
 const Location l{1,L"User Temp",base};const auto s=scan(l);CHECK(s.count==2&&s.notes.empty()&&s.roots.size()==1&&s.roots[0]==real);
 const auto r=clean(l,s);CHECK(r.deleted==1&&r.refused==1&&r.freed==10&&!exists(L"C:\\Profiles\\FIXTUR~1\\AppData\\Local\\Temp\\a.tmp")&&exists(L"C:\\Profiles\\FIXTUR~1\\AppData\\Local\\Temp\\b"));}

// ---- fix round 2: the whole path must be real ----
static void redirectedAboveBaseIsSkipped(){fresh();buildTree();
 fake::finals()[ROOT]=L"\\\\?\\C:\\Program Files\\Java"; // a link higher up: the real path differs from the long path
 const auto s=scan(tempLoc());CHECK(s.count==0&&s.files.empty()&&s.error!=0&&s.notes.size()==1&&has(s.notes[0],L"skipped: folder path is redirected")&&fake::listed().empty()&&fake::changes()==0);
 fresh();buildTree();fake::noLong().insert(ROOT);const auto t=scan(tempLoc());CHECK(t.count==0&&t.notes.size()==1&&has(t.notes[0],L"redirected")&&fake::listed().empty()); // no long path: skipped too
 fresh();buildTree();const auto u=scan(tempLoc());CHECK(u.count==3);fake::longs()[ROOT]=L"C:\\Other"; // a swap above the base after the scan
 const auto r=clean(tempLoc(),u);CHECK(r.deleted==0&&r.refused==3&&allThere());
 fresh();buildTree();const auto v=scan(tempLoc()); // a swap whose long path follows: only the saved root can tell
 for(auto&p:{std::wstring(ROOT),A,B,C}){fake::finals()[p]=L"C:\\Windows\\System32"+p.substr(wcslen(ROOT));fake::longs()[p]=fake::finals()[p];}
 const auto r2=clean(tempLoc(),v);CHECK(r2.deleted==0&&r2.refused==3&&allThere());}

static void shortNameOfProtectedFolderIsSkipped(){fresh();setAnchors();fake::addDir(L"C:\\PROGRA~3");fake::addFile(L"C:\\PROGRA~3\\x.dat",5);
 fake::finals()[L"C:\\PROGRA~3"]=L"\\\\?\\C:\\ProgramData";fake::longs()[L"C:\\PROGRA~3"]=L"C:\\ProgramData";fake::env()[L"TEMP"]=L"C:\\PROGRA~3"; // the text check cannot see it
 CHECK(byId(locations(),1)->path==L"C:\\PROGRA~3");
 for(unsigned id:{1u,2u}){const auto s=scan(Location{id,L"X",L"C:\\PROGRA~3"});CHECK(s.count==0&&s.notes.size()==1&&s.error!=0);}CHECK(fake::listed().empty()&&fake::changes()==0);}

static void userTempMustBeInLocalAppDataOrWindowsTemp(){fresh();setAnchors();
 for(auto d:{L"C:\\Profiles\\T\\AppData\\Local",L"C:\\Profiles\\T\\AppData\\Local\\Temp",L"C:\\Windows",L"C:\\Windows\\Temp",L"C:\\Program Files"})fake::addDir(d);
 for(auto f:{L"C:\\Profiles\\T\\AppData\\Local\\Temp\\a",L"C:\\Windows\\Temp\\a",L"C:\\Program Files\\a"})fake::addFile(f,1);
 const auto pf=scan(Location{1,L"User Temp",L"C:\\Program Files"});CHECK(pf.count==0&&pf.notes.size()==1);
 CHECK(scan(Location{1,L"User Temp",L"C:\\Profiles\\T\\AppData\\Local\\Temp"}).count==1&&scan(Location{1,L"User Temp",L"C:\\Windows\\Temp"}).count==1);
 CHECK(scan(Location{2,L"Windows Temp",L"C:\\Program Files"}).count==1);} // the rule is for User Temp only

static void unsafeEnvPathsAreDropped(){
 auto temp=[](const wchar_t*t){fresh();setAnchors();fake::env()[L"TEMP"]=t;return locations()[0].path;};
 CHECK(temp(L"C:\\Profiles\\T\\AppData\\Local\\Temp")==L"C:\\Profiles\\T\\AppData\\Local\\Temp");
 CHECK(temp(L"C:\\Profiles\\T").empty());CHECK(temp(L"C:\\Profiles\\T\\AppData\\Local").empty());CHECK(temp(L"C:\\Profiles").empty());CHECK(temp(L"C:\\").empty());
 CHECK(temp(L"C:\\Windows").empty());CHECK(temp(L"C:\\ProgramData").empty());
 CHECK(temp(L"C:\\Profiles\\T\\Te|mp").empty());CHECK(temp(L"C:\\Profiles\\T\\Te*mp").empty());CHECK(temp(L"C:\\Profiles\\T\\Te?mp").empty());CHECK(temp(L"C:\\Profiles\\T\\Te\"mp").empty());CHECK(temp(L"C:\\Profiles\\T\\Te<mp").empty());CHECK(temp(L"C:\\Profiles\\T\\Te>mp").empty());
 CHECK(temp(L"C:\\Profiles\\T\\AppData\\Local\\Temp\\..\\..").empty());CHECK(temp(L"C:\\Profiles\\T\\..\\Other").empty());
 // the same rule covers other environment-based locations
 fresh();setAnchors();fake::anchors().localAppData=L"C:\\Profiles\\T\\App|Data\\Local";fake::anchors().windows=L"C:\\Wind*ows";const auto v=locations();CHECK(byId(v,3)->path.empty()&&byId(v,2)->path.empty()&&byId(v,6)->path.empty());}

// ---- fix round 3: anchors come from the hook, never from environment text ----
static const wchar_t*LAD=L"C:\\Profiles\\T\\AppData\\Local";
static void anchorsComeFromTheHookNotTheEnvironment(){fresh();setAnchors();fake::addDir(L"C:\\Windows\\System32");fake::addDir(L"C:\\Windows\\System32\\drivers");fake::addFile(L"C:\\Windows\\System32\\drivers\\x.sys",9);
 fake::env()[L"LOCALAPPDATA"]=L"C:\\Windows\\System32";fake::env()[L"USERPROFILE"]=L"C:\\Profiles\\Other";fake::env()[L"SystemRoot"]=L"C:\\Elsewhere";fake::env()[L"ProgramData"]=L"C:\\Elsewhere2";fake::env()[L"TEMP"]=L"C:\\Windows\\System32\\drivers";
 const auto v=locations();CHECK(byId(v,2)->path==L"C:\\Windows\\Temp"&&has(byId(v,3)->path,L"C:\\Profiles\\T\\AppData\\Local\\Google")&&has(byId(v,12)->path,L"C:\\Profiles\\T\\AppData\\LocalLow")&&byId(v,9)->path.find(L"C:\\ProgramData")==0); // environment text ignored
 const auto s=scan(v[0]);CHECK(s.count==0&&s.error!=0&&s.notes.size()==1&&fake::listed().empty());const auto r=clean(v[0],s);CHECK(r.deleted==0&&exists(L"C:\\Windows\\System32\\drivers\\x.sys")&&fake::changes()==0);
 // a scan that did list it (hand-built) still deletes nothing: the real path is not under a Temp folder
 Scan forged{1,{{L"C:\\Windows\\System32\\drivers\\x.sys",9}},9,1,0,{L"C:\\Windows\\System32\\drivers"}};const auto r2=clean(v[0],forged);CHECK(r2.deleted==0&&r2.refused==1&&exists(L"C:\\Windows\\System32\\drivers\\x.sys"));}

static void userTempMustEqualOrBeInsideATempFolder(){fresh();setAnchors();const std::wstring lad=LAD;
 for(auto d:{lad+L"\\Temp",lad+L"\\Temp\\2",lad+L"\\Microsoft",lad+L"\\Microsoft\\Outlook",std::wstring(L"C:\\Windows\\Temp")})fake::addDir(d);
 for(auto f:{lad+L"\\Temp\\a",lad+L"\\Temp\\2\\a",lad+L"\\Microsoft\\Outlook\\a.pst",std::wstring(L"C:\\Windows\\Temp\\a")})fake::addFile(f,1);
 auto count=[&](const std::wstring&p){return scan(Location{1,L"User Temp",p}).count;};
 CHECK(count(lad+L"\\Temp")==2&&count(lad+L"\\Temp\\2")==1&&count(L"C:\\Windows\\Temp")==1); // equal or inside; an RDP session folder is kept
 CHECK(count(lad+L"\\Microsoft\\Outlook")==0&&count(lad)==0);                              // anywhere else in LocalAppData is not Temp
 fake::env()[L"TEMP"]=L"\\\\srv\\share\\Temp";const auto v=locations();CHECK(v[0].path.empty()&&!v[0].note.empty()); // a network TEMP is skipped
 fake::env()[L"TEMP"]=L"\\\\localhost\\C$\\Windows\\System32";CHECK(locations()[0].path.empty());}

static void junctionAnchorEmptiesItsLocations(){fresh();setAnchors();const std::wstring lad=LAD;fake::env()[L"TEMP"]=lad+L"\\Temp";fake::addDir(lad+L"\\Temp");fake::addFile(lad+L"\\Temp\\a",1);
 fake::addDir(lad+L"\\Mozilla");fake::addDir(lad+L"\\Mozilla\\Firefox");fake::addDir(lad+L"\\Mozilla\\Firefox\\Profiles");fake::addDir(lad+L"\\Mozilla\\Firefox\\Profiles\\p1");
 const auto good=locations();CHECK(!good[0].path.empty()&&good[0].note.empty()&&has(byId(good,5)->path,L"p1\\cache2"));fake::listed().clear();
 fake::finals()[lad]=L"\\\\?\\C:\\Windows\\System32"; // AppData\Local is a junction to System32
 const auto v=locations();for(unsigned id:{1u,3u,4u,5u,7u,10u,11u}){CHECK(byId(v,id)->path.empty()&&!byId(v,id)->note.empty());}
 for(unsigned id:{2u,6u,9u,12u})CHECK(!byId(v,id)->path.empty()&&byId(v,id)->note.empty());
 const auto s=scan(*byId(v,3));CHECK(s.count==0&&s.error!=0&&s.notes.size()==1&&fake::listed().empty());
 // the junction appears after the scan: User Temp is refused at clean time
 fresh();setAnchors();fake::addDir(lad+L"\\Temp");fake::addFile(lad+L"\\Temp\\a",1);fake::env()[L"TEMP"]=lad+L"\\Temp";const auto l=locations()[0];const auto s2=scan(l);CHECK(s2.count==1);
 fake::finals()[lad]=L"\\\\?\\C:\\Windows\\System32";const auto r=clean(l,s2);CHECK(r.deleted==0&&r.refused==1&&exists(L"C:\\Profiles\\T\\AppData\\Local\\Temp\\a"));
 // the Windows anchor: only its locations go; a drive-root anchor is refused
 fresh();setAnchors();fake::finals()[L"C:\\Windows"]=L"\\\\?\\C:\\Elsewhere";const auto w=locations();CHECK(byId(w,2)->path.empty()&&byId(w,6)->path.empty()&&!byId(w,3)->path.empty());
 fresh();setAnchors();fake::anchors().programData=L"C:\\";CHECK(byId(locations(),9)->path.empty());
 // ProgramData is trusted only directly under the Windows drive root, whatever the shell says
 for(const wchar_t*pd:{L"C:\\Profiles\\Public\\ProgramData",L"D:\\ProgramData",L"C:\\Some\\Deep\\ProgramData"}){fresh();setAnchors();fake::anchors().programData=pd;fake::addDir(pd);const auto locs=locations();const auto*nine=byId(locs,9);CHECK(nine&&nine->path.empty()&&has(nine->note,L"ProgramData"));}
 fresh();setAnchors();CHECK(!byId(locations(),9)->path.empty());}
static void replacedFileIsSkipped(){fresh();buildTree();const auto s=scan(tempLoc());
 fake::addFile(A,100);
 const auto r=clean(tempLoc(),s);
 CHECK(r.deleted==2&&r.changed==1&&exists(A.c_str())&&has(summary({r}),L"changed since Scan"));
}
static void rewrittenFileIsSkipped(){
 for(const bool sameSize:{false,true}){
  fresh();buildTree();const auto scanned=scan(tempLoc());
  auto& file=fake::nodes().at(A);
  if(sameSize)++file.lastWrite;else ++file.size;
  const auto result=clean(tempLoc(),scanned);
  CHECK(result.deleted==2&&result.changed==1&&exists(A.c_str()));
 }
}
int main(){rewrittenFileIsSkipped();replacedFileIsSkipped();anchorsComeFromTheHookNotTheEnvironment();userTempMustEqualOrBeInsideATempFolder();junctionAnchorEmptiesItsLocations();redirectedAboveBaseIsSkipped();shortNameOfProtectedFolderIsSkipped();userTempMustBeInLocalAppDataOrWindowsTemp();linkedLocationScansAsZero();rootSwappedAfterScanDeletesNothing();shallowRootIsRefused();realRootFormIsNormalised();unsafeEnvPathsAreDropped();locationsMatchPlan();scanIsReadOnly();reparsePointsNeverFollowed();pathThatLeftItsLocationIsRefused();inUseFilesAreSkippedNotFatal();rootNeverDeleted();emptyRecycleBinIsQuiet();summaryCountsAndBenchLogColumns();
 std::printf("%d checks, %d failures\n",checks,failures);return failures?1:0;}
