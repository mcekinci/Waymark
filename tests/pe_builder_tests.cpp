// Waymark PE Builder tests: no elevation, no DISM. DISM runs are faked; the ISO is really written from this PC's boot files.
#include "../src/pe_builder_usb.hpp"
#include <cstdio>
using namespace peb;
static int failures=0;
static void check(bool ok,const char* what){if(!ok){std::printf("FAIL: %s\n",what);++failures;}else std::printf("ok   %s\n",what);}
static fs::path temp(const wchar_t* name){wchar_t base[MAX_PATH]{};GetTempPathW(MAX_PATH,base);auto p=fs::path(base)/(std::wstring(L"peb-test-")+std::to_wstring(GetCurrentProcessId())+L"-"+name);removeTree(p);fs::create_directories(p);return p;}
static void put(const fs::path& p,const std::string& bytes){fs::create_directories(p.parent_path());writeBytes(p,bytes);}
static bool contains(const std::wstring& s,const wchar_t* part){return s.find(part)!=std::wstring::npos;}

// A kit with every required file; the manifest is built from the real hashes.
static fs::path makeKit(bool pawnio){
 auto kit=temp(pawnio?L"kit-pawnio":L"kit");std::string json="{\n  \"version\": \"0.9.8\",\n  \"files\": {";bool first=true;
 auto add=[&](const std::wstring& name){auto rel=name;std::replace(rel.begin(),rel.end(),L'/',L'\\');const auto p=kit/sourceOf(rel);put(p,"content of "+narrow(sourceOf(rel)));
  json+=std::string(first?"":",")+"\n    \""+narrow(name)+"\": \""+fileSha256(p)+"\"";first=false;};
 for(auto& n:requiredFiles())add(n);if(pawnio)for(auto& p:pawnioPins())add(p.first);
 put(kit/manifestName(),json+"\n  }\n}\n");return kit;}

struct FakeDism {std::vector<std::wstring> calls;std::function<DWORD(const std::wstring&,std::string&)> answer;fs::path mount;
 Platform platform(){Platform p;p.run=[this](const std::wstring& c,std::string& out){calls.push_back(c);
   if(contains(c,L"/Mount-Image"))fs::create_directories(mount/L"Windows"/L"System32");
   return answer?answer(c,out):DWORD(0);};
  p.extract=[](const fs::path&,const fs::path& dest,std::wstring&){put(dest,"winre");return true;};
  p.info=[](const fs::path&,WimInfo& i,std::wstring&){i={L"9",L"WindowsPE",L"26100"};return true;};
  p.sleep=[](DWORD){};return p;}
 size_t count(const wchar_t* part)const{return size_t(std::count_if(calls.begin(),calls.end(),[&](auto& c){return contains(c,part);}));}
 size_t index(const wchar_t* part)const{for(size_t i=0;i<calls.size();++i)if(contains(calls[i],part))return i;return SIZE_MAX;}
};
static Job makeJob(const wchar_t* name,Kind kind=Kind::Recovery){
 Job job;const auto root=temp(name);job.work=root/L"work";job.logs=root/L"logs";fs::create_directories(job.logs);
 job.source.kind=kind;job.source.dism=L"C:\\Windows\\System32\\dism.exe";job.source.image=root/L"source.wim";put(job.source.image,"wim");
 job.source.boot.files.push_back({L"boot\\bcd",root/L"bcd"});put(root/L"bcd","bcd");
 job.payload.version="0.9.8";job.payload.files.push_back({L"WaymarkPE.exe",root/L"hub.exe",""});put(root/L"hub.exe","hub");job.payload.files[0].sha256=fileSha256(root/L"hub.exe");
 return job;}

static void manifestPinRegression(){
 Payload payload;std::wstring e;
  auto replaced=makeKit(false);const auto hub=replaced/sourceOf(L"WaymarkPE.exe"),list=replaced/manifestName();
  const auto pin=fileSha256(list),oldHash=fileSha256(hub);auto edited=network_catalog::readBounded(list,1024*1024);
  put(hub,"replacement hub");
  for(size_t at=0;(at=edited.find(oldHash,at))!=std::string::npos;at+=64)edited.replace(at,64,fileSha256(hub));
  put(list,edited);
  check(!verifyPayload(replaced,false,payload,e,pin)&&contains(e,L"manifest"),"a substituted hub and matching manifest are refused");
  removeTree(replaced);
}

struct FakeUsbTarget final:UsbTarget {
 fs::path root;
 DWORD layoutError=ERROR_SUCCESS;
 int layouts=0;
 bool attached() override{return true;}
 DWORD prepare(ULONGLONG,bool& erased) override{++layouts;erased=true;return layoutError;}
 fs::path volume() override{return fs::exists(root)?root:fs::path{};}
 bool ownsVolume(const fs::path& path) override{return path==root&&fs::exists(path);}
};

static void stickIdentityRegression(){
 const auto root=temp(L"stick-identity");
 const Stick first{2,L"Fixture",L"1234",32000000000ull,true};
 auto second=first;second.number=3;
 std::vector<Stick> attached{first,second};
 const bool duplicateHidden=!refusal(first,{},attached).empty()&&!refusal(second,{},attached).empty();
 UsbPlatform platform;
 platform.list=[&]{return attached;};
 platform.busy=[]{return std::vector<DWORD>{};};
 int eraseCalls=0;
 platform.run=[&](const std::wstring&,std::string&){++eraseCalls;return DWORD(1);};
 const std::atomic<bool> cancel{false};
 const Report quiet=[](int,const std::wstring&){};
 FakeUsbTarget target;
 const auto duplicate=writeUsb(root,first,root,platform,target,cancel,quiet);
 attached[0].serial.clear();attached.pop_back();
 const bool blankHidden=!refusal(attached[0],{},attached).empty();
 const auto blank=writeUsb(root,attached[0],root,platform,target,cancel,quiet);
 check(duplicateHidden&&blankHidden&&!duplicate.ok&&contains(duplicate.error,L"same identity")&&
  !blank.ok&&contains(blank.error,L"serial number")&&eraseCalls==0&&target.layouts==0,
  "USB sticks with duplicate identities or blank serial numbers are never offered or erased");
 removeTree(root);
}

static void workRootCleanupRegression(){
 auto job=makeJob(L"work-root-cleanup");
 const auto base=job.work.parent_path(),root=base/L"Waymark-PE-work";
 job.work=root/L"work-fixture";
 const std::atomic<bool> cancel{false};
 const Report quiet=[](int,const std::wstring&){};
 bool correct=true;
 Outcome outcome;
 const auto attempt=[&](bool earlyExit,bool discardFails){
  FakeDism dism;dism.mount=job.work/L"mount";
  dism.answer=[&](const std::wstring& command,std::string&){
   return DWORD(contains(command,L"/Mount-Image")||(discardFails&&contains(command,L"/Discard")));
  };
  std::wstring error;
  RemoveEmptyWorkRoot cleanup;
  cleanup.path=workRoot(root,job.source.dism,dism.platform().run,error,[](const fs::path&){return true;},&cleanup.pin);
  if(cleanup.path.empty()){correct=false;return;}
  correct=correct&&!RemoveDirectoryW(root.c_str());
  if(earlyExit)return;
  outcome=service(job,dism.platform(),cancel,quiet);
 };
 attempt(true,false);correct=correct&&!fs::exists(root);
 attempt(false,false);correct=correct&&!outcome.ok&&!outcome.workKept&&!fs::exists(root);
 attempt(false,true);correct=correct&&!outcome.ok&&outcome.workKept&&fs::exists(job.work/L"mount");
 check(correct,"early exits and discarded mounts remove the empty work root, and a retained mount stays");
 removeTree(base);
}

int main(){
 stickIdentityRegression();
 workRootCleanupRegression();
 manifestPinRegression();
 // ---- Manifest ----
 Manifest m;std::wstring e;
 std::string good="{\"version\":\"0.9.8\",\"files\":{";for(auto& n:requiredFiles())good+="\""+narrow(n)+"\":\""+std::string(64,'a')+"\",";good.back()='}';good+="}";
 check(parseManifest(good,m,e)&&m.version=="0.9.8"&&m.files.size()==requiredFiles().size()&&!hasPawnio(m),"a complete manifest parses");
 auto bad=good;bad.replace(bad.find("\"LICENSE\""),9,"\"..\\\\x.exe\"");check(!parseManifest(bad,m,e)&&contains(e,L"Unexpected"),"an unexpected file name is refused");
 bad=good;bad.replace(bad.find(std::string(64,'a')),64,std::string(64,'Z'));check(!parseManifest(bad,m,e)&&contains(e,L"SHA-256"),"a malformed hash is refused");
 bad=good;bad.replace(bad.find("0.9.8"),5,"0.9");check(!parseManifest(bad,m,e)&&contains(e,L"version"),"an invalid version is refused");
 bad=good;{const auto a=bad.find("\"LICENSE\"");bad.erase(a,bad.find(',',a)-a+1);}check(!parseManifest(bad,m,e)&&contains(e,L"required"),"a missing required file is refused");
 check(!parseManifest("{\"version\":\"0.9.8\",\"version\":\"0.9.9\",\"files\":{}}",m,e),"duplicate keys are refused");
 check(!parseManifest("not json",m,e),"damaged JSON is refused");

 // ---- Payload hashes ----
 Payload payload;auto kit=makeKit(false);const auto kitPin=fileSha256(kit/manifestName());
 check(verifyPayload(kit,false,payload,e,kitPin)&&payload.version=="0.9.8"&&payload.files.size()==requiredFiles().size()&&payload.files[2].name==L"Apps\\Files\\X64\\WaymarkFileManager.exe","a matching kit verifies");
 check(!verifyPayload(kit,true,payload,e,kitPin)&&contains(e,L"PawnIO"),"PawnIO is refused when the kit lacks it");
 put(kit/L"LICENSE","changed");check(!verifyPayload(kit,false,payload,e,kitPin)&&contains(e,L"LICENSE"),"a changed payload file is refused");
 DeleteFileW((kit/L"LICENSE").c_str());check(!verifyPayload(kit,false,payload,e,kitPin)&&contains(e,L"Missing"),"a missing payload file is refused");
 auto pawnKit=makeKit(true);const auto pawnPin=fileSha256(pawnKit/manifestName());Manifest pm;check(readManifest(pawnKit,pm,e,pawnPin)&&hasPawnio(pm),"a kit with PawnIO files offers temperatures");
 check(verifyPayload(pawnKit,false,payload,e,pawnPin)&&payload.files.size()==requiredFiles().size(),"PawnIO files are left out unless asked for");
 check(!verifyPayload(pawnKit,true,payload,e,pawnPin)&&contains(e,L"SHA-256"),"PawnIO files must also match the release pins");
 check(!verifyPayload(temp(L"empty"),false,payload,e)&&contains(e,L"Start the PE Builder from Waymark"),"a builder outside Waymark explains what to do");

 // ---- WIM metadata and recovery discovery ----
 WimInfo info;const std::wstring xml=L"\xFEFF<WIM><IMAGE INDEX=\"1\"><WINDOWS><ARCH>9</ARCH><INSTALLATIONTYPE>WindowsPE</INSTALLATIONTYPE><VERSION><MAJOR>10</MAJOR><BUILD>26100</BUILD></VERSION></WINDOWS></IMAGE>"
  L"<IMAGE INDEX=\"2\"><WINDOWS><ARCH>0</ARCH><INSTALLATIONTYPE>Client</INSTALLATIONTYPE><VERSION><BUILD>19045</BUILD></VERSION></WINDOWS></IMAGE></WIM>";
 check(parseWimXml(xml,1,info)&&info.arch==L"9"&&info.type==L"WindowsPE"&&info.build==L"26100","WIM index 1 metadata");
 check(parseWimXml(xml,2,info)&&info.arch==L"0"&&info.build==L"19045"&&!checkPeImage(info,L"x",e),"index 2 is read separately and a non-x64 image is refused");
 check(!parseWimXml(xml,3,info),"a missing index is reported");
 check(!checkPeImage({L"9",L"Client",L"1"},L"x",e)&&contains(e,L"full Windows"),"a full Windows image is not a recovery image");
 const std::wstring reagent=L"Windows Recovery Environment (Windows RE) and system reset configuration\r\nInformation:\r\n\r\n    Windows RE status:         Enabled\r\n"
  L"    Windows RE location:       \\\\?\\GLOBALROOT\\device\\harddisk0\\partition4\\Recovery\\WindowsRE  \r\n    Boot Configuration Data (BCD) identifier: 1\r\n";
 check(parseReagentc(reagent)==L"\\\\?\\GLOBALROOT\\device\\harddisk0\\partition4\\Recovery\\WindowsRE","the recovery location is read from reagentc");
 check(parseReagentc(L"    Windows RE status:         Disabled\r\n    Windows RE location:\r\n").empty(),"disabled recovery has no location");

 // ---- Driver eligibility ----
 check(infSupportsX64(L"[Version]\n[Manufacturer]\n%Mfg%=Models\n"),"a generic manufacturer line is x64");
 check(infSupportsX64(L"[Manufacturer]\n%Mfg%=Models,NTamd64,NTarm64\n"),"an amd64 decoration is x64");
 check(!infSupportsX64(L"[Manufacturer]\n%Mfg%=Models,NTarm64\n"),"an ARM64-only package is refused");
 check(!infSupportsX64(L"[Manufacturer]\n%Mfg%=Models,NTx86.10.0\n"),"an x86-only package is refused");
 check(infSupportsX64(L"[Manufacturer]\n%Mfg%=Models,\\\n NTamd64 ; comment\n"),"line continuations and comments");
 check(!infSupportsX64(L"[Version]\nCatalogFile.NTarm64 = a.cat\n"),"a catalog-only ARM64 package is refused");
 check(infSupportsX64(L"[DefaultInstall.NTamd64]\nCopyFiles=x\n"),"an amd64 DefaultInstall section is x64");
 {const auto folder=temp(L"drivers");put(folder/L"a"/L"a.inf",narrow(L"[Manufacturer]\n%M%=M,NTamd64\n"));put(folder/L"b"/L"b.inf",narrow(L"[Manufacturer]\n%M%=M,NTamd64\n"));
  auto all=inspectDrivers(folder,[](const fs::path&){return true;});check(all.infs==2&&all.accepted==2&&all.inputs.size()==1&&all.inputs[0].recurse,"a fully eligible folder is added with /Recurse");
  auto some=inspectDrivers(folder,[](const fs::path& p){return p.filename()==L"a.inf";});check(some.accepted==1&&some.inputs.size()==1&&!some.inputs[0].recurse&&some.inputs[0].path.filename()==L"a.inf","a mixed folder is added INF by INF");
  put(folder/L"c"/L"c.inf",narrow(L"[Manufacturer]\n%M%=M,NTarm64\n"));auto arm=inspectDrivers(folder,[](const fs::path&){return true;});check(arm.infs==3&&arm.accepted==2&&arm.inputs.size()==2,"an ARM64 INF is skipped");}
 {const auto local=temp(L"catalog");SetEnvironmentVariableW(L"LOCALAPPDATA",local.c_str());SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",nullptr);
  const auto x64=local/L"Waymark"/L"Drivers"/L"Network"/L"X64";put(x64/L"Catalog-1"/L"PROVENANCE.json","{\"origin\":\"catalog\"}");put(x64/L"Catalog-2"/L"PROVENANCE.json","{\"origin\":\"imported\"}");put(x64/L"Imported-3"/L"PROVENANCE.json","{\"origin\":\"catalog\"}");
  const auto found=catalogPackages();check(found.size()==1&&found[0].filename()==L"Catalog-1","only completed WayNet Catalog packs are offered");
  // The pack WayNet saved next to a portable Waymark is found through the Waymark that started the builder.
  const auto usb=temp(L"usb");put(usb/L"Waymark-Data"/L"Drivers"/L"Network"/L"X64"/L"Catalog-9"/L"PROVENANCE.json","{\"origin\":\"catalog\"}");
  SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",(usb/L"Waymark.exe").c_str());
  const auto both=catalogPackages();SetEnvironmentVariableW(L"WAYMARK_OWNER_EXE",nullptr);
  check(both.size()==2&&both[0].filename()==L"Catalog-9","a pack next to the portable Waymark is found first");
  // A folder picked by hand: the same signed x64 checks; an empty folder is refused; a removed remembered folder is not used.
  const auto own=temp(L"own");put(own/L"nic"/L"nic.inf",narrow(L"[Manufacturer]\n%M%=M,NTamd64\n"));DriverFolder picks;
  check(pickedDrivers(own,picks,e,[](const fs::path&){return true;})&&picks.accepted==1,"a picked folder with a signed x64 driver is used");
  check(!pickedDrivers(own,picks,e,[](const fs::path&){return false;})&&contains(e,L"No signed x64"),"a picked folder without signed drivers is refused");
  check(!pickedDrivers(own/L"missing",picks,e)&&contains(e,L"not available"),"a missing picked folder is refused");
  rememberDrivers(own);check(rememberedDrivers()==own,"the picked folder is remembered in Local AppData");
  rememberDrivers({});check(rememberedDrivers().empty(),"using the found pack forgets the picked folder");}

 // ---- Boot files on this PC ----
 const auto boot=localBoot(windowsFolder());
 check(checkBoot(boot,e),"this PC's DVD boot files are complete and point at \\sources\\boot.wim");
 {Boot broken=boot;const auto fake=temp(L"bcd")/L"BCD";put(fake,"regf no path here");for(auto& f:broken.files)if(lower(f.to)==L"boot\\bcd")f.from=fake;
  check(!checkBoot(broken,e)&&contains(e,L"boot.wim"),"a boot store that does not start boot.wim is refused");
  Boot missing=boot;missing.files.erase(std::remove_if(missing.files.begin(),missing.files.end(),[](auto& f){return lower(f.to)==L"efi\\boot\\bootx64.efi";}),missing.files.end());
  check(!checkBoot(missing,e)&&contains(e,L"bootx64"),"a missing UEFI boot manager is refused");}
 {const auto media=temp(L"media-src");Source none;check(!mediaSource(media,none,e)&&contains(e,L"install.wim"),"a folder without a Windows image is explained");}

 // ---- Servicing with fake DISM ----
 std::atomic<bool> cancel{false};const Report quiet=[](int,const std::wstring&){};
 {auto job=makeJob(L"svc-ok");job.drivers={{L"D:\\drivers",true}};FakeDism dism;dism.mount=job.work/L"mount";
  dism.answer=[](const std::wstring& c,std::string&){return contains(c,L"/Add-Driver")?DWORD(3010):DWORD(0);};
  auto keep=job.work;const auto o=service(job,dism.platform(),cancel,quiet);
  check(o.ok&&dism.calls.size()==4,"a good build runs export, mount, one driver and commit");
  check(dism.index(L"/Export-Image")<dism.index(L"/Mount-Image")&&dism.index(L"/Mount-Image")<dism.index(L"/Add-Driver")&&dism.index(L"/Add-Driver")<dism.index(L"/Commit"),"DISM steps run in order");
  check(contains(dism.calls[0],L"/Bootable")&&contains(dism.calls[0],L"/SourceIndex:1")&&contains(dism.calls[2],L"/Recurse")&&contains(dism.calls[0],L"/English"),"export and driver switches");
  check(dism.count(L"/Discard")==0,"nothing is discarded after a commit");
  check(isFile(keep/L"mount"/L"Waymark"/L"WaymarkPE.exe")&&isFile(keep/L"media"/L"boot"/L"bcd")&&!isFile(keep/L"Winre.wim"),"payload and boot files are staged; the WinRE copy is removed");
  const auto ini=network_catalog::readBounded(keep/L"mount"/L"Windows"/L"System32"/L"winpeshl.ini",4096);
  check(ini.find("wpeinit.exe")<ini.find("Waymark-PE-x64.exe")&&ini.find("prepare-pe.cmd")==std::string::npos,"winpeshl.ini starts wpeinit, then the Hub");
  check(isFile(job.logs/L"build.log"),"each DISM call is logged");removeTree(keep);}
 {auto job=makeJob(L"svc-pawn");job.payload.files.push_back({L"Apps\\Legacy\\X64\\PawnIO\\PawnIO_setup.exe",job.payload.files[0].path,job.payload.files[0].sha256});
  FakeDism dism;dism.mount=job.work/L"mount";fs::create_directories(dism.mount/L"Windows"/L"System32");for(auto n:wlanFiles)put(dism.mount/L"Windows"/L"System32"/n,"x");
  const auto keep=job.work;const auto o=service(job,dism.platform(),cancel,quiet);
  const auto script=network_catalog::readBounded(keep/L"mount"/L"Waymark"/L"prepare-pe.cmd",4096),ini=network_catalog::readBounded(keep/L"mount"/L"Windows"/L"System32"/L"winpeshl.ini",4096);
  check(o.ok&&o.wlan&&script.find("PawnIO_setup.exe")!=std::string::npos&&script.find("WlanSvc")!=std::string::npos&&ini.find("prepare-pe.cmd")<ini.find("Waymark-PE-x64.exe"),"PawnIO and WLAN start before the Hub");removeTree(keep);}
 {auto job=makeJob(L"svc-fail");job.drivers={{L"D:\\a.inf",false}};FakeDism dism;dism.mount=job.work/L"mount";
  dism.answer=[](const std::wstring& c,std::string&){return contains(c,L"/Add-Driver")?DWORD(2):DWORD(0);};
  const auto o=service(job,dism.platform(),cancel,quiet);
  check(!o.ok&&!o.workKept&&contains(o.error,L"network driver")&&contains(o.error,L"exit code 2"),"a failed driver stops the build with the DISM code");
  check(dism.count(L"/Commit")==0&&dism.count(L"/Discard")==1&&!fs::exists(job.work),"the opened image is discarded and the working copy removed");}
 {auto job=makeJob(L"svc-stuck");FakeDism dism;dism.mount=job.work/L"mount";const auto mountText=narrow(dism.mount.wstring());
  dism.answer=[mountText](const std::wstring& c,std::string& out){if(contains(c,L"/Mount-Image"))return DWORD(5);if(contains(c,L"/Discard"))return DWORD(1);if(contains(c,L"/Get-MountedImageInfo")){out="Mounted images:\r\n\r\nMount Dir : "+mountText+"\r\nImage File : x\r\n";return DWORD(0);}return DWORD(0);};
  const auto o=service(job,dism.platform(),cancel,quiet);
  check(!o.ok&&o.workKept&&dism.count(L"/Discard")==3&&contains(o.error,L"/Unmount-Image /MountDir:")&&fs::exists(job.work),"an image DISM cannot close keeps the work and shows the recovery command");removeTree(job.work.parent_path());}
 {auto job=makeJob(L"svc-unregistered");FakeDism dism;dism.mount=job.work/L"mount";
  dism.answer=[](const std::wstring& c,std::string& out){if(contains(c,L"/Mount-Image"))return DWORD(5);if(contains(c,L"/Discard"))return DWORD(1);if(contains(c,L"/Get-MountedImageInfo")){out="No mounted images found.\r\n";return DWORD(0);}return DWORD(0);};
  const auto o=service(job,dism.platform(),cancel,quiet);check(!o.ok&&!o.workKept&&!fs::exists(job.work),"a mount that never registered is cleaned up");}
 {auto job=makeJob(L"svc-cancel");FakeDism dism;dism.mount=job.work/L"mount";std::atomic<bool> stop{true};
  const auto o=service(job,dism.platform(),stop,quiet);check(!o.ok&&o.cancelled&&dism.calls.empty()&&!fs::exists(job.work),"cancel before DISM runs leaves nothing behind");}
 {auto job=makeJob(L"svc-cancel-mounted");FakeDism dism;dism.mount=job.work/L"mount";std::atomic<bool> stop{false};
  dism.answer=[&stop](const std::wstring& c,std::string&){if(contains(c,L"/Mount-Image"))stop=true;return DWORD(0);};
  const auto o=service(job,dism.platform(),stop,quiet);check(!o.ok&&o.cancelled&&dism.count(L"/Discard")==1&&dism.count(L"/Commit")==0&&!fs::exists(job.work),"cancel after mounting discards the image");}
 {auto job=makeJob(L"svc-media",Kind::Media);FakeDism dism;dism.mount=job.work/L"mount";const auto o=service(job,dism.platform(),cancel,quiet);
  check(o.ok&&contains(dism.calls[0],(job.work/L"Winre.wim").c_str()),"Windows media is serviced from its extracted recovery image");removeTree(job.work);}
 {auto job=makeJob(L"svc-adk",Kind::Adk);job.source.packages={L"C:\\adk\\WinPE-WMI.cab",L"C:\\adk\\WinPE-SecureStartup.cab"};FakeDism dism;dism.mount=job.work/L"mount";
  const auto o=service(job,dism.platform(),cancel,quiet);check(o.ok&&dism.count(L"/Add-Package")==2&&contains(dism.calls[0],job.source.image.c_str()),"the ADK fallback adds its two components");removeTree(job.work);}

 // ---- ISO from this PC's boot files (IMAPI2FS, no elevation) ----
 CoInitializeEx(nullptr,COINIT_MULTITHREADED);
 {const auto root=temp(L"iso");const auto media=root/L"media";for(auto& f:boot.files)put(media/f.to,network_catalog::readBounded(f.from,64*1024*1024));
  put(media/L"sources"/L"boot.wim",std::string(3*1024*1024+17,'w'));const auto target=root/L"out"/L"Waymark-PE-0.9.8-x64.iso";fs::create_directories(target.parent_path());
  int last=-1;const auto o=makeIso(media,boot,target,cancel,quiet,[&](int p){last=p;});
  check(o.ok&&isFile(target)&&o.sha256==fileSha256(target)&&last==1000,"an ISO is written, checked, hashed and published");
  check(!isFile(target.parent_path()/L"Waymark-PE-0.9.8-x64.iso.partial"),"no partial file is left");
  std::wstring why;check(checkIso(target,boot,why),"the published ISO passes the independent check");
  if(const auto keep=network_catalog::environment(L"PEB_KEEP_ISO");!keep.empty())CopyFileW(target.c_str(),keep.c_str(),FALSE); // for manual inspection or a VM boot
  const auto again=makeIso(media,boot,target,cancel,quiet);check(!again.ok&&contains(again.error,L"already exists"),"an existing ISO is never replaced");
  Boot other=boot;other.efisys=boot.etfsboot;check(!checkIso(target,other,why)&&contains(why,L"boot images"),"a boot image that differs is caught");
  {auto bytes=network_catalog::readBounded(target,64*1024*1024);const auto at=bytes.find("EL TORITO SPECIFICATION");check(at!=std::string::npos,"the ISO carries an El Torito record");if(at!=std::string::npos)bytes[at]='X';const auto broken=root/L"broken.iso";put(broken,bytes);check(!checkIso(broken,boot,why),"a damaged El Torito record is caught");}
  {std::atomic<bool> stop{true};const auto t2=root/L"out"/L"cancelled.iso";const auto c=makeIso(media,boot,t2,stop,quiet);check(!c.ok&&c.cancelled&&!isFile(t2)&&!isFile(root/L"out"/L"cancelled.iso.partial"),"a cancelled ISO leaves no file");}
  {
   const auto shared=target.parent_path()/L"shared.iso",legacy=target.parent_path()/L"shared.iso.partial";
   put(legacy,"technician's file");
   Outcome inner;size_t partials=0;
   const auto outer=makeIso(media,boot,shared,cancel,[&](int phase,const std::wstring&){
    if(phase==Verify)inner=makeIso(media,boot,shared,cancel,[&](int nestedPhase,const std::wstring&){
     if(nestedPhase==Verify)for(const auto& entry:fs::directory_iterator(shared.parent_path()))
      if(entry.path()!=legacy&&entry.path().extension()==L".partial")++partials;
    });
   });
   check(inner.ok&&!outer.ok&&partials==2&&fileSha256(shared)==inner.sha256&&
    network_catalog::readBounded(legacy,4096)=="technician's file"&&
    std::distance(fs::directory_iterator(shared.parent_path()),fs::directory_iterator{})==3,
    "overlapping ISO builds own separate temporary files, preserve an existing partial, and publish only once");
  }
  {
   std::atomic<bool> stop{false};const auto cancelled=target.parent_path()/L"cancel-at-verify.iso";
   const auto before=std::distance(fs::directory_iterator(cancelled.parent_path()),fs::directory_iterator{});
   const auto o=makeIso(media,boot,cancelled,stop,[&](int phase,const std::wstring&){if(phase==Verify)stop=true;});
   check(o.cancelled&&!o.ok&&!isFile(cancelled)&&
    std::distance(fs::directory_iterator(cancelled.parent_path()),fs::directory_iterator{})==before,
    "cancelling on entry to Verify leaves no ISO or temporary file");
  }
  removeTree(root);}
 CoUninitialize();
 // ---- Work folder at the drive root ----
 {wchar_t users[MAX_PATH]{};GetEnvironmentVariableW(L"SystemDrive",users,MAX_PATH);
  check(ownedByAdministrators(fs::path(users)/L"\\Users")||ownedByAdministrators(windowsFolder()/L"System32"/L"config"),"system folders count as made by an administrator");
  const auto base=temp(L"workroot");const auto root=base/L"Waymark-PE-work";const auto yes=[](const fs::path&){return true;};
  std::vector<std::wstring> calls;std::string mounted;DWORD discard=0;
  const Run run=[&](const std::wstring& c,std::string& out){calls.push_back(c);if(contains(c,L"/Get-MountedImageInfo"))out=mounted;return contains(c,L"/Discard")?discard:DWORD(0);};
  std::wstring why;
  check(workRoot(root,L"dism.exe",run,why,yes)==root&&(attributes(root)&FILE_ATTRIBUTE_HIDDEN),"the work folder is made hidden at the drive root");
  const auto dead=root/L"work-20261209-101500-4000000000",live=root/(L"work-20261209-101500-"+std::to_wstring(GetCurrentProcessId())),stuck=root/L"work-20261209-101501-4000000001";
  for(auto& d:{dead,live,stuck})put(d/L"mount"/L"Windows"/L"x","x");
  mounted="Mount Dir : "+narrow((stuck/L"mount").wstring())+"\r\n";discard=5;calls.clear();
  check(workRoot(root,L"dism.exe",run,why,yes)==root&&!fs::exists(dead)&&fs::exists(live)&&fs::exists(stuck),"leftovers are cleared; a running build and an image that will not discard are kept");
  check(std::count_if(calls.begin(),calls.end(),[](auto& c){return contains(c,L"/Discard");})==1,"a leftover still mounted is discarded before its folder is removed");
  discard=0;check(workRoot(root,L"dism.exe",run,why,yes)==root&&!fs::exists(stuck)&&fs::exists(live),"once the image discards, its folder goes too");
  put(root/L"work-20261209-101502-4000000002"/L"f","x");calls.clear();
  check(workRoot(root,L"dism.exe",[&](const std::wstring& c,std::string&){calls.push_back(c);return DWORD(1);},why,yes)==root&&fs::exists(root/L"work-20261209-101502-4000000002"),"when DISM cannot say what is mounted, nothing is removed");
  check(workRoot(root,L"dism.exe",run,why,[](const fs::path&){return false;}).empty()&&contains(why,L"not made by Waymark"),"a folder someone else made is refused");
  const auto link=base/L"link";const auto cmd=L"cmd /c mklink /J \""+link.wstring()+L"\" \""+(base/L"elsewhere").wstring()+L"\" >nul";fs::create_directories(base/L"elsewhere");_wsystem(cmd.c_str());
  check(isFolder(base/L"elsewhere")&&(attributes(link)&FILE_ATTRIBUTE_REPARSE_POINT)&&workRoot(link,L"dism.exe",run,why,yes).empty(),"a junction planted at the drive root is refused");
  RemoveDirectoryW(link.c_str());removeTree(base);}
 // ---- USB stick with fake disks ----
 {const auto dir=temp(L"uncached");bool same=true;
  for(size_t size:{size_t(0),size_t(1),size_t(4097),size_t((1<<20)+3),size_t(3<<20)}){const auto p=dir/(L"f"+std::to_wstring(size));put(p,std::string(size,'u'));same=same&&uncachedSha256(p)==fileSha256(p);}
  check(same&&uncachedSha256(dir/L"missing").empty(),"the stick read-back hashes past the cache, for any file size");removeTree(dir);}
 {const Stick ok{2,L"SanDisk Ultra",L"4C53",32000000000ull,true};
  check(refusal(ok,{},{ok}).empty()&&!refusal({2,L"",L"",32000000000ull,false},{},{}).empty()&&contains(refusal(ok,{0,2},{ok}),L"Windows")&&contains(refusal({2,L"",L"",2000000000ull,true},{},{}),L"4 GB"),"only free USB sticks of 4 GB or more are offered");
  check(describe(ok)==L"SanDisk Ultra (32.0 GB, disk 2)","a stick is named by model, size and disk number");
  check(!disksOf(windowsFolder()).empty(),"the Windows disk is found from its folder");
  const auto root=temp(L"usb");const auto work=root/L"work",media=work/L"media";put(media/L"bootmgr","boot manager");put(media/L"efi"/L"boot"/L"bootx64.efi","uefi");put(media/L"sources"/L"boot.wim",std::string(1<<20,'w'));
  fs::create_directories(root/L"logs");
  wchar_t volume[MAX_PATH]{};GetVolumeNameForVolumeMountPointW((root.root_path()).c_str(),volume,MAX_PATH);
  const auto stickRoot=fs::path(volume)/fs::relative(root/L"stick",root.root_path()); // the copy goes through a \\?\Volume{...}\ path, as on a real stick
  struct FakeUsb {
   std::vector<Stick> disks;std::vector<DWORD> busy;FakeUsbTarget target;
   std::vector<std::wstring> calls;std::function<void(const fs::path&)> flush;
   UsbPlatform platform(){
    UsbPlatform p;p.list=[this]{return disks;};p.busy=[this]{return busy;};
    p.run=[this](const std::wstring& c,std::string& out){calls.push_back(c);out="fake format output";return DWORD(0);};
    p.flush=[this](const fs::path& r){if(flush)flush(r);};p.sleep=[](DWORD){};return p;
   }
  };
  auto fresh=[&]{
   removeTree(root/L"stick");fs::create_directories(root/L"stick");
   FakeUsb f;f.disks={ok};f.target.root=stickRoot;return f;
  };
  {auto f=fresh();int last=-1;const auto o=writeUsb(work,ok,root/L"logs",f.platform(),f.target,cancel,quiet,[&](int p){last=p;});
   check(o.ok&&f.target.layouts==1&&f.calls.size()==1&&contains(f.calls[0],L"format.com")&&
     contains(f.calls[0],stickRoot.c_str())&&contains(f.calls[0],L"/FS:FAT32")&&last==1000,"the confirmed stick is partitioned, formatted by its volume path, written and read back");
   check(network_catalog::readBounded(root/L"logs"/L"build.log",4096).find("fake format output")!=std::string::npos,"format output is logged");
   check(fileSha256(root/L"stick"/L"sources"/L"boot.wim")==fileSha256(media/L"sources"/L"boot.wim")&&isFile(root/L"stick"/L"efi"/L"boot"/L"bootx64.efi"),"every staged file reaches the stick");}
  {auto f=fresh();f.disks[0].serial=L"OTHER";const auto o=writeUsb(work,ok,root/L"logs",f.platform(),f.target,cancel,quiet);
   check(!o.ok&&!f.target.layouts&&contains(o.error,L"replaced")&&!contains(o.error,L"incomplete"),"a different stick on the same number is never erased");}
  {auto f=fresh();f.disks.clear();const auto o=writeUsb(work,ok,root/L"logs",f.platform(),f.target,cancel,quiet);check(!o.ok&&!f.target.layouts&&contains(o.error,L"unplugged"),"an unplugged stick is reported before erasing");}
  {auto f=fresh();f.busy={2};const auto o=writeUsb(work,ok,root/L"logs",f.platform(),f.target,cancel,quiet);check(!o.ok&&!f.target.layouts&&contains(o.error,L"Nothing was erased"),"a stick that now holds the builder or Windows is refused at the recheck");}
  {auto f=fresh();std::atomic<bool> stop{true};const auto o=writeUsb(work,ok,root/L"logs",f.platform(),f.target,stop,quiet);check(!o.ok&&o.cancelled&&!f.target.layouts&&contains(o.error,L"not touched"),"cancel before erasing leaves the stick untouched");}
  {auto f=fresh();f.target.layoutError=ERROR_ACCESS_DENIED;const auto o=writeUsb(work,ok,root/L"logs",f.platform(),f.target,cancel,quiet);check(!o.ok&&f.calls.empty()&&contains(o.error,L"Windows error 5")&&contains(o.error,L"incomplete"),"a partitioning failure stops before format and says the stick is incomplete");}
  {auto f=fresh();f.target.root=root/L"never";const auto o=writeUsb(work,ok,root/L"logs",f.platform(),f.target,cancel,quiet);check(!o.ok&&f.calls.empty()&&contains(o.error,L"did not mount")&&contains(o.error,L"incomplete"),"a partition Windows never mounts is reported");}
  {auto f=fresh();f.flush=[](const fs::path& r){put(r/L"bootmgr","damaged");};const auto o=writeUsb(work,ok,root/L"logs",f.platform(),f.target,cancel,quiet);check(!o.ok&&contains(o.error,L"read back")&&contains(o.error,L"incomplete"),"a stick that reads back wrong is caught");}
  {auto f=fresh();Stick tiny=ok;tiny.bytes=40ull<<20;f.disks={tiny};const auto o=writeUsb(work,tiny,root/L"logs",f.platform(),f.target,cancel,quiet);check(!o.ok&&!f.target.layouts&&contains(o.error,L"too small"),"a stick too small for the image is refused first");}
  {const auto big=root/L"big";put(big/L"media"/L"sources"/L"boot.wim","");secure_launch::Handle h(CreateFileW((big/L"media"/L"sources"/L"boot.wim").c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr));DWORD got=0;
   DeviceIoControl(h.value,FSCTL_SET_SPARSE,nullptr,0,nullptr,0,&got,nullptr);LARGE_INTEGER at{};at.QuadPart=LONGLONG(4ull<<30);SetFilePointerEx(h.value,at,nullptr,FILE_BEGIN);SetEndOfFile(h.value);h.reset();
   auto f=fresh();const auto o=writeUsb(big,ok,root/L"logs",f.platform(),f.target,cancel,quiet);check(!o.ok&&!f.target.layouts&&contains(o.error,L"4 GB"),"a 4 GB image is refused before erasing (FAT32 limit)");}
  removeTree(root);}
 std::printf(failures?"\n%d FAILED\n":"\nALL PASS\n",failures);
 return failures?1:0;}
